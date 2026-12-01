/**
 * @file   test_pcg_screen.cpp
 * @brief  Testy záložky Screen okna PCG Editor (mapa obrazovky, karty buňky a zmenšeného archu) bez okna systému.
 *
 * Jako ui-pcg-window: test plní snímek stavu sám a volá tělo okna přímo (MZARCH=800,
 * MZTEST_HEADLESS, bez textur). Polohy prvků se berou ze značek ui_test_mark(), stav
 * záložky z háčku pcg_view_ui_test_state(). Společní pomocníci jsou v pcg_test_util.cpp.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "ui-imgui/debugger/pcg/pcg_bp_param.h"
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

/** @brief Střed buňky (col, row) mapy v souřadnicích obrazovky (podle značky "pcg.screen" a použitého zvětšení). */
static ImVec2 ps_cell_center(unsigned col, unsigned row)
{
    const ImVec4 r = ui_test_rect("pcg.screen");
    const float cell = (float)(pcg_view_ui_test_state()->scr_zoom * 8);
    return ImVec2(r.x + ((float)col + 0.5f) * cell, r.y + ((float)row + 0.5f) * cell);
}

/** @brief Střed pozice (col, row) zmenšeného archu (zvětšení 1x: 8 px na znak). */
static ImVec2 ps_mini_center(unsigned col, unsigned row)
{
    const ImVec4 r = ui_test_rect("pcg.mini_sheet");
    return ImVec2(r.x + ((float)col + 0.5f) * 8.0f, r.y + ((float)row + 0.5f) * 8.0f);
}

/** @brief Otevře záložku Screen nastavením volby (jako po načtení INI) a nakreslí několik snímků. */
static void ps_open_screen(void)
{
    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_SCREEN;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SCREEN, pcg_view_ui_test_state()->tab);
}

/** @brief Buňka (x, y) s kódem PCG v dolních bitech a bez povoleného PCG (bit 3 = 0). */
static void ps_scr_set_off(unsigned x, unsigned y, unsigned code)
{
    const unsigned i = y * 40u + x;
    s_snap.vram_code[i] = (uint8_t)(code & 0xFFu);
    s_snap.vram_hi[i] = (uint8_t)((code >> 2) & 0xC0u);
}

/* ================================================================
 * Testy
 * ================================================================ */

/** @brief Klik na záložku Screen ji vybere; zůstane vybraná i v dalších snímcích. */
static void test_tab_click_selects_screen(void)
{
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, pcg_view_ui_test_state()->tab);
    pw_click_mark("pcg.tab_screen");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SCREEN, pcg_view_ui_test_state()->tab);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SCREEN, pcg_view_ui_opts()->tab);
    pw_frames(5);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_VIEW_TAB_SCREEN, pcg_view_ui_test_state()->tab, "-- the tab stays selected");
    /* zpět klikem na Characters */
    pw_click_mark("pcg.tab_chars");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, pcg_view_ui_test_state()->tab);
}

/** @brief Klik na buňku (8, 2) s PCG 12h vybere v archu znak 12h; karta CHARACTER a karta CELL ho ukážou. */
static void test_click_cell_selects_character(void)
{
    pw_scr_set(8, 2, 0x12);
    ps_open_screen();
    pw_click_at(ps_cell_center(8, 2));
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0x12, t->sel_first_code);
    TEST_ASSERT_EQUAL_STRING("0x012", t->char_field_text);
    TEST_ASSERT_EQUAL_INT(88, t->scr_cur_cell);
    TEST_ASSERT_EQUAL_STRING("x 8  y 2", t->scr_cell_info);
}

/** @brief Klik na buňku bez povoleného PCG výběr archu nezmění. */
static void test_click_cell_without_pcg_keeps_selection(void)
{
    ps_scr_set_off(0, 0, 0x30);
    ps_open_screen();
    pcg_view_ui_focus_char(0x05);
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(0x05, pcg_view_ui_test_state()->sel_first_code);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_VIEW_TAB_SCREEN, pcg_view_ui_test_state()->tab, "-- focus from another window keeps the Screen tab");
    pw_click_at(ps_cell_center(0, 0));
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->scr_cur_cell);
    TEST_ASSERT_EQUAL_INT(0x05, pcg_view_ui_test_state()->sel_first_code);
}

/** @brief Tažení z buňky (0, 0) na (3, 1) vybere obdélník 4 x 2 buněk. */
static void test_drag_selects_cells(void)
{
    ps_open_screen();
    pw_drag(ps_cell_center(0, 0), ps_cell_center(3, 1));
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(0, t->scr_sel_col0);
    TEST_ASSERT_EQUAL_UINT(0, t->scr_sel_row0);
    TEST_ASSERT_EQUAL_UINT(3, t->scr_sel_col1);
    TEST_ASSERT_EQUAL_UINT(1, t->scr_sel_row1);
}

/** @brief Výběr znaku 12h dá obrys výskytu právě na buňkách s kódem 12h a povoleným PCG (z prvních 1000). */
static void test_occurrences_of_selected_character(void)
{
    pw_scr_set(8, 2, 0x12);
    pw_scr_set(1, 10, 0x12);
    pw_scr_set(39, 24, 0x12);
    pw_scr_set(5, 5, 0x112);       /* stejné dolní bity, jiný kód */
    ps_scr_set_off(6, 6, 0x12);    /* kód 12h bez povolení */
    s_snap.vram_code[1005] = 0x12; /* buňka mimo obrazovku */
    s_snap.vram_hi[1005] = 0x08;
    ps_open_screen();
    pcg_view_ui_focus_char(0x12);
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_state()->scr_occurrences);
}

/** @brief PCG cells tlumí právě buňky bez bitu 3 z prvních 1000. */
static void test_pcg_cells_dims_cells_without_pcg(void)
{
    pw_scr_set(0, 0, 0x01);
    pw_scr_set(10, 3, 0x02);
    pw_scr_set(39, 24, 0x03);
    s_snap.vram_hi[1010] = 0x08; /* mimo obrazovku: nepočítá se */
    ps_open_screen();
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->scr_dimmed);
    pcg_view_ui_opts()->scr_hl_pcg = 1;
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(997, pcg_view_ui_test_state()->scr_dimmed);
}

/** @brief Klik do zmenšeného archu vybere znak (šířka 32: pozice (3, 1) = znak 23h). */
static void test_mini_sheet_click_selects(void)
{
    ps_open_screen();
    pw_click_at(ps_mini_center(3, 1));
    TEST_ASSERT_EQUAL_INT(0x23, pcg_view_ui_test_state()->sel_first_code);
}

/** @brief Aktivace prvku s fokusem klávesou Space, pak Enter (bez tlačítka myši, pw_nav_activate_keys()). */
static void ps_space_and_enter(void)
{
    pw_nav_activate_keys(ImGuiKey_Space);
    pw_nav_activate_keys(ImGuiKey_Enter);
}

/** @brief Space a Enter nad mapou s fokusem nevyberou buňku pod myší (výběr jen klikem myší). */
static void test_map_keyboard_activation_keeps_cell(void)
{
    pw_scr_set(8, 2, 0x12);
    pw_scr_set(20, 10, 0x55);
    ps_open_screen();
    pw_click_at(ps_cell_center(8, 2));
    TEST_ASSERT_EQUAL_INT(88, pcg_view_ui_test_state()->scr_cur_cell);
    const ImVec2 p = ps_cell_center(20, 10);
    ImGui::GetIO().AddMousePosEvent(p.x, p.y);
    pw_frames(2);
    ps_space_and_enter();
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(88, t->scr_cur_cell);
    TEST_ASSERT_EQUAL_INT(0x12, t->sel_first_code);
    TEST_ASSERT_EQUAL_UINT(8, t->scr_sel_col0);
    TEST_ASSERT_EQUAL_UINT(2, t->scr_sel_row1);
    pw_mouse_away();
}

/** @brief Space a Enter nad zmenšeným archem s fokusem nevyberou znak pod myší. */
static void test_mini_sheet_keyboard_activation_keeps_selection(void)
{
    ps_open_screen();
    pw_click_at(ps_mini_center(3, 1));
    TEST_ASSERT_EQUAL_INT(0x23, pcg_view_ui_test_state()->sel_first_code);
    const ImVec2 p = ps_mini_center(6, 2); /* znak 46h */
    ImGui::GetIO().AddMousePosEvent(p.x, p.y);
    pw_frames(2);
    ps_space_and_enter();
    TEST_ASSERT_EQUAL_INT(0x23, pcg_view_ui_test_state()->sel_first_code);
    pw_mouse_away();
}

/** @brief Ctrl + kolečko nad mapou změní zvětšení mapy o 1 a zvětšení archu nechá. */
static void test_ctrl_wheel_zooms_map_only(void)
{
    pcg_view_ui_opts()->scr_zoom = 2;
    ps_open_screen();
    const int sheet_zoom = pcg_view_ui_opts()->zoom;
    pw_wheel_at(ps_cell_center(5, 5), 1.0f, true);
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_opts()->scr_zoom);
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_state()->scr_zoom);
    TEST_ASSERT_EQUAL_INT_MESSAGE(sheet_zoom, pcg_view_ui_opts()->zoom, "-- sheet zoom unchanged");
    pw_wheel_at(ps_cell_center(5, 5), -1.0f, true);
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_opts()->scr_zoom);
}

/** @brief Šipka vpravo posune kurzor buňky z (0, 0) na (1, 0); Shift + šipka dolů rozšíří výběr. */
static void test_arrow_moves_cell_cursor(void)
{
    ps_open_screen();
    pw_click_at(ps_cell_center(0, 0));
    pw_key_mod(ImGuiKey_RightArrow, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->scr_cur_cell);
    pw_key_mod(ImGuiKey_DownArrow, false, true);
    pw_frame();
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(41, t->scr_cur_cell);
    TEST_ASSERT_EQUAL_UINT(1, t->scr_sel_col0);
    TEST_ASSERT_EQUAL_UINT(0, t->scr_sel_row0);
    TEST_ASSERT_EQUAL_UINT(1, t->scr_sel_row1);
}

/**
 * @brief Volby záložky Screen z INI: platné hodnoty zůstanou, hodnoty mimo rozsah tělo opraví na výchozí.
 *
 * Knihovna cfg zapisuje hodnoty prvků přímo do pcg_view_ui_opts() (cfgelement_set_handlers v lepidle),
 * test je proto nastaví stejně.
 */
static void test_screen_options_from_ini(void)
{
    st_PCG_VIEW_OPTS *o = pcg_view_ui_opts();
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, o->tab);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_ZOOM_FIT, o->scr_zoom);
    TEST_ASSERT_EQUAL_INT(PCG_SCREEN_LAYERS_ALL, o->scr_layers);
    TEST_ASSERT_EQUAL_INT(1, o->scr_grid);
    TEST_ASSERT_EQUAL_INT(0, o->scr_hl_pcg);

    o->tab = PCG_VIEW_TAB_SCREEN;
    o->scr_zoom = 6;
    o->scr_layers = PCG_SCREEN_LAYERS_TEXT;
    o->scr_grid = 0;
    o->scr_hl_pcg = 1;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SCREEN, pcg_view_ui_test_state()->tab);
    TEST_ASSERT_EQUAL_INT(6, o->scr_zoom);
    TEST_ASSERT_EQUAL_INT(6, pcg_view_ui_test_state()->scr_zoom);
    TEST_ASSERT_EQUAL_INT(PCG_SCREEN_LAYERS_TEXT, o->scr_layers);
    TEST_ASSERT_EQUAL_INT(0, o->scr_grid);
    TEST_ASSERT_EQUAL_INT(1, o->scr_hl_pcg);

    o->tab = 5;
    o->scr_zoom = 10;
    o->scr_layers = 3;
    o->scr_grid = 7;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_CHARACTERS, o->tab);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_ZOOM_FIT, o->scr_zoom);
    TEST_ASSERT_EQUAL_INT(PCG_SCREEN_LAYERS_ALL, o->scr_layers);
    TEST_ASSERT_EQUAL_INT(1, o->scr_grid);
}

/** @brief Při měřítku 1,0 a ploše 1920 x 1040 se okno se záložkou Screen vejde a nemá vlastní posuvník. */
static void test_window_fits_1920_screen_tab(void)
{
    pw_context_destroy(s_ctx);
    s_ctx = pw_context_create(1920.0f, 1040.0f);
    pcg_view_ui_opts()->tab = PCG_VIEW_TAB_SCREEN;
    pw_frames(4);
    ImGuiWindow *w = pw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_TAB_SCREEN, pcg_view_ui_test_state()->tab);
    TEST_ASSERT_TRUE(w->Size.x <= 1920.0f);
    TEST_ASSERT_TRUE(w->Size.y <= 1040.0f);
    TEST_ASSERT_FALSE(w->ScrollbarX);
    TEST_ASSERT_FALSE(w->ScrollbarY);
}

/* ================================================================
 * Breakpoint z kontextové nabídky
 * ================================================================ */

/** @brief Pravý klik na znak 04Ch v archu a položka nabídky zavolá vytvoření s popisem znaku 04Ch; stavový řádek ohlásí ID. */
static void test_bp_char_from_sheet(void)
{
    pw_frames(3);
    pw_right_click_at(pw_cell_center(12, 2)); /* šířka 32: 04Ch = řádek 2, sloupec 12 */
    pw_click_mark("pcg.bp_char");
    TEST_ASSERT_EQUAL_INT(1, s_bp_calls);
    TEST_ASSERT_FALSE(s_bp_spec.use_mask);
    TEST_ASSERT_EQUAL_HEX16(0xD260, s_bp_spec.addr);
    TEST_ASSERT_EQUAL_HEX16(0xD267, s_bp_spec.addr_end);
    TEST_ASSERT_EQUAL_INT(PCG_BP_ZONE_PCG, s_bp_spec.zone);
    TEST_ASSERT_EQUAL_STRING("Write breakpoint 7 created.", pcg_view_ui_test_state()->status_msg);
}

/** @brief Pravý klik na buňku (8, 2) s PCG 12h: první položka dá popis buňky 88, druhá popis znaku 12h. */
static void test_bp_cell_and_its_character(void)
{
    pw_scr_set(8, 2, 0x12);
    ps_open_screen();
    pw_right_click_at(ps_cell_center(8, 2));
    pw_click_mark("pcg.bp_cell");
    TEST_ASSERT_EQUAL_INT(1, s_bp_calls);
    TEST_ASSERT_TRUE(s_bp_spec.use_mask);
    TEST_ASSERT_EQUAL_HEX16(0xD458, s_bp_spec.addr);
    TEST_ASSERT_EQUAL_HEX16(0xF7FF, s_bp_spec.mask);
    TEST_ASSERT_EQUAL_INT(PCG_BP_ZONE_VRAM, s_bp_spec.zone);

    pw_right_click_at(ps_cell_center(8, 2));
    pw_click_mark("pcg.bp_cell_char");
    TEST_ASSERT_EQUAL_INT(2, s_bp_calls);
    TEST_ASSERT_FALSE(s_bp_spec.use_mask);
    TEST_ASSERT_EQUAL_HEX16(0xD090, s_bp_spec.addr);
    TEST_ASSERT_EQUAL_HEX16(0xD097, s_bp_spec.addr_end);
    TEST_ASSERT_EQUAL_INT(PCG_BP_ZONE_PCG, s_bp_spec.zone);
}

/** @brief Pravý klik do mini-archu na znak 45h dá popis znaku 45h; neúspěch vytvoření ukáže chybovou zprávu. */
static void test_bp_mini_sheet_and_failure(void)
{
    ps_open_screen();
    s_bp_result = PCG_BP_RESULT_FAILED;
    pw_right_click_at(ps_mini_center(5, 2)); /* znak 45h (šířka 32) */
    pw_click_mark("pcg.bp_char");
    TEST_ASSERT_EQUAL_INT(1, s_bp_calls);
    TEST_ASSERT_EQUAL_HEX16(0xD228, s_bp_spec.addr);
    TEST_ASSERT_EQUAL_STRING("The breakpoint could not be created.", pcg_view_ui_test_state()->status_msg);
}

/** @brief Stejný breakpoint už existuje: stavový řádek to řekne s jeho ID a nehlásí vytvoření. */
static void test_bp_already_exists_message(void)
{
    pw_frames(3);
    s_bp_result = PCG_BP_RESULT_EXISTS;
    pw_right_click_at(pw_cell_center(12, 2)); /* znak 04Ch */
    pw_click_mark("pcg.bp_char");
    TEST_ASSERT_EQUAL_INT(1, s_bp_calls);
    TEST_ASSERT_EQUAL_STRING("Write breakpoint 7 already exists.", pcg_view_ui_test_state()->status_msg);
}

/* ================================================================
 * Převod popisu na parametry debuggeru a hledání stejného breakpointu
 * ================================================================ */

/** @brief Bity update_mask společné všem breakpointům okna. */
static const uint64_t k_um_common = DBGAPI_BP_UM_ADDR | DBGAPI_BP_UM_TYPE | DBGAPI_BP_UM_ZONE | DBGAPI_BP_UM_ADDR_MATCH_MODE;

/** @brief Parametry pro znak 000h a 3FFh: rozsah 8 adres, zóna PCG, MEM_W, update_mask s ADDR_END, bez jména. */
static void test_bp_param_char_range(void)
{
    static const struct {
        unsigned code;
        uint16_t addr, end;
    } k_cases[] = {{0x000, 0xD000, 0xD007}, {0x3FF, 0xEFF8, 0xEFFF}};
    for (size_t i = 0; i < sizeof(k_cases) / sizeof(k_cases[0]); i++) {
        st_PCG_BP_SPEC spec;
        TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_char(k_cases[i].code, &spec));
        st_DBGAPI_BP_UPDATE_PARAM p;
        memset(&p, 0xA5, sizeof(p));
        pcg_bp_param_from_spec(&spec, &p);
        TEST_ASSERT_EQUAL_INT(-1, p.id);
        TEST_ASSERT_TRUE(p.update_mask == (k_um_common | DBGAPI_BP_UM_ADDR_END));
        TEST_ASSERT_EQUAL_INT(BPT_TYPE_MEM_W, p.type);
        TEST_ASSERT_EQUAL_INT(BP_ZONE_PCG, p.zone);
        TEST_ASSERT_EQUAL_INT(BP_MATCH_RANGE, p.addr_match_mode);
        TEST_ASSERT_EQUAL_HEX16(k_cases[i].addr, p.addr);
        TEST_ASSERT_EQUAL_HEX16(k_cases[i].end, p.addr_end);
        TEST_ASSERT_EQUAL_HEX16(0, p.addr_mask);
        TEST_ASSERT_NULL(p.name);
    }
}

/** @brief Parametry pro buňku 999: adresa 0D7E7h, maska 0F7FFh, zóna VRAM_FB, MEM_W, update_mask s ADDR_MASK. */
static void test_bp_param_cell_mask(void)
{
    st_PCG_BP_SPEC spec;
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_cell(999, &spec));
    st_DBGAPI_BP_UPDATE_PARAM p;
    memset(&p, 0xA5, sizeof(p));
    pcg_bp_param_from_spec(&spec, &p);
    TEST_ASSERT_EQUAL_INT(-1, p.id);
    TEST_ASSERT_TRUE(p.update_mask == (k_um_common | DBGAPI_BP_UM_ADDR_MASK));
    TEST_ASSERT_EQUAL_INT(BPT_TYPE_MEM_W, p.type);
    TEST_ASSERT_EQUAL_INT(BP_ZONE_VRAM_FB, p.zone);
    TEST_ASSERT_EQUAL_INT(BP_MATCH_MASK, p.addr_match_mode);
    TEST_ASSERT_EQUAL_HEX16(0xD7E7, p.addr);
    TEST_ASSERT_EQUAL_HEX16(0xF7FF, p.addr_mask);
    TEST_ASSERT_EQUAL_HEX16(0, p.addr_end);
    TEST_ASSERT_NULL(p.name);
}

/** @brief Breakpoint s danými poli (ostatní nulová). */
static st_BPT ps_bpt(int id, en_BPT_TYPE type, en_BP_ZONE zone, en_BP_MATCH_MODE mode, uint16_t addr, uint16_t end, uint16_t mask)
{
    st_BPT b;
    memset(&b, 0, sizeof(b));
    b.id = id;
    b.type = type;
    b.zone = zone;
    b.addr_match_mode = mode;
    b.addr = addr;
    b.addr_end = end;
    b.addr_mask = mask;
    return b;
}

/** @brief Hledání stejného breakpointu: shoda typu, zóny, adresy, konce nebo masky; blízké, ale jiné se nepočítají. */
static void test_bp_param_find_same(void)
{
    const st_BPT bpts[] = {
        ps_bpt(1, BPT_TYPE_MEM_R, BP_ZONE_PCG, BP_MATCH_RANGE, 0xD000, 0xD007, 0xFFFF),      /* jiný typ */
        ps_bpt(2, BPT_TYPE_MEM_W, BP_ZONE_PCG, BP_MATCH_RANGE, 0xD000, 0xD006, 0xFFFF),      /* jiný konec */
        ps_bpt(4, BPT_TYPE_MEM_W, BP_ZONE_CPU_VIEW, BP_MATCH_RANGE, 0xD000, 0xD007, 0xFFFF), /* jiná zóna */
        ps_bpt(6, BPT_TYPE_MEM_W, BP_ZONE_VRAM_FB, BP_MATCH_MASK, 0xD7E7, 0xD7E7, 0xFFFF),   /* jiná maska */
        ps_bpt(8, BPT_TYPE_MEM_W, BP_ZONE_VRAM_FB, BP_MATCH_RANGE, 0xD7E7, 0xD7E7, 0xF7FF),  /* rozsah místo masky */
        ps_bpt(3, BPT_TYPE_MEM_W, BP_ZONE_PCG, BP_MATCH_RANGE, 0xD000, 0xD007, 0xFFFF),      /* znak 000h */
        ps_bpt(5, BPT_TYPE_MEM_W, BP_ZONE_VRAM_FB, BP_MATCH_MASK, 0xD7E7, 0xD7E7, 0xF7FF),   /* buňka 999 */
    };
    const unsigned n = (unsigned)(sizeof(bpts) / sizeof(bpts[0]));
    st_PCG_BP_SPEC c0, c1, cell;
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_char(0x000, &c0));
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_char(0x001, &c1));
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_cell(999, &cell));
    TEST_ASSERT_EQUAL_INT(3, pcg_bp_param_find_same(bpts, n, &c0));
    TEST_ASSERT_EQUAL_INT(5, pcg_bp_param_find_same(bpts, n, &cell));
    TEST_ASSERT_EQUAL_INT(-1, pcg_bp_param_find_same(bpts, n, &c1));
    TEST_ASSERT_EQUAL_INT(-1, pcg_bp_param_find_same(NULL, 0, &c0));
    TEST_ASSERT_EQUAL_INT(-1, pcg_bp_param_find_same(bpts, 5, &c0)); /* jen blízké breakpointy */

    /* parametry z popisu a pole breakpointu, který by z nich vznikl, se shodují */
    st_DBGAPI_BP_UPDATE_PARAM p;
    pcg_bp_param_from_spec(&cell, &p);
    const st_BPT made = ps_bpt(9, (en_BPT_TYPE)p.type, (en_BP_ZONE)p.zone, (en_BP_MATCH_MODE)p.addr_match_mode, p.addr, p.addr, p.addr_mask);
    TEST_ASSERT_TRUE(pcg_bp_param_same(&made, &cell));
}

/** @brief Pruh "paleta jedné barvy" se v záložce Screen ukáže ve všech vrstvách (paleta 0F1h barví i text). */
static void test_single_color_notice_all_layers(void)
{
    for (int i = 0; i < 8; i++) s_snap.palette[i] = 5;
    ps_open_screen();
    for (int layers = PCG_SCREEN_LAYERS_ALL; layers <= PCG_SCREEN_LAYERS_TEXT; layers++) {
        pcg_view_ui_opts()->scr_layers = layers;
        pw_frames(2);
        TEST_ASSERT_EQUAL_INT_MESSAGE(3, pcg_view_ui_test_state()->notice, "-- single color notice in every layer");
    }
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_single_color_notice_all_layers);
    RUN_TEST(test_bp_char_from_sheet);
    RUN_TEST(test_bp_cell_and_its_character);
    RUN_TEST(test_bp_mini_sheet_and_failure);
    RUN_TEST(test_bp_already_exists_message);
    RUN_TEST(test_bp_param_char_range);
    RUN_TEST(test_bp_param_cell_mask);
    RUN_TEST(test_bp_param_find_same);
    RUN_TEST(test_tab_click_selects_screen);
    RUN_TEST(test_click_cell_selects_character);
    RUN_TEST(test_click_cell_without_pcg_keeps_selection);
    RUN_TEST(test_drag_selects_cells);
    RUN_TEST(test_occurrences_of_selected_character);
    RUN_TEST(test_pcg_cells_dims_cells_without_pcg);
    RUN_TEST(test_mini_sheet_click_selects);
    RUN_TEST(test_map_keyboard_activation_keeps_cell);
    RUN_TEST(test_mini_sheet_keyboard_activation_keeps_selection);
    RUN_TEST(test_ctrl_wheel_zooms_map_only);
    RUN_TEST(test_arrow_moves_cell_cursor);
    RUN_TEST(test_screen_options_from_ini);
    RUN_TEST(test_window_fits_1920_screen_tab);
    return UNITY_END();
}
