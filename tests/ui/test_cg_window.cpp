/**
 * @file   test_cg_window.cpp
 * @brief  Testy okna Character Generator (prohlížeč znaků CG-RAM, CG-ROM, PCG-700) bez okna systému.
 *
 * Testy se překládají s MZARCH=800 a linkují skutečné jádro MZ-800: lepidlo okna
 * (cg_window.cpp) čte skutečné regiony CG-RAM a CG-ROM a registr DMD, test nastavuje stav jádra
 * přímo (bez vlákna emulace). Snímky jiných strojů (MZ-700) skládá test ručně a předává je tělu
 * okna přímo. Bez okna SDL a bez kontextu GL: textura archu se nevytváří (MZTEST_HEADLESS).
 * Polohy prvků se berou ze značek ui_test_mark(), stav těla z háčku cg_view_ui_test_state().
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

/* glib.h dřív než hlavičky jádra: ty ji vkládají uvnitř extern "C" (šablony C++ v glib) */
#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "emulator/cfgmain.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/hw-generic/memory/memext.h"
#include "emulator/hw-generic/memory/memory.h"
#include "libs/cfgfile/cfgelement.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"

#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/main_window_focus.h"
#include "ui-imgui/uikit/ui_table_tool.h"

#include "cg_test_util.h"

void setUp(void)
{
    cw_test_setup();
}

void tearDown(void)
{
    cw_test_teardown();
}

/** @brief Offset bajtu řádku 3 znaku 41h sady 1 v CG-RAM. */
#define CHAR41_ROW3 (0x41u * 8u + 3u)

/**
 * @brief Změní jeden bajt CG-RAM jádra (bitová negace).
 * @param offset Offset v CG-RAM.
 */
static void flip_cgram(uint32_t offset)
{
    const uint8_t b = (uint8_t)~g_memory.VRAM[offset];
    cw_core_cgram_set(offset, &b, 1);
}

/* ================================================================
 * Kostra, zdroje a snímek
 * ================================================================ */

/** @brief Okno se vykreslí, výchozí zdroj na MZ-800 je CG-RAM s 512 znaky. */
static void test_window_default_source(void)
{
    cw_frames(3);
    TEST_ASSERT_NOT_NULL_MESSAGE(cw_window(), "-- window ###cg_editor exists");
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, t->source);
    TEST_ASSERT_EQUAL_UINT(512, t->chars);
    TEST_ASSERT_FALSE(t->frozen);
}

/** @brief CG-RAM = kopie CG-ROM: nic se neliší; změna jednoho bajtu: Differs 1, Changed 1 a po 30 snímcích 0. */
static void test_differs_and_changed(void)
{
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);
    TEST_ASSERT_EQUAL_UINT(0, t->n_changed);
    flip_cgram(CHAR41_ROW3);
    cw_frame();
    TEST_ASSERT_EQUAL_UINT(1, t->n_differs);
    cw_frame();
    TEST_ASSERT_EQUAL_UINT(1, t->n_changed);
    cw_frames(30);
    TEST_ASSERT_EQUAL_UINT(0, t->n_changed);
    TEST_ASSERT_EQUAL_UINT(1, t->n_differs);
}

/** @brief Režim MZ-800 (bit 3 DMD = 0) dá u CG-RAM upozornění 3; režim MZ-700 ne; zdroj CG-ROM má upozornění 5 (MZ-800 z CG-ROM nekreslí), ne 3. */
static void test_picture_mode_notice(void)
{
    cw_core_dmd(0x00);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(3, cg_view_ui_test_state()->notice);
    cw_core_dmd(0x08);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, cg_view_ui_test_state()->notice);
    cw_core_dmd(0x00);
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(5, cg_view_ui_test_state()->notice);
}

/** @brief Přepnutí zdroje nabídkou na CG-ROM: předchozí kopie se zahodí, nic se neoznačí jako Changed. */
static void test_source_menu_switch(void)
{
    flip_cgram(CHAR41_ROW3);
    flip_cgram(0x100u * 8u); /* znak 0 sady 2 */
    cw_frames(3);
    TEST_ASSERT_EQUAL_UINT(2, cg_view_ui_test_state()->n_differs);
    cw_choose_source(CG_SOURCE_CGROM);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGROM, t->source);
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);
    TEST_ASSERT_EQUAL_UINT(0, t->n_changed);
    TEST_ASSERT_EQUAL_UINT(512, t->chars);
}

/** @brief Freeze: změna CG-RAM se při zmrazení neprojeví, po zrušení ano. */
static void test_freeze(void)
{
    cw_frames(3);
    cw_click_mark("cg.freeze");
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->frozen);
    flip_cgram(CHAR41_ROW3);
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);
    cw_click_mark("cg.freeze");
    TEST_ASSERT_FALSE(t->frozen);
    TEST_ASSERT_EQUAL_UINT(1, t->n_differs);
}

/** @brief Zavření okna zvenku: změna z doby zavření se po otevření neoznačí; další změna ano. */
static void test_closed_window_forgets_history(void)
{
    cw_frames(3);
    s_cw_open = false;
    cw_frames(2);
    flip_cgram(CHAR41_ROW3);
    s_cw_open = true;
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(0, cg_view_ui_test_state()->n_changed);
    flip_cgram(0x10u * 8u);
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(1, cg_view_ui_test_state()->n_changed);
}

/** @brief Snímek MZ-700: zdroje PCG-700 bez karty, s kartou, efektivní generátor bez kreslení z karty; CG-RAM tam není. */
static void test_mz700_snapshot_sources(void)
{
    cw_snap_mz700();
    cg_view_ui_opts()->source = CG_SOURCE_PCG700_RAM;
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(2, t->notice);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_PCG700_RAM, t->source);

    st_CG_SOURCE_INFO *ram = &s_cw_snap.src[CG_SOURCE_PCG700_RAM];
    ram->available = true;
    ram->bytes = 2048;
    ram->sets = 2;
    ram->first_code = 0x80;
    s_cw_snap.pcg700_connected = true;
    st_CG_SOURCE_INFO *eff = &s_cw_snap.src[CG_SOURCE_PCG700_EFFECTIVE];
    eff->available = true;
    eff->bytes = 4096;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, t->notice);
    TEST_ASSERT_EQUAL_UINT(256, t->chars);

    cg_view_ui_opts()->source = CG_SOURCE_PCG700_EFFECTIVE;
    s_cw_snap.pcg700_display = false;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(4, t->notice);
    s_cw_snap.pcg700_display = true;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, t->notice);

    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGROM, t->source);
}

/** @brief Lepidlo: dvě plnění snímku po sobě neudělají nový výčet regionů. */
static void test_glue_no_repeated_lookup(void)
{
    const st_CG_SNAPSHOT *s = cg_window_test_fill();
    TEST_ASSERT_TRUE(s->valid);
    TEST_ASSERT_EQUAL_INT(CG_MACHINE_MZ800, s->machine);
    TEST_ASSERT_TRUE(s->src[CG_SOURCE_CGRAM].available);
    TEST_ASSERT_TRUE(s->src[CG_SOURCE_CGROM].available);
    TEST_ASSERT_EQUAL_UINT32(0xC000u, s->src[CG_SOURCE_CGRAM].bus_base);
    TEST_ASSERT_FALSE(s->src[CG_SOURCE_PCG700_RAM].present);
    const unsigned n = cg_window_test_lookups();
    TEST_ASSERT_TRUE(n >= 1);
    (void)cg_window_test_fill();
    (void)cg_window_test_fill();
    TEST_ASSERT_EQUAL_UINT(n, cg_window_test_lookups());
}

/* ================================================================
 * Arch znaků
 * ================================================================ */

/** @brief Klik na pozici vybere znak, tažení obdélník, sada 2 pod sadou 1, při sadách vedle sebe vpravo. */
static void test_sheet_click_and_drag(void)
{
    cw_focus_sheet_at(3, 1);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(32, t->sheet_cols);
    TEST_ASSERT_EQUAL_UINT(16, t->sheet_rows);
    TEST_ASSERT_EQUAL_INT(35, t->sel_first);
    cw_drag(cw_cell_center(0, 0), cw_cell_center(1, 1));
    TEST_ASSERT_EQUAL_INT(4, t->sel_count);
    TEST_ASSERT_EQUAL_INT(0, t->sel_first);
    cw_click_at(cw_cell_center(0, 8));
    TEST_ASSERT_EQUAL_INT(256, t->sel_first);
    cg_view_ui_opts()->sets_place = CG_SETS_SIDE;
    cw_frames(3);
    TEST_ASSERT_EQUAL_UINT(64, t->sheet_cols);
    TEST_ASSERT_EQUAL_UINT(8, t->sheet_rows);
    cw_click_at(cw_cell_center(32, 0));
    TEST_ASSERT_EQUAL_INT(256, t->sel_first);
}

/** @brief Klávesy archu: šipka vpravo, Shift + dolů (obdélník 1 x 2), End (konec řádku). */
static void test_sheet_keys(void)
{
    cw_focus_sheet_at(0, 0);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    cw_key_mod(ImGuiKey_RightArrow, false, false);
    TEST_ASSERT_EQUAL_INT(1, t->sel_first);
    TEST_ASSERT_EQUAL_INT(1, t->sel_count);
    cw_key_mod(ImGuiKey_DownArrow, false, true);
    TEST_ASSERT_EQUAL_UINT(1, t->sel_col0);
    TEST_ASSERT_EQUAL_UINT(0, t->sel_row0);
    TEST_ASSERT_EQUAL_UINT(1, t->sel_col1);
    TEST_ASSERT_EQUAL_UINT(1, t->sel_row1);
    TEST_ASSERT_EQUAL_INT(2, t->sel_count);
    cw_key_mod(ImGuiKey_End, false, false);
    TEST_ASSERT_EQUAL_UINT(31, t->sel_col0);
    TEST_ASSERT_EQUAL_UINT(31, t->sel_col1);
    TEST_ASSERT_EQUAL_INT(1, t->sel_count);
    TEST_ASSERT_EQUAL_STRING("1:3F  x 31  y 1", t->status_mid);
    /* F zmrazí pohled */
    cw_key_mod(ImGuiKey_F, false, false);
    TEST_ASSERT_TRUE(t->frozen);
}

/** @brief Ctrl + kolečko nad archem změní volbu zoomu o stupeň. */
static void test_sheet_wheel_zoom(void)
{
    cw_frames(3);
    const int z0 = cg_view_ui_test_state()->zoom_px;
    TEST_ASSERT_TRUE(z0 >= 1);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_ZOOM_FIT_WIDTH, cg_view_ui_opts()->zoom);
    cw_wheel_at(cw_cell_center(2, 2), 1.0f);
    TEST_ASSERT_EQUAL_INT(z0 + 1, cg_view_ui_opts()->zoom);
    TEST_ASSERT_EQUAL_INT(z0 + 1, cg_view_ui_test_state()->zoom_px);
}

/** @brief Zvýraznění Differs from reference (výchozí předloha CG-ROM): bez odlišných znaků se netlumí nic, s jedním ano. */
static void test_sheet_dim_differs(void)
{
    cg_view_ui_opts()->hl_differs = 1;
    cw_frames(3);
    TEST_ASSERT_FALSE(cg_view_ui_test_state()->dim_active);
    flip_cgram(CHAR41_ROW3);
    cw_frames(2);
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->dim_active);
}

/** @brief Okno ve výchozí velikosti na ploše 1920 x 1040 při měřítku 1,0 nemá vlastní posuvník a nepřesahuje plochu. */
static void test_window_fits_1920(void)
{
    cw_test_teardown();
    cw_test_setup_size(1920.0f, 1040.0f);
    cw_frames(4);
    ImGuiWindow *w = cw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, w->ScrollMax.y);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, w->ScrollMax.x);
    TEST_ASSERT_TRUE(w->Pos.x >= 0.0f && w->Pos.y >= 0.0f);
    TEST_ASSERT_TRUE(w->Pos.x + w->Size.x <= 1920.0f);
    TEST_ASSERT_TRUE(w->Pos.y + w->Size.y <= 1040.0f);
}

/** @brief Výsledek pravidla aplikace pro klávesy emulovaného stroje z posledního snímku s hlavním oknem. */
static bool s_main_keyboard = true;

/**
 * @brief Snímek s náhradou hlavního okna emulátoru (příznaky jako aplikace) a s oknem Character Generator.
 *
 * Uvnitř náhrady se vyhodnotí totéž pravidlo jako v aplikaci (main_window_keyboard_focus()).
 */
static void frame_with_main(void)
{
    ImGui::NewFrame();
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("##MainEmulatorWindow", NULL, MAIN_WINDOW_FLAGS);
    s_main_keyboard = main_window_keyboard_focus(false);
    ImGui::End();
    if (s_cw_open) cg_window_render(&s_cw_open);
    ImGui::EndFrame();
}

/** @brief Při fokusu archu (i po stisku písmene) emulovaná klávesnice klávesy nedostává. */
static void test_keys_not_routed_to_machine(void)
{
    for (int i = 0; i < 3; i++) frame_with_main();
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 p = cw_cell_center(2, 2);
    io.AddMousePosEvent(p.x, p.y);
    frame_with_main();
    io.AddMouseButtonEvent(0, true);
    frame_with_main();
    io.AddMouseButtonEvent(0, false);
    frame_with_main();
    frame_with_main();
    TEST_ASSERT_FALSE(s_main_keyboard);
    io.AddKeyEvent(ImGuiKey_A, true);
    frame_with_main();
    io.AddKeyEvent(ImGuiKey_A, false);
    frame_with_main();
    TEST_ASSERT_FALSE(s_main_keyboard);
    TEST_ASSERT_EQUAL_INT(2 * 32 + 2, cg_view_ui_test_state()->sel_first);
}

/** @brief Snímek MZ-700, zdroj RAM karty PCG-700: arch má 8 řádků a bublina znaku 0 ukazuje kód 80h. */
static void test_mz700_pcg_ram_sheet(void)
{
    cw_snap_mz700();
    st_CG_SOURCE_INFO *ram = &s_cw_snap.src[CG_SOURCE_PCG700_RAM];
    ram->available = true;
    ram->bytes = 2048;
    s_cw_snap.pcg700_connected = true;
    cg_view_ui_opts()->source = CG_SOURCE_PCG700_RAM;
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(32, t->sheet_cols);
    TEST_ASSERT_EQUAL_UINT(8, t->sheet_rows);
    const ImVec2 p = cw_cell_center(0, 0);
    ImGui::GetIO().AddMousePosEvent(p.x, p.y);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, t->hover);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t->tip_code, "0x80"), t->tip_code);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t->tip_code, "Set 1"), t->tip_code);
}

/* ================================================================
 * Lišta a karty
 * ================================================================ */

/** @brief Karta CHARACTER: kód, offset a adresa znaku 41h sady 1 v CG-RAM; u CG-ROM adresa 1208h. */
static void test_card_character_cgram_and_cgrom(void)
{
    cw_focus_sheet_at(1, 2); /* 41h = řádek 2, sloupec 1 */
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0x41, t->sel_first);
    TEST_ASSERT_EQUAL_INT(0x41, t->char_code);
    TEST_ASSERT_EQUAL_INT(1, t->char_set);
    TEST_ASSERT_EQUAL_INT(0x208, t->char_offset);
    TEST_ASSERT_EQUAL_HEX32(0xC208u, t->char_bus);
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0x41, t->char_code);
    TEST_ASSERT_EQUAL_HEX32(0x1208u, t->char_bus);
}

/** @brief ASCII u display kódu 01h je 41h ('A') podle tabulky EU (literál i volání knihovny). */
static void test_card_ascii(void)
{
    cw_focus_sheet_at(1, 0);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0x01, t->char_code);
    TEST_ASSERT_EQUAL_INT(0x41, t->char_ascii);
    TEST_ASSERT_EQUAL_INT((int)sharpmz_display_cnv_from(0x01, SHARPMZ_CHARSET_DISPLAY_EU), t->char_ascii);
}

/** @brief Copy bytes: dva znaky se známými bajty dají dva řádky textu a zprávu ve stavovém řádku. */
static void test_copy_bytes(void)
{
    const uint8_t a[8] = {0x18, 0x24, 0x42, 0x7E, 0x42, 0x42, 0x42, 0x00};
    const uint8_t b[8] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    cw_core_cgram_set(0x10u * 8u, a, 8);
    cw_core_cgram_set(0x11u * 8u, b, 8);
    cw_frames(3);
    cw_drag(cw_cell_center(16, 0), cw_cell_center(17, 0));
    TEST_ASSERT_EQUAL_INT(2, cg_view_ui_test_state()->sel_count);
    cw_click_mark("cg.copy_bytes");
    TEST_ASSERT_EQUAL_STRING("1:10: 18 24 42 7E 42 42 42 00\n1:11: 01 02 03 04 05 06 07 08\n", s_cw_clipboard);
    TEST_ASSERT_EQUAL_STRING("Copied 2 characters.", cg_view_ui_test_state()->status_msg);
    /* Ctrl+C v archu dělá totéž */
    s_cw_clipboard[0] = 0;
    cw_focus_sheet_at(16, 0);
    cw_key_mod(ImGuiKey_C, true, false);
    TEST_ASSERT_EQUAL_STRING("1:10: 18 24 42 7E 42 42 42 00\n", s_cw_clipboard);
}

/** @brief Show in Memory Browser skočí na region CG-RAM, offset znaku 41h. */
static void test_show_in_memory_browser(void)
{
    cw_focus_sheet_at(1, 2);
    cw_click_mark("cg.show_mem");
    TEST_ASSERT_EQUAL_INT(1, s_cw_mb_calls);
    TEST_ASSERT_EQUAL_INT(REGION_KIND_CGRAM_700, s_cw_mb_kind);
    TEST_ASSERT_EQUAL_INT(0, s_cw_mb_sub);
    TEST_ASSERT_EQUAL_UINT32(0x208u, s_cw_mb_offset);
}

/** @brief Ctrl+G dá fokus poli Character; zápis FF + Enter v sadě 2 vybere znak 511. */
static void test_char_field_jump(void)
{
    cw_focus_sheet_at(0, 8); /* znak 256 = sada 2, kód 00h */
    TEST_ASSERT_EQUAL_INT(256, cg_view_ui_test_state()->sel_first);
    cw_key_mod(ImGuiKey_G, true, false);
    cw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(GImGui->ActiveId != 0, "-- Ctrl+G activates the Character field");
    ImGuiIO &io = ImGui::GetIO();
    io.AddInputCharactersUTF8("FF");
    cw_frame();
    cw_key_mod(ImGuiKey_Enter, false, false);
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(511, t->sel_first);
    TEST_ASSERT_EQUAL_INT(0xFF, t->char_code);
    TEST_ASSERT_EQUAL_INT(2, t->char_set);
}

/** @brief COMPARE: dva změněné body znaku v CG-RAM = 2; u zdroje CG-ROM se karta kreslí proti původní CG-ROM (shoda). */
static void test_card_compare(void)
{
    cw_focus_sheet_at(1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->cmp_shown);
    TEST_ASSERT_EQUAL_INT(0, t->cmp_dots);
    const uint8_t b = (uint8_t)(g_memory.VRAM[CHAR41_ROW3] ^ 0x03u);
    cw_core_cgram_set(CHAR41_ROW3, &b, 1);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(2, t->cmp_dots);
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    TEST_ASSERT_TRUE(t->cmp_shown);
    TEST_ASSERT_EQUAL_INT(1, t->cmp_ref); /* Installed ROM */
    TEST_ASSERT_EQUAL_INT(0, t->cmp_dots);
}

/** @brief Snímek MZ-700, RAM karty PCG-700: znak 0 má kód 80h a COMPARE ho srovnává s offsetem 400h CG-ROM. */
static void test_mz700_card_and_compare(void)
{
    cw_snap_mz700();
    st_CG_SOURCE_INFO *ram = &s_cw_snap.src[CG_SOURCE_PCG700_RAM];
    ram->available = true;
    ram->bytes = 2048;
    memset(ram->data, 0x5A, 2048); /* jako CG-ROM snímku */
    s_cw_snap.pcg700_connected = true;
    cg_view_ui_opts()->source = CG_SOURCE_PCG700_RAM;
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0x80, t->char_code);
    TEST_ASSERT_EQUAL_INT(1, t->char_set);
    TEST_ASSERT_TRUE(t->cmp_shown);
    TEST_ASSERT_EQUAL_INT(0, t->cmp_dots);
    s_cw_snap.src[CG_SOURCE_CGROM].data[0x400] ^= 0x01u; /* protějšek znaku 80h sady 1 */
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, t->cmp_dots);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, t->char_bus);
}

/**
 * @brief Jeden snímek s oknem přes lepidlo a pevnou velikostí okna.
 * @param w Šířka okna.
 * @param h Výška okna.
 */
static void frame_sized(float w, float h)
{
    ImGui::NewFrame();
    ImGui::SetWindowSize("###cg_editor", ImVec2(w, h));
    if (s_cw_open) cg_window_render(&s_cw_open);
    ImGui::EndFrame();
}

/** @brief Řada 2 lišty při šířce okna 820 nepřeteče: skupiny se zalomí. */
static void test_row2_wraps_at_820(void)
{
    cw_frames(2);
    for (int i = 0; i < 4; i++) frame_sized(820.0f, 760.0f);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->row2_end_x > 0.0f);
    TEST_ASSERT_TRUE_MESSAGE(t->row2_max_x <= t->row2_end_x + 0.5f, "-- row 2 fits into 820 px");
}

/** @brief Prázdné místo archu (šířka 24, poslední řádek sady 1): karta CHARACTER bez znaku. */
static void test_empty_place_card(void)
{
    cg_view_ui_opts()->sheet_width = 24;
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(22, t->sheet_rows);
    cw_click_at(cw_cell_center(20, 10));
    TEST_ASSERT_EQUAL_INT(-1, t->sel_first);
    TEST_ASSERT_EQUAL_INT(-1, t->char_code);
}

/* ================================================================
 * Region paměti jako znaky
 * ================================================================ */

/** @brief Vzor osmi bajtů v RAM na 1200h (bod (0, 0) svítí jen při bitu 0 vlevo). */
static const uint8_t k_raw_pat[8] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80};

/** @brief Zapíše vzor do User RAM jádra na 1200h a přepne okno na region User RAM s posunem 1200h. */
static void raw_setup(void)
{
    dbgapi_regions_refresh();
    st_REGION_DESC d;
    TEST_ASSERT_TRUE(dbgapi_regions_find_kind(REGION_KIND_RAM, 0, &d));
    TEST_ASSERT_EQUAL_INT(8, dbgapi_regions_write(d.id, 0x1200, k_raw_pat, 8));
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->source = CG_SOURCE_RAW;
    o->raw_kind = REGION_KIND_RAM;
    o->raw_sub_id = 0;
    o->raw_offset = 0x1200;
    cw_frames(3);
}

/** @brief Region User RAM od 1200h: znak 0 má bajty vzoru (Copy bytes), Bit 7 left mění obraz, ne bajty; +1 posune o bajt. */
static void test_raw_region_bytes_and_bits(void)
{
    raw_setup();
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0, t->notice);
    TEST_ASSERT_EQUAL_UINT32(0x1200u, t->raw_offset);
    TEST_ASSERT_EQUAL_UINT(4096, t->raw_bytes);
    TEST_ASSERT_EQUAL_UINT(512, t->chars);
    cw_focus_sheet_at(0, 0);
    TEST_ASSERT_EQUAL_INT(0x1200, t->char_offset);
    TEST_ASSERT_EQUAL_HEX32(0x1200u, t->char_bus); /* User RAM má logical_base 0 */
    TEST_ASSERT_EQUAL_INT(-1, t->char_ascii);
    cw_key_mod(ImGuiKey_C, true, false);
    TEST_ASSERT_EQUAL_STRING("000: 01 02 04 08 10 20 40 80\n", s_cw_clipboard);
    TEST_ASSERT_EQUAL_INT(1, t->dot00);
    cg_view_ui_opts()->raw_bit7 = 1;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, t->dot00);
    s_cw_clipboard[0] = 0;
    cw_focus_sheet_at(0, 0);
    cw_key_mod(ImGuiKey_C, true, false);
    TEST_ASSERT_EQUAL_STRING("000: 01 02 04 08 10 20 40 80\n", s_cw_clipboard);
    cw_click_mark("cg.raw_p1");
    TEST_ASSERT_EQUAL_UINT32(0x1201u, t->raw_offset);
}

/** @brief Posun ke konci regionu: méně než 4096 bajtů a násobek 8; Ctrl+Down posune o řádek archu; posun přes konec se ořízne. */
static void test_raw_region_end_and_keys(void)
{
    raw_setup();
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    cg_view_ui_opts()->raw_offset = 0xF100;
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT32(0xF100u, t->raw_offset);
    TEST_ASSERT_EQUAL_UINT(0xF00u, t->raw_bytes);
    TEST_ASSERT_EQUAL_UINT(0u, t->raw_bytes % 8u);
    cg_view_ui_opts()->raw_offset = 0x1200;
    cw_frames(2);
    cw_focus_sheet_at(0, 0);
    cw_key_mod(ImGuiKey_DownArrow, true, false);
    TEST_ASSERT_EQUAL_UINT32(0x1200u + 32u * 8u, t->raw_offset);
    cw_key_mod(ImGuiKey_RightArrow, true, false);
    TEST_ASSERT_EQUAL_UINT32(0x1201u + 32u * 8u, t->raw_offset);
    cg_view_ui_opts()->raw_offset = 0x7FFFFF;
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT32(0xFFF8u, t->raw_offset);
    TEST_ASSERT_EQUAL_UINT(8, t->raw_bytes);
}

/** @brief Surový zdroj nemá protějšek v CG-ROM: zvýraznění Differs se netlumí a COMPARE ukáže jen text. */
static void test_raw_no_rom_counterpart(void)
{
    raw_setup();
    cg_view_ui_opts()->hl_differs = 1;
    cw_focus_sheet_at(0, 0);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_FALSE(t->dim_active);
    TEST_ASSERT_FALSE(t->cmp_shown);
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);
}

/** @brief Seznam regionů pro nabídku obsahuje Logical Z80; dvě volání po sobě neudělají nový výčet. */
static void test_raw_region_list(void)
{
    const st_CG_RAW_REGION *list = NULL;
    const unsigned n = cg_window_raw_regions(&list);
    TEST_ASSERT_TRUE(n > 0);
    bool logical = false;
    for (unsigned i = 0; i < n; i++)
        if (list[i].kind == REGION_KIND_LOGICAL && strcmp(list[i].name, "Logical Z80") == 0) logical = true;
    TEST_ASSERT_TRUE(logical);
    const unsigned lk = cg_window_test_lookups();
    TEST_ASSERT_EQUAL_UINT(n, cg_window_raw_regions(&list));
    TEST_ASSERT_EQUAL_UINT(lk, cg_window_test_lookups());
}

/** @brief Region, který v sestavě není (PCG MZ-1500 na MZ-800): upozornění 2. */
static void test_raw_missing_region(void)
{
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->source = CG_SOURCE_RAW;
    o->raw_kind = REGION_KIND_PCG_1500;
    o->raw_sub_id = 0;
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_RAW, t->source);
    TEST_ASSERT_EQUAL_INT(2, t->notice);
    TEST_ASSERT_EQUAL_UINT(0, t->raw_bytes);
}

/**
 * @brief Region připojený až za běhu okna (Memext, výčet regionů nikdo jiný neudělá): zdroj se do mezí opakovaného
 *        výčtu obnoví a nabídka regionů ho nabídne; výčet neběží každý snímek.
 */
static void test_raw_region_appears_later(void)
{
    g_memext.connection = MEMEXT_CONNECTION_NO;
    dbgapi_regions_refresh();
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->source = CG_SOURCE_RAW;
    o->raw_kind = REGION_KIND_MEMEXT_RAM;
    o->raw_sub_id = 0;
    o->raw_offset = 0;
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(2, t->notice);
    const unsigned lk0 = cg_window_test_lookups();
    cw_frames(10);
    TEST_ASSERT_TRUE_MESSAGE(cg_window_test_lookups() - lk0 <= 1u, "-- no enumeration every frame");

    /* karta se připojí; výčet regionů nikdo jiný neudělá */
    g_memext.connection = MEMEXT_CONNECTION_YES;
    g_memext.type = MEMEXT_TYPE_LUFTNER;
    g_memext.RAM[0] = 0xA5;
    cw_frames(CG_WINDOW_RESCAN_FILLS + 2);
    TEST_ASSERT_EQUAL_INT(0, t->notice);
    TEST_ASSERT_EQUAL_UINT(4096, t->raw_bytes);
    const st_CG_RAW_REGION *list = NULL;
    const unsigned n = cg_window_raw_regions(&list);
    bool memext = false;
    for (unsigned i = 0; i < n; i++)
        if (list[i].kind == REGION_KIND_MEMEXT_RAM) memext = true;
    TEST_ASSERT_TRUE_MESSAGE(memext, "-- the Region menu offers the new region");
    g_memext.connection = MEMEXT_CONNECTION_NO;
    dbgapi_regions_refresh();
}

/** @brief Posun surového zdroje (tlačítka +1 a -8) při nedostupném regionu uložený posun nezmění. */
static void test_raw_shift_keeps_offset_when_missing(void)
{
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->source = CG_SOURCE_RAW;
    o->raw_kind = REGION_KIND_PCG_1500;
    o->raw_sub_id = 0;
    o->raw_offset = 0x1234;
    cw_frames(3);
    cw_click_mark("cg.raw_p1");
    TEST_ASSERT_EQUAL_INT(0x1234, o->raw_offset);
    cw_click_mark("cg.raw_m8");
    TEST_ASSERT_EQUAL_INT(0x1234, o->raw_offset);
}

/** @brief Freeze a přepnutí zdroje: příznaky se přepočítají ze zmrazeného snímku nového zdroje (Differs, bez Changed). */
static void test_freeze_source_switch_flags(void)
{
    cw_frames(3);
    flip_cgram(CHAR41_ROW3);
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->n_differs);
    TEST_ASSERT_EQUAL_UINT(1, t->n_changed);
    cw_click_mark("cg.freeze");
    TEST_ASSERT_TRUE(t->frozen);
    cw_choose_source(CG_SOURCE_CGROM);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGROM, t->source);
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);
    TEST_ASSERT_EQUAL_UINT(0, t->n_changed);
    cw_choose_source(CG_SOURCE_CGRAM);
    TEST_ASSERT_EQUAL_UINT(1, t->n_differs);
    TEST_ASSERT_EQUAL_UINT(0, t->n_changed);
    TEST_ASSERT_TRUE(t->frozen);
}

/** @brief Zavření okna (Esc i zvenku) zmrazení zruší; změna z doby zavření se po otevření neoznačí jako Changed. */
static void test_close_unfreezes(void)
{
    cw_frames(3);
    cw_click_mark("cg.freeze");
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->frozen);
    cw_escape();
    TEST_ASSERT_FALSE(s_cw_open);
    s_cw_open = true;
    cw_frames(2);
    TEST_ASSERT_FALSE(cg_view_ui_test_state()->frozen);

    cw_click_mark("cg.freeze");
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->frozen);
    s_cw_open = false;
    cw_frames(2);
    flip_cgram(CHAR41_ROW3);
    s_cw_open = true;
    cw_frames(2);
    TEST_ASSERT_FALSE(cg_view_ui_test_state()->frozen);
    TEST_ASSERT_EQUAL_UINT(0, cg_view_ui_test_state()->n_changed);
    TEST_ASSERT_EQUAL_UINT(1, cg_view_ui_test_state()->n_differs);
}

/* ================================================================
 * Export PNG a volby v INI
 * ================================================================ */

/**
 * @brief Šířka a výška z hlavičky IHDR obrázku PNG (po kontrole signatury).
 * @param png Data PNG.
 * @param len Délka.
 * @param[out] w Šířka.
 * @param[out] h Výška.
 */
static void png_size(const uint8_t *png, size_t len, unsigned *w, unsigned *h)
{
    static const uint8_t k_sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    TEST_ASSERT_NOT_NULL(png);
    TEST_ASSERT_TRUE(len > 24);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_sig, png, 8);
    TEST_ASSERT_EQUAL_MEMORY("IHDR", png + 12, 4);
    *w = ((unsigned)png[16] << 24) | ((unsigned)png[17] << 16) | ((unsigned)png[18] << 8) | png[19];
    *h = ((unsigned)png[20] << 24) | ((unsigned)png[21] << 16) | ((unsigned)png[22] << 8) | png[23];
}

/** @brief Export celého archu CG-RAM (2x bez mřížky) = 512 x 256; výběr 2 x 2 (1x) = 16 x 16. */
static void test_export_png_sizes(void)
{
    cw_frames(3);
    const st_CG_SNAPSHOT *snap = cg_window_test_fill();
    size_t len = 0;
    unsigned w = 0, h = 0;
    uint8_t *png = cg_view_ui_test_export_png(snap, false, 2, false, &len);
    png_size(png, len, &w, &h);
    TEST_ASSERT_EQUAL_UINT(512, w);
    TEST_ASSERT_EQUAL_UINT(256, h);
    g_free(png);
    cw_drag(cw_cell_center(0, 0), cw_cell_center(1, 1));
    png = cg_view_ui_test_export_png(cg_window_test_fill(), true, 1, false, &len);
    png_size(png, len, &w, &h);
    TEST_ASSERT_EQUAL_UINT(16, w);
    TEST_ASSERT_EQUAL_UINT(16, h);
    g_free(png);
}

/** @brief Export PNG... otevře dialog; Esc ho zavře a okno zůstane otevřené. */
static void test_export_dialog_esc(void)
{
    cw_frames(3);
    cw_click_mark("cg.export");
    cw_frames(2);
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->export_open);
    cw_escape();
    TEST_ASSERT_FALSE(cg_view_ui_test_state()->export_open);
    TEST_ASSERT_TRUE(s_cw_open);
}

/** @brief Modul INI [CG_EDITOR_UI]: sběr voleb do prvků a přenesení hodnot prvků do voleb. */
static void test_ini_options(void)
{
    imgui_cg_window_cfg_init();
    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, (char *)"CG_EDITOR_UI");
    TEST_ASSERT_NOT_NULL(cmod);
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->source = CG_SOURCE_CGROM;
    o->sheet_width = 16;
    o->sets_place = CG_SETS_SIDE;
    o->ink = 2;
    o->paper = 5;
    o->hl_differs = 1;
    o->ascii_jp = 1;
    o->raw_kind = REGION_KIND_RAM;
    o->raw_offset = 0x1234;
    o->raw_bit7 = 1;
    cfgmodule_collect(cmod, CFGOWNER_ALL);
    TEST_ASSERT_EQUAL_UINT(CG_SOURCE_CGROM, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"source"));
    TEST_ASSERT_EQUAL_UINT(16, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"sheet_width"));
    TEST_ASSERT_EQUAL_UINT(CG_SETS_SIDE, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"sets_place"));
    TEST_ASSERT_EQUAL_UINT(2, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"ink"));
    TEST_ASSERT_EQUAL_UINT(5, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"paper"));
    TEST_ASSERT_EQUAL_INT(1, cfgmodule_get_element_bool_value_by_name(cmod, (char *)"hl_differs"));
    TEST_ASSERT_EQUAL_INT(1, cfgmodule_get_element_bool_value_by_name(cmod, (char *)"ascii_jp"));
    TEST_ASSERT_EQUAL_UINT(REGION_KIND_RAM, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"raw_kind"));
    TEST_ASSERT_EQUAL_UINT(0x1234, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"raw_offset"));
    TEST_ASSERT_EQUAL_INT(1, cfgmodule_get_element_bool_value_by_name(cmod, (char *)"raw_bit7"));
    /* opačný směr: hodnota prvku (jako po načtení INI) do voleb */
    cfgelement_set_unsigned_value(cfgmodule_get_element_by_name(cmod, (char *)"zoom"), 5);
    cfgelement_set_unsigned_value(cfgmodule_get_element_by_name(cmod, (char *)"sheet_width"), 48);
    cfgmodule_propagate(cmod);
    TEST_ASSERT_EQUAL_INT(5, o->zoom);
    TEST_ASSERT_EQUAL_INT(48, o->sheet_width);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_window_default_source);
    RUN_TEST(test_differs_and_changed);
    RUN_TEST(test_picture_mode_notice);
    RUN_TEST(test_source_menu_switch);
    RUN_TEST(test_freeze);
    RUN_TEST(test_closed_window_forgets_history);
    RUN_TEST(test_mz700_snapshot_sources);
    RUN_TEST(test_glue_no_repeated_lookup);
    RUN_TEST(test_sheet_click_and_drag);
    RUN_TEST(test_sheet_keys);
    RUN_TEST(test_sheet_wheel_zoom);
    RUN_TEST(test_sheet_dim_differs);
    RUN_TEST(test_window_fits_1920);
    RUN_TEST(test_keys_not_routed_to_machine);
    RUN_TEST(test_mz700_pcg_ram_sheet);
    RUN_TEST(test_card_character_cgram_and_cgrom);
    RUN_TEST(test_card_ascii);
    RUN_TEST(test_copy_bytes);
    RUN_TEST(test_show_in_memory_browser);
    RUN_TEST(test_char_field_jump);
    RUN_TEST(test_card_compare);
    RUN_TEST(test_mz700_card_and_compare);
    RUN_TEST(test_row2_wraps_at_820);
    RUN_TEST(test_empty_place_card);
    RUN_TEST(test_raw_region_bytes_and_bits);
    RUN_TEST(test_raw_region_end_and_keys);
    RUN_TEST(test_raw_no_rom_counterpart);
    RUN_TEST(test_raw_region_list);
    RUN_TEST(test_raw_missing_region);
    RUN_TEST(test_raw_region_appears_later);
    RUN_TEST(test_raw_shift_keeps_offset_when_missing);
    RUN_TEST(test_freeze_source_switch_flags);
    RUN_TEST(test_close_unfreezes);
    RUN_TEST(test_export_png_sizes);
    RUN_TEST(test_export_dialog_esc);
    RUN_TEST(test_ini_options);
    return UNITY_END();
}
