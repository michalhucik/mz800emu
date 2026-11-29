/**
 * @file   test_d8a_windows.cpp
 * @brief  Testy oken Variables, Watch, Symbols a Bookmarks (src/ui-imgui/debugger) bez okna systému.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui; polohy prvků se berou ze
 * značek ui_test_mark(), které okna kladou za své prvky. Jádra proměnných,
 * hlídek, symbolů a záložek jsou skutečná; souborové dialogy jsou skutečné
 * (ImGuiFileDialog), stubuje se jen jejich příprava a skok do disassembleru.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "libs/igfd/ImGuiFileDialog.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

extern "C" {
#include "emulator/debugger/bookmarks/bookmarks.h"
#include "emulator/debugger/bp_vars.h"
#include "emulator/debugger/symbols/sym_db.h"
#include "emulator/debugger/watch.h"
#include "emulator/debugger/watch_cache.h"
}
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/bookmarks/bm_window.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/symbols/sym_window.h"
#include "ui-imgui/debugger/vars/vars_window.h"
#include "ui-imgui/debugger/watch/watch_window.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/** @brief Stub přípravy souborového dialogu (skutečná je v ui-imgui/filechooser). */
void imgui_filechooser_prepare_config(baseui_fchooser_category_t cat, IGFD::FileDialogConfig &config)
{
    (void)cat;
    (void)config;
}

/**
 * @brief Stub skoku do disassembleru z okna Bookmarks (skutečný je v debugger/sections).
 * @param slot_idx Nepoužito.
 * @param addr     Nepoužito.
 */
void dbg_disasm_show_in_slot(int slot_idx, uint16_t addr)
{
    (void)slot_idx;
    (void)addr;
}

/* ================================================================
 * Kontext ImGui a snímky
 * ================================================================ */

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @return Vytvořený kontext (je aktuální); ruší ho dw_context_destroy().
 */
static ImGuiContext *dw_context_create(void)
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
 * @brief Zruší kontext z dw_context_create() a zavře souborový dialog, který zůstal otevřený.
 * @param ctx Kontext.
 */
static void dw_context_destroy(ImGuiContext *ctx)
{
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Jeden snímek: všechna čtyři okna tak, jak je volá hlavní smyčka oken (kreslí se jen otevřená). */
static void dw_frame(void)
{
    ImGui::NewFrame();
    vars_window_render(&g_gui->showVarsWindow);
    watch_window_render(&g_gui->showWatchWindow);
    sym_window_render(&g_gui->showSymbolsWindow);
    bm_window_render(&g_gui->showBookmarksWindow);
    ImGui::EndFrame();
}

/**
 * @brief Několik snímků za sebou.
 * @param n Počet snímků.
 */
static void dw_frames(int n)
{
    for (int i = 0; i < n; i++) dw_frame();
}

/**
 * @brief Klikne levým tlačítkem do středu obdélníku značky ui_test_mark() (čtyři snímky).
 * @param mark Jméno značky.
 */
static void dw_click_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    dw_frame();
    io.AddMouseButtonEvent(0, true);
    dw_frame();
    io.AddMouseButtonEvent(0, false);
    dw_frame();
    dw_frame();
}

/** @brief Odsune myš mimo okna (bubliny a podklady pod myší zmizí). */
static void dw_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    dw_frame();
}

/**
 * @brief Najde okno ImGui podle konce jména (část za "##" nebo "###").
 * @param suffix Konec jména okna (např. "##" a klíč souborového dialogu).
 * @return Okno aktivní v posledním snímku, nebo NULL.
 */
static ImGuiWindow *dw_window_by_suffix(const char *suffix)
{
    ImGuiContext &g = *GImGui;
    const size_t sl = strlen(suffix);
    for (ImGuiWindow *w : g.Windows) {
        const size_t nl = strlen(w->Name);
        if (nl >= sl && strcmp(w->Name + nl - sl, suffix) == 0 && w->WasActive) return w;
    }
    return NULL;
}

/**
 * @brief Kreslila se v posledním snímku nějaká tabulka ImGui?
 * @return true = ano (v testu s jedním otevřeným oknem = tabulka toho okna).
 */
static bool dw_table_drawn(void)
{
    ImGuiContext &g = *GImGui;
    for (int i = 0; i < g.Tables.GetMapSize(); i++) {
        const ImGuiTable *t = g.Tables.TryGetMapData(i);
        if (t && t->LastFrameActive >= g.FrameCount - 1) return true;
    }
    return false;
}

/** @brief Příprava před testem (rozhraní Unity): prázdná jádra, zavřená okna, měřítko 1,0. */
void setUp(void)
{
    memset(&s_gui, 0, sizeof(s_gui));
    watch_init();
    watch_clear_storage();
    watch_cache_init();
    bp_vars_init();
    bp_vars_clear_storage();
    sym_db_init();
    sym_db_clear();
    bookmarks_init();
    bookmarks_clear();
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) dw_context_destroy(ImGui::GetCurrentContext());
}

/* ================================================================
 * V1: tlačítko Add okna Watch
 * ================================================================ */

/**
 * @brief Klik na Add v liště okna Watch otevře okénko přidání, které přežije pozdní fokus okna.
 *
 * Ve skutečném okně s více okny systému (multi-viewport) přijde zpráva
 * systému o tom, že okno Watch dostalo fokus, až po kliknutí: první klik do
 * okna, které nemělo fokus systému, otevře okénko (tlačítko reaguje na
 * puštění) a teprve v dalším snímku ImGui podle fokusu systému zavolá
 * FocusWindow(okno Watch). FocusWindow() zavírá popupy nad oknem
 * (ClosePopupsOverWindow()), takže obyčejné okénko zmizelo dřív, než ho
 * bylo vidět. Test tento krok ImGui napodobí přímým voláním se stejnými
 * příznaky, s jakými ho volá UpdateViewportsNewFrame().
 */
static void test_watch_add_button_opens_popup(void)
{
    ImGuiContext *ctx = dw_context_create();
    TEST_ASSERT_TRUE(watch_add("lives", 0x1200, -1) >= 0);
    TEST_ASSERT_TRUE(watch_add("score", 0x1202, -1) >= 0);
    g_gui->showWatchWindow = true;
    dw_frames(3);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));

    dw_click_mark("watch.add");
    dw_mouse_away();
    dw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Add must open the add popup");

    /* fokus systému dorazí pozdě: ImGui zaostří okno Watch (UpdateViewportsNewFrame()) */
    ImGuiWindow *watch = ImGui::FindWindowByName("###watch_panel");
    TEST_ASSERT_NOT_NULL(watch);
    ImGui::NewFrame();
    ImGui::FocusWindow(watch, ImGuiFocusRequestFlags_UnlessBelowModal | ImGuiFocusRequestFlags_RestoreFocusedChild);
    watch_window_render(&g_gui->showWatchWindow);
    ImGui::EndFrame();
    dw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId),
                             "a late platform focus of the Watch window must not close the add popup");
    ImGuiWindow *popup = GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack[0].Window : NULL;
    TEST_ASSERT_NOT_NULL_MESSAGE(popup, "the add popup must be drawn");
    TEST_ASSERT_TRUE_MESSAGE(popup->WasActive, "the add popup must be drawn");

    /* fokus je v poli adresy: napsat adresu a Enter */
    ImGuiIO &io = ImGui::GetIO();
    io.AddInputCharactersUTF8("1300");
    dw_frame();
    io.AddKeyEvent(ImGuiKey_Enter, true);
    dw_frame();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    dw_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(3, (unsigned)watch_count(), "Enter in the address field must add the row");
    TEST_ASSERT_FALSE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "the popup must close after adding");

    /* Esc okénko zavře bez přidání a okno Watch nechá otevřené */
    dw_click_mark("watch.add");
    dw_mouse_away();
    dw_frames(2);
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    io.AddKeyEvent(ImGuiKey_Escape, true);
    dw_frame();
    io.AddKeyEvent(ImGuiKey_Escape, false);
    dw_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Esc must close the add popup");
    TEST_ASSERT_EQUAL_UINT(3, (unsigned)watch_count());
    TEST_ASSERT_TRUE_MESSAGE(g_gui->showWatchWindow, "Esc in the add popup must not close the Watch window");
    dw_context_destroy(ctx);
}

/**
 * @brief Přidá řádek okénkem přidání ve Watch: Add, text do pole Address, Enter.
 * @param text Zapsaný text adresy.
 * @return true = řádek přibyl (okénko se zavřelo).
 * @pre Okno Watch je otevřené, žádný popup.
 */
static bool dw_watch_add_typed(const char *text)
{
    const size_t before = watch_count();
    dw_click_mark("watch.add");
    dw_mouse_away();
    dw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Add must open the add popup");
    ImGuiIO &io = ImGui::GetIO();
    io.AddInputCharactersUTF8(text);
    dw_frame();
    io.AddKeyEvent(ImGuiKey_Enter, true);
    dw_frame();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    dw_frames(2);
    if (watch_count() == before + 1) return true;
    /* nepřijatá adresa nechá okénko otevřené: zavřít Esc */
    io.AddKeyEvent(ImGuiKey_Escape, true);
    dw_frame();
    io.AddKeyEvent(ImGuiKey_Escape, false);
    dw_frames(2);
    return false;
}

/**
 * @brief Pole Address okénka přidání čte číslo bez předpony šestnáctkově (jako rychlé přidání v Breakpoints).
 *
 * Dřív "1300" znamenalo desítkově 1300 = 0x0514. Zápisy s 0x, příponou h,
 * $ a # a jména symbolů platí dál; jméno, které je zároveň hex číslem,
 * znamená symbol, když existuje.
 */
static void test_watch_add_address_is_hex(void)
{
    ImGuiContext *ctx = dw_context_create();
    TEST_ASSERT_TRUE(sym_db_add_user_label(0x4321, "beef", NULL) >= 0);
    TEST_ASSERT_TRUE(sym_db_add_user_label(0x2468, "main_loop", NULL) >= 0);
    g_gui->showWatchWindow = true;
    dw_frames(3);
    static const struct {
        const char *text;
        unsigned addr;
    } k_cases[] = {
        {"1300", 0x1300}, {"0x1301", 0x1301}, {"1302h", 0x1302}, {"0C080h", 0xC080}, {"$1303", 0x1303},
        {"#1304", 0x1304}, {"c0a0", 0xC0A0},  {"FFFF", 0xFFFF},  {"beef", 0x4321},   {"main_loop", 0x2468},
    };
    for (size_t i = 0; i < sizeof(k_cases) / sizeof(k_cases[0]); i++) {
        char msg[96];
        snprintf(msg, sizeof(msg), "address text '%s'", k_cases[i].text);
        TEST_ASSERT_TRUE_MESSAGE(dw_watch_add_typed(k_cases[i].text), msg);
        const st_WATCH_ROW *row = watch_get(watch_count() - 1);
        TEST_ASSERT_NOT_NULL(row);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(k_cases[i].addr, row->addr, msg);
    }
    /* mimo rozsah a nesmysl se nepřidají */
    TEST_ASSERT_FALSE_MESSAGE(dw_watch_add_typed("12345"), "0x12345 is out of range");
    TEST_ASSERT_FALSE_MESSAGE(dw_watch_add_typed("no_such_symbol"), "an unknown symbol must not be added");
    dw_context_destroy(ctx);
}

/* ================================================================
 * V2: velikost souborových dialogů
 * ================================================================ */

/**
 * @brief Otevře souborový dialog s daným klíčem a ověří, že okno dialogu má použitelnou velikost.
 *
 * Dialog se otevírá přímo (OpenDialog()), jako ho otevře položka nabídky
 * File; kreslí ho okno, které ho otevřelo, ve svých souborových dialozích.
 * Všechny dialogy se zkoušejí v jednom kontextu ImGui: ImGuiFileDialog je
 * jedináček, který si mezi snímky drží údaje z kontextu (číslo snímku,
 * okna), a nový kontext pro každý dialog vedl k nahodilému pádu testu.
 *
 * @param key     Klíč dialogu.
 * @param p_shown Příznak otevření okna, které dialog kreslí.
 * @pre Kontext z dw_context_create() je aktuální, všechna okna zavřená.
 */
static void dw_check_file_dialog(const char *key, bool *p_shown)
{
    *p_shown = true;
    dw_frames(3);
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.flags = ImGuiFileDialogFlags_Modal;
    ImGuiFileDialog::Instance()->OpenDialog(key, "Load...", ".*", config);
    dw_frames(4);
    char suffix[96];
    snprintf(suffix, sizeof(suffix), "##%s", key);
    ImGuiWindow *w = dw_window_by_suffix(suffix);
    TEST_ASSERT_NOT_NULL_MESSAGE(w, key);
    char msg[160];
    snprintf(msg, sizeof(msg), "%s: the file dialog must not open tiny (%.0f x %.0f)", key, w->Size.x, w->Size.y);
    TEST_ASSERT_TRUE_MESSAGE(w->Size.x >= 400.0f && w->Size.y >= 250.0f, msg);
    ImGuiFileDialog::Instance()->Close();
    *p_shown = false;
    dw_frames(2);
}

/** @brief Dialogy Load..., Merge... a Save... oken Variables, Watch, Symbols a Bookmarks se otevřou v použitelné velikosti. */
static void test_file_dialogs_open_with_size(void)
{
    ImGuiContext *ctx = dw_context_create();
    dw_check_file_dialog("VarsLoadDialog", &g_gui->showVarsWindow);
    dw_check_file_dialog("VarsMergeDialog", &g_gui->showVarsWindow);
    dw_check_file_dialog("VarsSaveDialog", &g_gui->showVarsWindow);
    dw_check_file_dialog("WatchLoadDialog", &g_gui->showWatchWindow);
    dw_check_file_dialog("WatchSaveDialog", &g_gui->showWatchWindow);
    dw_check_file_dialog("SymLoadDialog", &g_gui->showSymbolsWindow);
    dw_check_file_dialog("SymSaveDialog", &g_gui->showSymbolsWindow);
    dw_check_file_dialog("SymDefaultLblDialog", &g_gui->showSymbolsWindow);
    dw_check_file_dialog("BookmarksLoadDialog", &g_gui->showBookmarksWindow);
    dw_check_file_dialog("BookmarksMergeDialog", &g_gui->showBookmarksWindow);
    dw_check_file_dialog("BookmarksSaveDialog", &g_gui->showBookmarksWindow);
    dw_context_destroy(ctx);
}

/* ================================================================
 * Variables: okénko Set...
 * ================================================================ */

/**
 * @brief Okénko "Set..." okna Variables leží celé uvnitř okna (otevírá se pod tlačítkem, ne u kurzoru).
 */
static void test_vars_set_popup_inside_window(void)
{
    ImGuiContext *ctx = dw_context_create();
    bp_var_set("lives", 3);
    bp_var_set("score", 0);
    g_gui->showVarsWindow = true;
    dw_frames(3);
    dw_click_mark("vars.row0_check");
    dw_click_mark("vars.set");
    dw_mouse_away();
    dw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Set... must open its popup");
    ImGuiWindow *popup = GImGui->OpenPopupStack[0].Window;
    ImGuiWindow *vars = ImGui::FindWindowByName("###bpt_vars_panel");
    TEST_ASSERT_NOT_NULL(popup);
    TEST_ASSERT_NOT_NULL(vars);
    char msg[160];
    snprintf(msg, sizeof(msg), "the Set... popup (x %.0f..%.0f) must lie inside the Variables window (x %.0f..%.0f)", popup->Pos.x,
             popup->Pos.x + popup->Size.x, vars->Pos.x, vars->Pos.x + vars->Size.x);
    TEST_ASSERT_TRUE_MESSAGE(popup->Pos.x >= vars->Pos.x - 0.5f && popup->Pos.x + popup->Size.x <= vars->Pos.x + vars->Size.x + 0.5f, msg);
    const ImVec4 btn = ui_test_rect("vars.set");
    TEST_ASSERT_TRUE_MESSAGE(popup->Pos.y >= btn.w - 0.5f, "the Set... popup must open below its button");
    dw_context_destroy(ctx);
}

/* ================================================================
 * Symbols: zdroj bez symbolů
 * ================================================================ */

/**
 * @brief Zdroj bez symbolů (MAP) ukáže vlastní prázdný stav, ne "No rows match the filter."; Show All vrátí všechny zdroje.
 */
static void test_sym_empty_source_state(void)
{
    ImGuiContext *ctx = dw_context_create();
    TEST_ASSERT_TRUE(sym_db_add_user_label(0x4000, "smoke_start", NULL) >= 0);
    TEST_ASSERT_TRUE(sym_db_add_user_label(0x4010, "smoke_loop", NULL) >= 0);
    g_gui->showSymbolsWindow = true;
    dw_frames(3);
    TEST_ASSERT_TRUE_MESSAGE(dw_table_drawn(), "with symbols the table must be drawn");

    /* levý seznam: All, LBL, MAP, NOI, SYM; MAP nemá žádný symbol */
    dw_click_mark("ui.group2");
    dw_mouse_away();
    dw_frames(2);
    TEST_ASSERT_FALSE(dw_table_drawn());
    const char *title = ui_table_tool_test_empty_title();
    TEST_ASSERT_NOT_NULL(title);
    TEST_ASSERT_TRUE_MESSAGE(strcmp(title, "No rows match the filter.") != 0,
                             "an empty source with an empty filter must not claim that the filter hides rows");
    TEST_ASSERT_EQUAL_STRING("No symbols from this source.", title);

    /* tlačítko prázdného stavu vrátí všechny zdroje: tabulka je zpět */
    dw_click_mark("sym.empty_action");
    dw_mouse_away();
    dw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(dw_table_drawn(), "Show All must bring the table back");
    dw_context_destroy(ctx);
}

/** @brief Vstupní bod testů. */
int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_watch_add_button_opens_popup);
    RUN_TEST(test_watch_add_address_is_hex);
    RUN_TEST(test_file_dialogs_open_with_size);
    RUN_TEST(test_vars_set_popup_inside_window);
    RUN_TEST(test_sym_empty_source_state);
    const int result = UNITY_END();
    mztest_teardown();
    return result;
}
