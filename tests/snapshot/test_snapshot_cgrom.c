/**
 * @file   test_snapshot_cgrom.c
 * @brief  Testy upravené CG-ROM ve snapshotu (volitelná položka memory/cgrom_edit.bin, jádro MZ-800).
 *
 * Neupravená CG-ROM položku nemá; upravená se uloží a načtení ji obnoví; načtení snapshotu bez
 * položky úpravu zahodí. Otisk komponent pro záznam vstupů (replay_periph_components()) na
 * úpravě CG-ROM nezávisí. Položka špatné délky je chyba načtení a CG-ROM zůstane jako před ním.
 *
 * Každý test po sobě ROM uklidí (přeinstalace uloženého řádku), aby další testy binárky
 * nedostaly upravenou CG-ROM.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include "mztest.h"
#include <glib.h>
#include <string.h>

#include "emulator/snapshot/snapshot.h"
#include "emulator/snapshot/snapshot_io.h"
#include "emulator/snapshot/snapshot_mgr.h"
#include "emulator/emulator.h"
#include "emulator/replay.h"
#include "hw-generic/memory/memory.h"
#include "hw-generic/memory/rom.h"

/** @brief Jméno položky snapshotu s upravenou CG-ROM. */
#define CGROM_ENTRY "memory/cgrom_edit.bin"

/** @brief Řádek ROM nainstalovaný před testem (úklid v tearDown()). */
static st_ROM_CONFIG_ROW *s_saved_row;

void setUp(void)
{
    s_saved_row = g_rom.rom_cfg;
    g_emulator.paused = true;
}

void tearDown(void)
{
    rom_reinstall(s_saved_row);
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    g_emulator.paused = false;
}

/**
 * @brief Uloží snapshot do bufferu (test selže při chybě).
 * @param[out] size Velikost.
 * @return Buffer (g_free()).
 */
static uint8_t *save_buf(size_t *size)
{
    uint8_t *buf = NULL;
    en_SNAPSHOT_RESULT res = snapshot_save_to_buffer("cgrom test", &buf, size);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, res, snapshot_result_to_string(res));
    TEST_ASSERT_NOT_NULL(buf);
    return buf;
}

/** @brief Obsahuje snapshot v bufferu položku upravené CG-ROM? */
static bool has_entry(const uint8_t *buf, size_t size)
{
    snapshot_io_t *io = snapshot_io_open_read_buffer(buf, size);
    TEST_ASSERT_NOT_NULL(io);
    bool e = snapshot_io_entry_exists(io, CGROM_ENTRY);
    snapshot_io_close(io);
    return e;
}

/** @brief Zapíše do CG-ROM znak 41h první sady negovaný; vrátí zapsané bajty. */
static void edit_char(uint8_t out[8])
{
    for (unsigned i = 0; i < 8; i++) out[i] = (uint8_t)~g_rom.cgrom[0x208 + i];
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(0x208, out, 8));
    TEST_ASSERT_TRUE(rom_cgrom_is_modified());
}

/** @brief Neupravená CG-ROM: snapshot položku nemá. */
static void test_unmodified_has_no_entry(void)
{
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    size_t size = 0;
    uint8_t *buf = save_buf(&size);
    TEST_ASSERT_FALSE(has_entry(buf, size));
    g_free(buf);
}

/** @brief Upravená CG-ROM se uloží; po návratu úpravy ji načtení snapshotu obnoví v obou kopiích. */
static void test_modified_roundtrip(void)
{
    uint8_t data[8];
    edit_char(data);
    size_t size = 0;
    uint8_t *s1 = save_buf(&size);
    TEST_ASSERT_TRUE(has_entry(s1, size));
    rom_cgrom_revert();
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());

    en_SNAPSHOT_RESULT res = snapshot_load_from_buffer(s1, size);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, res, snapshot_result_to_string(res));
    TEST_ASSERT_TRUE(rom_cgrom_is_modified());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, &g_rom.cgrom[0x208], 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, &g_memory.ROM[ROM_SIZE_0000 + 0x208], 8);
    TEST_ASSERT_EQUAL_MEMORY(g_rom.cgrom, &g_memory.ROM[ROM_SIZE_0000], ROM_SIZE_CGROM);
    g_free(s1);
}

/** @brief Snapshot bez položky (neupravená CG-ROM) úpravu provedenou po uložení zahodí. */
static void test_load_without_entry_reverts(void)
{
    static uint8_t orig[ROM_SIZE_CGROM];
    memcpy(orig, g_rom.cgrom, ROM_SIZE_CGROM);
    size_t size = 0;
    uint8_t *s0 = save_buf(&size);
    uint8_t data[8];
    edit_char(data);

    en_SNAPSHOT_RESULT res = snapshot_load_from_buffer(s0, size);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, res, snapshot_result_to_string(res));
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    TEST_ASSERT_TRUE(g_rom.cgrom == g_rom.cgrom_orig);
    TEST_ASSERT_EQUAL_MEMORY(orig, &g_memory.ROM[ROM_SIZE_0000], ROM_SIZE_CGROM);
    g_free(s0);
}

/** @brief Zapnuto = testovací komponenta zapíše do snapshotu zkrácenou položku CG-ROM. */
static bool s_write_short_entry;

/**
 * @brief Uložení testovací komponenty: při @ref s_write_short_entry položka CG-ROM o 100 bajtech.
 *
 * Vadný snapshot vznikne normálním uložením (kontrolní součet sedí), jen s položkou špatné
 * délky; handler `memory` ji při načtení odmítne.
 */
static en_SNAPSHOT_RESULT short_entry_save(st_SNAPSHOT_CONTEXT *ctx)
{
    if (!s_write_short_entry) return SNAPSHOT_OK;
    uint8_t junk[100];
    memset(junk, 0x5A, sizeof(junk));
    return snapshot_io_write_bin(ctx->io, CGROM_ENTRY, junk, sizeof(junk));
}

/** @brief Načtení testovací komponenty: nic nečte. */
static en_SNAPSHOT_RESULT short_entry_load(st_SNAPSHOT_CONTEXT *ctx)
{
    (void)ctx;
    return SNAPSHOT_OK;
}

/**
 * @brief Položka CG-ROM špatné délky: načtení skončí chybou a stav paměti zůstane jako před ním.
 *
 * Neupravená CG-ROM (handler `memory` položku nezapíše), testovací komponenta zapíše 100 bajtů
 * pod jménem položky. Po uložení se CG-ROM upraví a změní se bajt RAM, bajt VRAM a mapa paměti;
 * načtení vrátí SNAPSHOT_ERR_CORRUPTED a nic z toho (ani úprava v obou kopiích CG-ROM) se
 * nezmění: handler položku ověří dřív, než cokoli načte.
 */
static void test_short_entry_fails(void)
{
    static bool registered;
    if (!registered) {
        TEST_ASSERT_EQUAL_INT(0, snapshot_register_component("test-cgrom-short", SNAPSHOT_PRIORITY_CONFIG,
                                                             short_entry_save, short_entry_load, false));
        registered = true;
    }
    s_write_short_entry = true;
    size_t size = 0;
    uint8_t *bad = save_buf(&size);
    s_write_short_entry = false;
    TEST_ASSERT_TRUE(has_entry(bad, size));

    uint8_t data[8];
    edit_char(data);
    /* stav, který se od uloženého liší: načtení ho nesmí změnit */
    const uint8_t old_ram = g_memory.RAM[0x1234];
    const uint8_t old_vram = g_memory.VRAM[0x0123];
    const uint8_t old_map = g_memory.map;
    g_memory.RAM[0x1234] = (uint8_t)~old_ram;
    g_memory.VRAM[0x0123] = (uint8_t)~old_vram;
    g_memory.map = (uint8_t)(old_map ^ 0x01u);

    en_SNAPSHOT_RESULT res = snapshot_load_from_buffer(bad, size);
    const uint8_t ram_after = g_memory.RAM[0x1234];
    const uint8_t vram_after = g_memory.VRAM[0x0123];
    const uint8_t map_after = g_memory.map;
    g_memory.RAM[0x1234] = old_ram;
    g_memory.VRAM[0x0123] = old_vram;
    g_memory.map = old_map;

    TEST_ASSERT_EQUAL_INT(SNAPSHOT_ERR_CORRUPTED, res);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)~old_ram, ram_after);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)~old_vram, vram_after);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(old_map ^ 0x01u), map_after);
    TEST_ASSERT_TRUE(rom_cgrom_is_modified());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, &g_rom.cgrom[0x208], 8);
    TEST_ASSERT_EQUAL_MEMORY(g_rom.cgrom, &g_memory.ROM[ROM_SIZE_0000], ROM_SIZE_CGROM);
    g_free(bad);
}

/**
 * @brief Úpravu CG-ROM vidí hash komponenty `memory`, otisk komponent záznamu vstupů ne.
 *
 * Kladná kontrola: hash komponenty `memory` (která položku úpravy ukládá) se úpravou změní,
 * takže hashování položku skutečně čte. Otisk komponent záznamu vstupů
 * (replay_periph_components()) komponentu `memory` nemá a zůstane stejný; kdyby ji někdo do
 * seznamu přidal, test selže (změnil by se otisk starších záznamů).
 */
static void test_periph_hash_ignores_cgrom(void)
{
    size_t n = 0;
    const char *const *names = replay_periph_components(&n);
    for (size_t i = 0; i < n; i++) TEST_ASSERT_NOT_EQUAL_INT(0, strcmp(names[i], "memory"));

    static const char *const mem[] = { "memory" };
    char before[65], after[65], mem_before[65], mem_after[65];
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_hash_components(names, n, before, sizeof(before)));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_hash_components(mem, 1, mem_before, sizeof(mem_before)));
    uint8_t data[8];
    edit_char(data);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_hash_components(names, n, after, sizeof(after)));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_hash_components(mem, 1, mem_after, sizeof(mem_after)));
    TEST_ASSERT_EQUAL_STRING(before, after);
    TEST_ASSERT_NOT_EQUAL_INT(0, strcmp(mem_before, mem_after));
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_unmodified_has_no_entry);
    RUN_TEST(test_modified_roundtrip);
    RUN_TEST(test_load_without_entry_reverts);
    RUN_TEST(test_periph_hash_ignores_cgrom);
    RUN_TEST(test_short_entry_fails);
    return UNITY_END();
}
