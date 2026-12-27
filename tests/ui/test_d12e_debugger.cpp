/**
 * @file   test_d12e_debugger.cpp
 * @brief  Testy okna Debugger po přestavbě (krok 12e) bez okna systému.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui. Okno Debugger je skutečné
 * (debugger_window.cpp s nabídkovou lištou dbg_topmenu.cpp, nabídkou Windows
 * z menu_debugger.cpp a lištou ikon dbg_iconbar.cpp), modály Inline
 * Assembler (dbg_inline_asm.cpp, překlad instrukce skutečným jádrem) a Focus
 * To (dbg_focus_to.cpp) také. Výpis Disassembly nahrazuje stub s polem adresy
 * a kontextovou nabídkou (výpis zkouší ui-d12d-disasm). Příkazy dbgapi oken
 * (dbg_ui_*()) nahrazují stuby, které počítají volání; fronta dbgapi má
 * napodobené emu vlákno nad skutečným jádrem (File > Load MZF into RAM).
 *
 * Proměnná prostředí MZTEST_D12E_MARKS=1 vypíše souřadnice prvků okna při
 * měřítku 1,0 pro skript zkoušky myší (tools/smoke_d12e.ps1).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
#include "emulator/emulator.h"
}

#include "debugger/debugger.h"
#include "debugger/trace/cputrack.h"
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/dbgapi_emu.h"
#include "emulator/debugger/dbgapi_ui.h"
#include "mzarch/mzarch.h"
#include "mzarch/mz800/memory/mz800_memory.h"
#include "libs/cpu-z80/z80.h"
#include "ui-imgui/bootstrap/images.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/debugger_window.h"
#include "ui-imgui/debugger/menu/dbg_load_mzf.h"
#include "ui-imgui/debugger/menu/dbg_topmenu.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/sections/dbg_focus_to.h"
#include "ui-imgui/debugger/sections/dbg_inline_asm.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/main_window_focus.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/** @brief Okno Debugger (debugger_window.cpp). */
extern "C" void imgui_debugger_window(bool *p_open);

/** @brief Stabilní ID okna Debugger v sestavě MZ-800 (dřívější jméno okna; FindWindowByName() ho najde i s přeloženým titulkem). */
#define DE_DEBUGGER_ID "MZ-800 Debugger - Disassembly #1"

/* ================================================================
 * Stuby příkazů dbgapi a ostatních oken
 * ================================================================ */

/** @brief Počty volání stubů řízení emulace a dalších příkazů. */
static int s_step_into_calls = 0, s_step_over_calls = 0, s_run_calls = 0, s_pause_calls = 0, s_run_to_calls = 0;
static int s_refresh_calls = 0, s_recompute_calls = 0, s_mem_write_calls = 0;
/** @brief Kolikrát napodobené globální zkratky spustily Load Snapshot (Alt+F7) a Quick Save (Alt+F8). */
static int s_load_snapshot_calls = 0, s_quick_save_calls = 0;
/** @brief Cíl posledního Run to Cursor. */
static uint16_t s_run_to_addr = 0;
/** @brief Adresa a bajty posledního zápisu do paměti (Inline Assembler). */
static uint16_t s_mem_write_addr = 0;
static uint8_t s_mem_write_buf[8];
static uint16_t s_mem_write_len = 0;

extern "C" bool dbg_ui_step_into(void) { s_step_into_calls++; return true; }
extern "C" bool dbg_ui_step_over(void) { s_step_over_calls++; return true; }
/** @brief Počet volání Step Back a jeho dostupnost (krokování zpět, stub). */
static int s_step_back_calls = 0;
static bool s_step_back_ok = false;
extern "C" bool dbg_ui_step_back(void) { s_step_back_calls++; return true; }
extern "C" bool dbg_ui_step_back_available(const char **why)
{
    if (why) *why = s_step_back_ok ? "" : "disabled: works while a replay plays";
    return s_step_back_ok;
}
/* Historie kroku zpět (pruh v okně Debugger): osa v testu neběží, pruh se nekreslí. */
extern "C" uint32_t dbg_ui_history_go_to_end(void) { return 0; }
extern "C" bool dbg_ui_history_resume_live(void) { return false; }
extern "C" void imgui_replay_request(uint32_t seq) { (void)seq; }
extern "C" void snapshot_notification_show(const char *message, bool is_error) { (void)message; (void)is_error; }
extern "C" bool dbg_ui_history_drop_message(const st_REPLAY_HIST_STATUS *hs, char *buf, size_t size)
{
    (void)hs;
    (void)buf;
    (void)size;
    return false;
}
/* Zpětné krokování po úsecích a dopředný Step Out (klávesy F6 a Shift+F8/F6/F4). */
extern "C" bool dbg_ui_step_back_mode(int mode, uint16_t addr) { (void)mode; (void)addr; return true; }
extern "C" bool dbg_ui_step_back_goto(uint64_t step) { (void)step; return true; }
extern "C" int dbg_ui_step_out(void) { return 0; }
extern "C" bool dbg_ui_run(void) { s_run_calls++; return true; }
extern "C" bool dbg_ui_pause(void) { s_pause_calls++; return true; }
extern "C" bool dbg_ui_run_to(uint16_t addr) { s_run_to_addr = addr; s_run_to_calls++; return true; }
extern "C" bool dbg_ui_reset(void) { return true; }
extern "C" bool dbg_ui_pause_toggle(void) { return true; }
extern "C" bool dbg_ui_screen_refresh(void) { s_refresh_calls++; return true; }
extern "C" bool dbg_ui_debugger_state_recompute(void) { s_recompute_calls++; return true; }
extern "C" bool dbg_ui_mhmap_set_mode(int mode) { (void)mode; return true; }
/** @brief true = zápis a čtení paměti jdou přes frontu dbgapi do skutečného jádra (napodobené emu vlákno), false = jen počítadla. */
static bool s_mem_real = false;

/**
 * @brief Pošle příkaz paměti do skutečného jádra (DBGAPI_CMD_MEM_READ / _WRITE) přes napodobené emu vlákno.
 * @param cmd Příkaz. @param addr Adresa. @param buf Data (čtení je vyplní). @param len Počet bajtů.
 * @return true = jádro příkaz vykonalo.
 */
static bool de_mem_cmd(en_DBGAPI_CMD cmd, uint16_t addr, uint8_t *buf, uint16_t len)
{
    st_DBGAPI_MEM_PARAM p;
    memset(&p, 0, sizeof(p));
    p.addr = addr;
    p.len = len;
    p.buf = buf;
    return dbgapi_ui_submit_cmd_sync(&g_dbgapi_cmdrq_queue, cmd, &p, NULL, DBG_UI_DEFAULT_TIMEOUT_MS);
}

extern "C" bool dbg_ui_mem_write(uint16_t addr, const uint8_t *buf, uint16_t len)
{
    s_mem_write_calls++;
    s_mem_write_addr = addr;
    s_mem_write_len = len;
    memcpy(s_mem_write_buf, buf, len < sizeof(s_mem_write_buf) ? len : sizeof(s_mem_write_buf));
    if (s_mem_real) return de_mem_cmd(DBGAPI_CMD_MEM_WRITE, addr, (uint8_t *)buf, len);
    return true;
}

/** @brief Čtení paměti: se s_mem_real ze skutečného jádra, jinak poslední zapsaná data na téže adrese (paměť přijme vše). */
extern "C" bool dbg_ui_mem_read(uint16_t addr, uint8_t *buf, uint16_t len)
{
    if (!buf || len == 0) return false;
    if (s_mem_real) return de_mem_cmd(DBGAPI_CMD_MEM_READ, addr, buf, len);
    memset(buf, 0, len);
    if (addr == s_mem_write_addr) {
        size_t n = (len < s_mem_write_len) ? len : s_mem_write_len;
        if (n > sizeof(s_mem_write_buf)) n = sizeof(s_mem_write_buf);
        memcpy(buf, s_mem_write_buf, n);
    }
    return true;
}

/** @brief Obrázky ikon test nemá (dřívější lišta ikon kreslila bez nich textová tlačítka). */
extern "C" ui_glimage_t *imgui_images_get_image_by_name(const char *name) { (void)name; return NULL; }
/** @brief Přepnutí okna Memory Heatmap (v testu nic). */
extern "C" void mhmap_window_show_hide(void) {}
/** @brief Přepnutí okna Character Generator, které test nelinkuje (jen příznak okna). */
extern "C" void cg_window_toggle(void) { g_gui->showCgEditorWindow = !g_gui->showCgEditorWindow; }
/** @brief Přepnutí okna VRAM Viewer, které test nelinkuje. */
extern "C" void vram_viewer_window_toggle(void) { }

void imgui_filechooser_prepare_config(baseui_fchooser_category_t category, IGFD::FileDialogConfig &config)
{
    (void)category;
    (void)config;
}

/* --- výpis Disassembly: pole adresy a kontextová nabídka místo skutečného výpisu --- */

/** @brief Obsah napodobeného pole Address or symbol. */
static char s_addr_field[32] = "";
/** @brief Výška, kterou okno Debugger dalo výpisu v posledním snímku (px). */
static float s_section_h = 0.0f;

void dbg_disassembled_render(float section_height)
{
    s_section_h = section_height;
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputText("##de_addr", s_addr_field, sizeof(s_addr_field));
    ui_test_mark("de.addr");
    ImGui::BeginChild("##de_list", ImVec2(0.0f, section_height - ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders);
    ImGui::TextUnformatted("1200  LD A,00h");
    ImGui::EndChild();
}

void dbg_disassembled_frame_init(void) {}
float dbg_disasm_view_compute_default_width(bool include_table_extras) { (void)include_table_extras; return 434.0f; }
float dbg_disasm_view_compute_min_width(void) { return 360.0f; }
bool dbg_dasm_is_addr_visible(uint16_t addr) { (void)addr; return true; }
void dbg_disassembled_cpu_sync(struct st_DBG_FOCUS_SYNC *sync, bool first_open)
{
    (void)sync;
    (void)first_open;
}

/** @brief Napodobená instance hlavního výpisu (cíl Focus To). */
struct DisassembledView
{
    uint16_t focus_addr; /**< Adresa, na kterou Focus To nastavil pohled. */
    int focus_to_calls;  /**< Počet volání dbg_disasm_view_focus_to(). */
};
static DisassembledView s_view;
DisassembledView *dbg_disasm_view_get_main(void) { return &s_view; }
void dbg_disasm_view_focus_to(DisassembledView *self, uint16_t addr)
{
    if (!self) return;
    self->focus_addr = addr;
    self->focus_to_calls++;
}

/* ================================================================
 * Napodobené emu vlákno (obsluha fronty dbgapi)
 * ================================================================ */

/** @brief 1 = ukončit napodobené emu vlákno (atomicky). */
static gint s_emu_stop = 0;
/** @brief Napodobené emu vlákno. */
static GThread *s_emu_thread = NULL;

/**
 * @brief Tělo napodobeného emu vlákna: vyzvedává příkazy fronty a vykonává je jako emulátor.
 * @param user_data Nepoužito.
 * @return NULL
 */
static gpointer de_emu_thread(gpointer user_data)
{
    (void)user_data;
    while (!g_atomic_int_get(&s_emu_stop)) {
        st_DBGAPI_CMDRQ *rq = dbgapi_emu_dequeue(&g_dbgapi_cmdrq_queue);
        if (!rq) {
            (void)dbgapi_emu_wait_for_cmd(&g_dbgapi_cmdrq_queue, 5);
            continue;
        }
        dbgapi_emu_dispatch(rq);
        dbgapi_emu_complete(rq);
    }
    return NULL;
}

/* ================================================================
 * Kontext ImGui, snímky, myš a klávesy
 * ================================================================ */

/** @brief Napodobené globální zkratky emulátoru: Alt+F7 = Load Snapshot, Alt+F8 = Quick Save. */
static void de_global_shortcuts(void)
{
    const ImGuiIO &io = ImGui::GetIO();
    if (!io.KeyAlt) return;
    if (ImGui::IsKeyPressed(ImGuiKey_F7, false)) s_load_snapshot_calls++;
    if (ImGui::IsKeyPressed(ImGuiKey_F8, false)) s_quick_save_calls++;
}

/**
 * @brief Založí kontext ImGui s písmy aplikace a navigací klávesnicí (jako aplikace).
 * @return Nový kontext (aktuální).
 */
static ImGuiContext *de_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; /* jako aplikace (myimgui.cpp): Esc zavírá nabídky */
    io.DisplaySize = ImVec2(2400.0f, 1600.0f);
    io.DeltaTime = 0.05f;                                  /* najetí myší otevře podnabídku za 6 snímků (0,30 s) */
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z de_context_create().
 * @param ctx Kontext.
 */
static void de_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief true = snímek kreslí i hostitelské okno s nabídkou Debugger hlavního okna (DBG_MENU_CALLER_TOPMENU). */
static bool s_draw_topmenu_host = false;

/** @brief true = snímek polohu okna Debugger nevnucuje (okno zůstane tam, kam ho dal jeho kód nebo myš). */
static bool s_free_pos = false;

/** @brief true = snímek kreslí nejdřív náhradu hlavního okna emulátoru (MAIN_WINDOW_FLAGS přes celou plochu, S41). */
static bool s_draw_main = false;
/** @brief Pravidlo klávesnice hlavního okna (main_window_keyboard_focus()) v posledním snímku se s_draw_main. */
static bool s_de_main_keyboard = false;
/** @brief true = náhrada hlavního okna navigaci klávesnicí nevypíná (pojistka S41 dočasně vypnutá, test S46 V1); vrací setUp(). */
static bool s_de_guard_off = false;

/**
 * @brief Jeden snímek: okno Debugger na pevném místě, modály Inline Assembler a Focus To (jako main_window.cpp).
 *
 * Se s_draw_main nejdřív náhrada hlavního okna emulátoru jako
 * ShowFullScreenImageEmulatorWindow(): příznaky a pravidlo klávesnice ze
 * sdílené hlavičky main_window_focus.h, výsledek do s_de_main_keyboard,
 * před Begin vyřízení žádosti o fokus (main_window_focus_request_apply())
 * a zapnutí nebo vypnutí navigace ImGui klávesnicí
 * (main_window_nav_keyboard_set(); se s_de_guard_off zůstane zapnutá).
 */
static void de_frame(void)
{
    ImGui::NewFrame();
    if (s_draw_main) {
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);
        (void)main_window_focus_request_apply(); /* žádost o fokus uvnitř snímku před Begin (S46) */
        ImGui::Begin("##MainEmulatorWindow", NULL, MAIN_WINDOW_FLAGS);
        s_de_main_keyboard = main_window_keyboard_focus(false);
        if (!s_de_guard_off) main_window_nav_keyboard_set(main_window_nav_keyboard_allowed(false, false));
        ImGui::End();
    }
    if (!s_free_pos) ImGui::SetWindowPos(DE_DEBUGGER_ID, ImVec2(20.0f, 20.0f));
    imgui_debugger_window(&s_gui.showDebuggerWindow);
    if (s_draw_topmenu_host) {
        ImGui::SetNextWindowPos(ImVec2(1400.0f, 20.0f));
        ImGui::SetNextWindowSize(ImVec2(500.0f, 120.0f));
        ImGui::Begin("##de_topmenu_host", NULL, ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings);
        if (ImGui::BeginMenuBar()) {
            imgui_menu_debugger(DBG_MENU_CALLER_TOPMENU);
            ImGui::EndMenuBar();
        }
        ImGui::End();
    }
    dbg_iasm_render();
    dbg_focus_to_render();
    ImGui::EndFrame();
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void de_frames(int n)
{
    for (int i = 0; i < n; i++) de_frame();
}

/**
 * @brief Najede myší do bodu a nechá ji tam několik snímků.
 * @param x Vodorovně v px obrazovky. @param y Svisle v px obrazovky. @param frames Počet snímků.
 */
static void de_hover(float x, float y, int frames)
{
    ImGui::GetIO().AddMousePosEvent(x, y);
    de_frames(frames);
}

/** @brief Odsune ukazatel myši mimo okna. */
static void de_mouse_away(void)
{
    de_hover(-100.0f, -100.0f, 1);
}

/**
 * @brief Klikne levým tlačítkem do bodu (čtyři snímky); myš zůstane na místě.
 * @param x Vodorovně v px obrazovky. @param y Svisle v px obrazovky.
 */
static void de_click_at(float x, float y)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    de_frame();
    io.AddMouseButtonEvent(0, true);
    de_frame();
    io.AddMouseButtonEvent(0, false);
    de_frame();
    de_frame();
}

/**
 * @brief Střed prvku se značkou ui_test_mark() (test selže, když značka chybí).
 * @param mark Jméno značky.
 * @return Střed v px obrazovky.
 */
static ImVec2 de_mark_center(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    return ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
}

/**
 * @brief Klikne na prvek se značkou ui_test_mark(); myš zůstane na místě.
 * @param mark Jméno značky.
 */
static void de_click_mark(const char *mark)
{
    const ImVec2 c = de_mark_center(mark);
    de_click_at(c.x, c.y);
}

/**
 * @brief Klikne do textového pole se značkou (10 px od levého okraje: značka zahrnuje i popisek za polem).
 * @param mark Jméno značky.
 */
static void de_click_field(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    de_click_at(r.x + 10.0f, (r.y + r.w) * 0.5f);
}

/**
 * @brief Stiskne a pustí klávesu s modifikátorem (dva snímky).
 * @param mod Modifikátor (ImGuiMod_Alt ...), nebo ImGuiKey_None. @param key Klávesa.
 */
static void de_key_mod(ImGuiKey mod, ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    if (mod != ImGuiKey_None) io.AddKeyEvent(mod, true);
    io.AddKeyEvent(key, true);
    de_frame();
    io.AddKeyEvent(key, false);
    if (mod != ImGuiKey_None) io.AddKeyEvent(mod, false);
    de_frame();
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void de_key(ImGuiKey key)
{
    de_key_mod(ImGuiKey_None, key);
}

/** @brief Počet otevřených popupů (nabídky, modály). */
static int de_popups(void)
{
    return GImGui->OpenPopupStack.Size;
}

/**
 * @brief Je na dané úrovni zásobníku otevřený popup, jehož jméno okna obsahuje text?
 * @param level Úroveň (0 = první popup). @param part Část jména okna (např. "###dbg_iasm").
 * @return true = ano.
 */
static bool de_popup_is(int level, const char *part)
{
    if (level >= GImGui->OpenPopupStack.Size) return false;
    const ImGuiWindow *w = GImGui->OpenPopupStack[level].Window;
    return w && strstr(w->Name, part) != NULL;
}

/** @brief Otevře okno Debugger v pauze (tři snímky) s fokusem. */
static void de_open_debugger_paused(void)
{
    g_emulator.paused = true;
    s_gui.showDebuggerWindow = true;
    de_frames(3);
    TEST_ASSERT_NOT_NULL_MESSAGE(ImGui::FindWindowByName(DE_DEBUGGER_ID), "the Debugger window exists");
}

/**
 * @brief Najede na prvek a vrátí text bubliny uikit, která se při tom ukázala.
 * @param mark Značka prvku.
 * @return Text bubliny; NULL = žádná.
 */
static const char *de_tooltip_of(const char *mark)
{
    const ImVec2 c = de_mark_center(mark);
    ImGui::GetIO().AddMousePosEvent(c.x, c.y);
    const char *tip = NULL;
    for (int i = 0; i < 20; i++) {
        de_frame();
        if (ui_widgets_test_tooltip_text()) tip = ui_widgets_test_tooltip_text();
    }
    de_mouse_away();
    return tip;
}

/* ================================================================
 * Rám okna a titulek (V223)
 * ================================================================ */

/**
 * @brief V223: okno má přeložený titulek a stabilní ID za "###" (dřívější jméno okna), nejmenší velikost a aktivuje jádro.
 */
static void test_frame_title_and_activation(void)
{
    ImGuiContext *ctx = de_context_create();
    g_debugger.active = 0;
    s_recompute_calls = 0;
    de_open_debugger_paused();
    ImGuiWindow *w = ImGui::FindWindowByName(DE_DEBUGGER_ID);
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(w->Name, "###" DE_DEBUGGER_ID), w->Name);
    TEST_ASSERT_TRUE_MESSAGE(g_debugger.active != 0, "an open Debugger window activates the debugger core");
    TEST_ASSERT_TRUE_MESSAGE(s_recompute_calls >= 1, "activation recomputes the core callbacks");
    /* nejmenší velikost rámu: okno nejde zmenšit pod minimum */
    ImGui::SetWindowSize(DE_DEBUGGER_ID, ImVec2(50.0f, 50.0f));
    de_frames(2);
    w = ImGui::FindWindowByName(DE_DEBUGGER_ID);
    char msg[96];
    snprintf(msg, sizeof(msg), "the window keeps a minimum size, got %.0f x %.0f", w->Size.x, w->Size.y);
    TEST_ASSERT_TRUE_MESSAGE(w->Size.x >= 300.0f && w->Size.y >= 200.0f, msg);

    /* workplace: okna s příznakem wp_* se otevřou a zavřou s oknem Debugger */
    g_debugger.wp_breakpoints = 1;
    ui_debugger_show_main_window();
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showBreakpointsWindow, "workplace opens Breakpoints with the Debugger");
    ui_debugger_hide_main_window();
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showBreakpointsWindow, "workplace closes Breakpoints with the Debugger");
    g_debugger.wp_breakpoints = 0;
    de_context_destroy(ctx);
}

/**
 * @brief Tělo vlákna, které hraje vlákno emulátoru při zásahu breakpointu.
 *
 * Zavolá totéž co zásah breakpointu v breakpoints.c (debugger_show_main_window())
 * a zaznamená, zda během volání vlákno zapsalo příznaky g_gui->show*.
 *
 * @param data Ukazatel na int: po návratu 1, když se během volání změnil
 *        g_gui->showDebuggerWindow nebo příznak okna pracoviště, jinak 0.
 * @return NULL.
 */
static gpointer de_bp_hit_thread(gpointer data)
{
    const bool dbg_before = s_gui.showDebuggerWindow;
    const bool bpt_before = s_gui.showBreakpointsWindow;
    debugger_show_main_window();
    *(int *)data = (s_gui.showDebuggerWindow != dbg_before || s_gui.showBreakpointsWindow != bpt_before) ? 1 : 0;
    return NULL;
}

/**
 * @brief S45 T1: zásah breakpointu na vlákně emulátoru nezapisuje g_gui; okno debuggeru otevře vlákno UI.
 *
 * Dřív debugger_show_main_window() z vlákna emulátoru přímo nastavil
 * g_gui->showDebuggerWindow a příznaky oken pracoviště (inventura S43, C1).
 * Nově jen čekající požadavek, který vyřídí ui_debugger_take_show_request()
 * na vlákně UI; zde i hlavním vláknem testu, ve skutečném programu na začátku
 * snímku z imgui_main_window().
 */
static void test_bp_hit_opens_window_on_ui_thread(void)
{
    g_debugger.active = 0;
    g_debugger.wp_breakpoints = 1;
    s_gui.showDebuggerWindow = false;
    s_gui.showBreakpointsWindow = false;
    (void)ui_debugger_take_show_request(); /* případný zbytek z jiného testu */

    int wrote = -1;
    GThread *t = g_thread_new("de-bp-hit", de_bp_hit_thread, &wrote);
    g_thread_join(t);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, wrote, "a breakpoint hit on the emulator thread must not write g_gui->show* (UI thread only)");
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showDebuggerWindow, "the Debugger window stays closed until the UI thread handles the request");
    TEST_ASSERT_TRUE_MESSAGE(g_debugger.active != 0, "the breakpoint hit activates the debugger core at once");

    /* vlákno UI na začátku snímku */
    TEST_ASSERT_TRUE_MESSAGE(ui_debugger_take_show_request(), "the UI thread finds the pending request");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "the UI thread opens the Debugger window");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showBreakpointsWindow, "the UI thread opens the workplace windows");
    TEST_ASSERT_FALSE_MESSAGE(ui_debugger_take_show_request(), "the request is handled once");

    /* dva zásahy před snímkem = jedno otevření; zavřené okno po vyřízení zůstane zavřené */
    s_gui.showDebuggerWindow = false;
    ui_debugger_request_show_main_window();
    ui_debugger_request_show_main_window();
    TEST_ASSERT_TRUE(ui_debugger_take_show_request());
    TEST_ASSERT_FALSE(ui_debugger_take_show_request());
    TEST_ASSERT_TRUE(s_gui.showDebuggerWindow);

    g_debugger.wp_breakpoints = 0;
}

/* ================================================================
 * Lišta ikon nahoře (rozhodnutí 2, V217, V219)
 * ================================================================ */

/**
 * @brief Lišta ikon je nahoře pod nabídkovou lištou; každé tlačítko volá totéž co dřív a bublina uvádí zkratku.
 */
static void test_toolbar_buttons(void)
{
    ImGuiContext *ctx = de_context_create();
    g_mzarch_main.cpu->pc = 0x1200;
    g_dbg_ui.selected_addr = 0x1205;
    de_open_debugger_paused();
    g_dbg_ui.selected_addr = 0x1205;

    ImGuiWindow *w = ImGui::FindWindowByName(DE_DEBUGGER_ID);
    TEST_ASSERT_NOT_NULL(w);
    const ImVec4 tb = ui_test_rect("dbg.tb_continue");
    TEST_ASSERT_TRUE_MESSAGE(tb.z > tb.x, "the toolbar has the Continue button");
    TEST_ASSERT_TRUE_MESSAGE(tb.y >= w->MenuBarRect().Max.y, "the toolbar lies below the menu bar");
    TEST_ASSERT_TRUE_MESSAGE(tb.w <= ui_test_rect("de.addr").y, "the toolbar lies above the listing");

    /* v pauze: Continue, kroky, Run to Cursor; Pause zakázané */
    de_click_mark("dbg.tb_continue");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_calls, "Continue runs dbg_ui_run()");
    de_click_mark("dbg.tb_pause");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_pause_calls, "Pause is disabled while paused");
    de_click_mark("dbg.tb_step_over");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "Step Over runs dbg_ui_step_over()");
    de_click_mark("dbg.tb_step_into");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "Step Into runs dbg_ui_step_into()");
    /* Step Back: bez přehrávání zakázané, s ním volá dbg_ui_step_back() */
    s_step_back_ok = false;
    de_frames(1);
    de_click_mark("dbg.tb_step_back");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_step_back_calls, "Step Back is disabled without a replay");
    de_mouse_away();
    const char *btip = de_tooltip_of("dbg.tb_step_back");
    TEST_ASSERT_TRUE_MESSAGE(btip && strstr(btip, "(Shift+F7)") && strstr(btip, "replay"),
                             "the disabled Step Back tooltip names the shortcut and the reason");
    s_step_back_ok = true;
    de_frames(1);
    de_click_mark("dbg.tb_step_back");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_back_calls, "Step Back runs dbg_ui_step_back()");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "Step Back does not step into");
    g_dbg_ui.selected_addr = 0x1205;
    de_click_mark("dbg.tb_run_to");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_to_calls, "Run to Cursor runs dbg_ui_run_to()");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1205, s_run_to_addr, "Run to Cursor runs to the selected row");
    /* výběr na PC: Run to Cursor zakázané */
    g_dbg_ui.selected_addr = 0x1200;
    de_click_mark("dbg.tb_run_to");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_to_calls, "Run to Cursor is disabled with the cursor at PC");

    /* za běhu: Pause, ostatní zakázané */
    g_emulator.paused = false;
    de_frames(2);
    de_click_mark("dbg.tb_pause");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_pause_calls, "Pause runs dbg_ui_pause() while running");
    de_click_mark("dbg.tb_continue");
    de_click_mark("dbg.tb_step_over");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_calls, "Continue is disabled while running");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "Step Over is disabled while running");
    g_emulator.paused = true;
    de_frames(2);

    /* okna: přepínače otevřou a zavřou okno */
    const struct { const char *mark; bool *flag; } win[3] = {
        { "dbg.sl_breakpoints", &s_gui.showBreakpointsWindow },
        { "dbg.sl_membrowser", &s_gui.showMemoryBrowserWindow },
        { "dbg.sl_disassembler", &s_gui.showDisassemblerWindow },
    };
    for (int i = 0; i < 3; i++) {
        de_click_mark(win[i].mark);
        TEST_ASSERT_TRUE_MESSAGE(*win[i].flag, win[i].mark);
        de_click_mark(win[i].mark);
        TEST_ASSERT_FALSE_MESSAGE(*win[i].flag, win[i].mark);
    }
    de_mouse_away();

    /* bubliny se zkratkou (i u zakázaného tlačítka) */
    g_dbg_ui.selected_addr = 0x1205;
    const struct { const char *mark; const char *part; } tips[9] = {
        { "dbg.tb_continue", "(F5)" },      { "dbg.tb_pause", "(Ctrl+F5)" },        { "dbg.tb_step_over", "(F8)" },
        { "dbg.tb_step_into", "(F7)" },     { "dbg.tb_run_to", "(F4)" },            { "dbg.sl_breakpoints", "(Alt+B)" },
        { "dbg.sl_membrowser", "(Alt+E)" }, { "dbg.sl_disassembler", "(Alt+Shift+D)" },
        { "dbg.tb_step_back", "(Shift+F7)" },
    };
    for (int i = 0; i < 9; i++) {
        const char *tip = de_tooltip_of(tips[i].mark);
        char msg[160];
        snprintf(msg, sizeof(msg), "%s: tooltip '%s' has %s", tips[i].mark, tip ? tip : "(none)", tips[i].part);
        TEST_ASSERT_TRUE_MESSAGE(tip && strstr(tip, tips[i].part), msg);
    }
    de_context_destroy(ctx);
}

/**
 * @brief Klávesy lišty dál platí: F7, F8, F4, F5, Ctrl+F5, Ctrl+R; Alt+F7 / Alt+F8 jen globální; pod nabídkou nic.
 */
static void test_step_keys(void)
{
    ImGuiContext *ctx = de_context_create();
    g_mzarch_main.cpu->pc = 0x1200;
    de_open_debugger_paused();
    g_dbg_ui.selected_addr = 0x1203;

    de_key(ImGuiKey_F8);
    de_key(ImGuiKey_F7);
    de_key(ImGuiKey_F4);
    de_key(ImGuiKey_F5);
    de_key_mod(ImGuiMod_Ctrl, ImGuiKey_F5);
    de_key_mod(ImGuiMod_Ctrl, ImGuiKey_R);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "F8 steps over");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "F7 steps into");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_to_calls, "F4 runs to the cursor");
    TEST_ASSERT_EQUAL_HEX16(0x1203, s_run_to_addr);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_calls, "F5 continues");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_pause_calls, "Ctrl+F5 pauses");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_refresh_calls, "Ctrl+R refreshes the screen");

    /* Shift + krokovací klávesa nikdy nedělá dopřednou akci; Shift+F7 = Step Back */
    s_step_back_ok = true;
    s_step_back_calls = 0;
    de_key_mod(ImGuiMod_Shift, ImGuiKey_F7);
    de_key_mod(ImGuiMod_Shift, ImGuiKey_F8);
    de_key_mod(ImGuiMod_Shift, ImGuiKey_F4);
    de_key_mod(ImGuiMod_Shift, ImGuiKey_F5);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_back_calls, "Shift+F7 steps back");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "Shift+F7 does not step into");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "Shift+F8 does not step over");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_to_calls, "Shift+F4 does not run to the cursor");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_run_calls, "Shift+F5 does not continue");
    s_step_back_ok = false;
    de_key_mod(ImGuiMod_Shift, ImGuiKey_F7);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_back_calls, "Shift+F7 without a replay does nothing");

    de_key_mod(ImGuiMod_Alt, ImGuiKey_F8);
    de_key_mod(ImGuiMod_Alt, ImGuiKey_F7);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_quick_save_calls, "Alt+F8 runs Quick Save");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_load_snapshot_calls, "Alt+F7 runs Load Snapshot");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "Alt+F8 does not step over");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "Alt+F7 does not step into");

    /* pod otevřenou nabídkou File klávesy lišty neplatí */
    de_click_mark("dbg.menu_file");
    TEST_ASSERT_TRUE_MESSAGE(de_popups() > 0, "the File menu is open");
    de_key(ImGuiKey_F8);
    de_key(ImGuiKey_F7);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "F8 under the File menu does not step");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "F7 under the File menu does not step");
    de_key(ImGuiKey_Escape);
    de_context_destroy(ctx);
}

/* ================================================================
 * Nabídka Windows (rozhodnutí 3: dřív DbgTool)
 * ================================================================ */

/**
 * @brief Projde otevřenou nabídku na úrovni @p depth najetím myší a sebere ID položek (podnabídky rekurzivně).
 *
 * Položka, nad kterou se do 10 snímků (0,5 s) otevře podnabídka se stejným
 * ID popupu, je podnabídka: projde se a její položky se přidají. Ostatní
 * položky jsou listy.
 *
 * @param depth  Úroveň popupu (0 = nabídka z lišty).
 * @param leaves Výstup: ID listových položek v pořadí shora dolů.
 */
static void de_scan_menu(int depth, std::vector<ImGuiID> &leaves)
{
    TEST_ASSERT_TRUE_MESSAGE(GImGui->OpenPopupStack.Size > depth, "the menu level is open");
    ImGuiWindow *pw = GImGui->OpenPopupStack[depth].Window;
    TEST_ASSERT_NOT_NULL(pw);
    const ImGuiID popup_id = GImGui->OpenPopupStack[depth].PopupId;
    const float x = pw->Pos.x + 24.0f;
    const float y0 = pw->InnerRect.Min.y + 2.0f, y1 = pw->InnerRect.Max.y - 1.0f;
    ImGuiID last = 0;
    for (float y = y0; y < y1; y += 3.0f) {
        de_hover(x, y, 1);
        if (GImGui->OpenPopupStack.Size <= depth || GImGui->OpenPopupStack[depth].PopupId != popup_id) break;
        const ImGuiID id = GImGui->HoveredId;
        if (id == 0 || id == last) continue;
        last = id;
        bool sub = false;
        for (int f = 0; f < 10 && !sub; f++) {
            de_frame();
            sub = GImGui->OpenPopupStack.Size > depth + 1 && GImGui->OpenPopupStack[depth + 1].PopupId == id;
        }
        if (sub) {
            de_frames(2);
            de_scan_menu(depth + 1, leaves);
            de_hover(x, y, 2);
        } else {
            leaves.push_back(id);
        }
    }
}

/**
 * @brief Nabídka Windows okna Debugger má všech 64 dřívějších položek nabídky DbgTool, Bus Map z kroku 12c
 *        a položky Character Generator, VRAM Viewer a GIDE State.
 *
 * Obsah je stejný jako nabídka Debugger hlavního okna bez první položky
 * (MZ-800 Debugger): seznamy ID listových položek se shodují.
 */
static void test_windows_menu_items(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();

    de_click_mark("dbg.menu_windows");
    TEST_ASSERT_TRUE_MESSAGE(de_popups() == 1, "the Windows menu is open");
    std::vector<ImGuiID> win;
    de_scan_menu(0, win);
    de_key(ImGuiKey_Escape);
    de_mouse_away();
    de_frames(2);

    s_draw_topmenu_host = true;
    de_frames(2);
    de_click_mark("menu_dbg.menu");
    TEST_ASSERT_TRUE_MESSAGE(de_popups() == 1, "the main window Debugger menu is open");
    std::vector<ImGuiID> top;
    de_scan_menu(0, top);
    de_key(ImGuiKey_Escape);
    s_draw_topmenu_host = false;

    char msg[128];
    snprintf(msg, sizeof(msg), "Windows has %d items, the main window Debugger menu %d", (int)win.size(), (int)top.size());
    /* 64 dřívějších položek, Bus Map, Character Generator a VRAM Viewer (Chips) a GIDE State (Storage) */
    TEST_ASSERT_EQUAL_INT_MESSAGE(64 + 4, (int)win.size(), msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE((int)top.size() - 1, (int)win.size(), msg);
    for (size_t i = 0; i < win.size(); i++)
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(top[i + 1], win[i], "Windows lists the same items as the Debugger menu without its first item");
    de_context_destroy(ctx);
}

/* ================================================================
 * Nabídka Settings: pole bez Enteru (V220)
 * ================================================================ */

/**
 * @brief Otevře Settings > Trace Suite > CPU Track (kliky na značky).
 */
static void de_open_cputrack_menu(void)
{
    de_click_mark("dbg.menu_settings");
    de_click_mark("dbg.set_trace");
    de_click_mark("dbg.set_cputrack");
    TEST_ASSERT_TRUE_MESSAGE(de_popups() == 3, "Settings > Trace Suite > CPU Track is open");
}

/**
 * @brief V220: číslo napsané do pole nabídky Settings platí i po zavření nabídky bez Enteru; Esc v poli okno nezavře.
 */
static void test_settings_fields_without_enter(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();
    g_cputrack_config.max_total_mb = 0;
    g_cputrack_config.pc_range_lo = 0x0000;

    de_open_cputrack_menu();
    de_click_field("dbg.trace_max_size");
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    de_key(ImGuiKey_A);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    ImGui::GetIO().AddInputCharactersUTF8("77");
    de_frames(2);
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, (int)GImGui->ActiveId, "the Max size field is being typed into");
    /* nabídku zavře klik jinam, Enter nikdo nestiskl */
    de_click_at(2300.0f, 1500.0f);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, de_popups(), "the menu closed");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(77u, g_cputrack_config.max_total_mb, "Max size typed without Enter is kept after the menu closes");

    de_open_cputrack_menu();
    de_click_field("dbg.cputrack_lo");
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    de_key(ImGuiKey_A);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    ImGui::GetIO().AddInputCharactersUTF8("1234");
    de_frames(2);
    de_click_at(2300.0f, 1500.0f);
    de_frames(2);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1234, g_cputrack_config.pc_range_lo, "lo (hex) typed without Enter is kept after the menu closes");

    /* Esc v poli nabídky okno nezavře */
    de_open_cputrack_menu();
    de_click_field("dbg.trace_max_size");
    de_key(ImGuiKey_Escape);
    de_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Esc in a Settings field does not close the Debugger");
    g_cputrack_config.max_total_mb = 0;
    g_cputrack_config.pc_range_lo = 0x0000;
    de_context_destroy(ctx);
}

/* ================================================================
 * Esc v poli adresy a pod nabídkou (V209 z 12-0 v novém rámu)
 * ================================================================ */

/**
 * @brief Esc v poli adresy ani Esc, který zavírá nabídku Windows, okno nezavře; Esc s fokusem okna ano.
 */
static void test_esc_field_and_menu(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();

    de_click_mark("de.addr");
    ImGui::GetIO().AddInputCharactersUTF8("12");
    de_frame();
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, (int)GImGui->ActiveId, "the address field is being typed into");
    de_key(ImGuiKey_Escape);
    de_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Esc while typing into the address field must not close the Debugger");

    de_click_mark("dbg.menu_windows");
    TEST_ASSERT_TRUE_MESSAGE(de_popups() > 0, "the Windows menu is open");
    de_key(ImGuiKey_Escape);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, de_popups(), "Esc closed the Windows menu");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Esc that closes the menu must not close the Debugger");

    de_key(ImGuiKey_Escape);
    de_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showDebuggerWindow, "Esc with the focus in the Debugger closes it");
    de_context_destroy(ctx);
}

/* ================================================================
 * Stavový řádek: stav emulace a výsledek Load MZF
 * ================================================================ */

/**
 * @brief Zapíše do dočasného adresáře testovací MZF (16 B těla na 3000h, start 3005h).
 * @return Cesta (g_free()).
 */
static gchar *de_write_test_mzf(void)
{
    uint8_t buf[128 + 16];
    memset(buf, 0, sizeof(buf));
    buf[0] = 0x01;
    memcpy(&buf[1], "TEST", 4);
    buf[5] = 0x0D;
    buf[0x12] = 16;   /* fsize */
    buf[0x13] = 0x00;
    buf[0x14] = 0x00; /* fstrt 3000h */
    buf[0x15] = 0x30;
    buf[0x16] = 0x05; /* fexec 3005h */
    buf[0x17] = 0x30;
    for (int i = 0; i < 16; i++) buf[128 + i] = (uint8_t)(0xA0 + i);
    gchar *path = g_build_filename(g_get_tmp_dir(), "mz_d12e_load.mzf", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *)buf, sizeof(buf), NULL));
    return path;
}

/**
 * @brief Stavový řádek ukazuje stav emulace (Paused / Running) a výsledek posledního Load MZF into RAM.
 */
static void test_statusline_state_and_load(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();
    const char *left = ui_table_tool_test_statusline_left();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(left, "Paused"), left);

    g_emulator.paused = false;
    de_frames(2);
    left = ui_table_tool_test_statusline_left();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(left, "Running"), left);
    g_emulator.paused = true;

    gchar *path = de_write_test_mzf();
    TEST_ASSERT_TRUE(dbg_load_mzf_file(path));
    de_frames(2);
    left = ui_table_tool_test_statusline_left();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(left, "Paused"), left);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(left, "Loaded mz_d12e_load.mzf: 0x3000-0x300F, 16 B, exec 0x3005"), left);
    /* úspěch modál neotevírá (rozhodnutí Michala 2026-11-24) */
    TEST_ASSERT_FALSE_MESSAGE(dbg_load_mzf_test_result_open(), "a successful load opens no dialog");

    gchar *missing = g_build_filename(g_get_tmp_dir(), "mz_d12e_no_such_file.mzf", NULL);
    g_remove(missing);
    TEST_ASSERT_FALSE(dbg_load_mzf_file(missing));
    de_frames(2);
    left = ui_table_tool_test_statusline_left();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(left, "Not loaded: mz_d12e_no_such_file.mzf"), left);
    de_key(ImGuiKey_Escape);
    de_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Esc closing the result dialog keeps the Debugger open");
    g_free(missing);
    g_remove(path);
    g_free(path);
    de_context_destroy(ctx);
}

/**
 * @brief Počty znaků textu po řádcích, jak je okno nakreslilo (z obdélníků písmen v draw listu okna).
 *
 * Písmeno ImGui kreslí jako obdélník se šesti indexy (i, i+1, i+2, i, i+2,
 * i+3) s texturou písma (UV mimo bílý bod atlasu); mezery obdélník nemají.
 * Obdélníky barvy @p col se seskupí do řádků podle svislé polohy: písmeno
 * patří do řádku, do jehož svislého rozsahu padne jeho střed (malá písmena
 * jako "." a "-" začínají níž než velká).
 *
 * @param w    Okno (jeho draw list z posledního snímku).
 * @param col  Barva textu.
 * @param out  Počty písmen řádků shora dolů.
 */
static void de_text_rows(const ImGuiWindow *w, ImU32 col, std::vector<int> &out)
{
    out.clear();
    struct Row { float top, bottom; int n; };
    std::vector<Row> rows;
    const ImDrawList *dl = w->DrawList;
    const ImVec2 white = GImGui->DrawListSharedData.TexUvWhitePixel;
    for (int k = 0; k + 6 <= dl->IdxBuffer.Size; k += 3) {
        const ImDrawIdx *ix = &dl->IdxBuffer.Data[k];
        const unsigned i = ix[0];
        if (!(ix[1] == i + 1 && ix[2] == i + 2 && ix[3] == i && ix[4] == i + 2 && ix[5] == i + 3)) continue;
        if (i + 3 >= (unsigned)dl->VtxBuffer.Size) continue;
        const ImDrawVert &v = dl->VtxBuffer.Data[i];
        if (v.col != col || (v.uv.x == white.x && v.uv.y == white.y)) continue;
        k += 3; /* obdélník má 6 indexů */
        const float top = v.pos.y, bottom = dl->VtxBuffer.Data[i + 2].pos.y;
        const float cy = (top + bottom) * 0.5f;
        size_t r = 0;
        while (r < rows.size() && !(cy >= rows[r].top && cy <= rows[r].bottom)) r++;
        if (r == rows.size()) {
            rows.push_back({ top, bottom, 1 });
        } else {
            rows[r].n++;
            rows[r].top = ImMin(rows[r].top, top);
            rows[r].bottom = ImMax(rows[r].bottom, bottom);
        }
    }
    /* sloučit řádky, které vznikly z malého písmene dřív než z velkého */
    for (size_t a = 0; a < rows.size(); a++)
        for (size_t b = a + 1; b < rows.size();) {
            const float ca = (rows[a].top + rows[a].bottom) * 0.5f, cb = (rows[b].top + rows[b].bottom) * 0.5f;
            if ((cb >= rows[a].top && cb <= rows[a].bottom) || (ca >= rows[b].top && ca <= rows[b].bottom)) {
                rows[a].n += rows[b].n;
                rows[a].top = ImMin(rows[a].top, rows[b].top);
                rows[a].bottom = ImMax(rows[a].bottom, rows[b].bottom);
                rows.erase(rows.begin() + (long)b);
            } else {
                b++;
            }
        }
    std::sort(rows.begin(), rows.end(), [](const Row &x, const Row &y) { return x.top < y.top; });
    for (const Row &r : rows) out.push_back(r.n);
}

/**
 * @brief S9 Z3 (K15): chybový modál Load MZF nezalomí jméno souboru za tečkou (zalamuje se jen na mezerách).
 *
 * ImGui zalamuje i za interpunkcí před písmenem (imgui_draw.cpp,
 * ImFontCalcWordWrapPositionEx(): ".X"), takže zkouška loadmzf 13 viděla
 * "d12-missing." a "mzf" na dvou řádcích. Modály zpráv a dotazů
 * (ui_message_modal(), ui_confirm_modal()) zalamují jen na mezerách;
 * slovo širší než řádek se dál zlomí po svém.
 */
static void test_message_modal_keeps_file_name(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();
    gchar *missing = g_build_filename(g_get_tmp_dir(), "d12-missing.mzf", NULL);
    g_remove(missing);
    TEST_ASSERT_FALSE(dbg_load_mzf_file(missing));
    de_frames(3);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, de_popups(), "the error dialog is open");
    const ImGuiWindow *pw = GImGui->OpenPopupStack.back().Window;
    TEST_ASSERT_NOT_NULL(pw);
    std::vector<int> rows;
    de_text_rows(pw, ImGui::GetColorU32(ImGuiCol_Text), rows);
    char msg[256];
    int len = snprintf(msg, sizeof(msg), "rows of letters:");
    for (size_t i = 0; i < rows.size() && len < (int)sizeof(msg) - 8; i++) len += snprintf(msg + len, sizeof(msg) - (size_t)len, " %d", rows[i]);
    /* modál zavřít před kontrolou (jeho stav přežívá kontext ImGui) */
    de_key(ImGuiKey_Escape);
    de_frames(2);
    g_free(missing);
    /* řádky: titulek, pak text zprávy; tlačítko OK má jinou barvu písma (hlavní tlačítko), ale nezáleží na tom:
     * řádky zprávy jsou ty, jejichž součet písmen dá všechna písmena textu */
    const char *text = "Cannot open the MZF file or its header is not valid: d12-missing.mzf";
    int letters = 0;
    for (const char *c = text; *c; c++) letters += (*c != ' ');
    TEST_ASSERT_TRUE_MESSAGE(rows.size() >= 3, msg); /* titulek a aspoň dva řádky zprávy (předpoklad: text se zalamuje) */
    int sum = 0;
    size_t last = 1;
    for (; last < rows.size(); last++) {
        sum += rows[last];
        if (sum >= letters) break;
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(letters, sum, msg);
    TEST_ASSERT_TRUE_MESSAGE(last >= 2, msg); /* zpráva má víc řádků */
    /* "d12-missing.mzf" = 15 písmen: celé jméno na posledním řádku zprávy */
    TEST_ASSERT_TRUE_MESSAGE(rows[last] >= 15, msg);
    de_context_destroy(ctx);
}

/* ================================================================
 * Modály Inline Assembler a jeho Help (rozhodnutí 7, V215), Focus To
 * ================================================================ */

/**
 * @brief Popisek řádku formuláře modálu se vejde vedle pole na jeden řádek (nezalamuje se).
 *
 * Sloupec popisků formuláře končí UI_FORM_LABEL_GAP před polem; popisek
 * širší než sloupec se zalomí (zkouška snímků: "Address / (hex)",
 * "Instructio / n" v modálu s automatickou velikostí).
 *
 * @param mark  Značka pole řádku.
 * @param label Popisek řádku (anglicky, jako v testu).
 * @pre Modál je na vrcholu zásobníku popupů.
 */
static void de_expect_label_fits(const char *mark, const char *label)
{
    const ImVec4 f = ui_test_rect(mark);
    const ImGuiWindow *pw = GImGui->OpenPopupStack.back().Window;
    const float column = f.x - pw->Pos.x - ui_px(UI_WINDOW_PAD) - ui_px(UI_FORM_LABEL_GAP);
    const float text = ImGui::CalcTextSize(label).x;
    char msg[160];
    snprintf(msg, sizeof(msg), "%s: label '%s' needs %.0f px, the label column has %.0f px", mark, label, text, column);
    TEST_ASSERT_TRUE_MESSAGE(text <= column + 0.5f, msg);
}

/**
 * @brief Inline Assembler: Enter přeloží a zapíše instrukci; Help otevře nápovědu, Esc zavře jen ji, další Esc dialog.
 */
static void test_iasm_and_help(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();

    dbg_iasm_open(0x1234, NULL, 0, IASM_OPEN_DOUBLECLICK);
    de_frames(3);
    TEST_ASSERT_TRUE_MESSAGE(de_popup_is(0, "###dbg_iasm"), "the Inline Assembler dialog is open (stable ID ###dbg_iasm)");
    de_expect_label_fits("dbg.iasm_addr", "Address (hex)");
    de_expect_label_fits("dbg.iasm_instr", "Instruction");
    ImGui::GetIO().AddInputCharactersUTF8("LD A,5");
    de_frame();
    de_key(ImGuiKey_Enter);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_mem_write_calls, "Enter in the instruction field assembles and writes the instruction");
    TEST_ASSERT_EQUAL_HEX16(0x1234, s_mem_write_addr);
    TEST_ASSERT_EQUAL_UINT16(2, s_mem_write_len);
    TEST_ASSERT_EQUAL_HEX8(0x3E, s_mem_write_buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x05, s_mem_write_buf[1]);
    TEST_ASSERT_TRUE_MESSAGE(de_popup_is(0, "###dbg_iasm"), "the dialog stays open for the next instruction");

    de_click_mark("dbg.iasm_help");
    de_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(de_popup_is(1, "###iasm_help"), "Help opens the help over the dialog");
    de_mouse_away();
    de_key(ImGuiKey_Escape);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, de_popups(), "Esc closes the help only");
    TEST_ASSERT_TRUE_MESSAGE(de_popup_is(0, "###dbg_iasm"), "the Inline Assembler dialog stays open under the help");

    /* Close v nápovědě */
    de_click_mark("dbg.iasm_help");
    de_frames(2);
    TEST_ASSERT_TRUE(de_popup_is(1, "###iasm_help"));
    de_click_mark("dbg.iasm_help_close");
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, de_popups(), "Close closes the help");

    de_key(ImGuiKey_Escape);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, de_popups(), "Esc closes the Inline Assembler dialog");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Esc in the dialog keeps the Debugger open");
    de_context_destroy(ctx);
}

/**
 * @brief Přečte bajty paměti ze skutečného jádra (napodobené emu vlákno).
 * @param addr Adresa. @param buf Cíl. @param len Počet bajtů.
 */
static void de_mem_peek(uint16_t addr, uint8_t *buf, uint16_t len)
{
    TEST_ASSERT_TRUE_MESSAGE(de_mem_cmd(DBGAPI_CMD_MEM_READ, addr, buf, len), "the core reads memory");
}

/**
 * @brief Napíše instrukci do pole Inline Assembleru a potvrdí ji Enterem.
 * @param text Instrukce.
 */
static void de_iasm_type_enter(const char *text)
{
    ImGui::GetIO().AddInputCharactersUTF8(text);
    de_frame();
    de_key(ImGuiKey_Enter);
    de_frames(2);
}

/**
 * @brief S9 Z2 (K14): zápis instrukce do paměti, která ho nepřijme (ROM), se ohlásí a adresa se neposune.
 *
 * Zápis jde skutečným jádrem (DBGAPI_CMD_MEM_WRITE přes sběrnici,
 * debugger_memory_write_byte()); ROM bajty zahodí. Dřív dialog posunul
 * adresu jako po úspěchu a nic neohlásil (zkouška iasm 04, 13). Zápis do RAM
 * se dál posune na další adresu bez hlášky.
 */
static void test_iasm_rom_write_reported(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();
    s_mem_real = true;

    /* dolní ROM na 0x0000 připojená (bankování jako po resetu, DBGAPI_CMD_MEMMAP_SET jako okno Memory Map) */
    st_DBGAPI_MEMMAP_SET_PARAM mp;
    memset(&mp, 0, sizeof(mp)); /* masky 0 = jen přečíst mapu */
    TEST_ASSERT_TRUE(dbgapi_ui_submit_cmd_sync(&g_dbgapi_cmdrq_queue, DBGAPI_CMD_MEMMAP_SET, &mp, NULL, DBG_UI_DEFAULT_TIMEOUT_MS));
    const uint8_t map_before = mp.map_after;
    memset(&mp, 0, sizeof(mp));
    mp.map_set_mask = MEMORY_MZ800_MAP_FLAG_ROM_0000;
    TEST_ASSERT_TRUE(dbgapi_ui_submit_cmd_sync(&g_dbgapi_cmdrq_queue, DBGAPI_CMD_MEMMAP_SET, &mp, NULL, DBG_UI_DEFAULT_TIMEOUT_MS));

    /* předpoklad: 0x0000 je teď ROM (zápis jádrem bajt nezmění) */
    uint8_t rom_before[2], rom_after[2];
    de_mem_peek(0x0000, rom_before, 2);
    const uint8_t probe[2] = { (uint8_t)(rom_before[0] ^ 0xFF), (uint8_t)(rom_before[1] ^ 0xFF) };
    TEST_ASSERT_TRUE(de_mem_cmd(DBGAPI_CMD_MEM_WRITE, 0x0000, (uint8_t *)probe, 2));
    de_mem_peek(0x0000, rom_after, 2);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(rom_before, rom_after, 2, "0x0000 is read-only memory in the test machine (precondition)");

    /* ROM: hlášení, adresa zůstane, instrukce v poli zůstane */
    dbg_iasm_open(0x0000, NULL, 0, IASM_OPEN_DOUBLECLICK);
    de_frames(3);
    TEST_ASSERT_TRUE(de_popup_is(0, "###dbg_iasm"));
    s_mem_write_calls = 0;
    /* instrukce, jejíž bajty v ROM nejsou (jinak by zápis nic neměnil a nebyl by odmítnutý) */
    de_iasm_type_enter(rom_before[0] == 0x3E && rom_before[1] == 0x05 ? "LD A,6" : "LD A,5");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_mem_write_calls, "Enter tried to write the instruction");
    de_mem_peek(0x0000, rom_after, 2);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(rom_before, rom_after, 2, "the ROM did not change");
    TEST_ASSERT_TRUE_MESSAGE(de_popup_is(0, "###dbg_iasm"), "the dialog stays open");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(dbg_iasm_error_text(), "0x0000 is read-only memory, nothing written"), dbg_iasm_error_text());
    /* druhý Enter: s nezměněným polem zkusí totéž znovu na téže adrese (dřív pole prázdné a adresa 0x0002) */
    de_key(ImGuiKey_Enter);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, s_mem_write_calls, "the instruction stays in the field after a rejected write (a second Enter writes again)");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0000, s_mem_write_addr, "a rejected write does not move the address");
    de_key(ImGuiKey_Escape);
    de_frames(2);

    /* RAM: zapíše se a adresa se posune */
    dbg_iasm_open(0x3000, NULL, 0, IASM_OPEN_DOUBLECLICK);
    de_frames(3);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", dbg_iasm_error_text(), "a newly opened dialog shows no write error");
    de_iasm_type_enter("LD A,5");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", dbg_iasm_error_text(), "a write to RAM reports no error");
    uint8_t ram[2];
    de_mem_peek(0x3000, ram, 2);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x3E, ram[0], "the instruction was written to RAM");
    TEST_ASSERT_EQUAL_HEX8(0x05, ram[1]);
    de_iasm_type_enter("NOP");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x3002, s_mem_write_addr, "after a write to RAM the next instruction goes to the next address");
    de_key(ImGuiKey_Escape);
    de_frames(2);
    /* bankování zpět jako před testem */
    memset(&mp, 0, sizeof(mp));
    mp.map_clear_mask = (uint8_t)(MEMORY_MZ800_MAP_FLAG_ROM_0000 & ~map_before);
    TEST_ASSERT_TRUE(dbgapi_ui_submit_cmd_sync(&g_dbgapi_cmdrq_queue, DBGAPI_CMD_MEMMAP_SET, &mp, NULL, DBG_UI_DEFAULT_TIMEOUT_MS));
    s_mem_real = false;
    de_context_destroy(ctx);
}

/**
 * @brief Vypíše do zprávy, kde je navigační kurzor ImGui (ID, viditelnost, okno).
 * @param buf Cíl. @param n Velikost. @param what Popis kroku.
 */
static void de_nav_state(char *buf, size_t n, const char *what)
{
    snprintf(buf, n, "%s (NavId 0x%08X, cursor visible %d, window %s)", what, (unsigned)GImGui->NavId, (int)GImGui->NavCursorVisible,
             GImGui->NavWindow ? GImGui->NavWindow->Name : "-");
}

/**
 * @brief S9 Z4 (K13): po zavření Inline Assembleru Esc a po výběru položky nabídky Enterem Space nespustí emulaci.
 *
 * Zkouška focusto 07, 08, 15 viděla po zavření kontextové nabídky Enterem
 * a dialogu Esc navigační rámeček ImGui a bublinu na tlačítku Continue.
 * Space je klávesa aktivace navigace ImGui; kdyby rámeček na Continue
 * zůstal, Space by rozběhl emulaci.
 */
static void test_space_after_dialog_does_not_continue(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();
    de_mouse_away();
    char msg[256];

    /* a) Inline Assembler zavřený Esc */
    dbg_iasm_open(0x1234, NULL, 0, IASM_OPEN_DOUBLECLICK);
    de_frames(3);
    TEST_ASSERT_TRUE(de_popup_is(0, "###dbg_iasm"));
    de_key(ImGuiKey_Escape);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT(0, de_popups());
    de_nav_state(msg, sizeof(msg), "after Esc closed the Inline Assembler, Space must not continue the emulation");
    s_run_calls = 0;
    de_key(ImGuiKey_Space);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_run_calls, msg);

    /* b) položka nabídky Windows vybraná šipkou a Enterem */
    de_click_mark("dbg.menu_windows");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, de_popups(), "a click opens the Windows menu");
    for (int i = 0; i < 3 && !GImGui->NavCursorVisible; i++) de_key(ImGuiKey_DownArrow);
    de_key(ImGuiKey_Enter);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, de_popups(), "Enter chose a Windows item and closed the menu");
    de_mouse_away();
    de_nav_state(msg, sizeof(msg), "after Enter chose a menu item, Space must not continue the emulation");
    s_run_calls = 0;
    de_key(ImGuiKey_Space);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_run_calls, msg);
    de_context_destroy(ctx);
}

/**
 * @brief S9 Z4 (K11): kliky na lištu ikon v pořadí zkoušky toolbar okno Debugger neposunou.
 *
 * Zkouška toolbar 15 viděla okno Debugger po kliku na Memory Browser asi
 * o 105 px výš (titulek nad horním okrajem obrazovky). Kód okna polohu
 * nastavuje jen při prvním použití (auto_layout_first_use_portrait(),
 * ImGuiCond_FirstUseEver); test bez vnucené polohy ověří, že kliky na
 * přepínače oken a řízení emulace okno neposunou. Okna Breakpoints a Memory
 * Browser test nekreslí a okna systému (více viewportů) nemá.
 */
static void test_toolbar_clicks_keep_window_position(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();
    de_mouse_away();
    s_free_pos = true;
    de_frames(2);
    const ImGuiWindow *w = ImGui::FindWindowByName(DE_DEBUGGER_ID);
    TEST_ASSERT_NOT_NULL(w);
    const ImVec2 pos0 = w->Pos;
    static const char *const clicks[] = { "dbg.tb_step_over", "dbg.tb_step_into", "dbg.sl_breakpoints", "dbg.sl_membrowser",
                                          "dbg.sl_disassembler", "dbg.sl_disassembler", "dbg.sl_breakpoints", "dbg.sl_membrowser",
                                          "dbg.tb_continue" };
    for (const char *m : clicks) {
        if (strcmp(m, "dbg.tb_continue") == 0) g_emulator.paused = true;
        de_click_mark(m);
        char msg[160];
        snprintf(msg, sizeof(msg), "after a click on %s the window stays at %.0f,%.0f (now %.0f,%.0f)", m, pos0.x, pos0.y, w->Pos.x, w->Pos.y);
        TEST_ASSERT_TRUE_MESSAGE(fabsf(w->Pos.x - pos0.x) < 0.5f && fabsf(w->Pos.y - pos0.y) < 0.5f, msg);
    }
    s_free_pos = false;
    de_mouse_away();
    de_context_destroy(ctx);
}

/**
 * @brief Focus To: Enter v poli nastaví pohled výpisu na adresu, Cancel a Esc dialog zavřou bez akce a okno Debugger nechají.
 */
static void test_focus_to(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();
    memset(&s_view, 0, sizeof(s_view));

    dbg_focus_to_open(&s_view);
    de_frames(3);
    TEST_ASSERT_TRUE_MESSAGE(de_popup_is(0, "###dbg_focus_to"), "the Focus To dialog is open (stable ID ###dbg_focus_to)");
    de_expect_label_fits("dbg.focusto_field", "Address (hex)");
    ImGui::GetIO().AddInputCharactersUTF8("ABCD");
    de_frame();
    de_key(ImGuiKey_Enter);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_view.focus_to_calls, "Enter applies Focus To");
    TEST_ASSERT_EQUAL_HEX16(0xABCD, s_view.focus_addr);
    TEST_ASSERT_EQUAL_INT(0, de_popups());
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Enter in Focus To keeps the Debugger open");

    dbg_focus_to_open(&s_view);
    de_frames(3);
    de_key(ImGuiKey_Escape);
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, de_popups(), "Esc closes Focus To");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_view.focus_to_calls, "Esc does not apply");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Esc in Focus To keeps the Debugger open");

    dbg_focus_to_open(&s_view);
    de_frames(3);
    de_click_mark("dbg.focusto_cancel");
    de_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, de_popups(), "Cancel closes Focus To");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_view.focus_to_calls, "Cancel does not apply");
    de_context_destroy(ctx);
}

/**
 * @brief dbg_topmenu_request_open() otevře nabídku lišty jako klik a nabídka zůstane otevřená (prohlídka oken).
 */
static void test_menu_request_open(void)
{
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();
    de_mouse_away();
    const char *names[4] = { "File", "Windows", "Emulation", "Settings" };
    for (int i = 0; i < 4; i++) {
        dbg_topmenu_request_open(i);
        de_frames(5);
        char msg[96];
        snprintf(msg, sizeof(msg), "the %s menu is open after the request (popups %d)", names[i], de_popups());
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, de_popups(), msg);
        /* fokus okna Debugger (prohlídka bere okno do popředí) nabídku zavře; žádost ji otevře znovu */
        ImGui::SetWindowFocus(DE_DEBUGGER_ID);
        de_frames(3);
        snprintf(msg, sizeof(msg), "the %s menu stays open after the window got focus", names[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, de_popups(), msg);
        dbg_topmenu_request_open(-1);
        de_key(ImGuiKey_Escape);
        de_frames(2);
        TEST_ASSERT_EQUAL_INT(0, de_popups());
    }
    de_context_destroy(ctx);
}

/**
 * @brief Má položka s fokusem navigace v okně nabídky daný popisek?
 *
 * Makro _L() dává položce ID z "Popisek##Popisek" (s překladem
 * "Překlad##Popisek"), bez něj z "Popisek"; test bere obě podoby.
 *
 * @param menu Okno nabídky. @param label Anglický popisek položky.
 * @return true = fokus navigace má položka s tímto popiskem.
 */
static bool de_nav_on_item(ImGuiWindow *menu, const char *label)
{
    char with_id[128];
    snprintf(with_id, sizeof(with_id), "%s##%s", label, label);
    const ImGuiID nav = GImGui->NavId;
    return nav != 0 && (nav == menu->GetID(label) || nav == menu->GetID(with_id));
}

/**
 * @brief S18: režim záznamu v Settings > CDL má stejné popisky jako přepínač v liště okna Memory Heatmap.
 *
 * Obě místa řídí tentýž stav (g_debugger.mhmap_mode); lišta okna Memory
 * Heatmap má Off / With Window / Always (mhmap_window.cpp), podnabídka měla
 * prostřední položku "Only With Debug Window". Test projde nabídku Settings
 * šipkami na CDL, otevře podnabídku a projde její položky.
 */
static void test_settings_cdl_mode_labels(void)
{
    ImGuiContext *ctx = de_context_create();
    ImGuiContext &g = *ctx;
    de_open_debugger_paused();
    de_mouse_away();
    dbg_topmenu_request_open(3);
    de_frames(5);
    dbg_topmenu_request_open(-1);
    bool on_cdl = false, sub_open = false, has_off = false, has_with = false, has_always = false, has_only = false;
    ImGuiWindow *menu = g.OpenPopupStack.Size > 0 ? g.OpenPopupStack[0].Window : NULL;
    if (menu) {
        for (int i = 0; i < 40 && !on_cdl; i++) {
            de_key(ImGuiKey_DownArrow);
            on_cdl = de_nav_on_item(menu, "CDL");
        }
    }
    if (on_cdl) {
        de_key(ImGuiKey_RightArrow);
        de_frames(3);
        ImGuiWindow *sub = g.OpenPopupStack.Size > 1 ? g.OpenPopupStack[1].Window : NULL;
        sub_open = sub != NULL;
        for (int i = 0; sub && i < 12; i++) {
            has_off |= de_nav_on_item(sub, "Off");
            has_with |= de_nav_on_item(sub, "With Window");
            has_always |= de_nav_on_item(sub, "Always");
            has_only |= de_nav_on_item(sub, "Only With Debug Window");
            de_key(ImGuiKey_DownArrow);
        }
    }
    de_context_destroy(ctx);
    TEST_ASSERT_NOT_NULL_MESSAGE(menu, "the Settings menu is open");
    TEST_ASSERT_TRUE_MESSAGE(on_cdl, "the Settings menu has the CDL submenu");
    TEST_ASSERT_TRUE_MESSAGE(sub_open, "the CDL submenu opens with the Right key");
    TEST_ASSERT_TRUE_MESSAGE(has_off && has_always, "the CDL submenu has Off and Always");
    TEST_ASSERT_FALSE_MESSAGE(has_only, "the CDL submenu has no item Only With Debug Window");
    TEST_ASSERT_TRUE_MESSAGE(has_with, "the CDL submenu has the item With Window, like the Memory Heatmap toolbar");
}

/**
 * @brief Otevře v nabídce Settings okna Debugger cestu podnabídek šipkami a vrátí okno poslední.
 *
 * @param path Popisky podnabídek od nabídky Settings (klíče překladu).
 * @param n Počet popisků.
 * @return Okno nejhlubší otevřené podnabídky, nebo NULL (popisek nenalezen).
 * @pre Kontext de_context_create(), okno Debugger otevřené; nabídku Settings funkce otevře sama.
 */
static ImGuiWindow *de_open_settings_path(const char *const *path, int n)
{
    ImGuiContext &g = *GImGui;
    dbg_topmenu_request_open(3);
    de_frames(5);
    dbg_topmenu_request_open(-1);
    for (int level = 0; level < n; level++) {
        ImGuiWindow *menu = g.OpenPopupStack.Size > level ? g.OpenPopupStack[level].Window : NULL;
        if (!menu) return NULL;
        /* první položka nabídky může mít fokus už po otevření */
        bool on = de_nav_on_item(menu, path[level]);
        for (int i = 0; i < 40 && !on; i++) {
            de_key(ImGuiKey_DownArrow);
            on = de_nav_on_item(menu, path[level]);
        }
        if (!on) return NULL;
        de_key(ImGuiKey_RightArrow);
        de_frames(3);
    }
    return g.OpenPopupStack.Size > n ? g.OpenPopupStack[n].Window : NULL;
}

/**
 * @brief S20: režim záznamu "jen s otevřeným oknem" se ve všech podnabídkách Settings jmenuje With Window.
 *
 * CPU Instruction History, Trace Suite > All channels a kanály Trace Suite
 * (společné položky, zkoušeno na CPU Track a Marker Log) měly "Only With
 * Debug Window", CDL od S18 "With Window" (jako lišta Memory Heatmap).
 */
static void test_settings_with_window_labels(void)
{
    static const char *const p_hist[] = { "CPU Instruction History" };
    static const char *const p_all[] = { "Trace Suite", "All channels" };
    static const char *const p_cpu[] = { "Trace Suite", "CPU Track" };
    static const char *const p_mark[] = { "Trace Suite", "Marker Log" };
    static const char *const p_cdl[] = { "CDL" };
    struct { const char *const *path; int n; } cases[] = { { p_hist, 1 }, { p_all, 2 }, { p_cpu, 2 }, { p_mark, 2 }, { p_cdl, 1 } };
    for (const auto &c : cases) {
        ImGuiContext *ctx = de_context_create();
        de_open_debugger_paused();
        de_mouse_away();
        ImGuiWindow *sub = de_open_settings_path(c.path, c.n);
        bool has_with = false, has_only = false;
        for (int i = 0; sub && i < 16; i++) {
            has_with |= de_nav_on_item(sub, "With Window");
            has_only |= de_nav_on_item(sub, "Only With Debug Window");
            de_key(ImGuiKey_DownArrow);
        }
        de_context_destroy(ctx);
        char msg[160];
        snprintf(msg, sizeof(msg), "submenu %s%s%s", c.path[0], c.n > 1 ? " > " : "", c.n > 1 ? c.path[1] : "");
        TEST_ASSERT_NOT_NULL_MESSAGE(sub, msg);
        TEST_ASSERT_FALSE_MESSAGE(has_only, msg);
        TEST_ASSERT_TRUE_MESSAGE(has_with, msg);
    }
}

/* ================================================================
 * Souřadnice pro skript zkoušky myší
 * ================================================================ */

/**
 * @brief Vypíše velikost okna a polohy prvků (vůči levému hornímu rohu okna) při měřítku 1,0 (MZTEST_D12E_MARKS=1).
 *
 * Výpis je stub (šířka 434 jako skutečný výpis při 1,0); lišta, nabídky
 * a stavový řádek leží ve skutečném okně tam, kde je test vypíše, pokud
 * má okno stejnou velikost.
 */
static void test_d12e_marks_report(void)
{
    const char *env = getenv("MZTEST_D12E_MARKS");
    if (!env || atoi(env) == 0) TEST_IGNORE_MESSAGE("set MZTEST_D12E_MARKS=1 to print the coordinates");
    ImGuiContext *ctx = de_context_create();
    de_open_debugger_paused();
    ImGuiWindow *w = ImGui::FindWindowByName(DE_DEBUGGER_ID);
    TEST_ASSERT_NOT_NULL(w);
    printf("WINDOW %d x %d, listing section height %.0f\n", (int)w->Size.x, (int)w->Size.y, s_section_h);
    /* dřívější rezerva lišty ikon dole (debugger_window.cpp před 12e): 2 x 3 + 21 + 2 x FramePadding.y + 4 x ItemSpacing.y + 2 */
    const ImGuiStyle &st = ImGui::GetStyle();
    printf("OLD iconbar reserve %.1f, NEW toolbar row %.1f + status line %.1f\n",
           6.0f + 21.0f + 2.0f * st.FramePadding.y + 4.0f * st.ItemSpacing.y + 2.0f,
           ui_test_rect("de.addr").y - ui_test_rect("dbg.tb_continue").y, ui_statusline_height());
    static const char *const marks[] = { "dbg.menu_file", "dbg.menu_windows", "dbg.menu_emulation", "dbg.menu_settings",
                                         "dbg.tb_continue", "dbg.tb_pause", "dbg.tb_step_over", "dbg.tb_step_into", "dbg.tb_run_to",
                                         "dbg.sl_breakpoints", "dbg.sl_membrowser", "dbg.sl_disassembler", "de.addr" };
    for (const char *m : marks) {
        const ImVec4 r = ui_test_rect(m);
        printf("MARK %-20s center %d,%d\n", m, (int)((r.x + r.z) * 0.5f - w->Pos.x), (int)((r.y + r.w) * 0.5f - w->Pos.y));
    }
    printf("STATUSLINE y %d\n", (int)(w->Pos.y + w->Size.y - 14.0f - w->Pos.y));

    /* modály: polohy prvků vůči levému hornímu rohu okna modálu (modál se otevírá u myši) */
    struct { const char *open; const char *const *marks; int n; } modals[3];
    static const char *const iasm_marks[] = { "dbg.iasm_addr", "dbg.iasm_instr", "dbg.iasm_help", "dbg.iasm_cancel", "dbg.iasm_apply" };
    static const char *const help_marks[] = { "dbg.iasm_help_close" };
    static const char *const focus_marks[] = { "dbg.focusto_field", "dbg.focusto_cancel", "dbg.focusto_apply" };
    modals[0] = { "iasm", iasm_marks, 5 };
    modals[1] = { "help", help_marks, 1 };
    modals[2] = { "focusto", focus_marks, 3 };
    ImGui::GetIO().AddMousePosEvent(300.0f, 300.0f);
    dbg_iasm_open(0x1234, "NOP", 0, IASM_OPEN_DOUBLECLICK);
    de_frames(4);
    for (int m = 0; m < 3; m++) {
        if (m == 1) {
            de_click_mark("dbg.iasm_help");
            de_frames(4);
        } else if (m == 2) {
            de_key(ImGuiKey_Escape);
            de_key(ImGuiKey_Escape);
            de_frames(2);
            dbg_focus_to_open(&s_view);
            de_frames(4);
        }
        ImGuiWindow *pw = GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : NULL;
        TEST_ASSERT_NOT_NULL(pw);
        printf("MODAL %s %d x %d\n", modals[m].open, (int)pw->Size.x, (int)pw->Size.y);
        for (int i = 0; i < modals[m].n; i++) {
            const ImVec4 r = ui_test_rect(modals[m].marks[i]);
            printf("MARK %-20s center %d,%d (left edge %d)\n", modals[m].marks[i], (int)((r.x + r.z) * 0.5f - pw->Pos.x),
                   (int)((r.y + r.w) * 0.5f - pw->Pos.y), (int)(r.x - pw->Pos.x));
        }
    }
    de_context_destroy(ctx);
}

/* ================================================================
 * Rámec Unity
 * ================================================================ */

/**
 * @brief Stav navigace ImGui po kroku testu S41 (doklad do výpisu testu).
 * @param step Popis kroku.
 */
static void de_s41_dump(const char *step)
{
    ImGuiContext &g = *GImGui;
    const ImGuiWindow *mw = ImGui::FindWindowByName("##MainEmulatorWindow");
    char buf[400];
    snprintf(buf, sizeof(buf), "S41 debugger %s: NavWindow=%s NavId=%08X NavCursorVisible=%d main.NavLastIds0=%08X nav_keyboard=%d nav_gamepad=%d emu_keyboard=%d",
             step, g.NavWindow ? g.NavWindow->Name : "(null)", (unsigned)g.NavId, (int)g.NavCursorVisible, mw ? (unsigned)mw->NavLastIds[0] : 0u,
             (int)((g.IO.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard) != 0),
             (int)((g.IO.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) != 0 && (g.IO.BackendFlags & ImGuiBackendFlags_HasGamepad) != 0),
             (int)s_de_main_keyboard);
    TEST_MESSAGE(buf);
}

/**
 * @brief Žádost emulátoru o fokus hlavního okna tak, jak ji podává aplikace (sdlapp_set_main_window_focus()).
 *
 * Volá se mezi snímky (obsluha zprávy SDL běží mimo snímek ImGui). Od S46
 * jen zapíše žádost (main_window_focus_request()), vyřídí ji náhrada
 * hlavního okna v de_frame() před Begin; do S46 aplikace volala
 * ImGui::SetWindowFocus("##MainEmulatorWindow") hned.
 */
static void de_s46_request_main_focus(void)
{
    main_window_focus_request();
}

/**
 * @brief Scénář S41 a S46: Debugger se otevře s fokusem, žádost o fokus hlavního okna, klávesy navigace.
 *
 * Táž cesta jako s41_scenario() v test_cmt_window.cpp, s oknem Debugger:
 * okno se otevře s fokusem ImGui, pak přijde žádost emulátoru o fokus
 * hlavního okna (de_s46_request_main_focus()). Bez @p guard_off a @p gamepad
 * ověří S46 V1: hlavní okno pak nemá cizí NavId (g.NavId i NavLastIds[0]
 * hlavního okna 0; náhrada hlavního okna žádný prvek navigace nemá).
 * Šipky, mezerník, Enter, Tab, PageUp / PageDown a Home / End (s @p gamepad
 * D-pad, A a Y, každé zvlášť, a D-pad s A stisknutým o snímek později)
 * pak musí dostat emulovaná klávesnice: fokus zůstane
 * v hlavním okně, kurzor navigace se nikde neukáže a Debugger nic nespustí
 * (žádný popup, krok ani běh). Po kliku do okna Debugger je fokus v něm.
 *
 * @param guard_off true = pojistka S41 vypnutá (navigace klávesnicí zapnutá
 *        i při fokusu obrazu, S46 V1).
 * @param gamepad true = gamepad místo kláves (navigace gamepadem zapnutá
 *        jako v aplikaci, S46 V2).
 */
static void de_s41_scenario(bool guard_off, bool gamepad)
{
    ImGuiContext *ctx = de_context_create();
    s_draw_main = true;
    s_de_guard_off = guard_off;
    if (gamepad) {
        /* jako aplikace (myimgui.cpp) s připojeným gamepadem; backend SDL tu snímek nevolá, příznak zůstane */
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
    }
    de_mouse_away();
    de_frames(2);
    /* Debugger se otevře s fokusem, pak žádost o fokus hlavního okna */
    g_emulator.paused = true;
    s_gui.showDebuggerWindow = true;
    de_frame();
    de_s41_dump("Debugger appeared");
    de_s46_request_main_focus();
    de_frames(3);
    de_s41_dump("after the main window focus request");
    ImGuiWindow *dw = ImGui::FindWindowByName(DE_DEBUGGER_ID);
    ImGuiWindow *mw = ImGui::FindWindowByName("##MainEmulatorWindow");
    TEST_ASSERT_NOT_NULL(dw);
    TEST_ASSERT_NOT_NULL(mw);
    ImGuiContext &g = *GImGui;
    char msg[200];
    if (!guard_off && !gamepad) {
        TEST_ASSERT_TRUE_MESSAGE(g.NavWindow && g.NavWindow->RootWindow == mw, "ImGui focus is in the main window after the request");
        snprintf(msg, sizeof(msg), "NavId is 0 or an item of the main window, not of the Debugger (NavId %08X)", (unsigned)g.NavId);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0u, (unsigned)g.NavId, msg);
        snprintf(msg, sizeof(msg), "NavLastIds[0] of the main window is 0 or its own item (%08X)", (unsigned)mw->NavLastIds[0]);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0u, (unsigned)mw->NavLastIds[0], msg);
    }
    TEST_ASSERT_TRUE_MESSAGE(s_de_main_keyboard, "the emulated keyboard gets keys after the start");
    const ImGuiKey keys_kb[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Space,
                                ImGuiKey_Enter,     ImGuiKey_Tab,        ImGuiKey_PageDown, ImGuiKey_PageUp,  ImGuiKey_End, ImGuiKey_Home};
    const ImGuiKey keys_gp[] = {ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadDpadDown,
                                ImGuiKey_GamepadFaceDown, ImGuiKey_GamepadFaceUp};
    const ImGuiKey *keys = gamepad ? keys_gp : keys_kb;
    const int n_keys = gamepad ? (int)IM_ARRAYSIZE(keys_gp) : (int)IM_ARRAYSIZE(keys_kb);
    for (int i = 0; i < n_keys; i++) {
        const ImGuiKey k = keys[i];
        ImGuiIO &io = ImGui::GetIO();
        io.AddKeyEvent(k, true);
        de_frame();
        const bool emu = s_de_main_keyboard;
        io.AddKeyEvent(k, false);
        de_frame();
        de_frame();
        de_s41_dump(ImGui::GetKeyName(k));
        snprintf(msg, sizeof(msg), "%s: the emulated keyboard gets the key", ImGui::GetKeyName(k));
        TEST_ASSERT_TRUE_MESSAGE(emu && s_de_main_keyboard, msg);
        snprintf(msg, sizeof(msg), "%s: ImGui focus stays in the main window", ImGui::GetKeyName(k));
        TEST_ASSERT_TRUE_MESSAGE(g.NavWindow && g.NavWindow->RootWindow == mw, msg);
        snprintf(msg, sizeof(msg), "%s: no navigation cursor (NavId %08X, cursor visible %d)", ImGui::GetKeyName(k), (unsigned)g.NavId, (int)g.NavCursorVisible);
        TEST_ASSERT_FALSE_MESSAGE(g.NavCursorVisible && g.NavId != 0, msg);
        snprintf(msg, sizeof(msg), "%s: no popup in the Debugger", ImGui::GetKeyName(k));
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, de_popups(), msg);
    }
    if (gamepad) {
        /* D-pad a hned v dalším snímku A: kurzor navigace zapne výsledek pohybu v NewFrame() před
         * vyhodnocením aktivace, pojistka S41 ho skryje až v Begin hlavního okna (viz test_cmt_window.cpp) */
        ImGuiIO &io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiKey_GamepadDpadDown, true);
        de_frame();
        io.AddKeyEvent(ImGuiKey_GamepadFaceDown, true);
        de_frame();
        const bool emu = s_de_main_keyboard;
        de_frame();
        io.AddKeyEvent(ImGuiKey_GamepadDpadDown, false);
        io.AddKeyEvent(ImGuiKey_GamepadFaceDown, false);
        de_frame();
        de_frame();
        de_s41_dump("GamepadDpadDown then GamepadFaceDown");
        TEST_ASSERT_TRUE_MESSAGE(emu && s_de_main_keyboard, "D-pad then A: the emulated keyboard keeps the focus");
        TEST_ASSERT_TRUE_MESSAGE(g.NavWindow && g.NavWindow->RootWindow == mw, "D-pad then A: ImGui focus stays in the main window");
        snprintf(msg, sizeof(msg), "D-pad then A: no navigation cursor (NavId %08X, cursor visible %d)", (unsigned)g.NavId, (int)g.NavCursorVisible);
        TEST_ASSERT_FALSE_MESSAGE(g.NavCursorVisible && g.NavId != 0, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, de_popups(), "D-pad then A: no popup in the Debugger");
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_run_calls + s_pause_calls + s_step_into_calls + s_step_over_calls + s_run_to_calls,
                                  "the keys start no Debugger command");
    /* klik do okna Debugger (na titulek): fokus i klávesy patří jemu */
    de_click_at(dw->Pos.x + dw->Size.x * 0.5f, dw->Pos.y + ImGui::GetFrameHeight() * 0.5f);
    de_mouse_away();
    de_frames(2);
    de_s41_dump("after click into the Debugger");
    TEST_ASSERT_FALSE(s_de_main_keyboard);
    TEST_ASSERT_TRUE_MESSAGE(g.NavWindow && g.NavWindow->RootWindow == dw, "the Debugger has the ImGui focus after a click");
    s_draw_main = false;
    s_de_guard_off = false;
    de_context_destroy(ctx);
}

/**
 * @brief S41: klávesy při fokusu obrazu nedojdou do okna Debugger (navigace ImGui).
 *
 * Scénář de_s41_scenario() s pojistkou S41 a klávesnicí; navíc S46 V1:
 * po žádosti o fokus hlavní okno nemá cizí NavId ani NavLastIds[0].
 */
static void test_s41_keys_do_not_reach_debugger(void)
{
    de_s41_scenario(false, false);
}

/**
 * @brief S46 V1: s vypnutou pojistkou S41 klávesy navigace při fokusu obrazu nic v okně Debugger nezapnou.
 */
static void test_s46_keys_without_s41_guard_debugger(void)
{
    de_s41_scenario(true, false);
}

/**
 * @brief S46 V2: D-pad a tlačítka A / Y gamepadu při fokusu obrazu nic v okně Debugger nezapnou ani neaktivují.
 */
static void test_s46_gamepad_does_not_reach_debugger(void)
{
    de_s41_scenario(false, true);
}

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    dbgapi_init(&g_dbgapi_cmdrq_queue);
    g_atomic_int_set(&s_emu_stop, 0);
    s_emu_thread = g_thread_new("fake-emu", de_emu_thread, NULL);
    ui_window_set_global_shortcuts(de_global_shortcuts);
    memset(&s_gui, 0, sizeof(s_gui));
    s_step_into_calls = s_step_over_calls = s_run_calls = s_pause_calls = s_run_to_calls = 0;
    s_refresh_calls = s_recompute_calls = s_mem_write_calls = 0;
    s_step_back_calls = 0;
    s_step_back_ok = false;
    s_mem_real = false;
    s_free_pos = false;
    s_load_snapshot_calls = s_quick_save_calls = 0;
    s_addr_field[0] = '\0';
    s_draw_topmenu_host = false;
    s_draw_main = false;
    s_de_main_keyboard = false;
    s_de_guard_off = false;
    g_main_window_focus_request = false; /* nevyřízená žádost o fokus z testu, který selhal */
    g_emulator.paused = false;
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) de_context_destroy(ImGui::GetCurrentContext());
    g_debugger.active = 0;
    g_atomic_int_set(&s_emu_stop, 1);
    g_thread_join(s_emu_thread);
    s_emu_thread = NULL;
    dbgapi_destroy(&g_dbgapi_cmdrq_queue);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_frame_title_and_activation);
    RUN_TEST(test_bp_hit_opens_window_on_ui_thread);
    RUN_TEST(test_toolbar_buttons);
    RUN_TEST(test_step_keys);
    RUN_TEST(test_windows_menu_items);
    RUN_TEST(test_settings_fields_without_enter);
    RUN_TEST(test_esc_field_and_menu);
    RUN_TEST(test_statusline_state_and_load);
    RUN_TEST(test_message_modal_keeps_file_name);
    RUN_TEST(test_iasm_and_help);
    RUN_TEST(test_iasm_rom_write_reported);
    RUN_TEST(test_space_after_dialog_does_not_continue);
    RUN_TEST(test_s41_keys_do_not_reach_debugger);
    RUN_TEST(test_s46_keys_without_s41_guard_debugger);
    RUN_TEST(test_s46_gamepad_does_not_reach_debugger);
    RUN_TEST(test_toolbar_clicks_keep_window_position);
    RUN_TEST(test_focus_to);
    RUN_TEST(test_menu_request_open);
    RUN_TEST(test_settings_cdl_mode_labels);
    RUN_TEST(test_settings_with_window_labels);
    RUN_TEST(test_d12e_marks_report);
    return UNITY_END();
}
