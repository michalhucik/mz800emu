/**
 * @file   test_pcg_mcp.cpp
 * @brief  Testy vrstvy těla okna PCG Editor pro ovládání přes MCP (pcg_view_mcp_run()).
 *
 * Vrstva dostane volání (`mcp_pcg_window.h`) a vykoná ho nad stavem těla stejnými funkcemi,
 * které volají tlačítka a klávesy okna. Testy volají vrstvu přímo (bez dispatch a lepidla),
 * zápis do stroje a breakpointy jsou stuby z pcg_test_util.cpp. Kde je to užitečné, provede
 * se totéž klikem nebo klávesou v okně a výsledky se porovnají.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/igfd/ImGuiFileDialog.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "mztest.h"
#include "unity.h"

#include "emulator/mcp/mcp_pcg_window.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_file.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_project.h"
#include "ui-imgui/debugger/pcg/pcg_view_internal.h"
#include "ui-imgui/debugger/pcg/pcg_view_mcp.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
#include "ui-imgui/uikit/ui_window.h"

#include "pcg_test_util.h"

/** @brief Volání pro vrstvu (velká struktura, na haldě). */
static st_MCP_PCG_WIN_CALL *s_call;
/** @brief Dočasný adresář testu (soubory exportu, projektu a sady znaků). */
static gchar *s_dir;

void setUp(void)
{
    pw_test_setup();
    ui_window_set_global_shortcuts(NULL);
    s_call = g_new0(st_MCP_PCG_WIN_CALL, 1);
    s_dir = g_dir_make_tmp("pcgmcp-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(s_dir);
}

/** @brief Smaže dočasný adresář testu i se soubory. */
static void pm_rm_dir(void)
{
    GDir *d = g_dir_open(s_dir, 0, NULL);
    if (d) {
        const gchar *n;
        while ((n = g_dir_read_name(d)) != NULL) {
            gchar *p = g_build_filename(s_dir, n, NULL);
            (void)g_remove(p);
            g_free(p);
        }
        g_dir_close(d);
    }
    (void)g_rmdir(s_dir);
    g_free(s_dir);
    s_dir = NULL;
}

void tearDown(void)
{
    ImGuiFileDialog::Instance()->Close(); /* souborový dialog z testu nesmí zůstat otevřený pro další testy */
    g_free(s_call);
    s_call = NULL;
    pm_rm_dir();
    pw_test_teardown();
}

/* ================================================================
 * Pomocníci
 * ================================================================ */

/** @brief Vynuluje vstup volání. */
static void pm_reset(int op)
{
    memset(s_call, 0, sizeof(*s_call));
    s_call->op = op;
    s_call->act.code = -1;
    s_call->act.cell = -1;
    s_call->act.scale = 2;
    s_call->act.include_map = true;
}

/** @brief Vykoná volání a přenese požadavek na otevření / zavření do `s_open`. @return Výsledek. */
static int pm_run(void)
{
    int req = -1;
    pcg_view_mcp_run(s_call, &s_snap, s_open, &req);
    if (req == 0) s_open = false;
    if (req == 1) s_open = true;
    return s_call->result;
}

/** @brief GET; vrátí kopii stavu do @p out. */
static void pm_get(st_MCP_PCG_WIN_STATE *out)
{
    pm_reset(MCP_PCG_WIN_OP_GET);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_TRUE(s_call->state_valid);
    memcpy(out, &s_call->state, sizeof(*out));
}

/** @brief Připraví akci @p act. */
static void pm_action(int act)
{
    pm_reset(MCP_PCG_WIN_OP_ACTION);
    s_call->act.act = act;
}

/** @brief Výběr obdélníku archu v akci nebo volbách. */
static void pm_sel(st_MCP_PCG_WIN_SET *s, unsigned c, unsigned r, unsigned w, unsigned h)
{
    s->has |= 1ull << MCP_PCG_WIN_SET_SEL_RECT;
    s->sel_col = c;
    s->sel_row = r;
    s->sel_cols = w;
    s->sel_rows = h;
}

/** @brief Výběr obdélníku mapy v akci nebo volbách. */
static void pm_scr(st_MCP_PCG_WIN_SET *s, unsigned c, unsigned r, unsigned w, unsigned h)
{
    s->has |= 1ull << MCP_PCG_WIN_SET_SCR_RECT;
    s->scr_col = c;
    s->scr_row = r;
    s->scr_cols = w;
    s->scr_rows = h;
}

/** @brief Vzor znaku: bajt i = base + i. */
static void pm_pattern(uint8_t out[24], uint8_t base)
{
    for (unsigned i = 0; i < 24; i++) out[i] = (uint8_t)(base + i);
}

/** @brief Zapíše vzor do znaku snímku stroje. */
static void pm_snap_char(unsigned code, uint8_t base)
{
    uint8_t b[24];
    pm_pattern(b, base);
    mz1500_pcg_edit_char_set(s_snap.plane, code, b, NULL);
}

/** @brief Cesta v dočasném adresáři (uvolnit g_free()). */
static gchar *pm_path(const char *name)
{
    return g_build_filename(s_dir, name, NULL);
}

/** @brief Obsah souboru (uvolnit g_free()); NULL = nejde přečíst. */
static gchar *pm_read(const char *path, gsize *len)
{
    gchar *c = NULL;
    if (!g_file_get_contents(path, &c, len, NULL)) return NULL;
    return c;
}

/** @brief Text projektu se znaky 000h a 001h a bez spritů (uvolnit g_free()). */
static char *pm_project_json(void)
{
    static st_PCG_PROJECT p;
    memset(&p, 0, sizeof(p));
    uint8_t b[24];
    pm_pattern(b, 0x30);
    mz1500_pcg_edit_char_set(p.plane, 0x000, b, NULL);
    pm_pattern(b, 0x60);
    mz1500_pcg_edit_char_set(p.plane, 0x001, b, NULL);
    for (int i = 0; i < 8; i++) p.palette[i] = (uint8_t)(7 - i);
    p.port_f0 = 0x01;
    return mz1500_pcg_project_to_json(&p);
}

/** @brief Otevře projekt pm_project_json() cestou testu okna a nakreslí snímky. */
static void pm_open_project(void)
{
    char *json = pm_project_json();
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, pcg_view_ui_test_project_load(json));
    g_free(json);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_PROJECT, pcg_view_ui_test_state()->mode);
}

/* ================================================================
 * Stav a volby
 * ================================================================ */

/** @brief GET čerstvého stavu: výchozí záložka, šířka 32, jeden úsek, režim Live, prázdné undo. */
static void test_get_fresh(void)
{
    pw_frame();
    st_MCP_PCG_WIN_STATE *st = g_new0(st_MCP_PCG_WIN_STATE, 1);
    pm_get(st);
    TEST_ASSERT_TRUE(st->open);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, st->tab);
    TEST_ASSERT_EQUAL_INT(0, st->chars_view);
    TEST_ASSERT_EQUAL_UINT(32, st->sheet_width);
    TEST_ASSERT_EQUAL_STRING("000:1x1", st->sections);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, st->mode);
    TEST_ASSERT_EQUAL_UINT(0, st->undo);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_NONE, st->dialog);
    TEST_ASSERT_EQUAL_UINT(0, st->nsprites);
    TEST_ASSERT_EQUAL_INT(-1, st->active_sprite);
    g_free(st);
}

/** @brief Bez kontextu ImGui projdou GET, SET i akce (vrstva ImGui nevolá); okno pak kreslí dál. */
static void test_no_imgui_context(void)
{
    pm_snap_char(0x005, 0x10);
    pw_scr_set(0, 0, 0x005);
    pw_frame();
    ImGuiContext *ctx = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(NULL);
    /* bez kontextu se nesmí assertovat (selhání by přeskočilo návrat kontextu): výsledky se sbírají */
    int rc[5];
    int wr_calls;
    pm_reset(MCP_PCG_WIN_OP_GET);
    rc[0] = pm_run();
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = (1ull << MCP_PCG_WIN_SET_TAB) | (1ull << MCP_PCG_WIN_SET_SELECT_CODE);
    s_call->set.tab = PCG_VIEW_TAB_SCREEN;
    s_call->set.select_code = 0x005;
    rc[1] = pm_run();
    pm_action(MCP_PCG_WIN_ACT_FLIP_H);
    rc[2] = pm_run();
    wr_calls = s_wr_calls;
    pm_action(MCP_PCG_WIN_ACT_GRAB_FROM_SCREEN);
    pm_scr(&s_call->act.sel, 0, 0, 1, 1);
    rc[3] = pm_run();
    gchar *p = pm_path("p.mzpcg");
    pm_action(MCP_PCG_WIN_ACT_PROJECT_SAVE);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", p);
    rc[4] = pm_run();
    ImGui::SetCurrentContext(ctx);

    for (int i = 0; i < 5; i++) TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_PCG_WIN_OK, rc[i], "-- call without an ImGui context");
    TEST_ASSERT_EQUAL_INT(1, wr_calls);
    TEST_ASSERT_TRUE(g_file_test(p, G_FILE_TEST_EXISTS));
    g_free(p);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SPRITES, pcg_view_ui_test_state()->tab); /* grab přepne na Sprites */
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->spr_count);
}

/** @brief SET je všechno, nebo nic: platná záložka s obdélníkem mimo arch nového rozvržení nezmění nic. */
static void test_set_all_or_nothing(void)
{
    pw_frame();
    st_MCP_PCG_WIN_STATE *a = g_new0(st_MCP_PCG_WIN_STATE, 1), *b = g_new0(st_MCP_PCG_WIN_STATE, 1);
    pm_get(a);
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = (1ull << MCP_PCG_WIN_SET_TAB) | (1ull << MCP_PCG_WIN_SET_SHEET_WIDTH);
    s_call->set.tab = PCG_VIEW_TAB_SPRITES;
    s_call->set.sheet_width = 16;
    pm_sel(&s_call->set, 20, 0, 1, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SEL_OUT, pm_run());
    TEST_ASSERT_EQUAL_UINT(16, s_call->detail_w);
    pm_get(b);
    TEST_ASSERT_EQUAL_MEMORY(a, b, sizeof(*a));
    g_free(a);
    g_free(b);
}

/** @brief Volby ze SET okno při dalším kreslení ukáže (záložka, zoom, paleta, výběr). */
static void test_set_options_shown(void)
{
    pw_frame();
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = (1ull << MCP_PCG_WIN_SET_ZOOM) | (1ull << MCP_PCG_WIN_SET_PALETTE_MODE) | (1ull << MCP_PCG_WIN_SET_CHARS_VIEW);
    s_call->set.zoom = 3;
    s_call->set.palette_mode = PCG_VIEW_PAL_IDENTITY;
    s_call->set.chars_view = 0;
    pm_sel(&s_call->set, 2, 1, 3, 2);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_UINT(6, s_call->state.sel_count);
    TEST_ASSERT_EQUAL_INT(0x022, s_call->state.first_code);
    pw_frame();
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(3, t->zoom);
    TEST_ASSERT_EQUAL_INT(0x022, t->sel_first_code);
    TEST_ASSERT_EQUAL_INT(6, t->sel_count);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_PAL_IDENTITY, pcg_view_ui_opts()->palette_mode);
}

/** @brief Rozvržení ze SET: šířka 16 a dva úseky; blok širší než arch = LAYOUT_INVALID. */
static void test_set_layout(void)
{
    pw_frame();
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = (1ull << MCP_PCG_WIN_SET_SHEET_WIDTH) | (1ull << MCP_PCG_WIN_SET_SECTIONS);
    s_call->set.sheet_width = 16;
    snprintf(s_call->set.sections, sizeof(s_call->set.sections), "%s", "000:1x1;040:2x2r");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_STRING("000:1x1;040:2x2r", s_call->state.sections);
    pw_frame();
    TEST_ASSERT_EQUAL_UINT(2, pcg_view_ui_test_layout()->nsections);
    TEST_ASSERT_EQUAL_INT(16, pcg_view_ui_opts()->layout_width);
    TEST_ASSERT_EQUAL_INT(0x041, pcg_view_ui_test_code_at(1, 4)); /* blok 2 x 2 po řádcích od řádku 4 */

    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = (1ull << MCP_PCG_WIN_SET_SHEET_WIDTH) | (1ull << MCP_PCG_WIN_SET_SECTIONS);
    s_call->set.sheet_width = 32;
    snprintf(s_call->set.sections, sizeof(s_call->set.sections), "%s", "000:c64,1,1,1");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_LAYOUT_INVALID, pm_run());
    TEST_ASSERT_EQUAL_INT(16, pcg_view_ui_opts()->layout_width);
}

/** @brief Freeze v režimu Project nejde; v Live zmrazí a zakáže editaci. */
static void test_set_freeze(void)
{
    pw_frame();
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_FREEZE;
    s_call->set.freeze = true;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_TRUE(s_call->state.frozen);
    TEST_ASSERT_TRUE(s_call->state.edit_blocked);
    pm_action(MCP_PCG_WIN_ACT_FLIP_H);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_EDIT_BLOCKED, pm_run());
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);

    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_FREEZE;
    s_call->set.freeze = false;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    pm_open_project();
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_FREEZE;
    s_call->set.freeze = true;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_FREEZE_IN_PROJECT, pm_run());
}

/* ================================================================
 * Sprity
 * ================================================================ */

/** @brief Grab from screen z MCP = tlačítko okna; jméno z `name`; neplatné jméno nic nezmění. */
static void test_grab_from_screen(void)
{
    pw_scr_obj_rows(3, 2, 0x10);
    pw_frame();
    pm_action(MCP_PCG_WIN_ACT_GRAB_FROM_SCREEN);
    pm_scr(&s_call->act.sel, 3, 2, 2, 2);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_TRUE(s_call->out.has_sprite);
    TEST_ASSERT_EQUAL_STRING("sprite_1", s_call->out.sprite.name);
    TEST_ASSERT_EQUAL_UINT8(2, s_call->out.sprite.w);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SPRITES, s_call->state.tab);
    const st_PCG_SPRITE *sp = pcg_view_ui_test_sprite(0);
    TEST_ASSERT_NOT_NULL(sp);
    TEST_ASSERT_EQUAL_INT(0x13, sp->cell[1][1]);

    pm_action(MCP_PCG_WIN_ACT_GRAB_FROM_SCREEN);
    pm_scr(&s_call->act.sel, 3, 2, 1, 1);
    s_call->act.has_name = true;
    snprintf(s_call->act.name, sizeof(s_call->act.name), "%s", "hero");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_STRING("hero", s_call->out.sprite.name);

    pm_action(MCP_PCG_WIN_ACT_GRAB_FROM_SCREEN);
    s_call->act.has_name = true;
    s_call->act.name[0] = 0;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SPRITE_NAME, pm_run());
    TEST_ASSERT_EQUAL_UINT(2, s_call->state.nsprites);
}

/** @brief Sprite z výběru archu; výběr 41 x 1 = SPRITE_TOO_LARGE. */
static void test_sprite_from_selection(void)
{
    pw_frame();
    pm_action(MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION);
    pm_sel(&s_call->act.sel, 0, 1, 3, 2);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_UINT8(3, s_call->out.sprite.w);
    TEST_ASSERT_EQUAL_UINT8(2, s_call->out.sprite.h);
    TEST_ASSERT_EQUAL_INT(0x020, pcg_view_ui_test_sprite(0)->cell[0][0]);

    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_SHEET_WIDTH;
    s_call->set.sheet_width = 64;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    pm_action(MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION);
    pm_sel(&s_call->act.sel, 0, 0, 41, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SPRITE_TOO_LARGE, pm_run());
    TEST_ASSERT_EQUAL_UINT(1, s_call->state.nsprites);
}

/** @brief Přejmenování, kopie a smazání spritu podle jména i aktivního; neznámé jméno; plný seznam. */
static void test_sprite_rename_duplicate_delete(void)
{
    pw_frame();
    pm_action(MCP_PCG_WIN_ACT_SPRITE_RENAME);
    s_call->act.has_name = true;
    snprintf(s_call->act.name, sizeof(s_call->act.name), "%s", "x");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_NO_ACTIVE_SPRITE, pm_run());

    pm_action(MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    pm_action(MCP_PCG_WIN_ACT_SPRITE_RENAME);
    s_call->act.has_name = true;
    snprintf(s_call->act.name, sizeof(s_call->act.name), "%s", "ship");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_STRING("ship", pcg_view_ui_test_sprite(0)->name);

    pm_action(MCP_PCG_WIN_ACT_SPRITE_DUPLICATE);
    s_call->act.has_sprite = true;
    snprintf(s_call->act.sprite, sizeof(s_call->act.sprite), "%s", "ship");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_STRING("ship_copy", s_call->out.sprite.name);
    TEST_ASSERT_EQUAL_INT(1, s_call->state.active_sprite);

    pm_action(MCP_PCG_WIN_ACT_SPRITE_DELETE);
    s_call->act.has_sprite = true;
    snprintf(s_call->act.sprite, sizeof(s_call->act.sprite), "%s", "nope");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SPRITE_NOT_FOUND, pm_run());
    TEST_ASSERT_EQUAL_STRING("nope", s_call->detail);

    pm_action(MCP_PCG_WIN_ACT_SPRITE_DELETE); /* aktivní = kopie */
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_STRING("ship_copy", s_call->out.deleted);
    TEST_ASSERT_EQUAL_UINT(1, s_call->state.nsprites);

    for (unsigned i = 1; i < MCP_PCG_WIN_SPRITES_MAX; i++) {
        pm_action(MCP_PCG_WIN_ACT_SPRITE_DUPLICATE);
        TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    }
    pm_action(MCP_PCG_WIN_ACT_SPRITE_DUPLICATE);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SPRITE_LIST_FULL, pm_run());
    TEST_ASSERT_EQUAL_UINT(MCP_PCG_WIN_SPRITES_MAX, s_call->state.nsprites);
}

/* ================================================================
 * Editace
 * ================================================================ */

/**
 * @brief Akce úprav z MCP dají stejné bajty a stejnou množinu zápisu jako klávesy okna.
 *
 * První běh: akce MCP; druhý běh po resetu těla: klávesy H, V, R, Ctrl+šipka, Ctrl+I, Delete
 * v pohledu Canvas. Výběr 2 x 2 znaků 000h, 001h, 020h, 021h.
 */
static void test_edit_actions_like_keys(void)
{
    static const int k_acts[6] = {MCP_PCG_WIN_ACT_FLIP_H, MCP_PCG_WIN_ACT_FLIP_V, MCP_PCG_WIN_ACT_ROTATE, MCP_PCG_WIN_ACT_SHIFT,
                                  MCP_PCG_WIN_ACT_INVERT, MCP_PCG_WIN_ACT_CLEAR};
    static const ImGuiKey k_keys[6] = {ImGuiKey_H, ImGuiKey_V, ImGuiKey_R, ImGuiKey_LeftArrow, ImGuiKey_I, ImGuiKey_Delete};
    static const bool k_ctrl[6] = {false, false, false, true, true, false};
    for (int i = 0; i < 6; i++) {
        uint8_t mcp_bytes[4][24], key_bytes[4][24];
        static const unsigned k_codes[4] = {0x000, 0x001, 0x020, 0x021};
        st_PCG_EDIT_SET mcp_set;

        pw_test_teardown();
        pw_test_setup();
        for (unsigned c = 0; c < 4; c++) pm_snap_char(k_codes[c], (uint8_t)(0x11 * (c + 1)));
        pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_CANVAS;
        pw_frame();
        pm_action(k_acts[i]);
        pm_sel(&s_call->act.sel, 0, 0, 2, 2);
        s_call->act.direction = 0;
        TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_PCG_WIN_OK, pm_run(), "-- MCP action");
        TEST_ASSERT_TRUE(s_call->out.machine_written);
        TEST_ASSERT_EQUAL_UINT(1, s_call->state.undo);
        mcp_set = s_wr_set;
        pw_frame();
        for (unsigned c = 0; c < 4; c++) TEST_ASSERT_TRUE(pcg_view_ui_test_char(k_codes[c], mcp_bytes[c]));

        pw_test_teardown();
        pw_test_setup();
        for (unsigned c = 0; c < 4; c++) pm_snap_char(k_codes[c], (uint8_t)(0x11 * (c + 1)));
        pw_frames(30);
        pw_focus_sheet_at(0, 0);
        pw_key_mod(ImGuiKey_RightArrow, false, true);
        pw_key_mod(ImGuiKey_DownArrow, false, true);
        pcg_view_ui_opts()->chars_view = PCG_VIEW_CHARS_CANVAS;
        pw_frames(3);
        pw_key_mod(k_keys[i], k_ctrl[i], false);
        pw_frame();
        for (unsigned c = 0; c < 4; c++) TEST_ASSERT_TRUE(pcg_view_ui_test_char(k_codes[c], key_bytes[c]));
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(key_bytes, mcp_bytes, sizeof(key_bytes), "-- bytes equal to the key");
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&s_wr_set, &mcp_set, sizeof(mcp_set), "-- written set equal to the key");
        TEST_ASSERT_EQUAL_UINT(1, pcg_view_ui_test_state()->undo_count);
    }
}

/**
 * @brief Co z okna vidí uživatel a co má chybná akce nechat beze změny.
 *
 * Stav okna z GET (výběr archu a mapy, kurzory, undo, sprity, ...) a pole těla, která
 * GET nevrací: kotva a kurzor výběru archu, požadavek na odrolování a zpráva stavového řádku.
 */
typedef struct st_PM_LOOK {
    st_MCP_PCG_WIN_STATE st;    /**< stav okna z GET */
    unsigned anc_c, anc_r;      /**< kotva výběru archu */
    unsigned cur_c, cur_r;      /**< kurzor výběru archu */
    bool scroll_req;            /**< požadavek na odrolování archu ke kurzoru */
    char status_msg[160];       /**< zpráva stavového řádku */
    int status_frames;          /**< kolik snímků ji ještě ukazovat */
    int status_tone;            /**< barva zprávy */
} st_PM_LOOK;

/** @brief Zachytí stav okna do @p out (GET a pole těla). */
static void pm_look(st_PM_LOOK *out)
{
    pm_get(&out->st);
    const st_PCG_VIEW_UI *pv = pv_ui();
    out->anc_c = pv->anc_c;
    out->anc_r = pv->anc_r;
    out->cur_c = pv->cur_c;
    out->cur_r = pv->cur_r;
    out->scroll_req = pv->scroll_req;
    snprintf(out->status_msg, sizeof(out->status_msg), "%s", pv->status_msg);
    out->status_frames = pv->status_frames;
    out->status_tone = (int)pv->status_tone;
}

/** @brief Ověří, že stav okna po chybné akci je stejný jako @p before. */
static void pm_expect_same(const st_PM_LOOK *before, const char *what)
{
    st_PM_LOOK *now = g_new0(st_PM_LOOK, 1);
    pm_look(now);
    char m[160];
    snprintf(m, sizeof(m), "-- %s: sheet selection", what);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->anc_c, now->anc_c, m);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->anc_r, now->anc_r, m);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->cur_c, now->cur_c, m);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->cur_r, now->cur_r, m);
    snprintf(m, sizeof(m), "-- %s: scroll request", what);
    TEST_ASSERT_EQUAL_MESSAGE(before->scroll_req, now->scroll_req, m);
    snprintf(m, sizeof(m), "-- %s: status bar message", what);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(before->status_msg, now->status_msg, m);
    TEST_ASSERT_EQUAL_INT_MESSAGE(before->status_frames, now->status_frames, m);
    TEST_ASSERT_EQUAL_INT_MESSAGE(before->status_tone, now->status_tone, m);
    snprintf(m, sizeof(m), "-- %s: screen selection", what);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->st.scr_col, now->st.scr_col, m);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->st.scr_row, now->st.scr_row, m);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->st.scr_cols, now->st.scr_cols, m);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->st.scr_rows, now->st.scr_rows, m);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->st.cursor_cell, now->st.cursor_cell, m);
    snprintf(m, sizeof(m), "-- %s: undo", what);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->st.undo, now->st.undo, m);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before->st.redo, now->st.redo, m);
    snprintf(m, sizeof(m), "-- %s: whole window state", what);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&before->st, &now->st, sizeof(before->st), m);
    g_free(now);
}

/**
 * @brief Výchozí stav případu: výběr archu 2 x 1 od (5, 3) a mapy 2 x 2 od (10, 5), snímek,
 *        zpráva stavového řádku; zachytí ho do @p before.
 */
static void pm_case_begin(st_PM_LOOK *before)
{
    pm_reset(MCP_PCG_WIN_OP_SET);
    pm_sel(&s_call->set, 5, 3, 2, 1);
    pm_scr(&s_call->set, 10, 5, 2, 2);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    pw_frame();
    pv_status_message("before", UI_STATUS_OK);
    pm_look(before);
}

/**
 * @brief Chybná akce nezmění okno: výběr z parametrů se při chybě vrátí (všechno, nebo nic).
 *
 * Akce nesou výběr archu i mapy jiný než okno a selžou až po kontrole výběru: nečtvercové
 * otočení, existující soubor exportu, editace při Freeze, neznámý sprite, výběr přes 8 x 8.
 */
static void test_action_error_keeps_window(void)
{
    pm_snap_char(0x000, 0x40);
    pw_frame();
    st_PM_LOOK *before = g_new0(st_PM_LOOK, 1);

    /* nečtvercové otočení */
    pm_case_begin(before);
    pm_action(MCP_PCG_WIN_ACT_ROTATE);
    pm_sel(&s_call->act.sel, 0, 0, 2, 1);
    pm_scr(&s_call->act.sel, 1, 1, 2, 2);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_NOT_SQUARE, pm_run());
    pm_expect_same(before, "rotate NOT_SQUARE");

    /* výběr přes 8 x 8 */
    pm_case_begin(before);
    pm_action(MCP_PCG_WIN_ACT_FLIP_H);
    pm_sel(&s_call->act.sel, 0, 0, 9, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SEL_TOO_LARGE, pm_run());
    pm_expect_same(before, "flip_h SEL_TOO_LARGE");

    /* existující soubor exportu bez force */
    gchar *p = pm_path("x.asm");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "old", 3, NULL));
    pm_case_begin(before);
    pm_action(MCP_PCG_WIN_ACT_EXPORT);
    s_call->act.what = MCP_PCG_WIN_WHAT_SELECTION;
    s_call->act.format = MCP_PCG_WIN_FMT_ASM_CHAR;
    pm_sel(&s_call->act.sel, 0, 0, 2, 2);
    pm_scr(&s_call->act.sel, 3, 4, 1, 1);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", p);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_FILE_EXISTS, pm_run());
    pm_expect_same(before, "export FILE_EXISTS");
    g_free(p);

    /* neznámý sprite */
    pm_case_begin(before);
    pm_action(MCP_PCG_WIN_ACT_SPRITE_RENAME);
    s_call->act.has_sprite = true;
    snprintf(s_call->act.sprite, sizeof(s_call->act.sprite), "%s", "nobody");
    s_call->act.has_name = true;
    snprintf(s_call->act.name, sizeof(s_call->act.name), "%s", "x");
    pm_sel(&s_call->act.sel, 1, 1, 1, 1);
    pm_scr(&s_call->act.sel, 0, 0, 1, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SPRITE_NOT_FOUND, pm_run());
    pm_expect_same(before, "sprite_rename SPRITE_NOT_FOUND");

    /* editace při Freeze */
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_FREEZE;
    s_call->set.freeze = true;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    pm_case_begin(before);
    pm_action(MCP_PCG_WIN_ACT_FLIP_H);
    pm_sel(&s_call->act.sel, 0, 0, 1, 1);
    pm_scr(&s_call->act.sel, 2, 2, 1, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_EDIT_BLOCKED, pm_run());
    pm_expect_same(before, "flip_h EDIT_BLOCKED");

    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    g_free(before);
}

/** @brief Chybové případy úprav: výběr přes 8 x 8, nečtvercové otočení, prohození, výběr bez znaků. */
static void test_edit_errors(void)
{
    pcg_view_ui_opts()->layout_width = 40;
    pw_frame();
    pm_action(MCP_PCG_WIN_ACT_FLIP_H);
    pm_sel(&s_call->act.sel, 0, 0, 9, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SEL_TOO_LARGE, pm_run());
    pm_action(MCP_PCG_WIN_ACT_ROTATE);
    pm_sel(&s_call->act.sel, 0, 0, 2, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_NOT_SQUARE, pm_run());
    pm_action(MCP_PCG_WIN_ACT_SWAP);
    pm_sel(&s_call->act.sel, 0, 0, 3, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_NEED_TWO, pm_run());
    pm_action(MCP_PCG_WIN_ACT_CLEAR);
    pm_sel(&s_call->act.sel, 30, 25, 2, 1); /* 1024 = 25 * 40 + 24: pozice 24 až 39 řádku 25 jsou prázdné */
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SEL_NO_CHARS, pm_run());
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);

    pm_snap_char(0x000, 0x40);
    pm_snap_char(0x001, 0x80);
    pm_action(MCP_PCG_WIN_ACT_SWAP);
    pm_sel(&s_call->act.sel, 0, 0, 2, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_UINT(2, s_call->out.changed);
}

/** @brief Undo a redo z MCP; prázdný zásobník; selhaný zápis nechá zásobník. */
static void test_undo_redo(void)
{
    pm_snap_char(0x000, 0x40);
    pw_frame();
    pm_action(MCP_PCG_WIN_ACT_UNDO);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_NOTHING_TO_UNDO, pm_run());
    pm_action(MCP_PCG_WIN_ACT_REDO);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_NOTHING_TO_REDO, pm_run());

    pm_action(MCP_PCG_WIN_ACT_CLEAR);
    pm_sel(&s_call->act.sel, 0, 0, 1, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    pw_frame();
    s_wr_result = false;
    pm_action(MCP_PCG_WIN_ACT_UNDO);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_WRITE_FAILED, pm_run());
    TEST_ASSERT_EQUAL_UINT(1, s_call->state.undo);
    s_wr_result = true;
    pm_action(MCP_PCG_WIN_ACT_UNDO);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_TRUE(s_call->out.machine_written);
    TEST_ASSERT_EQUAL_UINT(1, s_call->state.redo);
    pw_frame();
    uint8_t b[24], want[24];
    pm_pattern(want, 0x40);
    TEST_ASSERT_TRUE(pcg_view_ui_test_char(0x000, b));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, b, 24);
    pm_action(MCP_PCG_WIN_ACT_REDO);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
}

/** @brief V minulosti historie akce, které by zapsaly do stroje, nic nezapíšou; v režimu Project úprava projde. */
static void test_history_gate(void)
{
    pm_snap_char(0x000, 0x40);
    pw_frame();
    static const int k_acts[3] = {MCP_PCG_WIN_ACT_FLIP_H, MCP_PCG_WIN_ACT_UNDO, MCP_PCG_WIN_ACT_CHARSET_LOAD};
    for (int i = 0; i < 3; i++) {
        pm_action(k_acts[i]);
        s_call->hist_in_past = true;
        snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", "x.bin");
        TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_HISTORY_PAST, pm_run());
    }
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    pm_open_project();
    pm_action(MCP_PCG_WIN_ACT_WRITE_TO_MACHINE);
    s_call->hist_in_past = true;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_HISTORY_PAST, pm_run());
    pm_action(MCP_PCG_WIN_ACT_FLIP_H);
    pm_sel(&s_call->act.sel, 0, 0, 1, 1);
    s_call->hist_in_past = true;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_FALSE(s_call->out.machine_written);
    TEST_ASSERT_TRUE(s_call->state.planes_dirty);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);
    TEST_ASSERT_EQUAL_INT(0, s_pal_calls);
}

/* ================================================================
 * Projekt
 * ================================================================ */

/** @brief Uložení projektu: obsah jako cesta okna, existující soubor bez force, přepis s force, stav. */
static void test_project_save(void)
{
    pm_snap_char(0x003, 0x50);
    pw_frame();
    pm_action(MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    gchar *p = pm_path("a.mzpcg");
    pm_action(MCP_PCG_WIN_ACT_PROJECT_SAVE);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", p);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_FALSE(s_call->state.doc_dirty);
    TEST_ASSERT_EQUAL_STRING(p, s_call->state.project_path);
    gsize len = 0;
    gchar *got = pm_read(p, &len);
    char *want = pcg_view_ui_test_project_save(&s_snap);
    TEST_ASSERT_NOT_NULL(got);
    TEST_ASSERT_EQUAL_STRING(want, got);
    TEST_ASSERT_EQUAL_UINT((unsigned)len, (unsigned)s_call->out.bytes);
    g_free(want);
    g_free(got);

    TEST_ASSERT_TRUE(g_file_set_contents(p, "old", 3, NULL));
    pm_action(MCP_PCG_WIN_ACT_PROJECT_SAVE);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", p);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_FILE_EXISTS, pm_run());
    got = pm_read(p, &len);
    TEST_ASSERT_EQUAL_STRING("old", got);
    g_free(got);
    s_call->act.force = true;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    got = pm_read(p, &len);
    TEST_ASSERT_TRUE(len > 3);
    g_free(got);
    g_free(p);
}

/** @brief Otevření projektu: neuložený sprite bez force; s force režim Project; poškozený JSON bez modálu. */
static void test_project_open(void)
{
    pw_frame();
    gchar *p = pm_path("b.mzpcg");
    char *json = pm_project_json();
    TEST_ASSERT_TRUE(g_file_set_contents(p, json, -1, NULL));
    g_free(json);
    pm_action(MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());

    pm_action(MCP_PCG_WIN_ACT_PROJECT_OPEN);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", p);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_UNSAVED, pm_run());
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, s_call->state.mode);
    s_call->act.force = true;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_PROJECT, s_call->state.mode);
    TEST_ASSERT_EQUAL_STRING("b.mzpcg", s_call->state.project_name);
    TEST_ASSERT_EQUAL_STRING(p, s_call->state.project_path);
    TEST_ASSERT_EQUAL_UINT(0, s_call->out.sprites);

    gchar *bad = pm_path("bad.mzpcg");
    TEST_ASSERT_TRUE(g_file_set_contents(bad, "{not json", -1, NULL));
    pm_action(MCP_PCG_WIN_ACT_PROJECT_OPEN);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", bad);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_PROJECT_INVALID, pm_run());
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_JSON, s_call->detail_code);
    pw_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(pcg_view_ui_test_state()->proj_error_open, "-- no error modal from MCP");
    g_free(bad);
    g_free(p);
}

/** @brief Back to Live s neuloženými znaky projektu bez force a s ním; write_to_machine jako modál Write. */
static void test_back_to_live_and_write(void)
{
    pw_frame();
    pm_action(MCP_PCG_WIN_ACT_WRITE_TO_MACHINE);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_NOT_PROJECT, pm_run());

    pm_open_project();
    pm_action(MCP_PCG_WIN_ACT_WRITE_TO_MACHINE);
    s_call->act.palette = true;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_UINT(2, s_call->out.written);
    TEST_ASSERT_TRUE(s_call->out.palette_written);
    TEST_ASSERT_TRUE(s_call->out.machine_written);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&s_wr_set, 0x000) && mz1500_pcg_edit_set_has(&s_wr_set, 0x001));
    TEST_ASSERT_EQUAL_UINT8(7, s_pal_last[0]);

    pm_action(MCP_PCG_WIN_ACT_CLEAR);
    pm_sel(&s_call->act.sel, 0, 0, 1, 1);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    pm_action(MCP_PCG_WIN_ACT_BACK_TO_LIVE);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_UNSAVED_PLANES, pm_run());
    s_call->act.force = true;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_MODE_LIVE, s_call->state.mode);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_call->state.undo, "-- Write to machine is a Live undo step");
}

/* ================================================================
 * Soubory
 * ================================================================ */

/** @brief Uložení a načtení sady znaků = cesty testu okna; chybný soubor bez modálu Load Failed. */
static void test_charset_save_load(void)
{
    pm_snap_char(0x010, 0x21);
    pm_snap_char(0x011, 0x42);
    pw_frame();
    gchar *p = pm_path("c.bin");
    pm_action(MCP_PCG_WIN_ACT_CHARSET_SAVE);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", p);
    s_call->act.has_format = true;
    s_call->act.format = MCP_PCG_WIN_FMT_BIN_CHARS;
    s_call->act.first = 0x010;
    s_call->act.count = 2;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    gsize len = 0;
    gchar *got = pm_read(p, &len);
    size_t wlen = 0;
    uint8_t *want = pcg_view_ui_test_chars_save(PCG_FILE_BIN_CHARS, 0x010, 2, 0, &wlen);
    TEST_ASSERT_EQUAL_UINT((unsigned)wlen, (unsigned)len);
    TEST_ASSERT_EQUAL_MEMORY(want, got, wlen);
    g_free(want);

    pm_action(MCP_PCG_WIN_ACT_CHARSET_LOAD);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", p);
    s_call->act.has_format = true;
    s_call->act.format = MCP_PCG_WIN_FMT_BIN_CHARS;
    s_call->act.first = 0x100;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_UINT(2, s_call->out.chars);
    TEST_ASSERT_TRUE(s_call->out.machine_written);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&s_wr_set, 0x100) && mz1500_pcg_edit_set_has(&s_wr_set, 0x101));
    g_free(got);

    TEST_ASSERT_TRUE(g_file_set_contents(p, "0123456789abcdefg", 17, NULL));
    pm_action(MCP_PCG_WIN_ACT_CHARSET_LOAD);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", p);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_CHARSET_INVALID, pm_run());
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_SIZE, s_call->detail_code);
    TEST_ASSERT_EQUAL_UINT(17, (unsigned)s_call->detail_len);
    pw_frames(2);
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->chars_error_open);
    g_free(p);
}

/** @brief Export archu, výběru a spritu do souboru = bajty háčků testu okna. */
static void test_export(void)
{
    pm_snap_char(0x000, 0x11);
    pm_snap_char(0x001, 0x22);
    pw_frame();
    gchar *p = pm_path("e.png");
    pm_action(MCP_PCG_WIN_ACT_EXPORT);
    s_call->act.what = MCP_PCG_WIN_WHAT_SHEET;
    s_call->act.format = MCP_PCG_WIN_FMT_PNG;
    s_call->act.scale = 1;
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", p);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    size_t wl = 0;
    unsigned w = 0, h = 0;
    uint8_t *want = pcg_view_ui_test_export_png(&s_snap, false, 1, false, false, &wl, &w, &h);
    gsize len = 0;
    gchar *got = pm_read(p, &len);
    TEST_ASSERT_EQUAL_UINT((unsigned)wl, (unsigned)len);
    TEST_ASSERT_EQUAL_MEMORY(want, got, wl);
    TEST_ASSERT_EQUAL_UINT(w, s_call->out.width);
    g_free(want);
    g_free(got);

    gchar *t = pm_path("e.asm");
    pm_action(MCP_PCG_WIN_ACT_EXPORT);
    s_call->act.what = MCP_PCG_WIN_WHAT_SELECTION;
    s_call->act.format = MCP_PCG_WIN_FMT_ASM_CHAR;
    pm_sel(&s_call->act.sel, 0, 0, 2, 1);
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", t);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    char *wt = pcg_view_ui_test_export_text(&s_snap, true, PCG_TEXT_ASM_BY_CHAR, NULL, true);
    got = pm_read(t, &len);
    TEST_ASSERT_EQUAL_STRING(wt, got);
    g_free(wt);
    g_free(got);
    pm_action(MCP_PCG_WIN_ACT_EXPORT);
    s_call->act.what = MCP_PCG_WIN_WHAT_SELECTION;
    s_call->act.format = MCP_PCG_WIN_FMT_ASM_CHAR;
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", t);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_FILE_EXISTS, pm_run());

    pm_action(MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    gchar *sp = pm_path("s.asm");
    pm_action(MCP_PCG_WIN_ACT_EXPORT);
    s_call->act.what = MCP_PCG_WIN_WHAT_SPRITE;
    s_call->act.format = MCP_PCG_WIN_FMT_ASM_PLANE;
    snprintf(s_call->act.path, sizeof(s_call->act.path), "%s", sp);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    wt = pcg_view_ui_test_export_text(&s_snap, false, PCG_TEXT_ASM_BY_PLANE, NULL, true);
    got = pm_read(sp, &len);
    TEST_ASSERT_EQUAL_STRING(wt, got);
    g_free(wt);
    g_free(got);
    g_free(sp);
    g_free(t);
    g_free(p);
}

/* ================================================================
 * Návrh pravidla, breakpoint, dialog, zavřené okno
 * ================================================================ */

/** @brief Návrh pravidla úseku z MCP = tlačítko návrhu (úseky jako test okna test_suggest_2x2_rows). */
static void test_suggest_section(void)
{
    pw_scr_obj_rows(2, 2, 0x10);
    pw_scr_obj_rows(10, 5, 0x20);
    pw_scr_obj_rows(20, 10, 0x30);
    pw_frame();
    pm_action(MCP_PCG_WIN_ACT_SUGGEST_SECTION);
    s_call->act.has_section = true;
    s_call->act.section = 0;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_TRUE(s_call->out.suggested);
    TEST_ASSERT_EQUAL_UINT(2, s_call->out.gw);
    TEST_ASSERT_EQUAL_UINT(0x010, s_call->out.code_min);
    TEST_ASSERT_EQUAL_UINT(0x033, s_call->out.code_max);
    TEST_ASSERT_EQUAL_UINT(1, s_call->out.section);
    pw_frame();
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT(3, lay->nsections);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_ROWS, lay->sec[1].group);
    TEST_ASSERT_EQUAL_UINT(0x034, lay->sec[2].from);
    /* zpráva návrhu patří panelu Layout; při zavřeném panelu ji okno v dalším snímku smaže */
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->suggest_result);

    pm_action(MCP_PCG_WIN_ACT_SUGGEST_SECTION);
    s_call->act.has_section = true;
    s_call->act.section = 3;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_SECTION_OUT, pm_run());
    TEST_ASSERT_EQUAL_UINT(2, s_call->detail_a);
}

/**
 * @brief Návrh pravidla bez `section`: úsek znaku pod kurzorem; neplatné rozvržení okna = chyba s důvodem.
 *
 * Kurzor na znaku 012h ve dvou úsecích (000h, 010h) vybere úsek 1. Když rozvržení okna neplatí
 * (blok 4 x 4 při šířce 2; arch drží poslední platné), úsek pod kurzorem nejde určit
 * z rozvržení, které arch ukazuje: chyba LAYOUT_BROKEN s důvodem a rozvržení se nezmění.
 */
static void test_suggest_section_cursor(void)
{
    pw_scr_obj_rows(2, 2, 0x10);
    pw_frame();
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = (1ull << MCP_PCG_WIN_SET_SHEET_WIDTH) | (1ull << MCP_PCG_WIN_SET_SECTIONS);
    s_call->set.sheet_width = 32;
    snprintf(s_call->set.sections, sizeof(s_call->set.sections), "%s", "000:1x1;010:1x1");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    pm_action(MCP_PCG_WIN_ACT_SUGGEST_SECTION);
    s_call->act.sel.has = 1ull << MCP_PCG_WIN_SET_SELECT_CODE;
    s_call->act.sel.select_code = 0x012;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_TRUE(s_call->out.suggested);
    TEST_ASSERT_EQUAL_UINT(1, s_call->out.section);
    TEST_ASSERT_EQUAL_UINT(0x010, s_call->out.code_min);

    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = (1ull << MCP_PCG_WIN_SET_SHEET_WIDTH) | (1ull << MCP_PCG_WIN_SET_SECTIONS);
    s_call->set.sheet_width = 16;
    snprintf(s_call->set.sections, sizeof(s_call->set.sections), "%s", "000:1x1;040:c4,4,1,4");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    pcg_view_ui_opts()->layout_width = 2; /* jako ručně upravený INI: blok 4 x 4 je širší než arch */
    pw_frame();
    st_MCP_PCG_WIN_STATE *before = g_new0(st_MCP_PCG_WIN_STATE, 1);
    pm_get(before);
    TEST_ASSERT_EQUAL_INT(1, before->layout_error);
    pm_action(MCP_PCG_WIN_ACT_SUGGEST_SECTION);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_LAYOUT_BROKEN, pm_run());
    TEST_ASSERT_EQUAL_INT(1, s_call->detail_code);
    TEST_ASSERT_EQUAL_STRING(before->sections, s_call->state.sections);
    TEST_ASSERT_EQUAL_UINT(before->sheet_width, s_call->state.sheet_width);
    g_free(before);
}

/** @brief Breakpoint na zápis do znaku a do buňky jako kontextové nabídky; existující = bp_created false. */
static void test_break_on_write(void)
{
    pw_frame();
    pm_action(MCP_PCG_WIN_ACT_BREAK_ON_WRITE);
    s_call->act.code = 0x012;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_INT(1, s_bp_calls);
    st_PCG_BP_SPEC want;
    memset(&want, 0, sizeof(want));
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_char(0x012, &want));
    TEST_ASSERT_EQUAL_MEMORY(&want, &s_bp_spec, sizeof(want));
    TEST_ASSERT_TRUE(s_call->out.bp_created);

    s_bp_result = PCG_BP_RESULT_EXISTS;
    pm_action(MCP_PCG_WIN_ACT_BREAK_ON_WRITE);
    s_call->act.cell = 41;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_cell(41, &want));
    TEST_ASSERT_EQUAL_MEMORY(&want, &s_bp_spec, sizeof(want));
    TEST_ASSERT_FALSE(s_call->out.bp_created);
    TEST_ASSERT_EQUAL_INT(7, s_call->out.bp_id);

    s_bp_result = PCG_BP_RESULT_FAILED;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_BP_FAILED, pm_run());
}

/** @brief Otevřený modál Export PNG: SET a akce vrátí DIALOG_OPEN se jménem, GET ho ukáže. */
static void test_dialog_open(void)
{
    pw_frames(3);
    pw_click_mark("pcg.export");
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->export_open);
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_TAB;
    s_call->set.tab = PCG_VIEW_TAB_SCREEN;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_OPEN, pm_run());
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_EXPORT_PNG, s_call->detail_code);
    pm_action(MCP_PCG_WIN_ACT_FLIP_H);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_OPEN, pm_run());
    st_MCP_PCG_WIN_STATE *st = g_new0(st_MCP_PCG_WIN_STATE, 1);
    pm_get(st);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_EXPORT_PNG, st->dialog);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, st->tab);
    g_free(st);
}

/**
 * @brief Otevřený souborový dialog okna (klíč "Pcg...") bez kontextu ImGui: GET ho ukáže, SET
 *        a akce vrátí DIALOG_OPEN; souborový dialog jiného okna okno PCG Editor neblokuje.
 *
 * Stav souborového dialogu se čte z instance ImGuiFileDialog (klíč otevřeného dialogu), ne
 * z ImGui; dialog se otevře bez kreslení (OpenDialog() jen nastaví klíč a příznak).
 */
static void test_file_dialog_open(void)
{
    pw_frame();
    IGFD::FileDialogConfig cfg;
    cfg.path = s_dir;
    ImGuiFileDialog::Instance()->OpenDialog("PcgProjectSaveFch", "Save project", ".mzpcg", cfg);
    TEST_ASSERT_TRUE(ImGuiFileDialog::Instance()->IsOpened("PcgProjectSaveFch"));

    ImGuiContext *ctx = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(NULL);
    /* bez kontextu se nesmí assertovat (selhání by přeskočilo návrat kontextu): výsledky se sbírají */
    int rc[3], dlg[3];
    pm_reset(MCP_PCG_WIN_OP_GET);
    rc[0] = pm_run();
    dlg[0] = s_call->state.dialog;
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_TAB;
    s_call->set.tab = PCG_VIEW_TAB_SCREEN;
    rc[1] = pm_run();
    dlg[1] = s_call->detail_code;
    pm_action(MCP_PCG_WIN_ACT_FLIP_H);
    rc[2] = pm_run();
    dlg[2] = s_call->detail_code;
    ImGui::SetCurrentContext(ctx);

    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, rc[0]);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_PCG_WIN_DIALOG_FILE_DIALOG, dlg[0], "-- GET shows the file dialog");
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_OPEN, rc[1]);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_FILE_DIALOG, dlg[1]);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_OPEN, rc[2]);
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_FILE_DIALOG, dlg[2]);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, s_call->state.tab);
    TEST_ASSERT_EQUAL_INT(0, s_wr_calls);

    /* souborový dialog jiného okna */
    ImGuiFileDialog::Instance()->Close();
    ImGuiFileDialog::Instance()->OpenDialog("MemBrowserFch", "Other", ".bin", cfg);
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_TAB;
    s_call->set.tab = PCG_VIEW_TAB_SCREEN;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_DIALOG_NONE, s_call->state.dialog);
    ImGuiFileDialog::Instance()->Close();
}

/** @brief Akce na zavřeném okně ho otevře; SET bez open a focus ho neotevře, open ano. */
static void test_closed_window(void)
{
    s_open = false;
    pw_frame();
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_TAB;
    s_call->set.tab = PCG_VIEW_TAB_SCREEN;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_FALSE(s_open);
    TEST_ASSERT_FALSE(s_call->state.open);
    pm_action(MCP_PCG_WIN_ACT_BREAK_ON_WRITE);
    s_call->act.code = 1;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_TRUE(s_call->out.opened);
    TEST_ASSERT_TRUE(s_open);
    TEST_ASSERT_TRUE(s_call->state.open);
    pm_reset(MCP_PCG_WIN_OP_SET);
    s_call->set.has = 1ull << MCP_PCG_WIN_SET_OPEN;
    s_call->set.open = false;
    TEST_ASSERT_EQUAL_INT(MCP_PCG_WIN_OK, pm_run());
    TEST_ASSERT_FALSE(s_open);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_get_fresh);
    RUN_TEST(test_no_imgui_context);
    RUN_TEST(test_set_all_or_nothing);
    RUN_TEST(test_set_options_shown);
    RUN_TEST(test_set_layout);
    RUN_TEST(test_set_freeze);
    RUN_TEST(test_grab_from_screen);
    RUN_TEST(test_sprite_from_selection);
    RUN_TEST(test_sprite_rename_duplicate_delete);
    RUN_TEST(test_edit_actions_like_keys);
    RUN_TEST(test_edit_errors);
    RUN_TEST(test_action_error_keeps_window);
    RUN_TEST(test_undo_redo);
    RUN_TEST(test_history_gate);
    RUN_TEST(test_project_save);
    RUN_TEST(test_project_open);
    RUN_TEST(test_back_to_live_and_write);
    RUN_TEST(test_charset_save_load);
    RUN_TEST(test_export);
    RUN_TEST(test_suggest_section);
    RUN_TEST(test_suggest_section_cursor);
    RUN_TEST(test_break_on_write);
    RUN_TEST(test_dialog_open);
    RUN_TEST(test_file_dialog_open);
    RUN_TEST(test_closed_window);
    return UNITY_END();
}
