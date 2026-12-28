/**
 * @file   test_bpt_windows.cpp
 * @brief  Testy okna Breakpoints a editoru breakpointu (src/ui-imgui/debugger/breakpoints).
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Jádro
 * breakpointů je skutečné (g_breakpoints), pomocné funkce fronty dbgapi
 * (dbg_ui_bp_*) nahrazují stuby tohoto souboru: zaznamenají poslední
 * požadavek a vrátí nastavený výsledek (s_cmd_ok), takže lze zkoušet
 * i vypršení času příkazu.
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
#include "libs/igfd/ImGuiFileDialog.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}
#include "emulator/debugger/breakpoints.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/breakpoints/bpt_edit_logic.h"
#include "ui-imgui/debugger/breakpoints/bpt_edit_panel.h"
#include "ui-imgui/debugger/breakpoints/bpt_state.h"
#include "ui-imgui/debugger/breakpoints/bpt_window.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/* ================================================================
 * Stuby pomocných funkcí fronty dbgapi
 * ================================================================ */

/** @brief Výsledek, který stuby příkazů vracejí (false = vypršení času příkazu). */
static bool s_cmd_ok = true;
/** @brief Počet volání dbg_ui_bp_update() a dbg_ui_bp_create_with_init(). */
static int s_bp_writes = 0;
/** @brief Počet volání dbg_ui_bp_remove(). */
static int s_bp_removes = 0;
/** @brief Počet volání dbg_ui_bpgrp_remove(). */
static int s_grp_removes = 0;
/** @brief Kopie posledního požadavku na zápis breakpointu (řetězce se nekopírují). */
static st_DBGAPI_BP_UPDATE_PARAM s_last_param;

extern "C" bool dbg_ui_bp_add(uint16_t addr, int *out_id)
{
    (void)addr;
    if (out_id) *out_id = 1;
    return s_cmd_ok;
}
extern "C" bool dbg_ui_bp_remove(int id)
{
    (void)id;
    s_bp_removes++;
    return s_cmd_ok;
}
extern "C" bool dbg_ui_bp_update(const st_DBGAPI_BP_UPDATE_PARAM *p)
{
    s_bp_writes++;
    s_last_param = *p;
    return s_cmd_ok;
}
extern "C" bool dbg_ui_bp_set_enabled(int id, bool enabled) { (void)id; (void)enabled; return s_cmd_ok; }
extern "C" bool dbg_ui_bp_set_parent(int id, int parent_id) { (void)id; (void)parent_id; return s_cmd_ok; }
extern "C" bool dbg_ui_bp_create_with_init(st_DBGAPI_BP_UPDATE_PARAM *p, int *out_id)
{
    s_bp_writes++;
    s_last_param = *p;
    if (s_cmd_ok && out_id) *out_id = 1;
    return s_cmd_ok;
}
extern "C" bool dbg_ui_bpgrp_add(const char *name, int parent, int *out_id)
{
    (void)name;
    (void)parent;
    if (out_id) *out_id = 1;
    return s_cmd_ok;
}
extern "C" bool dbg_ui_bpgrp_remove(int id)
{
    (void)id;
    s_grp_removes++;
    return s_cmd_ok;
}
extern "C" bool dbg_ui_bpgrp_update(const st_DBGAPI_BPGRP_UPDATE_PARAM *p) { (void)p; return s_cmd_ok; }
extern "C" bool dbg_ui_bp_clear_all(void) { return s_cmd_ok; }
extern "C" bool dbg_ui_bp_load_from_file(const char *filepath) { (void)filepath; return s_cmd_ok; }
extern "C" bool dbg_ui_bp_reset_hits(int id) { (void)id; return s_cmd_ok; }
extern "C" bool dbg_ui_bp_test_eval(st_DBGAPI_BP_TEST_EVAL_PARAM *p) { (void)p; return s_cmd_ok; }

/** @brief Stub přípravy souborového dialogu (skutečná je v ui-imgui/filechooser). */
void imgui_filechooser_prepare_config(baseui_fchooser_category_t cat, IGFD::FileDialogConfig &config)
{
    (void)cat;
    (void)config;
}

/* ================================================================
 * Kontext ImGui
 * ================================================================ */

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @return Vytvořený kontext (je aktuální); ruší ho bw_context_destroy().
 */
static ImGuiContext *bw_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(2400.0f, 1600.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z bw_context_create().
 * @param ctx Kontext.
 */
static void bw_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Jeden snímek: okna breakpointů tak, jak je volá hlavní smyčka oken. */
static void bw_frame(void)
{
    ImGui::NewFrame();
    imgui_breakpoints_window(&g_gui->showBreakpointsWindow);
    ImGui::EndFrame();
}

/**
 * @brief Najde okno editoru breakpointu podle stabilního ID.
 * @return Okno, nebo NULL, pokud ještě nevzniklo.
 */
static ImGuiWindow *bw_editor_window(void)
{
    return ImGui::FindWindowByName("###bpt_edit_panel");
}

/**
 * @brief Napodobené globální zkratky emulátoru pro klávesu B jako v imgui_global_shortcuts().
 *
 * Alt+B přepne okno Breakpoints (při otevírání nastaví opened_via_alt_b),
 * Alt+Shift+B okno Bookmarks. Rám okna (ui_window_end()) je volá při
 * fokusu okna Breakpoints; skutečné zkratky potřebují celé jádro.
 */
static void bw_global_shortcuts(void)
{
    const ImGuiIO &io = ImGui::GetIO();
    if (!io.KeyAlt || io.KeyCtrl || !ImGui::IsKeyPressed(ImGuiKey_B, false)) return;
    if (io.KeyShift) {
        s_gui.showBookmarksWindow = !s_gui.showBookmarksWindow;
    } else {
        if (!s_gui.showBreakpointsWindow) g_bpt_ui.opened_via_alt_b = true;
        s_gui.showBreakpointsWindow = !s_gui.showBreakpointsWindow;
    }
}

/** @brief Příprava před testem (rozhraní Unity): prázdné breakpointy, čistý stav oken, měřítko 1,0. */
void setUp(void)
{
    ui_window_set_global_shortcuts(bw_global_shortcuts);
    breakpoints_clear_all();
    g_breakpoints.next_id = 1;
    bpt_state_init();
    memset(&s_gui, 0, sizeof(s_gui));
    s_cmd_ok = true;
    s_bp_writes = 0;
    s_bp_removes = 0;
    s_grp_removes = 0;
    memset(&s_last_param, 0, sizeof(s_last_param));
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) bw_context_destroy(ImGui::GetCurrentContext());
}

/* ================================================================
 * Úloha 2: editor nezávislý na okně Breakpoints (V01, V02)
 * ================================================================ */

/**
 * @brief Editor otevřený z I/O Ports se vykreslí, i když je okno Breakpoints zavřené (V01).
 */
static void test_editor_renders_without_breakpoints_window(void)
{
    ImGuiContext *ctx = bw_context_create();
    g_gui->showBreakpointsWindow = false;
    bw_frame();
    TEST_ASSERT_NULL_MESSAGE(bw_editor_window(), "the editor must not exist before it is opened");

    bpt_edit_panel_open_new_iorq(0x00CE, true);
    bw_frame();
    ImGuiWindow *w = bw_editor_window();
    TEST_ASSERT_NOT_NULL_MESSAGE(w, "the editor must be drawn while the Breakpoints window is closed");
    TEST_ASSERT_TRUE_MESSAGE(w->WasActive || w->Active, "the editor window must be active in the frame after opening");
    TEST_ASSERT_FALSE_MESSAGE(g_gui->showBreakpointsWindow, "opening the editor must not open the Breakpoints window");
    bw_context_destroy(ctx);
}

/**
 * @brief Zavření okna Breakpoints editor neskryje (V02).
 */
static void test_editor_survives_closing_breakpoints_window(void)
{
    ImGuiContext *ctx = bw_context_create();
    g_gui->showBreakpointsWindow = true;
    bpt_edit_panel_open(BPT_ITEM_EVENT, -1);
    bw_frame();
    bw_frame();
    ImGuiWindow *w = bw_editor_window();
    TEST_ASSERT_NOT_NULL(w);
    g_gui->showBreakpointsWindow = false;
    bw_frame();
    const int frame = ImGui::GetFrameCount();
    w = bw_editor_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_INT_MESSAGE(frame, w->LastFrameActive, "the editor must stay drawn after the Breakpoints window is closed");
    bw_context_destroy(ctx);
}

/* ================================================================
 * Úloha 3: logika editoru (V05 až V09)
 * ================================================================ */

/**
 * @brief Pracovní kopie nového breakpointu PC_EXEC s výchozími hodnotami editoru.
 * @param[out] ep Stav editoru.
 */
static void bw_new_event(BptEditPanelState *ep)
{
    memset(ep, 0, sizeof(*ep));
    ep->type = BPT_ITEM_EVENT;
    ep->edit_id = -1;
    ep->wc_enabled = true;
    ep->wc_auto_name = true;
    ep->wc_parent_group_id = -1;
    ep->wc_type = BPT_TYPE_PC_EXEC;
    ep->wc_zone = BP_ZONE_CPU_VIEW;
    ep->wc_addr_mask = 0xFFFF;
    ep->wc_port_mask = 0xFFFF;
    ep->wc_bank_id_mask = 0xFF;
    ep->wc_im0_enabled = ep->wc_im1_enabled = ep->wc_im2_enabled = true;
}

/**
 * @brief Konec rozsahu se u PC_EXEC v režimu Range posílá jádru (V05); v režimu Single je roven adrese.
 */
static void test_request_pc_exec_range_end(void)
{
    BptEditPanelState ep;
    st_DBGAPI_BP_UPDATE_PARAM p;
    st_BPT_EDIT_REQUEST_BUF buf;
    bw_new_event(&ep);
    ep.wc_addr = 0x1000;
    ep.wc_addr_end = 0x10FF;
    ep.wc_addr_match_mode = BP_MATCH_RANGE;

    bpt_edit_build_request(&ep, &p, &buf);
    TEST_ASSERT_TRUE(p.update_mask & DBGAPI_BP_UM_ADDR_END);
    TEST_ASSERT_EQUAL_HEX16(0x1000, p.addr);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x10FF, p.addr_end, "PC_EXEC in Range mode must send the end address");
    TEST_ASSERT_EQUAL_INT(BP_MATCH_RANGE, p.addr_match_mode);

    ep.wc_type = BPT_TYPE_MEM_W;
    bpt_edit_build_request(&ep, &p, &buf);
    TEST_ASSERT_EQUAL_HEX16(0x10FF, p.addr_end);

    ep.wc_type = BPT_TYPE_PC_EXEC;
    ep.wc_addr_match_mode = BP_MATCH_SINGLE;
    bpt_edit_build_request(&ep, &p, &buf);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1000, p.addr_end, "Single mode sends end == address");

    /* typ bez adresy posílá adresu 0 a zónu neposílá */
    ep.wc_type = BPT_TYPE_IORQ_W;
    ep.wc_port = 0xCE;
    bpt_edit_build_request(&ep, &p, &buf);
    TEST_ASSERT_EQUAL_HEX16(0x0000, p.addr);
    TEST_ASSERT_EQUAL_HEX16(0x00CE, p.port);
    TEST_ASSERT_FALSE(p.update_mask & DBGAPI_BP_UM_ZONE);
    TEST_ASSERT_TRUE(p.update_mask & DBGAPI_BP_UM_PORT);
}

/**
 * @brief Důvod zakázaného OK jmenuje skutečné neplatné pole a jeho záložku (V06).
 */
static void test_validate_names_first_invalid_field(void)
{
    BptEditPanelState ep;
    st_BPT_EDIT_ERROR err;
    bw_new_event(&ep);
    TEST_ASSERT_TRUE_MESSAGE(bpt_edit_validate(&ep, &err), "a new PC_EXEC breakpoint with defaults is valid");
    TEST_ASSERT_NULL(err.message);

    ep.wc_type = BPT_TYPE_IRQ_SIG;
    TEST_ASSERT_FALSE(bpt_edit_validate(&ep, &err));
    TEST_ASSERT_EQUAL_INT(BPT_EDIT_TAB_TRIGGER, err.tab);
    TEST_ASSERT_EQUAL_STRING("Select at least one source.", err.message);

    ep.wc_type = BPT_TYPE_HW_EVENT;
    TEST_ASSERT_FALSE(bpt_edit_validate(&ep, &err));
    TEST_ASSERT_EQUAL_STRING("Select an event.", err.message);

    ep.wc_type = BPT_TYPE_PC_EXEC;
    ep.wc_addr = 0x2000;
    ep.wc_addr_end = 0x1000;
    ep.wc_addr_match_mode = BP_MATCH_RANGE;
    TEST_ASSERT_FALSE(bpt_edit_validate(&ep, &err));
    TEST_ASSERT_EQUAL_STRING("End address must not be lower than Address.", err.message);

    ep.wc_addr_match_mode = BP_MATCH_SINGLE;
    ep.wc_auto_name = false;
    TEST_ASSERT_FALSE(bpt_edit_validate(&ep, &err));
    TEST_ASSERT_EQUAL_INT(BPT_EDIT_TAB_NAME, err.tab);
    TEST_ASSERT_EQUAL_STRING("Name must not be empty.", err.message);
    TEST_ASSERT_TRUE(bpt_edit_tab_has_error(&ep, BPT_EDIT_TAB_NAME));
    TEST_ASSERT_FALSE(bpt_edit_tab_has_error(&ep, BPT_EDIT_TAB_TRIGGER));

    /* skupina: jen jméno */
    memset(&ep, 0, sizeof(ep));
    ep.type = BPT_ITEM_GROUP;
    ep.edit_id = -1;
    TEST_ASSERT_FALSE(bpt_edit_validate(&ep, &err));
    TEST_ASSERT_EQUAL_STRING("Name must not be empty.", err.message);
    snprintf(ep.wc_name, sizeof(ep.wc_name), "Loader");
    TEST_ASSERT_TRUE(bpt_edit_validate(&ep, &err));
}

/**
 * @brief Náhled automatického jména má tvar, jaký vytvoří jádro, a Log only ho použije (V07).
 */
static void test_auto_name_matches_core(void)
{
    BptEditPanelState ep;
    char name[64];
    bw_new_event(&ep);
    ep.wc_addr = 0x1234;
    snprintf(ep.wc_name, sizeof(ep.wc_name), "my name");
    bpt_edit_auto_name(&ep, name, sizeof(name));

    /* jméno, které pro touž adresu vytvoří jádro */
    const int id = breakpoints_add_auto(0x1234, NULL, -1);
    TEST_ASSERT_TRUE(id >= 0);
    TEST_ASSERT_TRUE(breakpoints_set_auto_name(id, true));
    const st_BPT *bpt = breakpoints_find_by_id(id);
    TEST_ASSERT_NOT_NULL(bpt);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(bpt->name, name, "the preview must equal the name the core generates");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("my name", ep.wc_name, "the user's name must stay in the working copy");

    st_DBGAPI_BP_UPDATE_PARAM p;
    st_BPT_EDIT_REQUEST_BUF buf;
    ep.wc_action_mode = BPT_ACTION_MODE_LOG_ONLY;
    bpt_edit_build_request(&ep, &p, &buf);
    char expected[128];
    snprintf(expected, sizeof(expected), "log \"BP %s\"; continue", bpt->name);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, p.action, "Log only must log the real name");
    TEST_ASSERT_FALSE_MESSAGE(p.update_mask & DBGAPI_BP_UM_NAME, "with the automatic name the user's text is not sent");

    ep.wc_auto_name = false;
    bpt_edit_build_request(&ep, &p, &buf);
    TEST_ASSERT_EQUAL_STRING("log \"BP my name\"; continue", p.action);
    TEST_ASSERT_TRUE(p.update_mask & DBGAPI_BP_UM_NAME);
}

/**
 * @brief Po chybě příkazu se editor nezavírá a změny zůstávají (V08); po chybě rozboru zůstává příznak změn (V09).
 */
static void test_close_and_dirty_after_apply(void)
{
    TEST_ASSERT_TRUE(bpt_edit_close_after_apply(true, false, false));
    TEST_ASSERT_FALSE_MESSAGE(bpt_edit_close_after_apply(false, false, false), "a failed command must keep the editor open");
    TEST_ASSERT_FALSE(bpt_edit_close_after_apply(true, true, false));
    TEST_ASSERT_FALSE(bpt_edit_close_after_apply(true, false, true));

    TEST_ASSERT_FALSE(bpt_edit_dirty_after_apply(true, false, false));
    TEST_ASSERT_TRUE(bpt_edit_dirty_after_apply(false, false, false));
    TEST_ASSERT_TRUE_MESSAGE(bpt_edit_dirty_after_apply(true, true, false), "a saved expression with a parse error keeps the editor dirty");
    TEST_ASSERT_TRUE_MESSAGE(bpt_edit_dirty_after_apply(true, false, true), "a saved action with a parse error keeps the editor dirty");
}

/**
 * @brief Selhání příkazu dbgapi při OK nechá editor otevřený s pracovní kopií a chybou (V08, okno).
 *
 * OK se stiskne klávesou Enter (patička ji bere, když má okno fokus).
 */
static void test_editor_stays_open_when_command_fails(void)
{
    ImGuiContext *ctx = bw_context_create();
    ImGuiIO &io = ImGui::GetIO();
    g_gui->showBreakpointsWindow = false;
    bpt_edit_panel_open_new_iorq(0x00CE, true);
    bw_frame();
    bw_frame();
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    TEST_ASSERT_TRUE(ep->visible);
    TEST_ASSERT_EQUAL_INT(BPT_TYPE_IORQ_W, ep->wc_type);
    TEST_ASSERT_EQUAL_HEX16(0x00CE, ep->wc_port);

    s_cmd_ok = false;
    io.AddKeyEvent(ImGuiKey_Enter, true);
    bw_frame();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    bw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_bp_writes, "Enter must press OK once");
    TEST_ASSERT_TRUE_MESSAGE(ep->visible, "a failed command must keep the editor open");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x00CE, ep->wc_port, "the working copy must be kept");
    TEST_ASSERT_TRUE_MESSAGE(ep->apply_error[0] != '\0', "the footer must show the error");
    TEST_ASSERT_EQUAL_INT(-1, ep->edit_id);

    /* druhý pokus projde: editor se zavře a požadavek nese port */
    s_cmd_ok = true;
    io.AddKeyEvent(ImGuiKey_Enter, true);
    bw_frame();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    bw_frame();
    TEST_ASSERT_EQUAL_INT(2, s_bp_writes);
    TEST_ASSERT_FALSE(ep->visible);
    TEST_ASSERT_EQUAL_INT(BPT_TYPE_IORQ_W, s_last_param.type);
    TEST_ASSERT_EQUAL_HEX16(0x00CE, s_last_param.port);
    bw_context_destroy(ctx);
}

/**
 * @brief Druhé otevření při neuložených změnách práci nepřepíše; táž položka se jen vynese do popředí.
 */
static void test_open_while_dirty_keeps_work(void)
{
    ImGuiContext *ctx = bw_context_create();
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    bpt_edit_panel_open(BPT_ITEM_EVENT, -1);
    bw_frame();
    ep->wc_addr = 0x4242;
    ep->dirty = true;

    /* totéž "new" znovu: nic se nepřepíše a dotaz se neotevře */
    bpt_edit_panel_open(BPT_ITEM_EVENT, -1);
    bw_frame();
    TEST_ASSERT_EQUAL_HEX16(0x4242, ep->wc_addr);
    TEST_ASSERT_FALSE(ep->show_discard_confirm);

    /* jiný zdroj (I/O Ports): dotaz, práce zůstává, předvyplnění čeká */
    bpt_edit_panel_open_new_iorq(0x00F2, false);
    TEST_ASSERT_TRUE(ep->show_discard_confirm);
    TEST_ASSERT_TRUE(ep->pending_prefill);
    TEST_ASSERT_EQUAL_HEX16(0x4242, ep->wc_addr);
    TEST_ASSERT_EQUAL_INT(BPT_TYPE_PC_EXEC, ep->wc_type);
    bw_frame();
    TEST_ASSERT_TRUE(ep->visible);
    bw_context_destroy(ctx);
}

/* ================================================================
 * Ovládání okna myší a klávesnicí (vstup vložený do fronty ImGui)
 * ================================================================ */

/**
 * @brief Klikne levým tlačítkem do středu obdélníku značky ui_test_mark() (čtyři snímky).
 * @param mark Jméno značky.
 */
static void bw_click_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    bw_frame();
    io.AddMouseButtonEvent(0, true);
    bw_frame();
    io.AddMouseButtonEvent(0, false);
    bw_frame();
    bw_frame();
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void bw_key(ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    bw_frame();
    io.AddKeyEvent(key, false);
    bw_frame();
}

/**
 * @brief Dá fokus oknu Breakpoints klikem do jeho titulku.
 */
static void bw_focus_window(void)
{
    ImGuiWindow *w = NULL;
    for (ImGuiWindow *it : ImGui::GetCurrentContext()->Windows) {
        if (strstr(it->Name, "###Breakpoints##bpt_main")) w = it;
    }
    TEST_ASSERT_NOT_NULL_MESSAGE(w, "the Breakpoints window must exist");
    const ImRect tb = w->TitleBarRect();
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(tb.Min.x + 60.0f, (tb.Min.y + tb.Max.y) * 0.5f);
    bw_frame();
    io.AddMouseButtonEvent(0, true);
    bw_frame();
    io.AddMouseButtonEvent(0, false);
    bw_frame();
    io.AddMousePosEvent(-100.0f, -100.0f);
    bw_frame();
}

/**
 * @brief Stiskne a pustí Alt+B, případně Alt+Shift+B (dva snímky).
 * @param shift true = se Shift.
 */
static void bw_alt_b(bool shift)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Alt, true);
    if (shift) io.AddKeyEvent(ImGuiMod_Shift, true);
    io.AddKeyEvent(ImGuiKey_B, true);
    bw_frame();
    io.AddKeyEvent(ImGuiKey_B, false);
    if (shift) io.AddKeyEvent(ImGuiMod_Shift, false);
    io.AddKeyEvent(ImGuiMod_Alt, false);
    bw_frame();
}

/**
 * @brief Alt+B v okně Breakpoints okno zavře a globální zkratka ho neotevře znovu; Alt+Shift+B přepne Bookmarks (11a).
 *
 * Okno má vlastní Alt+B (zavření). Globální zkratky v rámu okna
 * (ui_window_end()) ho nesmí vykonat podruhé, jinak by okno zavřené vlastní
 * zkratkou hned znovu otevřely. Alt+Shift+B je globální zkratka okna
 * Bookmarks; okno Breakpoints ho za své nepovažuje.
 */
static void test_alt_b_in_window(void)
{
    ImGuiContext *ctx = bw_context_create();
    g_gui->showBreakpointsWindow = true;
    for (int i = 0; i < 3; i++) bw_frame();
    bw_focus_window();
    bw_alt_b(false);
    bw_frame();
    TEST_ASSERT_FALSE_MESSAGE(g_gui->showBreakpointsWindow, "Alt+B in the Breakpoints window closes it and the global shortcut must not reopen it");
    TEST_ASSERT_FALSE(g_gui->showBookmarksWindow);

    g_gui->showBreakpointsWindow = true;
    for (int i = 0; i < 2; i++) bw_frame();
    bw_focus_window();
    bw_alt_b(true);
    bw_frame();
    TEST_ASSERT_TRUE_MESSAGE(g_gui->showBreakpointsWindow, "Alt+Shift+B is the Bookmarks shortcut, it must not close Breakpoints");
    TEST_ASSERT_TRUE_MESSAGE(g_gui->showBookmarksWindow, "Alt+Shift+B with the focus in Breakpoints toggles Bookmarks");
    bw_context_destroy(ctx);
}

/**
 * @brief Tlačítko New... otevře editor nového breakpointu a Enter (OK) ho založí.
 */
static void test_new_button_opens_editor_and_ok_creates(void)
{
    ImGuiContext *ctx = bw_context_create();
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    g_gui->showBreakpointsWindow = true;
    for (int i = 0; i < 3; i++) bw_frame();
    TEST_ASSERT_FALSE(ep->visible);

    bw_click_mark("bpt.new");
    TEST_ASSERT_TRUE_MESSAGE(ep->visible, "New... must open the editor");
    TEST_ASSERT_EQUAL_INT(-1, ep->edit_id);
    TEST_ASSERT_EQUAL_INT(BPT_ITEM_EVENT, ep->type);
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    for (int i = 0; i < 3; i++) bw_frame();

    /* editor má po otevření fokus: Enter = OK */
    bw_key(ImGuiKey_Enter);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_bp_writes, "Enter in the editor must create the breakpoint");
    TEST_ASSERT_EQUAL_INT(BPT_TYPE_PC_EXEC, s_last_param.type);
    TEST_ASSERT_FALSE_MESSAGE(ep->visible, "the editor must close after OK");
    bw_context_destroy(ctx);
}

/**
 * @brief Dvojklik na řádek tabulky breakpointů otevře editor tohoto breakpointu.
 */
static void test_double_click_row_opens_editor(void)
{
    ImGuiContext *ctx = bw_context_create();
    ImGuiIO &io = ImGui::GetIO();
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    const int id = breakpoints_add_auto(0x1234, NULL, -1);
    TEST_ASSERT_TRUE(id >= 0);
    g_bpt_ui.active_tab = 1; /* pohled EXEC: tabulka */
    g_gui->showBreakpointsWindow = true;
    for (int i = 0; i < 3; i++) bw_frame();
    const ImVec4 r = ui_test_rect("bpt.row");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "the table must draw the breakpoint row");

    /* jeden klik jen vybere */
    bw_click_mark("bpt.row");
    TEST_ASSERT_FALSE_MESSAGE(ep->visible, "a single click must only select the row");
    TEST_ASSERT_EQUAL_INT(id, g_bpt_ui.selected_id);

    /* pauza delší než doba dvojkliku, pak dva kliky po sobě */
    io.DeltaTime = 1.0f;
    bw_frame();
    io.DeltaTime = 1.0f / 60.0f;
    bw_click_mark("bpt.row");
    bw_click_mark("bpt.row");
    TEST_ASSERT_TRUE_MESSAGE(ep->visible, "a double click must open the editor");
    TEST_ASSERT_EQUAL_INT(id, ep->edit_id);
    bw_context_destroy(ctx);
}

/**
 * @brief Klávesa Delete: skupina s obsahem se maže až po potvrzení dotazu, breakpoint hned.
 */
static void test_delete_key_asks_for_group_with_content(void)
{
    ImGuiContext *ctx = bw_context_create();
    const int gid = breakpoints_group_add("Loader", -1);
    TEST_ASSERT_TRUE(gid >= 0);
    const int id = breakpoints_add_auto(0x2000, NULL, gid);
    TEST_ASSERT_TRUE(id >= 0);
    g_bpt_ui.active_tab = BPT_ACTIVE_TAB_GROUPS;
    g_gui->showBreakpointsWindow = true;
    for (int i = 0; i < 3; i++) bw_frame();

    /* klik na řádek skupiny ji vybere a dá oknu fokus */
    bw_click_mark("bpt.row");
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    bw_frame();
    TEST_ASSERT_EQUAL_INT(gid, g_bpt_ui.selected_id);
    TEST_ASSERT_EQUAL_INT(BPT_ITEM_GROUP, g_bpt_ui.selected_type);

    bw_key(ImGuiKey_Delete);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_grp_removes, "a group with content must not be deleted without asking");
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Delete on a group with content must ask");
    bw_key(ImGuiKey_Escape);
    bw_frame();
    TEST_ASSERT_EQUAL_INT(0, s_grp_removes);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    TEST_ASSERT_TRUE_MESSAGE(g_gui->showBreakpointsWindow, "Esc in the confirmation must close only the confirmation, not the Breakpoints window");

    bw_key(ImGuiKey_Delete);
    bw_frame();
    bw_frame();
    bw_click_mark("ui.modal_ok");
    bw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_grp_removes, "the red button of the confirmation must delete the group");

    /* breakpoint se klávesou Delete maže bez dotazu */
    g_bpt_ui.active_tab = 1;
    for (int i = 0; i < 3; i++) bw_frame();
    bw_click_mark("bpt.row");
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    bw_frame();
    TEST_ASSERT_EQUAL_INT(id, g_bpt_ui.selected_id);
    bw_key(ImGuiKey_Delete);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_bp_removes, "Delete on a breakpoint row must delete it at once");
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    bw_context_destroy(ctx);
}

/**
 * @brief Otevře editor existujícího breakpointu se změnou a klávesou Esc vyvolá dotaz "Discard and close?".
 * @return ID breakpointu v editoru.
 * @pre Kontext z bw_context_create() je aktuální.
 */
static int bw_editor_with_close_question(void)
{
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    const int id = breakpoints_add_auto(0x1234, NULL, -1);
    TEST_ASSERT_TRUE(id >= 0);
    g_gui->showBreakpointsWindow = false;
    bpt_edit_panel_open(BPT_ITEM_EVENT, id);
    for (int i = 0; i < 3; i++) bw_frame();
    TEST_ASSERT_TRUE(ep->visible);
    TEST_ASSERT_EQUAL_INT(id, ep->edit_id);
    ep->wc_addr = 0x1235;
    ep->dirty = true;
    bw_frame();
    /* editor má fokus a žádný prvek není aktivní: Esc = Cancel, při změnách dotaz */
    bw_key(ImGuiKey_Escape);
    bw_frame();
    TEST_ASSERT_TRUE_MESSAGE(ep->show_close_confirm, "Esc in the editor with changes must ask");
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel), "the question must be open");
    TEST_ASSERT_TRUE(ep->visible);
    return id;
}

/**
 * @brief Enter v dotazu "Discard and close?" nic nezahodí ani neuloží (OK editoru pod dotazem ho nedostane), červené tlačítko editor zavře.
 */
static void test_editor_close_question_enter_ignored(void)
{
    ImGuiContext *ctx = bw_context_create();
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    const int id = bw_editor_with_close_question();
    bw_key(ImGuiKey_Enter);
    bw_frame();
    TEST_ASSERT_TRUE_MESSAGE(ep->visible, "Enter in \"Discard and close?\" must not discard the changes");
    TEST_ASSERT_TRUE(ep->show_close_confirm);
    TEST_ASSERT_EQUAL_INT(0, s_bp_writes);
    bw_click_mark("ui.modal_ok");
    bw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_bp_writes, "\"Discard and close?\" must not save the editor (OK of the editor below)");
    TEST_ASSERT_FALSE_MESSAGE(ep->visible, "the red button must close the editor");
    TEST_ASSERT_FALSE(ep->dirty);
    const st_BPT *bpt = breakpoints_find_by_id(id);
    TEST_ASSERT_NOT_NULL(bpt);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1234, bpt->addr, "the breakpoint must keep its address");
    bw_context_destroy(ctx);
}

/**
 * @brief Esc v dotazu "Discard and close?" zavře jen dotaz; editor zůstane otevřený se změnami.
 */
static void test_editor_close_question_esc_keeps_editor(void)
{
    ImGuiContext *ctx = bw_context_create();
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    (void)bw_editor_with_close_question();
    bw_key(ImGuiKey_Escape);
    bw_frame();
    TEST_ASSERT_FALSE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel), "Esc must close the question");
    TEST_ASSERT_TRUE_MESSAGE(ep->visible, "Esc in the question must not close the editor (Esc of the editor below)");
    TEST_ASSERT_TRUE(ep->dirty);
    TEST_ASSERT_FALSE_MESSAGE(ep->show_close_confirm, "Esc that closed the question must not ask again in the same frame");
    TEST_ASSERT_EQUAL_HEX16(0x1235, ep->wc_addr);
    TEST_ASSERT_EQUAL_INT(0, s_bp_writes);
    for (int i = 0; i < 3; i++) bw_frame();
    TEST_ASSERT_FALSE(ep->show_close_confirm);
    TEST_ASSERT_TRUE(ep->visible);
    bw_context_destroy(ctx);
}

/**
 * @brief Přeškrtnutí breakpointu ve vypnuté skupině vede středem písmen jména, ne u jejich spodní hrany.
 *
 * Střed písmen se měří z kreslených znaků jména (čtveřice vrcholů barvy
 * textu s texturou písma) uvnitř obdélníku přeškrtnutého řádku.
 */
static void test_disabled_group_strike_through_text(void)
{
    ImGuiContext *ctx = bw_context_create();
    const int gid = breakpoints_group_add("Sound", -1);
    TEST_ASSERT_TRUE(gid >= 0);
    const int id = breakpoints_add_auto(0x2000, NULL, gid);
    TEST_ASSERT_TRUE(id >= 0);
    TEST_ASSERT_TRUE(breakpoints_set_auto_name(id, false));
    TEST_ASSERT_TRUE(breakpoints_set_name(id, "HXHX"));
    st_BPT *bpt = breakpoints_find_by_id(id);
    TEST_ASSERT_NOT_NULL(bpt);
    TEST_ASSERT_TRUE(breakpoints_group_set_enabled(gid, false));
    g_bpt_ui.active_tab = 0; /* All: strom */
    g_gui->showBreakpointsWindow = true;
    g_bpt_ui.request_expand_all = true;
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    for (int i = 0; i < 4; i++) bw_frame();

    float line_y = -1.0f, row[4];
    TEST_ASSERT_TRUE_MESSAGE(bpt_window_test_last_strike(&line_y, row), "a breakpoint in a disabled group must be struck through");
    ImGuiWindow *w = ImGui::FindWindowByName("###Breakpoints##bpt_main##Breakpoints##bpt_main");
    TEST_ASSERT_NOT_NULL_MESSAGE(w, "the Breakpoints window must exist");
    /* text řádku je ve vnořeném okně stromu: projít seznamy kreslení okna a jeho dětí */
    const ImU32 fg = (ImU32)UI_COL_TEXT;
    float gmin = FLT_MAX, gmax = -FLT_MAX;
    ImVector<ImGuiWindow *> wins;
    wins.push_back(w);
    for (int wi = 0; wi < wins.Size; wi++) {
        for (ImGuiWindow *c : wins[wi]->DC.ChildWindows) wins.push_back(c);
        const ImVector<ImDrawVert> &vb = wins[wi]->DrawList->VtxBuffer;
        for (int i = 0; i + 3 < vb.Size; i++) {
            const bool quad = vb[i].col == fg && vb[i + 1].col == fg && vb[i + 2].col == fg && vb[i + 3].col == fg && vb[i].pos.y == vb[i + 1].pos.y &&
                              vb[i + 2].pos.y == vb[i + 3].pos.y && vb[i].pos.x == vb[i + 3].pos.x && vb[i + 1].pos.x == vb[i + 2].pos.x &&
                              (vb[i].uv.x != vb[i + 2].uv.x || vb[i].uv.y != vb[i + 2].uv.y);
            if (!quad) continue;
            const float cy = (vb[i].pos.y + vb[i + 2].pos.y) * 0.5f;
            if (cy < row[1] || cy > row[3]) continue;
            gmin = ImMin(gmin, vb[i].pos.y);
            gmax = ImMax(gmax, vb[i + 2].pos.y);
            i += 3;
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(gmin < gmax, "the name of the struck row must be drawn");
    char msg[160];
    snprintf(msg, sizeof(msg), "the strike line (y %.1f) must run through the middle of the letters (y %.1f..%.1f)", line_y, gmin, gmax);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.5f, (gmin + gmax) * 0.5f, line_y, msg);
    bw_context_destroy(ctx);
}

/** @brief Vstupní bod testů. */
int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_new_button_opens_editor_and_ok_creates);
    RUN_TEST(test_double_click_row_opens_editor);
    RUN_TEST(test_delete_key_asks_for_group_with_content);
    RUN_TEST(test_editor_renders_without_breakpoints_window);
    RUN_TEST(test_editor_survives_closing_breakpoints_window);
    RUN_TEST(test_request_pc_exec_range_end);
    RUN_TEST(test_validate_names_first_invalid_field);
    RUN_TEST(test_auto_name_matches_core);
    RUN_TEST(test_close_and_dirty_after_apply);
    RUN_TEST(test_editor_stays_open_when_command_fails);
    RUN_TEST(test_open_while_dirty_keeps_work);
    RUN_TEST(test_editor_close_question_enter_ignored);
    RUN_TEST(test_editor_close_question_esc_keeps_editor);
    RUN_TEST(test_disabled_group_strike_through_text);
    RUN_TEST(test_alt_b_in_window);
    const int result = UNITY_END();
    mztest_teardown();
    return result;
}
