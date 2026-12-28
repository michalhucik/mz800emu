/**
 * @file   test_cg_screen.cpp
 * @brief  Testy okna Character Generator: text obrazovky ve snímku a pohled Screen (skutečné jádro MZ-800).
 *
 * Lepidlo plní text obrazovky (`scr` snímku) z regionů VRAM znaků a atributů, režim kreslení
 * textu z registru DMD a offsety řádků z čítače adresy řádku GDG (kopie stavu GDG). Testy
 * ověřují režim MZ-700 (DMD 08h), režim MZ-800 (DMD 00h), DMD 0Ch, posun začátku řádku textu,
 * zmrazení a počet výčtů regionů. Plnění na MZ-700 a MZ-1500 testy nepokrývají (překládají se
 * jen pro MZ-800); pohled Screen na těchto strojích ověřují snímky složené ručně.
 *
 * Pohled Screen: přepínač, klik na buňku (výběr znaku v archu podle zobrazeného zdroje), posun
 * začátku řádku, režimy DMD, výskyty vybraných znaků, klávesy mapy, zvětšení kolečkem,
 * dvojklik na plátno, rozvržení okna a úpravy textu (Edit text).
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

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "emulator/cfgmain.h"
#include "emulator/debugger/cg/cg_screen.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "libs/cfgfile/cfgelement.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"

#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/main_window_focus.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"

#include "cg_test_util.h"

void setUp(void)
{
    cw_test_setup();
}

void tearDown(void)
{
    cw_test_teardown();
}

/* ================================================================
 * Snímek: text obrazovky
 * ================================================================ */

/** @brief Režim MZ-700 (DMD 08h): text, generátor CG-RAM, offsety r * 40, adresy a bajty buňky. */
static void test_snap_text_mz700_mode(void)
{
    cw_core_text_set(497, 0x41, 0x71);
    const st_CG_SNAPSHOT *sn = cg_window_test_fill();
    const st_CG_SCREEN_SNAP *s = &sn->scr;
    TEST_ASSERT_TRUE(s->available);
    TEST_ASSERT_EQUAL_INT(CG_SCR_TEXT, s->mode);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, s->gen_source);
    TEST_ASSERT_TRUE(s->rows_regular);
    for (unsigned r = 0; r < CG_SCREEN_ROWS; r++) TEST_ASSERT_EQUAL_UINT16(r * 40u, s->row_off[r]);
    TEST_ASSERT_EQUAL_HEX32(0xD000, s->chr_bus);
    TEST_ASSERT_EQUAL_HEX32(0xD800, s->attr_bus);
    TEST_ASSERT_EQUAL_INT((int)REGION_KIND_VRAM_700_CHAR, s->chr_kind);
    TEST_ASSERT_EQUAL_INT(0, s->chr_sub_id);
    TEST_ASSERT_EQUAL_HEX8(0x41, s->chr[497]);
    TEST_ASSERT_EQUAL_HEX8(0x71, s->attr[497]);
    TEST_ASSERT_FALSE(s->pcg1500_layer);
    TEST_ASSERT_FALSE(s->device_rows);
}

/** @brief Režim MZ-800 (DMD 00h) a DMD 0Ch. */
static void test_snap_modes(void)
{
    cw_core_dmd(0x00);
    TEST_ASSERT_EQUAL_INT(CG_SCR_MZ800_GRAPHICS, cg_window_test_fill()->scr.mode);
    cw_core_dmd(0x0C);
    TEST_ASSERT_EQUAL_INT(CG_SCR_MZ800_DMD0C, cg_window_test_fill()->scr.mode);
    cw_core_dmd(0x0B);
    TEST_ASSERT_EQUAL_INT(CG_SCR_TEXT, cg_window_test_fill()->scr.mode);
}

/** @brief Čítač adresy řádku 25 na řádku textu 0: řádek začíná na offsetu 1000, rozložení není ustálené. */
static void test_snap_row_addr(void)
{
    cw_core_row_addr(0, 25);
    const st_CG_SNAPSHOT *sn = cg_window_test_fill();
    TEST_ASSERT_EQUAL_UINT16(1000, sn->scr.row_off[0]);
    TEST_ASSERT_EQUAL_UINT16(40, sn->scr.row_off[1]);
    TEST_ASSERT_FALSE(sn->scr.rows_regular);
    cw_core_row_addr_reset();
    TEST_ASSERT_TRUE(cg_window_test_fill()->scr.rows_regular);
}

/** @brief Zmrazení: změna VRAM se do snímku nedostane; po zrušení zmrazení ano. */
static void test_snap_frozen(void)
{
    cw_core_text_set(10, 0x11, 0x70);
    cw_frames(2);
    cw_click_mark("cg.freeze");
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->frozen);
    cw_core_text_set(10, 0x22, 0x71);
    TEST_ASSERT_EQUAL_HEX8(0x11, cg_window_test_fill()->scr.chr[10]);
    cw_click_mark("cg.freeze");
    TEST_ASSERT_FALSE(cg_view_ui_test_state()->frozen);
    TEST_ASSERT_EQUAL_HEX8(0x22, cg_window_test_fill()->scr.chr[10]);
    TEST_ASSERT_EQUAL_HEX8(0x71, cg_window_test_fill()->scr.attr[10]);
}

/** @brief Dvě plnění po sobě neudělají nový výčet regionů. */
static void test_snap_no_relookup(void)
{
    (void)cg_window_test_fill();
    const unsigned n = cg_window_test_lookups();
    (void)cg_window_test_fill();
    (void)cg_window_test_fill();
    TEST_ASSERT_EQUAL_UINT(n, cg_window_test_lookups());
}

/* ================================================================
 * Pohled Screen: mapa
 * ================================================================ */

/** @brief Celá VRAM textu: znak 00h, atribut 70h (bílá na černé, sada 1). */
static void screen_clear(void)
{
    for (uint32_t off = 0; off < CG_SCREEN_VRAM; off++) cw_core_text_set(off, 0x00, 0x70);
}

/** @brief Přepne pohled kliknutím na třetí segment přepínače (Screen) a nechá proběhnout pár snímků. */
static void view_screen(void)
{
    cw_frames(2);
    const ImVec4 r = ui_test_rect("cg.view");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, "cg.view");
    cw_click_at(ImVec2(r.x + (r.z - r.x) * (5.0f / 6.0f), (r.y + r.w) * 0.5f));
    cw_frames(2);
}

/** @brief Klik na buňku mapy (col, row); před klikem 30 snímků, aby dva kliky na tutéž buňku nebyly dvojklik. */
static void click_cell(unsigned col, unsigned row)
{
    cw_frames(30);
    cw_click_at(cw_scr_cell_center(col, row));
}

/** @brief Přepínač pohledu přepne na Screen; mapa se kreslí a zůstane i po dalších snímcích. */
static void test_screen_switch(void)
{
    view_screen();
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(CG_VIEW_SCREEN, cg_view_ui_opts()->view);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_SCREEN, t->view);
    TEST_ASSERT_TRUE(t->scr_shown);
    TEST_ASSERT_EQUAL_INT(0, t->scr_text);
    TEST_ASSERT_EQUAL_INT(0, t->scr_notice);
    cw_frames(5);
    TEST_ASSERT_TRUE(t->scr_shown);
    TEST_ASSERT_TRUE(t->scr_zoom_px >= 1);
}

/** @brief Modul INI [CG_EDITOR_UI]: pohled Screen a volby mapy se sbírají do prvků a čtou z nich. */
static void test_screen_ini(void)
{
    imgui_cg_window_cfg_init();
    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, (char *)"CG_EDITOR_UI");
    TEST_ASSERT_NOT_NULL(cmod);
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->view = CG_VIEW_SCREEN;
    o->scr_zoom = 3;
    o->scr_grid = 0;
    o->scr_hl_sel = 0;
    o->hl_used = 1;
    cfgmodule_collect(cmod, CFGOWNER_ALL);
    TEST_ASSERT_EQUAL_INT(1, cfgmodule_get_element_bool_value_by_name(cmod, (char *)"hl_used"));
    TEST_ASSERT_EQUAL_UINT(CG_VIEW_SCREEN, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"view"));
    TEST_ASSERT_EQUAL_UINT(3, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"scr_zoom"));
    TEST_ASSERT_EQUAL_INT(0, cfgmodule_get_element_bool_value_by_name(cmod, (char *)"scr_grid"));
    TEST_ASSERT_EQUAL_INT(0, cfgmodule_get_element_bool_value_by_name(cmod, (char *)"scr_hl_sel"));
    /* opačný směr: hodnoty prvků (jako po načtení INI) do voleb */
    cfgelement_set_unsigned_value(cfgmodule_get_element_by_name(cmod, (char *)"scr_zoom"), CG_VIEW_ZOOM_FIT_WIDTH);
    cfgelement_set_bool_value(cfgmodule_get_element_by_name(cmod, (char *)"scr_grid"), 1);
    cfgelement_set_bool_value(cfgmodule_get_element_by_name(cmod, (char *)"scr_hl_sel"), 1);
    cfgelement_set_unsigned_value(cfgmodule_get_element_by_name(cmod, (char *)"view"), CG_VIEW_SCREEN);
    o->view = CG_VIEW_SHEET;
    cfgmodule_propagate(cmod);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_SCREEN, o->view);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_ZOOM_FIT_WIDTH, o->scr_zoom);
    TEST_ASSERT_EQUAL_INT(1, o->scr_grid);
    TEST_ASSERT_EQUAL_INT(1, o->scr_hl_sel);
}

/** @brief Klik na buňku (17, 12) vybere v archu znak buňky; atribut s bitem 7 vybere znak sady 2. */
static void test_screen_click_selects(void)
{
    screen_clear();
    cw_core_text_set(12 * 40 + 17, 0x41, 0x71);
    view_screen();
    click_cell(17, 12);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(17, t->scr_cur_col);
    TEST_ASSERT_EQUAL_INT(12, t->scr_cur_row);
    TEST_ASSERT_EQUAL_INT(65, t->sel_first);
    cw_core_text_set(12 * 40 + 17, 0x41, 0xF1);
    click_cell(17, 12);
    TEST_ASSERT_EQUAL_INT(256 + 65, t->sel_first);
}

/** @brief Zdroj CG-ROM: klik vybere tentýž index. Surový zdroj: výběr se nezmění a stavový řádek varuje. */
static void test_screen_click_other_sources(void)
{
    screen_clear();
    cw_core_text_set(12 * 40 + 17, 0x41, 0x71);
    view_screen();
    cw_choose_source(CG_SOURCE_CGROM);
    click_cell(17, 12);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGROM, t->source);
    TEST_ASSERT_EQUAL_INT(65, t->sel_first);
    cw_choose_source(CG_SOURCE_RAW);
    cw_frames(2);
    const int before = t->sel_first;
    click_cell(17, 12);
    TEST_ASSERT_EQUAL_INT(before, t->sel_first);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_WARN, t->status_tone);
    TEST_ASSERT_TRUE(t->status_text[0] != 0);
}

/** @brief Čítač adresy řádku 25 na řádku textu 0: pruh 2 a buňka (24, 0) leží na offsetu 0 VRAM. */
static void test_screen_row_addr(void)
{
    screen_clear();
    cw_core_text_set(0, 0x42, 0x70);
    cw_core_text_set(24, 0x43, 0x70);
    cw_core_row_addr(0, 25);
    view_screen();
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(2, t->scr_notice);
    click_cell(24, 0);
    TEST_ASSERT_EQUAL_INT(0x42, t->sel_first);
}

/** @brief DMD 00h: místo mapy text "MZ-800 mode"; DMD 0Ch: mapa s pruhem 1. */
static void test_screen_modes(void)
{
    view_screen();
    cw_core_dmd(0x00);
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, t->scr_text);
    TEST_ASSERT_FALSE(t->scr_shown);
    TEST_ASSERT_EQUAL_INT(0, t->scr_zoom_px);
    cw_core_dmd(0x0C);
    cw_frames(3);
    TEST_ASSERT_TRUE(t->scr_shown);
    TEST_ASSERT_EQUAL_INT(0, t->scr_text);
    TEST_ASSERT_EQUAL_INT(1, t->scr_notice);
}

/** @brief Výskyty: tři buňky se znakem 41h; vypnutí Selected characters; výběr archu 2 x 1 počítá buňky obou znaků. */
static void test_screen_occurrences(void)
{
    screen_clear();
    cw_core_text_set(5, 0x41, 0x70);
    cw_core_text_set(100, 0x41, 0x71);
    cw_core_text_set(999, 0x41, 0x72);
    cw_core_text_set(300, 0x42, 0x70);
    cw_core_text_set(301, 0x42, 0x70);
    cw_core_text_set(302, 0x41, 0xF0); /* sada 2: jiný glyf */
    view_screen();
    click_cell(5, 0);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(65, t->sel_first);
    TEST_ASSERT_EQUAL_INT(3, t->scr_occurrences);
    cw_click_mark("cg.scr_hl_sel");
    TEST_ASSERT_EQUAL_INT(0, cg_view_ui_opts()->scr_hl_sel);
    TEST_ASSERT_EQUAL_INT(0, t->scr_occurrences);
    cw_click_mark("cg.scr_hl_sel");
    TEST_ASSERT_EQUAL_INT(3, t->scr_occurrences);
    /* zmenšený arch (šířka 32): znak 65 je na pozici (1, 2), znak 66 na (2, 2) */
    const ImVec4 r = ui_test_rect("cg.mini");
    TEST_ASSERT_TRUE(r.z > r.x);
    const float cell = (r.z - r.x) / (float)t->sheet_cols;
    cw_frames(30);
    cw_drag(ImVec2(r.x + 1.5f * cell, r.y + 2.5f * cell), ImVec2(r.x + 2.5f * cell, r.y + 2.5f * cell));
    TEST_ASSERT_EQUAL_INT(2, t->sel_count);
    TEST_ASSERT_EQUAL_INT(5, t->scr_occurrences);
}

/** @brief Výsledek pravidla aplikace pro klávesy emulovaného stroje z posledního snímku s hlavním oknem. */
static bool s_main_keyboard = true;

/** @brief Snímek s náhradou hlavního okna emulátoru (pravidlo main_window_keyboard_focus()) a s oknem. */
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

/** @brief Klávesy mapy: šipka a End posunou kurzor a vyberou znak; Delete nic nezapíše; Ctrl+Z vrátí úpravu; písmeno nejde ke stroji. */
static void test_screen_keys(void)
{
    screen_clear();
    cw_core_text_set(12 * 40 + 17, 0x41, 0x70);
    cw_core_text_set(12 * 40 + 18, 0x45, 0x70);
    cw_core_text_set(12 * 40 + 39, 0x47, 0x70);
    /* úprava v pohledu Sheet: Delete vymaže znak 2 (vznikne krok undo) */
    cw_focus_sheet_at(2, 0);
    cw_key_mod(ImGuiKey_Delete, false, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);

    view_screen();
    click_cell(17, 12);
    TEST_ASSERT_EQUAL_INT(65, t->sel_first);
    cw_key_mod(ImGuiKey_RightArrow, false, false);
    TEST_ASSERT_EQUAL_INT(18, t->scr_cur_col);
    TEST_ASSERT_EQUAL_INT(0x45, t->sel_first);
    cw_key_mod(ImGuiKey_End, false, false);
    TEST_ASSERT_EQUAL_INT(39, t->scr_cur_col);
    TEST_ASSERT_EQUAL_INT(0x47, t->sel_first);
    const unsigned writes = cg_window_test_write_calls();
    cw_key_mod(ImGuiKey_Delete, false, false);
    cw_key_mod(ImGuiKey_H, false, false);
    TEST_ASSERT_EQUAL_UINT(writes, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_INT(CG_VIEW_SCREEN, t->view);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_UINT(1, t->redo_count);

    /* náhrada hlavního okna při prvním objevení bere fokus: klik do mapy ho vrátí oknu */
    for (int i = 0; i < 3; i++) frame_with_main();
    for (int i = 0; i < 30; i++) frame_with_main();
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 p = cw_scr_cell_center(17, 12);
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
}

/** @brief Ctrl + kolečko nad mapou mění jen zvětšení mapy. */
static void test_screen_wheel_zoom(void)
{
    view_screen();
    const int z0 = cg_view_ui_test_state()->scr_zoom_px;
    TEST_ASSERT_TRUE(z0 >= 1);
    cw_wheel_at(cw_scr_cell_center(5, 5), 1.0f);
    TEST_ASSERT_EQUAL_INT(z0 + 1, cg_view_ui_opts()->scr_zoom);
    TEST_ASSERT_EQUAL_INT(z0 + 1, cg_view_ui_test_state()->scr_zoom_px);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_ZOOM_FIT_WIDTH, cg_view_ui_opts()->zoom);
    TEST_ASSERT_EQUAL_INT(0, cg_view_ui_opts()->cnv_zoom);
}

/** @brief Dvojklik na buňku přepne na pohled Canvas se znakem buňky. */
static void test_screen_double_click(void)
{
    screen_clear();
    cw_core_text_set(3 * 40 + 4, 0x44, 0x70);
    view_screen();
    cw_frames(30);
    const ImVec2 p = cw_scr_cell_center(4, 3);
    cw_click_at(p);
    cw_click_at(p);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_CANVAS, cg_view_ui_opts()->view);
    TEST_ASSERT_EQUAL_INT(0x44, cg_view_ui_test_state()->sel_first);
}

/** @brief Snímek MZ-700 bez lepidla: obrazovka 40 x 25, generátor karty PCG-700, znak 90h na buňce (0, 0) a 41h na (1, 0). */
static void snap_mz700_screen(void)
{
    cw_snap_mz700();
    st_CG_SOURCE_INFO *ram = &s_cw_snap.src[CG_SOURCE_PCG700_RAM];
    ram->available = true;
    ram->bytes = 2048;
    st_CG_SOURCE_INFO *eff = &s_cw_snap.src[CG_SOURCE_PCG700_EFFECTIVE];
    eff->available = true;
    eff->bytes = 4096;
    s_cw_snap.pcg700_connected = true;
    s_cw_snap.pcg700_display = true;
    st_CG_SCREEN_SNAP *s = &s_cw_snap.scr;
    s->available = true;
    s->mode = CG_SCR_TEXT;
    s->gen_source = CG_SOURCE_PCG700_EFFECTIVE;
    s->rows_regular = true;
    s->chr_bus = 0xD000;
    s->attr_bus = 0xD800;
    s->chr_kind = (int)REGION_KIND_VRAM_700_CHAR;
    for (unsigned r = 0; r < CG_SCREEN_ROWS; r++) s->row_off[r] = (uint16_t)(r * 40u);
    memset(s->attr, 0x70, sizeof(s->attr));
    s->chr[0] = 0x90;
    s->chr[1] = 0x41;
    cg_view_ui_opts()->source = CG_SOURCE_PCG700_RAM;
    cg_view_ui_opts()->view = CG_VIEW_SCREEN;
}

/** @brief MZ-700 a MZ-1500 (snímek složený ručně): výběr podle zdroje, pruhy 3 a 4, text 2. */
static void test_screen_other_machines(void)
{
    snap_mz700_screen();
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->scr_shown);
    click_cell(0, 0);
    TEST_ASSERT_EQUAL_INT(16, t->sel_first);
    click_cell(1, 0);
    TEST_ASSERT_EQUAL_INT(16, t->sel_first);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_WARN, t->status_tone);
    s_cw_snap.scr.device_rows = true;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(3, t->scr_notice);
    s_cw_snap.scr.device_rows = false;
    s_cw_snap.machine = CG_MACHINE_MZ1500;
    s_cw_snap.scr.pcg1500_layer = true;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(4, t->scr_notice);
    s_cw_snap.scr.available = false;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(2, t->scr_text);
    TEST_ASSERT_FALSE(t->scr_shown);
}

/**
 * @brief MZ-1500 (snímek složený ručně): mapa i karta CELL kreslí přes paletu 0F1h jako stroj;
 *        karta drží barvu atributu i barvu na obrazovce; bez palety (jiné stroje) barvy atributu.
 */
static void test_screen_palette_mz1500(void)
{
    snap_mz700_screen();
    s_cw_snap.machine = CG_MACHINE_MZ1500;
    s_cw_snap.pcg700_connected = false;
    s_cw_snap.pcg700_display = false;
    s_cw_snap.scr.attr[0] = 0x71;
    cw_frames(2);
    click_cell(0, 0);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(7, t->cell_fg);
    TEST_ASSERT_EQUAL_INT(7, t->cell_fg_shown);
    TEST_ASSERT_EQUAL_INT(1, t->cell_bg_shown);
    static uint8_t want[CG_SCREEN_H][CG_SCREEN_W];
    st_CG_SCREEN_SRC src = {s_cw_snap.scr.chr, s_cw_snap.scr.attr, s_cw_snap.src[s_cw_snap.scr.gen_source].data,
                            s_cw_snap.scr.row_off, NULL};
    cg_screen_render(&src, want);
    TEST_ASSERT_EQUAL_MEMORY(want, cg_view_ui_test_screen_colors(), sizeof(want));

    static const uint8_t pal[8] = {4, 5, 6, 7, 0, 1, 2, 3};
    s_cw_snap.scr.palette_on = true;
    memcpy(s_cw_snap.scr.palette, pal, sizeof(pal));
    cw_frames(2);
    click_cell(0, 0);
    TEST_ASSERT_EQUAL_INT(7, t->cell_fg);
    TEST_ASSERT_EQUAL_INT(1, t->cell_bg);
    TEST_ASSERT_EQUAL_INT(3, t->cell_fg_shown);
    TEST_ASSERT_EQUAL_INT(5, t->cell_bg_shown);
    src.palette = pal;
    cg_screen_render(&src, want);
    TEST_ASSERT_EQUAL_MEMORY(want, cg_view_ui_test_screen_colors(), sizeof(want));
    TEST_ASSERT_EQUAL_UINT8(5, cg_view_ui_test_screen_colors()[0]); /* buňka (0, 0), bod 0: pozadí 1 -> 5 */
}

/* ================================================================
 * Karta CELL a použití znaků
 * ================================================================ */

/** @brief Karta CELL buňky (17, 12) se znakem 41h a atributem 71h; Show in Memory Browser skočí na buňku ve VRAM znaků. */
static void test_cell_card(void)
{
    screen_clear();
    cw_core_text_set(12 * 40 + 17, 0x41, 0x71);
    view_screen();
    click_cell(17, 12);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(497, t->cell_offset);
    TEST_ASSERT_EQUAL_HEX32(0xD1F1, t->cell_bus);
    TEST_ASSERT_EQUAL_INT(0x41, t->cell_code);
    TEST_ASSERT_EQUAL_INT(0, t->cell_set);
    TEST_ASSERT_EQUAL_INT(0x71, t->cell_attr);
    TEST_ASSERT_EQUAL_INT(7, t->cell_fg);
    TEST_ASSERT_EQUAL_INT(1, t->cell_bg);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, t->cell_gen_source);
    cw_click_mark("cg.cell_show_mem");
    TEST_ASSERT_EQUAL_INT(1, s_cw_mb_calls);
    TEST_ASSERT_EQUAL_INT((int)REGION_KIND_VRAM_700_CHAR, s_cw_mb_kind);
    TEST_ASSERT_EQUAL_INT(0, s_cw_mb_sub);
    TEST_ASSERT_EQUAL_UINT32(497, s_cw_mb_offset);
}

/** @brief Čítač adresy řádku 25 na řádku textu 0: buňka (24, 0) má offset 0 a adresu 0D000h. */
static void test_cell_card_row_addr(void)
{
    screen_clear();
    cw_core_row_addr(0, 25);
    view_screen();
    click_cell(24, 0);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0, t->cell_offset);
    TEST_ASSERT_EQUAL_HEX32(0xD000, t->cell_bus);
}

/** @brief Obrazovka se znakem 00h a třemi dalšími glyfy (41h ve třech buňkách). */
static void screen_three_glyphs(void)
{
    screen_clear();
    cw_core_text_set(10, 0x41, 0x70);
    cw_core_text_set(20, 0x41, 0x71);
    cw_core_text_set(30, 0x41, 0x72);
    cw_core_text_set(40, 0x42, 0x70);
    cw_core_text_set(50, 0x43, 0x70);
}

/** @brief Počty použití: 4 použité znaky (i 00h); znak 41h ve třech buňkách, nepoužitý 50h v žádné. */
static void test_used_counts(void)
{
    screen_three_glyphs();
    cw_focus_sheet_at(1, 2); /* znak 65 při šířce archu 32 */
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(65, t->sel_first);
    TEST_ASSERT_EQUAL_UINT(4, t->n_used);
    TEST_ASSERT_EQUAL_INT(3, t->char_use);
    cw_focus_sheet_at(16, 2); /* znak 80 = 50h */
    TEST_ASSERT_EQUAL_INT(80, t->sel_first);
    TEST_ASSERT_EQUAL_INT(0, t->char_use);
}

/**
 * @brief Nastaví bajt řádku 3 znaku @p code sady 1 v CG-RAM na negaci bajtu CG-ROM (znak se liší od CG-ROM).
 * @param code Kód znaku.
 */
static void cgram_differ(unsigned code)
{
    const uint8_t b = (uint8_t)~cw_core_cgrom_byte(code * 8u + 3u);
    cw_core_cgram_set(code * 8u + 3u, &b, 1);
}

/** @brief Used on screen tlumí nepoužité znaky; s Differs zároveň zůstane netlumený jen znak odlišný a použitý. */
static void test_used_dimming(void)
{
    screen_three_glyphs();
    cw_frames(3);
    cw_click_mark("cg.hl_used");
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, cg_view_ui_opts()->hl_used);
    TEST_ASSERT_TRUE(t->dim_active);
    TEST_ASSERT_EQUAL_UINT(512 - 4, t->n_dimmed);
    cgram_differ(0x41);
    cgram_differ(0x60);
    cg_view_ui_opts()->hl_differs = 1;
    cw_frames(3);
    TEST_ASSERT_EQUAL_UINT(2, t->n_differs);
    TEST_ASSERT_EQUAL_UINT(512 - 1, t->n_dimmed);
    cg_view_ui_opts()->hl_used = 0;
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(512 - 2, t->n_dimmed);
}

/** @brief DMD 00h a surový zdroj: použití není k dispozici, pole Used on screen je zakázané. */
static void test_used_unavailable(void)
{
    screen_three_glyphs();
    cw_core_dmd(0x00);
    cw_focus_sheet_at(1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(0, t->n_used);
    TEST_ASSERT_EQUAL_INT(-1, t->char_use);
    cw_click_mark("cg.hl_used");
    TEST_ASSERT_EQUAL_INT(0, cg_view_ui_opts()->hl_used);
    cw_core_dmd(0x08);
    cw_choose_source(CG_SOURCE_RAW);
    cw_frames(3);
    TEST_ASSERT_EQUAL_UINT(0, t->n_used);
    TEST_ASSERT_EQUAL_INT(-1, t->char_use);
    cw_click_mark("cg.hl_used");
    TEST_ASSERT_EQUAL_INT(0, cg_view_ui_opts()->hl_used);
}

/** @brief Zdroj CG-ROM na MZ-800 počítá použití podle kódu stejně jako CG-RAM. */
static void test_used_cgrom(void)
{
    screen_three_glyphs();
    cw_choose_source(CG_SOURCE_CGROM);
    cw_focus_sheet_at(1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGROM, t->source);
    TEST_ASSERT_EQUAL_INT(65, t->sel_first);
    TEST_ASSERT_EQUAL_INT(3, t->char_use);
    TEST_ASSERT_EQUAL_UINT(4, t->n_used);
}

/** @brief Snímek MZ-700 ručně, zdroj RAM karty PCG-700: znak 90h sady 2 ve dvou buňkách má index 144 a použití 2. */
static void test_used_mz700(void)
{
    snap_mz700_screen();
    s_cw_snap.scr.chr[0] = 0x00;
    s_cw_snap.scr.chr[1] = 0x00;
    s_cw_snap.scr.chr[7] = 0x90;
    s_cw_snap.scr.attr[7] = 0xF0;
    s_cw_snap.scr.chr[8] = 0x90;
    s_cw_snap.scr.attr[8] = 0xF0;
    cg_view_ui_opts()->view = CG_VIEW_SHEET;
    cw_frames(3);
    /* RAM karty: 128 znaků v sadě, šířka 32: index 144 je na pozici (16, 4) */
    cw_focus_sheet_at(16, 4);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(144, t->sel_first);
    TEST_ASSERT_EQUAL_INT(2, t->char_use);
}

/** @brief Zmrazení: počty použití se nemění, dokud je snímek zmrazený. */
static void test_used_frozen(void)
{
    screen_three_glyphs();
    cw_focus_sheet_at(1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(3, t->char_use);
    cw_click_mark("cg.freeze");
    TEST_ASSERT_TRUE(t->frozen);
    cw_core_text_set(60, 0x41, 0x70);
    cw_frames(3);
    TEST_ASSERT_EQUAL_INT(3, t->char_use);
    cw_click_mark("cg.freeze");
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(4, t->char_use);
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

/** @brief Pohled Screen: okno 1920 x 1040 bez posuvníku; řada 2 při šířce 820 nepřeteče. */
static void test_screen_layout(void)
{
    cw_test_teardown();
    cw_test_setup_size(1920.0f, 1040.0f);
    view_screen();
    cw_frames(3);
    ImGuiWindow *w = cw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, w->ScrollMax.y);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, w->ScrollMax.x);
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->scr_shown);
    for (int i = 0; i < 4; i++) frame_sized(820.0f, 760.0f);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->row2_end_x > 0.0f);
    TEST_ASSERT_TRUE_MESSAGE(t->row2_max_x <= t->row2_end_x + 0.5f, "-- screen row 2 fits into 820 px");
    TEST_ASSERT_TRUE(t->scr_shown);
}

/* ================================================================
 * Úpravy textu obrazovky
 * ================================================================ */

/** @brief Znak ve VRAM jádra. */
static unsigned chr_at(unsigned col, unsigned row)
{
    return cg_window_test_fill()->scr.chr[row * 40u + col];
}

/** @brief Atribut ve VRAM jádra. */
static unsigned attr_at(unsigned col, unsigned row)
{
    return cg_window_test_fill()->scr.attr[row * 40u + col];
}

/** @brief Klik pravým tlačítkem na buňku. */
static void right_click_cell(unsigned col, unsigned row)
{
    const ImVec2 p = cw_scr_cell_center(col, row);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    cw_frame();
    io.AddMouseButtonEvent(1, true);
    cw_frame();
    io.AddMouseButtonEvent(1, false);
    cw_frame();
    cw_mouse_away();
}

/** @brief Prázdná obrazovka, pohled Screen, zapnuté Edit text a štětec (sada 2, kód 41h, barvy 2 na 5) z buňky (39, 24). */
static void text_setup(void)
{
    screen_clear();
    cw_core_text_set(24 * 40 + 39, 0x41, 0xA5);
    view_screen();
    cw_click_mark("cg.text_edit");
    cw_frames(3);
    right_click_cell(39, 24);
    TEST_ASSERT_EQUAL_INT(256 + 0x41, cg_view_ui_test_state()->sel_first);
}

/** @brief Tužka: tah je jeden krok undo, bez mezer; undo a redo z lišty i klávesami, znaky v archu se nemění. */
static void test_text_pencil(void)
{
    text_setup();
    const uint8_t gen = cg_window_test_fill()->src[CG_SOURCE_CGRAM].data[0x41 * 8];
    cw_drag(cw_scr_cell_center(2, 3), cw_scr_cell_center(12, 3));
    for (unsigned c = 2; c <= 12; c++) {
        TEST_ASSERT_EQUAL_HEX8(0x41, chr_at(c, 3));
        TEST_ASSERT_EQUAL_HEX8(0xA5, attr_at(c, 3));
    }
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(13, 3));
    cw_click_mark("cg.text_undo");
    for (unsigned c = 2; c <= 12; c++) {
        TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(c, 3));
        TEST_ASSERT_EQUAL_HEX8(0x70, attr_at(c, 3));
    }
    cw_key_mod(ImGuiKey_Y, true, false);
    TEST_ASSERT_EQUAL_HEX8(0x41, chr_at(12, 3));
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(2, 3));
    TEST_ASSERT_EQUAL_HEX8(gen, cg_window_test_fill()->src[CG_SOURCE_CGRAM].data[0x41 * 8]);
}

/** @brief Jen barvy: znak a sada zůstanou; jen znak: barvy zůstanou. */
static void test_text_parts(void)
{
    text_setup();
    cw_core_text_set(40 + 1, 0x33, 0x9A);
    const ImVec4 r = ui_test_rect("cg.text_what");
    const ImVec2 chr(r.x + (r.z - r.x) * 0.25f, (r.y + r.w) * 0.5f), col(r.x + (r.z - r.x) * 0.75f, (r.y + r.w) * 0.5f);
    cw_click_at(chr);
    click_cell(1, 1);
    TEST_ASSERT_EQUAL_HEX8(0x33, chr_at(1, 1));
    TEST_ASSERT_EQUAL_HEX8(0xAD, attr_at(1, 1)); /* bity 7 a 3 zůstaly */
    cw_click_at(col);
    const unsigned sent = cg_window_test_write_calls();
    click_cell(1, 1); /* nic není zapnuté */
    TEST_ASSERT_EQUAL_UINT(sent, cg_window_test_write_calls());
    cw_click_at(chr);
    cw_core_text_set(40 + 1, 0x33, 0x1A);
    click_cell(1, 1);
    TEST_ASSERT_EQUAL_HEX8(0x41, chr_at(1, 1));
    TEST_ASSERT_EQUAL_HEX8(0x9A, attr_at(1, 1));
}

/** @brief Obdélník (obrys), Esc ho zruší a okno zůstane; výplň vyplní vnitřek. */
static void test_text_rect_fill(void)
{
    text_setup();
    cw_click_mark("cg.text_rect");
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 a = cw_scr_cell_center(5, 5), b = cw_scr_cell_center(10, 9);
    io.AddMousePosEvent(a.x, a.y);
    cw_frame();
    io.AddMouseButtonEvent(0, true);
    cw_frame();
    io.AddMousePosEvent(b.x, b.y);
    cw_frames(2);
    cw_escape();
    io.AddMouseButtonEvent(0, false);
    cw_frames(2);
    TEST_ASSERT_TRUE(s_cw_open);
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(5, 5));
    cw_drag(b, a);
    TEST_ASSERT_EQUAL_HEX8(0x41, chr_at(5, 5));
    TEST_ASSERT_EQUAL_HEX8(0x41, chr_at(10, 9));
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(6, 6));
    cw_click_mark("cg.text_fill");
    click_cell(7, 7);
    TEST_ASSERT_EQUAL_HEX8(0x41, chr_at(6, 6));
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(11, 9));
}

/** @brief Psaní: písmena ve znacích stroje a barvách lišty, přechod na další řádek, Backspace; F nezmrazí. */
static void test_text_typing(void)
{
    text_setup();
    cw_click_mark("cg.text_fill");
    click_cell(39, 24); /* fokus mapy; stejná buňka se nezmění */
    cw_key_mod(ImGuiKey_Home, false, false);
    cw_key_mod(ImGuiKey_UpArrow, false, false);
    cw_key_mod(ImGuiKey_End, false, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(39, t->scr_cur_col);
    TEST_ASSERT_EQUAL_INT(23, t->scr_cur_row);
    TEST_ASSERT_EQUAL_INT(256 + 0x41, t->sel_first); /* šipky výběr na archu nemění */
    ImGui::GetIO().AddInputCharacter('A');
    cw_frame();
    ImGui::GetIO().AddInputCharacter('1');
    cw_key_mod(ImGuiKey_F, false, false);
    TEST_ASSERT_FALSE(t->frozen);
    TEST_ASSERT_EQUAL_HEX8(0x01, chr_at(39, 23)); /* A = 01h, 1 = 21h, sada 1 */
    TEST_ASSERT_EQUAL_HEX8(0x25, attr_at(39, 23));
    TEST_ASSERT_EQUAL_HEX8(0x21, chr_at(0, 24));
    TEST_ASSERT_EQUAL_INT(1, t->scr_cur_col);
    cw_key_mod(ImGuiKey_Backspace, false, false);
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(0, 24));
    TEST_ASSERT_EQUAL_INT(0, t->scr_cur_col);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_SCREEN, t->view);
}

/** @brief Zmrazení, minulost historie a neúspěšný zápis: stroj ani undo se nezmění. */
static void test_text_refused(void)
{
    text_setup();
    cw_click_mark("cg.freeze");
    click_cell(1, 1);
    TEST_ASSERT_EQUAL_UINT(0, cg_window_test_write_calls());
    cw_click_mark("cg.freeze");
    cg_window_test_hist_past(1);
    click_cell(1, 1);
    TEST_ASSERT_EQUAL_INT(CG_WRITE_ERR_HISTORY_PAST, cg_window_write_error());
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(1, 1));
    cg_window_test_hist_past(-1);
    click_cell(1, 1);
    TEST_ASSERT_EQUAL_HEX8(0x41, chr_at(1, 1));
    cw_core_text_set(40 + 1, 0x55, 0x70); /* program buňku přepsal: undo vrátí stav před krokem */
    cw_click_mark("cg.text_undo");
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(1, 1));
    cw_click_mark("cg.text_undo"); /* víc kroků není */
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(1, 1));
}

/** @brief V grafickém režimu MZ-800 Ctrl+Z do VRAM nezapíše a krok undo zůstane. */
static void test_text_undo_in_graphics(void)
{
    text_setup();
    click_cell(1, 1);
    const unsigned calls = cg_window_test_write_calls();
    cw_core_dmd(0x00);
    cw_frames(3);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    cw_core_dmd(0x08);
    cw_frames(3);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(1, 1));
}

/** @brief Klávesa F při tahu tužkou pohled nezmrazí. */
static void test_text_keys_in_stroke(void)
{
    text_setup();
    const ImVec2 p = cw_scr_cell_center(4, 4);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    cw_frame();
    io.AddMouseButtonEvent(0, true);
    cw_frames(2);
    cw_key_mod(ImGuiKey_F, false, false);
    cw_key_mod(ImGuiKey_Enter, false, false);
    TEST_ASSERT_FALSE(cg_view_ui_test_state()->frozen);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_SCREEN, cg_view_ui_test_state()->view);
    io.AddMouseButtonEvent(0, false);
    cw_frames(2);
}

/** @brief Odchod z pohledu při tahu tužkou krok undo uloží. */
static void test_text_leave(void)
{
    text_setup();
    const ImVec2 p = cw_scr_cell_center(4, 4);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    cw_frame();
    io.AddMouseButtonEvent(0, true);
    cw_frames(2);
    cg_view_ui_opts()->view = CG_VIEW_SHEET;
    cw_frames(2);
    io.AddMouseButtonEvent(0, false);
    cw_frames(2);
    TEST_ASSERT_EQUAL_HEX8(0x41, chr_at(4, 4));
    cg_view_ui_opts()->view = CG_VIEW_SCREEN;
    cw_frames(3);
    cw_click_mark("cg.text_undo");
    TEST_ASSERT_EQUAL_HEX8(0x00, chr_at(4, 4));
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_snap_text_mz700_mode);
    RUN_TEST(test_snap_modes);
    RUN_TEST(test_snap_row_addr);
    RUN_TEST(test_snap_frozen);
    RUN_TEST(test_snap_no_relookup);
    RUN_TEST(test_screen_switch);
    RUN_TEST(test_screen_ini);
    RUN_TEST(test_screen_click_selects);
    RUN_TEST(test_screen_click_other_sources);
    RUN_TEST(test_screen_row_addr);
    RUN_TEST(test_screen_modes);
    RUN_TEST(test_screen_occurrences);
    RUN_TEST(test_screen_keys);
    RUN_TEST(test_screen_wheel_zoom);
    RUN_TEST(test_screen_double_click);
    RUN_TEST(test_screen_other_machines);
    RUN_TEST(test_screen_palette_mz1500);
    RUN_TEST(test_screen_layout);
    RUN_TEST(test_cell_card);
    RUN_TEST(test_cell_card_row_addr);
    RUN_TEST(test_used_counts);
    RUN_TEST(test_used_dimming);
    RUN_TEST(test_used_unavailable);
    RUN_TEST(test_used_cgrom);
    RUN_TEST(test_used_mz700);
    RUN_TEST(test_used_frozen);
    RUN_TEST(test_text_pencil);
    RUN_TEST(test_text_parts);
    RUN_TEST(test_text_rect_fill);
    RUN_TEST(test_text_typing);
    RUN_TEST(test_text_refused);
    RUN_TEST(test_text_undo_in_graphics);
    RUN_TEST(test_text_keys_in_stroke);
    RUN_TEST(test_text_leave);
    int result = UNITY_END();
    mztest_teardown();
    return result;
}
