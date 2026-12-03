/**
 * @file   test_rom_cgrom.c
 * @brief  Testy zápisu do CG-ROM běžícího stroje (rom_cgrom_write() a spol., jádro MZ-800).
 *
 * Ověřují invarianty z Doxygenu st_ROM: obě kopie CG-ROM (g_memory.ROM a g_rom.cgrom) se
 * shodují (I1), ukazatel g_rom.cgrom míří na původní data nebo na buffer úpravy podle obsahu
 * (I2) a původní data (vestavěné pole) se nemění (I3). Dále meze, návrat úpravy, novou
 * instalaci ROM, reset a zámek stavu zařízení.
 *
 * Každý test po sobě ROM uklidí (tearDown: přeinstalace uloženého řádku a kontrola, že
 * CG-ROM není upravená), aby další testy binárky nedostaly upravenou CG-ROM.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include "mztest.h"
#include <glib.h>
#include <string.h>

#include "hw-generic/memory/memory.h"
#include "hw-generic/memory/rom.h"
#include "hw-generic/memory/memext.h"
#include "emulator/device_request.h"
#include "mzarch/mzarch.h"

/** @brief Řádek ROM nainstalovaný před testem (úklid v tearDown()). */
static st_ROM_CONFIG_ROW *s_saved_row;

/** @brief Kopie CG-ROM pro procesor (g_memory.ROM od ROM_SIZE_0000). */
static uint8_t *cpu_cgrom(void)
{
    return &g_memory.ROM[ROM_SIZE_0000];
}

/** @brief I1: obě kopie CG-ROM se shodují. */
static void assert_i1(void)
{
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_rom.cgrom, cpu_cgrom(), ROM_SIZE_CGROM, "-- I1: both CG-ROM copies match");
}

/** @brief I2: ukazatel míří na původní data, nebo na buffer úpravy, který se od nich liší. */
static void assert_i2(void)
{
    if (g_rom.cgrom == g_rom.cgrom_orig) return;
    TEST_ASSERT_TRUE_MESSAGE(g_rom.cgrom == g_rom.cgrom_edit, "-- I2: cgrom points to cgrom_orig or cgrom_edit");
    TEST_ASSERT_TRUE_MESSAGE(memcmp(g_rom.cgrom_edit, g_rom.cgrom_orig, ROM_SIZE_CGROM) != 0, "-- I2: an edit differs from the original");
}

/** @brief Najde povolený předdefinovaný řádek ROM s jinou CG-ROM, než má @p other; NULL = není. */
static st_ROM_CONFIG_ROW *find_row_other_cgrom(const st_ROM_CONFIG_ROW *other)
{
    for (st_ROM_CONFIG_ROW *r = g_rom_config->roms; r->type != ROM_CONFIG_TYPE_NONE; r++) {
        if (r->type != ROM_CONFIG_TYPE_ROM || !r->enabled) continue;
        if (r->flags & ROM_CONFIG_FLAG_USER_DEFINED) continue;
        if (!r->rom_cgrom || r == other) continue;
        if (other && r->rom_cgrom == other->rom_cgrom) continue;
        return r;
    }
    return NULL;
}

void setUp(void)
{
    memext_disconnect();
    s_saved_row = g_rom.rom_cfg;
}

void tearDown(void)
{
    rom_reinstall(s_saved_row);
    TEST_ASSERT_FALSE_MESSAGE(rom_cgrom_is_modified(), "-- cleanup: the CG-ROM is not edited");
    assert_i1();
}

/** @brief Po instalaci ROM ukazatel míří na původní data, CG-ROM není upravená a obě kopie se shodují. */
static void test_after_install(void)
{
    TEST_ASSERT_NOT_NULL(g_rom.cgrom_orig);
    TEST_ASSERT_TRUE(g_rom.cgrom == g_rom.cgrom_orig);
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    assert_i1();
}

/** @brief Zápis 8 bajtů na 208h změní obě kopie, nic jiného; původní pole zůstane netknuté. */
static void test_write_both_copies(void)
{
    static uint8_t before[ROM_SIZE_CGROM];
    static uint8_t orig_before[ROM_SIZE_CGROM];
    memcpy(before, g_rom.cgrom, ROM_SIZE_CGROM);
    memcpy(orig_before, g_rom.cgrom_orig, ROM_SIZE_CGROM);
    const uint8_t *orig_ptr = g_rom.cgrom_orig;
    uint8_t data[8];
    for (unsigned i = 0; i < 8; i++) data[i] = (uint8_t)~before[0x208 + i];

    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(0x208, data, 8));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, &cpu_cgrom()[0x208], 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, &g_rom.cgrom[0x208], 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(before, cpu_cgrom(), 0x208);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&before[0x210], &cpu_cgrom()[0x210], ROM_SIZE_CGROM - 0x210);
    TEST_ASSERT_TRUE(rom_cgrom_is_modified());
    TEST_ASSERT_TRUE(g_rom.cgrom == g_rom.cgrom_edit);
    TEST_ASSERT_TRUE(g_rom.cgrom_orig == orig_ptr);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(orig_before, g_rom.cgrom_orig, ROM_SIZE_CGROM, "-- I3: the built-in array is untouched");
    assert_i1();
    assert_i2();
}

/** @brief Meze: zápis přes konec, mimo CG-ROM, NULL a délka 0 se odmítnou beze změny; poslední znak projde. */
static void test_write_bounds(void)
{
    static uint8_t before[ROM_SIZE_CGROM];
    memcpy(before, g_rom.cgrom, ROM_SIZE_CGROM);
    const uint8_t data[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    TEST_ASSERT_EQUAL_INT(-1, rom_cgrom_write(0x0FFC, data, 8));
    TEST_ASSERT_EQUAL_INT(-1, rom_cgrom_write(0x1000, data, 1));
    TEST_ASSERT_EQUAL_INT(-1, rom_cgrom_write(0x0100, NULL, 8));
    TEST_ASSERT_EQUAL_INT(-1, rom_cgrom_write(0x0100, data, 0));
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    TEST_ASSERT_EQUAL_MEMORY(before, cpu_cgrom(), ROM_SIZE_CGROM);
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(0x0FF8, data, 8));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, &cpu_cgrom()[0x0FF8], 8);
    assert_i1();
    assert_i2();
}

/** @brief Zápis původních bajtů zpět vrátí ukazatel na původní data (I2). */
static void test_write_back_original(void)
{
    uint8_t orig[8], data[8];
    memcpy(orig, &g_rom.cgrom[0x300], 8);
    for (unsigned i = 0; i < 8; i++) data[i] = (uint8_t)(orig[i] ^ 0x5A);
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(0x300, data, 8));
    TEST_ASSERT_TRUE(rom_cgrom_is_modified());
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(0x300, orig, 8));
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    TEST_ASSERT_TRUE(g_rom.cgrom == g_rom.cgrom_orig);
    assert_i1();
}

/** @brief rom_cgrom_revert() po dvou zápisech vrátí původní obsah obou kopií; druhé volání nic nezmění. */
static void test_revert(void)
{
    static uint8_t before[ROM_SIZE_CGROM];
    memcpy(before, g_rom.cgrom, ROM_SIZE_CGROM);
    const uint8_t a[4] = { 0xAA, 0x55, 0xAA, 0x55 };
    const uint8_t b[4] = { 0x0F, 0xF0, 0x0F, 0xF0 };
    TEST_ASSERT_EQUAL_INT(4, rom_cgrom_write(0x010, a, 4));
    TEST_ASSERT_EQUAL_INT(4, rom_cgrom_write(0x810, b, 4));
    rom_cgrom_revert();
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    TEST_ASSERT_TRUE(g_rom.cgrom == g_rom.cgrom_orig);
    TEST_ASSERT_EQUAL_MEMORY(before, cpu_cgrom(), ROM_SIZE_CGROM);
    rom_cgrom_revert();
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    assert_i1();
}

/** @brief rom_cgrom_original_copy() po zápisu vrací původní bajty, ne upravené. */
static void test_original_copy(void)
{
    static uint8_t before[ROM_SIZE_CGROM];
    static uint8_t out[ROM_SIZE_CGROM];
    memcpy(before, g_rom.cgrom, ROM_SIZE_CGROM);
    uint8_t data[8];
    for (unsigned i = 0; i < 8; i++) data[i] = (uint8_t)~before[0x40 + i];
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(0x40, data, 8));
    rom_cgrom_original_copy(out);
    TEST_ASSERT_EQUAL_MEMORY(before, out, ROM_SIZE_CGROM);
}

/** @brief Nová instalace ROM úpravu zahodí; jiný řádek nastaví cgrom_orig na své pole a pole původního řádku zůstane netknuté. */
static void test_reinstall_drops_edit(void)
{
    const uint8_t data[8] = { 0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81 };
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(0x208, data, 8));
    rom_reinstall(g_rom.rom_cfg);
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    assert_i1();
    assert_i2();

    st_ROM_CONFIG_ROW *cur = g_rom.rom_cfg;
    st_ROM_CONFIG_ROW *other = find_row_other_cgrom(cur);
    if (!other) TEST_IGNORE_MESSAGE("no other predefined ROM with its own CG-ROM in this build");
    static uint8_t cur_array[ROM_SIZE_CGROM];
    memcpy(cur_array, cur->rom_cgrom, ROM_SIZE_CGROM);
    rom_reinstall(other);
    TEST_ASSERT_TRUE(g_rom.cgrom_orig == (uint8_t *)other->rom_cgrom);
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(0x208, data, 8));
    TEST_ASSERT_TRUE(rom_cgrom_is_modified());
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(cur_array, cur->rom_cgrom, ROM_SIZE_CGROM, "-- the array of the previous ROM is untouched");
    assert_i1();
}

/** @brief Reset stroje úpravu nezmění (reset ROM nepřepisuje). */
static void test_reset_keeps_edit(void)
{
    uint8_t data[8];
    for (unsigned i = 0; i < 8; i++) data[i] = (uint8_t)~g_rom.cgrom[0x500 + i];
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(0x500, data, 8));
    mzarch_main_reset_now();
    TEST_ASSERT_TRUE(rom_cgrom_is_modified());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, &cpu_cgrom()[0x500], 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, &g_rom.cgrom[0x500], 8);
    assert_i1();
}

/** @brief rom_monitor_copy() vrací zdroj dolní a horní ROM (ne paměť ROM s případným patchem). */
static void test_monitor_copy(void)
{
    static uint8_t lower[ROM_SIZE_0000];
    static uint8_t upper[ROM_SIZE_E000];
    rom_monitor_copy(lower, upper);
    TEST_ASSERT_EQUAL_MEMORY(g_rom.mz700rom, lower, ROM_SIZE_0000);
    if (g_rom.mz800rom) {
        TEST_ASSERT_EQUAL_MEMORY(g_rom.mz800rom, upper, ROM_SIZE_E000);
    } else {
        for (unsigned i = 0; i < ROM_SIZE_E000; i++) TEST_ASSERT_EQUAL_HEX8(0xFF, upper[i]);
    }
    /* patch jen v paměti ROM se do kopie nedostane */
    const uint8_t keep = g_memory.ROM[0x04D8];
    g_memory.ROM[0x04D8] = (uint8_t)~g_rom.mz700rom[0x04D8];
    rom_monitor_copy(lower, upper);
    TEST_ASSERT_EQUAL_HEX8(g_rom.mz700rom[0x04D8], lower[0x04D8]);
    g_memory.ROM[0x04D8] = keep;
}

/** @brief Zámek: bez drženého zámku si ho funkce vezme a pustí; s drženým neuvázne a nechá ho držený. */
static void test_lock(void)
{
    const uint8_t data[2] = { 0x11, 0x22 };
    TEST_ASSERT_FALSE(device_state_lock_held());
    TEST_ASSERT_EQUAL_INT(2, rom_cgrom_write(0x600, data, 2));
    TEST_ASSERT_FALSE(device_state_lock_held());
    device_state_lock();
    TEST_ASSERT_EQUAL_INT(2, rom_cgrom_write(0x602, data, 2));
    rom_cgrom_revert();
    TEST_ASSERT_TRUE(device_state_lock_held());
    device_state_unlock();
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
}

/** @brief Zápis z druhého vlákna do testu test_lock_held_during_write() dokončen (1). */
static gint s_writer_done;

/** @brief Vlákno, které zapíše 2 bajty do CG-ROM na offset 604h a nastaví @ref s_writer_done. */
static gpointer lock_writer(gpointer unused)
{
    (void)unused;
    static const uint8_t data[2] = { 0x33, 0x44 };
    (void)rom_cgrom_write(0x604, data, 2);
    g_atomic_int_set(&s_writer_done, 1);
    return NULL;
}

/**
 * @brief Zápis bez drženého zámku si zámek bere: dokud ho drží jiné vlákno, zápis čeká.
 *
 * Hlavní vlákno drží device_state_lock(), druhé vlákno volá rom_cgrom_write(). Po 200 ms nesmí
 * být zápis hotový ani vidět v paměti ROM; po puštění zámku doběhne. Zápis, který by zámek
 * nebral, by doběhl hned (test by selhal); opačný případ (pomalé vlákno) test jen oslabí.
 */
static void test_lock_held_during_write(void)
{
    const uint8_t before0 = cpu_cgrom()[0x604];
    const uint8_t before1 = cpu_cgrom()[0x605];
    g_atomic_int_set(&s_writer_done, 0);
    device_state_lock();
    GThread *th = g_thread_new("cgrom-writer", lock_writer, NULL);
    g_usleep(200000);
    const gint done_locked = g_atomic_int_get(&s_writer_done);
    const uint8_t b0 = cpu_cgrom()[0x604];
    const uint8_t b1 = cpu_cgrom()[0x605];
    device_state_unlock();
    g_thread_join(th);

    TEST_ASSERT_EQUAL_INT(0, done_locked);
    TEST_ASSERT_EQUAL_HEX8(before0, b0);
    TEST_ASSERT_EQUAL_HEX8(before1, b1);
    TEST_ASSERT_EQUAL_INT(1, g_atomic_int_get(&s_writer_done));
    TEST_ASSERT_EQUAL_HEX8(0x33, cpu_cgrom()[0x604]);
    TEST_ASSERT_EQUAL_HEX8(0x44, cpu_cgrom()[0x605]);
    assert_i1();
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_after_install);
    RUN_TEST(test_write_both_copies);
    RUN_TEST(test_write_bounds);
    RUN_TEST(test_write_back_original);
    RUN_TEST(test_revert);
    RUN_TEST(test_original_copy);
    RUN_TEST(test_reinstall_drops_edit);
    RUN_TEST(test_reset_keeps_edit);
    RUN_TEST(test_monitor_copy);
    RUN_TEST(test_lock);
    RUN_TEST(test_lock_held_during_write);
    return UNITY_END();
}
