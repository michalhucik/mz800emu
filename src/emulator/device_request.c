/**
 * @file device_request.c
 * @brief Fronta zásahů GUI do zařízení, provádí je emu vlákno.
 *
 * Kontrakt v device_request.h. Fronta zásahů i výsledků je GQueue pod
 * s_lock; samotné zásahy běží mimo s_lock, ale pod zámkem stavu zařízení
 * s_state_lock (UI mezitím smí zařazovat další zásahy).
 *
 * Zásah odmítnutý kvůli neuložitelným změnám média
 * (device_request_refuse_unsaved()) se navíc zapíše jako podklad dialogu
 * "... without saving"; jeho opakování s výslovným zahozením zařadí
 * device_request_submit_discard() (media_unsaved.h). Opakování nese ke
 * každému médiu generaci vložení z dialogu; poll ji před provedením ověří
 * (DEVICE_REQ_REJECTED_MEDIA_CHANGED).
 */

#include "device_request.h"
#include "state_rev.h"
#include "snapshot/snapshot_config.h"
#include "mzarch/mzarch_config.h"
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/dbgapi_cmdrq.h"
#endif
#include "replay.h"

#include <glib.h>
#include <stdio.h>
#include <string.h>


/**
 * @brief Čekající zásah (vlastní ho fronta s_pending, pak poll).
 */
typedef struct st_DEVICE_REQ {
    uint32_t            seq;   /**< Pořadové číslo (od 1). */
    const char         *name;  /**< Název zásahu (statický řetězec). */
    device_request_fn_t fn;    /**< Funkce zásahu. */
    st_DEVICE_REQ_ARGS  args;  /**< Kopie argumentů. */
    bool                ui_data; /**< true = zásah mění jen data pro UI (device_request_submit_ui_data()): bez revize stavu. */
    bool                rec_ok;  /**< true = provést i za záznamu vstupů a osu historie nepřerušit (device_request_submit_while_recording()). */
    bool                host;    /**< true = zásah jen nad soubory hostitele (device_request_submit_host()): i při replay, bez revize stavu a řezu osy. */
} st_DEVICE_REQ;

/** @brief Zámek front s_pending, s_done a čítače s_seq (statický GMutex nepotřebuje init). */
static GMutex s_lock;
/** @brief Zámek stavu zařízení: emu vlákno při zásahu, UI při kreslení zařízení. */
static GMutex s_state_lock;
/**
 * @brief Vlákno, které drží s_state_lock (NULL = nikdo).
 *
 * Zapisuje ho jen držitel zámku hned po zamčení a před odemčením. Jiné
 * vlákno může číst neaktuální hodnotu, ale nikdy svoje vlastní vlákno,
 * pokud zámek nedrží: device_state_lock_held() je tak spolehlivé pro
 * otázku "drží zámek volající vlákno".
 */
static gpointer s_state_lock_owner = NULL;
/** @brief Čekající zásahy (st_DEVICE_REQ*), pořadí zařazení. */
static GQueue s_pending = G_QUEUE_INIT;
/** @brief Vyřízené výsledky (st_DEVICE_REQ_RESULT*), nejvýš DEVICE_REQUEST_RESULTS_MAX. */
static GQueue s_done = G_QUEUE_INIT;
/** @brief Poslední přidělené pořadové číslo (pod s_lock). */
static uint32_t s_seq = 0;
/** @brief Počet čekajících a právě prováděných zásahů (mění se pod s_lock,
 *         čte se atomicky i bez zámku pro levný poll). */
static gint s_pending_count = 0;
/**
 * @brief Pořadové číslo zásahu, jehož funkce právě běží (0 = žádná).
 *
 * Zapisuje ho jen emu vlákno v device_request_poll() pod s_state_lock
 * kolem volání funkce zásahu; device_request_current_seq() ho vrací jen
 * vláknu, které zámek drží (tj. kódu volanému z funkce zásahu).
 */
static uint32_t s_current_seq = 0;
/**
 * @brief Akce odmítnutí kvůli neuložitelným změnám v právě prováděném zásahu (-1 = žádné).
 *
 * Zapisuje device_request_refuse_unsaved() z funkce zásahu, čte a nuluje
 * device_request_poll() po jejím návratu (obojí emu vlákno pod s_state_lock).
 */
static int s_current_unsaved = -1;
/** @brief Poslední odmítnutí kvůli neuložitelným změnám pro UI (pod s_lock). */
static st_DEVICE_REQ_UNSAVED s_unsaved;
/** @brief true = s_unsaved čeká na vyzvednutí (pod s_lock). */
static bool s_unsaved_pending = false;


bool device_request_args_set_str(st_DEVICE_REQ_ARGS *args, const char *str)
{
    memset(args, 0, sizeof(*args));
    if (!str) return true;
    return g_strlcpy(args->str, str, sizeof(args->str)) < sizeof(args->str);
}


/**
 * @brief Společné zařazení zásahu (device_request_submit(), device_request_submit_ui_data(),
 *        device_request_submit_while_recording(), device_request_submit_host()).
 * @param name Název zásahu (statický). @param fn Funkce (nesmí být NULL, ověřuje volající).
 * @param args Argumenty (smí být NULL). @param ui_data true = zásah jen pro data UI.
 * @param rec_ok true = provést i za záznamu vstupů.
 * @param host true = zásah jen nad soubory hostitele (i při replay, není akcí
 *        uživatele nad strojem, bez revize stavu a řezu osy).
 * @param consent true = argumenty nesou souhlas uživatele (zahození
 *        neuložitelných změn, přepsání změněného souboru); jinak se seznamy
 *        `discard` a `overwrite` vždy vyprázdní, takže je volající nenastaví omylem.
 * @return Pořadové číslo zásahu (od 1).
 */
static uint32_t device_request_enqueue(const char *name, device_request_fn_t fn,
                                       const st_DEVICE_REQ_ARGS *args, bool ui_data, bool rec_ok,
                                       bool host, bool consent)
{
    st_DEVICE_REQ *r = g_new0(st_DEVICE_REQ, 1);
    const char *kind = name ? name : "";
    r->name = kind;
    r->fn = fn;
    r->ui_data = ui_data;
    r->rec_ok = rec_ok;
    r->host = host;
    if (args) {
        r->args = *args;
        r->args.str[sizeof(r->args.str) - 1] = '\0';
    }
    if (!consent) {
        memset(&r->args.discard, 0, sizeof(r->args.discard));
        memset(&r->args.overwrite, 0, sizeof(r->args.overwrite));
    }

    g_mutex_lock(&s_lock);
    r->seq = ++s_seq;
    if (r->seq == 0) r->seq = ++s_seq; /* 0 je vyhrazená pro chybu */
    uint32_t seq = r->seq;
    g_queue_push_tail(&s_pending, r);
    g_atomic_int_inc(&s_pending_count);
    g_mutex_unlock(&s_lock);
    /* r už smí uvolnit emu vlákno (poll): dál jen lokální kopie */
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* Zásahy zařazuje jen GUI (menu a okna zařízení): akce uživatele pro
     * last_user_action, jméno = název zásahu. Zásah jen pro data UI akcí
     * uživatele není. */
    if (!ui_data && !host) dbgapi_note_user_action(kind);
#else
    (void)ui_data;
    (void)host;
#endif
    return seq;
}


uint32_t device_request_submit(const char *name, device_request_fn_t fn,
                               const st_DEVICE_REQ_ARGS *args)
{
    if (!fn) return 0;
    return device_request_enqueue(name, fn, args, false, false, false, false);
}


uint32_t device_request_submit_ui_data(const char *name, device_request_fn_t fn,
                                       const st_DEVICE_REQ_ARGS *args)
{
    if (!fn) return 0;
    return device_request_enqueue(name, fn, args, true, false, false, false);
}


uint32_t device_request_submit_while_recording(const char *name, device_request_fn_t fn,
                                               const st_DEVICE_REQ_ARGS *args)
{
    if (!fn) return 0;
    return device_request_enqueue(name, fn, args, false, true, false, false);
}


uint32_t device_request_submit_host(const char *name, device_request_fn_t fn,
                                    const st_DEVICE_REQ_ARGS *args)
{
    if (!fn) return 0;
    return device_request_enqueue(name, fn, args, false, false, true, false);
}


uint32_t device_request_submit_host_overwrite(const char *name, device_request_fn_t fn,
                                              const st_MEDIA_UNSAVED_ALLOW *overwrite)
{
    if (!fn) return 0;
    st_DEVICE_REQ_ARGS a;
    memset(&a, 0, sizeof(a));
    if (overwrite) a.overwrite = *overwrite;
    return device_request_enqueue(name, fn, &a, false, false, true, true);
}


/**
 * @brief Vyřídí čekající zásahy do zařízení (tělo device_request_poll()).
 *
 * Oddělené od device_request_poll() a nevkládané do ní: funkce má velký
 * zásobníkový rámec a jeho příprava (kontrola zásobníku) by se jinak platila
 * při každém volání z hlavní smyčky emulace, i když žádný zásah nečeká.
 *
 * @pre Vlákno emulátoru, bod mezi instrukcemi; s_pending_count bylo nenulové.
 */
static G_GNUC_NO_INLINE void device_request_poll_pending(void)
{
    /* UI právě kreslí zařízení: zkusit při dalším volání (emu vlákno na UI
     * nečeká). */
    if (!g_mutex_trylock(&s_state_lock)) return;
    g_atomic_pointer_set(&s_state_lock_owner, g_thread_self());

    for (;;) {
        g_mutex_lock(&s_lock);
        st_DEVICE_REQ *r = (st_DEVICE_REQ *)g_queue_pop_head(&s_pending);
        g_mutex_unlock(&s_lock);
        if (!r) break;

        st_DEVICE_REQ_RESULT *res = g_new0(st_DEVICE_REQ_RESULT, 1);
        res->seq = r->seq;
        res->name = r->name;
        /* Za záznamu vstupů jen zásah, jehož účinek záznam zachytí jinou
         * cestou (rec_ok); při přehrávání nic. */
        en_MEDIA_UNSAVED_KIND stale_kind = MEDIA_UNSAVED_KIND_NONE;
        int stale_index = 0;
        if (!r->host && replay_is_active() && !(r->rec_ok && g_atomic_int_get(&g_replay_mode) == REPLAY_MODE_RECORDING)) {
            res->status = DEVICE_REQ_REJECTED_REPLAY;
        } else if (!media_unsaved_allow_current(&r->args.discard, &stale_kind, &stale_index)
                   || (!r->host && !media_unsaved_allow_current(&r->args.overwrite, &stale_kind, &stale_index))) {
            /* Souhlas (zahození, přepsání) patří vložení, které dialog ukázal; médium
             * se mezitím vyměnilo (jiný zásah GUI, MCP, snapshot, replay).
             * Kontrola pod s_state_lock těsně před funkcí: žádná operace nad
             * žádnou mechanikou, revize stavu ani řez osy (nic se nezměnilo).
             * Zásah hostitele proběhne i tak: prošlý souhlas s přepsáním
             * neplatí (media_unsaved_overwrite_allowed()) a dialog ukončení
             * čeká na výsledek. */
            char mname[32];
            media_unsaved_kind_name(stale_kind, stale_index, mname, sizeof(mname));
            fprintf(stderr, "Device request '%s' not done: %s changed after the unsaved changes dialog, nothing was discarded\n",
                    r->name, mname);
            res->status = DEVICE_REQ_REJECTED_MEDIA_CHANGED;
        } else {
            res->status = DEVICE_REQ_DONE;
            /* Účinek zásahu rec_ok zachytí osa historie sama (fakt LINK):
             * v minulosti osy napřed zkrátit a dál živě, řez ne. */
            if (r->rec_ok) replay_hist_live_from_here();
            s_current_seq = r->seq;
            s_current_unsaved = -1;
            /* důvod odmítnutí patří jen tomuto zásahu (media_unsaved.h) */
            media_unsaved_note_clear();
            const bool discarding = media_unsaved_allow_any(&r->args.discard);
            if (discarding) media_unsaved_discard_begin(&r->args.discard);
            media_unsaved_overwrite_begin(&r->args.overwrite);
            res->rc = r->fn(&r->args);
            media_unsaved_overwrite_end();
            /* volba změněná zásahem je volba uživatele, i když ji příští
             * zásah vrátí na hodnotu ze snapshotu */
            snapshot_config_note_user_change();
            /* řádky o zahození jen u provedeného zásahu (odmítnutý nic nezměnil) */
            if (discarding) (void) media_unsaved_discard_end(res->rc == 0);
            s_current_seq = 0;
            st_MEDIA_UNSAVED_ERROR last_err;
            if (s_current_unsaved >= 0 && !media_unsaved_last(&last_err)) {
                /* XXX odmítnutí bez zaznamenané chyby uložení (nemá nastat):
                 * dialog by neměl co ukázat, zásah zůstane jen odmítnutý (revize R2) */
                fprintf(stderr, "device_request: '%s' was refused for unsaved changes, but no save error was recorded\n", r->name);
                s_current_unsaved = -1;
            }
            if (s_current_unsaved >= 0) {
                /* odmítnutí kvůli neuložitelným změnám: podklad dialogu GUI */
                st_DEVICE_REQ_UNSAVED u;
                memset(&u, 0, sizeof(u));
                u.seq = r->seq;
                u.name = r->name;
                u.fn = r->fn;
                u.args = r->args;
                u.action = (en_MEDIA_UNSAVED_ACTION) s_current_unsaved;
                (void) media_unsaved_last(&u.error);
                /* vložení, které dialog ukáže: odmítnutý zásah médium nezměnil
                 * a s_state_lock pořád držíme, takže ho nikdo jiný vyměnit nestihl */
                if (u.error.valid) u.generation = media_unsaved_generation(u.error.kind, u.error.index);
                g_mutex_lock(&s_lock);
                s_unsaved = u;
                s_unsaved_pending = true;
                g_mutex_unlock(&s_lock);
                s_current_unsaved = -1;
            }
            /* Revize stavu (state_rev.h, Z6): provedený zásah zařízení;
             * zásah jen pro data UI a zásah hostitele stav stroje nemění. Osu historie zásah
             * zařízení přeruší (replay.h, řez device_changed), zásah rec_ok ne. */
            if (!r->ui_data && !r->host)
            {
                STATE_REV_BUMP(STATE_REV_SRC_DEVICE);
                if (!r->rec_ok) replay_hist_note_cut("device_changed");
            };
        }
        g_free(r);

        g_mutex_lock(&s_lock);
        g_queue_push_tail(&s_done, res);
        while (g_queue_get_length(&s_done) > DEVICE_REQUEST_RESULTS_MAX)
            g_free(g_queue_pop_head(&s_done));
        /* Počet klesá až s výsledkem ve frontě: kdo vidí 0 čekajících,
         * najde výsledek (pokud ho mezitím nevytlačily novější). Po
         * souběžném device_request_clear() už může být 0. */
        if (g_atomic_int_get(&s_pending_count) > 0)
            g_atomic_int_add(&s_pending_count, -1);
        g_mutex_unlock(&s_lock);
    }

    g_atomic_pointer_set(&s_state_lock_owner, NULL);
    g_mutex_unlock(&s_state_lock);
}


void device_request_poll(void)
{
    if (!g_atomic_int_get(&s_pending_count)) return;
    device_request_poll_pending();
}


uint32_t device_request_current_seq(void)
{
    /* jiné vlákno než držitel zámku (poll) by četlo hodnotu bez synchronizace */
    if (!device_state_lock_held()) return 0;
    return s_current_seq;
}


void device_request_refuse_unsaved(en_MEDIA_UNSAVED_ACTION action)
{
    /* mimo funkci zásahu (příkaz MCP, start) nic: odmítnutí hlásí volající */
    if (!device_state_lock_held() || s_current_seq == 0) return;
    s_current_unsaved = (int) action;
}


bool device_request_take_unsaved(st_DEVICE_REQ_UNSAVED *out)
{
    g_mutex_lock(&s_lock);
    bool got = s_unsaved_pending;
    if (got) {
        *out = s_unsaved;
        s_unsaved_pending = false;
    }
    g_mutex_unlock(&s_lock);
    return got;
}


uint32_t device_request_submit_discard(const st_DEVICE_REQ_UNSAVED *u)
{
    if (!u || !u->fn || !u->error.valid || u->error.kind == MEDIA_UNSAVED_KIND_NONE) return 0;
    /* zahodit smí jen média, která uživatel v dialogu viděl: dřívější
     * (args.discard odmítnutého zásahu) a médium tohoto odmítnutí */
    st_DEVICE_REQ_ARGS a = u->args;
    media_unsaved_allow_add(&a.discard, u->error.kind, u->error.index, u->generation);
    return device_request_enqueue(u->name, u->fn, &a, false, false, false, true);
}


uint32_t device_request_submit_overwrite(const st_DEVICE_REQ_UNSAVED *u)
{
    if (!u || !u->fn || !u->error.valid || !u->error.file_changed) return 0;
    if (u->error.kind == MEDIA_UNSAVED_KIND_NONE) return 0;
    st_DEVICE_REQ_ARGS a = u->args;
    media_unsaved_allow_add(&a.overwrite, u->error.kind, u->error.index, u->generation);
    return device_request_enqueue(u->name, u->fn, &a, false, false, false, true);
}


bool device_request_take_result(st_DEVICE_REQ_RESULT *out)
{
    g_mutex_lock(&s_lock);
    st_DEVICE_REQ_RESULT *res = (st_DEVICE_REQ_RESULT *)g_queue_pop_head(&s_done);
    g_mutex_unlock(&s_lock);
    if (!res) return false;
    *out = *res;
    g_free(res);
    return true;
}


int device_request_pending(void)
{
    return g_atomic_int_get(&s_pending_count);
}


void device_request_clear(void)
{
    g_mutex_lock(&s_lock);
    g_queue_clear_full(&s_pending, g_free);
    g_queue_clear_full(&s_done, g_free);
    g_atomic_int_set(&s_pending_count, 0);
    s_unsaved_pending = false;
    g_mutex_unlock(&s_lock);
}


#ifdef MZTEST_HEADLESS
bool device_request_test_take_pending(const char **name, st_DEVICE_REQ_ARGS *args)
{
    g_mutex_lock(&s_lock);
    st_DEVICE_REQ *r = (st_DEVICE_REQ *)g_queue_pop_head(&s_pending);
    if (r) g_atomic_int_add(&s_pending_count, -1);
    g_mutex_unlock(&s_lock);
    if (!r) return false;
    if (name) *name = r->name;
    if (args) *args = r->args;
    g_free(r);
    return true;
}
#endif


void device_state_lock(void)
{
    g_mutex_lock(&s_state_lock);
    g_atomic_pointer_set(&s_state_lock_owner, g_thread_self());
}


void device_state_unlock(void)
{
    g_atomic_pointer_set(&s_state_lock_owner, NULL);
    g_mutex_unlock(&s_state_lock);
}


bool device_state_lock_held(void)
{
    return g_atomic_pointer_get(&s_state_lock_owner) == (gpointer)g_thread_self();
}
