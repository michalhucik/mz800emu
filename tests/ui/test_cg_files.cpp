/**
 * @file   test_cg_files.cpp
 * @brief  Testy uložení a načtení sady znaků okna Character Generator (binární data, MZF, arch PNG) a exportu ASM a hex bez okna systému.
 *
 * Testy se překládají s MZARCH=800 a linkují skutečné jádro MZ-800: načtení zapisuje přes
 * lepidlo okna do skutečné CG-RAM (g_memory.VRAM). Souborové dialogy v testu nejsou; cestu
 * tlačítek zkoušejí háčky cg_view_ui_test_chars_load(), cg_view_ui_test_chars_save(),
 * cg_view_ui_test_load_open() a cg_view_ui_test_export_text(). Soubory skládá test v paměti. Snímek MZ-700 skládá test
 * ručně a zápis nahrazuje háčkem cg_window_test_write_override().
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <string.h>

/* glib.h dřív než hlavičky jádra: ty ji vkládají uvnitř extern "C" (šablony C++ v glib) */
#include <glib.h>
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "emulator/cfgmain.h"
#include "emulator/debugger/cg/cg_file.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/debugger/png_encode.h"
#include "emulator/hw-generic/memory/memory.h"
#include "libs/cfgfile/cfgelement.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"

#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

#include "cg_test_util.h"

void setUp(void)
{
    cw_test_setup();
}

void tearDown(void)
{
    cg_window_test_write_override(NULL);
    cg_window_test_write_fail_from(0);
    cw_test_teardown();
}

/* ================================================================
 * Pomocníci
 * ================================================================ */

/** @brief Data souboru testu: bajt i má hodnotu (i * 7 + seed) & 0FFh. */
static void fill_pattern(uint8_t *p, size_t n, uint8_t seed)
{
    for (size_t i = 0; i < n; i++) p[i] = (uint8_t)((i * 7u + seed) & 0xFFu);
}

/** @brief Bitově obrácený bajt. */
static uint8_t rev8(uint8_t b)
{
    uint8_t r = 0;
    for (int i = 0; i < 8; i++)
        if (b & (1u << i)) r |= (uint8_t)(0x80u >> i);
    return r;
}

/** @brief Volby načtení In file order (bez MZF). */
static st_CG_TEST_LOAD lin(uint32_t pos, unsigned count, unsigned to, bool bit7)
{
    st_CG_TEST_LOAD o;
    memset(&o, 0, sizeof(o));
    o.pos = pos;
    o.count = count;
    o.to = to;
    o.map = CG_FILE_MAP_LINEAR;
    o.bit7 = bit7;
    return o;
}

/** @brief Hlavička MZF (128 B) s fsize, fstrt a fexec, za ní tělo. */
static void mzf_header(uint8_t *p, uint16_t fsize, uint16_t fstrt, uint16_t fexec)
{
    memset(p, 0, 128);
    p[0] = 0x01;
    memcpy(p + 1, "CHARGEN\r", 8);
    p[0x12] = (uint8_t)fsize;
    p[0x13] = (uint8_t)(fsize >> 8);
    p[0x14] = (uint8_t)fstrt;
    p[0x15] = (uint8_t)(fstrt >> 8);
    p[0x16] = (uint8_t)fexec;
    p[0x17] = (uint8_t)(fexec >> 8);
}

/** @brief CRC-32 bloku PNG (polynom EDB88320h). */
static uint32_t png_crc32(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c ^ 0xFFFFFFFFu;
}

/**
 * @brief Šířka aktivního okna, jehož jméno obsahuje @p id_part.
 * @param id_part Část jména okna (stabilní ID modálu, např. "###cg_chars_load_dlg").
 * @return Šířka v px; 0 = okno není aktivní.
 */
static float modal_width(const char *id_part)
{
    for (ImGuiWindow *w : GImGui->Windows)
        if (w->Active && strstr(w->Name, id_part)) return w->Size.x;
    return 0.0f;
}

/* ================================================================
 * Uložení
 * ================================================================ */

/** @brief Save Binary celé CG-RAM, s pořadím bit 7, rozsah sady 2, ze CG-ROM a PNG s IHDR 256 x 128. */
static void test_save_binary_and_png(void)
{
    cw_frames(2);
    size_t len = 0;
    uint8_t *d = cg_view_ui_test_chars_save(0, 0, 512, false, &len);
    TEST_ASSERT_NOT_NULL(d);
    TEST_ASSERT_EQUAL_UINT(4096, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(g_memory.VRAM, d, 4096);
    g_free(d);

    d = cg_view_ui_test_chars_save(0, 0, 512, true, &len);
    TEST_ASSERT_NOT_NULL(d);
    for (unsigned i = 0; i < 4096; i++) TEST_ASSERT_EQUAL_HEX8(rev8(g_memory.VRAM[i]), d[i]);
    g_free(d);

    d = cg_view_ui_test_chars_save(0, 256, 256, false, &len);
    TEST_ASSERT_NOT_NULL(d);
    TEST_ASSERT_EQUAL_UINT(2048, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_memory.VRAM[0x800], d, 2048);
    g_free(d);

    TEST_ASSERT_NULL(cg_view_ui_test_chars_save(0, 511, 2, false, &len));

    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    d = cg_view_ui_test_chars_save(0, 0, 512, false, &len);
    TEST_ASSERT_NOT_NULL_MESSAGE(d, "-- the CG-ROM can be saved");
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_memory.ROM[0x1000], d, 4096);
    g_free(d);

    d = cg_view_ui_test_chars_save(1, 0, 0, false, &len);
    TEST_ASSERT_NOT_NULL(d);
    TEST_ASSERT_TRUE(len > 33);
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    TEST_ASSERT_EQUAL_MEMORY(sig, d, 8);
    TEST_ASSERT_EQUAL_MEMORY("IHDR", d + 12, 4);
    TEST_ASSERT_EQUAL_UINT(256, ((unsigned)d[18] << 8) | d[19]);
    TEST_ASSERT_EQUAL_UINT(128, ((unsigned)d[22] << 8) | d[23]);
    g_free(d);
}

/** @brief Tlačítko Save characters otevře modál (drží šířku), Esc ho zavře a okno zůstane otevřené. */
static void test_save_modal_open_escape(void)
{
    cw_frames(3);
    cw_click_mark("cg.chars_save");
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_save_open);
    const float w0 = modal_width("###cg_chars_save_dlg");
    TEST_ASSERT_TRUE(w0 > 0.0f);
    cw_frames(4);
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(w0, modal_width("###cg_chars_save_dlg"), "-- the auto-sized modal keeps its width");
    cw_escape();
    TEST_ASSERT_FALSE(t->chars_save_open);
    TEST_ASSERT_TRUE(s_cw_open);
}

/* ================================================================
 * Načtení binárních dat
 * ================================================================ */

/** @brief Load 4096 B do CG-RAM: data v paměti, jeden zápis, jeden krok undo; Ctrl+Z vrátí celé CG-RAM. */
static void test_load_whole_cgram_undo(void)
{
    static uint8_t orig[4096], file[4096];
    memcpy(orig, g_memory.VRAM, sizeof(orig));
    fill_pattern(file, sizeof(file), 3);
    cw_frames(2);
    const unsigned calls = cg_window_test_write_calls();
    const st_CG_TEST_LOAD o = lin(0, 512, 0, false);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(file, g_memory.VRAM, 4096);
    TEST_ASSERT_EQUAL_UINT(calls + 1u, cg_window_test_write_calls());
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_EQUAL_STRING("Characters loaded: 512.", t->status_text);
    cw_focus_sheet_at(0, 0);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, g_memory.VRAM, 4096);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
}

/** @brief Load 2048 B s to = 256: sada 1 beze změny, sada 2 = data; s bit 7 jsou bajty obrácené. */
static void test_load_set2_and_bit7(void)
{
    static uint8_t orig[4096], file[2048];
    memcpy(orig, g_memory.VRAM, sizeof(orig));
    fill_pattern(file, sizeof(file), 11);
    cw_frames(2);
    st_CG_TEST_LOAD o = lin(0, 256, 256, false);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, g_memory.VRAM, 2048);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(file, &g_memory.VRAM[0x800], 2048);

    o = lin(0, 256, 0, true);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    for (unsigned i = 0; i < 2048; i++) TEST_ASSERT_EQUAL_HEX8(rev8(file[i]), g_memory.VRAM[i]);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, cg_view_ui_opts()->file_bit7, "-- the bit order of a loaded file is remembered");
}

/** @brief Load dat shodných s CG-RAM: žádný zápis, žádný krok undo, zpráva ve stavovém řádku. */
static void test_load_same_data(void)
{
    static uint8_t file[4096];
    memcpy(file, g_memory.VRAM, sizeof(file));
    cw_frames(2);
    const unsigned calls = cg_window_test_write_calls();
    const st_CG_TEST_LOAD o = lin(0, 512, 0, false);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_STRING("The characters already match the file.", t->status_text);
}

/** @brief Chyby voleb: počet nad data = COUNT, cíl mimo = RANGE; paměť beze změny a modál Load Failed. */
static void test_load_option_errors(void)
{
    static uint8_t orig[4096], file[2048];
    memcpy(orig, g_memory.VRAM, sizeof(orig));
    fill_pattern(file, sizeof(file), 5);
    cw_frames(2);
    st_CG_TEST_LOAD o = lin(0, 300, 0, false);
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_COUNT, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    o = lin(0, 256, 257, false);
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_RANGE, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, g_memory.VRAM, 4096);
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_EQUAL_STRING("The characters do not fit into the target.", t->chars_error);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
}

/** @brief Surový zdroj (jen ke čtení): načtení -3 a editace zakázaná (2); při Freeze také -3; důvod je vždy ve stavovém řádku. */
static void test_load_blocked(void)
{
    static uint8_t file[4096];
    fill_pattern(file, sizeof(file), 1);
    const st_CG_TEST_LOAD o = lin(0, 512, 0, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    st_CG_VIEW_OPTS *op = cg_view_ui_opts();
    op->source = CG_SOURCE_RAW;
    op->raw_kind = (int)REGION_KIND_RAM;
    op->raw_sub_id = 0;
    op->raw_offset = 0;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_RAW, t->source);
    TEST_ASSERT_EQUAL_INT(2, t->edit_blocked);
    TEST_ASSERT_EQUAL_INT(-3, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    TEST_ASSERT_EQUAL_STRING("This source is read-only.", t->status_text);
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cw_frames(2);
    cw_click_mark("cg.freeze");
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(3, t->edit_blocked);
    TEST_ASSERT_EQUAL_INT(-3, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    TEST_ASSERT_EQUAL_STRING("Unfreeze the view to edit.", t->status_text);
    TEST_ASSERT_EQUAL_UINT(0, cg_window_test_write_calls());
}

/** @brief Zápis do stroje selže: -2, paměť beze změny, žádný krok undo. */
static void test_load_write_fails(void)
{
    static uint8_t orig[4096], file[4096];
    memcpy(orig, g_memory.VRAM, sizeof(orig));
    fill_pattern(file, sizeof(file), 9);
    cw_frames(2);
    cg_window_test_write_fail_from(1);
    const st_CG_TEST_LOAD o = lin(0, 512, 0, false);
    TEST_ASSERT_EQUAL_INT(-2, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    cg_window_test_write_fail_from(0);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, g_memory.VRAM, 4096);
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(0, cg_view_ui_test_state()->undo_count);
}

/** @brief MZF: adresa 1200h načte tělo od začátku, 1100h = MZF_ADDR, soubor 100 B = MZF_HEADER. */
static void test_load_mzf(void)
{
    static uint8_t file[128 + 4096];
    mzf_header(file, 0x1000, 0x1200, 0x1200);
    fill_pattern(file + 128, 4096, 21);
    cw_frames(2);
    st_CG_TEST_LOAD o = lin(0x1200, 512, 0, false);
    o.mzf = true;
    o.by_address = true;
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(file + 128, g_memory.VRAM, 4096);
    o.pos = 0x1100;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_MZF_ADDR, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    o.by_address = false;
    o.pos = 0;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_MZF_HEADER, cg_view_ui_test_chars_load(file, 100, &o));
}

/* ================================================================
 * Modál Load Characters
 * ================================================================ */

/**
 * @brief Modál nad daty: 512 znaků, přepnutí pořadí bitů změní náhled a ne paměť, +1 dá 511 znaků
 *        a upozornění na zbytek; přípona .mzf s platnou hlavičkou čte tělo MZF, .bin celý soubor.
 */
static void test_load_modal(void)
{
    static uint8_t orig[4096], file[4096];
    memcpy(orig, g_memory.VRAM, sizeof(orig));
    memset(file, 0, sizeof(file));
    file[0] = 0x01;
    cw_frames(2);
    cg_view_ui_test_load_open(file, sizeof(file), "font.bin");
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_load_open);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, t->load_err);
    TEST_ASSERT_EQUAL_UINT(512, t->load_n);
    TEST_ASSERT_EQUAL_UINT(512, t->load_preview_chars);
    TEST_ASSERT_EQUAL_INT(1, t->load_preview_dot00);
    TEST_ASSERT_FALSE(t->load_mzf);
    TEST_ASSERT_EQUAL_UINT(0, t->load_rest);

    /* Bit 7 left: pravá půlka přepínače */
    const ImVec4 r = ui_test_rect("cg.load_bit");
    TEST_ASSERT_TRUE(r.z > r.x);
    cw_click_at(ImVec2(r.x + (r.z - r.x) * 0.75f, (r.y + r.w) * 0.5f));
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, t->load_preview_dot00);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, g_memory.VRAM, 4096);

    cw_click_mark("cg.load_p1");
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(511, t->load_n);
    TEST_ASSERT_EQUAL_UINT(7, t->load_rest);
    cw_escape();
    TEST_ASSERT_FALSE(t->chars_load_open);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, g_memory.VRAM, 4096);

    static uint8_t mzf[128 + 2048];
    mzf_header(mzf, 2048, 0x1200, 0x1200);
    fill_pattern(mzf + 128, 2048, 2);
    cg_view_ui_test_load_open(mzf, sizeof(mzf), "FONT.MZF");
    cw_frames(3);
    TEST_ASSERT_TRUE(t->chars_load_open);
    TEST_ASSERT_TRUE(t->load_mzf_ok);
    TEST_ASSERT_TRUE_MESSAGE(t->load_mzf, "-- .mzf with a valid header reads the MZF body");
    TEST_ASSERT_EQUAL_UINT(256, t->load_n);
    cw_escape();

    cg_view_ui_test_load_open(mzf, sizeof(mzf), "font.bin");
    cw_frames(3);
    TEST_ASSERT_TRUE(t->load_mzf_ok);
    TEST_ASSERT_FALSE_MESSAGE(t->load_mzf, "-- .bin reads the raw file");
    cw_escape();
}

/** @brief Modál Load Characters drží velikost (neroste každý snímek); tlačítko Load načte znaky jedním krokem undo a modál zavře. */
static void test_load_modal_button(void)
{
    static uint8_t file[4096];
    fill_pattern(file, sizeof(file), 17);
    cw_frames(2);
    cg_view_ui_test_load_open(file, sizeof(file), "font.rom");
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_load_open);
    const float w0 = modal_width("###cg_chars_load_dlg");
    TEST_ASSERT_TRUE(w0 > 0.0f);
    cw_frames(4);
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(w0, modal_width("###cg_chars_load_dlg"), "-- the auto-sized modal keeps its width");
    cw_click_mark("cg.load_go");
    cw_frames(2);
    TEST_ASSERT_FALSE(t->chars_load_open);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(file, g_memory.VRAM, 4096);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
}

/** @brief Modál nad souborem MZF (řádek s adresou, přepínač Offset in body | Address) drží šířku i po přepnutí na Address. */
static void test_load_modal_mzf_width(void)
{
    static uint8_t mzf[128 + 4096];
    mzf_header(mzf, 4096, 0x1200, 0x1200);
    fill_pattern(mzf + 128, 4096, 4);
    cw_frames(2);
    cg_view_ui_test_load_open(mzf, sizeof(mzf), "FONT.MZF");
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_load_open);
    TEST_ASSERT_TRUE(t->load_mzf);
    const float w0 = modal_width("###cg_chars_load_dlg");
    TEST_ASSERT_TRUE(w0 > 0.0f);
    cw_frames(4);
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(w0, modal_width("###cg_chars_load_dlg"), "-- the MZF modal keeps its width");
    /* Address: pravá půlka přepínače polohy (vlevo od pole posunu) */
    const ImVec4 f = ui_test_rect("cg.load_offset");
    TEST_ASSERT_TRUE(f.z > f.x);
    cw_click_at(ImVec2(f.x - 12.0f, (f.y + f.w) * 0.5f));
    cw_frames(2);
    const float w1 = modal_width("###cg_chars_load_dlg");
    cw_frames(4);
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(w1, modal_width("###cg_chars_load_dlg"), "-- the modal keeps its width with the Address field");
    cw_escape();
}

/* ================================================================
 * Arch PNG
 * ================================================================ */

/** @brief Arch PNG uložený oknem a načtený zpět do vymazané CG-RAM = původní bajty. */
static void test_png_roundtrip(void)
{
    static uint8_t orig[4096];
    memcpy(orig, g_memory.VRAM, sizeof(orig));
    cw_frames(2);
    size_t len = 0;
    uint8_t *png = cg_view_ui_test_chars_save(1, 0, 0, false, &len);
    TEST_ASSERT_NOT_NULL(png);
    static const uint8_t z[4096] = {0};
    cw_core_cgram_set(0, z, sizeof(z));
    cw_frames(2);
    st_CG_TEST_LOAD o;
    memset(&o, 0, sizeof(o));
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(png, len, &o));
    g_free(png);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, g_memory.VRAM, 4096);
}

/** @brief PNG s hlavičkou 256 x 100000 bodů = PNG_SIZE (podle hlavičky, bez dekódování), rozměr v textu chyby. */
static void test_png_huge_header(void)
{
    cw_frames(2);
    static uint8_t rgba[256 * 8 * 4];
    memset(rgba, 0, sizeof(rgba));
    size_t len = 0;
    uint8_t *png = png_encode_rgba(rgba, 256, 8, &len);
    TEST_ASSERT_NOT_NULL(png);
    TEST_ASSERT_EQUAL_MEMORY("IHDR", png + 12, 4);
    /* výška 100000 (000186A0h) v IHDR a nové CRC bloku IHDR (typ + 13 bajtů dat) */
    png[20] = 0x00;
    png[21] = 0x01;
    png[22] = 0x86;
    png[23] = 0xA0;
    const uint32_t crc = png_crc32(png + 12, 17);
    png[29] = (uint8_t)(crc >> 24);
    png[30] = (uint8_t)(crc >> 16);
    png[31] = (uint8_t)(crc >> 8);
    png[32] = (uint8_t)crc;
    st_CG_TEST_LOAD o;
    memset(&o, 0, sizeof(o));
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_PNG_SIZE, cg_view_ui_test_chars_load(png, len, &o));
    g_free(png);
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t->chars_error, "256 x 100000"), t->chars_error);
    TEST_ASSERT_EQUAL_UINT(0, cg_window_test_write_calls());
}

/** @brief PNG s červeným bodem: PNG_COLOR, modál Load Failed, paměť beze změny. */
static void test_png_red_dot(void)
{
    static uint8_t orig[4096];
    memcpy(orig, g_memory.VRAM, sizeof(orig));
    cw_frames(2);
    static uint8_t rgba[256 * 8 * 4];
    for (unsigned i = 0; i < 256u * 8u; i++) {
        rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0;
        rgba[i * 4 + 3] = 0xFF;
    }
    const unsigned p = (3u * 256u + 10u) * 4u;
    rgba[p + 0] = 0xFF;
    size_t len = 0;
    uint8_t *png = png_encode_rgba(rgba, 256, 8, &len);
    TEST_ASSERT_NOT_NULL(png);
    st_CG_TEST_LOAD o;
    memset(&o, 0, sizeof(o));
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_PNG_COLOR, cg_view_ui_test_chars_load(png, len, &o));
    g_free(png);
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_EQUAL_STRING("The dot at 10, 3 has the color #FF0000; only black and white are allowed.", t->chars_error);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, g_memory.VRAM, 4096);
}

/* ================================================================
 * MZ-700 (RAM karty PCG-700)
 * ================================================================ */

/** @brief Počet volání náhrady zápisu. */
static int s_ovr_calls = 0;
/** @brief Zdroj posledního volání náhrady. */
static int s_ovr_src = -1;
/** @brief Množina znaků posledního volání náhrady. */
static st_CG_CHARSET s_ovr_set;
/** @brief Data posledního volání náhrady. */
static uint8_t s_ovr_data[4096];

/** @brief Náhrada zápisu lepidla: zapamatuje si volání a vrátí true. */
static bool ovr_write(en_CG_SOURCE src, const uint8_t *data, unsigned bytes, const st_CG_CHARSET *chars)
{
    s_ovr_calls++;
    s_ovr_src = (int)src;
    s_ovr_set = *chars;
    memcpy(s_ovr_data, data, bytes < sizeof(s_ovr_data) ? bytes : sizeof(s_ovr_data));
    return true;
}

/** @brief Snímek MZ-700 s připojenou kartou PCG-700: RAM karty (vzor 33h, 256 znaků ve dvou sadách) jde zapisovat; náhrada zápisu zapnutá. */
static void snap_mz700_pcg_ram(void)
{
    cw_snap_mz700();
    st_CG_SOURCE_INFO *ram = &s_cw_snap.src[CG_SOURCE_PCG700_RAM];
    ram->available = true;
    ram->writable = true;
    ram->bytes = 2048;
    ram->region_kind = (int)REGION_KIND_DEVICE;
    memset(ram->data, 0x33, 2048);
    s_cw_snap.pcg700_connected = true;
    s_cw_snap.pcg700_display = true;
    s_ovr_calls = 0;
    s_ovr_src = -1;
    cg_charset_clear(&s_ovr_set);
    cg_window_test_write_override(ovr_write);
    cg_view_ui_opts()->source = CG_SOURCE_PCG700_RAM;
}

/** @brief MZ-700: 4096 B By display code vezme kódy 80h až 0FFh obou sad; 2048 B In file order = celá RAM karty. */
static void test_mz700_pcg_ram_load(void)
{
    snap_mz700_pcg_ram();
    cw_frames(3);
    TEST_ASSERT_EQUAL_INT(0, cg_view_ui_test_state()->edit_blocked);
    const bool bit7 = s_cw_snap.src[CG_SOURCE_PCG700_RAM].order == CG_BIT7_LEFT; /* soubor ve stejném pořadí jako RAM */
    static uint8_t file[4096];
    fill_pattern(file, sizeof(file), 7);
    st_CG_TEST_LOAD o = lin(0, 0, 0, bit7);
    o.map = CG_FILE_MAP_BY_CODE;
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    TEST_ASSERT_EQUAL_INT(1, s_ovr_calls);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_PCG700_RAM, s_ovr_src);
    TEST_ASSERT_EQUAL_UINT(256, cg_charset_count(&s_ovr_set));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&file[0x400], &s_ovr_data[0], 1024);     /* sada 1: kódy 80h až 0FFh */
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&file[0xC00], &s_ovr_data[0x400], 1024); /* sada 2: kódy 80h až 0FFh */

    cw_frames(2);
    o = lin(0, 256, 0, bit7);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(file, 2048, &o));
    TEST_ASSERT_EQUAL_INT(2, s_ovr_calls);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(file, s_ovr_data, 2048);
}

/** @brief Karta PCG-700 se odpojí při otevřeném modálu Load: modál řekne skutečný důvod, ne chybu voleb; Load nic nezapíše. */
static void test_load_modal_source_vanishes(void)
{
    snap_mz700_pcg_ram();
    cw_frames(3);
    static uint8_t file[2048];
    fill_pattern(file, sizeof(file), 6);
    cg_view_ui_test_load_open(file, sizeof(file), "pcg.bin");
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_load_open);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, t->load_err);
    TEST_ASSERT_EQUAL_STRING("", t->load_msg);
    /* karta odpojená: zdroj zůstává v nabídce, ale nemá data */
    s_cw_snap.src[CG_SOURCE_PCG700_RAM].available = false;
    s_cw_snap.pcg700_connected = false;
    s_cw_snap.pcg700_display = false;
    cw_frames(3);
    TEST_ASSERT_TRUE(t->chars_load_open);
    TEST_ASSERT_EQUAL_STRING("The PCG-700 is not connected.", t->load_msg);
    cw_click_mark("cg.load_go");
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_ovr_calls, "-- Load is disabled without the source");
    cw_escape();
    TEST_ASSERT_FALSE(t->chars_load_open);
}

/* ================================================================
 * Export ASM a hex
 * ================================================================ */

/** @brief Počet výskytů podřetězce. */
static unsigned count_of(const char *text, const char *needle)
{
    unsigned n = 0;
    for (const char *p = strstr(text, needle); p; p = strstr(p + 1, needle)) n++;
    return n;
}

/** @brief Znaky 41h a 42h se známými bajty v CG-RAM a jejich výběr (tažení v archu). */
static void select_41_42_known(void)
{
    static const uint8_t k41[8] = {0x18, 0x24, 0x42, 0x7E, 0x42, 0x42, 0x42, 0x00};
    static const uint8_t k42[8] = {0xFF, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xFF};
    cw_core_cgram_set(0x41u * 8u, k41, 8);
    cw_core_cgram_set(0x42u * 8u, k42, 8);
    cw_frames(3);
    cw_drag(cw_cell_center(1, 2), cw_cell_center(2, 2));
    TEST_ASSERT_EQUAL_INT(2, cg_view_ui_test_state()->sel_count);
}

/** @brief ASM výběru dvou znaků = celý text; bit 7 změní hlavičku a obrátí bajty; návěští se upraví. */
static void test_export_asm_selection(void)
{
    select_41_42_known();
    char *s = cg_view_ui_test_export_text(CG_TEXT_ASM, 0, false, NULL);
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_EQUAL_STRING("; Sharp MZ character data, exported by Character Generator\n"
                             "; 2 characters, 8 bytes each from the top row, bit 0 = left dot\n"
                             "cg_chars:\n"
                             "        DB 18h,24h,42h,7Eh,42h,42h,42h,00h  ; 1:41\n"
                             "        DB 0FFh,81h,81h,81h,81h,81h,81h,0FFh  ; 1:42\n",
                             s);
    g_free(s);
    static const uint8_t k01[8] = {0x01, 0, 0, 0, 0, 0, 0, 0};
    cw_core_cgram_set(0x41u * 8u, k01, 8);
    cw_frames(2);
    s = cg_view_ui_test_export_text(CG_TEXT_ASM, 0, true, "font 1");
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_NOT_NULL(strstr(s, "bit 7 = left dot\nfont_1:\n"));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s, "DB 80h,00h,00h,00h,00h,00h,00h,00h  ; 1:41\n"), s);
    g_free(s);
}

/** @brief This set u výběru v sadě 2: 256 řádků DB s popisy 2:00 až 2:FF; hex Everything má 512 řádků. */
static void test_export_set_and_everything(void)
{
    cw_frames(3);
    cw_click_at(cw_cell_center(0, 8));
    TEST_ASSERT_EQUAL_INT(256, cg_view_ui_test_state()->sel_first);
    char *s = cg_view_ui_test_export_text(CG_TEXT_ASM, 1, false, NULL);
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_EQUAL_UINT(256, count_of(s, "        DB "));
    TEST_ASSERT_NOT_NULL(strstr(s, "  ; 2:00\n"));
    TEST_ASSERT_NOT_NULL(strstr(s, "  ; 2:FF\n"));
    TEST_ASSERT_NULL(strstr(s, "; 1:"));
    g_free(s);
    s = cg_view_ui_test_export_text(CG_TEXT_HEX, 2, false, NULL);
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_EQUAL_UINT(512, count_of(s, "\n"));
    TEST_ASSERT_EQUAL_MEMORY("1:00: ", s, 6);
    g_free(s);
}

/** @brief Copy v dialogu Export dá text do schránky a dialog zavře; u PNG je Copy zakázané; Esc dialog zavře a okno zůstane. */
static void test_export_copy_button(void)
{
    select_41_42_known();
    cw_click_mark("cg.export");
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->export_open);
    /* formát PNG (výchozí): Copy nic neudělá */
    cw_click_mark("cg.export_copy");
    cw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(t->export_open, "-- Copy is disabled for PNG");
    TEST_ASSERT_EQUAL_STRING("", s_cw_clipboard);
    /* ASM source: prostřední segment */
    const ImVec4 r = ui_test_rect("cg.export_format");
    TEST_ASSERT_TRUE(r.z > r.x);
    cw_click_at(ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f));
    cw_frames(2);
    const float w0 = modal_width("###cg_export_dlg");
    cw_frames(4);
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(w0, modal_width("###cg_export_dlg"), "-- the auto-sized modal keeps its width");
    cw_click_mark("cg.export_copy");
    cw_frames(2);
    TEST_ASSERT_FALSE(t->export_open);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_cw_clipboard, "        DB 18h,24h,42h,7Eh,42h,42h,42h,00h  ; 1:41\n"), s_cw_clipboard);
    TEST_ASSERT_EQUAL_STRING("Copied to the clipboard.", t->status_text);

    cw_click_mark("cg.export");
    cw_frames(2);
    TEST_ASSERT_TRUE(t->export_open);
    cw_escape();
    TEST_ASSERT_FALSE(t->export_open);
    TEST_ASSERT_TRUE(s_cw_open);
}

/** @brief Otevřený dialog Export s Hex text a Everything text neskládá každý snímek; složí ho až Copy (jednou). */
static void test_export_text_not_per_frame(void)
{
    cw_frames(3);
    cw_click_mark("cg.export");
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->export_open);
    const ImVec4 r = ui_test_rect("cg.export_format");
    cw_click_at(ImVec2(r.x + (r.z - r.x) * 0.85f, (r.y + r.w) * 0.5f)); /* Hex text */
    cw_frames(2);
    const ImVec4 w = ui_test_rect("cg.export_twhat");
    TEST_ASSERT_TRUE(w.z > w.x);
    cw_click_at(ImVec2(w.x + (w.z - w.x) * 0.85f, (w.y + w.w) * 0.5f)); /* Everything */
    cw_frames(2);
    const unsigned before = t->export_text_calls;
    cw_frames(10);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before, t->export_text_calls, "-- the open dialog does not compose the text every frame");
    cw_click_mark("cg.export_copy");
    cw_frames(2);
    TEST_ASSERT_FALSE(t->export_open);
    TEST_ASSERT_EQUAL_UINT(before + 1u, t->export_text_calls);
    TEST_ASSERT_EQUAL_UINT(512, count_of(s_cw_clipboard, "\n"));
}

/** @brief Výběr jen z prázdných míst (šířka archu 24, poslední řádek sady 1): nic k exportu, Save... i Copy zakázané. */
static void test_export_empty_selection(void)
{
    cg_view_ui_opts()->sheet_width = 24;
    cw_frames(3);
    cw_click_at(cw_cell_center(20, 10));
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(-1, t->sel_first);
    TEST_ASSERT_NULL(cg_view_ui_test_export_text(CG_TEXT_ASM, 0, false, NULL));
    TEST_ASSERT_NULL(cg_view_ui_test_export_text(CG_TEXT_ASM, 1, false, NULL));
    cw_click_mark("cg.export");
    cw_frames(2);
    const ImVec4 r = ui_test_rect("cg.export_format");
    cw_click_at(ImVec2(r.x + (r.z - r.x) * 0.85f, (r.y + r.w) * 0.5f)); /* Hex text */
    cw_frames(2);
    cw_click_mark("cg.export_copy");
    cw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(t->export_open, "-- Copy is disabled");
    cw_click_mark("cg.export_save");
    cw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(t->export_open, "-- Save... is disabled");
    TEST_ASSERT_EQUAL_STRING("", s_cw_clipboard);
    cw_escape();
}

/* ================================================================
 * Čtení souboru z disku
 * ================================================================ */

/**
 * @brief Zapíše soubor testu do dočasného adresáře.
 * @param dir Adresář. @param name Jméno. @param data Obsah (NULL = nuly). @param len Délka.
 * @return Cesta (uvolnit g_free()).
 */
static gchar *write_temp(const gchar *dir, const char *name, const uint8_t *data, size_t len)
{
    gchar *path = g_build_filename(dir, name, NULL);
    uint8_t *buf = (uint8_t *)g_malloc0(len ? len : 1u);
    if (data) memcpy(buf, data, len);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *)buf, (gssize)len, NULL));
    g_free(buf);
    return path;
}

/** @brief Čtení s mezí: 4096 B otevře modál, prázdný soubor, soubor nad 4 MB a neexistující soubor otevřou Load Failed s důvodem. */
static void test_open_path_limits(void)
{
    gchar *dir = g_dir_make_tmp("cgfiles-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    static uint8_t file[4096];
    fill_pattern(file, sizeof(file), 8);
    gchar *ok = write_temp(dir, "font.bin", file, sizeof(file));
    gchar *empty = write_temp(dir, "empty.bin", NULL, 0);
    gchar *big = write_temp(dir, "big.bin", NULL, 4u * 1024u * 1024u + 1u);
    gchar *missing = g_build_filename(dir, "missing.bin", NULL);
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();

    cg_view_ui_test_open_path(ok);
    cw_frames(3);
    TEST_ASSERT_TRUE(t->chars_load_open);
    TEST_ASSERT_EQUAL_UINT(512, t->load_n);
    cw_escape();

    cg_view_ui_test_open_path(empty);
    cw_frames(2);
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_EQUAL_STRING("The file is empty.", t->chars_error);
    cw_escape();

    cg_view_ui_test_open_path(big);
    cw_frames(2);
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_EQUAL_STRING("The file is larger than 4 MB.", t->chars_error);
    cw_escape();

    cg_view_ui_test_open_path(missing);
    cw_frames(2);
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_EQUAL_MEMORY("Cannot read the file. ", t->chars_error, 22);
    TEST_ASSERT_FALSE(t->chars_load_open);
    cw_escape();

    g_remove(ok);
    g_remove(empty);
    g_remove(big);
    g_rmdir(dir);
    g_free(ok);
    g_free(empty);
    g_free(big);
    g_free(missing);
    g_free(dir);
}

/** @brief Snímek MZ-700, zdroj RAM karty PCG-700: popis prvního znaku 1:80. */
static void test_export_mz700_desc(void)
{
    snap_mz700_pcg_ram();
    cw_frames(3);
    char *s = cg_view_ui_test_export_text(CG_TEXT_ASM, 2, false, NULL);
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_NOT_NULL(strstr(s, "        DB 33h,33h,33h,33h,33h,33h,33h,33h  ; 1:80\n"));
    TEST_ASSERT_NOT_NULL(strstr(s, "  ; 2:FF\n"));
    TEST_ASSERT_EQUAL_UINT(256, count_of(s, "        DB "));
    g_free(s);
}

/* ================================================================
 * Lišta, INI, tah na plátně
 * ================================================================ */

/** @brief Vykreslí okno se zadanou velikostí. */
static void frame_sized(float w, float h)
{
    ImGui::NewFrame();
    ImGui::SetWindowSize("###cg_editor", ImVec2(w, h));
    if (s_cw_open) cg_window_render(&s_cw_open);
    ImGui::EndFrame();
}

/** @brief Řada 1 lišty s tlačítky Load a Save při šířce okna 820 nepřeteče. */
static void test_row1_fits_820(void)
{
    cw_frames(2);
    for (int i = 0; i < 4; i++) frame_sized(820.0f, 760.0f);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->row1_end_x > 0.0f);
    TEST_ASSERT_TRUE_MESSAGE(t->row1_max_x <= t->row1_end_x + 0.5f, "-- row 1 fits into 820 px");
}

/** @brief INI: volba file_bit7 se zapíše a přečte. */
static void test_ini_file_bit7(void)
{
    imgui_cg_window_cfg_init();
    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, (char *)"CG_EDITOR_UI");
    TEST_ASSERT_NOT_NULL(cmod);
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->file_bit7 = 1;
    cfgmodule_collect(cmod, CFGOWNER_ALL);
    TEST_ASSERT_EQUAL_INT(1, cfgmodule_get_element_bool_value_by_name(cmod, (char *)"file_bit7"));
    cfgelement_set_bool_value(cfgmodule_get_element_by_name(cmod, (char *)"file_bit7"), 0);
    cfgmodule_propagate(cmod);
    TEST_ASSERT_EQUAL_INT(0, o->file_bit7);
}

/** @brief Střed bodu (x, y) plátna na obrazovce (značka "cg.canvas" a háček cnv_px). */
static ImVec2 dot(int x, int y)
{
    const ImVec4 r = ui_test_rect("cg.canvas");
    const float px = (float)cg_view_ui_test_state()->cnv_px;
    return ImVec2(r.x + ((float)x + 0.5f) * px, r.y + ((float)y + 0.5f) * px);
}

/** @brief Rozpracovaný tah na plátně při načtení: tah se dokončí vlastním krokem undo, načtení je druhý krok. */
static void test_load_during_stroke(void)
{
    static const uint8_t z[16] = {0};
    cw_core_cgram_set(0x41u * 8u, z, 16);
    cg_view_ui_opts()->view = CG_VIEW_SHEET;
    cw_frames(30);
    cw_click_at(cw_cell_center(1, 2));
    cg_view_ui_opts()->view = CG_VIEW_CANVAS;
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, t->cnv_w);
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 p = dot(1, 1);
    io.AddMousePosEvent(p.x, p.y);
    cw_frame();
    io.AddMouseButtonEvent(0, true);
    cw_frame();
    TEST_ASSERT_TRUE(t->cnv_busy);
    TEST_ASSERT_EQUAL_HEX8(0x02, g_memory.VRAM[0x41u * 8u + 1u]);

    static uint8_t file[2048];
    fill_pattern(file, sizeof(file), 13);
    const st_CG_TEST_LOAD o = lin(0, 256, 256, false);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    io.AddMouseButtonEvent(0, false);
    cw_frames(2);
    cw_mouse_away();
    TEST_ASSERT_FALSE(t->cnv_busy);
    TEST_ASSERT_EQUAL_UINT(2, t->undo_count);
    TEST_ASSERT_EQUAL_HEX8(0x02, g_memory.VRAM[0x41u * 8u + 1u]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(file, &g_memory.VRAM[0x800], 2048);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_save_binary_and_png);
    RUN_TEST(test_save_modal_open_escape);
    RUN_TEST(test_load_whole_cgram_undo);
    RUN_TEST(test_load_set2_and_bit7);
    RUN_TEST(test_load_same_data);
    RUN_TEST(test_load_option_errors);
    RUN_TEST(test_load_blocked);
    RUN_TEST(test_load_write_fails);
    RUN_TEST(test_load_mzf);
    RUN_TEST(test_load_modal);
    RUN_TEST(test_load_modal_button);
    RUN_TEST(test_load_modal_mzf_width);
    RUN_TEST(test_png_roundtrip);
    RUN_TEST(test_png_huge_header);
    RUN_TEST(test_png_red_dot);
    RUN_TEST(test_mz700_pcg_ram_load);
    RUN_TEST(test_load_modal_source_vanishes);
    RUN_TEST(test_open_path_limits);
    RUN_TEST(test_export_asm_selection);
    RUN_TEST(test_export_set_and_everything);
    RUN_TEST(test_export_copy_button);
    RUN_TEST(test_export_text_not_per_frame);
    RUN_TEST(test_export_empty_selection);
    RUN_TEST(test_export_mz700_desc);
    RUN_TEST(test_row1_fits_820);
    RUN_TEST(test_ini_file_bit7);
    RUN_TEST(test_load_during_stroke);
    return UNITY_END();
}
