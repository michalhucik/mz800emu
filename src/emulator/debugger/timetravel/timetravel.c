/**
 * @file   timetravel.c
 * @brief  Krokování zpět: řízení operace (viz timetravel.h).
 *
 * Stav operace (s_tt) čte a zapisuje jen emu vlákno; ven se publikuje
 * příznak běhu (atomický) a výsledek (pod zámkem).
 */

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <string.h>
#include <glib.h>

#include "timetravel.h"
#include "emulator.h"
#include "replay.h"
#include "mzarch/mzarch.h"
#include "hw-generic/cmt/cmt.h"
#include "debugger/debugger.h"
#include "debugger/callstack.h"
#include "debugger/stack_history.h"
#include "debugger/run_control/run_control.h"

/**
 * @brief Stav běžící operace (jen emu vlákno).
 *
 * Invariant: `active` != 0 právě tehdy, když je nastavené zastavení na
 * kroku operace a g_debugger.bp_suppress patří operaci.
 */
static struct
{
    gint active;              /**< 1 = operace dojíždí (timetravel_busy()). */
    bool saved_max_speed;     /**< MAX SPEED před operací. */
    unsigned saved_bp_suppress; /**< g_debugger.bp_suppress před operací. */
    uint64_t loaded_step;     /**< Číslo kroku načteného stavu. */
    uint64_t short_at;        /**< Sonda: krátký checkpoint na první hranici s krokem >= tato hodnota. */
    uint32_t int_acks_from;   /**< g_mzarch_main.int_ack_count na začátku operace. */
    gint64 t0_us;             /**< Monotónní čas začátku operace. */
    st_TIMETRAVEL_RESULT res; /**< Rozpracovaný výsledek. */
} s_tt;

static GMutex s_lock;                     /**< Chrání s_last a s_have_last. */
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
}


/** @brief Doplní výsledek o polohu po operaci a uloží ho. */
static void timetravel_finish_result(st_TIMETRAVEL_RESULT *r)
{
    r->landed_step = g_mzarch_main.step_count;
    r->moved = (r->landed_step != r->from_step);
    r->int_ack = (g_mzarch_main.int_ack_count != s_tt.int_acks_from);
    r->replayed_steps = (r->landed_step >= s_tt.loaded_step) ? (r->landed_step - s_tt.loaded_step) : 0;
    r->elapsed_us = g_get_monotonic_time() - s_tt.t0_us;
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


/**
 * @brief Sonda dojíždění (g_debugger.stop_at_probe): krátký checkpoint u cíle.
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


en_TIMETRAVEL_START timetravel_step_back_start(uint32_t count, st_TIMETRAVEL_RESULT *result)
{
    st_TIMETRAVEL_RESULT *r = &s_tt.res;
    if (g_atomic_int_get(&s_tt.active)) return TIMETRAVEL_START_BUSY;
    if (!EMULATOR_TEST_PAUSED) return TIMETRAVEL_START_NOT_PAUSED;

    memset(r, 0, sizeof(*r));
    r->op_seq = ++s_op_seq;
    r->history_reason = "";
    r->from_step = g_mzarch_main.step_count;
    s_tt.t0_us = g_get_monotonic_time();
    s_tt.int_acks_from = g_mzarch_main.int_ack_count;
    s_tt.loaded_step = r->from_step;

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

    if (count == 0) count = 1;
    uint64_t target = (r->from_step > count) ? (r->from_step - count) : 0;
    bool clipped = false;
    if (target < info.begin_step)
    {
        target = info.begin_step;
        clipped = true;
    };
    r->target_step = target;
    if (target >= r->from_step)
    {
        /* Na začátku osy (nebo před ním): není kam se vrátit. */
        r->stop_reason = "history_begin";
        r->history_reason = "start";
        timetravel_finish_result(r);
        if (result) *result = *r;
        return TIMETRAVEL_START_DONE;
    };

    char errbuf[sizeof(r->error)];
    uint64_t loaded = 0;
    bool cs_restored = false;
    const char *e = replay_tt_load_at_or_before(target, &loaded, &cs_restored, errbuf, sizeof(errbuf));
    s_tt.loaded_step = loaded;
    timetravel_reset_tools(cs_restored);
    if (e)
    {
        r->stop_reason = "error";
        g_strlcpy(r->error, e, sizeof(r->error));
        timetravel_finish_result(r);
        if (result) *result = *r;
        return TIMETRAVEL_START_ERROR;
    };
    if (loaded >= target)
    {
        r->stop_reason = (loaded == target) ? (clipped ? "history_begin" : "step_back") : "diverged";
        if (clipped) r->history_reason = "start";
        timetravel_finish_result(r);
        if (result) *result = *r;
        return TIMETRAVEL_START_DONE;
    };

    /* Dojetí na cíl: jeden běh, breakpointy potlačené, MAX SPEED. */
    s_tt.saved_max_speed = g_emulator.max_speed;
    s_tt.saved_bp_suppress = g_debugger.bp_suppress;
    r->stop_reason = clipped ? "history_begin" : "step_back";
    if (clipped) r->history_reason = "start";
    g_debugger.bp_suppress = 1;
    if (!g_emulator.max_speed) emulator_max_speed(true);
    run_control_stop_at_step_arm(target, EMU_PAUSE_REASON_STEP_BACK);
    if (target - loaded > TIMETRAVEL_SHORT_WINDOW_STEPS)
    {
        /* další kroky zpět pak začnou od krátkého checkpointu u cíle */
        s_tt.short_at = target - TIMETRAVEL_SHORT_WINDOW_STEPS;
        g_debugger.stop_at_probe = timetravel_probe;
    };
    g_atomic_int_set(&s_tt.active, 1);
    if (result) *result = *r;
    return TIMETRAVEL_START_RUNNING;
}


void timetravel_on_pause(void)
{
    if (!g_atomic_int_get(&s_tt.active)) return;
    st_TIMETRAVEL_RESULT *r = &s_tt.res;
    g_debugger.bp_suppress = s_tt.saved_bp_suppress;
    run_control_stop_at_clear();
    if (!s_tt.saved_max_speed) emulator_max_speed(false);
    /* Hrající páska s cpu_boost si MAX SPEED drží sama (jako konec goto). */
    cmt_cpu_boost_apply();

    uint64_t now = g_mzarch_main.step_count;
    if (g_emulator.pause_reason == EMU_PAUSE_REASON_STEP_BACK && now == r->target_step)
    {
        /* stop_reason zůstává "step_back" nebo "history_begin" ze startu */
    }
    else if (now > r->target_step)
    {
        r->stop_reason = "diverged";
    }
    else
    {
        r->stop_reason = "interrupted";
    };
    g_atomic_int_set(&s_tt.active, 0);
    timetravel_finish_result(r);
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
