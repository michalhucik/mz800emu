/**
 * @file   test_d12_debug.cpp
 * @brief  Testy oken dávky 12 (Debugger, Disassembly #2 až #5 a další) bez okna systému.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui. Okno Debugger je
 * skutečné (debugger_window.cpp, lišta ikon dbg_iconbar.cpp a nabídky
 * dbg_topmenu.cpp); výpis Disassembly nahrazuje stub dbg_disassembled_render(),
 * který kreslí textové pole (jako pole Address or symbol) a kontextovou
 * nabídku. Příkazy dbgapi oken (dbg_ui_*() z dbgapi_helpers.h) nahrazují
 * stuby, které počítají volání. Fronta dbgapi má napodobené emu vlákno
 * (příkazy vykonává skutečné jádro, jako test ui-d11-memory).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/dbgapi_emu.h"
#include "mzarch/mzarch.h"
#include "emulator/replay.h"
#include "hw-generic/pio8255/pio8255.h"
#include "hw-generic/gdg/gdg.h"
#include "hw-generic/gdg/gdgclk.h"
#include "ui-imgui/debugger/psg_audio_scope_window.h"
#include "hw-generic/psg/psg.h"
#include "emulator/device_request.h"
#include "ui-imgui/debugger/menu/dbg_load_mzf.h"
#include "emulator/hw-generic/mz1p16/mz1p16_emu.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"
#include "ui-imgui/plotter/plotter_window.h"
#include "libs/cpu-z80/z80.h"
#include "ui-imgui/bootstrap/images.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/debugger_window.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/sections/dbg_extra_disasm.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/** @brief Okno Debugger (debugger_window.cpp). */
extern "C" void imgui_debugger_window(bool *p_open);

/** @brief Titulek okna Debugger v sestavě MZ-800 (get_window_title() v debugger_window.cpp). */
#define DT_DEBUGGER_TITLE "MZ-800 Debugger - Disassembly #1"

/* ================================================================
 * Stuby příkazů dbgapi a ostatních oken
 * ================================================================ */

/** @brief Počty volání stubů řízení emulace. */
static int s_step_into_calls = 0, s_step_over_calls = 0, s_run_calls = 0, s_pause_calls = 0, s_run_to_calls = 0;
/** @brief Kolikrát napodobené globální zkratky spustily Load Snapshot (Alt+F7) a Quick Save (Alt+F8). */
static int s_load_snapshot_calls = 0, s_quick_save_calls = 0;

extern "C" bool dbg_ui_step_into(void) { s_step_into_calls++; return true; }
extern "C" bool dbg_ui_step_over(void) { s_step_over_calls++; return true; }
/* Krok zpět (lišta Debuggeru): v tomto testu bez přehrávání, tlačítko zakázané. */
extern "C" bool dbg_ui_step_back(void) { return true; }
extern "C" bool dbg_ui_step_back_available(const char **why)
{
    if (why) *why = "disabled: works while a replay plays";
    return false;
}
/* Historie kroku zpět (pruh v okně Debugger): osa v testu neběží, pruh se nekreslí. */
extern "C" uint32_t dbg_ui_history_go_to_end(void) { return 0; }
extern "C" bool dbg_ui_history_resume_live(void) { return false; }
extern "C" void imgui_replay_request(uint32_t seq) { (void)seq; }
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
extern "C" bool dbg_ui_run_to(uint16_t addr) { (void)addr; s_run_to_calls++; return true; }
extern "C" bool dbg_ui_reset(void) { return true; }
extern "C" bool dbg_ui_pause_toggle(void) { return true; }
extern "C" bool dbg_ui_screen_refresh(void) { return true; }
extern "C" bool dbg_ui_debugger_state_recompute(void) { return true; }
extern "C" bool dbg_ui_mhmap_set_mode(int mode) { (void)mode; return true; }

/** @brief Obrázky ikon test nemá: lišta ikon kreslí textová tlačítka. */
extern "C" ui_glimage_t *imgui_images_get_image_by_name(const char *name) { (void)name; return NULL; }

/** @brief Napodobený obrázek klávesy Virtual Keyboard (20 x 20 px, bez textury). */
static ui_glimage_t s_vkbd_img = { (char *)"vkbd-key", 0, 20, 20 };
/** @brief Obrázky kláves Virtual Keyboard: každá klávesa dostane týž napodobený obrázek. */
extern "C" ui_glimage_t *imgui_images_append(const char *name, const char *fullpath)
{
    (void)name;
    (void)fullpath;
    return &s_vkbd_img;
}

/** @brief Nabídka Debugger hlavního okna (v testu prázdná). */
extern "C" void imgui_menu_debugger(void) {}
/** @brief Přepnutí okna Memory Heatmap (v testu nic). */
extern "C" void mhmap_window_show_hide(void) {}

void imgui_filechooser_prepare_config(baseui_fchooser_category_t category, IGFD::FileDialogConfig &config)
{
    (void)category;
    (void)config;
}

/* --- výpis Disassembly: pole adresy a kontextová nabídka místo skutečného výpisu --- */

/** @brief Obsah napodobeného pole Address or symbol. */
static char s_addr_field[32] = "";
/** @brief true = stub výpisu v příštím snímku otevře kontextovou nabídku výpisu. */
static bool s_open_list_ctx = false;

void dbg_disassembled_render(float section_height)
{
    (void)section_height;
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputText("##dt_addr", s_addr_field, sizeof(s_addr_field));
    ui_test_mark("dt.addr");
    ImGui::BeginChild("##dt_list", ImVec2(0.0f, 120.0f), ImGuiChildFlags_Borders);
    ImGui::TextUnformatted("1200  LD A,00h");
    if (s_open_list_ctx) {
        ImGui::OpenPopup("##dt_list_ctx");
        s_open_list_ctx = false;
    }
    if (ImGui::BeginPopup("##dt_list_ctx")) {
        ImGui::MenuItem("Add Breakpoint");
        ImGui::EndPopup();
    }
    ImGui::EndChild();
}

void dbg_disassembled_frame_init(void) {}
float dbg_disasm_view_compute_default_width(bool include_table_extras) { (void)include_table_extras; return 640.0f; }
float dbg_disasm_view_compute_min_width(void) { return 320.0f; }
bool dbg_dasm_is_addr_visible(uint16_t addr) { (void)addr; return true; }
DisassembledView *dbg_disasm_view_get_main(void) { return NULL; }
void dbg_disasm_view_focus_to(DisassembledView *self, uint16_t addr) { (void)self; (void)addr; }
/** @brief Stub: srovnání výpisu se stavem CPU zkoušejí ui-d12d-disasm (skutečný výpis) a dbg_focus_sync; tady nic. */
void dbg_disasm_view_cpu_sync(DisassembledView *self, struct st_DBG_FOCUS_SYNC *sync, bool first_open, bool follow_only)
{
    (void)self;
    (void)sync;
    (void)first_open;
    (void)follow_only;
}
/** @brief Stub hlavního výpisu (viz dbg_disasm_view_cpu_sync() výše). */
void dbg_disassembled_cpu_sync(struct st_DBG_FOCUS_SYNC *sync, bool first_open)
{
    (void)sync;
    (void)first_open;
}

/* --- instance výpisu oken Disassembly #2 až #5 (dbg_extra_disasm.cpp) --- */

/**
 * @brief Napodobená instance výpisu: adresa pohledu a Follow PC.
 *
 * Kreslení napodobí skutečný výpis (render_disassembly_table() v
 * dbg_disassembled.cpp): se zapnutým Follow PC za běhu emulace přepíše
 * adresu pohledu na PC.
 */
struct DisassembledView
{
    uint16_t focus_addr; /**< Adresa pohledu. */
    bool follow_pc;      /**< Follow PC. */
    bool show_tstates;   /**< Sloupec T-states. */
};

/** @brief Poslední vytvořená instance (pro test; NULL po zrušení). */
static DisassembledView *s_last_view = NULL;
/** @brief PC napodobeného běhu, na které výpis s Follow PC skočí. */
static uint16_t s_view_pc = 0x0000;

DisassembledView *dbg_disasm_view_create(bool enable_history, const char *window_id)
{
    (void)enable_history;
    (void)window_id;
    s_last_view = (DisassembledView *)calloc(1, sizeof(DisassembledView));
    return s_last_view;
}

void dbg_disasm_view_destroy(DisassembledView *self)
{
    if (self == s_last_view) s_last_view = NULL;
    free(self);
}

void dbg_disasm_view_render(DisassembledView *self, float section_height)
{
    (void)section_height;
    if (self && self->follow_pc && !EMULATOR_TEST_PAUSED) self->focus_addr = s_view_pc;
    ImGui::TextUnformatted("disassembly");
}

void dbg_disasm_view_set_focus_addr(DisassembledView *self, uint16_t addr) { if (self) self->focus_addr = addr; }
uint16_t dbg_disasm_view_get_selected_addr(const DisassembledView *self) { return self ? self->focus_addr : 0; }
uint16_t dbg_disasm_view_get_focus_addr(const DisassembledView *self) { return self ? self->focus_addr : 0; }
void dbg_disasm_view_set_follow_pc(DisassembledView *self, bool enable) { if (self) self->follow_pc = enable; }
bool dbg_disasm_view_get_follow_pc(const DisassembledView *self) { return self ? self->follow_pc : false; }
void dbg_disasm_view_set_show_tstates(DisassembledView *self, bool enable) { if (self) self->show_tstates = enable; }
bool dbg_disasm_view_get_show_tstates(const DisassembledView *self) { return self ? self->show_tstates : false; }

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
static gpointer dt_emu_thread(gpointer user_data)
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

/**
 * @brief Napodobené globální zkratky emulátoru: Alt+F7 = Load Snapshot, Alt+F8 = Quick Save.
 *
 * Skutečné imgui_global_shortcuts() potřebují celé jádro; test ověřuje, že
 * se klávesa zpracuje jen jednou (zkratkou, ne zároveň krokem lišty ikon).
 */
static void dt_global_shortcuts(void)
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
static ImGuiContext *dt_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; /* jako aplikace (myimgui.cpp): Esc zavírá nabídky */
    io.DisplaySize = ImVec2(2400.0f, 1600.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z dt_context_create().
 * @param ctx Kontext.
 */
static void dt_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    /* okna systému z dt_viewports_enable() (náhradní, bez skutečných oken) */
    if (ImGui::GetIO().BackendFlags & ImGuiBackendFlags_PlatformHasViewports) {
        ImGui::DestroyPlatformWindows();
        ImGui::GetMainViewport()->PlatformHandle = NULL;
    }
    ImGui::DestroyContext(ctx);
}

/** @brief Náhradní okno systému: nic nevytváří, poloha a velikost zůstanou ve viewportu. */
static void dt_vp_noop(ImGuiViewport *vp)
{
    (void)vp;
}
/** @brief Náhradní okno systému: poloha = poloha viewportu. */
static ImVec2 dt_vp_get_pos(ImGuiViewport *vp)
{
    return vp->Pos;
}
/** @brief Náhradní okno systému: velikost = velikost viewportu. */
static ImVec2 dt_vp_get_size(ImGuiViewport *vp)
{
    return vp->Size;
}
/** @brief Náhradní okno systému: nastavení polohy nebo velikosti nic nedělá (ImGui hodnotu drží ve viewportu). */
static void dt_vp_set_vec(ImGuiViewport *vp, ImVec2 v)
{
    (void)vp;
    (void)v;
}
/** @brief Náhradní okno systému: titulek se zahodí (ImGui obsluhu volá bez kontroly NULL). */
static void dt_vp_set_title(ImGuiViewport *vp, const char *title)
{
    (void)vp;
    (void)title;
}

/** @brief Nepoužitý cíl ukazatele PlatformHandle hlavního viewportu (ImGui chce nenulový). */
static int s_main_vp_handle = 0;

/**
 * @brief Zapne v testovacím kontextu okna systému (multi-viewport) jako v aplikaci (myimgui.cpp).
 *
 * Obsluha oken systému jsou náhradní funkce bez skutečných oken; jeden
 * monitor 6000 x 2000 px. Hlavní viewport (hlavní okno emulátoru) leží
 * na ploše v bodě @p main_pos, jeho velikost je io.DisplaySize.
 *
 * @param main_pos Poloha hlavního okna na ploše.
 * @pre Kontext z dt_context_create() před prvním snímkem.
 * @post Kontext má ViewportsEnable; snímek musí končit ImGui::UpdatePlatformWindows().
 *       dt_context_destroy() okna systému zruší.
 */
static void dt_viewports_enable(ImVec2 main_pos)
{
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    io.BackendFlags |= ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports;
    ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
    pio.Platform_CreateWindow = dt_vp_noop;
    pio.Platform_DestroyWindow = dt_vp_noop;
    pio.Platform_ShowWindow = dt_vp_noop;
    pio.Platform_GetWindowPos = dt_vp_get_pos;
    pio.Platform_SetWindowPos = dt_vp_set_vec;
    pio.Platform_GetWindowSize = dt_vp_get_size;
    pio.Platform_SetWindowSize = dt_vp_set_vec;
    pio.Platform_SetWindowTitle = dt_vp_set_title;
    ImGuiPlatformMonitor mon;
    mon.MainPos = mon.WorkPos = ImVec2(0.0f, 0.0f);
    mon.MainSize = mon.WorkSize = ImVec2(6000.0f, 2000.0f);
    mon.DpiScale = 1.0f;
    pio.Monitors.resize(0);
    pio.Monitors.push_back(mon);
    ImGuiViewport *vp = ImGui::GetMainViewport();
    vp->PlatformHandle = (void *)&s_main_vp_handle;
    vp->Pos = main_pos;
}

/** @brief Jeden snímek: okno Debugger na pevném místě (je-li otevřené). */
static void dt_frame(void)
{
    ImGui::NewFrame();
    ImGui::SetWindowPos(DT_DEBUGGER_TITLE, ImVec2(20.0f, 20.0f));
    imgui_debugger_window(&s_gui.showDebuggerWindow);
    ImGui::EndFrame();
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void dt_frames(int n)
{
    for (int i = 0; i < n; i++) dt_frame();
}

/** @brief Odsune ukazatel myši mimo okna. */
static void dt_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    dt_frame();
}

/**
 * @brief Klikne levým tlačítkem do bodu (čtyři snímky), pak odsune myš.
 * @param x Vodorovně v px obrazovky.
 * @param y Svisle v px obrazovky.
 */
static void dt_click_at(float x, float y)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    dt_frame();
    io.AddMouseButtonEvent(0, true);
    dt_frame();
    io.AddMouseButtonEvent(0, false);
    dt_frame();
    dt_frame();
    dt_mouse_away();
}

/**
 * @brief Klikne na prvek označený ui_test_mark().
 * @param mark Jméno značky.
 */
static void dt_click_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    dt_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
}

/**
 * @brief Stiskne a pustí klávesu s modifikátorem (dva snímky).
 * @param mod Modifikátor (ImGuiMod_Alt ...), nebo ImGuiKey_None.
 * @param key Klávesa.
 */
static void dt_key_mod(ImGuiKey mod, ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    if (mod != ImGuiKey_None) io.AddKeyEvent(mod, true);
    io.AddKeyEvent(key, true);
    dt_frame();
    io.AddKeyEvent(key, false);
    if (mod != ImGuiKey_None) io.AddKeyEvent(mod, false);
    dt_frame();
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void dt_key(ImGuiKey key)
{
    dt_key_mod(ImGuiKey_None, key);
}

/** @brief Je otevřený nějaký popup nebo modál? */
static bool dt_popup_open(void)
{
    return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

/** @brief Otevře okno Debugger v pauze (tři snímky) s fokusem. */
static void dt_open_debugger_paused(void)
{
    g_emulator.paused = true;
    s_gui.showDebuggerWindow = true;
    dt_frames(3);
    TEST_ASSERT_NOT_NULL_MESSAGE(ImGui::FindWindowByName(DT_DEBUGGER_TITLE), "the Debugger window exists");
}

/* ================================================================
 * Debugger: lišta ikon a zkratky (V208)
 * ================================================================ */

/**
 * @brief V208: Alt+F7 a Alt+F8 v okně Debugger nekrokují; F7 a F8 nekrokují pod otevřenou nabídkou.
 *
 * Lišta ikon testovala F7 a F8 bez Alt a okno pak volalo globální
 * zkratky: Alt+F8 v pauze udělalo Step Over i Quick Save, Alt+F7 Step Into
 * i Load Snapshot. Fokus lišty počítal i hierarchii popupů, takže F7 / F8
 * krokovaly i při otevřené kontextové nabídce výpisu.
 */
static void test_iconbar_alt_f7_f8(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_debugger_paused();

    dt_key(ImGuiKey_F8);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "F8 in the paused Debugger steps over");
    dt_key(ImGuiKey_F7);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "F7 in the paused Debugger steps into");

    dt_key_mod(ImGuiMod_Alt, ImGuiKey_F8);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_quick_save_calls, "Alt+F8 runs Quick Save");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "Alt+F8 must not step over as well");
    dt_key_mod(ImGuiMod_Alt, ImGuiKey_F7);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_load_snapshot_calls, "Alt+F7 runs Load Snapshot");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "Alt+F7 must not step into as well");

    /* kontextová nabídka výpisu otevřená: F7 a F8 patří jí */
    s_open_list_ctx = true;
    dt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(dt_popup_open(), "the list context menu is open");
    dt_key(ImGuiKey_F8);
    dt_key(ImGuiKey_F7);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_over_calls, "F8 under an open context menu must not step over");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_step_into_calls, "F7 under an open context menu must not step into");
    dt_context_destroy(ctx);
}

/**
 * @brief Klikne na položku nabídkové lišty okna Debugger podle vodorovné polohy.
 * @param x_off Vodorovný posun od levého okraje lišty v px (File leží na začátku).
 */
static void dt_click_debugger_menubar(float x_off)
{
    ImGuiWindow *w = ImGui::FindWindowByName(DT_DEBUGGER_TITLE);
    TEST_ASSERT_NOT_NULL(w);
    const ImRect mb = w->MenuBarRect();
    dt_click_at(mb.Min.x + x_off, (mb.Min.y + mb.Max.y) * 0.5f);
}

/**
 * @brief V209: Esc při psaní do pole adresy a Esc, který zavírá nabídku lišty, okno Debugger nezavřou.
 *
 * Okno testovalo Esc na konci snímku: pole adresy Esc zpracovalo (vrátilo
 * text, přestalo být aktivní) a okno ho pak vzalo za žádost o zavření.
 * Stejně tak Esc, kterým navigace ImGui na začátku snímku zavřela nabídku
 * lišty. Samotný Esc s fokusem okna ho zavřít má.
 */
static void test_debugger_esc_in_field_and_menu(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_debugger_paused();

    dt_click_mark("dt.addr");
    ImGui::GetIO().AddInputCharactersUTF8("12");
    dt_frame();
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, (int)GImGui->ActiveId, "the address field is being typed into");
    dt_key(ImGuiKey_Escape);
    dt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Esc while typing into the address field must not close the Debugger");

    dt_click_debugger_menubar(12.0f);
    TEST_ASSERT_TRUE_MESSAGE(dt_popup_open(), "the File menu is open");
    dt_key(ImGuiKey_Escape);
    dt_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(dt_popup_open(), "Esc closed the File menu");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Esc that closes the menu must not close the Debugger");

    dt_key(ImGuiKey_Escape);
    dt_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showDebuggerWindow, "Esc with the focus in the Debugger closes it");
    dt_context_destroy(ctx);
}

/* ================================================================
 * Disassembly #2 až #5 (V210)
 * ================================================================ */

/** @brief Jeden snímek s okny Disassembly #2 až #5 (dbg_extra_disasm_render_all()). */
static void dt_frame_extra(void)
{
    ImGui::NewFrame();
    dbg_extra_disasm_render_all();
    ImGui::EndFrame();
}

/**
 * @brief V210: Show in > Disassembly #2 do zavřeného okna za běhu vypne Follow PC a adresu ukáže.
 *
 * Okno #2 se zavřelo se zapnutým Follow PC (hodnota se uložila). Show in za
 * běhu emulace do zavřeného okna jen otevřelo okno a uložilo adresu; nová
 * instance pak z uložené hodnoty zapnula Follow PC a výpis v prvním snímku
 * přepsal adresu na PC. Do otevřeného okna Show in Follow PC vypínal vždy.
 */
static void test_show_in_closed_extra_disasm(void)
{
    ImGuiContext *ctx = dt_context_create();
    g_emulator.paused = true;
    s_view_pc = 0x0ABC;
    s_gui.showDisasmExtraWindow[0] = true;
    dt_frame_extra();
    TEST_ASSERT_NOT_NULL_MESSAGE(s_last_view, "Disassembly #2 created its view");
    dbg_disasm_view_set_follow_pc(s_last_view, true);
    dt_frame_extra();
    s_gui.showDisasmExtraWindow[0] = false;
    dt_frame_extra();
    TEST_ASSERT_NULL_MESSAGE(s_last_view, "closing Disassembly #2 destroyed its view");

    g_emulator.paused = false;
    dbg_extra_disasm_show_window(2, 0x4321);
    TEST_ASSERT_TRUE(s_gui.showDisasmExtraWindow[0]);
    dt_frame_extra();
    dt_frame_extra();
    TEST_ASSERT_NOT_NULL(s_last_view);
    TEST_ASSERT_FALSE_MESSAGE(dbg_disasm_view_get_follow_pc(s_last_view), "Show in while running turns Follow PC off");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x4321, dbg_disasm_view_get_focus_addr(s_last_view), "the window shows the requested address");

    /* otevřené okno: totéž chování jako dřív */
    dbg_disasm_view_set_follow_pc(s_last_view, true);
    dbg_extra_disasm_show_window(2, 0x5000);
    dt_frame_extra();
    TEST_ASSERT_FALSE(dbg_disasm_view_get_follow_pc(s_last_view));
    TEST_ASSERT_EQUAL_HEX16(0x5000, dbg_disasm_view_get_focus_addr(s_last_view));
    s_gui.showDisasmExtraWindow[0] = false;
    dt_frame_extra();
    dt_context_destroy(ctx);
}

/* ================================================================
 * Virtual Keyboard (V257)
 * ================================================================ */

/** @brief Okno Virtual Keyboard (vkbd_window.cpp). */
extern "C" void imgui_vkbd(bool *p_open);

/** @brief Jméno okna Virtual Keyboard pro ImGui (ID za "###", ui_window_compose_name()). */
#define DT_VKBD_NAME "###MZ-800 Virtual Keyboard##MZ-800 Virtual Keyboard"

/**
 * @brief Jeden snímek s oknem Virtual Keyboard na pevném místě a se zpracováním jeho kláves.
 *
 * Volá imgui_vkbd() každý snímek jako main_window.cpp; po snímku vyřídí
 * stisky a uvolnění kláves okna (replay_host_vkbd_set()) jako emu vlákno
 * na hranici snímku.
 */
static void dt_frame_vkbd(void)
{
    ImGui::NewFrame();
    ImGui::SetWindowPos(DT_VKBD_NAME, ImVec2(100.0f, 100.0f));
    imgui_vkbd(&s_gui.showVirtualKeyboardWindow);
    ImGui::EndFrame();
    replay_on_frame_boundary();
}

/**
 * @brief Je klávesa F1 (první klávesa okna, sloupec 9, bit 7) stisknutá v matici okna?
 * @return true = stisknutá (bit 0).
 */
static bool dt_vkbd_f1_down(void)
{
    return PIO8255_VKBD_BIT_GET(9, 7) == 0;
}

/** @brief Je klávesa F2 (druhá klávesa okna, sloupec 9, bit 6) stisknutá v matici okna? */
static bool dt_vkbd_f2_down(void)
{
    return PIO8255_VKBD_BIT_GET(9, 6) == 0;
}

/**
 * @brief Střed n-té klávesy první řady okna (F1, F2, ...; klávesa 20 px s měřítkem 1,5 = 30 px).
 * @param n Pořadí klávesy od 0.
 * @return Bod v px obrazovky.
 */
static ImVec2 dt_vkbd_key_center(int n)
{
    ImGuiWindow *w = ImGui::FindWindowByName(DT_VKBD_NAME);
    TEST_ASSERT_NOT_NULL_MESSAGE(w, "the Virtual Keyboard window exists");
    const ImVec2 o = w->DC.CursorStartPos;
    return ImVec2(o.x + 30.0f * (float)n + 15.0f, o.y + 15.0f);
}

/**
 * @brief Stiskne levé tlačítko myši nad bodem (dva snímky).
 * @param p Bod.
 */
static void dt_vkbd_press_at(ImVec2 p)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    dt_frame_vkbd();
    io.AddMouseButtonEvent(0, true);
    dt_frame_vkbd();
}

/**
 * @brief Posune myš (s drženým tlačítkem) a pustí tlačítko (tři snímky).
 * @param p Bod puštění.
 */
static void dt_vkbd_release_at(ImVec2 p)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    dt_frame_vkbd();
    io.AddMouseButtonEvent(0, false);
    dt_frame_vkbd();
    dt_frame_vkbd();
}

/**
 * @brief V257: klávesa Virtual Keyboard se uvolní při puštění myši kdekoli a při zavření okna.
 *
 * Klávesa se dřív uvolnila, jen když se tlačítko myši pustilo nad touž
 * klávesou: po tahu mimo klávesu, po puštění nad jinou klávesou (uvolnila
 * se ta jiná) a po zavření okna během držení zůstala stisknutá.
 */
static void test_vkbd_release_anywhere(void)
{
    ImGuiContext *ctx = dt_context_create();
    s_gui.showVirtualKeyboardWindow = true;
    for (int i = 0; i < 3; i++) dt_frame_vkbd();

    /* klik na místě: stisk a uvolnění */
    dt_vkbd_press_at(dt_vkbd_key_center(0));
    TEST_ASSERT_TRUE_MESSAGE(dt_vkbd_f1_down(), "pressing the mouse over F1 presses F1");
    dt_vkbd_release_at(dt_vkbd_key_center(0));
    TEST_ASSERT_FALSE_MESSAGE(dt_vkbd_f1_down(), "releasing over F1 releases F1");

    /* tah mimo okno */
    dt_vkbd_press_at(dt_vkbd_key_center(0));
    TEST_ASSERT_TRUE(dt_vkbd_f1_down());
    dt_vkbd_release_at(ImVec2(1800.0f, 1400.0f));
    TEST_ASSERT_FALSE_MESSAGE(dt_vkbd_f1_down(), "releasing the mouse outside the window releases F1");

    /* puštění nad jinou klávesou */
    dt_vkbd_press_at(dt_vkbd_key_center(0));
    dt_vkbd_release_at(dt_vkbd_key_center(1));
    TEST_ASSERT_FALSE_MESSAGE(dt_vkbd_f1_down(), "releasing the mouse over F2 releases F1");
    TEST_ASSERT_FALSE_MESSAGE(dt_vkbd_f2_down(), "F2 was not pressed");

    /* zavření okna během držení */
    dt_vkbd_press_at(dt_vkbd_key_center(0));
    TEST_ASSERT_TRUE(dt_vkbd_f1_down());
    s_gui.showVirtualKeyboardWindow = false;
    dt_frame_vkbd();
    dt_frame_vkbd();
    TEST_ASSERT_FALSE_MESSAGE(dt_vkbd_f1_down(), "closing the window while a key is held releases it");
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    dt_frame_vkbd();
    dt_context_destroy(ctx);
}

/**
 * @brief Jeden snímek s oknem Virtual Keyboard bez vnucené polohy (ImGui ho smí posunout).
 */
static void dt_frame_vkbd_free(void)
{
    ImGui::NewFrame();
    imgui_vkbd(&s_gui.showVirtualKeyboardWindow);
    ImGui::EndFrame();
    replay_on_frame_boundary();
}

/**
 * @brief Stiskne myš v bodě @p from, táhne ji do @p to a pustí (okno bez vnucené polohy).
 * @param from Bod stisku.
 * @param to   Bod puštění.
 * @param[out] held_key true = během tahu byla F1 stisknutá v matici okna.
 */
static void dt_vkbd_drag_free(ImVec2 from, ImVec2 to, bool *held_key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(from.x, from.y);
    dt_frame_vkbd_free();
    io.AddMouseButtonEvent(0, true);
    dt_frame_vkbd_free();
    for (int i = 1; i <= 4; i++) {
        io.AddMousePosEvent(from.x + (to.x - from.x) * (float)i / 4.0f, from.y + (to.y - from.y) * (float)i / 4.0f);
        dt_frame_vkbd_free();
    }
    if (held_key) *held_key = dt_vkbd_f1_down();
    io.AddMouseButtonEvent(0, false);
    dt_frame_vkbd_free();
    dt_frame_vkbd_free();
}

/**
 * @brief S7 Z2: stisk klávesy Virtual Keyboard a tah myší okno neposune; za titulek okno posunout jde.
 *
 * Klávesy nebyly položkami ImGui: klik na klávesu byl pro ImGui klik do
 * prázdné plochy okna, takže tah s drženou klávesou posouval celé okno
 * (kurzor klávesu nikdy neopustil a puštění mimo klávesu nešlo vyvolat).
 */
static void test_vkbd_drag_keeps_window(void)
{
    ImGuiContext *ctx = dt_context_create();
    s_gui.showVirtualKeyboardWindow = true;
    for (int i = 0; i < 3; i++) dt_frame_vkbd();
    ImGuiWindow *w = ImGui::FindWindowByName(DT_VKBD_NAME);
    TEST_ASSERT_NOT_NULL(w);
    const ImVec2 pos0 = w->Pos;

    /* stisk F1 a tah o 120 x 90 px: okno stojí, F1 držená, po puštění uvolněná */
    bool held = false;
    const ImVec2 f1 = dt_vkbd_key_center(0);
    dt_vkbd_drag_free(f1, ImVec2(f1.x + 120.0f, f1.y + 90.0f), &held);
    TEST_ASSERT_TRUE_MESSAGE(held, "F1 stays pressed while the mouse is dragged");
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(pos0.x, w->Pos.x, "a drag that starts on a key must not move the window (x)");
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(pos0.y, w->Pos.y, "a drag that starts on a key must not move the window (y)");
    TEST_ASSERT_FALSE_MESSAGE(dt_vkbd_f1_down(), "F1 is released after the drag");

    /* tah přes klávesy na F2: F2 se nestiskne, okno stojí */
    dt_vkbd_drag_free(f1, dt_vkbd_key_center(1), NULL);
    TEST_ASSERT_FALSE(dt_vkbd_f2_down());
    TEST_ASSERT_EQUAL_FLOAT(pos0.x, w->Pos.x);
    TEST_ASSERT_EQUAL_FLOAT(pos0.y, w->Pos.y);

    /* titulek okno posunout dál smí */
    const ImRect title = w->TitleBarRect();
    const ImVec2 t(title.Min.x + 20.0f, (title.Min.y + title.Max.y) * 0.5f);
    dt_vkbd_drag_free(t, ImVec2(t.x + 60.0f, t.y + 40.0f), NULL);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, pos0.x + 60.0f, w->Pos.x, "the title bar still moves the window");
    TEST_ASSERT_FLOAT_WITHIN(1.0f, pos0.y + 40.0f, w->Pos.y);
    dt_context_destroy(ctx);
}

/* ================================================================
 * PSG Audio Scope (V241, V237)
 * ================================================================ */

/** @brief Jen pro test bublin: v dt_frame_psg() kreslit nad okno PSG Audio Scope jiné okno s fokusem. */
static bool s_psg_cover = false;
/** @brief Poloha a velikost krycího okna (px obrazovky). */
static ImVec2 s_psg_cover_pos(0.0f, 0.0f), s_psg_cover_size(0.0f, 0.0f);
/** @brief Jen pro test výchozí velikosti: dt_frame_psg() velikost okna nevnucuje. */
static bool s_psg_free_size = false;

/**
 * @brief Jeden snímek: vzorkovací tick (jako main_window.cpp) a otevřené okno PSG Audio Scope na pevném místě.
 *
 * Velikost 900 x 700 px se vnucuje, pokud není s_psg_free_size; s s_psg_cover
 * se nad okno kreslí jiné okno s fokusem.
 */
static void dt_frame_psg(void)
{
    ImGui::NewFrame();
    psg_audio_scope_tick();
    if (s_gui.showPsgAudioScopeWindow) {
        ImGui::SetWindowPos("###PSGAudioScope", ImVec2(40.0f, 40.0f));
        if (!s_psg_free_size) ImGui::SetWindowSize("###PSGAudioScope", ImVec2(900.0f, 700.0f));
        imgui_psg_audio_scope_window(&s_gui.showPsgAudioScopeWindow);
    }
    if (s_psg_cover) {
        /* jiné okno nad oknem PSG Audio Scope (s fokusem, kreslené později) */
        ImGui::SetNextWindowPos(s_psg_cover_pos);
        ImGui::SetNextWindowSize(s_psg_cover_size);
        ImGui::SetNextWindowFocus();
        ImGui::Begin("##dt_cover", NULL, ImGuiWindowFlags_NoDecoration);
        ImGui::TextUnformatted("cover");
        ImGui::End();
    }
    ImGui::EndFrame();
}

/**
 * @brief Klikne na prvek okna PSG Audio Scope označený ui_test_mark().
 * @param mark Jméno značky.
 */
static void dt_click_mark_psg(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    dt_frame_psg();
    io.AddMouseButtonEvent(0, true);
    dt_frame_psg();
    io.AddMouseButtonEvent(0, false);
    dt_frame_psg();
    io.AddMousePosEvent(-100.0f, -100.0f);
    dt_frame_psg();
}

/**
 * @brief V241: první údaj stavového řádku PSG Audio Scope je doba záznamu a Clear ji vynuluje.
 *
 * Dřív ukazoval Frame: takty pxCLK od začátku emulace (ne snímky) a Clear
 * čítač vynuloval jen do dalšího ticku, který ho přepsal celkovým časem.
 */
static void test_psg_scope_time_and_clear(void)
{
    ImGuiContext *ctx = dt_context_create();
    g_emulator.paused = false;
    s_gui.showPsgAudioScopeWindow = true;
    g_gdg.total_elapsed.ticks = (uint64_t)GDGCLK_BASE * 100u; /* emulace běží už 100 s */
    dt_frame_psg();
    dt_frame_psg();
    g_gdg.total_elapsed.ticks += (uint64_t)GDGCLK_BASE * 2u; /* další 2 s */
    dt_frame_psg();
    dt_frame_psg();
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Time: 2.00 s", psg_audio_scope_test_status_time(),
                                     "the status line shows the time recorded by the scope");

    dt_click_mark_psg("psg.clear");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Time: 0.00 s", psg_audio_scope_test_status_time(), "Clear resets the time");
    g_gdg.total_elapsed.ticks += (uint64_t)GDGCLK_BASE / 2u;
    dt_frame_psg();
    dt_frame_psg();
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Time: 0.50 s", psg_audio_scope_test_status_time(), "the time runs on from Clear");
    s_gui.showPsgAudioScopeWindow = false;
    g_emulator.paused = true;
    dt_context_destroy(ctx);
}

/**
 * @brief Vykoná export PSG Audio Scope a nakreslí tři snímky; vrátí, co okno ukázalo.
 * @param midi true = MIDI, false = CSV.
 * @param path Cílový soubor.
 * @param out  Výstup hlášení okna.
 */
static void dt_psg_export(bool midi, const char *path, st_PSG_SCOPE_TEST_EXPORT *out)
{
    psg_audio_scope_test_export(midi, path);
    for (int i = 0; i < 3; i++) dt_frame_psg();
    psg_audio_scope_test_export_report(out);
}

/**
 * @brief V237: modál chyby exportu PSG uvádí skutečnou příčinu a úspěch se hlásí.
 *
 * Modál psal vždy Failed to open file for writing, i když selhal zápis nebo
 * zavření souboru; podrobnost byla anglicky mimo překlad a úspěšný export
 * okno neohlásilo.
 */
static void test_psg_scope_export_results(void)
{
    ImGuiContext *ctx = dt_context_create();
    s_gui.showPsgAudioScopeWindow = true;
    for (int i = 0; i < 2; i++) dt_frame_psg();
    gchar *path = g_build_filename(g_get_tmp_dir(), "mz_d12_psg_export.mid", NULL);
    g_remove(path);
    st_PSG_SCOPE_TEST_EXPORT r;

    dt_psg_export(true, path, &r);
    TEST_ASSERT_FALSE_MESSAGE(r.error_shown, "a successful export shows no error");
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(path, G_FILE_TEST_EXISTS), "the MIDI file was written");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(r.status, "mz_d12_psg_export.mid"), "the status line reports the exported file");

    psg_audio_scope_test_fail_stage(2);
    dt_psg_export(true, path, &r);
    TEST_ASSERT_TRUE(r.error_shown);
    TEST_ASSERT_NULL_MESSAGE(strstr(r.error_line, "open"), "a write error is not reported as an open error");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(r.error_line, "Writing"), r.error_line);
    dt_frame_psg();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    dt_frame_psg();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    dt_frame_psg();

    psg_audio_scope_test_fail_stage(3);
    dt_psg_export(false, path, &r);
    TEST_ASSERT_TRUE(r.error_shown);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(r.error_line, "Closing"), r.error_line);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    dt_frame_psg();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    dt_frame_psg();

    psg_audio_scope_test_fail_stage(0);
    gchar *bad = g_build_filename(g_get_tmp_dir(), "mz_d12_no_such_dir", "x.csv", NULL);
    dt_psg_export(false, bad, &r);
    TEST_ASSERT_TRUE(r.error_shown);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(r.error_line, "open"), r.error_line);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(r.error_detail, "x.csv"), "the detail names the file");
    /* modál zavřít: stav exportu je statický a další test by ho zdědil */
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    dt_frame_psg();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    dt_frame_psg();
    g_free(bad);
    g_remove(path);
    g_free(path);
    s_gui.showPsgAudioScopeWindow = false;
    dt_context_destroy(ctx);
}

/* ================================================================
 * PSG Audio Scope: přestavba okna (krok 12b, V236 až V247)
 * ================================================================ */

/**
 * @brief Stiskne a pustí klávesu s modifikátorem nad oknem PSG Audio Scope (dva snímky).
 * @param mod Modifikátor (ImGuiMod_Alt ...), nebo ImGuiKey_None.
 * @param key Klávesa.
 */
static void dt_key_psg(ImGuiKey mod, ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    if (mod != ImGuiKey_None) io.AddKeyEvent(mod, true);
    io.AddKeyEvent(key, true);
    dt_frame_psg();
    io.AddKeyEvent(key, false);
    if (mod != ImGuiKey_None) io.AddKeyEvent(mod, false);
    dt_frame_psg();
}

/**
 * @brief Několik snímků s oknem PSG Audio Scope.
 * @param n Počet snímků.
 */
static void dt_frames_psg(int n)
{
    for (int i = 0; i < n; i++) dt_frame_psg();
}

/**
 * @brief Otevře okno PSG Audio Scope (mono, emulace v pauze), případně mu dá fokus klikem do piano rollu.
 * @param notes_per_channel Kolik ukázkových not zapsat do každého kanálu (0 = žádné).
 * @param focus             true = kliknout do piano rollu (okno dostane fokus).
 */
static void dt_open_psg(unsigned notes_per_channel, bool focus)
{
    g_psg_module.stereo = false;
    g_emulator.paused = true;
    s_gui.showPsgAudioScopeWindow = true;
    dt_frames_psg(2);
    psg_audio_scope_demo_fill(notes_per_channel, 10.0);
    dt_frames_psg(3);
    if (focus) dt_click_mark_psg("psg.roll");
}

/**
 * @brief V245: Clear se se záznamem not nejdřív zeptá; Esc dotaz zavře a nic nesmaže, potvrzení smaže.
 *
 * Clear dřív hned smazal až 8192 not bez potvrzení. Bez not (jen vzorky
 * obálky a doba záznamu) maže dál hned.
 */
static void test_psg_scope_clear_confirm(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_psg(20u, false);
    const unsigned before = psg_audio_scope_total_notes();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(80u, before, "four channels with 20 notes each");

    dt_click_mark_psg("psg.clear");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before, psg_audio_scope_total_notes(), "nothing is deleted before the answer");
    TEST_ASSERT_TRUE_MESSAGE(psg_audio_scope_test_confirm_open(), "Clear with recorded notes asks first");
    dt_key_psg(ImGuiKey_None, ImGuiKey_Escape);
    dt_frames_psg(2);
    TEST_ASSERT_FALSE_MESSAGE(psg_audio_scope_test_confirm_open(), "Esc closes the question");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before, psg_audio_scope_total_notes(), "Esc deletes nothing");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showPsgAudioScopeWindow, "Esc that closes the question keeps the window open");

    dt_click_mark_psg("psg.clear");
    TEST_ASSERT_TRUE(psg_audio_scope_test_confirm_open());
    dt_frames_psg(3);
    dt_click_mark_psg("ui.modal_ok");
    dt_frames_psg(2);
    TEST_ASSERT_FALSE(psg_audio_scope_test_confirm_open());
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0u, psg_audio_scope_total_notes(), "confirming deletes the notes");

    dt_click_mark_psg("psg.clear");
    TEST_ASSERT_FALSE_MESSAGE(psg_audio_scope_test_confirm_open(), "without notes Clear does not ask");
    s_gui.showPsgAudioScopeWindow = false;
    dt_context_destroy(ctx);
}

/**
 * @brief S7 Z3 (b): rozbalená skupina panelu míst souborového dialogu nemá child okno se stejným ID jako svou hlavičku.
 *
 * IGFD kreslil CollapsingHeader(jméno skupiny) a hned BeginChild(jméno
 * skupiny) ve stejném zásobníku ID: dvě různé položky se stejným ID
 * (průzkum konfliktů ID, research/28 kap. 3.2). Hlášku ImGui to nedává
 * (ItemHoverable() se volá jen jednou), kolize je ale skutečná.
 */
static void test_igfd_places_group_child_id(void)
{
    ImGuiContext *ctx = dt_context_create();
    {
        IGFD::FileDialog dlg;
        static const char *k_group = "Places Z3b";
        TEST_ASSERT_TRUE(dlg.AddPlacesGroup(k_group, 1, false, true));
        dlg.SetPlacesPaneShown(true);
        IGFD::FileDialogConfig cfg;
        cfg.path = ".";
        dlg.OpenDialog("dt_places", "Places test", ".txt", cfg);
        for (int i = 0; i < 3; i++) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(50.0f, 50.0f));
            ImGui::SetNextWindowSize(ImVec2(900.0f, 600.0f));
            (void)dlg.Display("dt_places");
            ImGui::EndFrame();
        }
        ImGuiWindow *pane = NULL, *child = NULL;
        for (ImGuiWindow *w : GImGui->Windows) {
            if (!pane && strstr(w->Name, "##placespane")) pane = w;
        }
        TEST_ASSERT_NOT_NULL_MESSAGE(pane, "the places pane is drawn");
        for (ImGuiWindow *w : GImGui->Windows) {
            if (w->ParentWindow == pane && strstr(w->Name, k_group)) child = w;
        }
        TEST_ASSERT_NOT_NULL_MESSAGE(child, "the opened group has its child window");
        const ImGuiID header_id = ImHashStr(k_group, 0, pane->ID);
        TEST_ASSERT_TRUE_MESSAGE(child->ChildId != header_id, "the group child window must not share the ID of the group header");
        dlg.Close();
        ImGui::NewFrame();
        ImGui::EndFrame();
    }
    dt_context_destroy(ctx);
}

/**
 * @brief Odebrání upravované záložky souborového dialogu úpravu ukončí a sousední záložku nepřejmenuje.
 *
 * Dřív se úprava přesunula na sousední záložku, ale pole dál drželo jméno odebrané.
 */
static void test_igfd_remove_place_ends_edit(void)
{
    ImGuiContext *ctx = dt_context_create();
    {
        IGFD::FileDialog dlg;
        static const char *k_group = "Places edit";
        TEST_ASSERT_TRUE(dlg.AddPlacesGroup(k_group, 1, true, true));
        auto *group = dlg.GetPlacesGroupPtr(k_group);
        TEST_ASSERT_NOT_NULL(group);
        TEST_ASSERT_TRUE(group->AddPlace("first", ".", true));
        TEST_ASSERT_TRUE(group->AddPlace("second", "..", true));
        dlg.SetPlacesPaneShown(true);
        IGFD::FileDialogConfig cfg;
        cfg.path = ".";
        dlg.OpenDialog("dt_places_edit", "Places edit test", ".txt", cfg);
        auto frames = [&](int n) {
            for (int i = 0; i < n; i++) {
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(50.0f, 50.0f));
                ImGui::SetNextWindowSize(ImVec2(900.0f, 600.0f));
                (void)dlg.Display("dt_places_edit");
                ImGui::EndFrame();
            }
        };
        frames(3);
        group->selectedPlaceForEdition = 0;
        snprintf(group->editBuffer, sizeof(group->editBuffer), "%s", "first");
        frames(2);
        ImGuiWindow *child = NULL;
        for (ImGuiWindow *w : GImGui->Windows) {
            if (strstr(w->Name, "Places edit##group_child")) child = w;
        }
        TEST_ASSERT_NOT_NULL(child);
        /* druhé tlačítko prvního řádku skupiny (za "+") */
        const ImGuiStyle &style = ImGui::GetStyle();
        const float btn_w = ImGui::CalcTextSize(ICON_IGFD_REMOVE).x + style.FramePadding.x * 2.0f;
        ImGuiIO &io = ImGui::GetIO();
        io.AddMousePosEvent(child->Pos.x + btn_w * 1.5f + style.ItemSpacing.x, child->Pos.y + ImGui::GetFrameHeight() * 0.5f);
        frames(2);
        io.AddMouseButtonEvent(0, true);
        frames(1);
        io.AddMouseButtonEvent(0, false);
        frames(3);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, (int)group->places.size(), "the edited place is removed");
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, group->selectedPlaceForEdition, "the removal ends the edit");
        TEST_ASSERT_EQUAL_STRING("second", group->places[0].name.c_str());
        dlg.Close();
        ImGui::NewFrame();
        ImGui::EndFrame();
    }
    dt_context_destroy(ctx);
}

/**
 * @brief S7 Z7: najetí na pravý text stavového řádku PSG Audio Scope (Time, Notes) ukáže jeho bublinu.
 *
 * Okno volalo ui_tooltip(), který čeká na hover posledního prvku; tím je
 * ale Dummy přes levou část stavového řádku, takže bublina nepřišla nikdy.
 */
static void test_psg_scope_status_right_tooltip(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_psg(20u, false);
    const ImVec4 r = ui_statusline_right_rect();
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "the status line has a right text");
    ImGui::GetIO().AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    const char *tip = NULL;
    for (int i = 0; i < 4; i++) {
        dt_frame_psg();
        if (ui_widgets_test_tooltip_text()) tip = ui_widgets_test_tooltip_text();
    }
    TEST_ASSERT_NOT_NULL_MESSAGE(tip, "hovering Time and Notes shows their tooltip");
    TEST_ASSERT_EQUAL_STRING("Emulated time recorded by the scope since it started or since Clear", tip);
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    dt_frame_psg();
    s_gui.showPsgAudioScopeWindow = false;
    dt_context_destroy(ctx);
}

/**
 * @brief S7 Z5: kanál 3 se jmenuje "(NOISE)" i bez vzorku (po otevření okna v pauze a po Clear).
 *
 * Popisek bral typ jen z posledního vzorku a bez vzorku padal na TONE:
 * po Clear se šumový kanál 3 přejmenoval na "Channel 3 (TONE)". Typ
 * kanálu je u SN76489 dán jeho číslem (psg.c: kanály 0 až 2 tón, 3 šum).
 */
static void test_psg_scope_channel3_noise_label(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_psg(20u, false);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Channel 3 (NOISE)", psg_audio_scope_test_channel_label(0, 3),
                                     "channel 3 is the noise channel also before the first sample");
    TEST_ASSERT_EQUAL_STRING("Channel 0 (TONE)", psg_audio_scope_test_channel_label(0, 0));

    /* vzorky za běhu, pak Clear s potvrzením */
    g_emulator.paused = false;
    dt_frames_psg(3);
    g_emulator.paused = true;
    TEST_ASSERT_EQUAL_STRING("Channel 3 (NOISE)", psg_audio_scope_test_channel_label(0, 3));
    dt_click_mark_psg("psg.clear");
    dt_frames_psg(3);
    dt_click_mark_psg("ui.modal_ok");
    dt_frames_psg(2);
    TEST_ASSERT_EQUAL_UINT(0u, psg_audio_scope_total_notes());
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Channel 3 (NOISE)", psg_audio_scope_test_channel_label(0, 3), "after Clear channel 3 stays NOISE");
    TEST_ASSERT_EQUAL_STRING("Channel 2 (TONE)", psg_audio_scope_test_channel_label(0, 2));
    s_gui.showPsgAudioScopeWindow = false;
    dt_context_destroy(ctx);
}

/**
 * @brief V236, rozhodnutí 9: oddíl LOGS ukazuje soubor, velikost, kontrolku a složku; log píše i se zavřeným oknem.
 *
 * Tlačítko otevře složku logů v systému (v testu se jen zaznamená URI).
 * Logy dřív psaly do pracovního adresáře bez jakékoli zmínky o souboru.
 */
static void test_psg_scope_logs_section(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_psg(0u, false);
    g_emulator.paused = false; /* vzorkuje se jen za běhu */
    dt_click_mark_psg("psg.log_samples");
    dt_frames_psg(3);
    st_PSG_SCOPE_TEST_LOGS lg;
    psg_audio_scope_test_logs(&lg);
    TEST_ASSERT_TRUE_MESSAGE(lg.rec[0], "the recording light of Log samples is on");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(lg.file[0], "psg_scope_samples_"), "the window shows the log file name");
    TEST_ASSERT_TRUE_MESSAGE(lg.size[0][0] != '\0', "the window shows the log file size");
    gchar *cwd = g_get_current_dir();
    TEST_ASSERT_EQUAL_STRING_MESSAGE(cwd, lg.folder, "the window shows the folder of the logs");
    TEST_ASSERT_TRUE_MESSAGE(lg.rows[0] > 0u, "rows are written");
    TEST_ASSERT_FALSE_MESSAGE(lg.rec[1], "Log events stays off");

    /* zavřené okno: log píše dál podle zaškrtávátka */
    const unsigned rows_open = lg.rows[0];
    s_gui.showPsgAudioScopeWindow = false;
    dt_frames_psg(3);
    psg_audio_scope_test_logs(&lg);
    TEST_ASSERT_TRUE_MESSAGE(lg.rows[0] > rows_open, "the log keeps writing with the window closed");
    s_gui.showPsgAudioScopeWindow = true;
    dt_frames_psg(2);

    dt_click_mark_psg("psg.open_folder");
    psg_audio_scope_test_logs(&lg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, strncmp(lg.open_uri, "file:///", 8), "Open folder asks the system to open the folder");

    gchar *full = g_build_filename(cwd, lg.file[0], NULL);
    dt_click_mark_psg("psg.log_samples");
    psg_audio_scope_test_logs(&lg);
    TEST_ASSERT_FALSE_MESSAGE(lg.rec[0], "unchecking stops the log");
    g_remove(full);
    g_free(full);
    g_free(cwd);
    g_emulator.paused = true;
    s_gui.showPsgAudioScopeWindow = false;
    dt_context_destroy(ctx);
}

/**
 * @brief V238: bublina noty piano rollu se ukáže jen při najetí nad okno, ne skrz jiné okno nad ním.
 *
 * Bublina testovala jen polohu myši, takže se ukázala i přes jiné okno,
 * nabídku nebo dialog nad pruhem noty.
 */
static void test_psg_scope_tooltip_only_over_window(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_psg(20u, false);
    dt_frames_psg(2);
    float r[4];
    TEST_ASSERT_TRUE_MESSAGE(psg_audio_scope_test_bar_rect(r), "a note bar is drawn");
    const ImVec2 c((r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f);
    ImGui::GetIO().AddMousePosEvent(c.x, c.y);
    dt_frames_psg(2);
    TEST_ASSERT_TRUE_MESSAGE(psg_audio_scope_test_tooltip_shown(), "hovering a note bar shows its tooltip");

    s_psg_cover_pos = ImVec2(c.x - 60.0f, c.y - 40.0f);
    s_psg_cover_size = ImVec2(160.0f, 100.0f);
    s_psg_cover = true;
    dt_frames_psg(3);
    TEST_ASSERT_FALSE_MESSAGE(psg_audio_scope_test_tooltip_shown(), "no tooltip through another window over the bar");
    s_psg_cover = false;
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    dt_frames_psg(2);
    s_gui.showPsgAudioScopeWindow = false;
    dt_context_destroy(ctx);
}

/**
 * @brief V240: piano roll je po otevření okna ve výchozí velikosti celý vidět (mono i stereo), okno bez posuvníku.
 *
 * Dřív ležel pod okrajem vnitřní rolovací oblasti (rezerva 126 px byla odhad).
 */
static void test_psg_scope_roll_visible_on_open(void)
{
    for (int stereo = 0; stereo < 2; stereo++) {
        ImGuiContext *ctx = dt_context_create();
        s_psg_free_size = true;
        g_psg_module.stereo = (stereo != 0);
        g_emulator.paused = true;
        s_gui.showPsgAudioScopeWindow = true;
        psg_audio_scope_demo_fill(20u, 10.0);
        dt_frames_psg(4);
        const ImVec4 roll = ui_test_rect("psg.roll");
        const ImVec4 content = ui_test_rect("psg.content");
        const char *msg = stereo ? "stereo" : "mono";
        TEST_ASSERT_TRUE_MESSAGE(roll.w > roll.y && content.w > content.y, msg);
        TEST_ASSERT_TRUE_MESSAGE(roll.y >= content.y && roll.w <= content.w, msg);
        ImGuiWindow *w = ImGui::FindWindowByName("###PSGAudioScope");
        TEST_ASSERT_NOT_NULL(w);
        TEST_ASSERT_FALSE_MESSAGE(w->ScrollbarY, msg);
        s_psg_free_size = false;
        s_gui.showPsgAudioScopeWindow = false;
        g_psg_module.stereo = false;
        dt_context_destroy(ctx);
    }
}

/**
 * @brief V239: Esc zavře okno PSG Audio Scope, ale ne když zavírá dotaz; globální zkratky platí i ve fokusu okna.
 *
 * Holé Begin nemělo Esc ani globální zkratky (Alt+F8 = Quick Save).
 */
static void test_psg_scope_esc_and_shortcuts(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_psg(0u, false);
    dt_click_mark_psg("psg.clear"); /* fokus: bez not Clear jen vynuluje dobu záznamu */
    dt_key_psg(ImGuiMod_Alt, ImGuiKey_F8);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_quick_save_calls, "Alt+F8 in the PSG Audio Scope window runs Quick Save");
    dt_key_psg(ImGuiKey_None, ImGuiKey_Escape);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showPsgAudioScopeWindow, "Esc closes the window");

    dt_open_psg(20u, false);
    dt_click_mark_psg("psg.clear");
    TEST_ASSERT_TRUE(psg_audio_scope_test_confirm_open());
    dt_key_psg(ImGuiKey_None, ImGuiKey_Escape);
    dt_frames_psg(2);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showPsgAudioScopeWindow, "Esc that closes the question keeps the window open");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(80u, psg_audio_scope_total_notes(), "Esc that closes the question deletes nothing");
    dt_key_psg(ImGuiKey_None, ImGuiKey_Escape);
    TEST_ASSERT_FALSE(s_gui.showPsgAudioScopeWindow);
    psg_audio_scope_demo_fill(0u, 10.0);
    dt_context_destroy(ctx);
}

/** @brief Dočasný INI soubor testu voleb PSG Audio Scope (pracovní adresář testu). */
#define DT_PSG_INI "test_d12_psg_scope.ini"

/**
 * @brief Klikne na tlačítko + (plus true) nebo - pole tempa PSG Audio Scope.
 * @param plus true = +, false = -.
 */
static void dt_psg_tempo_step(bool plus)
{
    dt_frame_psg();
    ImVec4 field, minus, plus_r;
    ui_widgets_test_stepper_rects(&field, &minus, &plus_r);
    const ImVec4 r = plus ? plus_r : minus;
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, "the tempo stepper is drawn");
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    dt_frame_psg();
    io.AddMouseButtonEvent(0, true);
    dt_frame_psg();
    io.AddMouseButtonEvent(0, false);
    dt_frame_psg();
    io.AddMousePosEvent(-100.0f, -100.0f);
    dt_frame_psg();
}

/**
 * @brief Klikne na segment rozsahu piano rollu (0 = Last 10s, 1 = Last 30s, 2 = All).
 * @param seg Index segmentu.
 */
static void dt_psg_range_click(int seg)
{
    const ImVec4 r = ui_test_rect("psg.range");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, "psg.range");
    const float w = (r.z - r.x) / 3.0f;
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(r.x + w * ((float)seg + 0.5f), (r.y + r.w) * 0.5f);
    dt_frame_psg();
    io.AddMouseButtonEvent(0, true);
    dt_frame_psg();
    io.AddMouseButtonEvent(0, false);
    dt_frame_psg();
    io.AddMousePosEvent(-100.0f, -100.0f);
    dt_frame_psg();
}

/**
 * @brief V245: tempo MIDI exportu a rozsah piano rollu se ukládají do INI [PSG_SCOPE_UI] a po startu obnoví.
 *
 * Dřív se po každém startu vracely na 120 BPM a posledních 10 s.
 */
static void test_psg_scope_persist(void)
{
    ImGuiContext *ctx = dt_context_create();
    int tempo = 0, range = -1;
    {
        st_CFGROOT *r = cfgroot_new(DT_PSG_INI);
        st_CFGMODULE *m = cfgroot_register_new_module(r, (char *)"PSG_SCOPE_UI");
        psg_audio_scope_register_persistence(m);
        dt_open_psg(20u, false);
        psg_audio_scope_test_get_ui(&tempo, &range);
        TEST_ASSERT_EQUAL_INT_MESSAGE(120, tempo, "default tempo");
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, range, "default range Last 10s");
        for (int i = 0; i < 3; i++) dt_psg_tempo_step(true);
        dt_psg_range_click(2);
        psg_audio_scope_test_get_ui(&tempo, &range);
        TEST_ASSERT_EQUAL_INT_MESSAGE(123, tempo, "+ raises the tempo");
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, range, "the segment selects All");
        FILE *fp = fopen(DT_PSG_INI, "w");
        TEST_ASSERT_NOT_NULL(fp);
        r->ini_fp = fp;
        cfgmodule_save(m);
        fclose(fp);
        r->ini_fp = NULL;
        cfgroot_destroy(r);
    }
    /* uživatel volby zase změní, pak nový start načte INI */
    dt_psg_tempo_step(false);
    dt_psg_range_click(0);
    psg_audio_scope_test_get_ui(&tempo, &range);
    TEST_ASSERT_EQUAL_INT(122, tempo);
    TEST_ASSERT_EQUAL_INT(0, range);
    {
        st_CFGROOT *r = cfgroot_new(DT_PSG_INI);
        st_CFGMODULE *m = cfgroot_register_new_module(r, (char *)"PSG_SCOPE_UI");
        psg_audio_scope_register_persistence(m);
        cfgmodule_parse(m);
        cfgmodule_propagate(m);
        psg_audio_scope_cfg_reload();
        cfgroot_destroy(r);
    }
    psg_audio_scope_test_get_ui(&tempo, &range);
    TEST_ASSERT_EQUAL_INT_MESSAGE(123, tempo, "the tempo is restored");
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, range, "the range is restored");
    remove(DT_PSG_INI);
    /* výchozí stav pro další testy */
    for (int i = 0; i < 3; i++) dt_psg_tempo_step(false);
    dt_psg_range_click(0);
    psg_audio_scope_demo_fill(0u, 10.0);
    s_gui.showPsgAudioScopeWindow = false;
    dt_context_destroy(ctx);
}

/**
 * @brief Celé číslo z proměnné prostředí.
 * @param name Jméno proměnné.
 * @param def  Hodnota, když proměnná chybí nebo je prázdná.
 * @return Hodnota proměnné (atoi), jinak @p def.
 */
static int dt_env_int(const char *name, int def)
{
    const gchar *v = g_getenv(name);
    return (v && *v) ? atoi(v) : def;
}

/**
 * @brief Počet vrcholů v seznamech kreslení okna PSG Audio Scope (okno i vnořená okna) po posledním snímku.
 * @return Součet VtxBuffer.Size oken, jejichž jméno obsahuje "PSGAudioScope" nebo "PSGScope".
 */
static int dt_psg_vtx(void)
{
    int vtx = 0;
    for (ImGuiWindow *w : GImGui->Windows) {
        if (w->Name && (strstr(w->Name, "PSGAudioScope") || strstr(w->Name, "PSGScope")) && w->DrawList)
            vtx += w->DrawList->VtxBuffer.Size;
    }
    return vtx;
}

/**
 * @brief Změří snímek s oknem PSG Audio Scope a plným záznamem not (jen s MZTEST_PSG_PERF), V247.
 *
 * Bez rendereru: měří se sestavení seznamu kreslení na procesoru (snímek
 * od NewFrame() po EndFrame() včetně vzorkovacího ticku, okno 720 x 860 px,
 * měřítko 1,0, emulace v pauze); rasterizace ne. Stereo (dva čipy), 1024 not
 * na kanál (strop záznamu, celkem 8192) v posledních 600 s. Scény podle
 * rozsahu piano rollu: "10s" (viditelná je malá část not) a "all" (všechny).
 * Počet snímků MZTEST_PSG_PERF_FRAMES (výchozí 20).
 */
static void test_psg_scope_perf_report(void)
{
    if (!g_getenv("MZTEST_PSG_PERF")) {
        TEST_IGNORE_MESSAGE("set MZTEST_PSG_PERF=1 to measure");
        return;
    }
    ImGuiContext *ctx = dt_context_create();
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    const int frames = dt_env_int("MZTEST_PSG_PERF_FRAMES", 20);
    const bool stereo_was = g_psg_module.stereo;
    g_psg_module.stereo = true;
    g_emulator.paused = true;
    s_gui.showPsgAudioScopeWindow = true;
    struct {
        const char *scene;
        int range;
    } scenes[] = { { "10s", 0 }, { "all", 2 } };
    for (const auto &sc : scenes) {
        psg_audio_scope_demo_fill(1024u, 600.0);
        psg_audio_scope_test_set_range(sc.range);
        for (int i = 0; i < 3; i++) {
            ImGui::NewFrame();
            psg_audio_scope_tick();
            ImGui::SetWindowPos("###PSGAudioScope", ImVec2(40.0f, 40.0f));
            ImGui::SetWindowSize("###PSGAudioScope", ImVec2(720.0f, 860.0f));
            imgui_psg_audio_scope_window(&s_gui.showPsgAudioScopeWindow);
            ImGui::EndFrame();
        }
        double sum = 0.0, worst = 0.0;
        for (int f = 0; f < frames; f++) {
            const gint64 t0 = g_get_monotonic_time();
            ImGui::NewFrame();
            psg_audio_scope_tick();
            imgui_psg_audio_scope_window(&s_gui.showPsgAudioScopeWindow);
            ImGui::EndFrame();
            const double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
            sum += ms;
            if (ms > worst) worst = ms;
        }
        printf("PSG_PERF scene=%s notes=%u frames=%d mean_ms=%.3f max_ms=%.3f vtx=%d\n", sc.scene, psg_audio_scope_total_notes(), frames,
               sum / (double)frames, worst, dt_psg_vtx());
    }
    psg_audio_scope_demo_fill(0u, 10.0);
    psg_audio_scope_test_set_range(0);
    s_gui.showPsgAudioScopeWindow = false;
    g_psg_module.stereo = stereo_was;
    dt_context_destroy(ctx);
}

/* ================================================================
 * Plotter MZ-1P16 (V248, rozhodnutí 10)
 * ================================================================ */

/** @brief Okno plotteru (plotter_window.cpp). */
extern "C" void imgui_plotter_window(bool *p_open);

/** @brief Jeden snímek s oknem plotteru (voláno každý snímek jako v main_window.cpp). */
static void dt_frame_plotter(void)
{
    ImGui::NewFrame();
    imgui_plotter_window(&s_gui.showPlotterWindow);
    ImGui::EndFrame();
}

/**
 * @brief Počet zařazených zásahů mz1p16_set_active a poslední hodnota (vyjme celou frontu zásahů).
 * @param last_active Výstup: argument posledního zásahu (1 = připojit), -1 = žádný.
 * @return Počet zásahů mz1p16_set_active ve frontě.
 */
static int dt_take_set_active_requests(int *last_active)
{
    int n = 0;
    *last_active = -1;
    const char *name = NULL;
    st_DEVICE_REQ_ARGS args;
    while (device_request_test_take_pending(&name, &args)) {
        if (name && strcmp(name, "mz1p16_set_active") == 0) {
            n++;
            *last_active = args.i[0];
        }
    }
    return n;
}

static void dt_frames_plotter(int n);

/**
 * @brief S12 Z2: v GUI okno plotteru = připojení; plotter zapnutý při startu (--mz1p16, INI) okno otevře.
 *
 * Otevření okna zařadí připojení, zavření odpojení (každé jednou, ne
 * v každém snímku). Původní vada V248 (zavřené okno v prvním snímku
 * odpojilo plotter zapnutý volbou --mz1p16 nebo klíčem [MZ1P16] active)
 * se řeší otevřením okna při startu. Změna připojení mimo okno (jádro)
 * okno otevře nebo zavře; odmítnutý zásah se neopakuje.
 */
static void test_plotter_window_is_connection(void)
{
    ImGuiContext *ctx = dt_context_create();
    int last = -1;

    /* start s plotterem zapnutým volbou nebo INI: okno se otevře, nic se neodpojí */
    device_request_clear();
    plotter_window_test_reset_connection();
    mz1p16_emu_set_active(true);
    s_gui.showPlotterWindow = false;
    dt_frames_plotter(3);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showPlotterWindow, "a plotter enabled at startup opens its window");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dt_take_set_active_requests(&last), "the start must not disconnect a plotter enabled at startup");
    TEST_ASSERT_TRUE(mz1p16_emu_get_active());

    /* zavření okna odpojí: jeden zásah, ne v každém snímku */
    s_gui.showPlotterWindow = false;
    dt_frames_plotter(4);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_set_active_requests(&last), "closing the window queues one disconnect");
    TEST_ASSERT_EQUAL_INT(0, last);
    mz1p16_emu_set_active(false); /* zásah provedlo emu vlákno */
    dt_frames_plotter(3);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showPlotterWindow, "the window stays closed after the disconnect");
    TEST_ASSERT_EQUAL_INT(0, dt_take_set_active_requests(&last));

    /* otevření okna připojí */
    s_gui.showPlotterWindow = true;
    dt_frames_plotter(4);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_set_active_requests(&last), "opening the window queues one connect");
    TEST_ASSERT_EQUAL_INT(1, last);
    mz1p16_emu_set_active(true);
    dt_frames_plotter(3);
    TEST_ASSERT_TRUE(s_gui.showPlotterWindow);
    TEST_ASSERT_EQUAL_INT(0, dt_take_set_active_requests(&last));
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Connected", ui_table_tool_test_statusline_left(), "the open window shows a connected plotter");

    /* odpojení mimo okno (jádro): okno se zavře, nic se nezařadí */
    mz1p16_emu_set_active(false);
    dt_frames_plotter(3);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showPlotterWindow, "a disconnect made outside closes the window");
    TEST_ASSERT_EQUAL_INT(0, dt_take_set_active_requests(&last));
    /* připojení mimo okno: okno se otevře */
    mz1p16_emu_set_active(true);
    dt_frames_plotter(3);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showPlotterWindow, "a connect made outside opens the window");
    TEST_ASSERT_EQUAL_INT(0, dt_take_set_active_requests(&last));

    /* odmítnutý zásah (např. při přehrávání záznamu vstupů): neopakuje se, okno zůstane a řekne Not connected */
    s_gui.showPlotterWindow = false;
    dt_frames_plotter(2);
    TEST_ASSERT_EQUAL_INT(1, dt_take_set_active_requests(&last));
    mz1p16_emu_set_active(false);
    dt_frames_plotter(2);
    s_gui.showPlotterWindow = true;
    dt_frames_plotter(6);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_set_active_requests(&last), "a refused connect is not queued again every frame");
    TEST_ASSERT_TRUE(s_gui.showPlotterWindow);
    TEST_ASSERT_EQUAL_STRING("Not connected", ui_table_tool_test_statusline_left());
    s_gui.showPlotterWindow = false;
    dt_frames_plotter(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dt_take_set_active_requests(&last), "closing a window that never connected queues nothing");

    /* start bez plotteru: okno zůstane zavřené a nic se nezařadí */
    plotter_window_test_reset_connection();
    dt_frames_plotter(3);
    TEST_ASSERT_FALSE(s_gui.showPlotterWindow);
    TEST_ASSERT_EQUAL_INT(0, dt_take_set_active_requests(&last));
    device_request_clear();
    dt_context_destroy(ctx);
}

/**
 * @brief Naplní papír plotteru umělou kresbou o @p n tazích (zapisuje přímo do g_mz1p16).
 *
 * Tahy napodobují psaný text: řádky po 400 tazích, krátké úsečky čtyřmi
 * barvami přes celou šířku papíru. Řádek je vysoký @p row_steps kroků, takže
 * výška role je přibližně n / 400 * row_steps kroků.
 *
 * @param n         Počet tahů (nejvýš MZ1P16_MAX_STROKES).
 * @param row_steps Výška řádku textu v krocích motoru.
 * @post g_mz1p16.n_strokes == n, dropped == 0.
 */
static void dt_plotter_fill(uint32_t n, int row_steps)
{
    if (n > MZ1P16_MAX_STROKES) n = MZ1P16_MAX_STROKES;
    mz1p16_emu_lock();
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t h = i * 2654435761u; /* pseudonáhodný otisk indexu */
        const int32_t row = (int32_t)(i / 400u);
        const int32_t col = (int32_t)(i % 400u);
        st_MZ1P16_Stroke *s = &g_mz1p16.strokes[i];
        s->x0 = 4 + (col * 545) / 400;
        s->y0 = row * row_steps + (int32_t)((h >> 8) % 8u);
        s->x1 = s->x0 + (int32_t)((h >> 16) % 5u);
        s->y1 = s->y0 + (int32_t)((h >> 20) % 6u);
        s->color = (uint8_t)((i / 4000u) & 3u);
    }
    g_mz1p16.n_strokes = n;
    g_mz1p16.dropped = 0;
    mz1p16_emu_unlock();
}

/**
 * @brief Počet vrcholů v seznamech kreslení oken plotteru (okno i vnořená okna) po posledním snímku.
 * @return Součet VtxBuffer.Size oken, jejichž jméno obsahuje "Plotter MZ-1P16".
 */
static int dt_plotter_vtx(void)
{
    int vtx = 0;
    for (ImGuiWindow *w : GImGui->Windows) {
        if (w->Name && strstr(w->Name, "Plotter MZ-1P16") && w->DrawList) vtx += w->DrawList->VtxBuffer.Size;
    }
    return vtx;
}

/**
 * @brief Změří snímek s oknem plotteru a plnou kresbou (jen s MZTEST_PL_PERF), V251.
 *
 * Bez rendereru: měří se sestavení seznamu kreslení na procesoru (snímek
 * od NewFrame() po EndFrame(), okno 1000 x 620 px, měřítko 1,0, výchozí
 * zoom okna); rasterizace ne. Tahů je MZ1P16_MAX_STROKES (strop jádra).
 * Scény: "roll" = řádky po 12 krocích (role asi 3900 kroků, viditelná je
 * malá část), "dense" = řádky po 1 kroku (celá kresba asi 330 kroků, skoro
 * celá viditelná). Počet snímků MZTEST_PL_PERF_FRAMES (výchozí 20).
 */
static void test_plotter_perf_report(void)
{
    if (!g_getenv("MZTEST_PL_PERF")) {
        TEST_IGNORE_MESSAGE("set MZTEST_PL_PERF=1 to measure");
        return;
    }
    ImGuiContext *ctx = dt_context_create();
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    const int frames = dt_env_int("MZTEST_PL_PERF_FRAMES", 20);
    struct {
        const char *scene;
        int row_steps;
    } scenes[] = { { "roll", 12 }, { "dense", 1 } };
    s_gui.showPlotterWindow = true;
    for (const auto &sc : scenes) {
        dt_plotter_fill(MZ1P16_MAX_STROKES, sc.row_steps);
        for (int i = 0; i < 3; i++) {
            ImGui::SetWindowPos("###Plotter MZ-1P16##Plotter MZ-1P16", ImVec2(20.0f, 20.0f));
            ImGui::SetWindowSize("###Plotter MZ-1P16##Plotter MZ-1P16", ImVec2(1000.0f, 620.0f));
            dt_frame_plotter();
        }
        double sum = 0.0, worst = 0.0;
        for (int f = 0; f < frames; f++) {
            const gint64 t0 = g_get_monotonic_time();
            dt_frame_plotter();
            const double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
            sum += ms;
            if (ms > worst) worst = ms;
        }
        printf("PL_PERF scene=%s strokes=%u frames=%d mean_ms=%.3f max_ms=%.3f vtx=%d\n", sc.scene, (unsigned)g_mz1p16.n_strokes, frames,
               sum / (double)frames, worst, dt_plotter_vtx());
    }
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    mz1p16_emu_clear_paper();
    dt_context_destroy(ctx);
}

/* ================================================================
 * Plotter MZ-1P16: přestavba okna (krok 12a, V249 až V256)
 * ================================================================ */

/** @brief Klíč souborového dialogu Save... okna plotteru. */
#define DT_PLOTTER_SAVE_KEY "PlotterSavePng"

/** @brief Jeden snímek s oknem plotteru na pevném místě a v pevné velikosti 1000 x 620 px. */
static void dt_frame_plotter_at(void)
{
    ImGui::SetWindowPos("###Plotter MZ-1P16##Plotter MZ-1P16", ImVec2(20.0f, 20.0f));
    ImGui::SetWindowSize("###Plotter MZ-1P16##Plotter MZ-1P16", ImVec2(1000.0f, 620.0f));
    dt_frame_plotter();
}

/**
 * @brief Několik snímků s oknem plotteru.
 * @param n Počet snímků.
 */
static void dt_frames_plotter(int n)
{
    for (int i = 0; i < n; i++) dt_frame_plotter();
}

/**
 * @brief Klikne na prvek okna plotteru označený ui_test_mark(), pak odsune myš.
 * @param mark Jméno značky.
 */
static void dt_click_mark_plotter(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    dt_frame_plotter();
    io.AddMouseButtonEvent(0, true);
    dt_frame_plotter();
    io.AddMouseButtonEvent(0, false);
    dt_frame_plotter();
    io.AddMousePosEvent(-100.0f, -100.0f);
    dt_frame_plotter();
}

/**
 * @brief Stiskne a pustí klávesu s oknem plotteru (dva snímky a jeden navíc).
 * @param key Klávesa.
 */
static void dt_key_plotter(ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    dt_frame_plotter();
    io.AddKeyEvent(key, false);
    dt_frame_plotter();
    dt_frame_plotter();
}

/**
 * @brief Vyjme frontu zásahů a spočítá zásahy daného jména.
 * @param name     Jméno zásahu (např. "mz1p16_reset").
 * @param last_arg Výstup: i[0] posledního takového zásahu, -1 = žádný.
 * @return Počet zásahů daného jména ve frontě (ostatní se zahodí).
 */
static int dt_take_requests(const char *name, int *last_arg)
{
    int n = 0;
    *last_arg = -1;
    const char *nm = NULL;
    st_DEVICE_REQ_ARGS args;
    while (device_request_test_take_pending(&nm, &args)) {
        if (nm && strcmp(nm, name) == 0) {
            n++;
            *last_arg = args.i[0];
        }
    }
    return n;
}

/**
 * @brief Otevře okno plotteru s čistou frontou zásahů (několik snímků, okno má fokus).
 * @param strokes Počet tahů umělé kresby (0 = prázdný papír).
 */
static void dt_open_plotter(uint32_t strokes)
{
    mz1p16_emu_clear_paper();
    if (strokes) dt_plotter_fill(strokes, 12);
    s_gui.showPlotterWindow = true;
    for (int i = 0; i < 3; i++) dt_frame_plotter_at();
    device_request_clear();
}

/**
 * @brief Lišta: Reset, Paper feed a Self-test zařadí totéž co dřív (Reset bez smazání papíru, držení, self-test).
 *
 * Dřív byla tlačítka ve druhém řádku lišty za popiskem Plotter buttons:,
 * self-test s popiskem Run drawing self-test. Přestavba je dává do jedné
 * lišty; volat musí totéž.
 */
static void test_plotter_toolbar_requests(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_plotter(0);
    int arg = -1;

    dt_click_mark_plotter("plotter.reset");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_requests("mz1p16_reset", &arg), "Reset queues a plotter reset");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, arg, "Reset keeps the paper");

    dt_click_mark_plotter("plotter.selftest");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_requests("mz1p16_selftest", &arg), "Self-test queues the drawing self-test");

    /* Paper feed: stisk = drženo, puštění = uvolněno */
    const ImVec4 r = ui_test_rect("plotter.feed");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "plotter.feed");
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    dt_frame_plotter();
    io.AddMouseButtonEvent(0, true);
    dt_frames_plotter(3);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_requests("mz1p16_paper_feed", &arg), "pressing Paper feed queues one press");
    TEST_ASSERT_EQUAL_INT(1, arg);
    io.AddMouseButtonEvent(0, false);
    dt_frames_plotter(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_requests("mz1p16_paper_feed", &arg), "releasing Paper feed queues one release");
    TEST_ASSERT_EQUAL_INT(0, arg);
    io.AddMousePosEvent(-100.0f, -100.0f);
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    device_request_clear();
    dt_context_destroy(ctx);
}

/**
 * @brief Zkoušky myší K1: okno otevřené při viditelné navigaci klávesnicí nemá výchozí fokus na tlačítku lišty.
 *
 * Okno plotteru otevřené z nabídky klávesnicí mělo rámeček fokusu na Clear
 * paper (Save... je bez kresby zakázané), hned ukázalo jeho bublinu bez myši
 * a Enter nebo mezerník by Clear paper stiskly. Prvky lišty teď nejsou
 * výchozím fokusem navigace (ui_toolbar_begin()) a náhradu bez jiného
 * kandidáta zahodí ui_window_end(). Tab na lištu dojde dál.
 */
static void test_plotter_toolbar_no_default_nav_focus(void)
{
    ImGuiContext *ctx = dt_context_create();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.AddMousePosEvent(-100.0f, -100.0f);
    dt_open_plotter(0);
    /* znovu otevřít při viditelné navigaci (jako z nabídky ovládané klávesnicí) */
    s_gui.showPlotterWindow = false;
    dt_frames_plotter(2);
    device_request_clear();
    s_gui.showPlotterWindow = true;
    bool tip_seen = false;
    char tip_text[160] = "";
    io.DeltaTime = 0.2f;
    for (int i = 0; i < 8; i++) {
        ImGui::NewFrame();
        ImGui::SetNavCursorVisible(true);
        imgui_plotter_window(&s_gui.showPlotterWindow);
        ImGui::EndFrame();
        /* jen bubliny lišty plotteru: text poslední bubliny uikit přežívá mezi kontexty testů (stejné číslo snímku) */
        const char *tip = ui_widgets_test_tooltip_text();
        if (tip && (strstr(tip, "plotter") || strstr(tip, "paper") || strstr(tip, "drawing"))) {
            if (!tip_seen) snprintf(tip_text, sizeof(tip_text), "frame %d nav %08X: %.100s", i, (unsigned)GImGui->NavId, ui_widgets_test_tooltip_text());
            tip_seen = true;
        }
    }
    io.DeltaTime = 1.0f / 60.0f;
    const ImGuiID nav_id = GImGui->NavId;
    const bool nav_in_plotter = GImGui->NavWindow && strstr(GImGui->NavWindow->Name, "Plotter") != NULL;
    int arg = -1;
    /* Enter a mezerník nesmí nic stisknout */
    io.AddKeyEvent(ImGuiKey_Enter, true);
    dt_frame_plotter();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    dt_frame_plotter();
    io.AddKeyEvent(ImGuiKey_Space, true);
    dt_frame_plotter();
    io.AddKeyEvent(ImGuiKey_Space, false);
    dt_frames_plotter(2);
    const int resets = dt_take_requests("mz1p16_reset", &arg);
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    device_request_clear();
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    char msg[160];
    snprintf(msg, sizeof(msg), "nav id %08X, nav window %s", (unsigned)nav_id, GImGui->NavWindow ? GImGui->NavWindow->Name : "-");
    TEST_ASSERT_TRUE_MESSAGE(nav_in_plotter, msg);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0u, nav_id, "no toolbar button has the navigation focus after the window opens");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", tip_text, "no tooltip shows without the mouse after the window opens");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, resets, "Enter and Space after opening press no toolbar button (Clear paper resets the plotter)");
    dt_context_destroy(ctx);
}

/**
 * @brief V249: Save... je bez kresby zakázané a s kresbou otevře souborový dialog.
 *
 * Dřív bylo Save... povolené i na prázdném papíře; po výběru souboru se
 * nezapsalo nic a okno nic neřeklo.
 */
static void test_plotter_save_disabled_without_drawing(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_plotter(0);
    dt_click_mark_plotter("plotter.save");
    TEST_ASSERT_FALSE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened(DT_PLOTTER_SAVE_KEY), "Save... is disabled while nothing is drawn");

    dt_plotter_fill(10, 12);
    dt_frames_plotter(2);
    dt_click_mark_plotter("plotter.save");
    TEST_ASSERT_TRUE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened(DT_PLOTTER_SAVE_KEY), "Save... opens the file dialog when there is a drawing");
    ImGuiFileDialog::Instance()->Close();
    dt_frames_plotter(2);
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    mz1p16_emu_clear_paper();
    dt_context_destroy(ctx);
}

/**
 * @brief V250: Clear paper s kresbou se zeptá; Esc dotaz zavře a nic nesmaže, potvrzení zařadí reset se smazáním.
 *
 * Dřív Clear paper kresbu smazal hned, bez dotazu. Prázdný papír se
 * nemá o co ptát: reset se smazáním se zařadí rovnou.
 */
static void test_plotter_clear_confirm(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_plotter(10);
    int arg = -1;

    dt_click_mark_plotter("plotter.clear");
    TEST_ASSERT_TRUE_MESSAGE(plotter_window_test_confirm_open(), "Clear paper asks first");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dt_take_requests("mz1p16_reset", &arg), "nothing is cleared before the answer");

    dt_key_plotter(ImGuiKey_Escape);
    TEST_ASSERT_FALSE_MESSAGE(plotter_window_test_confirm_open(), "Esc closes the question");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dt_take_requests("mz1p16_reset", &arg), "Esc clears nothing");
    TEST_ASSERT_EQUAL_UINT32(10u, g_mz1p16.n_strokes);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showPlotterWindow, "Esc that closes the question keeps the window open");

    dt_click_mark_plotter("plotter.clear");
    TEST_ASSERT_TRUE(plotter_window_test_confirm_open());
    dt_frames_plotter(3);
    dt_click_mark_plotter("ui.modal_ok");
    TEST_ASSERT_FALSE(plotter_window_test_confirm_open());
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_requests("mz1p16_reset", &arg), "confirming queues the reset");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, arg, "the reset clears the paper");

    /* prázdný papír: bez dotazu */
    mz1p16_emu_clear_paper();
    dt_frames_plotter(2);
    dt_click_mark_plotter("plotter.clear");
    TEST_ASSERT_FALSE_MESSAGE(plotter_window_test_confirm_open(), "an empty paper is cleared without a question");
    TEST_ASSERT_EQUAL_INT(1, dt_take_requests("mz1p16_reset", &arg));
    TEST_ASSERT_EQUAL_INT(1, arg);
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    device_request_clear();
    dt_context_destroy(ctx);
}

/**
 * @brief S7 Z1: Self-test s kresbou na papíře se zeptá; Esc nic nezařadí, potvrzení zařadí self-test.
 *
 * Self-test kresbu smaže (mz1p16_emu_run_drawing_selftest() volá
 * mz1p16_clear_drawing()). Dřív se na rozdíl od Clear paper neptal
 * (rozhodnutí D12, doplněk ze zkoušek). Prázdný papír se nemá o co ptát.
 */
static void test_plotter_selftest_confirm(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_plotter(10);
    int arg = -1;

    dt_click_mark_plotter("plotter.selftest");
    TEST_ASSERT_TRUE_MESSAGE(plotter_window_test_confirm_selftest_open(), "Self-test over a drawing asks first");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dt_take_requests("mz1p16_selftest", &arg), "nothing runs before the answer");

    dt_key_plotter(ImGuiKey_Escape);
    TEST_ASSERT_FALSE_MESSAGE(plotter_window_test_confirm_selftest_open(), "Esc closes the question");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dt_take_requests("mz1p16_selftest", &arg), "Esc runs nothing");
    TEST_ASSERT_EQUAL_UINT32(10u, g_mz1p16.n_strokes);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showPlotterWindow, "Esc that closes the question keeps the window open");

    dt_click_mark_plotter("plotter.selftest");
    TEST_ASSERT_TRUE(plotter_window_test_confirm_selftest_open());
    dt_frames_plotter(3);
    dt_click_mark_plotter("ui.modal_ok");
    TEST_ASSERT_FALSE(plotter_window_test_confirm_selftest_open());
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_requests("mz1p16_selftest", &arg), "confirming queues the self-test");

    /* prázdný papír: bez dotazu */
    mz1p16_emu_clear_paper();
    dt_frames_plotter(2);
    dt_click_mark_plotter("plotter.selftest");
    TEST_ASSERT_FALSE_MESSAGE(plotter_window_test_confirm_selftest_open(), "an empty paper runs the self-test without a question");
    TEST_ASSERT_EQUAL_INT(1, dt_take_requests("mz1p16_selftest", &arg));
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    device_request_clear();
    dt_context_destroy(ctx);
}

/**
 * @brief V249: uložení PNG hlásí úspěch ve stavovém řádku a chybu v modálu (soubor, příčina).
 *
 * Dřív selhání otevření souboru i kódování PNG proběhlo tiše a úspěch
 * okno nehlásilo.
 */
static void test_plotter_save_png_results(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_plotter(10);
    gchar *path = g_build_filename(g_get_tmp_dir(), "mz_d12_plotter.png", NULL);
    g_remove(path);

    TEST_ASSERT_TRUE_MESSAGE(plotter_window_test_save_png(path), "saving a drawing succeeds");
    dt_frames_plotter(2);
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, &len, NULL), "the PNG file was written");
    TEST_ASSERT_TRUE(len > 8);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE("\x89PNG", data, 4, "the file is a PNG image");
    g_free(data);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(plotter_window_test_status(), "mz_d12_plotter.png"), "the status line reports the saved file");
    TEST_ASSERT_FALSE(plotter_window_test_error_open());

    gchar *bad = g_build_filename(g_get_tmp_dir(), "mz_d12_no_such_dir", "x.png", NULL);
    TEST_ASSERT_FALSE(plotter_window_test_save_png(bad));
    dt_frames_plotter(2);
    TEST_ASSERT_TRUE_MESSAGE(plotter_window_test_error_open(), "a failed save is reported in a dialog");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(plotter_window_test_error_text(), "Cannot open the file for writing"), plotter_window_test_error_text());
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(plotter_window_test_error_text(), "x.png"), "the dialog names the file");
    dt_key_plotter(ImGuiKey_Escape);
    TEST_ASSERT_FALSE_MESSAGE(plotter_window_test_error_open(), "Esc closes the error dialog");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showPlotterWindow, "closing the error dialog keeps the window open");
    g_free(bad);

    mz1p16_emu_clear_paper();
    TEST_ASSERT_FALSE(plotter_window_test_save_png(path));
    dt_frames_plotter(2);
    TEST_ASSERT_TRUE(plotter_window_test_error_open());
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(plotter_window_test_error_text(), "Nothing is drawn"), plotter_window_test_error_text());
    dt_key_plotter(ImGuiKey_Enter);

    g_remove(path);
    g_free(path);
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    dt_context_destroy(ctx);
}

/** @brief Dočasný INI soubor testu voleb okna plotteru. */
#define DT_PLOTTER_INI "test_d12_plotter.ini"

/**
 * @brief V254: zoom a Show carriage se uloží do INI [PLOTTER_UI] a po novém startu obnoví.
 *
 * Dřív byly obě volby jen statické proměnné okna a po restartu se vrátily
 * na 1,50 a zapnuto.
 */
static void test_plotter_zoom_carriage_persist(void)
{
    ImGuiContext *ctx = dt_context_create();
    {
        st_CFGROOT *r = cfgroot_new(DT_PLOTTER_INI);
        st_CFGMODULE *m = cfgroot_register_new_module(r, (char *)"PLOTTER_UI");
        plotter_window_register_persistence(m);
        /* volby mění uživatel v okně: zoom a přepínač Show carriage na liště */
        dt_open_plotter(0);
        plotter_window_test_set_zoom(2.25f);
        TEST_ASSERT_TRUE(plotter_window_test_show_carriage());
        dt_click_mark_plotter("plotter.carriage");
        TEST_ASSERT_FALSE_MESSAGE(plotter_window_test_show_carriage(), "the toolbar toggle switches Show carriage off");
        FILE *fp = fopen(DT_PLOTTER_INI, "w");
        TEST_ASSERT_NOT_NULL(fp);
        r->ini_fp = fp;
        cfgmodule_save(m);
        fclose(fp);
        r->ini_fp = NULL;
        cfgroot_destroy(r);
    }
    /* nový start: výchozí volby, pak načtení INI */
    plotter_window_test_set_zoom(1.0f);
    {
        st_CFGROOT *r = cfgroot_new(DT_PLOTTER_INI);
        st_CFGMODULE *m = cfgroot_register_new_module(r, (char *)"PLOTTER_UI");
        plotter_window_register_persistence(m);
        cfgmodule_parse(m);
        cfgmodule_propagate(m);
        cfgroot_destroy(r);
    }
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.001f, 2.25f, plotter_window_test_zoom(), "the zoom is restored");
    TEST_ASSERT_FALSE_MESSAGE(plotter_window_test_show_carriage(), "Show carriage is restored");
    remove(DT_PLOTTER_INI);
    plotter_window_test_set_zoom(1.5f);
    /* Show carriage zpět na výchozí (zapnuto) */
    dt_frames_plotter(2);
    dt_click_mark_plotter("plotter.carriage");
    TEST_ASSERT_TRUE(plotter_window_test_show_carriage());
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    dt_context_destroy(ctx);
}

/**
 * @brief V254: Esc zavře okno plotteru (ne pod dotazem); zavření Esc plotter odpojí jako křížek (S12 Z2).
 *
 * Dřív Esc okno nezavřel. Zavření okna (křížek i Esc) zařadí odpojení;
 * stavový řádek otevřeného okna ukazuje Connected.
 */
static void test_plotter_esc_closes(void)
{
    ImGuiContext *ctx = dt_context_create();
    plotter_window_test_reset_connection();
    mz1p16_emu_set_active(true);
    dt_open_plotter(0);
    dt_key_plotter(ImGuiKey_Escape);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showPlotterWindow, "Esc closes the plotter window");
    int last = -1;
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dt_take_set_active_requests(&last), "closing the window with Esc disconnects the plotter");
    TEST_ASSERT_EQUAL_INT(0, last);
    mz1p16_emu_set_active(false); /* zásah provedlo emu vlákno */
    dt_frames_plotter(2);

    /* pod dotazem Esc zavře jen dotaz */
    dt_open_plotter(10);
    mz1p16_emu_set_active(true); /* připojení zařazené otevřením provedlo emu vlákno */
    dt_frames_plotter(2);
    dt_click_mark_plotter("plotter.clear");
    TEST_ASSERT_TRUE(plotter_window_test_confirm_open());
    dt_key_plotter(ImGuiKey_Escape);
    TEST_ASSERT_FALSE(plotter_window_test_confirm_open());
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showPlotterWindow, "Esc under the question keeps the window open");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dt_take_set_active_requests(&last), "Esc that closes the question does not disconnect");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Connected", ui_table_tool_test_statusline_left(), "the status line says the plotter is connected");
    dt_key_plotter(ImGuiKey_Escape);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showPlotterWindow, "the next Esc closes the window");
    TEST_ASSERT_EQUAL_INT(1, dt_take_set_active_requests(&last));
    mz1p16_emu_set_active(false);
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    device_request_clear();
    mz1p16_emu_clear_paper();
    dt_context_destroy(ctx);
}

/**
 * @brief V251: náhled kreslí jen tahy ve viditelné části papíru; kresba, která je celá vidět, se kreslí celá.
 */
static void test_plotter_draws_visible_strokes(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_plotter(0);
    dt_plotter_fill(4000, 12); /* 10 řádků po 12 krocích: celá kresba je vidět */
    dt_frames_plotter(2);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(4000u, plotter_window_test_drawn(), "a drawing that fits is drawn completely");
    dt_plotter_fill(MZ1P16_MAX_STROKES, 12); /* role asi 3900 kroků */
    dt_frames_plotter(2);
    const uint32_t drawn = plotter_window_test_drawn();
    TEST_ASSERT_TRUE_MESSAGE(drawn > 0u, "the visible part of a long roll is drawn");
    TEST_ASSERT_TRUE_MESSAGE(drawn < MZ1P16_MAX_STROKES / 4u, "strokes outside the visible part are skipped");
    s_gui.showPlotterWindow = false;
    dt_frame_plotter();
    mz1p16_emu_clear_paper();
    dt_context_destroy(ctx);
}

/* ================================================================
 * Debugger: File > Load MZF into RAM... (rozhodnutí 4)
 * ================================================================ */

/**
 * @brief Zapíše testovací soubor MZF: typ 01h, jméno TEST, 16 bajtů 0A0h až 0AFh na 3000h, spuštění 3005h.
 * @return Cesta (uvolní volající g_free()).
 */
static gchar *dt_write_test_mzf(void)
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
    gchar *path = g_build_filename(g_get_tmp_dir(), "mz_d12_load.mzf", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *)buf, sizeof(buf), NULL));
    return path;
}

/**
 * @brief Rozhodnutí 4: File > Load MZF into RAM... otevře dialog MZF, načte soubor do RAM na fstrt a nespustí ho.
 *
 * Položka dřív nedělala nic (TODO v dbg_topmenu.cpp). Načtení jde přes
 * DBGAPI_CMD_MEDIA_LOAD_MZF (napodobené emu vlákno se skutečným jádrem):
 * RAM na fstrt má obsah těla, PC a pauza zůstávají, hláška uvádí soubor,
 * rozsah, velikost a adresu spuštění; chyba souboru má vlastní hlášku.
 */
static void test_debugger_load_mzf(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_debugger_paused();
    gchar *path = dt_write_test_mzf();
    for (int i = 0; i < 16; i++) debugger_memory_write_byte((uint16_t)(0x3000 + i), 0x00);
    const uint16_t pc_before = g_mzarch_main.cpu->pc;

    TEST_ASSERT_TRUE_MESSAGE(dbg_load_mzf_file(path), "loading a valid MZF file succeeds");
    for (int i = 0; i < 16; i++) TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xA0 + i, debugger_memory_read_byte((uint16_t)(0x3000 + i)), "the body is in RAM at fstrt");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(pc_before, g_mzarch_main.cpu->pc, "the program was not started (PC unchanged)");
    TEST_ASSERT_TRUE_MESSAGE(EMULATOR_TEST_PAUSED, "the emulation stays paused");
    const char *t = dbg_load_mzf_test_result_text();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t, "mz_d12_load.mzf"), t);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t, "0x3000"), t);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t, "0x300F"), t);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t, "16 bytes"), t);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(t, "0x3005"), t);
    dt_frames(2);
    /* rozhodnutí Michala 2026-11-24: úspěch hlásí jen stavový řádek, celý text je v jeho bublině */
    TEST_ASSERT_FALSE_MESSAGE(dbg_load_mzf_test_result_open(), "a successful load opens no dialog");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ui_table_tool_test_statusline_left(), "Loaded mz_d12_load.mzf"),
                                 ui_table_tool_test_statusline_left());
    {
        ImVec4 led;
        float left_x = 0.0f;
        ui_table_tool_test_statusline_led(&led, &left_x);
        TEST_ASSERT_TRUE_MESSAGE(led.w > led.y, "the status line has its light");
        ImGui::GetIO().AddMousePosEvent(left_x + 40.0f, (led.y + led.w) * 0.5f);
        /* bublina čeká na klid myši (ImGuiHoveredFlags_ForTooltip), proto víc snímků */
        const char *tip = NULL;
        for (int i = 0; i < 40; i++) {
            dt_frame();
            const char *t = ui_widgets_test_tooltip_text();
            if (t && strstr(t, "mz_d12_load.mzf")) tip = t;
        }
        TEST_ASSERT_NOT_NULL_MESSAGE(tip, "hovering the status line shows the whole result");
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(tip, "was loaded into RAM"), tip);
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(tip, "The program was not started."), tip);
        dt_mouse_away();
    }
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "a successful load keeps the Debugger open");

    /* chybějící soubor: chyba dál v modálu */
    gchar *missing = g_build_filename(g_get_tmp_dir(), "mz_d12_no_such_file.mzf", NULL);
    g_remove(missing);
    TEST_ASSERT_FALSE(dbg_load_mzf_file(missing));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(dbg_load_mzf_test_result_text(), "Cannot open the MZF file"), dbg_load_mzf_test_result_text());
    dt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(dbg_load_mzf_test_result_open(), "an error is shown in a dialog");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ui_table_tool_test_statusline_left(), "Not loaded: mz_d12_no_such_file.mzf"),
                                 ui_table_tool_test_statusline_left());
    dt_key(ImGuiKey_Escape);
    dt_frames(2);
    TEST_ASSERT_FALSE(dbg_load_mzf_test_result_open());
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDebuggerWindow, "Esc closing the result dialog keeps the Debugger open");
    g_free(missing);

    /* položka nabídky otevře souborový dialog */
    dt_click_debugger_menubar(12.0f);
    TEST_ASSERT_TRUE_MESSAGE(dt_popup_open(), "the File menu is open");
    dt_click_mark("dbg.file_load_mzf");
    TEST_ASSERT_TRUE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened("DbgLoadMzfFch"), "File > Load MZF into RAM... opens the file dialog");
    ImGuiFileDialog::Instance()->Close();
    dt_frames(2);

    g_remove(path);
    g_free(path);
    dt_context_destroy(ctx);
}

/** @brief Počet chybových hlášek jádra (baseui_error(); v GUI okno zpráv). */
static int s_core_error_msgs = 0;

/**
 * @brief Náhrada baseui_show_error_message() (stub app_stubs.c je weak): počítá chybové hlášky jádra.
 * @param format Formát printf. @param ... Argumenty.
 */
extern "C" void baseui_show_error_message(char *format, ...)
{
    va_list args;
    va_start(args, format);
    fprintf(stderr, "[test] baseui_show_error_message: ");
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    va_end(args);
    s_core_error_msgs++;
}

/**
 * @brief Zapíše do dočasného adresáře soubor zadané délky (prvních až 144 B testovacího MZF).
 * @param file Jméno souboru. @param len Délka (nejvýš 144).
 * @return Cesta (g_free()).
 */
static gchar *dt_write_mzf_prefix(const char *file, size_t len)
{
    gchar *full = dt_write_test_mzf();
    gchar *data = NULL;
    gsize data_len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(full, &data, &data_len, NULL));
    TEST_ASSERT_TRUE(len <= data_len);
    g_remove(full);
    g_free(full);
    gchar *path = g_build_filename(g_get_tmp_dir(), file, NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(path, data, (gssize)len, NULL));
    g_free(data);
    return path;
}

/**
 * @brief K3: chyba Load MZF into RAM se ukáže jen jednou (modál okna Debugger), bez hlášky jádra navíc.
 *
 * Jádro (CMT hack) při chybě souboru samo volá baseui_error(), které v GUI
 * zařadí okno zpráv; po zavření modálu okna Debugger by se tak ukázala
 * druhá hláška o téže chybě (s interním jménem funkce a číslem řádku).
 * Soubor, který nejde otevřít, s krátkou hlavičkou a s krátkým tělem.
 */
static void test_debugger_load_mzf_single_message(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_open_debugger_paused();
    s_core_error_msgs = 0;

    gchar *missing = g_build_filename(g_get_tmp_dir(), "mz_d12_no_such_file.mzf", NULL);
    g_remove(missing);
    TEST_ASSERT_FALSE(dbg_load_mzf_file(missing));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(dbg_load_mzf_test_result_text(), "Cannot open the MZF file"), dbg_load_mzf_test_result_text());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_core_error_msgs, "a missing file is reported once, not also by the emulator core");
    g_free(missing);

    gchar *short_hdr = dt_write_mzf_prefix("mz_d12_short_header.mzf", 100);
    TEST_ASSERT_FALSE(dbg_load_mzf_file(short_hdr));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(dbg_load_mzf_test_result_text(), "header is not valid"), dbg_load_mzf_test_result_text());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_core_error_msgs, "a short header is reported once, not also by the emulator core");
    g_remove(short_hdr);
    g_free(short_hdr);

    gchar *short_body = dt_write_mzf_prefix("mz_d12_short_body.mzf", 128 + 8);
    TEST_ASSERT_FALSE(dbg_load_mzf_file(short_body));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(dbg_load_mzf_test_result_text(), "body of the MZF file"), dbg_load_mzf_test_result_text());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_core_error_msgs, "a short body is reported once, not also by the emulator core");
    g_remove(short_body);
    g_free(short_body);

    dt_frames(2);
    dt_key(ImGuiKey_Escape);
    dt_frames(2);
    dt_context_destroy(ctx);
}

/* ================================================================
 * Hláška snapshotu (Quick Save) při více viewportech (D1)
 * ================================================================ */

extern "C" void imgui_snapshot_notification(void);
extern "C" void snapshot_notification_show(const char *message, bool is_error);

/** @brief Stav overlay menu pro snapshot_notification.cpp (test overlay nelinkuje). */
static bool s_overlay_open = false;
/** @brief Stub overlay.cpp: je otevřené overlay menu? */
bool imgui_overlay_is_open(void) { return s_overlay_open; }

/** @brief Jeden snímek s hláškou snapshotu, zakončený obsluhou oken systému. */
static void dt_frame_toast(void)
{
    ImGui::NewFrame();
    imgui_snapshot_notification();
    ImGui::EndFrame();
    ImGui::UpdatePlatformWindows();
}

/**
 * @brief Ověří, že okno hlášky leží v hlavním viewportu (hlavním okně emulátoru).
 * @param msg Popis situace do zprávy testu.
 */
static void dt_expect_toast_in_main_window(const char *msg)
{
    ImGuiWindow *toast = ImGui::FindWindowByName("##SnapshotNotification");
    TEST_ASSERT_NOT_NULL_MESSAGE(toast, msg);
    TEST_ASSERT_TRUE_MESSAGE(toast->WasActive, msg);
    const ImGuiViewport *mvp = ImGui::GetMainViewport();
    const ImRect main_rect(mvp->Pos, ImVec2(mvp->Pos.x + mvp->Size.x, mvp->Pos.y + mvp->Size.y));
    TEST_ASSERT_TRUE_MESSAGE(main_rect.Contains(toast->Rect()), msg);
    TEST_ASSERT_TRUE_MESSAGE(toast->Viewport == mvp, msg);
}

/**
 * @brief D1: hláška Quick Save (a ostatní hlášky snapshotu) leží vždy v hlavním okně, i při více viewportech.
 *
 * Poloha "dole uprostřed" se počítala z io.DisplaySize bez počátku hlavního
 * viewportu; počátek se přičetl jen při otevřeném overlay menu. S více
 * viewporty jsou souřadnice oken souřadnice plochy, takže hláška skončila
 * jako samostatné okno systému mimo hlavní okno (zkouška 12-0, altkeys 03).
 */
static void test_snapshot_toast_in_main_window(void)
{
    ImGuiContext *ctx = dt_context_create();
    dt_viewports_enable(ImVec2(1500.0f, 300.0f));
    s_overlay_open = false;
    snapshot_notification_show("Quick Save OK", false);
    for (int i = 0; i < 3; i++) dt_frame_toast();
    dt_expect_toast_in_main_window("the toast lies in the main window with the overlay closed");

    s_overlay_open = true;
    snapshot_notification_show("Snapshot saved", false);
    for (int i = 0; i < 3; i++) dt_frame_toast();
    dt_expect_toast_in_main_window("the toast lies in the main window with the overlay open");
    s_overlay_open = false;
    dt_context_destroy(ctx);
}

/* ================================================================
 * Rámec Unity
 * ================================================================ */

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    dbgapi_init(&g_dbgapi_cmdrq_queue);
    g_atomic_int_set(&s_emu_stop, 0);
    s_emu_thread = g_thread_new("fake-emu", dt_emu_thread, NULL);
    ui_window_set_global_shortcuts(dt_global_shortcuts);
    memset(&s_gui, 0, sizeof(s_gui));
    s_step_into_calls = s_step_over_calls = s_run_calls = s_pause_calls = s_run_to_calls = 0;
    s_load_snapshot_calls = s_quick_save_calls = 0;
    s_addr_field[0] = '\0';
    s_open_list_ctx = false;
    g_emulator.paused = false;
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) dt_context_destroy(ImGui::GetCurrentContext());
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
    RUN_TEST(test_iconbar_alt_f7_f8);
    RUN_TEST(test_debugger_esc_in_field_and_menu);
    RUN_TEST(test_show_in_closed_extra_disasm);
    RUN_TEST(test_vkbd_release_anywhere);
    RUN_TEST(test_vkbd_drag_keeps_window);
    RUN_TEST(test_psg_scope_time_and_clear);
    RUN_TEST(test_psg_scope_export_results);
    RUN_TEST(test_psg_scope_clear_confirm);
    RUN_TEST(test_psg_scope_channel3_noise_label);
    RUN_TEST(test_psg_scope_status_right_tooltip);
    RUN_TEST(test_igfd_places_group_child_id);
    RUN_TEST(test_igfd_remove_place_ends_edit);
    RUN_TEST(test_psg_scope_logs_section);
    RUN_TEST(test_psg_scope_tooltip_only_over_window);
    RUN_TEST(test_psg_scope_roll_visible_on_open);
    RUN_TEST(test_psg_scope_esc_and_shortcuts);
    RUN_TEST(test_psg_scope_persist);
    RUN_TEST(test_psg_scope_perf_report);
    RUN_TEST(test_plotter_window_is_connection);
    RUN_TEST(test_plotter_toolbar_requests);
    RUN_TEST(test_plotter_toolbar_no_default_nav_focus);
    RUN_TEST(test_plotter_save_disabled_without_drawing);
    RUN_TEST(test_plotter_clear_confirm);
    RUN_TEST(test_plotter_selftest_confirm);
    RUN_TEST(test_plotter_save_png_results);
    RUN_TEST(test_plotter_zoom_carriage_persist);
    RUN_TEST(test_plotter_esc_closes);
    RUN_TEST(test_plotter_draws_visible_strokes);
    RUN_TEST(test_plotter_perf_report);
    RUN_TEST(test_debugger_load_mzf);
    RUN_TEST(test_debugger_load_mzf_single_message);
    RUN_TEST(test_snapshot_toast_in_main_window);
    const int result = UNITY_END();
    return result;
}
