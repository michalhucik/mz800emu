/**
 * @file   test_pcg_edit.cpp
 * @brief  Testy editace znaků okna PCG Editor (zápis do stroje a do projektu, undo a redo, plátno,
 *         transformace a schránka, sada znaků v souboru) bez okna systému.
 *
 * Jako ui-pcg-window: test plní snímek stavu sám a volá tělo okna přímo (MZARCH=800,
 * MZTEST_HEADLESS, bez textur). Zápis do stroje je stub (pcg_test_util.cpp): zapamatuje si
 * volání a bajty zkopíruje do snímku testu, jako by je zapsal stroj. Bajty znaků, které okno
 * ukazuje, dává háček pcg_view_ui_test_char().
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "emulator/debugger/png_encode.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_file.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_project.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_window.h"

#include "pcg_test_util.h"

void setUp(void)
{
    pw_test_setup();
    ui_window_set_global_shortcuts(NULL); /* globální zkratky nastavuje jen test, který je potřebuje */
}

void tearDown(void)
{
    pw_test_teardown();
}

/* ================================================================
 * Pomocníci
 * ================================================================ */

/** @brief Vlastní vzor znaku: bajt i = base + i (24 bajtů). */
static void pe_pattern(uint8_t out[24], uint8_t base)
{
    for (unsigned i = 0; i < 24; i++) out[i] = (uint8_t)(base + i);
}

/** @brief Zapíše vzor do znaku snímku testu (stroj). */
static void pe_snap_char(unsigned code, uint8_t base)
{
    uint8_t b[24];
    pe_pattern(b, base);
    mz1500_pcg_edit_char_set(s_snap.plane, code, b, NULL);
}

/** @brief Ověří bajty znaku, který okno ukazuje: vzor se základem @p base, nebo nuly (@p base == 0). */
static void pe_assert_char(unsigned code, uint8_t base, const char *what)
{
    uint8_t want[24], got[24];
    if (base) pe_pattern(want, base);
    else memset(want, 0, sizeof(want));
    TEST_ASSERT_TRUE_MESSAGE(pcg_view_ui_test_char(code, got), what);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(want, got, 24, what);
}

/** @brief Výběr znaků 000h a 001h (arch šířky 32, pozice (0, 0) a (1, 0)) s fokusem archu. */
static void pe_select_first_two(void)
{
    pw_focus_sheet_at(0, 0);
    pw_key_mod(ImGuiKey_RightArrow, false, true);
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->sel_count);
}

/** @brief Text projektu s rovinami: znaky 000h a 001h se vzory 0x30 a 0x60, bez spritů (uvolnit g_free()). */
static char *pe_project_json(void)
{
    static st_PCG_PROJECT p; /* velká struktura */
    memset(&p, 0, sizeof(p));
    uint8_t b[24];
    pe_pattern(b, 0x30);
    mz1500_pcg_edit_char_set(p.plane, 0x000, b, NULL);
    pe_pattern(b, 0x60);
    mz1500_pcg_edit_char_set(p.plane, 0x001, b, NULL);
    for (int i = 0; i < 8; i++) p.palette[i] = (uint8_t)(7 - i);
    p.port_f0 = 0x01;
    char *json = mz1500_pcg_project_to_json(&p);
    TEST_ASSERT_NOT_NULL(json);
    return json;
}

/** @brief Načte projekt z pe_project_json() (bez potvrzení) a nakreslí několik snímků. */
static void pe_open_project(void)
{
    char *json = pe_project_json();
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, pcg_view_ui_test_project_load(json));
    g_free(json);
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_PROJECT, pcg_view_ui_test_state()->mode);
}

/* ================================================================
 * Režim Live
 * ================================================================ */

/** @brief Delete nad výběrem 2 x 1 zapíše do stroje jedním voláním oba znaky; Ctrl+Z je vrátí, Ctrl+Y znovu vymaže. */
static void test_delete_live_and_undo_redo(void)
{
    pe_snap_char(0x000, 0x10);
    pe_snap_char(0x001, 0x40);
    pw_frames(2);
    pe_select_first_two();

    pw_key_mod(ImGuiKey_Delete, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_edit_set_count(&s_wr_set));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&s_wr_set, 0x000));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&s_wr_set, 0x001));
    pe_assert_char(0x000, 0, "-- character 000h cleared");
    pe_assert_char(0x001, 0, "-- character 001h cleared");
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_EQUAL_UINT(0, t->redo_count);

    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(2, s_wr_calls);
    pe_assert_char(0x000, 0x10, "-- undo restores 000h");
    pe_assert_char(0x001, 0x40, "-- undo restores 001h");
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_UINT(1, t->redo_count);

    pw_key_mod(ImGuiKey_Y, true, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(3, s_wr_calls);
    pe_assert_char(0x000, 0, "-- redo clears 000h again");
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);

    /* Ctrl+Shift+Z je také redo */
    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    pw_key_mod(ImGuiKey_Z, true, true);
    pw_frames(2);
    pe_assert_char(0x001, 0, "-- Ctrl+Shift+Z redoes");
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_EQUAL_UINT(0, t->redo_count);
}

/** @brief Neúspěšný zápis do stroje: žádný krok undo a chybová zpráva ve stavovém řádku. */
static void test_write_failure_keeps_no_undo(void)
{
    pe_snap_char(0x000, 0x10);
    pw_frames(2);
    pw_focus_sheet_at(0, 0);
    s_wr_result = false;
    pw_key_mod(ImGuiKey_Delete, false, false);
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_STRING("Writing to the machine failed.", t->status_msg);
    pe_assert_char(0x000, 0x10, "-- the machine keeps the character");
}

/** @brief Zmrazený pohled v režimu Live: editace zakázaná, Delete nic nezapíše. */
static void test_freeze_blocks_editing(void)
{
    pe_snap_char(0x000, 0x10);
    pw_frames(2);
    pw_focus_sheet_at(0, 0);
    pw_key_mod(ImGuiKey_F, false, false);
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_frozen());
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->edit_blocked);
    pw_key_mod(ImGuiKey_Delete, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(0, pcg_view_ui_test_state()->undo_count);

    pw_key_mod(ImGuiKey_F, false, false);
    pw_frames(2);
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->edit_blocked);
}

/** @brief Undo v Live po změně znaku programem: krok se provede a stavový řádek varuje. */
static void test_undo_conflict_warns(void)
{
    pe_snap_char(0x000, 0x10);
    pw_frames(2);
    pw_focus_sheet_at(0, 0);
    pw_key_mod(ImGuiKey_Delete, false, false);
    pw_frames(2);
    pe_assert_char(0x000, 0, "-- cleared");

    /* program ve stroji znak mezitím přepsal */
    s_snap.plane[1][0x000 * 8 + 5] = 0xA5;
    pw_frames(2);
    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    pe_assert_char(0x000, 0x10, "-- restored anyway");
    TEST_ASSERT_EQUAL_STRING("1 character had been changed by the machine since; restored anyway.", t->status_msg);
}

/* ================================================================
 * Režim Project
 * ================================================================ */

/**
 * @brief Režim Project: Delete mění data projektu (stroj ne), undo je zvlášť; Back to Live s neuloženými
 *        znaky se zeptá (Cancel nechá režim Project); Save project příznak vynuluje a Back to Live pak přepne hned.
 */
static void test_project_edit_confirm_and_save(void)
{
    pe_snap_char(0x000, 0x10);
    pe_open_project();
    pe_assert_char(0x000, 0x30, "-- the window shows the project");
    pe_select_first_two();

    pw_key_mod(ImGuiKey_Delete, false, false);
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    pe_assert_char(0x000, 0, "-- project character 000h cleared");
    pe_assert_char(0x001, 0, "-- project character 001h cleared");
    TEST_ASSERT_TRUE(t->planes_dirty);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    /* stroj beze změny */
    uint8_t want[24], got[24];
    pe_pattern(want, 0x10);
    mz1500_pcg_edit_char_get(s_snap.plane, 0x000, got);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, got, 24);

    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    pe_assert_char(0x000, 0x30, "-- undo in the project");
    pw_key_mod(ImGuiKey_Y, true, false);
    pw_frames(2);
    pe_assert_char(0x000, 0, "-- redo in the project");
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);

    /* Back to Live se zeptá; Cancel (Esc) nechá režim Project */
    pw_click_mark("pcg.live");
    pw_frames(2);
    TEST_ASSERT_TRUE(t->proj_discard_open);
    pw_escape();
    pw_frames(2);
    TEST_ASSERT_FALSE(t->proj_discard_open);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_PROJECT, t->mode);

    /* Save project vynuluje příznak; Back to Live pak přepne hned a undo režimu Live je prázdné */
    char *json = pcg_view_ui_test_project_save(&s_snap);
    TEST_ASSERT_NOT_NULL(json);
    g_free(json);
    pw_frames(2);
    TEST_ASSERT_FALSE(t->planes_dirty);
    pw_click_mark("pcg.live");
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, t->mode);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    pe_assert_char(0x000, 0x10, "-- Live shows the machine");
}

/** @brief Back to Live s neuloženými znaky a potvrzení Discard: režim Live, projektové undo smazané. */
static void test_project_discard_confirmed(void)
{
    pe_open_project();
    pw_focus_sheet_at(0, 0);
    pw_key_mod(ImGuiKey_Delete, false, false);
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->planes_dirty);
    pw_click_mark("pcg.live");
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->proj_discard_open);
    pw_frames(3);
    pw_click_mark("ui.modal_ok");
    pw_frames(3);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, t->mode);
    TEST_ASSERT_FALSE(t->planes_dirty);
    /* znovu otevřený projekt má prázdné undo a původní data */
    pe_open_project();
    TEST_ASSERT_EQUAL_UINT(0, pcg_view_ui_test_state()->undo_count);
    pe_assert_char(0x000, 0x30, "-- reopened project");
}

/** @brief Open project se zeptá i při neuložených znacích projektu bez spritů. */
static void test_open_project_asks_with_dirty_planes(void)
{
    pe_open_project();
    pw_focus_sheet_at(0, 0);
    pw_key_mod(ImGuiKey_Delete, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->spr_count);
    char *json = pe_project_json();
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_project_load(json));
    g_free(json);
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->proj_confirm_open);
}

/**
 * @brief Write to machine s paletou zapíše znaky projektu odlišné od stroje a paletu projektu; po Back to Live
 *        vrátí Ctrl+Z jedním krokem roviny i paletu stroje.
 */
static void test_write_to_machine_with_palette_and_undo(void)
{
    pe_snap_char(0x000, 0x10);
    pe_snap_char(0x002, 0x70); /* v projektu je 002h nulový: liší se také */
    pe_open_project();

    pw_click_mark("pcg.write_machine");
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->write_open);
    pw_click_mark("pcg.write_palette");
    pw_click_mark("pcg.write_ok");
    pw_frames(2);
    TEST_ASSERT_FALSE(t->write_open);
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(3, mz1500_pcg_edit_set_count(&s_wr_set));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&s_wr_set, 0x002));
    TEST_ASSERT_EQUAL_INT(1, s_pal_calls);
    const uint8_t want_pal[8] = {7, 6, 5, 4, 3, 2, 1, 0};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_pal, s_pal_last, 8);
    TEST_ASSERT_EQUAL_STRING("Wrote 3 characters to the machine.", t->status_msg);
    uint8_t want[24], got[24];
    pe_pattern(want, 0x30);
    mz1500_pcg_edit_char_get(s_snap.plane, 0x000, got);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, got, 24);
    /* zápis do stroje nemění projekt ani jeho zásobník undo */
    TEST_ASSERT_FALSE(t->planes_dirty);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);

    pw_click_mark("pcg.live");
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, t->mode);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    pw_focus_sheet_at(5, 5);
    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(2, s_wr_calls);
    TEST_ASSERT_EQUAL_INT(2, s_pal_calls);
    const uint8_t identity[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(identity, s_pal_last, 8);
    pe_assert_char(0x000, 0x10, "-- undo restores 000h in the machine");
    pe_assert_char(0x001, 0, "-- undo restores 001h in the machine");
    pe_assert_char(0x002, 0x70, "-- undo restores 002h in the machine");
}

/**
 * @brief Undo kroku Write to machine s paletou, kdy se znaky zapíšou a paleta ne: krok se posune (zásobník
 *        odpovídá znakům ve stroji) a stavový řádek hlásí chybu.
 */
static void test_undo_palette_failure_keeps_stack_in_sync(void)
{
    pe_snap_char(0x000, 0x10);
    pe_open_project();
    pw_click_mark("pcg.write_machine");
    pw_frames(2);
    pw_click_mark("pcg.write_palette");
    pw_click_mark("pcg.write_ok");
    pw_frames(2);
    pw_click_mark("pcg.live");
    pw_frames(3);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, t->mode);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    pe_assert_char(0x000, 0x30, "-- the project is in the machine");

    s_pal_result = false;
    pw_focus_sheet_at(5, 5);
    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(2, s_wr_calls);
    TEST_ASSERT_EQUAL_INT(2, s_pal_calls);
    pe_assert_char(0x000, 0x10, "-- the characters are restored");
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_UINT(1, t->redo_count);
    TEST_ASSERT_EQUAL_STRING("Writing to the machine failed.", t->status_msg);
}

/** @brief Write to machine bez palety: paleta se nepíše; Cancel modál zavře bez zápisu. */
static void test_write_to_machine_without_palette_and_cancel(void)
{
    pe_open_project();
    pw_click_mark("pcg.write_machine");
    pw_frames(2);
    pw_escape();
    pw_frames(2);
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->write_open);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);

    pw_click_mark("pcg.write_machine");
    pw_frames(2);
    pw_click_mark("pcg.write_ok");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    TEST_ASSERT_EQUAL_INT(0, s_pal_calls);
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_edit_set_count(&s_wr_set));
}

/* ================================================================
 * Plátno (pohled Canvas)
 * ================================================================ */

/** @brief Střed bodu (x, y) plátna v souřadnicích obrazovky (podle značky "pcg.canvas" a cnv_px). */
static ImVec2 pe_dot(int x, int y)
{
    const ImVec4 r = ui_test_rect("pcg.canvas");
    const float px = (float)pcg_view_ui_test_state()->cnv_px;
    return ImVec2(r.x + ((float)x + 0.5f) * px, r.y + ((float)y + 0.5f) * px);
}

/** @brief Výběr pozic (0, 0) až (c1, r1) archu šířky 32 a pohled Canvas. */
static void pe_canvas_select(unsigned c1, unsigned r1)
{
    /* odstup od minulého kliku do archu, aby se klik na stejný znak nepočítal jako dvojklik (dvojklik přepne na Canvas) */
    pw_frames(30);
    pw_focus_sheet_at(0, 0);
    for (unsigned c = 0; c < c1; c++) pw_key_mod(ImGuiKey_RightArrow, false, true);
    for (unsigned r = 0; r < r1; r++) pw_key_mod(ImGuiKey_DownArrow, false, true);
    pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_CANVAS;
    pw_frames(3);
}

/** @brief Bajt řádku y roviny p znaku, který okno ukazuje. */
static uint8_t pe_byte(unsigned code, unsigned p, unsigned y)
{
    uint8_t b[24];
    TEST_ASSERT_TRUE(pcg_view_ui_test_char(code, b));
    return b[p * 8u + y];
}

/** @brief Klik do bodu se stisknutým Ctrl. */
static void pe_ctrl_click(ImVec2 p)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    pw_frame();
    pw_click_at(p);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    pw_frame();
}

/** @brief Přepnutí na Canvas segmentem, dvojklikem na znak a klávesou Enter v archu. */
static void test_canvas_switch(void)
{
    pw_focus_sheet_at(0, 0);
    const ImVec4 r = ui_test_rect("pcg.cview");
    TEST_ASSERT_TRUE(r.z > r.x);
    pw_click_at(ImVec2(r.x + (r.z - r.x) * 0.75f, (r.y + r.w) * 0.5f));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_CHARS_CANVAS, pcg_view_ui_test_state()->chars_view);
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->cnv_w);
    const ImVec4 r2 = ui_test_rect("pcg.cview");
    pw_click_at(ImVec2(r2.x + (r2.z - r2.x) * 0.25f, (r2.y + r2.w) * 0.5f));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_CHARS_SHEET, pcg_view_ui_test_state()->chars_view);

    /* dvojklik na znak */
    pw_frames(2);
    const ImVec2 p = pw_cell_center(3, 2);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    pw_frame();
    for (int i = 0; i < 2; i++) {
        io.AddMouseButtonEvent(0, true);
        pw_frame();
        io.AddMouseButtonEvent(0, false);
        pw_frame();
    }
    pw_mouse_away();
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_CHARS_CANVAS, pcg_view_ui_test_state()->chars_view);

    /* Enter v archu */
    pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_SHEET;
    pw_focus_sheet_at(1, 1);
    pw_key_mod(ImGuiKey_Enter, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_CHARS_CANVAS, pcg_view_ui_test_state()->chars_view);
}

/** @brief Výběr 2 x 2 dá plátno 2 x 2; výběr 9 x 1 plátno nedá. */
static void test_canvas_size(void)
{
    pe_canvas_select(1, 1);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(2, t->cnv_w);
    TEST_ASSERT_EQUAL_INT(2, t->cnv_h);
    TEST_ASSERT_TRUE(t->cnv_px >= 1);

    pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_SHEET;
    pe_canvas_select(8, 0);
    TEST_ASSERT_EQUAL_INT(9, t->sel_count);
    TEST_ASSERT_EQUAL_INT(0, t->cnv_w);
    TEST_ASSERT_EQUAL_INT(0, t->cnv_h);
}

/** @brief Tah tužkou levým tlačítkem přes tři body: barva A, jeden krok undo, zápis v každém snímku tahu. */
static void test_pencil_stroke(void)
{
    pe_canvas_select(0, 0);
    TEST_ASSERT_EQUAL_INT(PCG_CNV_TOOL_PENCIL, pcg_view_ui_test_state()->cnv_tool);
    TEST_ASSERT_EQUAL_INT(7, pcg_view_ui_test_state()->color_a);
    pw_drag(pe_dot(1, 1), pe_dot(5, 1));
    pw_frames(2);
    for (unsigned p = 0; p < 3; p++) TEST_ASSERT_EQUAL_HEX8(0x7C, pe_byte(0x000, p, 1));
    TEST_ASSERT_EQUAL_HEX8(0x00, pe_byte(0x000, 0, 0));
    TEST_ASSERT_EQUAL_INT(3, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(1, pcg_view_ui_test_state()->undo_count);
    /* undo vrátí celý tah jedním krokem */
    pw_click_mark("pcg.undo");
    pw_frames(2);
    TEST_ASSERT_EQUAL_HEX8(0x00, pe_byte(0x000, 0, 1));
}

/**
 * @brief Tah tužkou, během něhož se plátno přestane kreslit (přepnutí na Sheet s drženým tlačítkem):
 *        tah se dokončí jako jeden krok undo, bez dalšího zápisu po puštění tlačítka.
 */
static void test_stroke_ends_when_canvas_hidden(void)
{
    pe_canvas_select(0, 0);
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 a = pe_dot(1, 1), b = pe_dot(3, 1);
    io.AddMousePosEvent(a.x, a.y);
    pw_frame();
    io.AddMouseButtonEvent(0, true);
    pw_frame();
    io.AddMousePosEvent(b.x, b.y);
    pw_frame();
    const int calls = s_wr_calls;
    TEST_ASSERT_TRUE(calls >= 1);
    /* plátno se v příštím snímku nekreslí: tah musí skončit */
    pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_SHEET;
    pw_frame();
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    io.AddMouseButtonEvent(0, false);
    pw_frames(2);
    pw_mouse_away();
    TEST_ASSERT_EQUAL_INT(calls, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    for (unsigned p = 0; p < 3; p++) TEST_ASSERT_EQUAL_HEX8(0x70, pe_byte(0x000, p, 1));
    /* jeden krok undo vrátí celý tah */
    pw_focus_sheet_at(5, 5);
    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_HEX8(0x00, pe_byte(0x000, 0, 1));
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
}

/**
 * @brief Zápis selže uprostřed tahu: tah skončí, krok undo nese jen to, co se do stroje skutečně zapsalo
 *        (undo bez varování o změně programem, redo zapíše stav po prvním zápisu, ne nezapsané body).
 */
static void test_stroke_write_failure_records_written(void)
{
    pe_canvas_select(0, 0);
    s_wr_fail_from = 2;
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 a = pe_dot(1, 1), b = pe_dot(5, 1), c = pe_dot(6, 1);
    io.AddMousePosEvent(a.x, a.y);
    pw_frame();
    io.AddMouseButtonEvent(0, true);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    io.AddMousePosEvent(b.x, b.y);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(2, s_wr_calls);
    /* další pohyb s drženým tlačítkem už nic nezapisuje */
    io.AddMousePosEvent(c.x, c.y);
    pw_frame();
    io.AddMouseButtonEvent(0, false);
    pw_frames(2);
    pw_mouse_away();
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(2, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_EQUAL_STRING("Writing to the machine failed.", t->status_msg);
    TEST_ASSERT_EQUAL_HEX8(0x40, s_snap.plane[0][1]);

    s_wr_fail_from = 0;
    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_HEX8(0x00, s_snap.plane[0][1]);
    TEST_ASSERT_TRUE_MESSAGE(strstr(t->status_msg, "changed by the machine") == NULL, "-- undo of the written part has no conflict");
    pw_key_mod(ImGuiKey_Y, true, false);
    pw_frames(2);
    for (unsigned p = 0; p < 3; p++) TEST_ASSERT_EQUAL_HEX8(0x40, s_snap.plane[p][1]);
}

/** @brief Pravé tlačítko kreslí barvou B, guma dává index 0. */
static void test_right_button_and_eraser(void)
{
    pcg_view_ui_opts()->cnv_color_b = 3;
    pe_canvas_select(0, 0);
    pw_drag_button(pe_dot(0, 2), pe_dot(7, 2), 1);
    pw_frames(2);
    TEST_ASSERT_EQUAL_HEX8(0xFF, pe_byte(0x000, 0, 2));
    TEST_ASSERT_EQUAL_HEX8(0xFF, pe_byte(0x000, 1, 2));
    TEST_ASSERT_EQUAL_HEX8(0x00, pe_byte(0x000, 2, 2));

    pcg_view_ui_opts()->cnv_tool = PCG_CNV_TOOL_ERASER;
    pw_frames(2);
    pw_drag(pe_dot(2, 2), pe_dot(5, 2));
    pw_frames(2);
    TEST_ASSERT_EQUAL_HEX8(0xC3, pe_byte(0x000, 0, 2));
    TEST_ASSERT_EQUAL_HEX8(0xC3, pe_byte(0x000, 1, 2));
    TEST_ASSERT_EQUAL_UINT(2, pcg_view_ui_test_state()->undo_count);
}

/** @brief Výplň uzavřené oblasti barvou A nepřeteče přes obrys. */
static void test_fill_closed_area(void)
{
    /* modrý obrys 6 x 6 (index 1) v levém horním rohu znaku 000h */
    const uint8_t outline[8] = {0xFC, 0x84, 0x84, 0x84, 0x84, 0xFC, 0x00, 0x00};
    memcpy(&s_snap.plane[0][0], outline, 8);
    pcg_view_ui_opts()->cnv_tool = PCG_CNV_TOOL_FILL;
    pe_canvas_select(0, 0);
    pw_click_at(pe_dot(2, 2));
    pw_frames(2);
    for (unsigned y = 1; y <= 4; y++) {
        TEST_ASSERT_EQUAL_HEX8(0xFC, pe_byte(0x000, 0, y));
        TEST_ASSERT_EQUAL_HEX8(0x78, pe_byte(0x000, 1, y));
        TEST_ASSERT_EQUAL_HEX8(0x78, pe_byte(0x000, 2, y));
    }
    TEST_ASSERT_EQUAL_HEX8(0x00, pe_byte(0x000, 1, 0));
    TEST_ASSERT_EQUAL_HEX8(0x00, pe_byte(0x000, 1, 6));
    TEST_ASSERT_EQUAL_UINT(1, pcg_view_ui_test_state()->undo_count);
}

/** @brief Obdélník a čára tažením: během tažení se roviny nemění, po puštění ano; Shift při puštění = plný. */
static void test_rect_and_line(void)
{
    pcg_view_ui_opts()->cnv_tool = PCG_CNV_TOOL_RECT;
    pe_canvas_select(0, 0);
    ImGuiIO &io = ImGui::GetIO();
    ImVec2 a = pe_dot(0, 0), b = pe_dot(3, 2);
    io.AddMousePosEvent(a.x, a.y);
    pw_frame();
    io.AddMouseButtonEvent(0, true);
    pw_frame();
    io.AddMousePosEvent(b.x, b.y);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_HEX8(0x00, pe_byte(0x000, 0, 0));
    io.AddMouseButtonEvent(0, false);
    pw_frames(2);
    pw_mouse_away();
    const uint8_t rows[3] = {0xF0, 0x90, 0xF0};
    for (unsigned y = 0; y < 3; y++)
        for (unsigned p = 0; p < 3; p++) TEST_ASSERT_EQUAL_HEX8(rows[y], pe_byte(0x000, p, y));
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);

    /* plný obdélník: Shift při puštění */
    a = pe_dot(4, 4);
    b = pe_dot(5, 5);
    io.AddMousePosEvent(a.x, a.y);
    pw_frame();
    io.AddMouseButtonEvent(0, true);
    pw_frame();
    io.AddMousePosEvent(b.x, b.y);
    pw_frame();
    io.AddKeyEvent(ImGuiMod_Shift, true);
    pw_frame();
    io.AddMouseButtonEvent(0, false);
    pw_frame();
    io.AddKeyEvent(ImGuiMod_Shift, false);
    pw_frames(2);
    pw_mouse_away();
    TEST_ASSERT_EQUAL_HEX8(0x0C, pe_byte(0x000, 0, 4));
    TEST_ASSERT_EQUAL_HEX8(0x0C, pe_byte(0x000, 0, 5));

    /* čára přes celý řádek 7 */
    pcg_view_ui_opts()->cnv_tool = PCG_CNV_TOOL_LINE;
    pw_frames(2);
    pw_drag(pe_dot(0, 7), pe_dot(7, 7));
    pw_frames(2);
    TEST_ASSERT_EQUAL_HEX8(0xFF, pe_byte(0x000, 2, 7));
    TEST_ASSERT_EQUAL_UINT(3, pcg_view_ui_test_state()->undo_count);
}

/** @brief Esc při tažení obdélníku zruší náhled, nic nezapíše a okno zůstane otevřené. */
static void test_escape_cancels_shape(void)
{
    pcg_view_ui_opts()->cnv_tool = PCG_CNV_TOOL_RECT;
    pe_canvas_select(0, 0);
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 a = pe_dot(1, 1), b = pe_dot(6, 6);
    io.AddMousePosEvent(a.x, a.y);
    pw_frame();
    io.AddMouseButtonEvent(0, true);
    pw_frame();
    io.AddMousePosEvent(b.x, b.y);
    pw_frame();
    io.AddKeyEvent(ImGuiKey_Escape, true);
    pw_frame();
    io.AddKeyEvent(ImGuiKey_Escape, false);
    pw_frame();
    io.AddMouseButtonEvent(0, false);
    pw_frames(2);
    pw_mouse_away();
    TEST_ASSERT_TRUE(s_open);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_HEX8(0x00, pe_byte(0x000, 0, 1));
    TEST_ASSERT_EQUAL_UINT(0, pcg_view_ui_test_state()->undo_count);
}

/** @brief Kapátko levým tlačítkem nastaví A, pravým B; Ctrl + klik tužkou je kapátko a nic nezapíše. */
static void test_picker_and_ctrl_click(void)
{
    s_snap.plane[0][2] = 0x20; /* bod (2, 2): index 5 = modrá + zelená */
    s_snap.plane[2][2] = 0x20;
    s_snap.plane[1][3] = 0x10; /* bod (3, 3): index 2 = červená */
    pcg_view_ui_opts()->cnv_tool = PCG_CNV_TOOL_PICK;
    pe_canvas_select(0, 0);
    pw_click_at(pe_dot(2, 2));
    TEST_ASSERT_EQUAL_INT(5, pcg_view_ui_test_state()->color_a);
    pw_right_click_at(pe_dot(3, 3));
    pw_mouse_away();
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->color_b);

    pcg_view_ui_opts()->cnv_tool = PCG_CNV_TOOL_PENCIL;
    pw_frames(2);
    pe_ctrl_click(pe_dot(3, 3));
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->color_a);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(0, pcg_view_ui_test_state()->undo_count);
}

/** @brief Políčka COLORS, klávesy nástrojů B/E/G/U/L/I, X, numerická 3 a Shift + numerická 5. */
static void test_tool_keys_and_colors(void)
{
    pe_canvas_select(0, 0);
    pw_click_mark("pcg.color4");
    TEST_ASSERT_EQUAL_INT(4, pcg_view_ui_test_state()->color_a);
    const ImVec4 r = ui_test_rect("pcg.color6");
    pw_right_click_at(ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f));
    pw_mouse_away();
    TEST_ASSERT_EQUAL_INT(6, pcg_view_ui_test_state()->color_b);

    static const ImGuiKey keys[6] = {ImGuiKey_B, ImGuiKey_E, ImGuiKey_G, ImGuiKey_U, ImGuiKey_L, ImGuiKey_I};
    static const int order[6] = {1, 2, 3, 4, 5, 0}; /* E, G, U, L, I, B: každá klávesa změní nástroj */
    for (int i = 0; i < 6; i++) {
        pw_key_mod(keys[order[i]], false, false);
        pw_frame();
        TEST_ASSERT_EQUAL_INT_MESSAGE(order[i], pcg_view_ui_test_state()->cnv_tool, "-- tool key");
    }
    pw_key_mod(ImGuiKey_X, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(6, pcg_view_ui_test_state()->color_a);
    TEST_ASSERT_EQUAL_INT(4, pcg_view_ui_test_state()->color_b);
    pw_key_mod(ImGuiKey_Keypad3, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_state()->color_a);
    pw_key_mod(ImGuiKey_Keypad5, false, true);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(5, pcg_view_ui_test_state()->color_b);
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_state()->color_a);
}

/** @brief Kolikrát globální zkratky (ui_window_end()) viděly stisk číslice 0 až 7 (horní řada i numerická). */
static int s_glob_digits = 0;
/** @brief Kolikrát globální zkratky viděly stisk šipky. */
static int s_glob_arrows = 0;

/** @brief Globální zkratky testu: jen počítají stisky číslic a šipek, které okno nezamklo. */
static void pe_global_keys(void)
{
    for (int i = 0; i < 8; i++)
        if (ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_0 + i), false) || ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_Keypad0 + i), false)) s_glob_digits++;
    static const ImGuiKey arrows[4] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
    for (ImGuiKey k : arrows)
        if (ImGui::IsKeyPressed(k, false)) s_glob_arrows++;
}

/** @brief Číslice a šipky, které vyřídí pohled Canvas, se zamknou: globální zkratky je v témže snímku nevidí. */
static void test_canvas_keys_consumed(void)
{
    pe_canvas_select(1, 0);
    s_glob_digits = s_glob_arrows = 0;
    ui_window_set_global_shortcuts(pe_global_keys);
    pw_key_mod(ImGuiKey_3, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_state()->color_a);
    pw_key_mod(ImGuiKey_Keypad5, false, true);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(5, pcg_view_ui_test_state()->color_b);
    pw_key_mod(ImGuiKey_LeftArrow, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->sel_count);
    pw_key_mod(ImGuiKey_RightArrow, false, true);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->sel_count);
    ui_window_set_global_shortcuts(NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_glob_digits, "-- the digits are consumed by the canvas");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_glob_arrows, "-- the arrows are consumed by the canvas");
}

/** @brief Zmrazený pohled v Live: tužka na plátně nic nezapíše. */
static void test_canvas_freeze_blocks(void)
{
    pe_canvas_select(0, 0);
    pw_click_mark("pcg.freeze");
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_frozen());
    pw_drag(pe_dot(1, 1), pe_dot(4, 1));
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(0, pcg_view_ui_test_state()->undo_count);
}

/** @brief Shift + klik v zmenšeném archu (karta CHARACTERS) rozšíří výběr. */
static void test_mini_sheet_shift_click(void)
{
    pe_canvas_select(0, 0);
    const ImVec4 r = ui_test_rect("pcg.mini_sheet");
    TEST_ASSERT_TRUE(r.z > r.x);
    const float cw = (r.z - r.x) / 32.0f;
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Shift, true);
    pw_frame();
    pw_click_at(ImVec2(r.x + 2.5f * cw, r.y + 1.5f * cw));
    io.AddKeyEvent(ImGuiMod_Shift, false);
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(0, t->sel_col0);
    TEST_ASSERT_EQUAL_UINT(0, t->sel_row0);
    TEST_ASSERT_EQUAL_UINT(2, t->sel_col1);
    TEST_ASSERT_EQUAL_UINT(1, t->sel_row1);
    TEST_ASSERT_EQUAL_INT(3, t->cnv_w);
    TEST_ASSERT_EQUAL_INT(2, t->cnv_h);
}

/** @brief Ctrl + kolečko nad plátnem mění volbu zvětšení o 1. */
static void test_canvas_ctrl_wheel(void)
{
    pe_canvas_select(0, 0);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_opts()->cnv_zoom);
    pw_wheel_at(pe_dot(3, 3), 1.0f, true);
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_opts()->cnv_zoom);
    pw_wheel_at(pe_dot(3, 3), 1.0f, true);
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_opts()->cnv_zoom);
    TEST_ASSERT_EQUAL_INT(8, pcg_view_ui_test_state()->cnv_px);
    pw_wheel_at(pe_dot(1, 1), -1.0f, true);
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_opts()->cnv_zoom);
}

/**
 * @brief Volby plátna z INI: platné hodnoty zůstanou, hodnoty mimo rozsah tělo opraví na výchozí.
 *
 * Knihovna cfg zapisuje hodnoty prvků přímo do pcg_view_ui_opts() (cfgelement_set_handlers v lepidle).
 */
static void test_canvas_options_from_ini(void)
{
    st_PCG_VIEW_OPTS *o = pcg_view_ui_opts();
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_CHARS_SHEET, o->chars_view);
    TEST_ASSERT_EQUAL_INT(0, o->cnv_zoom);
    TEST_ASSERT_EQUAL_INT(1, o->cnv_grid);
    TEST_ASSERT_EQUAL_INT(PCG_CNV_TOOL_PENCIL, o->cnv_tool);
    TEST_ASSERT_EQUAL_INT(7, o->cnv_color_a);
    TEST_ASSERT_EQUAL_INT(0, o->cnv_color_b);
    TEST_ASSERT_EQUAL_INT(7, o->inv_mask);

    o->chars_view = 1;
    o->cnv_zoom = 7;
    o->cnv_grid = 0;
    o->cnv_tool = PCG_CNV_TOOL_LINE;
    o->cnv_color_a = 2;
    o->cnv_color_b = 6;
    o->inv_mask = 2;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(1, o->chars_view);
    TEST_ASSERT_EQUAL_INT(7, o->cnv_zoom);
    TEST_ASSERT_EQUAL_INT(0, o->cnv_grid);
    TEST_ASSERT_EQUAL_INT(PCG_CNV_TOOL_LINE, o->cnv_tool);
    TEST_ASSERT_EQUAL_INT(2, o->cnv_color_a);
    TEST_ASSERT_EQUAL_INT(6, o->cnv_color_b);
    TEST_ASSERT_EQUAL_INT(2, o->inv_mask);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_CHARS_CANVAS, pcg_view_ui_test_state()->chars_view);

    o->chars_view = 2;
    o->cnv_zoom = 8;
    o->cnv_grid = 5;
    o->cnv_tool = 6;
    o->cnv_color_a = 8;
    o->cnv_color_b = 9;
    o->inv_mask = 0;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_CHARS_SHEET, o->chars_view);
    TEST_ASSERT_EQUAL_INT(0, o->cnv_zoom);
    TEST_ASSERT_EQUAL_INT(1, o->cnv_grid);
    TEST_ASSERT_EQUAL_INT(PCG_CNV_TOOL_PENCIL, o->cnv_tool);
    TEST_ASSERT_EQUAL_INT(7, o->cnv_color_a);
    TEST_ASSERT_EQUAL_INT(0, o->cnv_color_b);
    TEST_ASSERT_EQUAL_INT(7, o->inv_mask);
}

/** @brief Při ploše 1920 x 1040 se okno v pohledu Canvas s výběrem 2 x 2 vejde bez vlastního posuvníku. */
static void test_window_fits_1920_canvas(void)
{
    pw_context_destroy(s_ctx);
    s_ctx = pw_context_create(1920.0f, 1040.0f);
    pe_canvas_select(1, 1);
    pw_frames(2);
    ImGuiWindow *w = pw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->cnv_w);
    TEST_ASSERT_TRUE(w->Size.x <= 1920.0f);
    TEST_ASSERT_TRUE(w->Size.y <= 1040.0f);
    TEST_ASSERT_FALSE(w->ScrollbarX);
    TEST_ASSERT_FALSE(w->ScrollbarY);
}

/** @brief Pravý okraj posledního tlačítka řady 1 nepřesáhne pravý okraj obsahu okna. */
static void pe_assert_row1_fits(const char *what)
{
    ImGuiWindow *w = pw_window();
    TEST_ASSERT_NOT_NULL(w);
    const ImVec4 r = ui_test_rect("pcg.export");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, what);
    TEST_ASSERT_TRUE_MESSAGE(r.z <= w->ContentRegionRect.Max.x + 0.5f, what);
}

/** @brief Řada 1 při šířce okna 880 nepřetéká v režimu Live ani Project (Write to machine..., Back to Live). */
static void test_row1_fits_880(void)
{
    pw_frames(2);
    ImGuiWindow *w = pw_window();
    TEST_ASSERT_NOT_NULL(w);
    w->Size = w->SizeFull = ImVec2(880.0f, 800.0f);
    pw_frames(4);
    TEST_ASSERT_EQUAL_FLOAT(880.0f, pw_window()->Size.x);
    pe_assert_row1_fits("-- Live");
    pe_open_project();
    pw_frames(3);
    pe_assert_row1_fits("-- Project");
}

/* ================================================================
 * Transformace, schránka, prohození
 * ================================================================ */

/**
 * @brief Ověří, že znak 000h má jediný bod indexu 1 (modrá rovina) v bodě (x, y).
 * @param x    Sloupec bodu 0 až 7.
 * @param y    Řádek bodu 0 až 7.
 * @param what Popis kontroly.
 */
static void pe_assert_single_dot(unsigned x, unsigned y, const char *what)
{
    uint8_t want[24], got[24];
    memset(want, 0, sizeof(want));
    want[y] = (uint8_t)(0x80u >> x);
    TEST_ASSERT_TRUE_MESSAGE(pcg_view_ui_test_char(0x000, got), what);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(want, got, 24, what);
}

/** @brief Klávesy H, V, R a Ctrl + šipky nad plátnem 1 x 1: každá změní bod a přidá jeden krok undo. */
static void test_transform_keys(void)
{
    s_snap.plane[0][0] = 0x80; /* bod (0, 0) indexem 1 */
    pe_canvas_select(0, 0);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();

    pw_key_mod(ImGuiKey_H, false, false);
    pw_frames(2);
    pe_assert_single_dot(7, 0, "-- H flips horizontally");
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    pw_key_mod(ImGuiKey_V, false, false);
    pw_frames(2);
    pe_assert_single_dot(7, 7, "-- V flips vertically");
    /* otočení po směru hodinových ručiček: (7, 7) -> (0, 7) */
    pw_key_mod(ImGuiKey_R, false, false);
    pw_frames(2);
    pe_assert_single_dot(0, 7, "-- R rotates clockwise");
    pw_key_mod(ImGuiKey_RightArrow, true, false);
    pw_frames(2);
    pe_assert_single_dot(1, 7, "-- Ctrl+Right shifts right");
    pw_key_mod(ImGuiKey_UpArrow, true, false);
    pw_frames(2);
    pe_assert_single_dot(1, 6, "-- Ctrl+Up shifts up");
    pw_key_mod(ImGuiKey_DownArrow, true, false);
    pw_frames(2);
    pe_assert_single_dot(1, 7, "-- Ctrl+Down shifts down");
    pw_key_mod(ImGuiKey_LeftArrow, true, false);
    pw_frames(2);
    pw_key_mod(ImGuiKey_LeftArrow, true, false);
    pw_frames(2);
    pe_assert_single_dot(7, 7, "-- Ctrl+Left wraps around");
    TEST_ASSERT_EQUAL_UINT(8, t->undo_count);
    TEST_ASSERT_EQUAL_INT(8, s_wr_calls);
    /* Ctrl + šipka nemění výběr archu a navigace ImGui šipkami nepřepne záložku */
    TEST_ASSERT_EQUAL_UINT(0, t->sel_col1);
    TEST_ASSERT_EQUAL_UINT(0, t->sel_row1);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, t->tab);

    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    pe_assert_single_dot(0, 7, "-- undo returns one step");

    /* Shift + šipka v pohledu Canvas rozšíří výběr */
    pw_key_mod(ImGuiKey_RightArrow, false, true);
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(1, t->sel_col1);
    TEST_ASSERT_EQUAL_INT(2, t->cnv_w);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, t->tab);
}

/** @brief Tlačítka zrcadel, otočení a posunu v řadě 2 pohledu Canvas. */
static void test_transform_buttons(void)
{
    s_snap.plane[0][0] = 0x80;
    pe_canvas_select(0, 0);
    pw_click_mark("pcg.flip_h");
    pe_assert_single_dot(7, 0, "-- flip horizontally");
    pw_click_mark("pcg.flip_v");
    pe_assert_single_dot(7, 7, "-- flip vertically");
    pw_click_mark("pcg.rotate");
    pe_assert_single_dot(0, 7, "-- rotate");
    pw_click_mark("pcg.shift_right");
    pe_assert_single_dot(1, 7, "-- shift right");
    pw_click_mark("pcg.shift_up");
    pe_assert_single_dot(1, 6, "-- shift up");
    pw_click_mark("pcg.shift_down");
    pe_assert_single_dot(1, 7, "-- shift down");
    pw_click_mark("pcg.shift_left");
    pe_assert_single_dot(0, 7, "-- shift left");
    TEST_ASSERT_EQUAL_UINT(7, pcg_view_ui_test_state()->undo_count);
}

/**
 * @brief Meze geometrických úprav: v pohledu Sheet platí do 8 x 8, větší výběr dá zprávu; otočení
 *        obdélníku 2 x 1 je zakázané (tlačítko nic, klávesa R zprávu).
 */
static void test_transform_limits(void)
{
    s_snap.plane[0][0] = 0x80;
    pw_frames(2);
    pw_focus_sheet_at(0, 0);
    pw_key_mod(ImGuiKey_H, false, false);
    pw_frames(2);
    pe_assert_single_dot(7, 0, "-- H works in the Sheet view");

    /* výběr 9 x 1 v pohledu Sheet */
    for (int i = 0; i < 8; i++) pw_key_mod(ImGuiKey_RightArrow, false, true);
    TEST_ASSERT_EQUAL_INT(9, pcg_view_ui_test_state()->sel_count);
    pw_key_mod(ImGuiKey_V, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    TEST_ASSERT_EQUAL_STRING("Select at most 8 x 8 characters to edit them.", pcg_view_ui_test_state()->status_msg);

    /* plátno 2 x 1: otočení zakázané */
    pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_SHEET;
    pe_canvas_select(1, 0);
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->cnv_w);
    pw_click_mark("pcg.rotate");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    pw_key_mod(ImGuiKey_R, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    TEST_ASSERT_EQUAL_STRING("Rotation needs a square selection.", pcg_view_ui_test_state()->status_msg);
}

/** @brief Inverze jen červené roviny přes nabídku; Ctrl+I pak použije zapamatovanou masku. */
static void test_invert_menu_and_ctrl_i(void)
{
    pe_snap_char(0x000, 0x10);
    pe_canvas_select(0, 0);
    pw_click_mark("pcg.invert");
    pw_frames(2);
    pw_click_mark("pcg.inv_blue");
    pw_click_mark("pcg.inv_green");
    pw_click_mark("pcg.inv_apply");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_opts()->inv_mask);
    uint8_t want[24], got[24];
    pe_pattern(want, 0x10);
    for (unsigned i = 8; i < 16; i++) want[i] ^= 0xFF;
    TEST_ASSERT_TRUE(pcg_view_ui_test_char(0x000, got));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, got, 24);
    TEST_ASSERT_EQUAL_UINT(1, pcg_view_ui_test_state()->undo_count);

    /* Ctrl+I s maskou 2 vrátí červenou rovinu */
    pw_key_mod(ImGuiKey_I, true, false);
    pw_frames(2);
    pe_assert_char(0x000, 0x10, "-- Ctrl+I inverts the red plane again");
    TEST_ASSERT_EQUAL_UINT(2, pcg_view_ui_test_state()->undo_count);
    /* Ctrl+I nepřepne nástroj na kapátko */
    TEST_ASSERT_EQUAL_INT(PCG_CNV_TOOL_PENCIL, pcg_view_ui_test_state()->cnv_tool);
}

/** @brief Prohození dvou znaků a vymazání tlačítky; prohození jen při výběru se dvěma znaky. */
static void test_swap_and_clear_buttons(void)
{
    pe_snap_char(0x000, 0x10);
    pe_snap_char(0x001, 0x40);
    pe_canvas_select(1, 0);
    pw_click_mark("pcg.swap");
    pw_frames(2);
    pe_assert_char(0x000, 0x40, "-- swapped 000h");
    pe_assert_char(0x001, 0x10, "-- swapped 001h");
    TEST_ASSERT_EQUAL_UINT(1, pcg_view_ui_test_state()->undo_count);
    pw_click_mark("pcg.clear");
    pw_frames(2);
    pe_assert_char(0x000, 0, "-- cleared 000h");
    pe_assert_char(0x001, 0, "-- cleared 001h");
    TEST_ASSERT_EQUAL_UINT(2, pcg_view_ui_test_state()->undo_count);

    /* jeden znak: prohození zakázané */
    pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_SHEET;
    pe_canvas_select(0, 0);
    pw_click_mark("pcg.swap");
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(2, pcg_view_ui_test_state()->undo_count);
}

/**
 * @brief Ctrl+C a Ctrl+V v pohledu Sheet: text Copy bytes ve schránce systému jako dřív, vložení jinam dá
 *        shodné bajty a výběr vloženého obdélníku; vložení přes okraj archu nic nezmění.
 */
static void test_copy_paste_keys(void)
{
    pe_snap_char(0x000, 0x10);
    pe_snap_char(0x001, 0x40);
    pw_frames(2);
    pe_select_first_two();
    pw_key_mod(ImGuiKey_C, true, false);
    pw_frames(2);
    const char *clip = ImGui::GetClipboardText();
    TEST_ASSERT_EQUAL_STRING_LEN("000: B 10 11 12 13 14 15 16 17 | R 18", clip, 37);
    TEST_ASSERT_NOT_NULL(strstr(clip, "\n001: B 40 41 "));

    pw_frames(30);
    pw_focus_sheet_at(4, 0);
    pw_key_mod(ImGuiKey_V, true, false);
    pw_frames(2);
    pe_assert_char(0x004, 0x10, "-- pasted 004h");
    pe_assert_char(0x005, 0x40, "-- pasted 005h");
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_EQUAL_UINT(4, t->sel_col0);
    TEST_ASSERT_EQUAL_UINT(5, t->sel_col1);
    TEST_ASSERT_EQUAL_UINT(0, t->sel_row1);

    /* přes okraj archu (pozice 31, tvar 2 x 1) */
    pw_frames(30);
    pw_focus_sheet_at(31, 0);
    pw_key_mod(ImGuiKey_V, true, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    pe_assert_char(0x01F, 0, "-- nothing pasted at the edge");
    TEST_ASSERT_EQUAL_STRING("The copied characters do not fit into the sheet from here.", t->status_msg);
}

/** @brief Tlačítka kopie a vložení v pohledu Canvas; vložení s prázdnou schránkou jen ohlásí zprávu. */
static void test_copy_paste_buttons(void)
{
    pe_snap_char(0x000, 0x10);
    pe_canvas_select(0, 0);
    pw_click_mark("pcg.paste");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    pw_key_mod(ImGuiKey_V, true, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_STRING("Nothing to paste: copy characters first (Ctrl+C).", pcg_view_ui_test_state()->status_msg);

    pw_click_mark("pcg.copy");
    TEST_ASSERT_EQUAL_STRING_LEN("000: B 10 11", ImGui::GetClipboardText(), 12);
    pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_SHEET;
    pw_frames(30);
    pw_focus_sheet_at(10, 0);
    pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_CANVAS;
    pw_frames(3);
    pw_click_mark("pcg.paste");
    pw_frames(2);
    pe_assert_char(0x00A, 0x10, "-- pasted 00Ah");
    TEST_ASSERT_EQUAL_UINT(1, pcg_view_ui_test_state()->undo_count);
}

/** @brief V režimu Project mění transformace a vložení projekt, stroj ne. */
static void test_transform_in_project(void)
{
    pe_open_project();
    pe_canvas_select(0, 0);
    pw_key_mod(ImGuiKey_H, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->planes_dirty);
    /* vzor 0x30: bajt 0 = 30h, po zrcadlení 0Ch */
    TEST_ASSERT_EQUAL_HEX8(0x0C, pe_byte(0x000, 0, 0));
    pw_key_mod(ImGuiKey_C, true, false);
    pw_frames(30);
    pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_SHEET;
    pw_frames(2);
    pw_focus_sheet_at(3, 0);
    pw_key_mod(ImGuiKey_V, true, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_HEX8(0x0C, pe_byte(0x003, 0, 0));
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(2, pcg_view_ui_test_state()->undo_count);
}

/* ================================================================
 * Sada znaků v souboru
 * ================================================================ */

/** @brief Uložení BIN po znacích a načtení do jiného from v režimu Live: jeden zápis do stroje a jeden krok undo. */
static void test_chars_bin_save_load_live(void)
{
    pe_snap_char(0x000, 0x10);
    pe_snap_char(0x001, 0x40);
    pw_frames(2);
    size_t len = 0;
    uint8_t *bin = pcg_view_ui_test_chars_save(PCG_FILE_BIN_CHARS, 0x000, 2, 0, &len);
    TEST_ASSERT_NOT_NULL(bin);
    TEST_ASSERT_EQUAL_UINT(48, len);
    TEST_ASSERT_EQUAL_HEX8(0x10, bin[0]);
    TEST_ASSERT_EQUAL_HEX8(0x40, bin[24]);

    TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, pcg_view_ui_test_chars_load(bin, len, PCG_FILE_BIN_CHARS, 0x010, 0));
    g_free(bin);
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_edit_set_count(&s_wr_set));
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    pe_assert_char(0x010, 0x10, "-- loaded 010h");
    pe_assert_char(0x011, 0x40, "-- loaded 011h");
    TEST_ASSERT_EQUAL_STRING("Characters loaded: 2.", t->status_msg);

    /* undo vrátí načtení jedním krokem */
    pw_focus_sheet_at(5, 5);
    pw_key_mod(ImGuiKey_Z, true, false);
    pw_frames(2);
    pe_assert_char(0x010, 0, "-- undo of the load");
}

/** @brief Uložení PNG (identita) a načtení zpět přes SDL3_image obnoví znak, který mezitím změnil program. */
static void test_chars_png_roundtrip(void)
{
    pe_snap_char(0x005, 0x21);
    pw_frames(2);
    size_t len = 0;
    uint8_t *png = pcg_view_ui_test_chars_save(PCG_FILE_PNG, 0, 0, 1, &len);
    TEST_ASSERT_NOT_NULL(png);
    TEST_ASSERT_TRUE(len > 8);
    TEST_ASSERT_EQUAL_HEX8(0x89, png[0]);

    memset(&s_snap.plane[0][0x005 * 8], 0, 8); /* program přepsal modrou rovinu znaku */
    pw_frames(2);
    const int r = pcg_view_ui_test_chars_load(png, len, PCG_FILE_PNG, 0, 1);
    g_free(png);
    pw_frames(2);
    TEST_ASSERT_EQUAL_STRING("", pcg_view_ui_test_state()->chars_error);
    TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, r);
    pe_assert_char(0x005, 0x21, "-- PNG round trip restores 005h");
    /* zapíšou se jen znaky, které se liší */
    TEST_ASSERT_EQUAL_INT(1, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_edit_set_count(&s_wr_set));
    TEST_ASSERT_EQUAL_STRING("Characters loaded: 1024.", pcg_view_ui_test_state()->status_msg);
}

/** @brief Chybný soubor otevře modál Load Failed s důvodem a nic nezapíše (data, která nejsou PNG; PNG špatného rozměru; BIN 25 B). */
static void test_chars_load_failed(void)
{
    pw_frames(2);
    static const uint8_t junk[16] = {'n', 'o', 't', ' ', 'a', ' ', 'p', 'n', 'g'};
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_chars_load(junk, sizeof(junk), PCG_FILE_PNG, 0, 1));
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_NOT_NULL(strstr(t->chars_error, "not a PNG image"));
    pw_escape();
    pw_frames(2);
    TEST_ASSERT_FALSE(t->chars_error_open);

    /* PNG 16 x 8 bodů */
    static uint8_t rgba[16 * 8 * 4];
    memset(rgba, 0, sizeof(rgba));
    size_t len = 0;
    uint8_t *png = png_encode_rgba(rgba, 16, 8, &len);
    TEST_ASSERT_NOT_NULL(png);
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_SIZE, pcg_view_ui_test_chars_load(png, len, PCG_FILE_PNG, 0, 1));
    g_free(png);
    pw_frames(2);
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_NOT_NULL(strstr(t->chars_error, "16 x 8 dots"));
    pw_escape();
    pw_frames(2);

    static const uint8_t bin25[25] = {0};
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_SIZE, pcg_view_ui_test_chars_load(bin25, sizeof(bin25), PCG_FILE_BIN_PLANES, 0, 0));
    pw_frames(2);
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_NOT_NULL(strstr(t->chars_error, "multiple of 24 bytes"));
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
}

/** @brief CRC-32 bloku PNG (polynom 0EDB88320h, jako zlib). */
static uint32_t pe_crc32(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c ^ 0xFFFFFFFFu;
}

/**
 * @brief Malý soubor PNG, který v hlavičce hlásí obří rozměr (256 x 100000 bodů, data jen pro 8 řádků):
 *        okno ho odmítne podle rozměru z hlavičky (PNG_SIZE s rozměrem v textu), nedekóduje ho.
 */
static void test_chars_load_png_huge_header(void)
{
    pw_frames(2);
    static uint8_t rgba[256 * 8 * 4];
    memset(rgba, 0, sizeof(rgba));
    size_t len = 0;
    uint8_t *png = png_encode_rgba(rgba, 256, 8, &len);
    TEST_ASSERT_NOT_NULL(png);
    TEST_ASSERT_TRUE(len > 33);
    TEST_ASSERT_EQUAL_MEMORY("IHDR", png + 12, 4);
    /* výška 100000 (000186A0h) v IHDR a nové CRC bloku IHDR (typ + 13 bajtů dat) */
    png[20] = 0x00;
    png[21] = 0x01;
    png[22] = 0x86;
    png[23] = 0xA0;
    const uint32_t crc = pe_crc32(png + 12, 17);
    png[29] = (uint8_t)(crc >> 24);
    png[30] = (uint8_t)(crc >> 16);
    png[31] = (uint8_t)(crc >> 8);
    png[32] = (uint8_t)crc;
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_SIZE, pcg_view_ui_test_chars_load(png, len, PCG_FILE_PNG, 0, 1));
    g_free(png);
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_error_open);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t->chars_error, "256 x 100000 dots"), t->chars_error);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
}

/** @brief V režimu Project se sada načte do projektu (stroj ne); Freeze v Live načtení zakáže. */
static void test_chars_load_project_and_freeze(void)
{
    uint8_t bin[24];
    pe_pattern(bin, 0x50);
    pe_open_project();
    TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, pcg_view_ui_test_chars_load(bin, 24, PCG_FILE_BIN_CHARS, 0x020, 0));
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    pe_assert_char(0x020, 0x50, "-- loaded into the project");
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->planes_dirty);
    TEST_ASSERT_EQUAL_UINT(1, pcg_view_ui_test_state()->undo_count);

    /* zpět do Live (potvrzení Discard), zmrazit: načtení nejde */
    pw_click_mark("pcg.live");
    pw_frames(2);
    pw_frames(3);
    pw_click_mark("ui.modal_ok");
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, pcg_view_ui_test_state()->mode);
    pw_click_mark("pcg.freeze");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_chars_load(bin, 24, PCG_FILE_BIN_CHARS, 0x020, 0));
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
}

/** @brief Tlačítko Save characters... otevře modál Save Characters, Esc ho zavře; uložení BIN po rovinách: bloky po count * 8 B. */
static void test_chars_save_modal_and_planes(void)
{
    pe_snap_char(0x000, 0x10);
    pw_frames(2);
    pw_click_mark("pcg.chars_save");
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->chars_save_open);
    pw_escape();
    pw_frames(2);
    TEST_ASSERT_FALSE(t->chars_save_open);

    size_t len = 0;
    uint8_t *bin = pcg_view_ui_test_chars_save(PCG_FILE_BIN_PLANES, 0x000, 2, 0, &len);
    TEST_ASSERT_NOT_NULL(bin);
    TEST_ASSERT_EQUAL_UINT(48, len);
    TEST_ASSERT_EQUAL_HEX8(0x10, bin[0]);  /* modrá řádek 0 znaku 000h */
    TEST_ASSERT_EQUAL_HEX8(0x18, bin[16]); /* červená řádek 0 znaku 000h */
    g_free(bin);
    TEST_ASSERT_NULL(pcg_view_ui_test_chars_save(PCG_FILE_BIN_PLANES, 0x3FF, 2, 0, &len));
}

/** @brief Řada 2 pohledu Canvas při šířce okna 880 se zalomí a žádný prvek nepřesáhne pravý okraj obsahu okna. */
static void test_canvas_row2_fits_880(void)
{
    pe_canvas_select(0, 0);
    ImGuiWindow *w = pw_window();
    TEST_ASSERT_NOT_NULL(w);
    w->Size = w->SizeFull = ImVec2(880.0f, 800.0f);
    pw_frames(4);
    static const char *const marks[] = {"pcg.tool_pick", "pcg.swap", "pcg.paste", "pcg.redo", "pcg.cnv_zoom"};
    for (const char *m : marks) {
        const ImVec4 r = ui_test_rect(m);
        TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, m);
        TEST_ASSERT_TRUE_MESSAGE(r.z <= pw_window()->ContentRegionRect.Max.x + 0.5f, m);
    }
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->cnv_w);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_canvas_row2_fits_880);
    RUN_TEST(test_chars_bin_save_load_live);
    RUN_TEST(test_chars_png_roundtrip);
    RUN_TEST(test_chars_load_failed);
    RUN_TEST(test_chars_load_png_huge_header);
    RUN_TEST(test_chars_load_project_and_freeze);
    RUN_TEST(test_chars_save_modal_and_planes);
    RUN_TEST(test_transform_keys);
    RUN_TEST(test_transform_buttons);
    RUN_TEST(test_transform_limits);
    RUN_TEST(test_invert_menu_and_ctrl_i);
    RUN_TEST(test_swap_and_clear_buttons);
    RUN_TEST(test_copy_paste_keys);
    RUN_TEST(test_copy_paste_buttons);
    RUN_TEST(test_transform_in_project);
    RUN_TEST(test_canvas_switch);
    RUN_TEST(test_canvas_size);
    RUN_TEST(test_pencil_stroke);
    RUN_TEST(test_stroke_ends_when_canvas_hidden);
    RUN_TEST(test_stroke_write_failure_records_written);
    RUN_TEST(test_right_button_and_eraser);
    RUN_TEST(test_fill_closed_area);
    RUN_TEST(test_rect_and_line);
    RUN_TEST(test_escape_cancels_shape);
    RUN_TEST(test_picker_and_ctrl_click);
    RUN_TEST(test_tool_keys_and_colors);
    RUN_TEST(test_canvas_keys_consumed);
    RUN_TEST(test_canvas_freeze_blocks);
    RUN_TEST(test_mini_sheet_shift_click);
    RUN_TEST(test_canvas_ctrl_wheel);
    RUN_TEST(test_canvas_options_from_ini);
    RUN_TEST(test_window_fits_1920_canvas);
    RUN_TEST(test_row1_fits_880);
    RUN_TEST(test_write_to_machine_with_palette_and_undo);
    RUN_TEST(test_write_to_machine_without_palette_and_cancel);
    RUN_TEST(test_undo_palette_failure_keeps_stack_in_sync);
    RUN_TEST(test_delete_live_and_undo_redo);
    RUN_TEST(test_write_failure_keeps_no_undo);
    RUN_TEST(test_freeze_blocks_editing);
    RUN_TEST(test_undo_conflict_warns);
    RUN_TEST(test_project_edit_confirm_and_save);
    RUN_TEST(test_project_discard_confirmed);
    RUN_TEST(test_open_project_asks_with_dirty_planes);
    return UNITY_END();
}
