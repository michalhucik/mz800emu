/**
 * @file test_dbgapi_drain_paused.c
 * @brief Výběr fronty v pauze vykoná nejvýš jeden příkaz za volání.
 *
 * Paused smyčka emulátoru vybírá frontu dbgapi (dbgapi_emu_drain_paused()).
 * Následky příkazu (krok, rozběh, řez historie po resetu) se dokončují až za
 * tímto voláním. Když klient po dokončení příkazu hned pošle další, může
 * dorazit, ještě než výběr skončí; vykonaný v témže volání by předchozí
 * příkaz předběhl: druhý krok by se ztratil (debugger_step_call(1) při
 * nastaveném kroku nic neudělá), čtení by vidělo stav před krokem a záložky
 * historie by po resetu byly ještě platné. Za běhu totéž ověřuje
 * tests/mcp/test_cmd_after_pause.py.
 *
 * Test to modeluje deterministicky: dvě vlákna zařadí příkazy, hlavní
 * vlákno (v roli emu vlákna v pauze) volá výběr. Každé volání musí vykonat
 * jeden příkaz a při vyžádaném kroku žádný.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>

#include "emulator.h"
#include "debugger/debugger.h"
#include "debugger/dbgapi_cmdrq.h"
#include "debugger/dbgapi_emu.h"
#include "debugger/dbgapi_ui.h"


/** @brief Parametr vlákna, které synchronně odešle jeden příkaz. */
typedef struct
{
    en_DBGAPI_CMD cmd;  /**< Odesílaný příkaz. */
    gint done;          /**< 1 = submit se vrátil (atomicky). */
    gint ok;            /**< Výsledek submitu (atomicky). */
} st_SUBMITTER;


/** @brief Vlákno: odešle příkaz a počká na jeho dokončení. */
static gpointer submitter_thread(gpointer user_data)
{
    st_SUBMITTER *s = (st_SUBMITTER *)user_data;
    bool ok = dbgapi_ui_submit_cmd_sync(&g_dbgapi_cmdrq_queue, s->cmd, NULL, NULL, 5000);
    g_atomic_int_set(&s->ok, ok ? 1 : 0);
    g_atomic_int_set(&s->done, 1);
    return NULL;
}


/** @brief Počet čekajících slotů ve frontě (jen pro test, čte indexy fronty pod jejím zámkem). */
static int pending_count(void)
{
    APP_MUTEX_LOCK(g_dbgapi_cmdrq_queue.queue_mutex);
    int n = (g_dbgapi_cmdrq_queue.tail - g_dbgapi_cmdrq_queue.head + DBGAPI_CMDRQ_QUEUE_SIZE)
            % DBGAPI_CMDRQ_QUEUE_SIZE;
    APP_MUTEX_UNLOCK(g_dbgapi_cmdrq_queue.queue_mutex);
    return n;
}


/** @brief Počká, až fronta obsahuje aspoň @p n slotů (nejvýš 2 s). */
static bool wait_pending(int n)
{
    for (int i = 0; i < 2000; i++)
    {
        if (pending_count() >= n) return true;
        g_usleep(1000);
    };
    return false;
}


void setUp(void)
{
    dbgapi_init(&g_dbgapi_cmdrq_queue);
    g_emulator.paused = true;
    g_debugger.step_call = 0;
}

void tearDown(void)
{
    g_debugger.step_call = 0;
    dbgapi_destroy(&g_dbgapi_cmdrq_queue);
}


/**
 * @brief Po STEP_INTO další příkaz počká na dobu po kroku.
 */
void test_drain_stops_after_step_request(void)
{
    st_SUBMITTER step = { DBGAPI_CMD_STEP_INTO, 0, 0 };
    st_SUBMITTER ping = { DBGAPI_CMD_NONE, 0, 0 };

    GThread *ts = g_thread_new("step", submitter_thread, &step);
    TEST_ASSERT_TRUE(wait_pending(1));
    GThread *tp = g_thread_new("ping", submitter_thread, &ping);
    TEST_ASSERT_TRUE(wait_pending(2));

    /* První drain: jen STEP_INTO, krok vyžádán, NONE zůstává ve frontě. */
    TEST_ASSERT_EQUAL_UINT(1, dbgapi_emu_drain_paused(&g_dbgapi_cmdrq_queue, NULL));
    TEST_ASSERT_TRUE(TEST_DEBUGGER_STEP_CALL);
    TEST_ASSERT_TRUE(dbgapi_emu_has_pending(&g_dbgapi_cmdrq_queue));
    TEST_ASSERT_EQUAL_INT(0, g_atomic_int_get(&ping.done));

    /* Vyžádaný krok ještě neproběhl: nevykoná se nic. */
    TEST_ASSERT_EQUAL_UINT(0, dbgapi_emu_drain_paused(&g_dbgapi_cmdrq_queue, NULL));
    TEST_ASSERT_EQUAL_INT(0, g_atomic_int_get(&ping.done));

    /* Krok proveden (paused smyčka po kroku shodí příznak). */
    debugger_step_call(0);
    TEST_ASSERT_EQUAL_UINT(1, dbgapi_emu_drain_paused(&g_dbgapi_cmdrq_queue, NULL));
    TEST_ASSERT_FALSE(dbgapi_emu_has_pending(&g_dbgapi_cmdrq_queue));

    g_thread_join(ts);
    g_thread_join(tp);
    TEST_ASSERT_EQUAL_INT(1, g_atomic_int_get(&step.ok));
    TEST_ASSERT_EQUAL_INT(1, g_atomic_int_get(&ping.ok));
}


/**
 * @brief I bez vyžádaného kroku vykoná jedno volání jeden příkaz.
 */
void test_drain_takes_one_command(void)
{
    st_SUBMITTER a = { DBGAPI_CMD_NONE, 0, 0 };
    st_SUBMITTER b = { DBGAPI_CMD_NONE, 0, 0 };
    GThread *ta = g_thread_new("a", submitter_thread, &a);
    TEST_ASSERT_TRUE(wait_pending(1));
    GThread *tb = g_thread_new("b", submitter_thread, &b);
    TEST_ASSERT_TRUE(wait_pending(2));

    TEST_ASSERT_EQUAL_UINT(2, dbgapi_emu_pending_count(&g_dbgapi_cmdrq_queue));
    TEST_ASSERT_EQUAL_UINT(1, dbgapi_emu_drain_paused(&g_dbgapi_cmdrq_queue, NULL));
    TEST_ASSERT_EQUAL_UINT(1, dbgapi_emu_pending_count(&g_dbgapi_cmdrq_queue));
    TEST_ASSERT_EQUAL_INT(0, g_atomic_int_get(&b.done));
    TEST_ASSERT_EQUAL_UINT(1, dbgapi_emu_drain_paused(&g_dbgapi_cmdrq_queue, NULL));
    TEST_ASSERT_EQUAL_UINT(0, dbgapi_emu_pending_count(&g_dbgapi_cmdrq_queue));
    TEST_ASSERT_EQUAL_UINT(0, dbgapi_emu_drain_paused(&g_dbgapi_cmdrq_queue, NULL));

    g_thread_join(ta);
    g_thread_join(tb);
    TEST_ASSERT_EQUAL_INT(1, g_atomic_int_get(&a.ok));
    TEST_ASSERT_EQUAL_INT(1, g_atomic_int_get(&b.ok));
}


int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();

    RUN_TEST(test_drain_stops_after_step_request);
    RUN_TEST(test_drain_takes_one_command);

    int result = UNITY_END();

    mztest_teardown();
    return result;
}
