/**
 * @file test_snapshot_checkpoint.c
 * @brief Unit testy surového checkpointu v paměti (krok zpět, záznam vstupů).
 *
 * Testuje: snapshot_io_open_write_raw / close_to_raw / open_read_raw,
 *          snapshot_raw_free, sdílení stránek velkých položek se základem
 *          (čítač bajtů stránek), snapshot_checkpoint_save /
 *          snapshot_checkpoint_load / snapshot_checkpoint_has_framebuffer.
 *
 * Pokrývá:
 *   - zápis a čtení malé i stránkované položky, read_bin_into, chybějící
 *     položka, entry_exists, zahození rozpracovaného obrazu;
 *   - stránka shodná se základem se sdílí, změněná se kopíruje; čítač
 *     bajtů stránek sedí po uvolnění v libovolném pořadí;
 *   - checkpoint obnoví RAM, VRAM a registry; uložení stav nemění
 *     (hash částí stavu před a po); bez pauzy se neuloží ani nenačte;
 *   - checkpoint bez framebufferu framebuffer při načtení nemění;
 *   - obraz bez hlavičky se odmítne.
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <string.h>

#include "emulator/snapshot/snapshot.h"
#include "emulator/snapshot/snapshot_io.h"
#include "emulator/snapshot/snapshot_mgr.h"
#include "emulator/emulator.h"
#include "emulator/state_hash.h"
#include "hw-generic/memory/memory.h"
#include "hw-generic/gdg/framebuffer.h"

void setUp(void) { }
void tearDown(void) { g_emulator.paused = false; }


/* ================================================================
 * Surový backend snapshot_io
 * ================================================================ */

/** @test Malá i stránkovaná položka, read_bin_into, chybějící položka, entry_exists. */
void test_raw_write_read(void)
{
    uint8_t small[5] = { 1, 2, 3, 4, 5 };
    size_t big_size = 3u * SNAPSHOT_RAW_PAGE_SIZE + 100u + SNAPSHOT_RAW_PAGED_MIN;
    uint8_t *big = g_malloc(big_size);
    for (size_t i = 0; i < big_size; i++) big[i] = (uint8_t)(i * 7u + 3u);

    snapshot_io_t *io = snapshot_io_open_write_raw(NULL, NULL);
    TEST_ASSERT_NOT_NULL(io);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_bin(io, "a/small.bin", small, sizeof(small)));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_bin(io, "a/big.bin", big, big_size));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_xml(io, "a/x.xml", "<x/>"));
    st_SNAPSHOT_RAW *raw = NULL;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_close_to_raw(io, &raw));
    TEST_ASSERT_NOT_NULL(raw);
    TEST_ASSERT_EQUAL_size_t(sizeof(small) + big_size + 4u, snapshot_raw_logical_bytes(raw));

    snapshot_io_t *rd = snapshot_io_open_read_raw(raw);
    uint8_t *data = NULL;
    size_t size = 0;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_bin(rd, "a/small.bin", &data, &size));
    TEST_ASSERT_EQUAL_size_t(sizeof(small), size);
    TEST_ASSERT_EQUAL_MEMORY(small, data, sizeof(small));
    g_free(data);
    uint8_t *into = g_malloc(big_size);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_bin_into(rd, "a/big.bin", into, big_size));
    TEST_ASSERT_EQUAL_MEMORY(big, into, big_size);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_ERR_CORRUPTED, snapshot_io_read_bin_into(rd, "a/big.bin", into, big_size - 1));
    char *xml = NULL;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_xml(rd, "a/x.xml", &xml));
    TEST_ASSERT_EQUAL_STRING("<x/>", xml);
    g_free(xml);
    TEST_ASSERT_TRUE(snapshot_io_entry_exists(rd, "a/big.bin"));
    TEST_ASSERT_FALSE(snapshot_io_entry_exists(rd, "a/none.bin"));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_ERR_MISSING_FILE, snapshot_io_read_bin(rd, "a/none.bin", &data, &size));
    TEST_ASSERT_NULL(snapshot_io_compute_checksum(rd));
    snapshot_io_close(rd);

    /* rozpracovaný obraz zavřený bez close_to_raw se zahodí (bez úniku) */
    io = snapshot_io_open_write_raw(raw, NULL);
    snapshot_io_write_bin(io, "a/small.bin", small, sizeof(small));
    snapshot_io_close(io);

    snapshot_raw_free(raw);
    g_free(into);
    g_free(big);
}


/** @test Sdílení stránek se základem a čítač bajtů stránek. */
void test_raw_page_sharing(void)
{
    const size_t n = 8u * SNAPSHOT_RAW_PAGE_SIZE;
    uint8_t *big = g_malloc0(n);
    size_t page_bytes = 0;

    snapshot_io_t *io = snapshot_io_open_write_raw(NULL, &page_bytes);
    snapshot_io_write_bin(io, "m.bin", big, n);
    st_SNAPSHOT_RAW *a = NULL;
    snapshot_io_close_to_raw(io, &a);
    TEST_ASSERT_EQUAL_UINT(8, snapshot_raw_new_pages(a));
    TEST_ASSERT_EQUAL_size_t(n, page_bytes);

    /* beze změny: všechny stránky sdílené */
    io = snapshot_io_open_write_raw(a, &page_bytes);
    snapshot_io_write_bin(io, "m.bin", big, n);
    st_SNAPSHOT_RAW *b = NULL;
    snapshot_io_close_to_raw(io, &b);
    TEST_ASSERT_EQUAL_UINT(0, snapshot_raw_new_pages(b));
    TEST_ASSERT_EQUAL_size_t(n, page_bytes);

    /* změna jednoho bajtu ve stránce 5: jedna nová stránka */
    big[5u * SNAPSHOT_RAW_PAGE_SIZE + 17u] = 0x55;
    io = snapshot_io_open_write_raw(b, &page_bytes);
    snapshot_io_write_bin(io, "m.bin", big, n);
    st_SNAPSHOT_RAW *c = NULL;
    snapshot_io_close_to_raw(io, &c);
    TEST_ASSERT_EQUAL_UINT(1, snapshot_raw_new_pages(c));
    TEST_ASSERT_EQUAL_size_t(n + SNAPSHOT_RAW_PAGE_SIZE, page_bytes);

    /* jiný čítač: se základem se nesdílí */
    size_t other = 0;
    io = snapshot_io_open_write_raw(c, &other);
    snapshot_io_write_bin(io, "m.bin", big, n);
    st_SNAPSHOT_RAW *d = NULL;
    snapshot_io_close_to_raw(io, &d);
    TEST_ASSERT_EQUAL_UINT(8, snapshot_raw_new_pages(d));
    TEST_ASSERT_EQUAL_size_t(n, other);
    snapshot_raw_free(d);
    TEST_ASSERT_EQUAL_size_t(0, other);

    /* obsah c i po uvolnění základů */
    snapshot_raw_free(a);
    TEST_ASSERT_EQUAL_size_t(n + SNAPSHOT_RAW_PAGE_SIZE, page_bytes);
    snapshot_raw_free(b);
    TEST_ASSERT_EQUAL_size_t(n, page_bytes);
    snapshot_io_t *rd = snapshot_io_open_read_raw(c);
    uint8_t *back = g_malloc(n);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_bin_into(rd, "m.bin", back, n));
    TEST_ASSERT_EQUAL_MEMORY(big, back, n);
    snapshot_io_close(rd);
    snapshot_raw_free(c);
    TEST_ASSERT_EQUAL_size_t(0, page_bytes);
    g_free(back);
    g_free(big);
}


/* ================================================================
 * snapshot_checkpoint_save / _load
 * ================================================================ */

/** @brief Otisk částí stavu, které checkpoint musí obnovit (RAM, VRAM, CPU). */
static void machine_fingerprint(char out[3][65])
{
    TEST_ASSERT_TRUE(state_hash_part(STATE_HASH_RAM, out[0]));
    TEST_ASSERT_TRUE(state_hash_part(STATE_HASH_VRAM, out[1]));
    TEST_ASSERT_TRUE(state_hash_part(STATE_HASH_CPU, out[2]));
}


/** @test Checkpoint obnoví RAM, VRAM a registry; uložení stav nemění. */
void test_ckpt_roundtrip(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    for (int i = 0; i < 512; i++) g_memory.RAM[0x2000 + i] = (uint8_t)(i * 13);
    g_emulator.paused = true;

    char before[3][65], after_save[3][65], after_load[3][65];
    machine_fingerprint(before);
    size_t page_bytes = 0;
    st_SNAPSHOT_RAW *raw = NULL;
    en_SNAPSHOT_RESULT r = snapshot_checkpoint_save(SNAPSHOT_CKPT_F_NONE, NULL, &page_bytes, &raw);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, r, snapshot_result_to_string(r));
    TEST_ASSERT_TRUE(snapshot_checkpoint_has_framebuffer(raw));
    TEST_ASSERT_TRUE(page_bytes > 0);
    machine_fingerprint(after_save);
    for (int k = 0; k < 3; k++) TEST_ASSERT_EQUAL_STRING(before[k], after_save[k]);

    memset(&g_memory.RAM[0x2000], 0xA5, 512);
    r = snapshot_checkpoint_load(raw, SNAPSHOT_LOAD_F_NONE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, r, snapshot_result_to_string(r));
    machine_fingerprint(after_load);
    for (int k = 0; k < 3; k++) TEST_ASSERT_EQUAL_STRING(before[k], after_load[k]);

    /* druhý checkpoint téhož stavu sdílí všechny stránky */
    st_SNAPSHOT_RAW *raw2 = NULL;
    size_t pb = page_bytes;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_checkpoint_save(SNAPSHOT_CKPT_F_NONE, raw, &page_bytes, &raw2));
    TEST_ASSERT_EQUAL_UINT(0, snapshot_raw_new_pages(raw2));
    TEST_ASSERT_EQUAL_size_t(pb, page_bytes);

    snapshot_raw_free(raw2);
    snapshot_raw_free(raw);
    TEST_ASSERT_EQUAL_size_t(0, page_bytes);
}


/** @test Bez pauzy (a mimo safe-point) se checkpoint neuloží ani nenačte; NULL a obraz bez hlavičky. */
void test_ckpt_refusals(void)
{
    st_SNAPSHOT_RAW *raw = NULL;
    g_emulator.paused = false;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_ERR_NOT_PAUSED, snapshot_checkpoint_save(SNAPSHOT_CKPT_F_NONE, NULL, NULL, &raw));
    TEST_ASSERT_NULL(raw);
    g_emulator.paused = true;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_checkpoint_save(SNAPSHOT_CKPT_F_NONE, NULL, NULL, &raw));
    g_emulator.paused = false;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_ERR_NOT_PAUSED, snapshot_checkpoint_load(raw, SNAPSHOT_LOAD_F_NONE));
    g_emulator.paused = true;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_ERR_IO, snapshot_checkpoint_load(NULL, SNAPSHOT_LOAD_F_NONE));
    snapshot_raw_free(raw);

    /* obraz bez hlavičky checkpointu */
    snapshot_io_t *io = snapshot_io_open_write_raw(NULL, NULL);
    uint8_t one = 1;
    snapshot_io_write_bin(io, "x.bin", &one, 1);
    st_SNAPSHOT_RAW *junk = NULL;
    snapshot_io_close_to_raw(io, &junk);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_ERR_CORRUPTED, snapshot_checkpoint_load(junk, SNAPSHOT_LOAD_F_NONE));
    TEST_ASSERT_FALSE(snapshot_checkpoint_has_framebuffer(junk));
    snapshot_raw_free(junk);
}


/** @test Checkpoint bez framebufferu: framebuffer se při načtení nemění, ostatní stav ano. */
void test_ckpt_without_framebuffer(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    g_emulator.paused = true;
    g_memory.RAM[0x2345] = 0x11;
    st_SNAPSHOT_RAW *raw = NULL;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_checkpoint_save(SNAPSHOT_CKPT_F_NO_FRAMEBUFFER, NULL, NULL, &raw));
    TEST_ASSERT_FALSE(snapshot_checkpoint_has_framebuffer(raw));

    g_memory.RAM[0x2345] = 0x22;
    g_framebuffer.pixels[0] = 0x0F;
    g_framebuffer.pixels[1] = 0x0E;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_checkpoint_load(raw, SNAPSHOT_LOAD_F_NO_SCREEN_REFRESH));
    TEST_ASSERT_EQUAL_HEX8(0x11, g_memory.RAM[0x2345]);
    TEST_ASSERT_EQUAL_HEX8(0x0F, g_framebuffer.pixels[0]);
    TEST_ASSERT_EQUAL_HEX8(0x0E, g_framebuffer.pixels[1]);
    snapshot_raw_free(raw);
}


int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_raw_write_read);
    RUN_TEST(test_raw_page_sharing);
    RUN_TEST(test_ckpt_roundtrip);
    RUN_TEST(test_ckpt_refusals);
    RUN_TEST(test_ckpt_without_framebuffer);
    int result = UNITY_END();
    mztest_teardown();
    return result;
}
