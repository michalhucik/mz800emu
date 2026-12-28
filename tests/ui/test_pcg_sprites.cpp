/**
 * @file   test_pcg_sprites.cpp
 * @brief  Testy záložky Sprites okna PCG Editor (seznam spritů, vznik spritu, ruční skládání, export) bez okna systému.
 *
 * Jako ui-pcg-window: test plní snímek stavu sám a volá tělo okna přímo (MZARCH=800,
 * MZTEST_HEADLESS, bez textur). Polohy prvků se berou ze značek ui_test_mark(), stav
 * z háčků pcg_view_ui_test_state() a ps_sprite(). Společní pomocníci jsou
 * v pcg_test_util.cpp.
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

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_project.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
#include "ui-imgui/uikit/ui_table_tool.h"

#include "pcg_test_util.h"

void setUp(void)
{
    pw_test_setup();
}

void tearDown(void)
{
    pw_test_teardown();
}

/* ================================================================
 * Pomocníci
 * ================================================================ */

/** @brief Sprite dokumentu; test selže (bez dereference), když neexistuje. */
static const st_PCG_SPRITE *ps_sprite(unsigned i)
{
    const st_PCG_SPRITE *s = pcg_view_ui_test_sprite(i);
    TEST_ASSERT_NOT_NULL_MESSAGE(s, "-- the sprite exists");
    return s;
}

/** @brief Střed buňky (col, row) mapy záložky Screen. */
static ImVec2 ps_cell_center(unsigned col, unsigned row)
{
    const ImVec4 r = ui_test_rect("pcg.screen");
    const float cell = (float)(pcg_view_ui_test_state()->scr_zoom * 8);
    return ImVec2(r.x + ((float)col + 0.5f) * cell, r.y + ((float)row + 0.5f) * cell);
}

/** @brief Střed buňky (x, y) náhledu spritu. */
static ImVec2 ps_spr_center(unsigned x, unsigned y)
{
    const ImVec4 r = ui_test_rect("pcg.sprite_view");
    const float cell = (float)(pcg_view_ui_test_state()->spr_zoom * 8);
    return ImVec2(r.x + ((float)x + 0.5f) * cell, r.y + ((float)y + 0.5f) * cell);
}

/** @brief Střed pozice (col, row) zmenšeného archu (8 px na znak). */
static ImVec2 ps_mini_center(unsigned col, unsigned row)
{
    const ImVec4 r = ui_test_rect("pcg.mini_sheet");
    return ImVec2(r.x + ((float)col + 0.5f) * 8.0f, r.y + ((float)row + 0.5f) * 8.0f);
}

/** @brief Klikne do pole číselného stepperu se značkou, vybere vše a napíše text; Tab úpravu dokončí (Enter by v dialogu potvrdil). */
static void ps_type_into(const char *name, const char *text)
{
    const ImVec4 r = ui_test_rect(name);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, name);
    pw_click_at(ImVec2(r.x + 6.0f, (r.y + r.w) * 0.5f));
    pw_key_mod(ImGuiKey_A, true, false);
    for (const char *p = text; *p; p++) {
        ImGui::GetIO().AddInputCharacter((unsigned)*p);
        pw_frame();
    }
    pw_key_mod(ImGuiKey_Tab, false, false);
    pw_frames(2);
}

/** @brief Klikne na pravý okraj prvku (tlačítko + stepperu bez nápovědy rozsahu). */
static void ps_click_mark_right(const char *name)
{
    const ImVec4 r = ui_test_rect(name);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, name);
    pw_click_at(ImVec2(r.z - (r.w - r.y) * 0.5f, (r.y + r.w) * 0.5f));
}

/** @brief Otevře záložku Sprites a vytvoří dialogem New prázdný sprite 2 x 2 (výchozí rozměr). */
static void ps_new_sprite_2x2(void)
{
    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_SPRITES;
    pw_frames(3);
    pw_click_mark("pcg.spr_new");
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->spr_new_open);
    pw_click_mark("pcg.spr_new_create");
    pw_frames(2);
}

/* ================================================================
 * Vznik spritu
 * ================================================================ */

/** @brief Grab from screen z výběru (8, 2) - (9, 3) dá sprite 2 x 2 s kódy obrazovky a prázdnou buňkou bez PCG; okno přepne na Sprites. */
static void test_grab_from_screen(void)
{
    pw_scr_set(8, 2, 0x12);
    s_snap.vram_code[2 * 40 + 9] = 0x55; /* (9, 2): kód bez povoleného PCG */
    pw_scr_set(8, 3, 0x13);
    pw_scr_set(9, 3, 0x114);
    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_SCREEN;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->spr_count);
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->spr_dirty);
    pw_drag(ps_cell_center(8, 2), ps_cell_center(9, 3));
    pw_click_mark("pcg.grab");
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, t->spr_count);
    TEST_ASSERT_EQUAL_INT(0, t->spr_active);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SPRITES, t->tab);
    TEST_ASSERT_TRUE(t->spr_dirty);
    const st_PCG_SPRITE *s = ps_sprite(0);
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_EQUAL_STRING("sprite_1", s->name);
    TEST_ASSERT_EQUAL_UINT(2, s->w);
    TEST_ASSERT_EQUAL_UINT(2, s->h);
    TEST_ASSERT_EQUAL_INT16(0x12, s->cell[0][0]);
    TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s->cell[0][1]);
    TEST_ASSERT_EQUAL_INT16(0x13, s->cell[1][0]);
    TEST_ASSERT_EQUAL_INT16(0x114, s->cell[1][1]);
}

/** @brief New sprite from selection při šířce 32 a 2 x 2 rows nad blokem 0 dá 000h, 001h / 002h, 003h. */
static void test_new_sprite_from_selection(void)
{
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_2X2_ROWS;
    pw_frames(3);
    pw_drag(pw_cell_center(0, 0), pw_cell_center(1, 1));
    TEST_ASSERT_EQUAL_INT(4, pcg_view_ui_test_state()->sel_count);
    pw_click_mark("pcg.sel_new_sprite");
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, t->spr_count);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SPRITES, t->tab);
    const st_PCG_SPRITE *s = ps_sprite(0);
    TEST_ASSERT_EQUAL_UINT(2, s->w);
    TEST_ASSERT_EQUAL_UINT(2, s->h);
    TEST_ASSERT_EQUAL_INT16(0x000, s->cell[0][0]);
    TEST_ASSERT_EQUAL_INT16(0x001, s->cell[0][1]);
    TEST_ASSERT_EQUAL_INT16(0x002, s->cell[1][0]);
    TEST_ASSERT_EQUAL_INT16(0x003, s->cell[1][1]);
}

/** @brief Výběr 41 x 1 (šířka archu 64) má tlačítko New sprite from selection zakázané. */
static void test_selection_too_large(void)
{
    pcg_view_ui_opts()->layout_width = 64;
    pw_frames(3);
    pw_drag(pw_cell_center(0, 0), pw_cell_center(40, 0));
    TEST_ASSERT_EQUAL_UINT(40, pcg_view_ui_test_state()->sel_col1);
    pw_click_mark("pcg.sel_new_sprite");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->spr_count);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, pcg_view_ui_test_state()->tab);
}

/** @brief Dialog New s rozměrem 3 x 2 dá prázdný sprite 3 x 2 s jedinečným jménem. */
static void test_new_dialog(void)
{
    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_SPRITES;
    pw_frames(3);
    pw_click_mark("pcg.spr_new");
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->spr_new_open);
    ps_type_into("pcg.spr_new_w", "3");
    ps_type_into("pcg.spr_new_h", "2");
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->spr_new_open);
    pw_click_mark("pcg.spr_new_create");
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_FALSE(t->spr_new_open);
    TEST_ASSERT_EQUAL_INT(1, t->spr_count);
    const st_PCG_SPRITE *s = ps_sprite(0);
    TEST_ASSERT_EQUAL_STRING("sprite_1", s->name);
    TEST_ASSERT_EQUAL_UINT(3, s->w);
    TEST_ASSERT_EQUAL_UINT(2, s->h);
    for (unsigned y = 0; y < 2; y++)
        for (unsigned x = 0; x < 3; x++) TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s->cell[y][x]);
    TEST_ASSERT_TRUE(t->spr_dirty);
}

/* ================================================================
 * Ruční skládání
 * ================================================================ */

/** @brief Put character vloží aktivní znak archu do buňky (1, 0); klávesa Delete ji vyprázdní. */
static void test_put_character_and_delete_key(void)
{
    ps_new_sprite_2x2();
    pw_click_at(ps_mini_center(5, 2)); /* znak 45h (šířka 32) */
    TEST_ASSERT_EQUAL_INT(0x45, pcg_view_ui_test_state()->sel_first_code);
    pw_click_at(ps_spr_center(1, 0));
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->spr_cur_x);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->spr_cur_y);
    pw_click_mark("pcg.spr_put");
    TEST_ASSERT_EQUAL_INT16(0x45, ps_sprite(0)->cell[0][1]);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0x45, pcg_view_ui_test_state()->sel_first_code, "-- the sheet selection is unchanged");

    /* klik na buňku s kódem vybere znak v archu; Delete ji vyprázdní */
    pw_click_at(ps_mini_center(16, 0)); /* znak 10h */
    TEST_ASSERT_EQUAL_INT(0x10, pcg_view_ui_test_state()->sel_first_code);
    pw_click_at(ps_spr_center(1, 0));
    TEST_ASSERT_EQUAL_INT(0x45, pcg_view_ui_test_state()->sel_first_code);
    pw_key_mod(ImGuiKey_Delete, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, ps_sprite(0)->cell[0][1]);

    /* šipka a Enter: vloží aktivní znak do buňky (1, 1) */
    pw_key_mod(ImGuiKey_DownArrow, false, false);
    pw_key_mod(ImGuiKey_Enter, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->spr_cur_y);
    TEST_ASSERT_EQUAL_INT16(0x45, ps_sprite(0)->cell[1][1]);
}

/** @brief Tažení znaku 23h ze zmenšeného archu na buňku (0, 1) náhledu vloží jeho kód. */
static void test_drag_character_to_cell(void)
{
    ps_new_sprite_2x2();
    pw_drag(ps_mini_center(3, 1), ps_spr_center(0, 1));
    TEST_ASSERT_EQUAL_INT16(0x23, ps_sprite(0)->cell[1][0]);
}

/* ================================================================
 * Seznam
 * ================================================================ */

/** @brief Přejmenování na prázdné jméno se nepřijme; platné jméno ano. */
static void test_rename_rejects_empty(void)
{
    ps_new_sprite_2x2();
    ImGuiIO &io = ImGui::GetIO();
    pw_click_mark("pcg.spr_name");
    pw_key_mod(ImGuiKey_A, true, false);
    pw_key_mod(ImGuiKey_Backspace, false, false);
    pw_key_mod(ImGuiKey_Enter, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_STRING("sprite_1", ps_sprite(0)->name);

    pw_click_mark("pcg.spr_name");
    pw_key_mod(ImGuiKey_A, true, false);
    io.AddInputCharacter('h');
    pw_frame();
    io.AddInputCharacter('i');
    pw_frame();
    pw_key_mod(ImGuiKey_Enter, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_STRING("hi", ps_sprite(0)->name);
}

/** @brief Duplicate dá jméno <jméno>_copy; Move up změní pořadí; Delete s potvrzením sprite odebere. */
static void test_duplicate_move_delete(void)
{
    ps_new_sprite_2x2();
    pw_click_mark("pcg.spr_dup");
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(2, t->spr_count);
    TEST_ASSERT_EQUAL_INT(1, t->spr_active);
    TEST_ASSERT_EQUAL_STRING("sprite_1_copy", ps_sprite(1)->name);

    pw_click_mark("pcg.spr_up");
    pw_frames(2);
    TEST_ASSERT_EQUAL_STRING("sprite_1_copy", ps_sprite(0)->name);
    TEST_ASSERT_EQUAL_STRING("sprite_1", ps_sprite(1)->name);
    TEST_ASSERT_EQUAL_INT(0, t->spr_active);

    /* Delete: potvrzení, Esc zruší, tlačítko potvrdí */
    pw_click_mark("pcg.spr_del");
    pw_frames(2);
    pw_escape();
    TEST_ASSERT_EQUAL_INT(2, t->spr_count);
    pw_click_mark("pcg.spr_del");
    pw_frames(2);
    pw_frames(3);
    pw_click_mark("ui.modal_ok");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, t->spr_count);
    TEST_ASSERT_EQUAL_STRING("sprite_1", ps_sprite(0)->name);
    TEST_ASSERT_EQUAL_INT(0, t->spr_active);
}

/** @brief Klik na řádek seznamu udělá sprite aktivním; každá změna dokumentu nastaví příznak neuložené změny. */
static void test_row_click_and_dirty(void)
{
    ps_new_sprite_2x2();
    ps_new_sprite_2x2();
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(2, t->spr_count);
    TEST_ASSERT_EQUAL_INT(1, t->spr_active);
    TEST_ASSERT_EQUAL_STRING("sprite_2", ps_sprite(1)->name);
    pw_click_mark("pcg.spr_row0");
    TEST_ASSERT_EQUAL_INT(0, t->spr_active);
    TEST_ASSERT_TRUE(t->spr_dirty);
    /* změna rozměru je změna dokumentu */
    ps_click_mark_right("pcg.spr_w");
    TEST_ASSERT_EQUAL_UINT(3, ps_sprite(0)->w);
}

/* ================================================================
 * Export spritu a znaků
 * ================================================================ */

/**
 * @brief Sprite 2 x 2 sejmutý z obrazovky: 04Ch, prázdná / 04Dh, 04Ch; roviny znaků 04Ch a 04Dh s odlišnými bajty.
 *
 * Okno po sejmutí ukazuje záložku Sprites; sprite je aktivní a jmenuje se sprite_1.
 */
static void ps_grab_2x2_with_empty(void)
{
    static const uint8_t k_red_4c[8] = {0x3C, 0x7E, 0xFF, 0xFF, 0xFF, 0xFF, 0xDB, 0x91};
    for (unsigned y = 0; y < 8; y++) s_snap.plane[1][0x4C * 8 + y] = k_red_4c[y];
    s_snap.plane[0][0x4C * 8 + 2] = 0x18;
    s_snap.plane[2][0x4D * 8 + 7] = 0xA0;
    pw_scr_set(8, 2, 0x4C);
    pw_scr_set(8, 3, 0x4D);
    pw_scr_set(9, 3, 0x4C);
    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_SCREEN;
    pw_frames(3);
    pw_drag(ps_cell_center(8, 2), ps_cell_center(9, 3));
    pw_click_mark("pcg.grab");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->spr_count);
}

/** @brief Očekávaný text exportu spritu z modulu (stejné kódy, mapa a návěští jako okno). */
static void ps_expected_sprite_text(const st_PCG_SPRITE *s, const char *label, en_PCG_TEXT_FORMAT fmt, bool map, char *buf, size_t size)
{
    uint16_t codes[PCG_SPRITE_W_MAX * PCG_SPRITE_H_MAX];
    const unsigned n = mz1500_pcg_sprite_chars(s, codes);
    const size_t len = mz1500_pcg_export_text(s_snap.plane, codes, n, map ? s : NULL, label, fmt, buf, size);
    TEST_ASSERT_TRUE_MESSAGE(len < size, "-- expected text fits the buffer");
}

/** @brief Export spritu 2 x 2 jako ASM by plane s mapou dá celý text modulu; mapa má prázdnou buňku 0FFFFh. */
static void test_export_sprite_asm_by_plane(void)
{
    ps_grab_2x2_with_empty();
    char *text = pcg_view_ui_test_export_text(&s_snap, false, PCG_TEXT_ASM_BY_PLANE, "hero", true);
    TEST_ASSERT_NOT_NULL(text);
    static char expect[4096];
    ps_expected_sprite_text(ps_sprite(0), "hero", PCG_TEXT_ASM_BY_PLANE, true, expect, sizeof(expect));
    TEST_ASSERT_EQUAL_STRING(expect, text);
    /* nezávisle na modulu: řádky mapy a první řádek červené roviny */
    TEST_ASSERT_NOT_NULL(strstr(text, "hero_map:"));
    TEST_ASSERT_NOT_NULL(strstr(text, "        DW      004Ch,0FFFFh\n        DW      004Dh,004Ch\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "hero_red:\n        DB      3Ch,7Eh,0FFh,0FFh,0FFh,0FFh,0DBh,91h ; 04Ch\n"));
    g_free(text);

    /* bez mapy chybí návěští mapy */
    text = pcg_view_ui_test_export_text(&s_snap, false, PCG_TEXT_ASM_BY_PLANE, "hero", false);
    TEST_ASSERT_NOT_NULL(text);
    TEST_ASSERT_NULL(strstr(text, "hero_map:"));
    g_free(text);
}

/** @brief Dialog Export z karty SPRITE: Copy dá do schránky výchozí formát (ASM by character s mapou, návěští ze jména) a dialog zavře. */
static void test_export_sprite_copy(void)
{
    ps_grab_2x2_with_empty();
    s_clipboard[0] = 0;
    pw_click_mark("pcg.spr_export");
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->txt_export_open);
    pw_click_mark("pcg.txe_copy");
    pw_frames(2);
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->txt_export_open);
    static char expect[4096];
    ps_expected_sprite_text(ps_sprite(0), "sprite_1", PCG_TEXT_ASM_BY_CHAR, true, expect, sizeof(expect));
    TEST_ASSERT_EQUAL_STRING(expect, s_clipboard);
}

/** @brief Výběr dvou znaků archu jako Hex dá dva řádky po 48 číslicích. */
static void test_export_selection_hex24(void)
{
    s_snap.plane[0][0] = 0x81;
    s_snap.plane[2][1 * 8 + 7] = 0xA0;
    pw_frames(2);
    pw_drag(pw_cell_center(0, 0), pw_cell_center(1, 0));
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->sel_count);
    char *text = pcg_view_ui_test_export_text(&s_snap, true, PCG_TEXT_HEX24, NULL, false);
    TEST_ASSERT_NOT_NULL(text);
    TEST_ASSERT_EQUAL_STRING("000: "
                             "8100000000000000"
                             "0000000000000000"
                             "0000000000000000"
                             "\n"
                             "001: "
                             "0000000000000000"
                             "0000000000000000"
                             "00000000000000A0"
                             "\n",
                             text);
    g_free(text);
}

/** @brief Výběr jen z prázdných míst má Export zakázaný; výběr se znakem dialog otevře. */
static void test_export_empty_selection_disabled(void)
{
    pcg_view_ui_opts()->layout_width = 40; /* šířka 40: posledních 16 pozic je prázdných */
    pw_frames(3);
    pw_click_at(pw_cell_center(39, 25));
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_state()->sel_first_code);
    TEST_ASSERT_NULL(pcg_view_ui_test_export_text(&s_snap, true, PCG_TEXT_HEX24, NULL, false));
    pw_click_mark("pcg.sel_export");
    pw_frames(2);
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->txt_export_open);

    pw_click_at(pw_cell_center(0, 0));
    pw_click_mark("pcg.sel_export");
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->txt_export_open);
    pw_escape();
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->txt_export_open);
}

/** @brief PNG spritu 2 x 1 při zvětšení 2 má v IHDR rozměr 32 x 16. */
static void test_export_sprite_png_size(void)
{
    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_SPRITES;
    pw_frames(3);
    pw_click_mark("pcg.spr_new");
    pw_frames(2);
    ps_type_into("pcg.spr_new_h", "1");
    pw_click_mark("pcg.spr_new_create");
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(2, ps_sprite(0)->w);
    TEST_ASSERT_EQUAL_UINT(1, ps_sprite(0)->h);
    size_t len = 0;
    unsigned w = 0, h = 0;
    uint8_t *png = pcg_view_ui_test_export_sprite_png(&s_snap, 2, false, false, &len, &w, &h);
    TEST_ASSERT_NOT_NULL(png);
    TEST_ASSERT_TRUE(len > 24);
    TEST_ASSERT_EQUAL_UINT(32, w);
    TEST_ASSERT_EQUAL_UINT(16, h);
    /* IHDR: šířka a výška big-endian na offsetech 16 a 20 */
    TEST_ASSERT_EQUAL_UINT32(32u, ((uint32_t)png[16] << 24) | ((uint32_t)png[17] << 16) | ((uint32_t)png[18] << 8) | png[19]);
    TEST_ASSERT_EQUAL_UINT32(16u, ((uint32_t)png[20] << 24) | ((uint32_t)png[21] << 16) | ((uint32_t)png[22] << 8) | png[23]);
    g_free(png);
}

/* ================================================================
 * Projekt a režim Live / Project
 * ================================================================ */

/** @brief Kód a modrá rovina znaku 04Ch z dat, která okno ukazuje (hex export aktivního spritu, jehož první kód je 04Ch). */
static void ps_hex_4c(char *buf, size_t size)
{
    char *t = pcg_view_ui_test_export_text(&s_snap, false, PCG_TEXT_HEX24, NULL, false);
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_EQUAL_STRING_LEN("04C: ", t, 5);
    snprintf(buf, size, "%.21s", t); /* "04C: " a 16 číslic modré roviny */
    g_free(t);
}

/**
 * @brief Uložení živého snímku a načtení dá režim Project se stejnými sprity a rozvržením; okno ukazuje
 *        roviny projektu i po změně živého snímku, Changed je 0; Freeze (F) nejde; Back to Live ukáže stroj.
 */
static void test_project_save_load_and_back_to_live(void)
{
    pcg_view_ui_opts()->layout_width = 16;
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_2X2_ROWS;
    ps_grab_2x2_with_empty();
    char *json = pcg_view_ui_test_project_save(&s_snap);
    TEST_ASSERT_NOT_NULL(json);
    const st_PCG_SPRITE saved = *ps_sprite(0);

    /* jiný stav okna před načtením: jiné rozvržení, druhý sprite */
    pcg_view_ui_opts()->layout_width = 32;
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_NONE;
    ps_new_sprite_2x2();
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->spr_count);

    /* neuložené sprity: nejdřív potvrzení, přijme ho tlačítko */
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_project_load(json));
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->proj_confirm_open);
    pw_frames(3);
    pw_click_mark("ui.modal_ok");
    pw_frames(3);
    g_free(json);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_FALSE(t->proj_confirm_open);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_PROJECT, t->mode);
    TEST_ASSERT_EQUAL_INT(1, t->spr_count);
    TEST_ASSERT_EQUAL_INT(0, t->spr_active);
    TEST_ASSERT_FALSE(t->spr_dirty);
    TEST_ASSERT_EQUAL_MEMORY(&saved, ps_sprite(0), sizeof(st_PCG_SPRITE));
    TEST_ASSERT_EQUAL_INT(16, pcg_view_ui_opts()->layout_width);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_ROWS, pcg_view_ui_test_layout()->sec[0].group);
    TEST_ASSERT_EQUAL_STRING("Project", t->status_right);
    TEST_ASSERT_EQUAL_INT(4, t->notice);

    /* změna živého snímku se v okně neprojeví */
    char hex[64];
    ps_hex_4c(hex, sizeof(hex));
    TEST_ASSERT_EQUAL_STRING("04C: 0000180000000000", hex);
    s_snap.plane[0][0x4C * 8 + 2] = 0x00;
    pw_frames(3);
    ps_hex_4c(hex, sizeof(hex));
    TEST_ASSERT_EQUAL_STRING("04C: 0000180000000000", hex);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t->status_left, "Changed: 0"), t->status_left);

    /* Freeze v režimu Project nejde (tlačítko chybí, klávesa F nic nedělá) */
    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_CHARACTERS;
    pw_frames(3);
    pw_focus_sheet_at(0, 0);
    pw_key_mod(ImGuiKey_F, false, false);
    pw_frames(2);
    TEST_ASSERT_FALSE(pcg_view_ui_frozen());

    /* Back to Live: stroj, sprity zůstanou, rozvržení se vrátí na rozvržení Live, Changed 0 */
    pw_click_mark("pcg.live");
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, t->mode);
    TEST_ASSERT_EQUAL_STRING("Live", t->status_right);
    ps_hex_4c(hex, sizeof(hex));
    TEST_ASSERT_EQUAL_STRING("04C: 0000000000000000", hex);
    TEST_ASSERT_EQUAL_INT(1, t->spr_count);
    TEST_ASSERT_EQUAL_INT(32, pcg_view_ui_opts()->layout_width);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, pcg_view_ui_test_layout()->sec[0].group);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t->status_left, "Changed: 0"), t->status_left);
}

/** @brief Text projektu bez spritů s rozvržením archu: šířka @p width, úseky @p sections (uvolnit g_free()). */
static char *ps_project_with_sheet(unsigned width, const char *sections)
{
    static st_PCG_PROJECT p; /* velká struktura */
    memset(&p, 0, sizeof(p));
    for (int i = 0; i < 8; i++) p.palette[i] = (uint8_t)i;
    p.port_f0 = 0x01;
    p.has_sheet = true;
    p.sheet_width = width;
    snprintf(p.sheet_sections, sizeof(p.sheet_sections), "%s", sections);
    char *json = mz1500_pcg_project_to_json(&p);
    TEST_ASSERT_NOT_NULL(json);
    return json;
}

/** @brief Ověří, že INI by uložilo rozvržení @p width / @p sections (háčky uložení berou pcg_view_ui_layout_for_save()). */
static void ps_assert_ini_layout(unsigned width, const char *sections, const char *what)
{
    st_PCG_VIEW_LAYOUT l;
    pcg_view_ui_layout_for_save(&l);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(width, l.width, what);
    char buf[PCG_VIEW_LAYOUT_TEXT_MAX];
    pcg_view_ui_layout_save_text(buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING_MESSAGE(sections, buf, what);
}

/**
 * @brief Rozvržení Live přežije režim Project: INI během režimu Project ukládá rozvržení Live,
 *        Save project ukládá rozvržení projektu a Back to Live vrátí rozvržení Live (i po druhém projektu).
 */
static void test_project_keeps_live_layout(void)
{
    /* rozvržení Live: šířka 40, dva úseky */
    pcg_view_ui_opts()->layout_width = 40;
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:1x1;100:2x2c"));
    pw_frames(3);
    ps_assert_ini_layout(40, "000:1x1;100:2x2c", "-- live layout before the project");

    char *json = ps_project_with_sheet(16, "000:2x2r");
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, pcg_view_ui_test_project_load(json));
    g_free(json);
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_PROJECT, pcg_view_ui_test_state()->mode);
    TEST_ASSERT_EQUAL_INT(16, pcg_view_ui_opts()->layout_width);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_ROWS, pcg_view_ui_test_layout()->sec[0].group);
    ps_assert_ini_layout(40, "000:1x1;100:2x2c", "-- INI in Project mode keeps the live layout");

    /* Save project v režimu Project ukládá rozvržení, které okno ukazuje (projektu) */
    char *saved = pcg_view_ui_test_project_save(&s_snap);
    TEST_ASSERT_NOT_NULL(saved);
    static st_PCG_PROJECT q;
    bool ign = false;
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, mz1500_pcg_project_from_json(saved, strlen(saved), &q, &ign));
    g_free(saved);
    TEST_ASSERT_TRUE(q.has_sheet);
    TEST_ASSERT_EQUAL_UINT(16, q.sheet_width);
    TEST_ASSERT_EQUAL_STRING("000:2x2r", q.sheet_sections);

    /* druhý projekt za sebou: rozvržení Live se nepřepíše prvním projektem */
    json = ps_project_with_sheet(64, "000:1x1");
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, pcg_view_ui_test_project_load(json));
    g_free(json);
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(64, pcg_view_ui_opts()->layout_width);
    ps_assert_ini_layout(40, "000:1x1;100:2x2c", "-- INI after the second project");

    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_CHARACTERS;
    pw_frames(3);
    pw_click_mark("pcg.live");
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, pcg_view_ui_test_state()->mode);
    TEST_ASSERT_EQUAL_INT(40, pcg_view_ui_opts()->layout_width);
    TEST_ASSERT_EQUAL_UINT(2, pcg_view_ui_test_layout()->nsections);
    ps_assert_ini_layout(40, "000:1x1;100:2x2c", "-- live layout after Back to Live");
}

/** @brief Načtení s neuloženými sprity otevře potvrzení; Cancel (Esc) nic nezmění. */
static void test_project_load_cancel_keeps_sprites(void)
{
    ps_new_sprite_2x2();
    char *json = pcg_view_ui_test_project_save(&s_snap);
    TEST_ASSERT_NOT_NULL(json);
    ps_new_sprite_2x2();
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_project_load(json));
    g_free(json);
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->proj_confirm_open);
    pw_escape();
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_FALSE(t->proj_confirm_open);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, t->mode);
    TEST_ASSERT_EQUAL_INT(2, t->spr_count);
    TEST_ASSERT_TRUE(t->spr_dirty);
}

/** @brief Chybný JSON nezmění režim ani sprity a otevře modál chyby. */
static void test_project_load_invalid_keeps_state(void)
{
    ps_new_sprite_2x2();
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_project_load("not json"));
    pw_frames(2);
    pw_frames(3);
    pw_click_mark("ui.modal_ok");
    pw_frames(2);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->proj_error_open);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, t->mode);
    TEST_ASSERT_EQUAL_INT(1, t->spr_count);
    TEST_ASSERT_EQUAL_STRING("sprite_1", ps_sprite(0)->name);

    /* bez spritů se chyba vrátí hned */
    pcg_view_ui_test_reset();
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_FORMAT, pcg_view_ui_test_project_load("{\"format\": \"x\"}"));
}

/** @brief Projekt bez obrazovky: mapa z nulové VRAM (všechny buňky bez PCG), i když živý snímek PCG v buňce má. */
static void test_project_without_screen(void)
{
    static st_PCG_PROJECT p; /* velká struktura */
    memset(&p, 0, sizeof(p));
    for (int i = 0; i < 8; i++) p.palette[i] = (uint8_t)i;
    p.port_f0 = 0x01;
    char *json = mz1500_pcg_project_to_json(&p);
    TEST_ASSERT_NOT_NULL(json);
    pw_scr_set(8, 2, 0x12);
    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_SCREEN;
    pcg_view_ui_opts()->scr_hl_pcg = 1;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(999, pcg_view_ui_test_state()->scr_dimmed);
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, pcg_view_ui_test_project_load(json));
    g_free(json);
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_PROJECT, pcg_view_ui_test_state()->mode);
    TEST_ASSERT_EQUAL_INT(1000, pcg_view_ui_test_state()->scr_dimmed);
}

/** @brief Při ploše 1920 x 1040 se okno se záložkou Sprites a jedním spritem vejde bez vlastního posuvníku. */
static void test_window_fits_1920_sprites_tab(void)
{
    pw_context_destroy(s_ctx);
    s_ctx = pw_context_create(1920.0f, 1040.0f);
    ps_new_sprite_2x2();
    pw_frames(2);
    ImGuiWindow *w = pw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SPRITES, pcg_view_ui_test_state()->tab);
    TEST_ASSERT_TRUE(w->Size.x <= 1920.0f);
    TEST_ASSERT_TRUE(w->Size.y <= 1040.0f);
    TEST_ASSERT_FALSE(w->ScrollbarX);
    TEST_ASSERT_FALSE(w->ScrollbarY);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_grab_from_screen);
    RUN_TEST(test_new_sprite_from_selection);
    RUN_TEST(test_selection_too_large);
    RUN_TEST(test_new_dialog);
    RUN_TEST(test_put_character_and_delete_key);
    RUN_TEST(test_drag_character_to_cell);
    RUN_TEST(test_rename_rejects_empty);
    RUN_TEST(test_duplicate_move_delete);
    RUN_TEST(test_row_click_and_dirty);
    RUN_TEST(test_export_sprite_asm_by_plane);
    RUN_TEST(test_export_sprite_copy);
    RUN_TEST(test_export_selection_hex24);
    RUN_TEST(test_export_empty_selection_disabled);
    RUN_TEST(test_export_sprite_png_size);
    RUN_TEST(test_project_save_load_and_back_to_live);
    RUN_TEST(test_project_load_cancel_keeps_sprites);
    RUN_TEST(test_project_load_invalid_keeps_state);
    RUN_TEST(test_project_without_screen);
    RUN_TEST(test_project_keeps_live_layout);
    RUN_TEST(test_window_fits_1920_sprites_tab);
    return UNITY_END();
}
