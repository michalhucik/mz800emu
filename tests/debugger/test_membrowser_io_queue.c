/**
 * @file test_membrowser_io_queue.c
 * @brief Zápis Memory Browseru jde přes CMDRQ frontu, ne přímo z UI vlákna.
 *
 * Regresní test pro souběh: emu_backend_write (membrowser_io.cpp) dřív
 * volal dbgapi_regions_write() přímo z UI vlákna, souběžně s emu vláknem
 * (u regionu LOGICAL přes memory_write_byte: MEM_W breakpointy, 8255/8253/
 * GDG na E000-E008, VRAM přes GDG write-format). Nově zápis odešle
 * příkaz DBGAPI_CMD_REGIONS_WRITE a vykoná ho emu vlákno.
 *
 * Ověřuje se přes skutečný backend z membrowser_io.cpp:
 *  - bez emu vlákna, které frontu obsluhuje, se zápis NEprovede (paměť
 *    beze změny, write_bytes vrátí -1 po timeoutu),
 *  - se simulovaným emu vláknem (dequeue + dbgapi_emu_dispatch +
 *    complete) zápis projde, emu vlákno vidí příkaz REGIONS_WRITE
 *    a data jsou v paměti.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <string.h>

#include "debugger/dbgapi_cmdrq.h"
#include "debugger/dbgapi_emu.h"
#include "debugger/dbgapi_ui.h"
#include "debugger/dbgapi_regions.h"
#include "../../src/ui-imgui/debugger/membrowser/membrowser_io.h"


/** @brief Offset v regionu RAM, kam test zapisuje (běžná RAM). */
#define TEST_OFFSET 0x4321u


/**
 * @brief Stav simulovaného emu vlákna.
 *
 * Vlákno obsluhuje frontu, dokud `stop` není nenulové, a zapamatuje si
 * vyzvednuté příkazy. Žije na zásobníku testu, test na vlákno čeká přes
 * g_thread_join.
 */
typedef struct {
    gint stop;                  /**< 1 = ukončit smyčku (atomicky). */
    gint regions_write_seen;    /**< Počet vyzvednutých REGIONS_WRITE. */
} st_FAKE_EMU;


/**
 * @brief Tělo simulovaného emu vlákna: drain fronty jako mzarch drain.
 * @param user_data st_FAKE_EMU*
 * @return NULL
 */
static gpointer fake_emu_thread(gpointer user_data)
{
    st_FAKE_EMU *fe = (st_FAKE_EMU *)user_data;
    while (!g_atomic_int_get(&fe->stop))
    {
        st_DBGAPI_CMDRQ *rq = dbgapi_emu_dequeue(&g_dbgapi_cmdrq_queue);
        if (!rq)
        {
            (void)dbgapi_emu_wait_for_cmd(&g_dbgapi_cmdrq_queue, 5);
            continue;
        };
        if ((rq->cmd & DBGAPI_CMD_MASK) == DBGAPI_CMD_REGIONS_WRITE)
            g_atomic_int_inc(&fe->regions_write_seen);
        dbgapi_emu_dispatch(rq);
        dbgapi_emu_complete(rq);
    };
    return NULL;
}


/**
 * @brief Najde region RAM a připraví na něj backend Memory Browseru.
 * @param[out] be Backend.
 * @return region_id (test selže, pokud region chybí).
 */
static int make_ram_backend(st_HEX_VIEW_BACKEND *be)
{
    st_MEMBROWSER_REGION_SNAPSHOT snap = { 0, NULL, 0 };
    membrowser_io_refresh_regions(&snap);
    int rid = membrowser_io_find_region(&snap, REGION_KIND_RAM, 0);
    membrowser_io_snapshot_release(&snap);
    TEST_ASSERT_TRUE_MESSAGE(rid >= 0, "RAM region not found");
    membrowser_io_make_emu_backend(be, rid, true);
    TEST_ASSERT_NOT_NULL(be->write_bytes);
    return rid;
}


void setUp(void)
{
    dbgapi_init(&g_dbgapi_cmdrq_queue);
}

void tearDown(void)
{
    dbgapi_destroy(&g_dbgapi_cmdrq_queue);
}


/**
 * @brief Bez emu vlákna se zápis neprovede (žádný přímý zápis z UI).
 */
void test_write_not_applied_without_emu_thread(void)
{
    st_HEX_VIEW_BACKEND be;
    int rid = make_ram_backend(&be);

    uint8_t before = 0;
    TEST_ASSERT_EQUAL_INT(1, dbgapi_regions_read(rid, TEST_OFFSET, &before, 1));
    uint8_t v = (uint8_t)(before ^ 0xA5);

    int wr = be.write_bytes(be.ctx, TEST_OFFSET, &v, 1);
    TEST_ASSERT_EQUAL_INT(-1, wr);

    uint8_t after = 0;
    TEST_ASSERT_EQUAL_INT(1, dbgapi_regions_read(rid, TEST_OFFSET, &after, 1));
    TEST_ASSERT_EQUAL_HEX8(before, after);

    /* Zrušený příkaz emu nevyzvedne. */
    TEST_ASSERT_NULL(dbgapi_emu_dequeue(&g_dbgapi_cmdrq_queue));
}


/**
 * @brief Se simulovaným emu vláknem zápis projde přes REGIONS_WRITE.
 */
void test_write_executed_by_emu_thread(void)
{
    st_HEX_VIEW_BACKEND be;
    int rid = make_ram_backend(&be);

    st_FAKE_EMU fe = { 0 };
    GThread *t = g_thread_new("fake-emu", fake_emu_thread, &fe);

    uint8_t data[3] = { 0x11, 0x22, 0x33 };
    int wr = be.write_bytes(be.ctx, TEST_OFFSET, data, sizeof(data));

    g_atomic_int_set(&fe.stop, 1);
    g_thread_join(t);

    TEST_ASSERT_EQUAL_INT(3, wr);
    TEST_ASSERT_EQUAL_INT(1, g_atomic_int_get(&fe.regions_write_seen));

    uint8_t back[3] = { 0 };
    TEST_ASSERT_EQUAL_INT(3, dbgapi_regions_read(rid, TEST_OFFSET, back, 3));
    TEST_ASSERT_EQUAL_MEMORY(data, back, 3);
}


/**
 * @brief Snapshot regionů po cizím refreshi není současný a revalidace ho obnoví.
 *
 * Buffer regionů je jeden pro modul a každý refresh ho uvolní. Okno, které
 * drží starší snapshot a čte ho mimo své kreslení (Char Inserter se ptá
 * zavřeného Memory Browseru na kurzor), četlo uvolněnou paměť.
 */
void test_snapshot_stale_after_foreign_refresh(void)
{
    st_MEMBROWSER_REGION_SNAPSHOT a = { 0, NULL };
    st_MEMBROWSER_REGION_SNAPSHOT b = { 0, NULL };

    TEST_ASSERT_FALSE_MESSAGE(membrowser_io_snapshot_is_current(&a), "empty snapshot must not be current");
    TEST_ASSERT_FALSE(membrowser_io_snapshot_is_current(NULL));

    TEST_ASSERT_TRUE(membrowser_io_refresh_regions(&a) > 0);
    TEST_ASSERT_TRUE(membrowser_io_snapshot_is_current(&a));
    TEST_ASSERT_FALSE_MESSAGE(membrowser_io_snapshot_revalidate(&a), "current snapshot must not be refreshed");

    /* cizí refresh (jiná instance okna) uvolní buffer, na který ukazuje a */
    TEST_ASSERT_TRUE(membrowser_io_refresh_regions(&b) > 0);
    TEST_ASSERT_TRUE(membrowser_io_snapshot_is_current(&b));
    TEST_ASSERT_FALSE_MESSAGE(membrowser_io_snapshot_is_current(&a), "snapshot must be stale after a foreign refresh");

    TEST_ASSERT_TRUE_MESSAGE(membrowser_io_snapshot_revalidate(&a), "stale snapshot must be refreshed");
    TEST_ASSERT_TRUE(membrowser_io_snapshot_is_current(&a));
    TEST_ASSERT_EQUAL_INT(b.count, a.count);
    TEST_ASSERT_TRUE(membrowser_io_find_region(&a, REGION_KIND_RAM, 0) >= 0);
    TEST_ASSERT_FALSE(membrowser_io_snapshot_is_current(&b));
    membrowser_io_snapshot_release(&a);
    membrowser_io_snapshot_release(&b);
}


/** @brief Počet bloků s hlídacím vzorem, které test alokuje po cizím refreshi. */
#define TEST_POISON_BLOCKS 64


/**
 * @brief V170: snapshot jedné instance zůstane čitelný i po refreshi jiné instance.
 *
 * Dřív byl buffer regionů jeden pro modul a refresh druhé instance ho
 * uvolnil; snapshot první instance pak ukazoval do uvolněné paměti. Test po
 * cizím refreshi alokuje bloky stejné velikosti s hlídacím vzorem (alokátor
 * je obsadí místem uvolněného bufferu) a ověří, že obsah snapshotu první
 * instance zůstal beze změny.
 */
void test_snapshot_survives_foreign_refresh(void)
{
    st_MEMBROWSER_REGION_SNAPSHOT a = { 0, NULL, 0 };
    st_MEMBROWSER_REGION_SNAPSHOT b = { 0, NULL, 0 };

    const int n = membrowser_io_refresh_regions(&a);
    TEST_ASSERT_TRUE(n > 0);
    const gsize sz = (gsize)n * sizeof(st_REGION_DESC);
    st_REGION_DESC *copy = (st_REGION_DESC *)g_memdup2(a.items, sz);

    /* druhá instance obnoví svůj snapshot, pak dvakrát znovu */
    TEST_ASSERT_EQUAL_INT(n, membrowser_io_refresh_regions(&b));
    TEST_ASSERT_EQUAL_INT(n, membrowser_io_refresh_regions(&b));
    TEST_ASSERT_EQUAL_INT(n, membrowser_io_refresh_regions(&b));

    void *poison[TEST_POISON_BLOCKS];
    for (int i = 0; i < TEST_POISON_BLOCKS; i++) {
        poison[i] = g_malloc(sz);
        memset(poison[i], 0xA5, sz);
    }

    TEST_ASSERT_EQUAL_INT(n, a.count);
    TEST_ASSERT_TRUE_MESSAGE(memcmp(copy, a.items, sz) == 0, "snapshot of the first instance changed after a foreign refresh");
    TEST_ASSERT_TRUE(membrowser_io_find_region(&a, REGION_KIND_RAM, 0) >= 0);

    for (int i = 0; i < TEST_POISON_BLOCKS; i++) g_free(poison[i]);
    g_free(copy);

    /* uvolnění snapshotu druhé instance první instanci nevadí */
    membrowser_io_snapshot_release(&b);
    TEST_ASSERT_NULL(b.items);
    TEST_ASSERT_EQUAL_INT(0, b.count);
    TEST_ASSERT_TRUE(membrowser_io_find_region(&a, REGION_KIND_RAM, 0) >= 0);
    membrowser_io_snapshot_release(&a);
}


/**
 * @brief V182 (hypotéza): zápis emulovaného programu do velkého regionu se v náhledu projeví.
 *
 * Regiony nad 32 KB kromě Logical Z80 a RAM (Ramdisk, PEZIK, ...) čte
 * Memory Browser přes stránkovou cache. Zápis mimo backend (emulovaný
 * program, snapshot, MCP) cache nezneplatní. Test zapíše bajt přímo
 * přes dbgapi_regions_write() (jako zápis mimo Memory Browser) a po dalším
 * obnovení snapshotu (další snímek okna) čte backendem.
 */
void test_cache_sees_foreign_write(void)
{
    st_MEMBROWSER_REGION_SNAPSHOT snap = { 0, NULL, 0 };
    const int n = membrowser_io_refresh_regions(&snap);
    int rid = -1;
    for (int i = 0; i < n; i++) {
        const st_REGION_DESC *r = &snap.items[i];
        if (rid < 0 && r->connected && r->writable && r->size > 32u * 1024u
            && r->kind != REGION_KIND_LOGICAL && r->kind != REGION_KIND_RAM) {
            rid = r->id;
        }
    }
    if (rid < 0) {
        membrowser_io_snapshot_release(&snap);
        TEST_IGNORE_MESSAGE("no cached region (over 32 KB, not Logical or RAM) in this configuration");
    }

    st_HEX_VIEW_BACKEND be;
    membrowser_io_make_emu_backend(&be, rid, false);
    const uint64_t off = 0x1234;
    uint8_t before = 0;
    TEST_ASSERT_EQUAL_INT(1, be.read_bytes(be.ctx, off, &before, 1)); /* naplní stránku cache */

    const uint8_t v = (uint8_t)(before ^ 0x5A);
    TEST_ASSERT_EQUAL_INT(1, dbgapi_regions_write(rid, (uint32_t)off, &v, 1)); /* zápis mimo Memory Browser */

    /* další snímek okna: obnovení snapshotu, pak čtení */
    membrowser_io_refresh_regions(&snap);
    uint8_t after = 0;
    TEST_ASSERT_EQUAL_INT(1, be.read_bytes(be.ctx, off, &after, 1));
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(v, after, "the hex view shows a stale byte after a write outside the Memory Browser");

    (void)dbgapi_regions_write(rid, (uint32_t)off, &before, 1);
    membrowser_io_snapshot_release(&snap);
}


int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();

    RUN_TEST(test_write_not_applied_without_emu_thread);
    RUN_TEST(test_write_executed_by_emu_thread);
    RUN_TEST(test_snapshot_stale_after_foreign_refresh);
    RUN_TEST(test_snapshot_survives_foreign_refresh);
    RUN_TEST(test_cache_sees_foreign_write);

    int result = UNITY_END();

    mztest_teardown();
    return result;
}
