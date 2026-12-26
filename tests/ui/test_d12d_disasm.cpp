/**
 * @file   test_d12d_disasm.cpp
 * @brief  Testy výpisu Disassembly (DisassembledView) a oken Disassembly #2 až #5 bez okna systému (krok 12d).
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui. Výpis je skutečný
 * (dbg_disassembled.cpp nad skutečným jádrem: paměť, historie, breakpointy,
 * symboly), okna #2 až #5 také (dbg_extra_disasm.cpp), krokování kláves
 * F4, F5, F7, F8 obstarává skutečná lišta ikon (dbg_iconbar.cpp). Příkazy
 * dbgapi (dbg_ui_*()), Inline Assembler, Focus To, editor breakpointu a data
 * pokrytí kódu nahrazují stuby, které počítají volání. Hostitel hlavního
 * výpisu umí okno Debugger napodobit i s lištou ikon a se zástupným modálem
 * Inline Assembleru (navigace klávesnicí po zavření popupů, S10 Z1).
 *
 * Proměnná prostředí MZ_D12D_TEST_LANG (registrace ui-d12d-disasm-de) spustí
 * jen test šířky hlavičky v daném jazyce.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
#include "emulator/emulator.h"
}

#include "i18n.h"
#include "i18n_textdomain.h"
#include "debugger/debugger.h"
#include "debugger/breakpoints.h"
#include "mzarch/mzarch.h"
#include "libs/cpu-z80/z80.h"
#include "ui-imgui/bootstrap/images.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/debugger_window.h"
#include "ui-imgui/debugger/iconbar/dbg_iconbar.h"
#include "ui-imgui/debugger/breakpoints/bpt_state.h"
#include "ui-imgui/debugger/breakpoints/bpt_edit_panel.h"
#include "ui-imgui/debugger/sections/dbg_coverage.h"
#include "ui-imgui/debugger/sections/dbg_coverage_data.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/sections/dbg_extra_disasm.h"
#include "ui-imgui/debugger/sections/dbg_focus_to.h"
#include "ui-imgui/debugger/sections/dbg_inline_asm.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_window.h"

#ifndef MZTEST_LOCALE_DIR
#define MZTEST_LOCALE_DIR ""
#endif

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/** @brief Poměr velikosti písma výpisu k písmu okna (rozhodnutí 6: 14 / 16 při měřítku 1,0). */
#define DD_LIST_RATIO 0.875f

/** @brief Jméno okna Disassembly #2 a #3 pro ImGui (titulek + stabilní ID). */
#define DD_WIN2 "Disassembly #2###disasm_extra_2"
#define DD_WIN3 "Disassembly #3###disasm_extra_3"

/* ================================================================
 * Stuby příkazů dbgapi a ostatních oken
 * ================================================================ */

/** @brief Počty volání stubů řízení emulace. */
static int s_step_into_calls = 0, s_step_over_calls = 0, s_run_calls = 0, s_pause_calls = 0, s_run_to_calls = 0;
/** @brief Cíl posledního Run to Cursor. */
static uint16_t s_run_to_addr = 0;
/** @brief Kolikrát napodobené globální zkratky spustily Alt+P. */
static int s_global_alt_p = 0;
/** @brief Počet otevření Inline Assembleru. */
static int s_iasm_calls = 0;

extern "C" bool dbg_ui_step_into(void) { s_step_into_calls++; return true; }
extern "C" bool dbg_ui_step_over(void) { s_step_over_calls++; return true; }
/* Krok zpět (lišta Debuggeru): v tomto testu bez přehrávání, tlačítko zakázané. */
extern "C" bool dbg_ui_step_back(void) { return true; }
extern "C" bool dbg_ui_step_back_available(const char **why)
{
    if (why) *why = "disabled: works while a replay plays";
    return false;
}
/* Zpětné krokování po úsecích a dopředný Step Out (klávesy F6 a Shift+F8/F6/F4). */
extern "C" bool dbg_ui_step_back_mode(int mode, uint16_t addr) { (void)mode; (void)addr; return true; }
extern "C" bool dbg_ui_step_back_goto(uint64_t step) { (void)step; return true; }
extern "C" int dbg_ui_step_out(void) { return 0; }
extern "C" void snapshot_notification_show(const char *message, bool is_error) { (void)message; (void)is_error; }
extern "C" bool dbg_ui_run(void) { s_run_calls++; return true; }
extern "C" bool dbg_ui_pause(void) { s_pause_calls++; return true; }
extern "C" bool dbg_ui_run_to(uint16_t addr) { s_run_to_addr = addr; s_run_to_calls++; return true; }
extern "C" bool dbg_ui_set_reg(uint8_t reg_id, uint16_t value) { (void)reg_id; (void)value; return true; }
extern "C" bool dbg_ui_bp_add(uint16_t addr, int *out_id) { (void)addr; if (out_id) *out_id = -1; return true; }
extern "C" bool dbg_ui_bp_remove(int id) { (void)id; return true; }
extern "C" bool dbg_ui_bp_set_enabled(int id, bool enabled) { (void)id; (void)enabled; return true; }

/** @brief Obrázky ikon test nemá: lišta ikon kreslí textová tlačítka. */
extern "C" ui_glimage_t *imgui_images_get_image_by_name(const char *name) { (void)name; return NULL; }

/** @brief true = stub dbg_iasm_open() otevře zástupný modál Inline Assembleru (dd_frame(), S10 Z1). */
static bool s_iasm_stand_in = false;
/** @brief Zástupný modál se má v příštím snímku otevřít (jako s_iasm.open v dbg_inline_asm.cpp). */
static bool s_iasm_stand_in_request = false;

void dbg_iasm_open(uint16_t addr, const char *mnemonic, char first_char, IasmOpenMode mode)
{
    (void)addr;
    (void)mnemonic;
    (void)first_char;
    (void)mode;
    s_iasm_calls++;
    if (s_iasm_stand_in) s_iasm_stand_in_request = true;
}
void dbg_focus_to_open(struct DisassembledView *target) { (void)target; }
void dbg_focus_to_invalidate_target_if_matches(const struct DisassembledView *view) { (void)view; }

/** @brief Stav UI oken breakpointů (jinak bpt_state.cpp). */
BptUIState g_bpt_ui;
extern "C" void bpt_edit_panel_open(BptItemType type, int id) { (void)type; (void)id; }

extern "C" void dbg_coverage_render_tooltip(uint16_t pc) { (void)pc; }
extern "C" uint32_t dbg_coverage_state_color(unsigned state) { (void)state; return 0xFFFFFFFFu; }
extern "C" void dbg_cov_data_poll(bool need_units) { (void)need_units; }
extern "C" bool dbg_cov_data_valid(void) { return false; }
extern "C" const st_COVERAGE_STATUS *dbg_cov_data_status(void) { return NULL; }
extern "C" unsigned dbg_cov_data_pc_state(uint16_t pc) { (void)pc; return 0; }

extern "C" void debugger_window_request_disasm_focus(uint16_t addr) { (void)addr; }
extern "C" void debugger_window_request_focus(void) {}

void imgui_filechooser_prepare_config(baseui_fchooser_category_t category, IGFD::FileDialogConfig &config)
{
    (void)category;
    (void)config;
}

/* ================================================================
 * Kontext ImGui, snímky, myš a klávesy
 * ================================================================ */

/** @brief Napodobené globální zkratky emulátoru: počítá Alt+P. */
static void dd_global_shortcuts(void)
{
    if (ImGui::GetIO().KeyAlt && ImGui::IsKeyPressed(ImGuiKey_P, false)) s_global_alt_p++;
}

/**
 * @brief Založí kontext ImGui s písmy aplikace v daném měřítku monitoru.
 * @param scale Měřítko monitoru (0,75; 1,0; 1,75).
 * @return Nový kontext (aktuální).
 */
static ImGuiContext *dd_context_create(float scale)
{
    ui_scale_set_monitor(scale);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; /* jako aplikace (myimgui.cpp) */
    io.DisplaySize = ImVec2(3000.0f, 2000.0f);
    io.DeltaTime = 0.05f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z dd_context_create().
 * @param ctx Kontext.
 */
static void dd_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief true = snímek kreslí i hostitelské okno hlavního výpisu (s historií). */
static bool s_draw_main = false;
/** @brief Velikost hostitelského okna hlavního výpisu. */
static ImVec2 s_main_size(700.0f, 900.0f);
/** @brief true = hostitel hlavního výpisu má nabídkovou lištu (nabídka Tools s položkou Do) a končí ui_window_end(). */
static bool s_main_menubar = false;
/** @brief Kolikrát se vybrala položka Tools > Do. */
static int s_menu_item_calls = 0;
/** @brief true = snímek kreslí i obyčejné okno se dvěma tlačítky (navigace ImGui mimo výpis). */
static bool s_draw_other = false;
/** @brief ID tlačítek A a B obyčejného okna z posledního snímku. */
static ImGuiID s_other_a_id = 0, s_other_b_id = 0;
/** @brief Obdélník tlačítka A obyčejného okna (x0, y0, x1, y1) z posledního snímku. */
static float s_other_a_rect[4] = {0.0f, 0.0f, 0.0f, 0.0f};
/** @brief true = hostitel hlavního výpisu kreslí nad výpisem skutečnou lištu ikon (dbg_iconbar_render()) jako okno Debugger. */
static bool s_main_iconbar = false;
/** @brief true = příští snímek dá hostiteli hlavního výpisu fokus (SetNextWindowFocus(), jako otevření okna Debugger). */
static bool s_main_focus_next = false;

/**
 * @brief Zástupný modál Inline Assembleru: dvě pole a patička Help, Cancel, Apply, Esc ho zavře.
 *
 * Kreslí se jako skutečný dbg_iasm_render() z main_window.cpp na nejvyšší
 * úrovni po oknech (OpenPopup() mimo okno Debugger, návrat fokusu po zavření
 * řídí ImGui podle okna, které mělo navigaci při otevření). Otevře ho stub
 * dbg_iasm_open() se s_iasm_stand_in.
 */
static void dd_iasm_stand_in_render(void)
{
    if (s_iasm_stand_in_request) {
        ImGui::OpenPopup("Inline Assembler###dd_iasm");
        s_iasm_stand_in_request = false;
    }
    if (!ImGui::BeginPopupModal("Inline Assembler###dd_iasm", NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        return;
    const bool close = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    static char s_addr[8] = "1000";
    static char s_instr[32] = "";
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(1);
    ImGui::InputText("Address", s_addr, sizeof(s_addr));
    ImGui::InputText("Instruction", s_instr, sizeof(s_instr));
    ImGui::Button("Help");
    ImGui::SameLine();
    ImGui::Button("Cancel");
    ImGui::SameLine();
    ImGui::Button("Apply");
    if (close) {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

/**
 * @brief Jeden snímek: okna Disassembly #2 až #5 (a případně hostitel hlavního výpisu a obyčejné okno) na pevných místech.
 */
static void dd_frame(void)
{
    ImGui::NewFrame();
    ImGui::SetWindowPos(DD_WIN2, ImVec2(20.0f, 20.0f));
    ImGui::SetWindowPos(DD_WIN3, ImVec2(1400.0f, 20.0f));
    if (s_draw_main) {
        dbg_disassembled_frame_init();
        ImGui::SetNextWindowPos(ImVec2(2200.0f, 20.0f));
        ImGui::SetNextWindowSize(s_main_size);
        /* s nabídkovou lištou i s křížkem v titulku jako okno Debugger (křížek patří do nabídkové vrstvy navigace) */
        static bool s_main_host_open = true;
        s_main_host_open = true;
        if (s_main_focus_next) ImGui::SetNextWindowFocus();
        s_main_focus_next = false;
        ImGui::Begin("dd_main_host", s_main_menubar ? &s_main_host_open : NULL,
                     ImGuiWindowFlags_NoSavedSettings | (s_main_menubar ? ImGuiWindowFlags_MenuBar : 0));
        if (s_main_menubar && ImGui::BeginMenuBar()) {
            /* nabídková lišta před výpisem jako v okně Debugger (Windows > Bus Map) */
            const bool open = ImGui::BeginMenu("Tools");
            ui_test_mark("dd.menu_tools");
            if (open) {
                if (ImGui::MenuItem("Do")) s_menu_item_calls++;
                ui_test_mark("dd.menu_do");
                ImGui::EndMenu();
            }
            ImGui::EndMenuBar();
        }
        /* lišta ikon mezi nabídkovou lištou a výpisem jako v okně Debugger (debugger_window.cpp) */
        if (s_main_iconbar) dbg_iconbar_render();
        dbg_disassembled_render(ImGui::GetContentRegionAvail().y);
        if (s_main_iconbar) {
            dbg_iconbar_step_keys(dbg_disasm_view_get_selected_addr(dbg_disasm_view_get_main()));
            dbg_iconbar_drop_nav_fallback(); /* konec obsahu okna jako debugger_window.cpp */
        }
        /* rám okna Debugger: ui_window_end() (zaznamená otevřený popup jako skutečné okno) */
        if (s_main_menubar) ui_window_end();
        else ImGui::End();
    }
    if (s_draw_other) {
        ImGui::SetNextWindowPos(ImVec2(20.0f, 1200.0f));
        ImGui::SetNextWindowSize(ImVec2(300.0f, 200.0f));
        ImGui::Begin("dd_other", NULL, ImGuiWindowFlags_NoSavedSettings);
        ImGui::Button("A");
        s_other_a_id = ImGui::GetItemID();
        s_other_a_rect[0] = ImGui::GetItemRectMin().x;
        s_other_a_rect[1] = ImGui::GetItemRectMin().y;
        s_other_a_rect[2] = ImGui::GetItemRectMax().x;
        s_other_a_rect[3] = ImGui::GetItemRectMax().y;
        ImGui::Button("B");
        s_other_b_id = ImGui::GetItemID();
        ImGui::End();
    }
    dbg_extra_disasm_render_all();
    dd_iasm_stand_in_render();
    ImGui::EndFrame();
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void dd_frames(int n)
{
    for (int i = 0; i < n; i++) dd_frame();
}

/** @brief Odsune ukazatel myši mimo okna. */
static void dd_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    dd_frame();
}

/**
 * @brief Klikne tlačítkem myši do bodu (čtyři snímky), pak odsune myš.
 * @param x      Vodorovně v px obrazovky.
 * @param y      Svisle v px obrazovky.
 * @param button 0 = levé, 1 = pravé.
 * @param away   true = po kliknutí odsunout myš.
 */
static void dd_click_at(float x, float y, int button, bool away)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    dd_frame();
    io.AddMouseButtonEvent(button, true);
    dd_frame();
    io.AddMouseButtonEvent(button, false);
    dd_frame();
    dd_frame();
    if (away) dd_mouse_away();
}

/**
 * @brief Klikne doprostřed obdélníku.
 * @param r    Obdélník (x0, y0, x1, y1).
 * @param what Popis pro hlášku.
 */
static void dd_click_rect(const float r[4], const char *what)
{
    TEST_ASSERT_TRUE_MESSAGE(r[2] > r[0] && r[3] > r[1], what);
    dd_click_at((r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f, 0, true);
}

/**
 * @brief Stiskne a pustí klávesu s modifikátorem (dva snímky).
 * @param mod Modifikátor (ImGuiMod_Alt ...), nebo ImGuiKey_None.
 * @param key Klávesa.
 */
static void dd_key_mod(ImGuiKey mod, ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    if (mod != ImGuiKey_None) io.AddKeyEvent(mod, true);
    io.AddKeyEvent(key, true);
    dd_frame();
    io.AddKeyEvent(key, false);
    if (mod != ImGuiKey_None) io.AddKeyEvent(mod, false);
    dd_frame();
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void dd_key(ImGuiKey key)
{
    dd_key_mod(ImGuiKey_None, key);
}

/**
 * @brief Údaje instance okna Disassembly #N z posledního snímku.
 * @param n Číslo okna (2 až 5).
 * @return Údaje (nulové, když okno nemá instanci).
 */
static DbgDisasmViewTestInfo dd_info(int n)
{
    DbgDisasmViewTestInfo info;
    dbg_disasm_view_test_info(dbg_extra_disasm_get_view(n), &info);
    return info;
}

/**
 * @brief Otevře okno Disassembly #N v pauze na adrese (tři snímky).
 * @param n    Číslo okna (2 až 5).
 * @param addr Adresa fokusu výpisu.
 */
static void dd_open_extra(int n, uint16_t addr)
{
    g_emulator.paused = true;
    dbg_extra_disasm_show_window(n, addr);
    dd_frames(3);
    TEST_ASSERT_NOT_NULL_MESSAGE(dbg_extra_disasm_get_view(n), "the Disassembly #N view exists");
}

/**
 * @brief Dá oknu #N fokus klikem na jeho titulek.
 * @param name Jméno okna pro ImGui.
 */
static void dd_focus_window(const char *name)
{
    ImGuiWindow *w = ImGui::FindWindowByName(name);
    TEST_ASSERT_NOT_NULL_MESSAGE(w, name);
    const ImRect t = w->TitleBarRect();
    dd_click_at(t.Min.x + 40.0f, (t.Min.y + t.Max.y) * 0.5f, 0, true);
}

/* ================================================================
 * Adresní šoupátko (doplněk rozhodnutí: význam zůstává)
 * ================================================================ */

/**
 * @brief Šoupátko vpravo řídí adresu fokusu (0000h nahoře, FFFFh dole) a za běhu s Follow PC adresu drží, dokud je držené.
 *
 * Kreslí se barvami tokenů (drážka UI_COL_CARD, jezdec UI_COL_BORDER_STRONG)
 * a v šířce podle měřítka.
 */
static void test_slider_drives_focus_and_holds_follow_pc(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    ImGuiIO &io = ImGui::GetIO();
    dd_open_extra(2, 0x4000);
    DbgDisasmViewTestInfo in = dd_info(2);
    TEST_ASSERT_TRUE_MESSAGE(in.slider[3] - in.slider[1] > 100.0f, "the address slider spans the listing height");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(UI_COL_CARD, in.slider_track_col, "slider track from the token UI_COL_CARD");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(UI_COL_BORDER_STRONG, in.slider_grab_col, "slider grab from the token UI_COL_BORDER_STRONG");
    const ImVec4 mark = ui_test_rect("dasm.slider");
    TEST_ASSERT_TRUE_MESSAGE(mark.x == in.slider[0] && mark.y == in.slider[1] && mark.z == in.slider[2] && mark.w == in.slider[3],
                             "the mark dasm.slider is the address slider (coordinates for the mouse test script)");
    const float sx = (in.slider[0] + in.slider[2]) * 0.5f;

    /* tah nahoru a dolů */
    io.AddMousePosEvent(sx, (in.slider[1] + in.slider[3]) * 0.5f);
    dd_frame();
    io.AddMouseButtonEvent(0, true);
    dd_frame();
    io.AddMousePosEvent(sx, in.slider[1] + 1.0f);
    dd_frames(2);
    DisassembledView *v = dbg_extra_disasm_get_view(2);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_focus_addr(v) <= 0x0200, "slider at the top = address near 0x0000");
    io.AddMousePosEvent(sx, in.slider[3] - 1.0f);
    dd_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_focus_addr(v) >= 0xFD00, "slider at the bottom = address near 0xFFFF");
    io.AddMousePosEvent(sx, (in.slider[1] + in.slider[3]) * 0.5f);
    dd_frames(2);
    const unsigned mid = dbg_disasm_view_get_focus_addr(v);
    TEST_ASSERT_TRUE_MESSAGE(mid > 0x6000 && mid < 0xA000, "slider in the middle = address near 0x8000");
    io.AddMouseButtonEvent(0, false);
    dd_frames(2);
    dd_mouse_away();

    /* za běhu s Follow PC: držené šoupátko adresu drží, puštěné vrátí PC */
    g_mzarch_main.cpu->pc = 0x0ABC;
    dbg_disasm_view_set_follow_pc(v, true);
    g_emulator.paused = false;
    dd_frames(2);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0ABC, dbg_disasm_view_get_focus_addr(v), "Follow PC while running shows the PC");
    in = dd_info(2);
    /* dolní část šoupátka, ale mimo úchop změny velikosti v pravém dolním rohu okna */
    io.AddMousePosEvent(sx, in.slider[3] - 40.0f);
    dd_frame();
    io.AddMouseButtonEvent(0, true);
    dd_frames(5);
    char msg[200];
    snprintf(msg, sizeof(msg), "while held, the slider keeps its address despite Follow PC (focus 0x%04X, slider y %.1f..%.1f)",
             (unsigned)dbg_disasm_view_get_focus_addr(v), in.slider[1], in.slider[3]);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_focus_addr(v) >= 0xC000, msg);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_follow_pc(v), "holding the slider does not switch Follow PC off");
    io.AddMouseButtonEvent(0, false);
    dd_frames(3);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0ABC, dbg_disasm_view_get_focus_addr(v), "released slider gives the address back to Follow PC");
    g_emulator.paused = true;
    dd_context_destroy(ctx);
}

/**
 * @brief K6: zapnutí Follow PC v pauze přesune výpis hned na PC.
 *
 * Výpis sledoval PC jen za běhu emulace; zapnutí přepínače v pauze nechalo
 * výpis na místě, dokud se emulace nerozběhla.
 */
static void test_follow_pc_on_in_pause_jumps_to_pc(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    dd_open_extra(2, 0x4000);
    DisassembledView *v = dbg_extra_disasm_get_view(2);
    g_mzarch_main.cpu->pc = 0x0123;
    dbg_disasm_view_set_follow_pc(v, false); /* uložená hodnota slotu mohla zůstat z dřívějšího testu */
    dbg_disasm_view_set_focus_addr(v, 0x4000);
    dd_frames(2);
    const DbgDisasmViewTestInfo in = dd_info(2);
    dd_click_rect(in.header_follow, "Follow PC toggle");
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_follow_pc(v), "the toggle switched Follow PC on");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0123, dbg_disasm_view_get_focus_addr(v), "switching Follow PC on in pause moves the listing to the PC");
    dd_context_destroy(ctx);
}

/* ================================================================
 * Písmo výpisu (V218), šířka hlavičky (V214), historie (V222)
 * ================================================================ */

/**
 * @brief V218: písmo výpisu (i historie) je menší stejným poměrem v měřítcích 0,75, 1,0 a 1,75.
 *
 * Dřív se zmenšovalo o pevné 2 px (SetWindowFontScale): poměr se s měřítkem měnil.
 */
static void test_list_font_ratio_in_every_scale(void)
{
    const float scales[3] = {0.75f, 1.0f, 1.75f};
    for (int i = 0; i < 3; i++) {
        ImGuiContext *ctx = dd_context_create(scales[i]);
        s_draw_main = true;
        dd_open_extra(2, 0x0000);
        dd_frames(2);
        const DbgDisasmViewTestInfo in = dd_info(2);
        DbgDisasmViewTestInfo mn;
        dbg_disasm_view_test_info(dbg_disasm_view_get_main(), &mn);
        char msg[160];
        snprintf(msg, sizeof(msg), "scale %.2f: list font %.2f px, window font %.2f px, expected %.2f", scales[i], in.list_font_size,
                 in.text_font_size, in.text_font_size * DD_LIST_RATIO);
        TEST_ASSERT_TRUE_MESSAGE(in.text_font_size > 0.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(fabsf(in.list_font_size - in.text_font_size * DD_LIST_RATIO) <= 0.51f, msg);
        snprintf(msg, sizeof(msg), "scale %.2f: history font %.2f px, window font %.2f px", scales[i], mn.hist_font_size, mn.text_font_size);
        TEST_ASSERT_TRUE_MESSAGE(fabsf(mn.hist_font_size - mn.text_font_size * DD_LIST_RATIO) <= 0.51f, msg);
        /* výchozí šířka okna #2 pojme hlavičku v každém měřítku (přepočet px na logické px) */
        snprintf(msg, sizeof(msg), "scale %.2f: header ends at %.1f, window content ends at %.1f", scales[i], in.header_tstates[2],
                 in.view_right);
        TEST_ASSERT_TRUE_MESSAGE(in.header_tstates[2] <= in.view_right + 0.5f, msg);
        s_draw_main = false;
        s_gui.showDisasmExtraWindow[0] = false;
        dd_frames(2);
        dd_context_destroy(ctx);
    }
}

/**
 * @brief V214: výchozí šířka okna #2 se počítá z přeložených textů; hlavička se vejde a pole ukáže celý zástupný text.
 */
static void test_header_fits_default_width(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    dd_open_extra(2, 0x0000);
    dd_frames(2);
    const DbgDisasmViewTestInfo in = dd_info(2);
    char msg[200];
    snprintf(msg, sizeof(msg), "header ends at %.1f, window content ends at %.1f", in.header_tstates[2], in.view_right);
    TEST_ASSERT_TRUE_MESSAGE(in.header_tstates[2] > in.header_tstates[0], "T-states toggle drawn");
    TEST_ASSERT_TRUE_MESSAGE(in.header_tstates[2] <= in.view_right + 0.5f, msg);
    const float hint_w = ImGui::CalcTextSize(_("Address or symbol")).x;
    snprintf(msg, sizeof(msg), "address field %.1f px wide, placeholder %.1f px", in.header_field[2] - in.header_field[0], hint_w);
    TEST_ASSERT_TRUE_MESSAGE(in.header_field[2] - in.header_field[0] >= hint_w + 2.0f * ImGui::GetStyle().FramePadding.x, msg);
    dd_context_destroy(ctx);
}

/**
 * @brief S12 Z3: přepínače Follow PC a T-states jsou jen ikony a výchozí šířka okna nezávisí na jazyce.
 *
 * Přepínače s textem roztáhly okno z 361 na 434 px (cs 444) a šířka
 * závisela na překladu. Ikonové přepínače jsou čtverce výšky prvku, pole
 * adresy vyplní zbytek hlavičky a výchozí šířku určuje jen tabulka výpisu
 * (neproporcionální písmo): kolem 361 logických px v každém měřítku
 * a jazyce (běhy ui-d12d-disasm-cs, -de, -uk). Zástupný text pole se vejde.
 */
static void test_header_icon_toggles_and_width(void)
{
    const float scales[3] = {0.75f, 1.0f, 1.75f};
    for (int i = 0; i < 3; i++) {
        ImGuiContext *ctx = dd_context_create(scales[i]);
        dd_open_extra(2, 0x0000);
        dd_frames(2);
        const DbgDisasmViewTestInfo in = dd_info(2);
        ImGui::NewFrame();
        const float def_w = dbg_disasm_view_compute_default_width(false) / ui_scale_get();
        const float min_w = dbg_disasm_view_compute_min_width() / ui_scale_get();
        const float hint_w = ImGui::CalcTextSize(_("Address or symbol")).x;
        ImGui::EndFrame();
        char msg[240];
        snprintf(msg, sizeof(msg), "scale %.2f: default width %.1f lpx (expected 350 to 372), minimum %.1f lpx", scales[i], def_w, min_w);
        fprintf(stderr, "%s\n", msg);
        TEST_ASSERT_TRUE_MESSAGE(def_w >= 350.0f && def_w <= 372.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(min_w <= def_w, msg);
        /* přepínače: čtverce výšky prvku, poslední končí u pravého okraje obsahu */
        const float h = in.header_follow[3] - in.header_follow[1];
        snprintf(msg, sizeof(msg), "scale %.2f: Follow PC %.1f x %.1f, T-states %.1f x %.1f", scales[i], in.header_follow[2] - in.header_follow[0],
                 h, in.header_tstates[2] - in.header_tstates[0], in.header_tstates[3] - in.header_tstates[1]);
        TEST_ASSERT_TRUE_MESSAGE(h > 0.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(fabsf((in.header_follow[2] - in.header_follow[0]) - h) <= 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(fabsf((in.header_tstates[2] - in.header_tstates[0]) - h) <= 0.5f, msg);
        snprintf(msg, sizeof(msg), "scale %.2f: header ends at %.1f, window content ends at %.1f", scales[i], in.header_tstates[2], in.view_right);
        TEST_ASSERT_TRUE_MESSAGE(in.header_tstates[2] <= in.view_right + 0.5f, msg);
        /* pole adresy vyplní zbytek hlavičky a ukáže celý zástupný text */
        snprintf(msg, sizeof(msg), "scale %.2f: address field %.1f px wide, placeholder %.1f px", scales[i],
                 in.header_field[2] - in.header_field[0], hint_w);
        TEST_ASSERT_TRUE_MESSAGE(in.header_field[2] - in.header_field[0] >= hint_w + 2.0f * ImGui::GetStyle().FramePadding.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(in.header_follow[0] - in.header_field[2] <= ui_px(UI_ROW_GAP) + 1.0f, "the field reaches the toggles");
        s_gui.showDisasmExtraWindow[0] = false;
        dd_frames(2);
        dd_context_destroy(ctx);
    }
}

/**
 * @brief S12 Z3: bublina ikonového přepínače říká jméno a stav; klik stav změní (i v bublině).
 */
static void test_header_toggle_tooltip_names_state(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    ImGuiIO &io = ImGui::GetIO();
    dd_open_extra(2, 0x4000);
    DisassembledView *v = dbg_extra_disasm_get_view(2);
    dbg_disasm_view_set_follow_pc(v, false);
    dbg_disasm_view_set_show_tstates(v, false);
    dd_frames(2);
    const DbgDisasmViewTestInfo in = dd_info(2);
    char expect[128];

    io.AddMousePosEvent((in.header_follow[0] + in.header_follow[2]) * 0.5f, (in.header_follow[1] + in.header_follow[3]) * 0.5f);
    dd_frames(20);
    snprintf(expect, sizeof(expect), "%s: %s", _("Follow PC"), _("off"));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ui_widgets_test_tooltip_text(), expect), ui_widgets_test_tooltip_text());
    dd_click_rect(in.header_follow, "Follow PC toggle");
    TEST_ASSERT_TRUE(dbg_disasm_view_get_follow_pc(v));
    io.AddMousePosEvent((in.header_follow[0] + in.header_follow[2]) * 0.5f, (in.header_follow[1] + in.header_follow[3]) * 0.5f);
    dd_frames(20);
    snprintf(expect, sizeof(expect), "%s: %s", _("Follow PC"), _("on"));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ui_widgets_test_tooltip_text(), expect), ui_widgets_test_tooltip_text());

    io.AddMousePosEvent((in.header_tstates[0] + in.header_tstates[2]) * 0.5f, (in.header_tstates[1] + in.header_tstates[3]) * 0.5f);
    dd_frames(20);
    snprintf(expect, sizeof(expect), "%s: %s", _("T-states"), _("off"));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ui_widgets_test_tooltip_text(), expect), ui_widgets_test_tooltip_text());
    dd_click_rect(in.header_tstates, "T-states toggle");
    TEST_ASSERT_TRUE(dbg_disasm_view_get_show_tstates(v));
    dbg_disasm_view_set_show_tstates(v, false);
    dbg_disasm_view_set_follow_pc(v, false);
    dd_mouse_away();
    dd_context_destroy(ctx);
}

/**
 * @brief V222: historie hlavního výpisu po otevření i po změně měřítka ukazuje celé řádky (první není uříznutý).
 */
static void test_history_rows_whole(void)
{
    const float scales[2] = {1.0f, 1.75f};
    for (int i = 0; i < 2; i++) {
        ImGuiContext *ctx = dd_context_create(scales[i]);
        g_emulator.paused = true;
        s_draw_main = true;
        s_main_size = ImVec2(700.0f * scales[i], 900.0f * scales[i]);
        dd_frames(4);
        DbgDisasmViewTestInfo mn;
        dbg_disasm_view_test_info(dbg_disasm_view_get_main(), &mn);
        char msg[200];
        snprintf(msg, sizeof(msg), "scale %.2f: top row cut %.1f px, bottom row cut %.1f px, whole rows %d", scales[i], mn.hist_cut_top,
                 mn.hist_cut_bottom, mn.hist_rows_visible);
        TEST_ASSERT_TRUE_MESSAGE(mn.hist_cut_top <= 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(mn.hist_cut_bottom <= 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(mn.hist_rows_visible >= 3, msg);
        s_draw_main = false;
        dd_context_destroy(ctx);
    }
}

/* ================================================================
 * Bubliny a nabídka bez interních jmen (V221)
 * ================================================================ */

/**
 * @brief V221: bublina řádku a podnabídka Quick action on... jmenují typ breakpointu čitelně, ne PC_EXEC / MEM_R.
 */
static void test_bpt_names_readable(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    ImGuiIO &io = ImGui::GetIO();
    breakpoints_clear_all();
    dd_open_extra(2, 0x1200);
    const int id = breakpoints_add(0x1200, "t", -1);
    TEST_ASSERT_TRUE(id >= 0);
    TEST_ASSERT_TRUE(breakpoints_set_type(id, BPT_TYPE_MEM_R));
    dd_frames(2);
    DbgDisasmViewTestInfo in = dd_info(2);
    io.AddMousePosEvent(in.list_row0[0] + 60.0f, (in.list_row0[1] + in.list_row0[3]) * 0.5f);
    dd_frames(20);
    in = dd_info(2);
    TEST_ASSERT_TRUE_MESSAGE(in.bpt_tip_line[0] != '\0', "the row tooltip described the breakpoint");
    TEST_ASSERT_NULL_MESSAGE(strchr(in.bpt_tip_line, '_'), in.bpt_tip_line);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(in.bpt_tip_line, _("Memory read")), in.bpt_tip_line);
    dd_mouse_away();

    /* druhý breakpoint na téže adrese: nabídka nabídne Quick action on... */
    TEST_ASSERT_TRUE(breakpoints_add_auto(0x1200, "u", -1) >= 0);
    dd_frames(2);
    in = dd_info(2);
    dd_click_at(in.list_row0[0] + 60.0f, (in.list_row0[1] + in.list_row0[3]) * 0.5f, 1, false);
    const ImVec4 q = ui_test_rect("dasm.ctx_quick");
    TEST_ASSERT_TRUE_MESSAGE(q.z > q.x, "the context menu has Quick action on...");
    io.AddMousePosEvent((q.x + q.z) * 0.5f, (q.y + q.w) * 0.5f);
    dd_frames(8);
    in = dd_info(2);
    TEST_ASSERT_TRUE_MESSAGE(in.bpt_menu_label[0] != '\0', "the submenu listed the breakpoints");
    TEST_ASSERT_NULL_MESSAGE(strchr(in.bpt_menu_label, '_'), in.bpt_menu_label);
    dd_key(ImGuiKey_Escape);
    dd_key(ImGuiKey_Escape);
    breakpoints_clear_all();
    dd_context_destroy(ctx);
}

/* ================================================================
 * Navigace (V224)
 * ================================================================ */

/**
 * @brief V224: klávesy výpisu platí při fokusu kdekoli ve výpisu (i po kliknutí do hlavičky) a jsou jednotné.
 *
 * Šipky posunou výběr; Home / End = 0x0000 / 0xFFF0 (dřív jen na šoupátku
 * a End na 0xFFFF); PgDn a PgUp jsou souměrné (PgUp vrátí výpis tam, kde
 * byl před PgDn; dřív se vracel o odhad dvou bajtů na řádek).
 */
static void test_navigation_unified(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    dd_open_extra(2, 0x1000);
    DisassembledView *v = dbg_extra_disasm_get_view(2);
    DbgDisasmViewTestInfo in = dd_info(2);
    /* klik do hlavičky (T-states dvakrát = beze změny) */
    dd_click_rect(in.header_tstates, "T-states toggle");
    dd_click_rect(in.header_tstates, "T-states toggle");
    TEST_ASSERT_FALSE(dbg_disasm_view_get_show_tstates(v));
    const uint16_t sel0 = dbg_disasm_view_get_selected_addr(v);
    TEST_ASSERT_EQUAL_HEX16(0x1000, sel0);
    dd_key(ImGuiKey_DownArrow);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_selected_addr(v) > 0x1000, "Down after a click into the header moves the selection");
    dd_key(ImGuiKey_UpArrow);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1000, dbg_disasm_view_get_selected_addr(v), "Up moves the selection back");

    dd_key(ImGuiKey_PageDown);
    const uint16_t after_pgdn = dbg_disasm_view_get_focus_addr(v);
    TEST_ASSERT_TRUE_MESSAGE(after_pgdn > 0x1000, "PgDn pages forward");
    dd_key(ImGuiKey_PageUp);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1000, dbg_disasm_view_get_focus_addr(v), "PgUp returns to the page before PgDn");

    dd_key(ImGuiKey_End);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0xFFF0, dbg_disasm_view_get_focus_addr(v), "End in the listing = 0xFFF0");
    dd_key(ImGuiKey_Home);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0000, dbg_disasm_view_get_focus_addr(v), "Home in the listing = 0x0000");
    dd_key_mod(ImGuiMod_Ctrl, ImGuiKey_PageDown);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0xFFF0, dbg_disasm_view_get_focus_addr(v), "Ctrl+PgDn = End");
    dd_key_mod(ImGuiMod_Ctrl, ImGuiKey_PageUp);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0000, dbg_disasm_view_get_focus_addr(v), "Ctrl+PgUp = Home");

    /* Enter otevře Inline Assembler; psaní do pole adresy výpis neovládá */
    s_iasm_calls = 0;
    dd_key(ImGuiKey_Enter);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_iasm_calls, "Enter opens the inline assembler");
    in = dd_info(2);
    dd_click_rect(in.header_field, "address field");
    ImGui::GetIO().AddInputCharactersUTF8("abc");
    dd_frame();
    dd_key(ImGuiKey_Enter);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_iasm_calls, "typing and Enter in the address field do not open the inline assembler");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0ABC, dbg_disasm_view_get_focus_addr(v), "Enter in the field jumps to the typed address");
    dd_context_destroy(ctx);
}

/**
 * @brief Po kliknutí na T-states a šipkách: Enter otevře jen Inline Assembler a navigační kurzor ImGui zůstane stát.
 *
 * Postup ze zkoušky keys 14 až 16 (`32-zkousky-mysi-12d.md`, V1): klik na
 * přepínač T-states (zapnout a vypnout) dá přepínači navigační kurzor ImGui,
 * šipky výpisu ho pak posouvaly mezi plochu výpisu a hlavičku a Enter kromě
 * Inline Assembleru aktivoval i přepínač.
 *
 * @param v     Instance výpisu (hlavní nebo okna #N).
 * @param where Popis okna do zpráv.
 */
static void dd_check_enter_after_header_click(DisassembledView *v, const char *where)
{
    char msg[200];
    dbg_disasm_view_set_show_tstates(v, false);
    dd_frames(2);
    DbgDisasmViewTestInfo in;
    dbg_disasm_view_test_info(v, &in);
    dd_click_rect(in.header_tstates, "T-states toggle");
    dbg_disasm_view_test_info(v, &in);
    dd_click_rect(in.header_tstates, "T-states toggle");
    snprintf(msg, sizeof(msg), "%s: two clicks leave T-states off", where);
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_show_tstates(v), msg);
    const ImGuiID nav0 = GImGui->NavId;

    dd_key(ImGuiKey_DownArrow);
    dd_key(ImGuiKey_UpArrow);
    dd_key(ImGuiKey_PageDown);
    dd_key(ImGuiKey_PageUp);
    dd_key(ImGuiKey_Home);
    s_iasm_calls = 0;
    dd_key(ImGuiKey_Enter);
    snprintf(msg, sizeof(msg), "%s: Enter opens the inline assembler once", where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_iasm_calls, msg);
    snprintf(msg, sizeof(msg), "%s: Enter in the listing must not toggle T-states (ImGui navigation activated the header)", where);
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_show_tstates(v), msg);
    snprintf(msg, sizeof(msg), "%s: listing keys must not move the ImGui navigation cursor (0x%08X -> 0x%08X)", where, (unsigned)nav0,
             (unsigned)GImGui->NavId);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(nav0, GImGui->NavId, msg);
}

/**
 * @brief S8 Z1: klávesy výpisu převezmou vlastnictví kláves; navigace ImGui je nezdvojí (okno #2 i Debugger).
 *
 * Tab dál přesune fokus klávesnice a šipky dál navigují v jiném okně
 * (vlastnictví platí jen při fokusu v okně výpisu).
 */
static void test_listing_keys_not_doubled_by_imgui_nav(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    dd_open_extra(2, 0x1000);
    dd_check_enter_after_header_click(dbg_extra_disasm_get_view(2), "Disassembly #2");

    /* Tab v okně #2 dál přesouvá fokus klávesnice */
    const ImGuiID nav_before_tab = GImGui->NavId;
    dd_key(ImGuiKey_Tab);
    if (GImGui->NavId == nav_before_tab)
        dd_key(ImGuiKey_Tab); /* první Tab při skrytém kurzoru jen ukáže kurzor na položce (imgui.cpp, NavTabbingDir 0) */
    TEST_ASSERT_TRUE_MESSAGE(GImGui->NavId != nav_before_tab, "Tab in Disassembly #2 still moves the keyboard focus");
    dd_key(ImGuiKey_Escape); /* opustí pole adresy, do kterého Tab vstoupil */
    dd_frames(2);

    /* hlavní výpis (okno Debugger) */
    s_gui.showDisasmExtraWindow[0] = false;
    s_draw_main = true;
    dd_frames(4);
    dd_check_enter_after_header_click(dbg_disasm_view_get_main(), "Debugger");
    s_draw_main = false;

    /* jiné okno: šipky dál navigují mezi jeho prvky */
    s_draw_other = true;
    dd_frames(2);
    dd_click_rect(s_other_a_rect, "button A");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(s_other_a_id, GImGui->NavId, "a click on A gives it the navigation cursor");
    dd_key(ImGuiKey_DownArrow);
    if (GImGui->NavId == s_other_a_id)
        dd_key(ImGuiKey_DownArrow); /* první šipka může jen ukázat skrytý kurzor */
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(s_other_b_id, GImGui->NavId, "Down in another window still moves the navigation to B");
    s_draw_other = false;
    dd_context_destroy(ctx);
}

/* ================================================================
 * Okna Disassembly #2 až #5 (V211)
 * ================================================================ */

/**
 * @brief V211: okno #2 krokuje F7 / F8 / F4 / F5, Esc ho zavře, globální zkratky platí.
 */
static void test_extra_window_keys(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    ui_window_set_global_shortcuts(dd_global_shortcuts);
    g_mzarch_main.cpu->pc = 0x0000;
    dd_open_extra(2, 0x1000);
    dd_focus_window(DD_WIN2);

    dd_key(ImGuiKey_F7);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "F7 in Disassembly #2 steps into");
    dd_key(ImGuiKey_F8);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "F8 in Disassembly #2 steps over");
    dd_key(ImGuiKey_DownArrow);
    const uint16_t sel = dbg_disasm_view_get_selected_addr(dbg_extra_disasm_get_view(2));
    dd_key(ImGuiKey_F4);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_to_calls, "F4 in Disassembly #2 runs to the cursor");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(sel, s_run_to_addr, "F4 runs to the selected row of this window");
    dd_key(ImGuiKey_F5);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_calls, "F5 in Disassembly #2 continues");
    dd_key_mod(ImGuiMod_Alt, ImGuiKey_F7);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "Alt+F7 does not step");

    dd_key_mod(ImGuiMod_Alt, ImGuiKey_P);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_global_alt_p, "global shortcuts work in Disassembly #2");

    dd_key(ImGuiKey_Escape);
    dd_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showDisasmExtraWindow[0], "Esc closes Disassembly #2");
    ui_window_set_global_shortcuts(NULL);
    dd_context_destroy(ctx);
}

/**
 * @brief S8 Z2: okno #2 se zapnutým Follow PC po kroku v pauze ukáže PC jako okno Debugger.
 *
 * Změna PC v pauze (F7, F8, doběh Run to Cursor) nechá výpis na místě, když
 * je PC mezi zobrazenými řádky, jinak výpis přesune na PC (pravidla
 * dbg_focus_sync_frame(), jako hlavní okno). Dřív okno #N výpis nesrovnalo
 * a PC zmizelo z výpisu (zkouška 12d win2 06). Bez Follow PC výpis stojí;
 * otevření okna Show in v pauze s uloženým Follow PC adresu nepřepíše.
 */
static void test_extra_window_follows_pc_after_step_in_pause(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    g_mzarch_main.cpu->pc = 0x1000;
    dd_open_extra(2, 0x1000);
    DisassembledView *v = dbg_extra_disasm_get_view(2);
    dbg_disasm_view_set_follow_pc(v, true);
    dd_frames(2);
    TEST_ASSERT_EQUAL_HEX16(0x1000, dbg_disasm_view_get_focus_addr(v));

    /* krok na řádek, který je vidět: výpis stojí */
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_is_addr_visible(v, 0x1002), "0x1002 is among the shown rows");
    g_mzarch_main.cpu->pc = 0x1002;
    dd_frames(2);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1000, dbg_disasm_view_get_focus_addr(v), "a PC among the shown rows leaves the listing");

    /* krok mimo zobrazené řádky: výpis jde na PC */
    g_mzarch_main.cpu->pc = 0x3000;
    dd_frames(2);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x3000, dbg_disasm_view_get_focus_addr(v),
                                    "with Follow PC a step in pause that leaves the shown rows moves the listing to the PC");
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_follow_pc(v), "Follow PC stays on");

    /* bez Follow PC výpis stojí */
    dbg_disasm_view_set_follow_pc(v, false);
    g_mzarch_main.cpu->pc = 0x5000;
    dd_frames(2);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x3000, dbg_disasm_view_get_focus_addr(v), "without Follow PC the listing stays");

    /* zavřené okno s uloženým Follow PC: Show in v pauze ukáže adresu, ne PC */
    dbg_disasm_view_set_follow_pc(v, true);
    dd_frames(1);
    s_gui.showDisasmExtraWindow[0] = false;
    dd_frames(2);
    TEST_ASSERT_NULL(dbg_extra_disasm_get_view(2));
    g_mzarch_main.cpu->pc = 0x6000;
    dbg_extra_disasm_show_window(2, 0x2222);
    dd_frames(3);
    v = dbg_extra_disasm_get_view(2);
    TEST_ASSERT_NOT_NULL(v);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_follow_pc(v), "the saved Follow PC applies in pause");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x2222, dbg_disasm_view_get_focus_addr(v), "Show in into a closed window in pause shows the address");
    dbg_disasm_view_set_follow_pc(v, false); /* uložená hodnota slotu přežije do dalších testů */
    dd_frames(1);
    g_mzarch_main.cpu->pc = 0x0000;
    dd_context_destroy(ctx);
}

/**
 * @brief Dvě okna #N současně jsou nezávislá: klávesy a šoupátko mění jen okno s fokusem / pod myší.
 */
static void test_two_extra_windows_independent(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    ImGuiIO &io = ImGui::GetIO();
    dd_open_extra(2, 0x1000);
    dd_open_extra(3, 0x2000);
    DisassembledView *v2 = dbg_extra_disasm_get_view(2), *v3 = dbg_extra_disasm_get_view(3);
    dd_focus_window(DD_WIN3);
    dd_key(ImGuiKey_DownArrow);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_selected_addr(v3) > 0x2000, "Down moves the selection in #3 (focused)");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1000, dbg_disasm_view_get_selected_addr(v2), "#2 keeps its selection");
    dd_key(ImGuiKey_Home);
    TEST_ASSERT_EQUAL_HEX16(0x0000, dbg_disasm_view_get_focus_addr(v3));
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1000, dbg_disasm_view_get_focus_addr(v2), "#2 keeps its address");

    const DbgDisasmViewTestInfo in2 = dd_info(2);
    const float sx = (in2.slider[0] + in2.slider[2]) * 0.5f;
    io.AddMousePosEvent(sx, in2.slider[3] - 40.0f); /* mimo úchop změny velikosti okna */
    dd_frame();
    io.AddMouseButtonEvent(0, true);
    dd_frames(2);
    io.AddMouseButtonEvent(0, false);
    dd_frames(2);
    dd_mouse_away();
    char msg[200];
    snprintf(msg, sizeof(msg), "the slider of #2 moved #2 (focus 0x%04X, slider %.1f,%.1f..%.1f,%.1f)",
             (unsigned)dbg_disasm_view_get_focus_addr(v2), in2.slider[0], in2.slider[1], in2.slider[2], in2.slider[3]);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_focus_addr(v2) >= 0xC000, msg);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0000, dbg_disasm_view_get_focus_addr(v3), "#3 keeps its address");
    dd_context_destroy(ctx);
}

/**
 * @brief [měření] Souřadnice šoupátka okna #2 při měřítku 1,0 a výchozí velikosti pro skript zkoušky myší (MZTEST_D12D_MARKS=1).
 *
 * Neověřuje nic; vypíše velikost okna Disassembly #2 a obdélník i střed
 * značky ui_test_mark() "dasm.slider" relativně k levému hornímu rohu okna
 * (souřadnice kroků smoke_d12d.ps1).
 */
/* ================================================================
 * Zkoušky po S8: Enter z nabídky (V1), bublina historie (V2), klik za běhu (K7)
 * ================================================================ */

/**
 * @brief Najede myší do bodu a nechá ji tam několik snímků.
 * @param x      Vodorovně v px obrazovky.
 * @param y      Svisle v px obrazovky.
 * @param frames Počet snímků.
 */
static void dd_hover(float x, float y, int frames)
{
    ImGui::GetIO().AddMousePosEvent(x, y);
    dd_frames(frames);
}

/**
 * @brief Najede myší na střed prvku se značkou ui_test_mark().
 * @param mark   Jméno značky.
 * @param frames Počet snímků.
 */
static void dd_hover_mark(const char *mark, int frames)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    dd_hover((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f, frames);
}

/**
 * @brief Ukáže kurzor navigace klávesnicí na položce nabídky (jako po výběru šipkami).
 *
 * Najetí myší dá položce nabídky kurzor navigace, ale skrytý; Enter pak
 * položku neaktivuje. Šipky dolů (nabídka se cyklí) kurzor ukážou a dojdou
 * na položku @p target.
 *
 * @param target ID položky (z najetí myší).
 */
static void dd_nav_show_cursor_on(ImGuiID target)
{
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, (int)target, "a menu item is hovered");
    for (int i = 0; i < 12 && !(GImGui->NavId == target && GImGui->NavCursorVisible); i++)
        dd_key(ImGuiKey_DownArrow);
    TEST_ASSERT_TRUE_MESSAGE(GImGui->NavId == target && GImGui->NavCursorVisible, "the keyboard cursor is on the menu item");
}

/**
 * @brief V1: Enter, který potvrdí položku nabídky, neotevře v témže snímku Inline Assembler výpisu.
 *
 * Navigace ImGui položku Enterem aktivuje a nabídka se zavře dřív, než
 * se výpis kreslí; výpis pak týž stisk vzal za Enter ve výpisu (zkoušky
 * po S8: Show in > Disassembly #3 z okna #2 a Windows > Bus Map v okně
 * Debugger otevřely i modál Inline Assembler).
 */
static void test_enter_from_menu_not_in_listing(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);

    /* a) kontextová nabídka okna #2: Show in > Disassembly #3 Enterem */
    dd_open_extra(2, 0x1000);
    dd_focus_window(DD_WIN2);
    DbgDisasmViewTestInfo i2 = dd_info(2);
    dd_click_at(i2.list_row0[0] + 60.0f, (i2.list_row0[1] + i2.list_row0[3]) * 0.5f, 1, false);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel), "the row context menu is open");
    dd_hover_mark("dasm.ctx_show_in", 12);   /* podnabídka se otevře najetím (0,30 s) */
    dd_hover_mark("dasm.ctx_show_in_3", 4);  /* položka pod myší dostane kurzor navigace (menu) */
    dd_nav_show_cursor_on(GImGui->HoveredId);
    s_iasm_calls = 0;
    dd_key(ImGuiKey_Enter);
    dd_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDisasmExtraWindow[1], "Enter on Show in > Disassembly #3 opens Disassembly #3");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_iasm_calls, "the Enter that chose Show in > Disassembly #3 must not open the inline assembler");
    dd_mouse_away();
    memset(s_gui.showDisasmExtraWindow, 0, sizeof(s_gui.showDisasmExtraWindow));
    dd_frames(2);

    /* b) nabídková lišta nad hlavním výpisem (okno Debugger: Windows > Bus Map) */
    s_draw_main = true;
    s_main_menubar = true;
    s_menu_item_calls = 0;
    dd_frames(4);
    DbgDisasmViewTestInfo mn;
    dbg_disasm_view_test_info(dbg_disasm_view_get_main(), &mn);
    dd_click_rect(mn.list_row0, "row 0 of the main listing");
    {
        const ImVec4 r = ui_test_rect("dd.menu_tools");
        TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, "the Tools menu");
        dd_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f, 0, false);
    }
    dd_hover_mark("dd.menu_do", 4);
    dd_nav_show_cursor_on(GImGui->HoveredId);
    s_iasm_calls = 0;
    dd_key(ImGuiKey_Enter);
    dd_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_menu_item_calls, "Enter chose Tools > Do");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_iasm_calls, "the Enter that chose a menu item must not open the inline assembler of the listing");

    /* Enter ve výpisu dál otevírá Inline Assembler */
    dd_mouse_away();
    dd_click_rect(mn.list_row0, "row 0 of the main listing");
    dd_key(ImGuiKey_Enter);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_iasm_calls, "Enter in the listing still opens the inline assembler");
    s_main_menubar = false;
    s_draw_main = false;
    dd_context_destroy(ctx);
}

/**
 * @brief V2: nad mnemonikou řádku historie je bublina registrů, obecná bublina historie ji nepřebije.
 *
 * Obecná bublina okna historie (SetTooltip() s OverridePrevious) dřív po
 * zpoždění vždy skryla bublinu registrů kreslenou v témže snímku. Nad
 * prázdnou částí okna historie obecná bublina zůstává.
 */
static void test_history_register_tooltip_wins(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    g_emulator.paused = true;
    s_draw_main = true;
    dd_frames(4);
    DbgDisasmViewTestInfo mn;
    dbg_disasm_view_test_info(dbg_disasm_view_get_main(), &mn);
    TEST_ASSERT_TRUE_MESSAGE(mn.hist_mnem_last[2] > mn.hist_mnem_last[0], "the history has a last row");
    dd_hover((mn.hist_mnem_last[0] + mn.hist_mnem_last[2]) * 0.5f, (mn.hist_mnem_last[1] + mn.hist_mnem_last[3]) * 0.5f, 30);
    dbg_disasm_view_test_info(dbg_disasm_view_get_main(), &mn);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, mn.hist_tip_kind, "over a history mnemonic the register tooltip stays (not the general one)");

    /* prázdná část okna historie vpravo od sloupců: obecná bublina */
    dd_hover(mn.view_right - 30.0f, (mn.hist_mnem_last[1] + mn.hist_mnem_last[3]) * 0.5f, 30);
    dbg_disasm_view_test_info(dbg_disasm_view_get_main(), &mn);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, mn.hist_tip_kind, "over the empty part of the history the general tooltip shows");
    s_draw_main = false;
    dd_context_destroy(ctx);
}

/**
 * @brief K7: klik a pravý klik na řádek hlavního výpisu za běhu emulace s Follow PC.
 *
 * Zkouška po S8 (showin 09, 11) viděla, že klik do výpisu okna Debugger za
 * běhu nereagoval. Kód klik za běhu zpracovává: vypne Follow PC a vybere
 * řádek; pravý klik otevře nabídku řádku. Test to ověří bez okna systému.
 */
static void test_click_while_running(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    g_mzarch_main.cpu->pc = 0x0100;
    g_emulator.paused = false;
    s_draw_main = true;
    dd_frames(4);
    DisassembledView *v = dbg_disasm_view_get_main();
    dbg_disasm_view_set_follow_pc(v, true);
    dd_frames(3);
    DbgDisasmViewTestInfo mn;
    dbg_disasm_view_test_info(v, &mn);
    const float x = mn.list_row0[0] + 60.0f;
    const float y = (mn.list_row0[1] + mn.list_row0[3]) * 0.5f + 3.0f * mn.list_row_h;
    dd_click_at(x, y, 0, true);
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_follow_pc(v), "a click on a row while running turns Follow PC off");
    dbg_disasm_view_set_follow_pc(v, true);
    dd_frames(2);
    dd_click_at(x, y, 1, false);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel),
                             "a right click on a row while running opens the row menu");
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_follow_pc(v), "a right click on a row while running turns Follow PC off");
    dd_key(ImGuiKey_Escape);
    g_emulator.paused = true;
    s_draw_main = false;
    dd_context_destroy(ctx);
}

/**
 * @brief S9 Z1 (V3): v nabídkové vrstvě navigace ImGui (Alt, Esc z nabídky) šipky a Enter výpis neovládají.
 *
 * Zkouška po 12e (settings 09, 10): navigační kroužek byl v nabídkové
 * vrstvě okna Debugger (lišta File / Windows / Emulation / Settings, křížek
 * titulku) a šipka dolů posunula zároveň navigaci v liště i výběr výpisu.
 * Stav nabídkové vrstvy test navodí klikem na nabídku lišty, Esc a stiskem
 * samotného Alt (bez okna systému Esc navigaci vrátí do hlavní vrstvy, Alt
 * ji přepne do nabídkové jako ve skutečném okně). Po kliknutí do
 * výpisu klávesy výpisu zase platí; po výběru položky nabídky myší také
 * (zavření nabídky vrací navigaci do hlavní vrstvy).
 */
static void test_menu_layer_keys_not_in_listing(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    g_emulator.paused = true;
    s_draw_main = true;
    s_main_menubar = true;
    dd_frames(4);
    DisassembledView *v = dbg_disasm_view_get_main();
    DbgDisasmViewTestInfo mn;
    dbg_disasm_view_test_info(v, &mn);
    dd_click_rect(mn.list_row0, "row 0 of the main listing");
    const uint16_t sel0 = dbg_disasm_view_get_selected_addr(v);
    const uint16_t focus0 = dbg_disasm_view_get_focus_addr(v);
    dd_key(ImGuiKey_DownArrow);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_selected_addr(v) != sel0, "Down after a click into the listing moves the selection");
    dd_key(ImGuiKey_UpArrow);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(sel0, dbg_disasm_view_get_selected_addr(v), "Up moves the selection back");

    /* nabídka lišty otevřená myší a zavřená Esc: navigace zůstane v nabídkové vrstvě */
    const ImVec4 tools = ui_test_rect("dd.menu_tools");
    TEST_ASSERT_TRUE_MESSAGE(tools.z > tools.x, "the Tools menu");
    dd_click_at((tools.x + tools.z) * 0.5f, (tools.y + tools.w) * 0.5f, 0, true);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel), "a click opens the Tools menu");
    dd_key(ImGuiKey_Escape);
    dd_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel), "Esc closes the Tools menu");
    if (GImGui->NavLayer != ImGuiNavLayer_Menu) {
        /* stisk a puštění samotného Alt přepne navigaci do nabídkové vrstvy (imgui.cpp, windowing_toggle_keys) */
        ImGuiIO &io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Alt, true);
        io.AddKeyEvent(ImGuiKey_LeftAlt, true);
        dd_frame();
        io.AddKeyEvent(ImGuiKey_LeftAlt, false);
        io.AddKeyEvent(ImGuiMod_Alt, false);
        dd_frames(2);
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(ImGuiNavLayer_Menu, GImGui->NavLayer, "the ImGui navigation is in the menu layer (precondition)");

    /* šipka nahoru: navigace z položky Tools na křížek titulku (obě v nabídkové vrstvě), nabídka se neotevře */
    s_iasm_calls = 0;
    dd_key(ImGuiKey_UpArrow);
    TEST_ASSERT_FALSE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel), "Up in the menu layer opens no menu");
    TEST_ASSERT_EQUAL_INT_MESSAGE(ImGuiNavLayer_Menu, GImGui->NavLayer, "after Up the navigation is still in the menu layer");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(sel0, dbg_disasm_view_get_selected_addr(v), "Up in the menu layer must not move the listing selection");
    /* šipka dolů z křížku na Tools (zkouška settings 10) */
    dd_key(ImGuiKey_DownArrow);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(sel0, dbg_disasm_view_get_selected_addr(v),
                                    "Down in the menu layer of the navigation must not move the listing selection");
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        dd_key(ImGuiKey_Escape); /* šipka dolů na položce lišty nabídku otevřela (navigace ImGui) */
        dd_frames(2);
    }
    /* Enter v nabídkové vrstvě patří liště (otevře nabídku), ne výpisu.
     * PgUp / PgDn / Home / End vrací navigaci do hlavní vrstvy už ImGui
     * (imgui.cpp NavUpdatePageUpPageDown()), výpis je pak bere jako jindy. */
    if (GImGui->NavLayer == ImGuiNavLayer_Menu && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        dd_key(ImGuiKey_Enter);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(focus0, dbg_disasm_view_get_focus_addr(v), "Enter in the menu layer does not move the listing");
    }
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        dd_key(ImGuiKey_Escape);
        dd_frames(2);
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_iasm_calls, "keys in the menu layer do not open the inline assembler");

    /* klik do výpisu: klávesy výpisu zase platí */
    dd_click_rect(mn.list_row0, "row 0 of the main listing");
    TEST_ASSERT_EQUAL_INT_MESSAGE(ImGuiNavLayer_Main, GImGui->NavLayer, "a click into the listing returns the navigation to the main layer");
    dd_key(ImGuiKey_DownArrow);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_selected_addr(v) != sel0, "after a click into the listing Down moves the selection again");
    dd_key(ImGuiKey_UpArrow);

    /* položka nabídky vybraná myší: zavření nabídky vrátí navigaci do hlavní vrstvy, klávesy výpisu platí bez dalšího kliknutí */
    dd_click_at((tools.x + tools.z) * 0.5f, (tools.y + tools.w) * 0.5f, 0, false);
    const ImVec4 item = ui_test_rect("dd.menu_do");
    TEST_ASSERT_TRUE_MESSAGE(item.z > item.x, "the item Tools > Do");
    s_menu_item_calls = 0;
    dd_click_at((item.x + item.z) * 0.5f, (item.y + item.w) * 0.5f, 0, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_menu_item_calls, "a click chose Tools > Do");
    dd_key(ImGuiKey_DownArrow);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_selected_addr(v) != sel0,
                             "after a menu item chosen by the mouse Down moves the listing selection without another click");
    s_main_menubar = false;
    s_draw_main = false;
    dd_context_destroy(ctx);
}

/**
 * @brief Vypíše do zprávy, kde je navigační kurzor ImGui (ID, viditelnost, okno, vrstva).
 * @param buf Cíl. @param n Velikost. @param what Popis kroku.
 */
static void dd_nav_state(char *buf, size_t n, const char *what)
{
    snprintf(buf, n, "%s (NavId 0x%08X, cursor visible %d, window %s, layer %d)", what, (unsigned)GImGui->NavId,
             (int)GImGui->NavCursorVisible, GImGui->NavWindow ? GImGui->NavWindow->Name : "-", (int)GImGui->NavLayer);
}

/** @brief Je otevřený nějaký popup (nabídka, modál)? */
static bool dd_any_popup(void)
{
    return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

/** @brief Je otevřený zástupný modál Inline Assembleru (mimo snímek, podle zásobníku popupů)? */
static bool dd_iasm_stand_in_open(void)
{
    for (const ImGuiPopupData &p : GImGui->OpenPopupStack)
        if (p.Window && strstr(p.Window->Name, "###dd_iasm")) return true;
    return false;
}

/**
 * @brief Otevře hostitele hlavního výpisu složeného jako okno Debugger (S10 Z1).
 *
 * Nabídková lišta, skutečná lišta ikon a skutečný výpis jako
 * debugger_window.cpp; okno dostane fokus při otevření (SetNextWindowFocus()
 * jako focus_on_open okna Debugger), do výpisu se neklikne. Test
 * ui-d12e-debugger má místo výpisu stub s polem přímo v okně, které samo
 * dodá kandidáta výchozího fokusu navigace; skutečný výpis je celý ve
 * vnořeném okně. Emulace stojí, stub Inline Assembleru otevírá zástupný modál.
 *
 * @param row_x Vrátí vodorovnou souřadnici bodu ve třetím řádku výpisu.
 * @param row_y Vrátí svislou souřadnici téhož bodu.
 */
static void dd_debugger_host_open(float *row_x, float *row_y)
{
    g_emulator.paused = true;
    s_draw_main = true;
    s_main_menubar = true;
    s_main_iconbar = true;
    s_iasm_stand_in = true;
    s_main_focus_next = true;
    dd_frames(4);
    DbgDisasmViewTestInfo mn;
    dbg_disasm_view_test_info(dbg_disasm_view_get_main(), &mn);
    *row_x = mn.list_row0[0] + 60.0f;
    *row_y = (mn.list_row0[1] + mn.list_row0[3]) * 0.5f + 2.0f * mn.list_row_h;
}

/** @brief Zavře hostitele z dd_debugger_host_open(). */
static void dd_debugger_host_close(void)
{
    s_iasm_stand_in = false;
    s_main_iconbar = false;
    s_main_menubar = false;
    s_draw_main = false;
}

/**
 * @brief S10 Z1 (V4): po výběru položky nabídky řádku šipkami a Enterem Space nerozběhne emulaci.
 *
 * Zkouška focusto po S9 (snímek 06) viděla po výběru položky nabídky řádku
 * šipkami a Enterem navigační rámeček ImGui a bublinu na tlačítku Continue
 * lišty ikon; Space (aktivace navigace ImGui) by Continue stiskl.
 */
static void test_space_after_row_menu_does_not_continue(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    float row_x = 0.0f, row_y = 0.0f;
    dd_debugger_host_open(&row_x, &row_y);
    char msg[320];

    /* nabídka řádku otevřená pravým klikem, dvě šipky a Enter (focusto 02 až 06) */
    dd_click_at(row_x, row_y, 1, false);
    TEST_ASSERT_TRUE_MESSAGE(dd_any_popup(), "a right click on a row opens the row menu");
    dd_key(ImGuiKey_DownArrow);
    dd_key(ImGuiKey_DownArrow);
    TEST_ASSERT_TRUE_MESSAGE(GImGui->NavCursorVisible, "the arrows show the keyboard cursor in the row menu");
    s_iasm_calls = 0;
    dd_key(ImGuiKey_Enter);
    dd_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(dd_any_popup(), "Enter chose a row menu item and closed the menu");
    dd_mouse_away();
    dd_nav_state(msg, sizeof(msg), "after Enter chose a row menu item, Space must not continue the emulation");
    s_run_calls = 0;
    dd_key(ImGuiKey_Space);
    dd_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_run_calls, msg);
    dd_debugger_host_close();
    dd_context_destroy(ctx);
}

/**
 * @brief S10 Z1 (V4): po Esc v Inline Assembleru, ve kterém chodila navigace šipkami, Space nerozběhne emulaci.
 *
 * Zkouška focusto po S9 (snímky 08 až 13): Enter ve výpisu otevřel Inline
 * Assembler, šipky přešly po prvcích modálu, Esc ho zavřel a navigační
 * rámeček skončil na tlačítku Continue.
 */
static void test_space_after_iasm_esc_does_not_continue(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    float row_x = 0.0f, row_y = 0.0f;
    dd_debugger_host_open(&row_x, &row_y);
    char msg[320];

    /* Enter ve výpisu (okno má fokus z otevření) otevře Inline Assembler */
    s_iasm_calls = 0;
    dd_key(ImGuiKey_Enter);
    dd_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_iasm_calls, "Enter in the listing opens the inline assembler");
    TEST_ASSERT_TRUE_MESSAGE(dd_iasm_stand_in_open(), "the stand-in inline assembler modal is open");
    /* šipky z pole instrukce na prvky modálu, Esc */
    dd_key(ImGuiKey_DownArrow);
    dd_key(ImGuiKey_DownArrow);
    dd_key(ImGuiKey_Escape);
    dd_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(dd_any_popup(), "Esc closed the inline assembler");
    dd_nav_state(msg, sizeof(msg), "after Esc closed the inline assembler, Space must not continue the emulation");
    s_run_calls = 0;
    dd_key(ImGuiKey_Space);
    dd_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_run_calls, msg);
    dd_debugger_host_close();
    dd_context_destroy(ctx);
}

/**
 * @brief Je navigační kurzor ImGui na prvku se značkou ui_test_mark() (podle obdélníku)?
 * @param mark Jméno značky.
 * @return true = kurzor je v hlavní vrstvě na prvku se stejným obdélníkem.
 */
static bool dd_nav_on_mark(const char *mark)
{
    ImGuiWindow *w = GImGui->NavWindow;
    if (!w || GImGui->NavId == 0 || GImGui->NavLayer != ImGuiNavLayer_Main) return false;
    const ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[ImGuiNavLayer_Main]);
    const ImVec4 m = ui_test_rect(mark);
    return fabsf(r.Min.x - m.x) < 1.0f && fabsf(r.Min.y - m.y) < 1.0f && fabsf(r.Max.x - m.z) < 1.0f && fabsf(r.Max.y - m.w) < 1.0f;
}

/**
 * @brief S10 Z1: Tab dál dojde na tlačítka lišty ikon a Space je pak stiskne.
 *
 * Oprava V4 ruší jen náhradní výchozí fokus navigace (první tlačítko lišty
 * jako jediný kandidát), tlačítka z navigace klávesnicí nevyřazuje.
 */
static void test_tab_reaches_toolbar(void)
{
    ImGuiContext *ctx = dd_context_create(1.0f);
    float row_x = 0.0f, row_y = 0.0f;
    dd_debugger_host_open(&row_x, &row_y);
    for (int i = 0; i < 16; i++) {
        dd_key(ImGuiKey_Tab);
        if (dd_nav_on_mark("dbg.tb_continue") && GImGui->NavCursorVisible) break;
    }
    TEST_ASSERT_TRUE_MESSAGE(dd_nav_on_mark("dbg.tb_continue"), "Tab reaches the Continue button of the toolbar");
    TEST_ASSERT_TRUE_MESSAGE(GImGui->NavCursorVisible, "Tab shows the keyboard cursor");
    s_run_calls = 0;
    dd_key(ImGuiKey_Space);
    dd_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_calls, "Space on Continue reached by Tab continues the emulation");
    dd_debugger_host_close();
    dd_context_destroy(ctx);
}

/* ================================================================
 * Volby oken se ukládají do INI (L1 Y1)
 * ================================================================ */

/**
 * @brief Založí kořen konfigurace se sekcí [DEBUGGER] a klíči oken Disassembly jako ui_debugger_cfg_init().
 * @param ini  Cesta INI (UTF-8); ukazatel si kořen drží.
 * @param load true = načíst hodnoty z INI; false = jen výchozí hodnoty.
 * @return Kořen (uvolnit cfgroot_destroy()); hodnoty jsou přenesené do stavu oken.
 */
static st_CFGROOT *dd_cfg_root(const char *ini, bool load)
{
    st_CFGROOT *root = cfgroot_new(ini);
    st_CFGMODULE *m = cfgroot_open_module(root, (char *)"DEBUGGER", CFGOWNER_UI);
    dbg_disassembled_register_cfg(m);
    dbg_extra_disasm_register_cfg(m);
    if (load) TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cfgmodule_parse(m));
    cfgmodule_propagate(m);
    return root;
}

/**
 * @brief Hodnota klíče sekce [DEBUGGER] v uloženém INI.
 * @param ini Cesta INI.
 * @param key Klíč.
 * @return Hodnota (číslo v zápisu jazyka C), nebo -1, když klíč chybí.
 */
static long dd_cfg_ini_value(const char *ini, const char *key)
{
    GKeyFile *kf = g_key_file_new();
    long v = -1;
    if (g_key_file_load_from_file(kf, ini, G_KEY_FILE_NONE, NULL)) {
        gchar *s = g_key_file_get_string(kf, "DEBUGGER", key, NULL);
        if (s) v = strtol(s, NULL, 0);
        g_free(s);
    }
    g_key_file_free(kf);
    return v;
}

/**
 * @brief Volby změněné v oknech Disassembly se uloží do INI a po novém načtení se vrátí.
 *
 * Klíče registruje ui_debugger_cfg_init() do sekce [DEBUGGER] (dřív se
 * neregistrovaly vůbec a volby se mezi běhy ztrácely). Test: výchozí stav,
 * klik na přepínač T-states v hlavním okně a v okně #2, Follow PC v hlavním
 * okně a v okně #3, adresa okna #2; uložení; návrat stavu oken k výchozím
 * hodnotám (INI bez klíčů); načtení uloženého INI vrátí změněné hodnoty.
 */
static void test_options_saved_to_ini_and_restored(void)
{
    gchar *dir = g_dir_make_tmp("mz_d12d_disasm_cfg_XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    gchar *ini = g_build_filename(dir, "emu.ini", NULL);
    gchar *ini_none = g_build_filename(dir, "none.ini", NULL);

    /* 1. start bez INI: výchozí hodnoty */
    st_CFGROOT *root = dd_cfg_root(ini, false);
    dbg_disassembled_test_reapply_persisted();
    ImGuiContext *ctx = dd_context_create(1.0f);
    s_draw_main = true;
    s_gui.showDisasmExtraWindow[0] = true;
    s_gui.showDisasmExtraWindow[1] = true;
    dd_frames(3);
    DisassembledView *main = dbg_disasm_view_get_main();
    TEST_ASSERT_NOT_NULL(main);
    TEST_ASSERT_NOT_NULL(dbg_extra_disasm_get_view(2));
    TEST_ASSERT_NOT_NULL(dbg_extra_disasm_get_view(3));
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_follow_pc(main), "main window: Follow PC is on by default");
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_show_tstates(main), "main window: T-states is off by default");
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_show_tstates(dbg_extra_disasm_get_view(2)), "#2: T-states is off by default");
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_follow_pc(dbg_extra_disasm_get_view(3)), "#3: Follow PC is off by default");

    /* 2. změny v oknech: kliky na přepínače hlavičky, adresa okna #2 */
    DbgDisasmViewTestInfo in;
    dbg_disasm_view_test_info(main, &in);
    dd_click_rect(in.header_tstates, "main window: the T-states toggle");
    dbg_disasm_view_test_info(main, &in);
    dd_click_rect(in.header_follow, "main window: the Follow PC toggle");
    in = dd_info(2);
    dd_click_rect(in.header_tstates, "#2: the T-states toggle");
    dbg_disasm_view_set_focus_addr(dbg_extra_disasm_get_view(2), 0x1234);
    in = dd_info(3);
    dd_click_rect(in.header_follow, "#3: the Follow PC toggle");
    dd_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_show_tstates(main), "main window: the click turns T-states on");
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_follow_pc(main), "main window: the click turns Follow PC off");
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_show_tstates(dbg_extra_disasm_get_view(2)), "#2: the click turns T-states on");
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_follow_pc(dbg_extra_disasm_get_view(3)), "#3: the click turns Follow PC on");
    TEST_ASSERT_EQUAL_HEX16(0x1234, dbg_disasm_view_get_focus_addr(dbg_extra_disasm_get_view(2)));

    /* 3. uložení: INI nese změněné hodnoty */
    cfgroot_save(root);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dd_cfg_ini_value(ini, "disasm_main_show_tstates"), "saved disasm_main_show_tstates");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dd_cfg_ini_value(ini, "disasm_main_follow_pc"), "saved disasm_main_follow_pc");
    TEST_ASSERT_EQUAL_INT_MESSAGE(3, dd_cfg_ini_value(ini, "disasm_main_history_rows"), "saved disasm_main_history_rows");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dd_cfg_ini_value(ini, "disasm_extra2_show_tstates"), "saved disasm_extra2_show_tstates");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dd_cfg_ini_value(ini, "disasm_extra2_follow_pc"), "saved disasm_extra2_follow_pc");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0x1234, dd_cfg_ini_value(ini, "disasm_extra2_focus"), "saved disasm_extra2_focus");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dd_cfg_ini_value(ini, "disasm_extra3_follow_pc"), "saved disasm_extra3_follow_pc");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dd_cfg_ini_value(ini, "disasm_extra3_show_tstates"), "saved disasm_extra3_show_tstates");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dd_cfg_ini_value(ini, "disasm_extra5_show_tstates"), "saved disasm_extra5_show_tstates");
    cfgroot_destroy(root);

    /* 4. nový start bez INI: okna jsou zpět ve výchozím stavu (hodnoty z kroku 2 nezůstaly jen v paměti) */
    s_gui.showDisasmExtraWindow[0] = false;
    s_gui.showDisasmExtraWindow[1] = false;
    dd_frames(2);
    TEST_ASSERT_NULL(dbg_extra_disasm_get_view(2));
    root = dd_cfg_root(ini_none, false);
    dbg_disassembled_test_reapply_persisted();
    s_gui.showDisasmExtraWindow[0] = true;
    s_gui.showDisasmExtraWindow[1] = true;
    dd_frames(3);
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_follow_pc(main), "start without the INI: main window Follow PC on");
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_show_tstates(main), "start without the INI: main window T-states off");
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_show_tstates(dbg_extra_disasm_get_view(2)), "start without the INI: #2 T-states off");
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_follow_pc(dbg_extra_disasm_get_view(3)), "start without the INI: #3 Follow PC off");
    cfgroot_destroy(root);

    /* 5. nový start s uloženým INI: změněné hodnoty jsou zpět v oknech */
    s_gui.showDisasmExtraWindow[0] = false;
    s_gui.showDisasmExtraWindow[1] = false;
    dd_frames(2);
    root = dd_cfg_root(ini, true);
    dbg_disassembled_test_reapply_persisted();
    s_gui.showDisasmExtraWindow[0] = true;
    s_gui.showDisasmExtraWindow[1] = true;
    dd_frames(3);
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_follow_pc(main), "start with the saved INI: main window Follow PC off");
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_show_tstates(main), "start with the saved INI: main window T-states on");
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_show_tstates(dbg_extra_disasm_get_view(2)), "start with the saved INI: #2 T-states on");
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_follow_pc(dbg_extra_disasm_get_view(2)), "start with the saved INI: #2 Follow PC off");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1234, dbg_disasm_view_get_focus_addr(dbg_extra_disasm_get_view(2)),
                                    "start with the saved INI: #2 address");
    TEST_ASSERT_TRUE_MESSAGE(dbg_disasm_view_get_follow_pc(dbg_extra_disasm_get_view(3)), "start with the saved INI: #3 Follow PC on");
    cfgroot_destroy(root);

    /* úklid: okna zavřít a stav vrátit k výchozím hodnotám pro další testy */
    s_gui.showDisasmExtraWindow[0] = false;
    s_gui.showDisasmExtraWindow[1] = false;
    dd_frames(2);
    root = dd_cfg_root(ini_none, false);
    dbg_disassembled_test_reapply_persisted();
    dd_frames(2);
    cfgroot_destroy(root);
    s_draw_main = false;
    dd_frames(1);
    dd_context_destroy(ctx);
    g_remove(ini);
    g_rmdir(dir);
    g_free(ini_none);
    g_free(ini);
    g_free(dir);
}

static void test_d12d_marks_report(void)
{
    const char *env = getenv("MZTEST_D12D_MARKS");
    if (!env || atoi(env) == 0) TEST_IGNORE_MESSAGE("set MZTEST_D12D_MARKS=1 to print the coordinates");
    ImGuiContext *ctx = dd_context_create(1.0f);
    dd_open_extra(2, 0x0000);
    dd_frames(2);
    ImGuiWindow *w = ImGui::FindWindowByName(DD_WIN2);
    TEST_ASSERT_NOT_NULL(w);
    const ImVec4 s = ui_test_rect("dasm.slider");
    printf("WINDOW %d x %d\n", (int)w->Size.x, (int)w->Size.y);
    printf("MARK dasm.slider x %.1f..%.1f y %.1f..%.1f center %d,%d\n", s.x - w->Pos.x, s.z - w->Pos.x, s.y - w->Pos.y,
           s.w - w->Pos.y, (int)((s.x + s.z) * 0.5f - w->Pos.x), (int)((s.y + s.w) * 0.5f - w->Pos.y));
    /* prvky hlavičky (S12 Z3; smoke_s12.ps1): pole adresy, ikonové přepínače Follow PC a T-states, první řádek výpisu */
    const DbgDisasmViewTestInfo in = dd_info(2);
    const struct { const char *name; const float *r; } hdr[] = {{"dasm.header_field", in.header_field},
                                                                 {"dasm.header_follow", in.header_follow},
                                                                 {"dasm.header_tstates", in.header_tstates},
                                                                 {"dasm.list_row0", in.list_row0}};
    for (const auto &h : hdr)
        printf("MARK %s x %.1f..%.1f y %.1f..%.1f center %d,%d\n", h.name, h.r[0] - w->Pos.x, h.r[2] - w->Pos.x, h.r[1] - w->Pos.y,
               h.r[3] - w->Pos.y, (int)((h.r[0] + h.r[2]) * 0.5f - w->Pos.x), (int)((h.r[1] + h.r[3]) * 0.5f - w->Pos.y));
    dd_context_destroy(ctx);
}

/* ================================================================
 * Rámec Unity
 * ================================================================ */

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    memset(&s_gui, 0, sizeof(s_gui));
    memset(&g_bpt_ui, 0, sizeof(g_bpt_ui));
    s_step_into_calls = s_step_over_calls = s_run_calls = s_pause_calls = s_run_to_calls = 0;
    s_global_alt_p = 0;
    s_iasm_calls = 0;
    s_draw_main = false;
    s_draw_other = false;
    s_main_menubar = false;
    s_main_iconbar = false;
    s_iasm_stand_in = false;
    s_iasm_stand_in_request = false;
    s_menu_item_calls = 0;
    s_main_size = ImVec2(700.0f, 900.0f);
    g_emulator.paused = true;
    ui_window_set_global_shortcuts(NULL);
}

/** @brief Úklid po testu (rozhraní Unity): zavře okna #N a zruší kontext, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) {
        memset(s_gui.showDisasmExtraWindow, 0, sizeof(s_gui.showDisasmExtraWindow));
        s_draw_main = false;
        dd_frames(1);
        dd_context_destroy(ImGui::GetCurrentContext());
    }
    ui_scale_set_monitor(1.0f);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    /* běh v jiném jazyce (registrace ui-d12d-disasm-de): jen test šířky hlavičky */
    const char *tl = getenv("MZ_D12D_TEST_LANG");
    if (tl && *tl) {
        static char lang_env[64];
        snprintf(lang_env, sizeof(lang_env), "LANGUAGE=%s", tl);
        putenv(lang_env);
        setlocale(LC_ALL, "");
        if (MZTEST_LOCALE_DIR[0]) {
            bindtextdomain(I18N_TEXTDOMAIN, MZTEST_LOCALE_DIR);
            bind_textdomain_codeset(I18N_TEXTDOMAIN, "UTF-8");
            textdomain(I18N_TEXTDOMAIN);
        }
        UNITY_BEGIN();
        RUN_TEST(test_header_fits_default_width);
        RUN_TEST(test_header_icon_toggles_and_width);
        RUN_TEST(test_header_toggle_tooltip_names_state);
        return UNITY_END();
    }

    UNITY_BEGIN();
    RUN_TEST(test_slider_drives_focus_and_holds_follow_pc);
    RUN_TEST(test_follow_pc_on_in_pause_jumps_to_pc);
    RUN_TEST(test_list_font_ratio_in_every_scale);
    RUN_TEST(test_header_fits_default_width);
    RUN_TEST(test_header_icon_toggles_and_width);
    RUN_TEST(test_header_toggle_tooltip_names_state);
    RUN_TEST(test_history_rows_whole);
    RUN_TEST(test_bpt_names_readable);
    RUN_TEST(test_navigation_unified);
    RUN_TEST(test_listing_keys_not_doubled_by_imgui_nav);
    RUN_TEST(test_extra_window_keys);
    RUN_TEST(test_extra_window_follows_pc_after_step_in_pause);
    RUN_TEST(test_two_extra_windows_independent);
    RUN_TEST(test_enter_from_menu_not_in_listing);
    RUN_TEST(test_history_register_tooltip_wins);
    RUN_TEST(test_click_while_running);
    RUN_TEST(test_menu_layer_keys_not_in_listing);
    RUN_TEST(test_space_after_row_menu_does_not_continue);
    RUN_TEST(test_space_after_iasm_esc_does_not_continue);
    RUN_TEST(test_tab_reaches_toolbar);
    RUN_TEST(test_options_saved_to_ini_and_restored);
    RUN_TEST(test_d12d_marks_report);
    return UNITY_END();
}
