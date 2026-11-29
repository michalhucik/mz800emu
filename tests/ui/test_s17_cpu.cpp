/**
 * @file test_s17_cpu.cpp
 * @brief Test okna CPU Registers (S17 bod 5): velikost okna nezávisí na tom, zda už dorazila data z emulátoru;
 *        položky oddílu Cycles & raster se neposouvají s počtem číslic (S39 L1).
 *
 * Okno má automatickou velikost podle obsahu (ImGuiWindowFlags_AlwaysAutoResize).
 * Řádky VECA / ISRA a VECB / ISRB (vektory Z80 PIO) se dřív kreslily až po
 * první dávce dat z emulátoru (pio_valid), takže se okno otevřelo menší
 * a po první obnově dat povyrostlo o dva řádky a o rozdíl šířky popisků.
 * Prohlídka oken (tools/tour.ps1) proto mezi běhy vracela dvě velikosti
 * (při měřítku 1,75: 469 x 428 a 495 x 502) podle toho, zda snímek padl
 * před první obnovu, nebo za ni.
 *
 * Test kreslí skutečné okno (cpu_window.cpp, dbg_cpu_panel.cpp) bez okna
 * SDL a bez rendereru; fronta dbgapi má napodobené emu vlákno nad
 * skutečným jádrem (dávka DBGAPI_CMD_GET_CPU_PANEL_BATCH). Takt obnovy
 * debuggeru (dbg_disassembled_frame_init()) nahrazuje stub, kterým test
 * obnovu dat povoluje.
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
#include "emulator/emulator.h"
}

#include "debugger/debugger.h"
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/dbgapi_emu.h"
#include "emulator/debugger/dbgapi_ui.h"
#include "mzarch/mzarch_config.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/cpu_window/cpu_window.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/debugger/sections/dbg_cpu_panel.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/** @brief Stabilní ID okna CPU Registers. */
#define SC_WINDOW_ID "###cpu_window"

/* ================================================================
 * Stuby
 * ================================================================ */

/** @brief true = takt obnovy v příštím snímku povolí čtení dat z emulátoru (should_refresh). */
static bool s_refresh_now = false;

/**
 * @brief Stub taktu obnovy debuggeru: obnovu dat povoluje test (s_refresh_now), ne čas.
 */
void dbg_disassembled_frame_init(void)
{
    g_dbg_ui.refresh.should_refresh = s_refresh_now;
}

/** @brief Stub skoku výpisu Disassembly na adresu (tlačítko ">" u registru); test ho nevolá. */
void dbg_disasm_show_in_slot(int slot_idx, uint16_t addr)
{
    (void)slot_idx;
    (void)addr;
}

/** @brief Stub přidání breakpointu z kontextové nabídky registru; test ho nevolá. */
extern "C" bool dbg_ui_bp_add(uint16_t addr, int *out_id)
{
    (void)addr;
    if (out_id) *out_id = -1;
    return false;
}

/** @brief Stub pozastavení emulace (tichá auto-pauza při úpravě registru, debugger_state.cpp); test ho nevolá. */
extern "C" bool dbg_ui_pause(void)
{
    return true;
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
static gpointer sc_emu_thread(gpointer user_data)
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
 * Kontext ImGui a snímky
 * ================================================================ */

/**
 * @brief Založí kontext ImGui s písmy aplikace.
 * @return Nový kontext (aktuální).
 */
static ImGuiContext *sc_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.DisplaySize = ImVec2(2400.0f, 1600.0f);
    io.DeltaTime = 0.05f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z sc_context_create().
 * @param ctx Kontext.
 */
static void sc_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/**
 * @brief Několik snímků s oknem CPU Registers.
 * @param n Počet snímků.
 */
static void sc_frames(int n)
{
    for (int i = 0; i < n; i++) {
        ImGui::NewFrame();
        cpu_window_render(&s_gui.showCpuWindow);
        ImGui::EndFrame();
    }
}

/* ================================================================
 * Testy
 * ================================================================ */

/**
 * @brief Okno CPU Registers má stejnou velikost před první dávkou dat z emulátoru i po ní.
 *
 * Před opravou: bez dat chyběly řádky vektorů Z80 PIO (MZ-800, MZ-1500)
 * a okno po první obnově dat povyrostlo.
 */
static void test_cpu_window_size_does_not_depend_on_data(void)
{
    ImGuiContext *ctx = sc_context_create();
    s_gui.showCpuWindow = true;
    s_refresh_now = false;
    sc_frames(4);
    ImGuiWindow *w = ImGui::FindWindowByName(SC_WINDOW_ID);
    TEST_ASSERT_NOT_NULL_MESSAGE(w, "the CPU Registers window must be drawn");
    const ImVec2 before = w->Size;
    /* první dávka dat */
    s_refresh_now = true;
    sc_frames(1);
    s_refresh_now = false;
    sc_frames(4);
    const ImVec2 after = w->Size;
    char msg[160];
    snprintf(msg, sizeof(msg), "CPU Registers %.0f x %.0f before the first data, %.0f x %.0f after (HAVE_PIOZ80 = %d)", before.x, before.y, after.x,
             after.y, (int)HAVE_PIOZ80);
    printf("%s\n", msg);
    TEST_ASSERT_TRUE_MESSAGE(before.x > 50.0f && before.y > 50.0f, msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, after.x, before.x, msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, after.y, before.y, msg);
    sc_context_destroy(ctx);
}

/**
 * @brief Poloha značky ui_test_mark() vůči levému hornímu rohu okna CPU Registers.
 * @param w    Okno CPU Registers.
 * @param mark Jméno značky.
 * @return Obdélník (x0, y0, x1, y1) v pixelech od levého horního rohu okna; nulový, když se značka nekreslila.
 */
static ImVec4 sc_mark_rel(const ImGuiWindow *w, const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    if (r.z <= r.x) return ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    return ImVec4(r.x - w->Pos.x, r.y - w->Pos.y, r.z - w->Pos.x, r.w - w->Pos.y);
}

/** @brief Polohy položek oddílu Cycles & raster, které se nesmějí posouvat s délkou čísel. */
typedef struct {
    float set0_x0;       /**< levá hrana tlačítka Set0 */
    float line_label_x0; /**< levá hrana popisku Line */
    float col_label_x0;  /**< levá hrana popisku Col */
    float col_x1;        /**< pravá hrana hodnoty Col (konec řádku Frame / Line / Col) */
    float total_x1;      /**< pravá hrana hodnoty Total cyc (čísla zarovnaná doprava) */
    float frame_x1;      /**< pravá hrana hodnoty Frame */
} st_SC_RASTER_LAYOUT;

/**
 * @brief Nastaví čítače oddílu Cycles & raster, nakreslí několik snímků a změří polohy položek.
 * @param w Okno CPU Registers.
 * @param frame, line, col, total, frame_cyc, origin Hodnoty pro dbg_cpu_panel_test_set_counters().
 * @return Polohy položek vůči oknu.
 */
static st_SC_RASTER_LAYOUT sc_raster_layout(const ImGuiWindow *w, uint32_t frame, uint16_t line, uint16_t col, uint32_t total,
                                            uint32_t frame_cyc, uint32_t origin)
{
    dbg_cpu_panel_test_set_counters(frame, line, col, total, frame_cyc, origin);
    sc_frames(3);
    st_SC_RASTER_LAYOUT l;
    l.set0_x0 = sc_mark_rel(w, "cpu.set0").x;
    l.line_label_x0 = sc_mark_rel(w, "cpu.raster_line_label").x;
    l.col_label_x0 = sc_mark_rel(w, "cpu.raster_col_label").x;
    l.col_x1 = sc_mark_rel(w, "cpu.raster_col").z;
    l.total_x1 = sc_mark_rel(w, "cpu.total").z;
    l.frame_x1 = sc_mark_rel(w, "cpu.raster_frame").z;
    return l;
}

/**
 * @brief Oddíl Cycles & raster: Set0, popisky Line a Col a pravé hrany hodnot stojí stejně pro čísla s 1
 *        a s 10 číslicemi (rozdíl 0 px), při měřítku 100 % i 175 %.
 *
 * Před S39 byl řádek Frame / Line / Col jeden text (delší číslo posunulo
 * vše za ním) a sloupec hodnot tabulky čítačů měl šířku podle čísla, takže
 * se tlačítko Set0 posouvalo.
 */
static void test_cpu_raster_items_do_not_move_with_digits(void)
{
    static const float k_monitor[] = {1.0f, 1.75f};
    for (int s = 0; s < 2; s++) {
        ui_scale_set_monitor(k_monitor[s]);
        ImGuiContext *ctx = sc_context_create();
        s_gui.showCpuWindow = true;
        s_refresh_now = false;
        sc_frames(2);
        ImGuiWindow *w = ImGui::FindWindowByName(SC_WINDOW_ID);
        TEST_ASSERT_NOT_NULL_MESSAGE(w, "the CPU Registers window must be drawn");
        /* oddíl Cycles & raster je výchozí sbalený: rozbalit přes paměť stavu okna */
        w->StateStorage.SetInt(ImGui::GetIDWithSeed("###cpu_raster_header", NULL, w->ID), 1);
        s_refresh_now = true;
        sc_frames(1);
        s_refresh_now = false;
        sc_frames(2);

        const st_SC_RASTER_LAYOUT a = sc_raster_layout(w, 1u, 2u, 3u, 5u, 4u, 0u);
        const st_SC_RASTER_LAYOUT b = sc_raster_layout(w, 4294967295u, 65535u, 65535u, 4294967295u, 4294967295u, 0u);
        char msg[320];
        snprintf(msg, sizeof(msg),
                 "monitor scale %.2f: Set0 x %.1f / %.1f, Line x %.1f / %.1f, Col x %.1f / %.1f, end of Col %.1f / %.1f, "
                 "end of Total cyc %.1f / %.1f, end of Frame %.1f / %.1f (1 digit / 10 digits)",
                 (double)k_monitor[s], a.set0_x0, b.set0_x0, a.line_label_x0, b.line_label_x0, a.col_label_x0, b.col_label_x0,
                 a.col_x1, b.col_x1, a.total_x1, b.total_x1, a.frame_x1, b.frame_x1);
        printf("%s\n", msg);
        TEST_ASSERT_TRUE_MESSAGE(a.set0_x0 > 0.0f && a.line_label_x0 > 0.0f && a.col_x1 > 0.0f && a.total_x1 > 0.0f, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(a.set0_x0, b.set0_x0, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(a.line_label_x0, b.line_label_x0, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(a.col_label_x0, b.col_label_x0, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(a.col_x1, b.col_x1, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(a.total_x1, b.total_x1, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(a.frame_x1, b.frame_x1, msg);
        sc_context_destroy(ctx);
    }
}

/** @brief Příprava testu (rozhraní Unity): fronta dbgapi, napodobené emu vlákno, měřítko 100 %. */
void setUp(void)
{
    dbgapi_init(&g_dbgapi_cmdrq_queue);
    g_atomic_int_set(&s_emu_stop, 0);
    s_emu_thread = g_thread_new("fake-emu", sc_emu_thread, NULL);
    memset(&s_gui, 0, sizeof(s_gui));
    s_refresh_now = false;
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test, a emu vlákno. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) sc_context_destroy(ImGui::GetCurrentContext());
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
    RUN_TEST(test_cpu_window_size_does_not_depend_on_data);
    RUN_TEST(test_cpu_raster_items_do_not_move_with_digits);
    return UNITY_END();
}
