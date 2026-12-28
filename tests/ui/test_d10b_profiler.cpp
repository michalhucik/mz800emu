/**
 * @file   test_d10b_profiler.cpp
 * @brief  Testy okna CPU Profiler (záložky Functions, Per PC a Coverage) bez okna systému.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui. Agregát profileru funkcí
 * dostává záložka Functions přes dbg_profiler_test_inject() (obnova z jádra
 * je pak vypnutá). Data pokrytí (dbg_cov_data_*()) a skoky do jiných oken
 * nahrazují stuby tohoto souboru.
 *
 * S proměnnou prostředí MZTEST_PF_PERF měří test_functions_perf_report() čas
 * snímku okna se záložkou Functions (jinak je měření přeskočené).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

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
#include "emulator/debugger/callstack.h"
#include "emulator/debugger/profiler.h"
#include "emulator/debugger/symbols/sym_db.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
}

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/profiler/profiler_window.h"
#include "ui-imgui/debugger/sections/dbg_coverage.h"
#include "ui-imgui/debugger/sections/dbg_coverage_data.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/sections/dbg_profiler.h"
#include "ui-imgui/debugger/sections/dbg_profiler_pc.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui_test_imgui_errors.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/* ================================================================
 * Stuby skoků do jiných oken
 * ================================================================ */

/** @brief Počet volání stubu skoku do disassembleru, poslední slot a adresa. */
static int s_disasm_calls = 0;
static int s_disasm_slot = -1;
static unsigned s_disasm_addr = 0;
/** @brief Počet volání stubu dbg_ui_bp_add() a poslední adresa. */
static int s_bp_calls = 0;
static unsigned s_bp_addr = 0;

/** @brief Stub přípravy souborového dialogu (skutečná je v ui-imgui/filechooser). */
void imgui_filechooser_prepare_config(baseui_fchooser_category_t cat, IGFD::FileDialogConfig &config)
{
    (void)cat;
    (void)config;
}

void dbg_disasm_show_in_slot(int slot_idx, uint16_t addr)
{
    s_disasm_calls++;
    s_disasm_slot = slot_idx;
    s_disasm_addr = addr;
}

extern "C" bool dbg_ui_bp_add(uint16_t addr, int *out_id)
{
    s_bp_calls++;
    s_bp_addr = addr;
    if (out_id) *out_id = 1;
    return true;
}

/* ================================================================
 * Stuby příkazů profileru (dbgapi_helpers.h)
 * ================================================================ */

/** @brief Počet volání stubu dbg_ui_profiler_set_active() a poslední požadovaný stav. */
static int s_pf_active_calls = 0;
static bool s_pf_active_last = false;
/** @brief Počet volání stubu dbg_ui_profiler_reset(). */
static int s_pf_reset_calls = 0;
/** @brief Počet volání stubu dbg_ui_profiler_pc() podle operace (en_DBGAPI_PROFILER_PC_OP). */
static int s_pc_op_calls[8];
/** @brief Řádky, které vrací stub operace GET záložky Per PC. */
static st_PROFILER_PC_ROW s_pc_rows[16];
/** @brief Počet řádků s_pc_rows. */
static int s_pc_n_rows = 0;
/** @brief Souhrn, který vrací stub záložky Per PC. */
static st_PROFILER_PC_SUMMARY s_pc_summary;

extern "C" bool dbg_ui_profiler_get(st_DBGAPI_PROFILER_GET_PARAM *p)
{
    (void)p;
    return false;
}

extern "C" bool dbg_ui_profiler_set_active(bool active)
{
    s_pf_active_calls++;
    s_pf_active_last = active;
    return true;
}

extern "C" bool dbg_ui_profiler_reset(void)
{
    s_pf_reset_calls++;
    return true;
}

extern "C" bool dbg_ui_profiler_pc(st_DBGAPI_PROFILER_PC_PARAM *p, int timeout_ms)
{
    (void)timeout_ms;
    if (!p) return false;
    p->out_error[0] = '\0';
    if ((int)p->op >= 0 && (int)p->op < 8) s_pc_op_calls[(int)p->op]++;
    if (p->op == DBGAPI_PROFILER_PC_OP_START) s_pc_summary.active = true;
    if (p->op == DBGAPI_PROFILER_PC_OP_STOP) s_pc_summary.active = false;
    if (p->op == DBGAPI_PROFILER_PC_OP_RESET) s_pc_n_rows = 0;
    if (p->op == DBGAPI_PROFILER_PC_OP_GET) {
        size_t n = 0;
        for (int i = 0; i < s_pc_n_rows && n < p->rows_max; i++) {
            if (s_pc_rows[i].pc < p->lo || s_pc_rows[i].pc > p->hi) continue;
            memset(&p->rows[n], 0, sizeof(p->rows[n]));
            p->rows[n].r = s_pc_rows[i];
            n++;
        }
        p->out_written = n;
        p->out_total = n;
    }
    s_pc_summary.unique_pcs = (unsigned)s_pc_n_rows;
    p->out_summary = s_pc_summary;
    return true;
}

/* ================================================================
 * Stuby dat pokrytí (dbg_coverage_data.h)
 * ================================================================ */

/** @brief Snímek pokrytí, který vidí záložka Coverage (NULL = bez dat). */
static st_COVERAGE_SNAPSHOT *s_cov_snap = NULL;
/** @brief Seřazené řádky snímku s_cov_snap. */
static st_COVERAGE_ROW *s_cov_rows = NULL;
/** @brief Počet řádků s_cov_rows. */
static size_t s_cov_n_rows = 0;
/** @brief Pořadové číslo kopie dat (dbg_cov_data_full_serial()). */
static uint32_t s_cov_serial = 0;
/** @brief Stav bez dat (dbg_cov_data_status() bez snímku). */
static st_COVERAGE_STATUS s_cov_empty_status;
/** @brief Počet volání stubu dbg_cov_data_op() a poslední operace. */
static int s_cov_op_calls = 0;
static int s_cov_op_last = -1;

extern "C" void dbg_cov_data_poll(bool need_units)
{
    (void)need_units;
}

extern "C" void dbg_cov_data_invalidate(void) {}

extern "C" bool dbg_cov_data_valid(void)
{
    return s_cov_snap != NULL;
}

extern "C" const st_COVERAGE_STATUS *dbg_cov_data_status(void)
{
    return s_cov_snap ? &s_cov_snap->status : &s_cov_empty_status;
}

extern "C" unsigned dbg_cov_data_pc_state(uint16_t pc)
{
    return s_cov_snap ? coverage_pc_state(s_cov_snap, pc) : 0;
}

extern "C" const st_COVERAGE_SNAPSHOT *dbg_cov_data_full(void)
{
    return s_cov_snap;
}

extern "C" const st_COVERAGE_ROW *dbg_cov_data_rows(size_t *n)
{
    if (n) *n = s_cov_n_rows;
    return s_cov_rows;
}

extern "C" uint32_t dbg_cov_data_full_serial(void)
{
    return s_cov_serial;
}

extern "C" size_t dbg_cov_data_rows_for_pc(uint16_t pc, size_t *first)
{
    if (first) *first = 0;
    size_t n = 0;
    for (size_t i = 0; i < s_cov_n_rows; i++) {
        if (s_cov_rows[i].pc != pc) continue;
        if (n == 0 && first) *first = i;
        n++;
    }
    return n;
}

extern "C" bool dbg_cov_data_op(en_DBGAPI_COVERAGE_OP op, const st_COVERAGE_CONFIG *cfg, bool reset, char *err, size_t err_size)
{
    (void)cfg;
    (void)reset;
    s_cov_op_calls++;
    s_cov_op_last = (int)op;
    if (err && err_size) err[0] = '\0';
    return true;
}

extern "C" bool dbg_cov_data_export(const char *path, bool csv, size_t *out_rows, char *err, size_t err_size)
{
    (void)path;
    (void)csv;
    if (out_rows) *out_rows = 0;
    if (err && err_size) err[0] = '\0';
    return true;
}

/** @brief Uvolní snímek pokrytí testu. */
static void pf_cov_free(void)
{
    g_free(s_cov_rows);
    s_cov_rows = NULL;
    s_cov_n_rows = 0;
    g_free(s_cov_snap);
    s_cov_snap = NULL;
}

/* ================================================================
 * Kontext ImGui a vstup
 * ================================================================ */

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @return Vytvořený kontext (je aktuální); ruší ho pf_context_destroy().
 */
static ImGuiContext *pf_context_create(void)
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
 * @brief Zruší kontext z pf_context_create().
 * @param ctx Kontext.
 */
static void pf_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Příznak otevření okna CPU Profiler v testu. */
static bool s_open = true;

/** @brief Jeden snímek s oknem CPU Profiler (NewFrame() až Render()). */
static void pf_frame(void)
{
    ImGui::NewFrame();
    profiler_window_render(&s_open);
    ImGui::Render();
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void pf_frames(int n)
{
    for (int i = 0; i < n; i++) pf_frame();
}

/**
 * @brief Nastaví oknu CPU Profiler polohu a velikost v logických px (mezi snímky).
 * @param w Šířka.
 * @param h Výška.
 */
static void pf_window_size(float w, float h)
{
    ImGui::SetWindowPos("###profiler_window", ImVec2(40.0f, 40.0f));
    ImGui::SetWindowSize("###profiler_window", ImVec2(ui_px(w), ui_px(h)));
}

/**
 * @brief Klikne levým tlačítkem do bodu (čtyři snímky).
 * @param x Vodorovně v px obrazovky.
 * @param y Svisle v px obrazovky.
 */
static void pf_click_at(float x, float y)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    pf_frame();
    io.AddMouseButtonEvent(0, true);
    pf_frame();
    io.AddMouseButtonEvent(0, false);
    pf_frame();
    pf_frame();
}

/** @brief Odsune ukazatel myši mimo okna. */
static void pf_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    pf_frame();
}

/**
 * @brief Klikne doprostřed obdélníku (x0, y0, x1, y1) a odsune myš.
 * @param r   Obdélník v souřadnicích obrazovky.
 * @param msg Zpráva při prázdném obdélníku.
 */
static void pf_click_rect(ImVec4 r, const char *msg)
{
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, msg);
    pf_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    pf_mouse_away();
}

/**
 * @brief Klikne na prvek označený ui_test_mark().
 * @param mark Jméno značky.
 */
static void pf_click_mark(const char *mark)
{
    pf_click_rect(ui_test_rect(mark), mark);
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void pf_key(ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    pf_frame();
    io.AddKeyEvent(key, false);
    pf_frame();
}

/** @brief Je otevřený nějaký popup nebo modál? */
static bool pf_popup_open(void)
{
    return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
}

/**
 * @brief Najde tabulku kreslenou v posledním snímku podle počtu sloupců.
 * @param columns Počet sloupců.
 * @return Tabulka, nebo NULL.
 */
static ImGuiTable *pf_find_table(int columns)
{
    ImGuiContext &g = *GImGui;
    for (int i = 0; i < g.Tables.GetMapSize(); i++) {
        ImGuiTable *t = g.Tables.TryGetMapData(i);
        if (t && t->LastFrameActive >= g.FrameCount - 1 && t->ColumnsCount == columns) return t;
    }
    return NULL;
}

/**
 * @brief Klikne na záhlaví sloupce tabulky (řazení).
 * @param columns Počet sloupců tabulky (k jejímu nalezení).
 * @param column  Index sloupce.
 */
static void pf_click_header(int columns, int column)
{
    ImGuiTable *t = pf_find_table(columns);
    TEST_ASSERT_NOT_NULL_MESSAGE(t, "the table must be drawn");
    pf_click_at(t->Columns[column].MinX + 6.0f, t->OuterRect.Min.y + 6.0f);
    pf_mouse_away();
}

/* ================================================================
 * Ukázková data
 * ================================================================ */

/**
 * @brief Naplní agregát ukázkovými řádky s jedním symbolem na řádek ("sub_XXXX").
 * @param[out] e Pole řádků (alespoň @p n prvků).
 * @param n      Počet řádků (nejvýš 0xF000).
 * @param syms   true = založit v sym_db symbol pro každý cíl.
 */
static void pf_fill_entries(st_PROF_ENTRY *e, int n, bool syms)
{
    for (int i = 0; i < n; i++) {
        memset(&e[i], 0, sizeof(e[i]));
        e[i].target_addr = (uint16_t)(0x0100 + i);
        e[i].kind = (i % 13 == 0) ? CS_KIND_RST : ((i % 29 == 0) ? CS_KIND_IRQ_IM1 : CS_KIND_CALL);
        e[i].calls = (uint64_t)(1 + (i * 7919) % 5000);
        e[i].cycles_excl_sum = (uint64_t)(100 + (i * 104729) % 9000000);
        e[i].cycles_incl_sum = e[i].cycles_excl_sum + (uint64_t)((i * 31) % 100000);
        e[i].cycles_incl_min = 10;
        e[i].cycles_incl_max = 10 + (uint64_t)(i % 4000);
        if (syms) {
            char name[32];
            snprintf(name, sizeof(name), "sub_%04X", e[i].target_addr);
            sym_db_add_user_label(e[i].target_addr, name, NULL);
        }
    }
}

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    memset(&s_gui, 0, sizeof(s_gui));
    s_open = true;
    s_disasm_calls = 0;
    s_disasm_slot = -1;
    s_disasm_addr = 0;
    s_bp_calls = 0;
    s_bp_addr = 0;
    s_cov_op_calls = 0;
    s_cov_op_last = -1;
    s_pf_active_calls = 0;
    s_pf_active_last = false;
    s_pf_reset_calls = 0;
    memset(s_pc_op_calls, 0, sizeof(s_pc_op_calls));
    memset(s_pc_rows, 0, sizeof(s_pc_rows));
    s_pc_n_rows = 0;
    memset(&s_pc_summary, 0, sizeof(s_pc_summary));
    memset(&s_cov_empty_status, 0, sizeof(s_cov_empty_status));
    sym_db_init();
    sym_db_clear();
    ui_tabs_request_select("profiler_tabs", 0);
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) pf_context_destroy(ImGui::GetCurrentContext());
    dbg_profiler_test_release();
    dbg_profiler_pc_test_release();
    dbg_coverage_test_release();
    pf_cov_free();
    sym_db_clear();
}

/* ================================================================
 * Functions
 * ================================================================ */

/**
 * @brief Otevře okno se záložkou Functions nad vloženým agregátem.
 * @param n      Počet ukázkových řádků (0 = prázdný agregát).
 * @param active Stav profileru.
 * @return Kontext ImGui (zruší ho pf_context_destroy()).
 */
static ImGuiContext *pf_functions_begin(int n, bool active)
{
    st_PROF_ENTRY e[64];
    TEST_ASSERT_TRUE(n <= 64);
    pf_fill_entries(e, n, true);
    dbg_profiler_test_inject(e, n, active);
    ImGuiContext *ctx = pf_context_create();
    pf_mouse_away();
    pf_frames(3);
    return ctx;
}

/** @brief Start / Stop: prázdný stav zastaveného profileru má Start; hlavní tlačítko lišty přepíná podle stavu. */
static void test_functions_start_stop(void)
{
    ImGuiContext *ctx = pf_functions_begin(0, false);
    TEST_ASSERT_EQUAL_STRING("The function profiler is stopped", ui_table_tool_test_empty_title());
    pf_click_mark("pf.empty_action");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_pf_active_calls, "the empty state button must start the profiler");
    TEST_ASSERT_TRUE(s_pf_active_last);

    pf_frames(2);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("No calls recorded yet", ui_table_tool_test_empty_title(),
                                     "after a successful Start a running profiler without calls has its own empty state");
    pf_click_mark("pf.run");
    TEST_ASSERT_EQUAL_INT(2, s_pf_active_calls);
    TEST_ASSERT_FALSE_MESSAGE(s_pf_active_last, "Stop must stop a running profiler");
    pf_click_mark("pf.run");
    TEST_ASSERT_EQUAL_INT(3, s_pf_active_calls);
    TEST_ASSERT_TRUE_MESSAGE(s_pf_active_last, "Start in the toolbar must start a stopped profiler");
    pf_context_destroy(ctx);
}

/** @brief Štítky druhů vstupu a filtr skrývají řádky; když skryjí vše, Clear Filter je vrátí. */
static void test_functions_chips_and_filter(void)
{
    ImGuiContext *ctx = pf_functions_begin(40, true);
    TEST_ASSERT_EQUAL_INT(40, dbg_profiler_test_view_count());
    /* RST: řádky 0, 13, 26, 39 (pf_fill_entries) */
    pf_click_rect(ui_widgets_test_chip_rect(1), "chip RST");
    TEST_ASSERT_FALSE(dbg_profiler_test_kind_shown(1));
    TEST_ASSERT_EQUAL_INT_MESSAGE(36, dbg_profiler_test_view_count(), "the RST chip must hide the four RST rows");
    pf_click_rect(ui_widgets_test_chip_rect(1), "chip RST");
    TEST_ASSERT_EQUAL_INT(40, dbg_profiler_test_view_count());

    /* filtr podle adresy (i se zápisem 0x) a podle jména */
    dbg_profiler_test_set_filter("0x0105");
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT(1, dbg_profiler_test_view_count());
    TEST_ASSERT_EQUAL_INT(0x0105, dbg_profiler_test_view_addr(0));
    dbg_profiler_test_set_filter("SUB_011");
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(16, dbg_profiler_test_view_count(), "the filter matches symbol names case-insensitively");

    dbg_profiler_test_set_filter("zzz");
    pf_frames(2);
    TEST_ASSERT_EQUAL_STRING("No rows match the filter.", ui_table_tool_test_empty_title());
    pf_click_mark("pf.empty_action");
    TEST_ASSERT_EQUAL_INT_MESSAGE(40, dbg_profiler_test_view_count(), "Clear Filter must show all rows again");
    pf_context_destroy(ctx);
}

/** @brief Řazení: výchozí Excl % sestupně, klik na záhlaví Calls řadí podle počtu volání; bez změny se seznam nepřestavuje. */
static void test_functions_sort_and_rebuilds(void)
{
    ImGuiContext *ctx = pf_functions_begin(40, true);
    /* největší Excl: řádek s nejvyšším (i * 104729) % 9000000 */
    int best = 0;
    uint64_t best_excl = 0;
    for (int i = 0; i < 40; i++) {
        const uint64_t excl = (uint64_t)(100 + (i * 104729) % 9000000);
        if (excl > best_excl) {
            best_excl = excl;
            best = i;
        }
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0x0100 + best, dbg_profiler_test_view_addr(0), "the default sort is Excl % descending");

    const unsigned rebuilds = dbg_profiler_test_view_rebuilds();
    pf_frames(20);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(rebuilds, dbg_profiler_test_view_rebuilds(), "unchanged data must not rebuild the list every frame");

    pf_click_header(11, 3);
    /* Calls vzestupně: nejméně volání má řádek 0 (1 + 0 % 5000 = 1) */
    TEST_ASSERT_EQUAL_INT_MESSAGE(0x0100, dbg_profiler_test_view_addr(0), "a click on Calls must sort by calls");
    TEST_ASSERT_TRUE(dbg_profiler_test_view_rebuilds() > rebuilds);
    pf_context_destroy(ctx);
}

/** @brief Reset nad daty se zeptá (Esc nic nesmaže, Enter vynuluje); bez dat nuluje hned. */
static void test_functions_reset_asks(void)
{
    ImGuiContext *ctx = pf_functions_begin(10, true);
    pf_click_mark("pf.reset");
    TEST_ASSERT_TRUE_MESSAGE(pf_popup_open(), "Reset must ask first");
    TEST_ASSERT_EQUAL_INT(0, s_pf_reset_calls);
    pf_key(ImGuiKey_Escape);
    pf_frames(2);
    TEST_ASSERT_FALSE(pf_popup_open());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_pf_reset_calls, "Esc must keep the data");
    TEST_ASSERT_TRUE_MESSAGE(s_open, "Esc in the question must not close the window");
    pf_click_mark("pf.reset");
    pf_frames(3);
    pf_click_mark("ui.modal_ok");
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_pf_reset_calls);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dbg_profiler_test_view_count(), "a confirmed Reset empties the table");
    /* bez dat se neptá */
    pf_click_mark("pf.reset");
    TEST_ASSERT_FALSE(pf_popup_open());
    TEST_ASSERT_EQUAL_INT(2, s_pf_reset_calls);
    pf_context_destroy(ctx);
}

/**
 * @brief Excl % je podíl na součtu viditelných řádků (jako před redesignem) a bublina záhlaví to říká.
 *
 * Po filtru na jediný řádek má ten řádek 100 %; bublina sloupce Excl % proto
 * nesmí tvrdit podíl na celku.
 */
static void test_functions_pct_of_rows_shown(void)
{
    ImGuiContext *ctx = pf_functions_begin(10, true);
    const char *tip = ui_table_tool_test_header_tip(4);
    TEST_ASSERT_NOT_NULL_MESSAGE(tip, "the Excl % header must have a tooltip");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(tip, "rows shown"), tip);
    TEST_ASSERT_NULL_MESSAGE(strstr(tip, "of total"), tip);
    pf_context_destroy(ctx);
}

/* ================================================================
 * Per PC
 * ================================================================ */

/**
 * @brief Vloží do stubu záložky Per PC šest adres (0x0100 až 0x0500, počty a T-stavy různé).
 * @param active Stav sběru v souhrnu.
 */
static void pf_pc_rows(bool active)
{
    static const struct {
        uint16_t pc;
        uint64_t count, tstates, wait;
    } k_rows[6] = {{0x0100, 50, 400, 0}, {0x0200, 10, 900, 3}, {0x0300, 70, 210, 0},
                   {0x0310, 5, 600, 12}, {0x0400, 30, 120, 0}, {0x0500, 90, 360, 1}};
    for (int i = 0; i < 6; i++) {
        s_pc_rows[i].pc = k_rows[i].pc;
        s_pc_rows[i].count = k_rows[i].count;
        s_pc_rows[i].tstates = k_rows[i].tstates;
        s_pc_rows[i].wait = k_rows[i].wait;
        s_pc_summary.tstates += k_rows[i].tstates;
        s_pc_summary.instructions += k_rows[i].count;
    }
    s_pc_n_rows = 6;
    s_pc_summary.active = active;
}

/**
 * @brief Otevře okno se záložkou Per PC.
 * @return Kontext ImGui.
 */
static ImGuiContext *pf_pc_begin(void)
{
    dbg_profiler_pc_test_release();
    ui_tabs_request_select("profiler_tabs", 1);
    ImGuiContext *ctx = pf_context_create();
    pf_mouse_away();
    pf_frames(3);
    return ctx;
}

/**
 * @brief Zapíše text do hex pole označeného značkou: klik, Ctrl+A, text, Tab.
 * @param mark Značka pole.
 * @param text Nový text.
 */
static void pf_type_field(const char *mark, const char *text)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, mark);
    pf_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_A, true);
    pf_frame();
    io.AddKeyEvent(ImGuiKey_A, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    pf_frame();
    io.AddInputCharactersUTF8(text);
    pf_frame();
    pf_key(ImGuiKey_Tab);
    pf_mouse_away();
}

/** @brief Per PC: Start z prázdného stavu, rozsah From a To omezí dotaz, Full Range ho vrátí. */
static void test_pc_start_and_range(void)
{
    ImGuiContext *ctx = pf_pc_begin();
    TEST_ASSERT_EQUAL_STRING("No data. Press Start and let the emulation run.", ui_table_tool_test_empty_title());
    pf_click_mark("pfpc.empty_action");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_pc_op_calls[DBGAPI_PROFILER_PC_OP_START], "the empty state button must start collecting");

    pf_pc_rows(true);
    /* obnova každých 250 ms času ImGui (snímek testu = 1/60 s) */
    pf_frames(20);
    TEST_ASSERT_EQUAL_INT(6, dbg_profiler_pc_test_row_count());
    /* výchozí řazení T-states sestupně */
    TEST_ASSERT_EQUAL_INT(0x0200, dbg_profiler_pc_test_row_addr(0));

    pf_type_field("pfpc.from", "0300");
    pf_type_field("pfpc.to", "0310");
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, dbg_profiler_pc_test_row_count(), "the range 0x0300-0x0310 must keep two addresses");

    pf_type_field("pfpc.from", "0600");
    pf_type_field("pfpc.to", "0700");
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT(0, dbg_profiler_pc_test_row_count());
    TEST_ASSERT_EQUAL_STRING("No rows match the filter.", ui_table_tool_test_empty_title());
    pf_click_mark("pfpc.empty_action");
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(6, dbg_profiler_pc_test_row_count(), "Full Range must show all addresses again");

    pf_click_mark("pfpc.run");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_pc_op_calls[DBGAPI_PROFILER_PC_OP_STOP], "Stop must stop collecting");
    pf_context_destroy(ctx);
}

/** @brief Per PC: klik na záhlaví Count řadí sestupně podle počtu; Reset nad daty se zeptá. */
static void test_pc_sort_and_reset(void)
{
    pf_pc_rows(true);
    ImGuiContext *ctx = pf_pc_begin();
    TEST_ASSERT_EQUAL_INT(6, dbg_profiler_pc_test_row_count());
    pf_click_header(7, 2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0x0500, dbg_profiler_pc_test_row_addr(0), "Count sorts descending first");
    pf_click_header(7, 2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0x0310, dbg_profiler_pc_test_row_addr(0), "the second click sorts ascending");

    pf_click_mark("pfpc.reset");
    TEST_ASSERT_TRUE_MESSAGE(pf_popup_open(), "Reset must ask first");
    pf_key(ImGuiKey_Escape);
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_pc_op_calls[DBGAPI_PROFILER_PC_OP_RESET]);
    pf_click_mark("pfpc.reset");
    pf_frames(3);
    pf_click_mark("ui.modal_ok");
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_pc_op_calls[DBGAPI_PROFILER_PC_OP_RESET]);
    TEST_ASSERT_EQUAL_INT(0, dbg_profiler_pc_test_row_count());
    pf_context_destroy(ctx);
}

/* ================================================================
 * Coverage
 * ================================================================ */

/**
 * @brief Nastaví bit adresy v bitmapě pokrytí.
 * @param bm Bitmapa (COVERAGE_PC_BITMAP_BYTES bajtů).
 * @param pc Adresa.
 */
static void pf_cov_bit(uint8_t *bm, uint16_t pc)
{
    bm[pc >> 3] |= (uint8_t)(1u << (pc & 7u));
}

/**
 * @brief Připraví snímek pokrytí úrovně branch: šest vykonaných adres v různých stavech, epocha 1.
 *
 * 0x0100 nepodmíněná; 0x0110 jen splněna; 0x0120 jen nesplněna; 0x0130 obě
 * větve; 0x0140 bez výsledku; 0x0200 jen splněna, vykonaná poprvé v epoše 1
 * (nová od značky).
 */
static void pf_cov_snapshot(void)
{
    pf_cov_free();
    s_cov_snap = (st_COVERAGE_SNAPSHOT *)g_malloc0(sizeof(st_COVERAGE_SNAPSHOT));
    st_COVERAGE_SNAPSHOT *s = s_cov_snap;
    s->status.has_data = true;
    s->status.complete = true;
    s->status.level = COVERAGE_LEVEL_BRANCH;
    s->status.epoch = 1;
    s->status.units = 6;
    static const uint16_t k_pcs[6] = {0x0100, 0x0110, 0x0120, 0x0130, 0x0140, 0x0200};
    for (int i = 0; i < 6; i++) pf_cov_bit(s->exec, k_pcs[i]);
    for (int i = 1; i < 6; i++) pf_cov_bit(s->decision, k_pcs[i]);
    pf_cov_bit(s->taken, 0x0110);
    pf_cov_bit(s->not_taken, 0x0120);
    pf_cov_bit(s->taken, 0x0130);
    pf_cov_bit(s->not_taken, 0x0130);
    pf_cov_bit(s->taken, 0x0200);
    s->first_epoch[0x0200] = 1;
    s_cov_rows = coverage_rows_build(s, &s_cov_n_rows);
    s_cov_serial++;
}

/**
 * @brief Otevře okno se záložkou Coverage.
 * @return Kontext ImGui.
 */
static ImGuiContext *pf_cov_begin(void)
{
    dbg_coverage_test_release();
    ui_tabs_request_select("profiler_tabs", 2);
    ImGuiContext *ctx = pf_context_create();
    pf_mouse_away();
    pf_frames(3);
    return ctx;
}

/** @brief Coverage bez dat: prázdný stav s tlačítkem Start pošle START. */
static void test_cov_empty_start(void)
{
    ImGuiContext *ctx = pf_cov_begin();
    TEST_ASSERT_EQUAL_STRING("No data. Press Start and let the emulation run.", ui_table_tool_test_empty_title());
    pf_click_mark("cov.empty_action");
    TEST_ASSERT_EQUAL_INT(1, s_cov_op_calls);
    TEST_ASSERT_EQUAL_INT(DBGAPI_COVERAGE_OP_START, s_cov_op_last);
    pf_context_destroy(ctx);
}

/**
 * @brief Coverage: běžící sběr se snímkem bez řádků (jádro hlásí has_data hned po Start i po Reset) ukáže "Collecting".
 *
 * coverage_rows_build() vrací pole i pro nula řádků, prázdný stav se proto
 * nesmí řídit ukazatelem řádků, ale jejich počtem; jinak okno tvrdí, že
 * řádky skrývá filtr.
 */
static void test_cov_collecting_without_rows(void)
{
    pf_cov_free();
    s_cov_snap = (st_COVERAGE_SNAPSHOT *)g_malloc0(sizeof(st_COVERAGE_SNAPSHOT));
    s_cov_snap->status.has_data = true;
    s_cov_snap->status.active = true;
    s_cov_snap->status.complete = true;
    s_cov_snap->status.level = COVERAGE_LEVEL_BRANCH;
    s_cov_rows = coverage_rows_build(s_cov_snap, &s_cov_n_rows);
    TEST_ASSERT_EQUAL_UINT(0, s_cov_n_rows);
    s_cov_serial++;
    ImGuiContext *ctx = pf_cov_begin();
    TEST_ASSERT_EQUAL_STRING("Collecting - the table fills while the emulation runs.", ui_table_tool_test_empty_title());
    pf_context_destroy(ctx);
}

/** @brief Coverage: seznam State ukazuje počty řádků v rozsahu a vybírá, co tabulka ukazuje; rozsah počty mění. */
static void test_cov_state_list(void)
{
    pf_cov_snapshot();
    ImGuiContext *ctx = pf_cov_begin();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dbg_coverage_test_show(), "Partial branches is selected first");
    TEST_ASSERT_EQUAL_UINT(3, dbg_coverage_test_state_count(0));
    TEST_ASSERT_EQUAL_UINT(1, dbg_coverage_test_state_count(1));
    TEST_ASSERT_EQUAL_UINT(5, dbg_coverage_test_state_count(2));
    TEST_ASSERT_EQUAL_UINT(1, dbg_coverage_test_state_count(3));
    TEST_ASSERT_EQUAL_UINT(6, dbg_coverage_test_state_count(4));
    TEST_ASSERT_EQUAL_UINT(3, dbg_coverage_test_view_count());

    pf_click_mark("ui.group1");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dbg_coverage_test_show(), "a click on Both branches selects it");
    TEST_ASSERT_EQUAL_UINT(1, dbg_coverage_test_view_count());
    pf_click_mark("ui.group3");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, dbg_coverage_test_view_count(), "New since mark shows only 0x0200");

    /* rozsah 0x0100 až 0x0130 */
    pf_type_field("cov.to", "0130");
    pf_frames(2);
    TEST_ASSERT_EQUAL_UINT(4, dbg_coverage_test_state_count(4));
    TEST_ASSERT_EQUAL_UINT(2, dbg_coverage_test_state_count(0));
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, dbg_coverage_test_view_count(), "0x0200 is outside the range");
    TEST_ASSERT_EQUAL_STRING("No rows match the filter.", ui_table_tool_test_empty_title());
    pf_click_mark("cov.empty_action");
    TEST_ASSERT_EQUAL_INT_MESSAGE(4, dbg_coverage_test_show(), "Show All selects All");
    TEST_ASSERT_EQUAL_UINT(6, dbg_coverage_test_view_count());
    pf_context_destroy(ctx);
}

/** @brief Coverage: Reset se zeptá (Esc nic nepošle, Enter pošle RESET); Mark pošle MARK. */
static void test_cov_reset_and_mark(void)
{
    pf_cov_snapshot();
    ImGuiContext *ctx = pf_cov_begin();
    pf_click_mark("cov.mark");
    TEST_ASSERT_EQUAL_INT(DBGAPI_COVERAGE_OP_MARK, s_cov_op_last);
    const int ops = s_cov_op_calls;
    pf_click_mark("cov.reset");
    TEST_ASSERT_TRUE_MESSAGE(pf_popup_open(), "Reset must ask first");
    pf_key(ImGuiKey_Escape);
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT(ops, s_cov_op_calls);
    pf_click_mark("cov.reset");
    pf_frames(3);
    pf_click_mark("ui.modal_ok");
    pf_frames(2);
    TEST_ASSERT_EQUAL_INT(ops + 1, s_cov_op_calls);
    TEST_ASSERT_EQUAL_INT(DBGAPI_COVERAGE_OP_RESET, s_cov_op_last);
    pf_context_destroy(ctx);
}

/* ================================================================
 * Bubliny stavového řádku (S7 Z3b: písmo bubliny přes konec jejího okna)
 * ================================================================ */

/** @brief Záznam chyb ImGui testů bublin stavového řádku. */
static UiTestImguiErrors s_pf_errors;

/**
 * @brief Najede myší na bod, nechá bublinu ukázat a ověří, že ImGui nezaznamenalo chybu.
 *
 * Bublina, jejíž písmo se vyjme až po EndTooltip(), dá v End() okna bubliny
 * chybu "Missing PopFont()" (ladicí build aplikace na ní skončí assertem).
 *
 * @param x     Vodorovně v px obrazovky.
 * @param y     Svisle v px obrazovky.
 * @param where Popis místa do zprávy.
 * @pre Záznam chyb zapnutý (uit_errors_capture(&s_pf_errors)).
 */
static void pf_hover_expect_no_imgui_error(float x, float y, const char *where)
{
    ImGuiIO &io = ImGui::GetIO();
    for (int i = 0; i < 4; i++) {
        io.AddMousePosEvent(x, y);
        pf_frame();
    }
    char msg[384];
    snprintf(msg, sizeof(msg), "%s: ImGui reported '%s'", where, s_pf_errors.first);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_pf_errors.count, msg);
    TEST_ASSERT_TRUE_MESSAGE(uit_tooltip_shown(), "the tooltip window must have been shown");
    pf_mouse_away();
}

/**
 * @brief Z3b: bublina součtů vpravo ve stavovém řádku záložky Functions nechá zásobník písem v pořádku.
 *
 * Před opravou žilo UiTextFontScope přes EndTooltip() (dbg_profiler.cpp,
 * render_status_bar()): ladicí build při najetí na součty spadl.
 */
static void test_functions_status_tooltip_font(void)
{
    ImGuiContext *ctx = pf_functions_begin(10, true);
    uit_errors_capture(&s_pf_errors);
    const ImVec4 r = ui_statusline_right_rect();
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, "the status line must have the totals on the right");
    pf_hover_expect_no_imgui_error((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f, "Functions status line tooltip");
    pf_context_destroy(ctx);
}

/** @brief Z3b: bublina času CPU vpravo ve stavovém řádku záložky Per PC nechá zásobník písem v pořádku. */
static void test_pc_status_tooltip_font(void)
{
    pf_pc_rows(true);
    ImGuiContext *ctx = pf_pc_begin();
    pf_frames(20);
    uit_errors_capture(&s_pf_errors);
    const ImVec4 r = ui_statusline_right_rect();
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, "the status line must have the counters on the right");
    pf_hover_expect_no_imgui_error((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f, "Per PC status line tooltip");
    pf_context_destroy(ctx);
}

/** @brief Z3b: bublina úplnosti nad levým textem stavového řádku záložky Coverage nechá zásobník písem v pořádku. */
static void test_cov_status_tooltip_font(void)
{
    pf_cov_snapshot();
    ImGuiContext *ctx = pf_cov_begin();
    uit_errors_capture(&s_pf_errors);
    ImVec4 led;
    float left_x = 0.0f;
    ui_table_tool_test_statusline_led(&led, &left_x);
    TEST_ASSERT_TRUE_MESSAGE(led.w > led.y && left_x > 0.0f, "the status line must have the LED and the left text");
    pf_hover_expect_no_imgui_error(left_x + ui_px(6.0f), (led.y + led.w) * 0.5f, "Coverage status line tooltip");
    pf_context_destroy(ctx);
}

/**
 * @brief Najede na levý text stavového řádku záložky Coverage a vrátí první řádek bubliny úplnosti.
 * @param out  Buffer na první řádek.
 * @param size Velikost bufferu.
 */
static void pf_cov_status_tip_line1(char *out, size_t size)
{
    ImVec4 led;
    float left_x = 0.0f;
    ui_table_tool_test_statusline_led(&led, &left_x);
    TEST_ASSERT_TRUE_MESSAGE(led.w > led.y && left_x > 0.0f, "the status line must have the LED and the left text");
    ImGuiIO &io = ImGui::GetIO();
    for (int i = 0; i < 4; i++) {
        io.AddMousePosEvent(left_x + ui_px(6.0f), (led.y + led.w) * 0.5f);
        pf_frame();
    }
    const char *tip = dbg_coverage_test_status_tip();
    TEST_ASSERT_TRUE_MESSAGE(tip[0] != '\0', "the completeness tooltip must have been shown");
    snprintf(out, size, "%s", tip);
    char *nl = strchr(out, '\n');
    if (nl) *nl = '\0';
    pf_mouse_away();
}

/**
 * @brief S8 Z3: bublina úplnosti píše "Units: N of M" jen s kapacitou tabulky; úroveň branch kapacitu nemá.
 *
 * Dřív bublina na úrovni branch (kapacita 0, coverage.h) psala "Units: 6 of 0"
 * (zkouška S7 cov 02: "Units: 14 of 0"); totéž ve 2.0.7.
 */
static void test_cov_status_tip_units_without_capacity(void)
{
    char line[160];
    pf_cov_snapshot();
    ImGuiContext *ctx = pf_cov_begin();
    pf_cov_status_tip_line1(line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Units: 6", line, "branch level has no unit table: no 'of 0'");
    pf_context_destroy(ctx);

    /* úroveň detail s kapacitou: "of" zůstává */
    pf_cov_snapshot();
    s_cov_snap->status.level = COVERAGE_LEVEL_DETAIL;
    s_cov_snap->status.capacity = 4096;
    ctx = pf_cov_begin();
    pf_cov_status_tip_line1(line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("Units: 6 of 4096", line);
    pf_context_destroy(ctx);
}

/* ================================================================
 * Měření
 * ================================================================ */

/**
 * @brief Celé číslo z proměnné prostředí.
 * @param name Jméno proměnné.
 * @param def  Hodnota, když proměnná chybí.
 * @return Hodnota.
 */
static int pf_env_int(const char *name, int def)
{
    const gchar *v = g_getenv(name);
    return (v && *v) ? atoi(v) : def;
}

/**
 * @brief Změří snímky okna se záložkou Functions a vypíše průměr a nejhorší snímek.
 * @param scene  Jméno scény pro výpis.
 * @param n      Počet řádků agregátu.
 * @param frames Počet měřených snímků.
 */
static void pf_perf_scene(const char *scene, int n, int frames)
{
    double sum = 0.0, worst = 0.0;
    for (int i = 0; i < frames; i++) {
        const gint64 t0 = g_get_monotonic_time();
        pf_frame();
        const double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
        sum += ms;
        if (ms > worst) worst = ms;
    }
    printf("PF_PERF scene=%s rows=%d frames=%d mean_ms=%.3f max_ms=%.3f\n", scene, n, frames, sum / (double)frames, worst);
    fflush(stdout);
}

/**
 * @brief Změří čas snímku okna se záložkou Functions (jen s MZTEST_PF_PERF).
 *
 * Čas snímku = NewFrame() až Render() jednoho okna CPU Profiler 980 x 560
 * bez rendereru (rozvržení a seznamy kreslení na procesoru; rasterizace se
 * neměří). Agregát má MZTEST_PF_PERF_N řádků (výchozí 3000) a pro každý
 * cíl symbol v sym_db; data se mezi snímky nemění (obnova z jádra je
 * vypnutá). Scény: bez filtru (řazení Excl %), filtr "sub_01" (256 řádků 0x0100 až 0x01FF), řazení podle
 * sloupce Function.
 */
static void test_functions_perf_report(void)
{
    if (!g_getenv("MZTEST_PF_PERF")) {
        TEST_IGNORE_MESSAGE("set MZTEST_PF_PERF=1 to measure");
        return;
    }
    const int n = pf_env_int("MZTEST_PF_PERF_N", 3000);
    const int frames = pf_env_int("MZTEST_PF_PERF_FRAMES", 30);
    const int columns = pf_env_int("MZTEST_PF_PERF_COLUMNS", 11);
    st_PROF_ENTRY *e = (st_PROF_ENTRY *)g_malloc0(sizeof(st_PROF_ENTRY) * (size_t)n);
    pf_fill_entries(e, n, true);
    dbg_profiler_test_inject(e, n, true);
    g_free(e);

    ImGuiContext *ctx = pf_context_create();
    pf_mouse_away();
    pf_frames(2);
    pf_window_size(980.0f, 560.0f);
    pf_frames(3);
    pf_perf_scene("no-filter", n, frames);

    dbg_profiler_test_set_filter("sub_01");
    pf_frames(2);
    pf_perf_scene("filter", n, frames);

    dbg_profiler_test_set_filter("");
    pf_frames(2);
    pf_click_header(columns, 0);
    pf_frames(2);
    pf_perf_scene("sort-function", n, frames);

    /* snímek s úplným přestavěním seznamu (jako po obnově dat za běhu profileru, 4x za sekundu): střídání filtru */
    double sum = 0.0, worst = 0.0;
    for (int i = 0; i < frames; i++) {
        dbg_profiler_test_set_filter((i & 1) ? "sub_" : "sub");
        const gint64 t0 = g_get_monotonic_time();
        pf_frame();
        const double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
        sum += ms;
        if (ms > worst) worst = ms;
    }
    printf("PF_PERF scene=rebuild-sort-function rows=%d frames=%d mean_ms=%.3f max_ms=%.3f\n", n, frames, sum / (double)frames, worst);
    fflush(stdout);
    pf_context_destroy(ctx);
}

/** @brief Snímek s oknem CPU Profiler nad příznakem g_gui->showProfilerWindow (jako main_window.cpp). */
static void pf_frame_gui(void)
{
    ImGui::NewFrame();
    profiler_window_render(&g_gui->showProfilerWindow);
    ImGui::Render();
}

/**
 * @brief Přečte z INI souboru hodnotu klíče show_window.
 * @param path Cesta INI souboru.
 * @return Hodnota 0 nebo 1; -1 = klíč nenalezen nebo soubor nejde číst.
 */
static int pf_ini_show_window(const char *path)
{
    gchar *text = NULL;
    if (!g_file_get_contents(path, &text, NULL, NULL)) return -1;
    int v = -1;
    const char *p = strstr(text, "show_window = ");
    if (p) v = (p[14] == '1') ? 1 : ((p[14] == '0') ? 0 : -1);
    g_free(text);
    return v;
}

/**
 * @brief show_window = 1 z INI načtené až po vzniku g_gui (debugger_init() po iface_init()) okno otevře (S45b).
 *
 * Pořadí jako při startu aplikace: profiler_window_apply_persisted()
 * v iface_init() čte ještě výchozí 0, INI načte až debugger_init() na
 * vlákně emulátoru, okno kreslí main_window.cpp až po inicializaci
 * debuggeru (každý snímek, i zavřené). Hodnota se uplatní jednou; okno
 * zavřené z nabídky (bez snímku s otevřeným oknem) se uloží jako 0.
 */
static void test_show_window_from_ini_after_init(void)
{
    profiler_window_test_reset_persisted();
    s_gui.showProfilerWindow = false;

    /* iface_init(): INI ještě nenačtené */
    profiler_window_apply_persisted();
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showProfilerWindow, "before the INI is read the window stays closed");

    /* debugger_init() -> profiler_init(): načtení INI s show_window = 1 */
    gchar *ini = g_build_filename(g_get_tmp_dir(), "mz_d10b_profiler_open_test.ini", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(ini, "[PROFILER]\nshow_window = 1\n", -1, NULL));
    st_CFGROOT *root = cfgroot_new(ini);
    st_CFGMODULE *m = cfgroot_register_new_module(root, (char *)"PROFILER");
    profiler_window_register_cfg(m);
    cfgmodule_parse(m);
    cfgmodule_propagate(m);

    /* první snímky po inicializaci debuggeru */
    dbg_profiler_test_inject(NULL, 0, false);
    ImGuiContext *ctx = pf_context_create();
    /* myš mimo okno bez pf_mouse_away(): ten kreslí snímek nad s_open */
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    pf_frame_gui();
    pf_frame_gui();
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showProfilerWindow, "show_window = 1 read after iface_init() must open the window");
    ImGuiWindow *w = ImGui::FindWindowByName("###profiler_window");
    TEST_ASSERT_NOT_NULL_MESSAGE(w, "the CPU Profiler window must be drawn");
    TEST_ASSERT_TRUE(w->Active || w->WasActive);

    /* zavření z nabídky: hodnota z INI se už neuplatní, při konci se uloží 0 */
    s_gui.showProfilerWindow = false;
    pf_frame_gui();
    pf_frame_gui();
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showProfilerWindow, "the INI value applies once, a closed window stays closed");
    cfgroot_save(root);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, pf_ini_show_window(ini), "a window closed from the menu must be saved as show_window = 0");

    pf_context_destroy(ctx);
    cfgroot_destroy(root);
    g_remove(ini);
    g_free(ini);
    profiler_window_test_reset_persisted();
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_functions_start_stop);
    RUN_TEST(test_functions_chips_and_filter);
    RUN_TEST(test_functions_sort_and_rebuilds);
    RUN_TEST(test_functions_reset_asks);
    RUN_TEST(test_functions_pct_of_rows_shown);
    RUN_TEST(test_pc_start_and_range);
    RUN_TEST(test_pc_sort_and_reset);
    RUN_TEST(test_cov_empty_start);
    RUN_TEST(test_cov_collecting_without_rows);
    RUN_TEST(test_cov_state_list);
    RUN_TEST(test_cov_reset_and_mark);
    RUN_TEST(test_functions_status_tooltip_font);
    RUN_TEST(test_pc_status_tooltip_font);
    RUN_TEST(test_cov_status_tooltip_font);
    RUN_TEST(test_cov_status_tip_units_without_capacity);
    RUN_TEST(test_show_window_from_ini_after_init);
    RUN_TEST(test_functions_perf_report);
    const int result = UNITY_END();
    return result;
}
