/**
 * @file   timetravel.c
 * @brief  Krokování zpět: řízení operace (viz timetravel.h).
 *
 * Stav operace (s_tt) čte a zapisuje jen emu vlákno; ven se publikuje
 * příznak běhu (atomický) a výsledek (pod zámkem).
 *
 * Fáze operace:
 * - SEEK: dojetí na cílové číslo kroku (krok zpět, přistání na kandidátovi);
 * - SCAN: průchod úsekem osy se sondou, která předává hranice hledači
 *   (tt_probe.h); po úseku další, starší úsek, nebo SEEK na kandidáta;
 * - RETURN: zrušené nebo neúspěšné hledání vrací stroj do výchozího bodu
 *   (u LAST_WRITE i po nálezu bez `seek`).
 * Režimy REVERSE a LAST_WRITE hledají bez tt_probe: průchod úsekem
 * s tichými breakpointy (DEBUGGER_BP_SUPPRESS_RECORD) si pamatuje poslední
 * zásah nebo zápis (s_tt.seg_hit).
 * Mezi fázemi je emulace v pauze jen uvnitř timetravel_on_pause(); navenek
 * je celá operace jeden běh (K3).
 */

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <string.h>
#include <glib.h>

#include "timetravel.h"
#include "tt_probe.h"
#include "emulator.h"
#include "replay.h"
#include "mzarch/mzarch.h"
#include "hw-generic/cmt/cmt.h"
#include "hw-generic/gdg/gdg.h"
#include "hw-generic/gdg/video.h"
#include "hw-generic/memory/memory.h"
#include "debugger/debugger.h"
#include "debugger/callstack.h"
#include "debugger/stack_history.h"
#include "debugger/run_control/run_control.h"
#include "debugger/breakpoints.h"
#include "debugger/bptmap.h"
#include "debugger/trace/ramlog.h"
#include "mzarch/mzarch_platform_functions.h"

/* Příznaky výsledku jsou příznaky hledače (stejné bity). */
G_STATIC_ASSERT(TIMETRAVEL_F_OVER_CALL == TT_PROBE_F_OVER_CALL);
G_STATIC_ASSERT(TIMETRAVEL_F_SKIPPED_INT == TT_PROBE_F_SKIPPED_INT);
G_STATIC_ASSERT(TIMETRAVEL_F_SERIES == TT_PROBE_F_SERIES);
G_STATIC_ASSERT(TIMETRAVEL_F_PLAIN == TT_PROBE_F_PLAIN);
G_STATIC_ASSERT(TIMETRAVEL_F_STACK_OVERFLOW == TT_PROBE_F_STACK_OVERFLOW);

/** @brief Fáze běžící operace. */
typedef enum en_TT_PHASE
{
    TT_PHASE_SEEK = 0, /**< Dojetí na s_tt.res.target_step. */
    TT_PHASE_SCAN,     /**< Průchod úsekem do s_tt.end_b.step se sondou hledače. */
    TT_PHASE_RETURN    /**< Návrat do výchozího bodu (s_tt.res.from_step). */
} en_TT_PHASE;

/**
 * @brief Stav běžící operace (jen emu vlákno).
 *
 * Invariant: `active` != 0 právě tehdy, když je nastavené zastavení na
 * kroku operace a g_debugger.bp_suppress patří operaci.
 */
static struct
{
    gint active;              /**< 1 = operace běží (timetravel_busy()). */
    en_TT_PHASE phase;        /**< Fáze běhu. */
    st_TIMETRAVEL_REQ req;    /**< Požadavek. */
    bool saved_max_speed;     /**< MAX SPEED před operací. */
    unsigned saved_bp_suppress; /**< g_debugger.bp_suppress před operací. */
    uint64_t loaded_step;     /**< Číslo kroku naposledy načteného stavu. */
    uint64_t short_at;        /**< Sonda SEEK: krátký checkpoint na první hranici s krokem >= tato hodnota. */
    uint32_t int_acks_from;   /**< g_mzarch_main.int_ack_count na začátku operace. */
    gint64 t0_us;             /**< Monotónní čas začátku operace. */
    st_TT_PROBE probe;        /**< Hledač (SCAN). */
    bool probe_ready;         /**< `probe` je inicializovaný (uvolnit při konci). */
    st_TT_BOUNDARY now_b;     /**< Výchozí bod. */
    st_TT_BOUNDARY end_b;     /**< Konec právě procházeného úseku. */
    uint64_t last_fed;        /**< Číslo kroku poslední hranice předané hledači v úseku. */
    bool fed_any;             /**< V úseku už byla předaná hranice. */
    uint64_t scanned_ticks;   /**< Takty GDG prohledané osy. */
    const char *return_reason; /**< RETURN: důvod výsledku po návratu ("tt_timeout", "tt_interrupted", "history_begin", "last_write"). */
    unsigned collect;         /**< Průchod sbírá: 0 nic, 1 zásahy breakpointů (REVERSE), 2 zápisy (LAST_WRITE). */
    st_TIMETRAVEL_HIT seg_hit; /**< Poslední zásah nebo zápis právě procházeného úseku. */
    uint64_t hit_limit;       /**< Zásahy jen s krokem < této hodnoty (výchozí bod, `before_step`). */
    uint64_t seg_t0;          /**< Čas GDG na začátku procházeného úseku. */
    bool memw_forced;         /**< LAST_WRITE zapnul háček zápisu (per_type_active[MEM_W]). */
    bool saved_memw_active;   /**< per_type_active[MEM_W] před zapnutím. */
    uint32_t axis_from;       /**< Id osy historie na začátku operace (replay_tt_axis_id()). */
    st_TIMETRAVEL_RESULT res; /**< Rozpracovaný výsledek. */
} s_tt;

/** @brief Předchozí poloha (zásobník pro TIMETRAVEL_MODE_BACK). */
typedef struct st_TT_POS
{
    uint64_t step;    /**< Číslo kroku. */
    uint32_t axis_id; /**< Osa (replay_tt_axis_id()). */
} st_TT_POS;

static st_TT_POS s_back[TIMETRAVEL_BACK_DEPTH];          /**< Zásobník poloh před operacemi, které pohnuly stroj. */
static unsigned s_back_n = 0;                            /**< Počet položek s_back. */
static st_TIMETRAVEL_BOOKMARK s_bm[TIMETRAVEL_BOOKMARK_MAX]; /**< Záložky v pořadí založení. */
static unsigned s_bm_n = 0;                              /**< Počet záložek. */

static GMutex s_lock;                     /**< Chrání s_last, s_have_last a zveřejněné záložky (s_bm_pub). */
static st_TIMETRAVEL_BOOKMARK s_bm_pub[TIMETRAVEL_BOOKMARK_MAX]; /**< Zveřejněná kopie záložek. */
static unsigned s_bm_pub_n = 0;          /**< Počet položek s_bm_pub. */
static unsigned s_back_pub = 0;          /**< Zveřejněná hloubka zásobníku poloh. */

static void timetravel_bookmark_publish(void);
static st_TIMETRAVEL_RESULT s_last;       /**< Výsledek poslední dokončené operace. */
static bool s_have_last = false;          /**< s_last je platný. */
static uint64_t s_op_seq = 0;             /**< Čítač operací (jen emu vlákno). */


/** @brief Uloží výsledek pro timetravel_last_result(). */
static void timetravel_publish(const st_TIMETRAVEL_RESULT *r)
{
    g_mutex_lock(&s_lock);
    s_last = *r;
    s_have_last = true;
    g_mutex_unlock(&s_lock);
    timetravel_bookmark_publish();
}


/** @brief Doplní výsledek o polohu po operaci a uloží ho. */
static void timetravel_finish_result(st_TIMETRAVEL_RESULT *r)
{
    r->landed_step = g_mzarch_main.step_count;
    r->moved = (r->landed_step != r->from_step);
    r->int_ack = (g_mzarch_main.int_ack_count != s_tt.int_acks_from);
    r->replayed_steps = (r->landed_step >= s_tt.loaded_step) ? (r->landed_step - s_tt.loaded_step) : 0;
    r->elapsed_us = g_get_monotonic_time() - s_tt.t0_us;
    r->frames_scanned = (uint32_t)(s_tt.scanned_ticks / (uint64_t)VIDEO_SCREEN_TICKS);
    if (replay_tt_axis_id() != s_tt.axis_from) r->flags |= TIMETRAVEL_F_CROSSED;
    if (r->moved && s_tt.req.mode != TIMETRAVEL_MODE_BACK)
    {
        /* předchozí poloha pro BACK (nejstarší vypadne) */
        if (s_back_n == TIMETRAVEL_BACK_DEPTH)
        {
            memmove(&s_back[0], &s_back[1], sizeof(s_back[0]) * (TIMETRAVEL_BACK_DEPTH - 1));
            s_back_n--;
        };
        s_back[s_back_n].step = r->from_step;
        s_back[s_back_n].axis_id = s_tt.axis_from;
        s_back_n++;
    };
    if (s_tt.probe_ready)
    {
        tt_probe_free(&s_tt.probe);
        s_tt.probe_ready = false;
    };
    timetravel_publish(r);
}


/**
 * @brief Stav nástrojů debuggeru po skoku v čase.
 *
 * Historie instrukcí a stack history patří k opuštěné budoucnosti:
 * vyprázdnit, dojetí je znovu naplní. Stínový zásobník volání obnovil
 * checkpoint (R7, @p callstack_restored), nebo se vyprázdní a označí jako
 * neúplný (rámce z doby před načteným stavem chybí).
 *
 * @param callstack_restored true = zásobník volání už odpovídá načtenému stavu.
 */
static void timetravel_reset_tools(bool callstack_restored)
{
    debugger_reset_history();
    stack_history_reset();
    if (!callstack_restored) callstack_mark_partial();
}


/** @brief Hranice v aktuálním stavu stroje (paměť čtená bez vedlejších efektů). */
static void timetravel_capture(st_TT_BOUNDARY *b)
{
    const z80_t *cpu = g_mzarch_main.cpu;
    b->step = g_mzarch_main.step_count;
    b->ticks = gdg_get_total_ticks();
    b->acks = g_mzarch_main.int_ack_count;
    b->pc = cpu->pc;
    b->sp = cpu->sp;
    b->word_at_sp = (uint16_t)(memory_read_byte_no_se(cpu->sp) | (memory_read_byte_no_se((uint16_t)(cpu->sp + 1u)) << 8));
    for (unsigned i = 0; i < 4; i++) b->op[i] = memory_read_byte_no_se((uint16_t)(cpu->pc + i));
}


/**
 * @brief Sonda dojíždění SEEK (g_debugger.stop_at_probe): krátký checkpoint u cíle.
 *
 * Na první hranici s číslem kroku >= s_tt.short_at pořídí krátký checkpoint
 * (replay_tt_take_short()) a sondu vypne; před tím nedělá nic.
 */
static void timetravel_probe(void)
{
    if (g_mzarch_main.step_count < s_tt.short_at) return;
    g_debugger.stop_at_probe = NULL;
    s_tt.res.short_checkpoint = replay_tt_take_short();
}


/** @brief Předá hranici hledači (každé číslo kroku jen jednou za úsek). */
static void timetravel_feed_current(void)
{
    const uint64_t step = g_mzarch_main.step_count;
    if (s_tt.fed_any && step <= s_tt.last_fed) return;
    st_TT_BOUNDARY b;
    timetravel_capture(&b);
    tt_probe_feed(&s_tt.probe, &b);
    s_tt.last_fed = step;
    s_tt.fed_any = true;
}


/** @brief Sonda průchodu SCAN: každá hranice před koncem úseku jde hledači. */
static void timetravel_scan_probe(void)
{
    timetravel_feed_current();
}


/** @brief Nastaví běh do kroku @p target (zastavení na kroku, MAX SPEED už platí). */
static void timetravel_arm(uint64_t target)
{
    run_control_stop_at_step_arm(target, EMU_PAUSE_REASON_STEP_BACK);
}


/**
 * @brief LAST_WRITE: zapne háček zápisu CPU i bez breakpointu uživatele (jednou za operaci).
 *
 * Háček breakpoints_enforce_mem_w() se volá, jen když je per_type_active[MEM_W];
 * přepnutí callbacků CPU zařídí mzarch_platform_fn_debugger_state_changed().
 * Vrací timetravel_memw_restore().
 */
static void timetravel_memw_force(void)
{
    if (s_tt.memw_forced) return;
    s_tt.saved_memw_active = g_bptmap.per_type_active[BPTMAP_IDX_MEM_W];
    s_tt.memw_forced = true;
    if (s_tt.saved_memw_active) return;
    g_bptmap.per_type_active[BPTMAP_IDX_MEM_W] = true;
    mzarch_platform_fn_debugger_state_changed(TEST_DEBUGGER_ACTIVE);
}


/** @brief Vrátí háček zápisu do stavu před timetravel_memw_force(). */
static void timetravel_memw_restore(void)
{
    if (!s_tt.memw_forced) return;
    s_tt.memw_forced = false;
    if (s_tt.saved_memw_active) return;
    g_bptmap.per_type_active[BPTMAP_IDX_MEM_W] = false;
    mzarch_platform_fn_debugger_state_changed(TEST_DEBUGGER_ACTIVE);
}


/** @brief Zásah s krokem před výchozím bodem a koncem úseku nahradí dosavadní poslední. */
static void timetravel_take_hit(const st_TIMETRAVEL_HIT *h)
{
    if (h->step >= s_tt.hit_limit || h->step >= s_tt.end_b.step) return;
    s_tt.seg_hit = *h;
    s_tt.seg_hit.found = true;
}


void timetravel_note_bp_hit(int bp_id, int bp_type, uint16_t addr, uint8_t before, uint8_t after, uint16_t pc,
                            bool after_step)
{
    if (s_tt.collect != 1) return;
    st_TIMETRAVEL_HIT h;
    memset(&h, 0, sizeof(h));
    h.bp_id = bp_id;
    h.bp_type = bp_type;
    h.addr = addr;
    h.pc = pc;
    h.value_before = before;
    h.value_after = after;
    h.step = g_mzarch_main.step_count;
    if (after_step)
    {
        if (h.step == 0) return;
        h.step--;
    };
    /* čas a snímek doplní přistání (hranice před instrukcí) */
    timetravel_take_hit(&h);
}


void timetravel_note_write(uint16_t addr, uint8_t value)
{
    if (s_tt.collect != 2) return;
    const uint16_t lo = s_tt.req.addr;
    const uint16_t hi = (s_tt.req.addr_end >= lo) ? s_tt.req.addr_end : lo;
    if (addr < lo || addr > hi) return;
    const uint8_t old = memory_read_byte_no_se(addr);
    if (s_tt.req.only_changes && old == value) return;
    st_TIMETRAVEL_HIT h;
    memset(&h, 0, sizeof(h));
    h.bp_id = -1;
    h.bp_type = BPT_TYPE_MEM_W;
    h.addr = addr;
    h.pc = (uint16_t)g_mzarch_main.instruction_addr;
    h.value_before = old;
    h.value_after = value;
    h.step = g_mzarch_main.step_count;
    h.ticks = gdg_get_total_ticks();
    h.frame = g_gdg.total_elapsed.screens;
    timetravel_take_hit(&h);
}


/**
 * @brief Načte stav osy s číslem kroku <= @p step (a vyprázdní nástroje).
 * @return NULL = v pořádku (s_tt.loaded_step = načtený krok), jinak chyba.
 */
static const char *timetravel_load(uint64_t step, char *errbuf, size_t errsize)
{
    uint64_t loaded = 0;
    bool cs_restored = false;
    /* ramlog: návrat v čase záznamy ořízne, nemaže (dojetí je doplní) */
    ramlog_trim_on_load = true;
    const char *e = replay_tt_load_at_or_before(step, &loaded, &cs_restored, errbuf, errsize);
    ramlog_trim_on_load = false;
    s_tt.loaded_step = loaded;
    timetravel_reset_tools(cs_restored);
    return e;
}


/**
 * @brief Fáze SEEK na @p target: načte stav a nastaví dojetí.
 * @return true = běží (emulaci rozběhnout), false = hotovo hned (stav na cíli,
 *         nebo chyba; výsledek uložen).
 */
static bool timetravel_begin_seek(uint64_t target)
{
    st_TIMETRAVEL_RESULT *r = &s_tt.res;
    char errbuf[sizeof(r->error)];
    r->target_step = target;
    const char *e = timetravel_load(target, errbuf, sizeof(errbuf));
    if (e)
    {
        r->stop_reason = "error";
        g_strlcpy(r->error, e, sizeof(r->error));
        return false;
    };
    if (s_tt.loaded_step >= target)
    {
        if (s_tt.loaded_step != target) r->stop_reason = "diverged";
        return false;
    };
    s_tt.phase = TT_PHASE_SEEK;
    s_tt.collect = 0;
    g_debugger.bp_suppress = DEBUGGER_BP_SUPPRESS_ALL;
    g_debugger.stop_at_probe = NULL;
    timetravel_arm(target);
    if (target - s_tt.loaded_step > TIMETRAVEL_SHORT_WINDOW_STEPS)
    {
        /* další kroky zpět pak začnou od krátkého checkpointu u cíle */
        s_tt.short_at = target - TIMETRAVEL_SHORT_WINDOW_STEPS;
        g_debugger.stop_at_probe = timetravel_probe;
    };
    return true;
}


/**
 * @brief Fáze RETURN: zpět do výchozího bodu, výsledek pak s důvodem @p why.
 * @return true = běží, false = hotovo hned.
 */
static bool timetravel_begin_return(const char *why)
{
    s_tt.return_reason = why;
    s_tt.res.stop_reason = why;
    if (g_mzarch_main.step_count == s_tt.res.from_step) return false;
    if (!timetravel_begin_seek(s_tt.res.from_step)) return false;
    s_tt.phase = TT_PHASE_RETURN;
    s_tt.res.target_step = s_tt.res.from_step;
    return true;
}


/**
 * @brief Fáze SCAN: průchod úsekem, který končí hranicí s_tt.end_b.
 * @return true = běží; false = starší úsek není (začátek osy) nebo chyba.
 */
static bool timetravel_begin_scan(void)
{
    st_TIMETRAVEL_RESULT *r = &s_tt.res;
    const uint64_t end = s_tt.end_b.step;
    if (end <= r->begin_step) return false;
    char errbuf[sizeof(r->error)];
    const char *e = timetravel_load(end - 1u, errbuf, sizeof(errbuf));
    if (e)
    {
        r->stop_reason = "error";
        g_strlcpy(r->error, e, sizeof(r->error));
        return false;
    };
    if (s_tt.loaded_step >= end) return false;
    s_tt.phase = TT_PHASE_SCAN;
    r->passes++;
    s_tt.seg_t0 = gdg_get_total_ticks();
    r->searched_from_step = s_tt.loaded_step;
    r->searched_from_ticks = s_tt.seg_t0;
    const en_TIMETRAVEL_MODE m = s_tt.req.mode;
    if (m == TIMETRAVEL_MODE_REVERSE || m == TIMETRAVEL_MODE_LAST_WRITE)
    {
        memset(&s_tt.seg_hit, 0, sizeof(s_tt.seg_hit));
        g_debugger.bp_suppress = DEBUGGER_BP_SUPPRESS_RECORD;
        if (m == TIMETRAVEL_MODE_REVERSE)
        {
            s_tt.collect = 1;
            breakpoints_silent_reset();
            /* hranici na začátku úseku brána před instrukcí po výstupu z pauzy přeskočí */
            breakpoints_silent_check_boundary((uint16_t)g_mzarch_main.cpu->pc);
        }
        else
        {
            s_tt.collect = 2;
            timetravel_memw_force();
        };
        g_debugger.stop_at_probe = NULL;
        timetravel_arm(end);
        return true;
    };
    g_debugger.bp_suppress = DEBUGGER_BP_SUPPRESS_ALL;
    tt_probe_segment_begin(&s_tt.probe);
    s_tt.fed_any = false;
    timetravel_feed_current(); /* první hranici po výstupu z pauzy sonda nevidí */
    timetravel_arm(end);
    g_debugger.stop_at_probe = timetravel_scan_probe;
    return true;
}


/**
 * @brief Spustí operaci: nastaví rychlost.
 *
 * Potlačení breakpointů nastavují fáze (begin_seek: ALL, begin_scan: ALL
 * nebo RECORD); původní hodnotu uložil timetravel_start().
 */
static void timetravel_enter_running(void)
{
    s_tt.saved_max_speed = g_emulator.max_speed;
    if (!g_emulator.max_speed) emulator_max_speed(true);
    g_atomic_int_set(&s_tt.active, 1);
}


/** @brief Vrátí potlačení breakpointů a háček zápisu (konec operace i operace bez běhu). */
static void timetravel_restore_bp(void)
{
    s_tt.collect = 0;
    g_debugger.bp_suppress = s_tt.saved_bp_suppress;
    timetravel_memw_restore();
}


/** @brief Konec operace: vrátí rychlost a potlačení breakpointů. */
static void timetravel_leave_running(void)
{
    timetravel_restore_bp();
    g_debugger.stop_at_probe = NULL;
    run_control_stop_at_clear();
    if (!s_tt.saved_max_speed) emulator_max_speed(false);
    /* Hrající páska s cpu_boost si MAX SPEED drží sama (jako konec goto). */
    cmt_cpu_boost_apply();
    g_atomic_int_set(&s_tt.active, 0);
}


/** @brief Jméno režimu pro výsledek. */
static const char *timetravel_mode_name(en_TIMETRAVEL_MODE m)
{
    switch (m)
    {
        case TIMETRAVEL_MODE_OVER: return "over";
        case TIMETRAVEL_MODE_OUT: return "out";
        case TIMETRAVEL_MODE_TO_ADDR: return "to_addr";
        case TIMETRAVEL_MODE_REVERSE: return "reverse";
        case TIMETRAVEL_MODE_LAST_WRITE: return "last_write";
        case TIMETRAVEL_MODE_GOTO: return "goto";
        case TIMETRAVEL_MODE_BACK: return "back";
        default: return "into";
    };
}


en_TIMETRAVEL_START timetravel_start(const st_TIMETRAVEL_REQ *req, st_TIMETRAVEL_RESULT *result)
{
    st_TIMETRAVEL_RESULT *r = &s_tt.res;
    if (g_atomic_int_get(&s_tt.active)) return TIMETRAVEL_START_BUSY;
    if (!EMULATOR_TEST_PAUSED) return TIMETRAVEL_START_NOT_PAUSED;

    memset(r, 0, sizeof(*r));
    s_tt.req = *req;
    const bool collect_mode = (req->mode == TIMETRAVEL_MODE_REVERSE || req->mode == TIMETRAVEL_MODE_LAST_WRITE);
    if (!s_tt.req.max_frames)
        s_tt.req.max_frames = collect_mode ? TIMETRAVEL_REVERSE_DEFAULT_MAX_FRAMES : TIMETRAVEL_DEFAULT_MAX_FRAMES;
    r->op_seq = ++s_op_seq;
    r->mode = timetravel_mode_name(req->mode);
    r->history_reason = "";
    r->source = "";
    s_tt.saved_bp_suppress = g_debugger.bp_suppress;
    s_tt.axis_from = replay_tt_axis_id();
    s_tt.collect = 0;
    s_tt.memw_forced = false;
    s_tt.hit_limit = 0;

    /* LAST_WRITE z ramlogu: bez přesunu v čase, když ho ramlog umí zodpovědět */
    if (req->mode == TIMETRAVEL_MODE_LAST_WRITE && !req->seek && !req->force_scan
        && (req->before_step == 0 || req->before_step == g_mzarch_main.step_count))
    {
        const uint16_t hi = (req->addr_end >= req->addr) ? req->addr_end : req->addr;
        st_RAMLOG_REC rec;
        uint64_t first_t = 0;
        if (ramlog_find_last_cpu_write(req->addr, hi, req->only_changes, &rec, &first_t))
        {
            r->from_step = r->target_step = r->landed_step = g_mzarch_main.step_count;
            r->stop_reason = "last_write";
            r->source = "ramlog";
            r->hit.found = true;
            r->hit.bp_id = -1;
            r->hit.bp_type = BPT_TYPE_MEM_W;
            r->hit.addr = rec.cpu_addr;
            r->hit.pc = rec.insn_pc;
            r->hit.value_before = rec.old_value;
            r->hit.value_after = rec.new_value;
            r->hit.ticks = rec.t;
            r->hit.frame = rec.frame;
            r->searched_from_ticks = first_t;
            r->searched_to_ticks = gdg_get_total_ticks();
            r->elapsed_us = 0;
            timetravel_publish(r);
            if (result) *result = *r;
            return TIMETRAVEL_START_DONE;
        };
    };
    r->from_step = g_mzarch_main.step_count;
    s_tt.t0_us = g_get_monotonic_time();
    s_tt.int_acks_from = g_mzarch_main.int_ack_count;
    s_tt.loaded_step = r->from_step;
    s_tt.scanned_ticks = 0;
    s_tt.return_reason = NULL;

    st_REPLAY_TT_INFO info;
    replay_tt_info(&info);
    r->begin_step = info.begin_step;
    if (!info.available)
    {
        r->stop_reason = "history_begin";
        r->history_reason = info.reason;
        r->target_step = r->from_step;
        timetravel_finish_result(r);
        if (result) *result = *r;
        return TIMETRAVEL_START_DONE;
    };
    if (r->from_step <= info.begin_step && req->mode != TIMETRAVEL_MODE_GOTO && req->mode != TIMETRAVEL_MODE_BACK)
    {
        /* Na začátku osy: není kam se vrátit (GOTO a BACK smějí dopředu). */
        r->stop_reason = "history_begin";
        r->history_reason = "start";
        r->target_step = r->from_step;
        timetravel_finish_result(r);
        if (result) *result = *r;
        return TIMETRAVEL_START_DONE;
    };

    bool running;
    if (req->mode == TIMETRAVEL_MODE_INTO)
    {
        uint32_t count = req->count ? req->count : 1u;
        uint64_t target = (r->from_step > count) ? (r->from_step - count) : 0;
        bool clipped = false;
        if (target < info.begin_step)
        {
            target = info.begin_step;
            clipped = true;
        };
        r->stop_reason = clipped ? "history_begin" : "step_back";
        if (clipped) r->history_reason = "start";
        running = timetravel_begin_seek(target);
    }
    else if (req->mode == TIMETRAVEL_MODE_GOTO || req->mode == TIMETRAVEL_MODE_BACK)
    {
        uint64_t target = req->step;
        if (req->mode == TIMETRAVEL_MODE_BACK)
        {
            bool found = false;
            while (s_back_n && !found)
            {
                const st_TT_POS p = s_back[--s_back_n];
                if (replay_tt_position_valid(p.step, p.axis_id))
                {
                    target = p.step;
                    found = true;
                };
            };
            if (!found)
            {
                r->stop_reason = "no_previous";
                r->target_step = r->from_step;
                timetravel_restore_bp();
                timetravel_finish_result(r);
                if (result) *result = *r;
                return TIMETRAVEL_START_DONE;
            };
        }
        else if (target < info.begin_step || target > info.end_step)
        {
            r->stop_reason = "error";
            g_snprintf(r->error, sizeof(r->error), "step %llu is outside the history (%llu .. %llu)",
                       (unsigned long long)target, (unsigned long long)info.begin_step,
                       (unsigned long long)info.end_step);
            r->target_step = r->from_step;
            timetravel_restore_bp();
            timetravel_finish_result(r);
            if (result) *result = *r;
            return TIMETRAVEL_START_ERROR;
        };
        r->stop_reason = "step_back";
        if (target == r->from_step)
        {
            r->target_step = target;
            running = false;
        }
        else
        {
            running = timetravel_begin_seek(target);
        };
    }
    else if (collect_mode)
    {
        timetravel_capture(&s_tt.now_b);
        s_tt.end_b = s_tt.now_b;
        uint64_t limit = r->from_step;
        if (req->mode == TIMETRAVEL_MODE_LAST_WRITE && req->before_step && req->before_step != r->from_step)
        {
            if (req->before_step > r->from_step || req->before_step <= info.begin_step)
            {
                r->stop_reason = "error";
                g_strlcpy(r->error, "before_step is outside the history (begin .. now)", sizeof(r->error));
                r->target_step = r->from_step;
                timetravel_finish_result(r);
                if (result) *result = *r;
                return TIMETRAVEL_START_ERROR;
            };
            limit = req->before_step;
            s_tt.end_b.step = limit;
        };
        s_tt.hit_limit = limit;
        r->searched_to_step = limit;
        r->searched_to_ticks = (limit == r->from_step) ? s_tt.now_b.ticks : 0;
        r->target_step = r->from_step;
        r->source = (req->mode == TIMETRAVEL_MODE_LAST_WRITE) ? "scan" : "";
        /* dotazovaná adresa i bez nálezu (oznámení v GUI) */
        if (req->mode == TIMETRAVEL_MODE_LAST_WRITE) r->hit.addr = req->addr;
        r->stop_reason = (req->mode == TIMETRAVEL_MODE_REVERSE) ? "breakpoint" : "last_write";
        running = timetravel_begin_scan();
        if (!running && !r->error[0])
        {
            if (req->mode == TIMETRAVEL_MODE_REVERSE)
            {
                r->stop_reason = "history_begin";
                r->history_reason = "start";
            };
        };
    }
    else
    {
        timetravel_capture(&s_tt.now_b);
        uint8_t before[2];
        before[0] = memory_read_byte_no_se((uint16_t)(s_tt.now_b.pc - 2u));
        before[1] = memory_read_byte_no_se((uint16_t)(s_tt.now_b.pc - 1u));
        const en_TT_PROBE_KIND kind = (req->mode == TIMETRAVEL_MODE_OVER) ? TT_PROBE_OVER
                                      : (req->mode == TIMETRAVEL_MODE_OUT) ? TT_PROBE_OUT : TT_PROBE_ADDR;
        if (!tt_probe_init(&s_tt.probe, kind, &s_tt.now_b, req->addr, before))
        {
            r->stop_reason = "error";
            g_strlcpy(r->error, "out of memory", sizeof(r->error));
            tt_probe_free(&s_tt.probe);
            timetravel_finish_result(r);
            if (result) *result = *r;
            return TIMETRAVEL_START_ERROR;
        };
        s_tt.probe_ready = true;
        s_tt.end_b = s_tt.now_b;
        r->stop_reason = "step_back";
        r->target_step = r->from_step;
        running = timetravel_begin_scan();
        if (!running && !r->error[0])
        {
            r->stop_reason = "history_begin";
            r->history_reason = "start";
        };
    };

    if (!running)
    {
        timetravel_restore_bp();
        timetravel_finish_result(r);
        if (result) *result = *r;
        return r->error[0] ? TIMETRAVEL_START_ERROR : TIMETRAVEL_START_DONE;
    };
    timetravel_enter_running();
    if (result) *result = *r;
    return TIMETRAVEL_START_RUNNING;
}


en_TIMETRAVEL_START timetravel_step_back_start(uint32_t count, st_TIMETRAVEL_RESULT *result)
{
    st_TIMETRAVEL_REQ req;
    memset(&req, 0, sizeof(req));
    req.mode = TIMETRAVEL_MODE_INTO;
    req.count = count;
    return timetravel_start(&req, result);
}


/**
 * @brief Konec úseku SCAN v bodě s_tt.end_b: rozhodne o další fázi.
 * @return true = další fáze běží; false = operace skončila (výsledek v s_tt.res).
 */
/**
 * @brief Konec úseku SCAN režimů REVERSE a LAST_WRITE: rozhodne o další fázi.
 * @return true = další fáze běží; false = operace skončila.
 */
static bool timetravel_collect_done(void)
{
    st_TIMETRAVEL_RESULT *r = &s_tt.res;
    const bool reverse = (s_tt.req.mode == TIMETRAVEL_MODE_REVERSE);
    if (s_tt.seg_hit.found)
    {
        r->hit = s_tt.seg_hit;
        if (reverse || s_tt.req.seek)
        {
            r->stop_reason = reverse ? "breakpoint" : "last_write";
            return timetravel_begin_seek(r->hit.step);
        };
        return timetravel_begin_return("last_write");
    };

    const gint64 elapsed_ms = (g_get_monotonic_time() - s_tt.t0_us) / 1000;
    const uint64_t max_ticks = (uint64_t)s_tt.req.max_frames * (uint64_t)VIDEO_SCREEN_TICKS;
    const bool over_limit = (s_tt.scanned_ticks >= max_ticks)
                            || (s_tt.req.timeout_ms && elapsed_ms >= (gint64)s_tt.req.timeout_ms);
    if (!over_limit)
    {
        s_tt.end_b.step = s_tt.res.searched_from_step; /* první hranice právě prohledaného úseku */
        if (timetravel_begin_scan()) return true;
        if (r->error[0]) return false;
        /* začátek osy: běh zpět zůstane na začátku osy (jako gdb), dotaz se vrátí */
        r->history_reason = "start";
        if (reverse)
        {
            r->stop_reason = "history_begin";
            return timetravel_begin_seek(r->begin_step);
        };
        return timetravel_begin_return("last_write");
    };
    r->flags |= TIMETRAVEL_F_LIMIT;
    return timetravel_begin_return(reverse ? "tt_timeout" : "last_write");
}


static bool timetravel_scan_done(void)
{
    st_TIMETRAVEL_RESULT *r = &s_tt.res;
    if (s_tt.req.mode == TIMETRAVEL_MODE_REVERSE || s_tt.req.mode == TIMETRAVEL_MODE_LAST_WRITE)
        return timetravel_collect_done();
    en_TT_PROBE_RESULT pr = tt_probe_segment_end(&s_tt.probe, &s_tt.end_b);
    r->flags = tt_probe_flags(&s_tt.probe);
    if (pr == TT_PROBE_FOUND)
    {
        r->stop_reason = "step_back";
        return timetravel_begin_seek(tt_probe_candidate(&s_tt.probe));
    };

    /* starší úsek, pokud ho mez dovolí */
    const gint64 elapsed_ms = (g_get_monotonic_time() - s_tt.t0_us) / 1000;
    const uint64_t max_ticks = (uint64_t)s_tt.req.max_frames * (uint64_t)VIDEO_SCREEN_TICKS;
    const bool over_limit = (s_tt.scanned_ticks >= max_ticks)
                            || (s_tt.req.timeout_ms && elapsed_ms >= (gint64)s_tt.req.timeout_ms);
    st_TT_BOUNDARY first;
    const bool have_first = tt_probe_segment_first(&s_tt.probe, &first);
    if (pr == TT_PROBE_CONTINUE && !over_limit && have_first)
    {
        s_tt.end_b = first;
        if (timetravel_begin_scan()) return true;
        if (r->error[0]) return false;
        /* začátek osy */
        r->history_reason = "start";
        st_TT_BOUNDARY prev;
        if (tt_probe_prev(&s_tt.probe, &prev))
        {
            r->flags |= TIMETRAVEL_F_FALLBACK_STEP;
            r->stop_reason = "step_back";
            return timetravel_begin_seek(prev.step);
        };
        return timetravel_begin_return("history_begin");
    };

    /* mez vyčerpána: over spadne na obyčejný krok zpět, ostatní zpět do výchozího bodu */
    st_TT_BOUNDARY prev;
    if (tt_probe_prev(&s_tt.probe, &prev))
    {
        r->flags |= TIMETRAVEL_F_FALLBACK_STEP;
        r->stop_reason = "step_back";
        return timetravel_begin_seek(prev.step);
    };
    return timetravel_begin_return("tt_timeout");
}


bool timetravel_on_pause(void)
{
    if (!g_atomic_int_get(&s_tt.active)) return false;
    st_TIMETRAVEL_RESULT *r = &s_tt.res;
    const uint64_t now = g_mzarch_main.step_count;
    const bool ours = (g_emulator.pause_reason == EMU_PAUSE_REASON_STEP_BACK);
    g_debugger.stop_at_probe = NULL;
    run_control_stop_at_clear();
    s_tt.collect = 0;

    bool next = false;
    if (s_tt.phase == TT_PHASE_SCAN)
    {
        if (ours && now == s_tt.end_b.step)
        {
            const uint64_t t = gdg_get_total_ticks();
            s_tt.scanned_ticks += (t > s_tt.seg_t0) ? (t - s_tt.seg_t0) : 0;
            next = timetravel_scan_done();
        }
        else if (ours || now > s_tt.end_b.step)
        {
            r->stop_reason = "diverged";
        }
        else
        {
            /* zrušeno (pauza z fronty, jiný důvod): zpět do výchozího bodu (K8) */
            next = timetravel_begin_return("tt_interrupted");
        };
    }
    else if (s_tt.phase == TT_PHASE_RETURN)
    {
        if (ours && now == r->from_step) r->stop_reason = s_tt.return_reason;
        else if (now > r->from_step) r->stop_reason = "diverged";
        else r->stop_reason = "tt_interrupted";
    }
    else
    {
        if (ours && now == r->target_step)
        {
            /* stop_reason zůstává ze startu ("step_back", "history_begin") */
            if (s_tt.req.mode == TIMETRAVEL_MODE_REVERSE && r->hit.found && now == r->hit.step)
            {
                /* čas zásahu = hranice před instrukcí */
                r->hit.ticks = gdg_get_total_ticks();
                r->hit.frame = g_gdg.total_elapsed.screens;
            };
        }
        else if (now > r->target_step)
        {
            r->stop_reason = "diverged";
        }
        else
        {
            r->stop_reason = "interrupted";
        };
    };

    if (next)
    {
        /* další fáze: emulace pokračuje bez záznamu zastavení (K3) */
        g_emulator.pause_reason = EMU_PAUSE_REASON_NONE;
        emulator_pause(false);
        return true;
    };
    timetravel_leave_running();
    timetravel_finish_result(r);
    return false;
}


/** @brief Index záložky podle jména, -1 = není. */
static int timetravel_bookmark_find(const char *name)
{
    for (unsigned i = 0; i < s_bm_n; i++)
    {
        if (strcmp(s_bm[i].name, name) == 0) return (int)i;
    };
    return -1;
}


en_TIMETRAVEL_BM_STATUS timetravel_bookmark_set(const char *name, st_TIMETRAVEL_BOOKMARK *out)
{
    if (!name || !name[0] || strlen(name) >= TIMETRAVEL_BOOKMARK_NAME) return TIMETRAVEL_BM_BAD_NAME;
    st_REPLAY_TT_INFO info;
    replay_tt_info(&info);
    if (!info.available && strcmp(info.reason, "start") != 0) return TIMETRAVEL_BM_NO_HISTORY;
    int i = timetravel_bookmark_find(name);
    if (i < 0)
    {
        if (s_bm_n == TIMETRAVEL_BOOKMARK_MAX) return TIMETRAVEL_BM_FULL;
        i = (int)s_bm_n++;
    };
    st_TIMETRAVEL_BOOKMARK *b = &s_bm[i];
    memset(b, 0, sizeof(*b));
    g_strlcpy(b->name, name, sizeof(b->name));
    b->step = g_mzarch_main.step_count;
    b->ticks = gdg_get_total_ticks();
    b->axis_id = replay_tt_axis_id();
    b->valid = true;
    if (out) *out = *b;
    timetravel_bookmark_publish();
    return TIMETRAVEL_BM_OK;
}


en_TIMETRAVEL_BM_STATUS timetravel_bookmark_delete(const char *name)
{
    int i = name ? timetravel_bookmark_find(name) : -1;
    if (i < 0) return TIMETRAVEL_BM_NOT_FOUND;
    memmove(&s_bm[i], &s_bm[i + 1], sizeof(s_bm[0]) * (s_bm_n - (unsigned)i - 1));
    s_bm_n--;
    timetravel_bookmark_publish();
    return TIMETRAVEL_BM_OK;
}


en_TIMETRAVEL_BM_STATUS timetravel_bookmark_get(const char *name, st_TIMETRAVEL_BOOKMARK *out)
{
    int i = name ? timetravel_bookmark_find(name) : -1;
    if (i < 0) return TIMETRAVEL_BM_NOT_FOUND;
    *out = s_bm[i];
    out->valid = replay_tt_position_valid(out->step, out->axis_id);
    return TIMETRAVEL_BM_OK;
}


unsigned timetravel_bookmark_list(st_TIMETRAVEL_BOOKMARK *out, unsigned max)
{
    unsigned n = (s_bm_n < max) ? s_bm_n : max;
    for (unsigned i = 0; i < n; i++)
    {
        out[i] = s_bm[i];
        out[i].valid = replay_tt_position_valid(out[i].step, out[i].axis_id);
    };
    return n;
}


/** @brief Zveřejní kopii záložek s platností a hloubku zásobníku (emu vlákno). */
static void timetravel_bookmark_publish(void)
{
    st_TIMETRAVEL_BOOKMARK tmp[TIMETRAVEL_BOOKMARK_MAX];
    const unsigned n = timetravel_bookmark_list(tmp, TIMETRAVEL_BOOKMARK_MAX);
    const unsigned depth = timetravel_back_depth();
    g_mutex_lock(&s_lock);
    memcpy(s_bm_pub, tmp, sizeof(tmp[0]) * n);
    s_bm_pub_n = n;
    s_back_pub = depth;
    g_mutex_unlock(&s_lock);
}


unsigned timetravel_bookmark_snapshot(st_TIMETRAVEL_BOOKMARK *out, unsigned max, unsigned *back_depth)
{
    g_mutex_lock(&s_lock);
    unsigned n = (s_bm_pub_n < max) ? s_bm_pub_n : max;
    memcpy(out, s_bm_pub, sizeof(out[0]) * n);
    if (back_depth) *back_depth = s_back_pub;
    g_mutex_unlock(&s_lock);
    return n;
}


unsigned timetravel_back_depth(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < s_back_n; i++)
    {
        if (replay_tt_position_valid(s_back[i].step, s_back[i].axis_id)) n++;
    };
    return n;
}


bool timetravel_busy(void)
{
    return g_atomic_int_get(&s_tt.active) != 0;
}


bool timetravel_last_result(st_TIMETRAVEL_RESULT *out)
{
    g_mutex_lock(&s_lock);
    bool have = s_have_last;
    if (have && out) *out = s_last;
    g_mutex_unlock(&s_lock);
    return have;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
