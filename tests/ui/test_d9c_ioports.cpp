/**
 * @file   test_d9c_ioports.cpp
 * @brief  Testy okna I/O Ports (src/ui-imgui/debugger/ioview) bez okna systému a měření času jeho snímku.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Katalog
 * portů, čítače aktivity, ring historie a filtr historie jsou skutečné
 * (jádro emulátoru); pomocné funkce fronty dbgapi (dbg_ui_io_*()) a skoky
 * do jiných oken nahrazují stuby tohoto souboru.
 *
 * Měření: s proměnnou prostředí MZTEST_IOW_PERF=1 test test_perf_report()
 * naplní ring historie na 50000 událostí, každý snímek přidá další (běžící
 * emulace) a vypíše střední a nejdelší čas snímku okna. Volby:
 * MZTEST_IOW_PERF_TAB (0 = Overview, 1 = History, výchozí 1),
 * MZTEST_IOW_PERF_FILTER (výraz filtru historie, výchozí prázdný),
 * MZTEST_IOW_PERF_FRAMES (počet měřených snímků, výchozí 30),
 * MZTEST_IOW_PERF_ADD (počet nových událostí na snímek, výchozí 2000).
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

extern "C" {
#include "mztest.h"
#include "unity.h"
#include "emulator/debugger/io_activity.h"
#include "emulator/debugger/io_catalog.h"
#include "emulator/debugger/io_history.h"
}

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/breakpoints/bpt_edit_panel.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/eventview/event_viewer_logic.h"
#include "ui-imgui/debugger/ioview/io_catalog_msgids.h"
#include "ui-imgui/debugger/ioview/io_window.h"
#include "ui-imgui/debugger/ioview/io_window_logic.h"
#include "ui-imgui/debugger/memmap/memmap_window.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/* ================================================================
 * Stuby pomocných funkcí fronty dbgapi a skoků
 * ================================================================ */

/** @brief Počet volání stubu dbg_disasm_show_in_slot(), slot a adresa posledního. */
static int s_disasm_calls = 0;
static int s_disasm_slot = -1;
static unsigned s_disasm_addr = 0;
/** @brief Počet volání stubů otevření editoru breakpointu, adresa a směr posledního. */
static int s_bp_iorq_calls = 0, s_bp_mem_calls = 0;
static unsigned s_bp_addr = 0;
static bool s_bp_write = false;
/** @brief Počet volání stubů nulování aktivity (všech portů, jednoho portu). */
static int s_reset_all_calls = 0, s_reset_port_calls = 0;
/** @brief Počet volání stubu vyprázdnění historie a změny kapacity; poslední požadovaná kapacita. */
static int s_clear_calls = 0, s_capacity_calls = 0;
static unsigned s_capacity_last = 0;
/** @brief Počet volání stubu přepočtu zpětných volání ladění. */
static int s_recompute_calls = 0;
/** @brief Počet volání stubu žádosti o fokus okna Memory Map. */
static int s_memmap_calls = 0;
/** @brief Počet volání stubu přidání breakpointu na PC a jeho adresa. */
static int s_bp_add_calls = 0;
static unsigned s_bp_add_addr = 0;

void dbg_disasm_show_in_slot(int slot_idx, uint16_t addr)
{
    s_disasm_calls++;
    s_disasm_slot = slot_idx;
    s_disasm_addr = addr;
}

extern "C" void bpt_edit_panel_open_new_iorq(uint16_t port, bool is_write)
{
    s_bp_iorq_calls++;
    s_bp_addr = port;
    s_bp_write = is_write;
}

extern "C" void bpt_edit_panel_open_new_mem(uint16_t addr, bool is_write)
{
    s_bp_mem_calls++;
    s_bp_addr = addr;
    s_bp_write = is_write;
}

extern "C" void memmap_window_request_focus(void)
{
    s_memmap_calls++;
}

extern "C" bool dbg_ui_io_activity_reset_all(void)
{
    s_reset_all_calls++;
    io_activity_reset_all();
    return true;
}

extern "C" bool dbg_ui_io_activity_reset_port(uint16_t port, bool is_8bit)
{
    (void)port;
    (void)is_8bit;
    s_reset_port_calls++;
    return true;
}

/**
 * @brief Stub vyprázdnění historie: vyprázdní ring přímo (v testu neběží emu vlákno).
 * @return Vždy true.
 */
extern "C" bool dbg_ui_io_history_clear(void)
{
    s_clear_calls++;
    io_history_clear();
    return true;
}

/**
 * @brief Stub změny kapacity historie: změní ji přímo.
 * @param capacity     Požadovaná kapacita.
 * @param out_capacity Výstup: skutečná kapacita; smí být NULL.
 * @return Vždy true.
 */
extern "C" bool dbg_ui_io_history_set_capacity(uint32_t capacity, uint32_t *out_capacity)
{
    s_capacity_calls++;
    s_capacity_last = capacity;
    io_history_set_capacity(capacity);
    if (out_capacity) *out_capacity = (uint32_t)g_io_history.capacity;
    return true;
}

extern "C" bool dbg_ui_debugger_state_recompute(void)
{
    s_recompute_calls++;
    return true;
}

extern "C" bool dbg_ui_bp_add(uint16_t addr, int *out_id)
{
    s_bp_add_calls++;
    s_bp_add_addr = addr;
    if (out_id) *out_id = 1;
    return true;
}

extern "C" void dbg_refresh_request(void)
{
}

/* ================================================================
 * Kontext ImGui a vstup
 * ================================================================ */

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @return Vytvořený kontext (je aktuální); ruší ho io_context_destroy().
 */
static ImGuiContext *io_context_create(void)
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
 * @brief Zruší kontext z io_context_create().
 * @param ctx Kontext.
 */
static void io_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Příznak otevření okna I/O Ports, který testy předávají oknu. */
static bool s_open = true;

/** @brief Jeden snímek s oknem I/O Ports (pevná poloha a velikost 980 x 580 logických px). */
static void io_frame(void)
{
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(40.0f, 40.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(ui_px(980.0f), ui_px(580.0f)), ImGuiCond_Always);
    io_window_render(&s_open);
    ImGui::Render();
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void io_frames(int n)
{
    for (int i = 0; i < n; i++) io_frame();
}

/* ================================================================
 * Ring historie
 * ================================================================ */

/** @brief Počet událostí na snímek ve zkušebních datech. */
#define IO_PER_FRAME 2000u

/** @brief Pořadové číslo příští zkušební události (od začátku testu). */
static uint32_t s_io_serial = 0;

/**
 * @brief Zapíše do ringu historie jednu zkušební událost.
 *
 * Událost číslo n má cpu_cycle = n (identita pro testy), snímek
 * n / IO_PER_FRAME a PC 0x1000 + (n * 37) & 0x7FF. Druh podle n % 10:
 * 0 = MR 0xE001, 1 = MW 0xE008, 2 a 3 = IN 0xCE, 4 = OUT 0x06CF (BCOL),
 * 5 = OUT 0xE0, jinak OUT 0xF2 (PSG).
 */
static void io_record_one(void)
{
    const uint32_t n = s_io_serial++;
    const unsigned r = n % 10u;
    const uint16_t pc = (uint16_t)(0x1000u + ((n * 37u) & 0x7FFu));
    const uint32_t frame = n / IO_PER_FRAME;
    const uint16_t line = (uint16_t)((n % IO_PER_FRAME) * 312u / IO_PER_FRAME);
    const uint16_t px = (uint16_t)((n * 7u) % 1136u);
    const uint8_t value = (uint8_t)(n & 0xFFu);
    if (r == 0) io_history_record_mem(true, 0xE001, value, pc, frame, line, px, n);
    else if (r == 1) io_history_record_mem(false, 0xE008, value, pc, frame, line, px, n);
    else if (r == 2 || r == 3) io_history_record(true, 0x12CE, value, pc, frame, line, px, n);
    else if (r == 4) io_history_record(false, 0x06CF, value, pc, frame, line, px, n);
    else if (r == 5) io_history_record(false, 0x00E0, value, pc, frame, line, px, n);
    else io_history_record(false, 0x34F2, value, pc, frame, line, px, n);
}

/**
 * @brief Zapíše do ringu historie několik zkušebních událostí.
 * @param n Počet událostí.
 */
static void io_record(size_t n)
{
    for (size_t i = 0; i < n; i++) io_record_one();
}

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    memset(&s_gui, 0, sizeof(s_gui));
    s_open = true;
    s_io_serial = 0;
    s_disasm_calls = 0;
    s_disasm_slot = -1;
    s_bp_iorq_calls = 0;
    s_bp_mem_calls = 0;
    s_reset_all_calls = 0;
    s_reset_port_calls = 0;
    s_clear_calls = 0;
    s_capacity_calls = 0;
    s_recompute_calls = 0;
    s_memmap_calls = 0;
    s_bp_add_calls = 0;
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) io_context_destroy(ImGui::GetCurrentContext());
}

/* ================================================================
 * Identita události v ringu historie (bez ImGui)
 * ================================================================ */

/**
 * @brief Přečte stav ringu historie do obrazu a polohy v pořadových číslech.
 * @param pos  Poloha.
 * @param snap Výstup: obraz ringu.
 * @return Návratová hodnota iow_ring_pos_update().
 */
static bool io_pos_read(st_IOW_RING_POS *pos, st_IOW_RING_SNAP *snap)
{
    *snap = iow_ring_snap_read(&g_io_history);
    return iow_ring_pos_update(pos, snap);
}

/**
 * @brief Výběr drží identitu události: po přetečení ringu ukazuje seq na tutéž událost, vypadlá událost výběr ruší (V99).
 */
static void test_history_seq_survives_ring_overflow(void)
{
    io_history_set_capacity(IO_HISTORY_MIN_CAPACITY);
    const size_t cap = g_io_history.capacity;
    io_record(cap - 10);
    st_IOW_RING_POS pos = {};
    st_IOW_RING_SNAP snap;
    TEST_ASSERT_TRUE_MESSAGE(io_pos_read(&pos, &snap), "the first read must start a new numbering");
    TEST_ASSERT_EQUAL_UINT64(cap - 10, pos.end_seq);
    /* "vybraná" událost: index 100, cpu_cycle = její pořadí */
    const st_IO_HISTORY_EVENT *e = iow_ring_snap_event(&snap, 100);
    TEST_ASSERT_NOT_NULL(e);
    const st_IO_HISTORY_EVENT copy = *e;
    TEST_ASSERT_EQUAL_UINT32(100, copy.cpu_cycle);
    const uint64_t seq = evw_index_to_seq(100, pos.end_seq, pos.count);

    /* ring přeteče o 40 událostí: nejstarších 40 vypadlo, indexy se posunuly */
    io_record(50);
    TEST_ASSERT_FALSE_MESSAGE(io_pos_read(&pos, &snap), "new events must not invalidate the sequence numbers");
    const int64_t idx = evw_seq_to_index(seq, pos.end_seq, pos.count);
    TEST_ASSERT_EQUAL_INT64_MESSAGE(60, idx, "the selected event moved 40 places towards the start of the ring");
    e = iow_ring_snap_event(&snap, (size_t)idx);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(100, e->cpu_cycle, "the sequence number must still address the same event");
    TEST_ASSERT_TRUE(iow_event_same(e, &copy));

    /* další přetečení vybranou událost přepíše: výběr zaniká */
    io_record(100);
    TEST_ASSERT_FALSE(io_pos_read(&pos, &snap));
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, evw_seq_to_index(seq, pos.end_seq, pos.count), "an event that left the ring must not be selected");

    /* vyprázdnění ringu: pořadová čísla přestávají platit */
    io_history_clear();
    TEST_ASSERT_TRUE_MESSAGE(io_pos_read(&pos, &snap), "clearing the ring must invalidate the sequence numbers");
    TEST_ASSERT_EQUAL_UINT64(0, pos.end_seq);
    io_history_set_capacity(IO_HISTORY_DEFAULT_CAPACITY);
}

/**
 * @brief Ring, který mezi dvěma čteními přetekl celý (posun zápisu je znám jen modulo kapacita), začne číslovat znovu.
 */
static void test_history_seq_whole_ring_replaced(void)
{
    io_history_set_capacity(IO_HISTORY_MIN_CAPACITY);
    const size_t cap = g_io_history.capacity;
    io_record(cap + 5);
    st_IOW_RING_POS pos = {};
    st_IOW_RING_SNAP snap;
    TEST_ASSERT_TRUE(io_pos_read(&pos, &snap));
    /* přesně kapacita nových událostí: místo zápisu je tam, kde bylo, obsah je celý jiný */
    io_record(cap);
    TEST_ASSERT_TRUE_MESSAGE(io_pos_read(&pos, &snap), "a ring replaced as a whole must not keep the old sequence numbers");
    /* kapacita a kus navíc */
    io_record(2 * cap + 17);
    TEST_ASSERT_TRUE(io_pos_read(&pos, &snap));
    /* běžný přírůstek dál čísluje spojitě */
    const uint64_t end = pos.end_seq;
    io_record(17);
    TEST_ASSERT_FALSE(io_pos_read(&pos, &snap));
    TEST_ASSERT_EQUAL_UINT64(end + 17, pos.end_seq);
    /* změna kapacity */
    io_history_set_capacity(5000);
    TEST_ASSERT_TRUE(io_pos_read(&pos, &snap));
    io_history_set_capacity(IO_HISTORY_DEFAULT_CAPACITY);
}

/**
 * @brief Obraz ringu převádí index na místo v poli podle stavu při čtení, i když ring mezitím dostal další události.
 */
static void test_history_snapshot_is_stable(void)
{
    io_history_set_capacity(IO_HISTORY_MIN_CAPACITY);
    const size_t cap = g_io_history.capacity;
    io_record(cap + 100);
    const st_IOW_RING_SNAP snap = iow_ring_snap_read(&g_io_history);
    TEST_ASSERT_EQUAL_UINT(cap, snap.count);
    const st_IO_HISTORY_EVENT *e = iow_ring_snap_event(&snap, 500);
    TEST_ASSERT_NOT_NULL(e);
    const uint32_t cycle = e->cpu_cycle;
    /* emu vlákno zapíše 30 událostí uprostřed snímku okna */
    io_record(30);
    e = iow_ring_snap_event(&snap, 500);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(cycle, e->cpu_cycle, "an index of the snapshot must keep addressing the same event");
    TEST_ASSERT_NULL(iow_ring_snap_event(&snap, cap));
    /* rozdílné události nejsou totožné */
    const st_IO_HISTORY_EVENT *a = iow_ring_snap_event(&snap, 600), *b = iow_ring_snap_event(&snap, 601);
    TEST_ASSERT_FALSE(iow_event_same(a, b));
    TEST_ASSERT_TRUE(iow_event_same(a, a));
    TEST_ASSERT_FALSE(iow_event_same(a, NULL));
    io_history_set_capacity(IO_HISTORY_DEFAULT_CAPACITY);
}

/* ================================================================
 * Okno: vstup myší a klávesnicí
 * ================================================================ */

/**
 * @brief Klikne tlačítkem myši do středu obdélníku značky ui_test_mark() (čtyři snímky).
 * @param mark   Jméno značky.
 * @param button 0 = levé, 1 = pravé tlačítko.
 */
static void io_click_mark_button(const char *mark, int button)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    io_frame();
    io.AddMouseButtonEvent(button, true);
    io_frame();
    io.AddMouseButtonEvent(button, false);
    io_frame();
    io_frame();
}

/**
 * @brief Klikne levým tlačítkem do středu obdélníku značky.
 * @param mark Jméno značky.
 */
static void io_click_mark(const char *mark)
{
    io_click_mark_button(mark, 0);
}

/**
 * @brief Klikne pravým tlačítkem do středu obdélníku značky.
 * @param mark Jméno značky.
 */
static void io_right_click_mark(const char *mark)
{
    io_click_mark_button(mark, 1);
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void io_key(ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    io_frame();
    io.AddKeyEvent(key, false);
    io_frame();
}

/** @brief Odsune ukazatel myši mimo okna. */
static void io_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    io_frame();
}

/**
 * @brief Napíše text do právě rozepsaného pole.
 * @param text Text (UTF-8).
 */
static void io_type(const char *text)
{
    ImGui::GetIO().AddInputCharactersUTF8(text);
    io_frames(2);
}

/**
 * @brief Najde rolovací oblast tabulky (potomek okna I/O Ports s největším svislým rozsahem posunu).
 * @return Okno ImGui, nebo NULL.
 */
static ImGuiWindow *io_scroll_child(void)
{
    ImGuiWindow *root = ImGui::FindWindowByName("###io_main");
    if (!root) return NULL;
    ImGuiWindow *best = NULL;
    for (ImGuiWindow *w : GImGui->Windows) {
        if (w == root || w->RootWindow != root || !w->WasActive) continue;
        if (!best || w->ScrollMax.y > best->ScrollMax.y) best = w;
    }
    return best;
}

/**
 * @brief Připraví ring historie s @p events událostmi, okno ve výchozím stavu na dané záložce a kontext ImGui.
 * @param capacity Kapacita ringu historie.
 * @param events   Počet zkušebních událostí.
 * @param tab      0 = Overview, 1 = History.
 * @return Kontext ImGui; ruší ho io_window_end().
 */
static ImGuiContext *io_window_begin(size_t capacity, size_t events, int tab)
{
    io_history_set_capacity(capacity);
    io_record(events);
    io_window_test_reset();
    ImGuiContext *ctx = io_context_create();
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    io_window_test_select_tab(tab);
    io_frames(4);
    return ctx;
}

/**
 * @brief Uklidí po io_window_begin(): zavře okno (odhlásí sledování), zruší kontext a vrátí výchozí kapacitu historie.
 * @param ctx Kontext z io_window_begin().
 */
static void io_window_end(ImGuiContext *ctx)
{
    s_open = false;
    io_frame();
    s_open = true;
    io_context_destroy(ctx);
    io_history_set_capacity(IO_HISTORY_DEFAULT_CAPACITY);
}

/**
 * @brief První port sekce katalogu, který se na této sestavě ukazuje.
 * @param prefix Začátek jména portu (např. "GDG -").
 * @return Položka katalogu, nebo NULL.
 */
static const st_IO_PORT_DESC *io_first_port(const char *prefix)
{
    for (size_t i = 0, n = io_catalog_count(); i < n; i++) {
        if (!io_catalog_present(i)) continue;
        const st_IO_PORT_DESC *p = io_catalog_at(i);
        if (!p || !p->name) continue;
        if (p->available_for_mzarch != 0 && (p->available_for_mzarch & MZ_AVAIL_800) == 0) continue;
        if (strncmp(p->name, prefix, strlen(prefix)) == 0) return p;
    }
    return NULL;
}

/* ================================================================
 * Okno: záložka Overview
 * ================================================================ */

/**
 * @brief Seznam zařízení: "All" má nadpisy sekcí, zařízení jen své porty; výběr se drží.
 */
static void test_overview_devices(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 0, 0);
    size_t total = 0;
    const size_t match = io_window_test_overview_ports(&total);
    TEST_ASSERT_TRUE_MESSAGE(total > 20, "the catalog must list the ports of the machine");
    TEST_ASSERT_EQUAL_UINT(total, match);
    TEST_ASSERT_EQUAL_STRING("all", io_window_test_device());
    const size_t rows_all = io_window_test_overview_rows();
    TEST_ASSERT_TRUE_MESSAGE(rows_all > total, "the All view must add a heading row per section");

    /* první zařízení v seznamu je GDG */
    io_click_mark("io.dev0");
    io_mouse_away();
    TEST_ASSERT_EQUAL_STRING_MESSAGE("gdg", io_window_test_device(), "a click must select the device");
    const size_t rows_gdg = io_window_test_overview_rows();
    TEST_ASSERT_TRUE_MESSAGE(rows_gdg > 0 && rows_gdg < total, "a device view must list only its ports");

    /* výběr přežije přepnutí záložky a zavření okna */
    io_window_test_select_tab(1);
    io_frames(2);
    TEST_ASSERT_EQUAL_INT(1, io_window_test_tab());
    io_window_test_select_tab(0);
    io_frames(2);
    s_open = false;
    io_frames(2);
    s_open = true;
    io_frames(3);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("gdg", io_window_test_device(), "the selected device must be remembered while the program runs");
    TEST_ASSERT_EQUAL_UINT(rows_gdg, io_window_test_overview_rows());

    io_click_mark("io.dev_all");
    io_mouse_away();
    TEST_ASSERT_EQUAL_STRING("all", io_window_test_device());
    TEST_ASSERT_EQUAL_UINT(rows_all, io_window_test_overview_rows());
    io_window_end(ctx);
}

/**
 * @brief Seznam zařízení s filtrem: jen zařízení se shodou; vybrané zařízení bez shody zůstává vybrané s počtem 0.
 */
static void test_overview_devices_follow_filter(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 0, 0);
    const int devices_all = io_window_test_devices_shown();
    TEST_ASSERT_TRUE_MESSAGE(devices_all >= 4, "the machine must list several devices");

    /* filtr bez shody a pohled All: žádné zařízení, jen řádek All */
    io_click_mark("io.filter");
    io_type("zzzz");
    io_frames(2);
    TEST_ASSERT_EQUAL_UINT(0, io_window_test_overview_ports(NULL));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, io_window_test_devices_shown(), "a filter without a match must hide all devices");
    TEST_ASSERT_EQUAL_STRING("all", io_window_test_device());
    io_mouse_away();
    io_click_mark("io.empty_action");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(devices_all, io_window_test_devices_shown(), "clearing the filter must bring the devices back");

    /* filtr se shodou jen v některých zařízeních */
    io_click_mark("io.filter");
    io_type("psg");
    io_frames(2);
    TEST_ASSERT_TRUE(io_window_test_overview_ports(NULL) > 0);
    const int devices_psg = io_window_test_devices_shown();
    TEST_ASSERT_TRUE_MESSAGE(devices_psg >= 1 && devices_psg < devices_all, "only the devices with a matching port may stay listed");
    io_key(ImGuiKey_Escape);
    io_mouse_away();

    /* vybrané zařízení (první v seznamu, GDG) přijde filtrem o všechny řádky: zůstává vybrané a v seznamu */
    io_click_mark("io.filter");
    io_key(ImGuiKey_Backspace);
    io_key(ImGuiKey_Backspace);
    io_key(ImGuiKey_Backspace);
    io_frames(2);
    TEST_ASSERT_EQUAL_STRING("", io_window_test_overview_filter());
    io_mouse_away();
    io_click_mark("io.dev0");
    io_mouse_away();
    TEST_ASSERT_EQUAL_STRING("gdg", io_window_test_device());
    io_click_mark("io.filter");
    io_type("zzzz");
    io_frames(2);
    TEST_ASSERT_EQUAL_UINT(0, io_window_test_overview_rows());
    TEST_ASSERT_EQUAL_STRING_MESSAGE("gdg", io_window_test_device(), "the selection must not jump when the filter hides all ports of the device");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, io_window_test_devices_shown(), "the selected device must stay listed (with the count 0)");
    io_window_end(ctx);
}

/**
 * @brief Klik na adresu portu rozbalí rozpis bitů (další řádky tabulky); rozbalení přežije změnu zařízení i filtr.
 */
static void test_overview_expand_port(void)
{
    const st_IO_PORT_DESC *gdg = io_first_port("GDG -");
    TEST_ASSERT_NOT_NULL(gdg);
    TEST_ASSERT_TRUE_MESSAGE(gdg->bits && gdg->bit_count > 0, "the first GDG port is expected to have a bit breakdown");
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 0, 0);
    io_click_mark("io.dev0");
    io_mouse_away();
    const size_t rows = io_window_test_overview_rows();
    TEST_ASSERT_FALSE(io_window_test_expanded(gdg->addr));

    io_click_mark("io.port_first");
    io_mouse_away();
    TEST_ASSERT_TRUE_MESSAGE(io_window_test_expanded(gdg->addr), "a click on the address must expand the port");
    const size_t rows_open = io_window_test_overview_rows();
    TEST_ASSERT_TRUE_MESSAGE(rows_open >= rows + gdg->bit_count, "the bit breakdown must add a row per bit field");

    /* jiné zařízení a zpět: port zůstává rozbalený */
    io_click_mark("io.dev1");
    io_mouse_away();
    TEST_ASSERT_TRUE(strcmp("gdg", io_window_test_device()) != 0);
    io_click_mark("io.dev0");
    io_mouse_away();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(rows_open, io_window_test_overview_rows(), "the expansion must survive a change of the device");

    /* filtr, který port skryje, skryje i jeho rozpis; po smazání filtru je zpět */
    io_click_mark("io.filter");
    io_type("zzzz");
    io_frames(2);
    TEST_ASSERT_EQUAL_STRING("zzzz", io_window_test_overview_filter());
    TEST_ASSERT_EQUAL_UINT(0, io_window_test_overview_rows());
    TEST_ASSERT_EQUAL_UINT(0, io_window_test_overview_ports(NULL));
    io_mouse_away();
    io_click_mark("io.empty_action");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", io_window_test_overview_filter(), "Clear Filter must empty the filter");
    TEST_ASSERT_EQUAL_UINT(rows_open, io_window_test_overview_rows());

    /* druhý klik sbalí */
    io_click_mark("io.port_first");
    io_mouse_away();
    TEST_ASSERT_FALSE(io_window_test_expanded(gdg->addr));
    TEST_ASSERT_EQUAL_UINT(rows, io_window_test_overview_rows());
    io_window_end(ctx);
}

/**
 * @brief Přepínač Track odhlásí a přihlásí okno ze sledování a požádá o přepočet zpětných volání; Reset Activity pošle příkaz.
 */
static void test_overview_track_and_reset(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 0, 0);
    TEST_ASSERT_TRUE(io_window_test_tracking());
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, g_io_window_tracking_active, "an open window with Track on must request the tracking");
    const int recompute = s_recompute_calls;
    TEST_ASSERT_TRUE(recompute >= 1);

    io_click_mark("io.track");
    io_mouse_away();
    TEST_ASSERT_FALSE_MESSAGE(io_window_test_tracking(), "a click must switch Track off");
    TEST_ASSERT_EQUAL_UINT8(0, g_io_window_tracking_active);
    TEST_ASSERT_EQUAL_INT_MESSAGE(recompute + 1, s_recompute_calls, "the change must be sent to the emulator once");

    io_click_mark("io.track");
    io_mouse_away();
    TEST_ASSERT_TRUE(io_window_test_tracking());
    TEST_ASSERT_EQUAL_UINT8(1, g_io_window_tracking_active);

    io_click_mark("io.reset");
    io_mouse_away();
    TEST_ASSERT_EQUAL_INT(1, s_reset_all_calls);

    /* zavřené okno nesleduje */
    s_open = false;
    io_frames(2);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, g_io_window_tracking_active, "a closed window must not track");
    s_open = true;
    io_frames(2);
    TEST_ASSERT_EQUAL_UINT8(1, g_io_window_tracking_active);
    io_window_end(ctx);
}

/**
 * @brief Barvy aktivity (zelený text, červený podklad) má řádek portu jen při zapnutém sledování.
 *
 * Čítače aktivity po vypnutí Track stojí na posledních hodnotách; sloupec
 * Activity pak ukazuje "--" a řádek nesmí vypadat jako aktivní.
 */
static void test_overview_no_heat_without_tracking(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 0, 0);
    /* 0xCE čtení 50/s (zelený text), 0xCF06 zápis 12500/s (zelený text a červený podklad); sběrnicová adresa je 0x06CF */
    for (unsigned b = 0; b < IO_ACTIVITY_BUCKET_COUNT; b++) {
        g_io_activity[0x00CE].hits_per_frame_in[b] = 1;
        g_io_activity[0x06CF].hits_per_frame_out[b] = 250;
    }
    io_frames(2);
    int hot = -1;
    TEST_ASSERT_TRUE_MESSAGE(io_window_test_heat_rows(&hot) >= 2, "tracked ports over the threshold must have the green text");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, hot, "a tracked port over the hot threshold must have the red background");

    io_click_mark("io.track");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_FALSE(io_window_test_tracking());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, io_window_test_heat_rows(&hot), "no row may keep the green text while tracking is off");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, hot, "no row may keep the red background while tracking is off");

    io_click_mark("io.track");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_TRUE(io_window_test_heat_rows(&hot) >= 2);
    TEST_ASSERT_EQUAL_INT(1, hot);
    io_activity_reset_all();
    io_window_end(ctx);
}

/**
 * @brief Kontextová nabídka adresy: "Add IORQ W BP" otevře editor breakpointu, "Show in History tab" nastaví filtr a přepne záložku.
 */
static void test_overview_context_menu(void)
{
    const st_IO_PORT_DESC *gdg = io_first_port("GDG -");
    TEST_ASSERT_NOT_NULL(gdg);
    TEST_ASSERT_TRUE_MESSAGE(gdg->addr <= 0xFF, "the first GDG port is expected to be an 8-bit port");
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 300, 0);

    io_right_click_mark("io.port_first");
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "a right click on the address must open the menu");
    TEST_ASSERT_FALSE_MESSAGE(io_window_test_expanded(gdg->addr), "a right click must not expand the port");
    io_click_mark("io.ctx_bp_w");
    io_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_bp_iorq_calls, "Add IORQ W BP must open the breakpoint editor");
    TEST_ASSERT_TRUE(s_bp_write);
    TEST_ASSERT_EQUAL_HEX16(gdg->addr, s_bp_addr);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));

    io_right_click_mark("io.port_first");
    io_click_mark("io.ctx_hist");
    io_mouse_away();
    io_frames(2);
    char expect[32];
    snprintf(expect, sizeof(expect), "port:%02X", (unsigned)gdg->addr);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(expect, io_window_test_history_filter(), "Show in History tab must set the history filter");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, io_window_test_tab(), "Show in History tab must switch the tab");
    io_window_end(ctx);
}

/**
 * @brief Skok z jiného okna vybere zařízení portu, zruší filtr, který by port skryl, a přepne na Overview.
 */
static void test_request_show_port(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 300, 1);
    TEST_ASSERT_EQUAL_INT(1, io_window_test_tab());
    io_window_request_show_port(0xD4);
    io_frames(3);
    TEST_ASSERT_TRUE(s_gui.showIoWindow);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, io_window_test_tab(), "the jump must switch to Overview");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("ctc8253", io_window_test_device(), "the jump must select the device of the port");

    /* filtr, který port skrývá, se zruší; MMIO adresa vybere sekci MMIO */
    io_click_mark("io.filter");
    io_type("zzzz");
    io_mouse_away();
    io_window_request_show_port(0xE008);
    io_frames(3);
    TEST_ASSERT_EQUAL_STRING("", io_window_test_overview_filter());
    TEST_ASSERT_EQUAL_STRING("mmio", io_window_test_device());

    /* port, který v katalogu není: okno zůstane, jak je */
    io_window_request_show_port(0x3F);
    io_frames(3);
    TEST_ASSERT_EQUAL_STRING("mmio", io_window_test_device());
    io_window_end(ctx);
}

/**
 * @brief Nabídka View: změna kapacity nad neprázdnou historií se ptá; Esc ji nechá, Enter ji změní.
 */
static void test_view_capacity_confirm(void)
{
    ImGuiContext *ctx = io_window_begin(5000, 300, 0);
    TEST_ASSERT_EQUAL_UINT(5000, g_io_history.capacity);

    io_click_mark("io.menu_view");
    io_click_mark("io.view_cap");
    io_click_mark("io.cap_first");
    io_mouse_away();
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "changing the capacity of a non-empty history must ask first");
    TEST_ASSERT_EQUAL_INT(0, s_capacity_calls);
    io_key(ImGuiKey_Escape);
    io_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_capacity_calls, "Esc must keep the capacity");
    TEST_ASSERT_EQUAL_UINT(300, g_io_history.count);

    io_click_mark("io.menu_view");
    io_click_mark("io.view_cap");
    io_click_mark("io.cap_first");
    io_mouse_away();
    io_frames(2);
    io_frames(3);
    io_click_mark("ui.modal_ok");
    io_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_capacity_calls, "the red button must change the capacity");
    TEST_ASSERT_EQUAL_UINT(1000, s_capacity_last);
    TEST_ASSERT_EQUAL_UINT(1000, g_io_history.capacity);
    TEST_ASSERT_EQUAL_UINT(0, g_io_history.count);

    /* prázdná historie: bez dotazu (volba téže kapacity nedělá nic) */
    io_click_mark("io.menu_view");
    io_click_mark("io.view_cap");
    io_click_mark("io.cap_first");
    io_mouse_away();
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    TEST_ASSERT_EQUAL_INT(1, s_capacity_calls);
    io_window_end(ctx);
}

/**
 * @brief Nabídka View > Heat Thresholds... otevře dialog prahů; Esc i tlačítko Close (Enter) ho zavřou, prahy zůstávají výchozí.
 */
static void test_view_heat_dialog(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 0, 0);
    io_click_mark("io.menu_view");
    io_click_mark("io.view_heat");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Heat Thresholds... must open the dialog");
    io_click_mark("io.heat_reset");
    io_mouse_away();
    int text_active = 0, bg_hot = 0;
    io_window_heat_thresholds(&text_active, &bg_hot);
    TEST_ASSERT_EQUAL_INT(1, text_active);
    TEST_ASSERT_EQUAL_INT(10000, bg_hot);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Reset to defaults must keep the dialog open");
    io_key(ImGuiKey_Escape);
    io_frame();
    TEST_ASSERT_FALSE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Esc must close the dialog");

    io_click_mark("io.menu_view");
    io_click_mark("io.view_heat");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    io_key(ImGuiKey_Enter);
    io_frame();
    TEST_ASSERT_FALSE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Enter must close the dialog (Close is the main button)");
    io_window_end(ctx);
}

/* ================================================================
 * Okno: záložka History
 * ================================================================ */

/**
 * @brief Výběr řádku ukáže detail a vypne Follow; výběr drží událost i po přetečení ringu a zanikne, když událost vypadne (V99).
 */
static void test_history_selection_keeps_event(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 950, 1);
    TEST_ASSERT_EQUAL_UINT(950, io_window_test_history_shown());
    TEST_ASSERT_TRUE_MESSAGE(io_window_test_follow(), "Follow is on by default");
    TEST_ASSERT_EQUAL_INT64(-1, io_window_test_selected_cycle());

    io_click_mark("io.row0");
    io_mouse_away();
    const long long cycle = io_window_test_selected_cycle();
    TEST_ASSERT_TRUE_MESSAGE(cycle >= 0, "a click must select the row");
    TEST_ASSERT_FALSE_MESSAGE(io_window_test_follow(), "selecting a row must switch Follow off");

    /* PC vybrané události: tlačítko v detailu ji ukáže v prvním okně disassembleru */
    io_click_mark("io.pc_btn");
    io_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_disasm_calls, "the PC button must show the address in the disassembler");
    TEST_ASSERT_EQUAL_INT(0, s_disasm_slot);
    TEST_ASSERT_EQUAL_HEX16(0x1000u + (((unsigned)cycle * 37u) & 0x7FFu), s_disasm_addr);

    /* ring přeteče o 150 událostí: vybraná událost se v ringu posunula, výběr ji drží */
    io_record(200);
    io_frames(3);
    TEST_ASSERT_EQUAL_UINT(IO_HISTORY_MIN_CAPACITY, io_window_test_history_shown());
    TEST_ASSERT_EQUAL_INT64_MESSAGE(cycle, io_window_test_selected_cycle(), "the selection must keep the event when the ring overflows");

    /* další přetečení vybranou událost přepíše: výběr i detail zanikají */
    io_record(900);
    io_frames(3);
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, io_window_test_selected_cycle(), "an event that left the ring must not stay selected");

    /* nový výběr; ring mezi dvěma snímky přeteče celý: výběr nesmí přeskočit na jinou událost */
    io_click_mark("io.row0");
    io_mouse_away();
    TEST_ASSERT_TRUE(io_window_test_selected_cycle() >= 0);
    io_record(IO_HISTORY_MIN_CAPACITY);
    io_frames(3);
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, io_window_test_selected_cycle(), "a ring replaced as a whole must clear the selection");
    TEST_ASSERT_EQUAL_UINT(IO_HISTORY_MIN_CAPACITY, io_window_test_history_shown());
    io_window_end(ctx);
}

/**
 * @brief Filtr psaný do pole zúží řádky, nové události se doplňují; neplatný výraz má vlastní prázdný stav a Clear Filter ho smaže.
 */
static void test_history_filter(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 500, 1);
    TEST_ASSERT_EQUAL_UINT(500, io_window_test_history_shown());

    io_click_mark("io.hist_filter");
    io_type("port:CE");
    io_frames(2);
    TEST_ASSERT_EQUAL_STRING("port:CE", io_window_test_history_filter());
    /* dvě z deseti zkušebních událostí jsou IN 0xCE */
    TEST_ASSERT_EQUAL_UINT_MESSAGE(100, io_window_test_history_shown(), "the filter must keep only the port 0xCE events");
    io_record(100);
    io_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(120, io_window_test_history_shown(), "new events must be added to the filtered list");

    /* jméno portu z katalogu: text bez předpony hledá ve jméně (rozepsané pole by text vrátilo ze své kopie) */
    ImGui::ClearActiveID();
    io_frame();
    io_window_test_set_history_filter("psg");
    io_frames(2);
    TEST_ASSERT_EQUAL_UINT(240, io_window_test_history_shown());

    /* neplatný výraz: nic neprojde, stav to řekne, Clear Filter výraz smaže */
    io_window_test_set_history_filter("port:");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, io_window_test_history_shown(), "an invalid expression must not pass any event");
    io_click_mark("io.empty_action");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_EQUAL_STRING("", io_window_test_history_filter());
    TEST_ASSERT_EQUAL_UINT(600, io_window_test_history_shown());
    io_window_end(ctx);
}

/**
 * @brief Kontextová nabídka řádku: podnabídka Set Filter nastaví filtr z události; u události MMIO se nenabízí port: (V100).
 */
static void test_history_row_menu(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 500, 1);
    /* jen čtení paměti 0xE001: první řádek je událost MMIO */
    io_window_test_set_history_filter("mr");
    io_frames(3);
    TEST_ASSERT_EQUAL_UINT(50, io_window_test_history_shown());

    io_right_click_mark("io.row0");
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "a right click on the row must open the menu");
    TEST_ASSERT_TRUE_MESSAGE(io_window_test_selected_cycle() >= 0, "a right click must select the row");
    TEST_ASSERT_FALSE_MESSAGE(io_window_test_follow(), "selecting a row with the right button must switch Follow off");
    io_click_mark("io.hctx_and");
    io_click_mark("io.hctx_and_first");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("mr addr:E001", io_window_test_history_filter(),
                                     "Add AND of an MMIO event must offer addr:, not port:");
    TEST_ASSERT_EQUAL_UINT(50, io_window_test_history_shown());

    io_right_click_mark("io.row0");
    io_click_mark("io.hctx_set");
    io_click_mark("io.hctx_set_first");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("addr:E001", io_window_test_history_filter(), "Set Filter must replace the filter with the token");

    /* událost IORQ: první token je port: s dolním bajtem adresy */
    io_window_test_set_history_filter("value:02 | value:0C");
    io_frames(3);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(4, io_window_test_history_shown(), "events 2, 12, 258 and 268 have these values; the first one is IN 0xCE");
    io_right_click_mark("io.row0");
    io_click_mark("io.hctx_set");
    io_click_mark("io.hctx_set_first");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_EQUAL_STRING("port:CE", io_window_test_history_filter());

    /* Show Port in Overview: záložka Overview se zařízením portu */
    io_right_click_mark("io.row0");
    io_click_mark("io.hctx_show");
    io_mouse_away();
    io_frames(3);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, io_window_test_tab(), "Show Port in Overview must switch the tab");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("gdg", io_window_test_device(), "Show Port in Overview must select the device of the port");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", io_window_test_overview_filter(), "the jump must not narrow the Overview by a substring filter");
    io_window_end(ctx);
}

/**
 * @brief Kontextová nabídka řádku vydrží, i když řádek odroluje a událost vypadne z ringu.
 */
static void test_history_row_menu_survives_scroll(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 900, 1);
    io_right_click_mark("io.row0");
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    io_mouse_away();
    io_record(300);
    io_frames(3);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "the menu must stay open when its row scrolls away");
    /* událost z ringu vypadne: nabídka nesmí číst mimo ring */
    io_record(IO_HISTORY_MIN_CAPACITY - 1);
    io_frames(3);
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    io_click_mark("io.hist_filter");
    io_mouse_away();
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    io_window_end(ctx);
}

/**
 * @brief Follow drží konec, odrolování kolečkem ho vypne, stisk ho zapne a skočí na konec.
 */
static void test_history_follow(void)
{
    ImGuiContext *ctx = io_window_begin(5000, 2000, 1);
    ImGuiIO &io = ImGui::GetIO();
    ImGuiWindow *inner = io_scroll_child();
    TEST_ASSERT_NOT_NULL(inner);
    TEST_ASSERT_TRUE_MESSAGE(inner->ScrollMax.y > 100.0f, "the table must be scrollable");
    TEST_ASSERT_FLOAT_WITHIN(0.5f, inner->ScrollMax.y, inner->Scroll.y);

    io_record(50);
    io_frames(4);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "new events must keep the table at the end");

    const ImVec2 c = inner->InnerRect.GetCenter();
    io.AddMousePosEvent(c.x, c.y);
    io_frames(2);
    io.AddMouseWheelEvent(0.0f, 3.0f);
    io_frames(3);
    TEST_ASSERT_FALSE_MESSAGE(io_window_test_follow(), "scrolling up must switch Follow off");
    const float held_y = inner->Scroll.y;
    io_record(50);
    io_frames(4);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, held_y, inner->Scroll.y);

    io_click_mark("io.follow");
    TEST_ASSERT_TRUE_MESSAGE(io_window_test_follow(), "a click must switch Follow on");
    io_mouse_away();
    io_frames(3);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "switching Follow on must jump to the end");
    io_window_end(ctx);
}

/**
 * @brief Clear se ptá (Esc nic nesmaže, Enter smaže); prázdná historie s vypnutým Track nabízí zapnutí.
 */
static void test_history_clear_and_empty_states(void)
{
    ImGuiContext *ctx = io_window_begin(IO_HISTORY_MIN_CAPACITY, 400, 1);
    io_click_mark("io.row0");
    io_mouse_away();
    TEST_ASSERT_TRUE(io_window_test_selected_cycle() >= 0);

    io_click_mark("io.clear");
    io_mouse_away();
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Clear must ask first");
    io_key(ImGuiKey_Escape);
    io_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_clear_calls, "Esc must keep the history");
    TEST_ASSERT_EQUAL_UINT(400, io_window_test_history_shown());

    io_click_mark("io.clear");
    io_mouse_away();
    io_frames(2);
    io_frames(3);
    io_click_mark("ui.modal_ok");
    io_frames(3);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_clear_calls, "the red button must clear the history");
    TEST_ASSERT_EQUAL_UINT(0, io_window_test_history_shown());
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, io_window_test_selected_cycle(), "clearing the history must clear the selection");

    /* prázdná historie a vypnuté sledování: prázdný stav nabízí zapnutí */
    io_click_mark("io.hist_track");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_FALSE(io_window_test_tracking());
    io_click_mark("io.empty_action");
    io_mouse_away();
    io_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(io_window_test_tracking(), "the empty state must offer to start the tracking");
    TEST_ASSERT_EQUAL_UINT8(1, g_io_window_tracking_active);
    io_window_end(ctx);
}

/**
 * @brief Každý port katalogu sestavy patří do některé sekce (zbytková sekce "Other" zůstává prázdná).
 */
static void test_catalog_ports_have_sections(void)
{
    static const char *const prefixes[] = { "GDG -", "8255 PPI -", "8253 CTC -", "FDC -", "FDC1 -", "Memory bank -", "Memory ext -",
                                            "PSG -", "PSG stereo -", "Voice card -", "JOY", "Z80 PIO -", "MMIO -", "CMT hack -", "Unicard -",
                                            "Ramdisk -", "IDE8 -", "QDISK -", "Device -" };
    for (size_t i = 0, n = io_catalog_count(); i < n; i++) {
        if (!io_catalog_present(i)) continue;
        const st_IO_PORT_DESC *p = io_catalog_at(i);
        if (!p || !p->name) continue;
        bool found = false;
        for (size_t k = 0; k < sizeof(prefixes) / sizeof(prefixes[0]) && !found; k++) {
            found = strncmp(p->name, prefixes[k], strlen(prefixes[k])) == 0;
        }
        TEST_ASSERT_TRUE_MESSAGE(found, p->name);
    }
}

/**
 * @brief Je text v seznamu překládaných textů katalogu (g_io_catalog_msgids)?
 * @param text Text katalogu. @return true = je v seznamu.
 */
static bool io_text_has_msgid(const char *text)
{
    for (size_t k = 0; k < g_io_catalog_msgids_count; k++) {
        if (strcmp(text, g_io_catalog_msgids[k]) == 0) return true;
    }
    return false;
}

/**
 * @brief Vypadá text jako čeština bez diakritiky (slova, která katalog do S18 obsahoval)?
 * @param text Text katalogu. @return Nalezené slovo, nebo NULL.
 */
static const char *io_text_czech_word(const char *text)
{
    static const char *const words[] = { "Volba", "Stav ", "Vzdy", "overeno", "neaktivni", "rezerva", "ignorovano", "Klavesnicovy", "klavesnicovy",
                                         "Tiskarna", "Vstup", "blokovani", "rizeni", "motoru", "Dolnich", "Hornich", "radek", "adresa ", "oblasti",
                                         "paleta", "hledani", "invertuje", "sekundarni", "Druhy", "jen pri", "kanal", " osa ", "pres ", "jinak",
                                         "rezim", "Sirka", " do CMT", " z CMT", "Aktualni" };
    for (size_t k = 0; k < sizeof(words) / sizeof(words[0]); k++) {
        if (strstr(text, words[k])) return words[k];
    }
    return NULL;
}

/**
 * @brief S18: texty katalogu portů sestavy (popisy bitů, dlouhé názvy) jsou anglicky a mají klíč překladu.
 *
 * Katalog je v jádře a nepřekládá; okno I/O Ports texty překládá
 * funkcí io_catalog_tr() podle seznamu N_() v io_catalog_msgids.cpp. Text
 * katalogu, který v seznamu chybí, by zůstal nepřeložený, proto musí být
 * v seznamu každý. Prochází základní katalog g_io_ports[] (bez zařízení
 * na sběrnici, ta seznam nemají) a jen porty a tabulky této sestavy
 * (texty jiných sestav kryje běh testu s jejich MZARCH). Dál ověřuje, že
 * text neobsahuje česká slova bez diakritiky, která v katalogu bývala,
 * a že io_catalog_tr() snese NULL a prázdný text.
 */
static void test_catalog_texts_have_msgids(void)
{
    char msg[512];
    int texts = 0;
    for (size_t i = 0; i < g_io_ports_count; i++) {
        const st_IO_PORT_DESC *p = &g_io_ports[i];
        if (p->long_name && p->long_name[0]) {
            texts++;
            snprintf(msg, sizeof(msg), "port '%s': long name '%s' has no N_() entry in io_catalog_msgids.cpp", p->name ? p->name : "?", p->long_name);
            TEST_ASSERT_TRUE_MESSAGE(io_text_has_msgid(p->long_name), msg);
            snprintf(msg, sizeof(msg), "port '%s': long name '%s' contains the Czech word '%s'", p->name ? p->name : "?", p->long_name,
                     io_text_czech_word(p->long_name) ? io_text_czech_word(p->long_name) : "");
            TEST_ASSERT_NULL_MESSAGE(io_text_czech_word(p->long_name), msg);
        }
        for (size_t b = 0; p->bits && b < p->bit_count; b++) {
            const char *d = p->bits[b].description;
            if (!d || !d[0]) continue;
            texts++;
            snprintf(msg, sizeof(msg), "port '%s' bit '%s': description '%s' has no N_() entry in io_catalog_msgids.cpp", p->name ? p->name : "?",
                     p->bits[b].label ? p->bits[b].label : "?", d);
            TEST_ASSERT_TRUE_MESSAGE(io_text_has_msgid(d), msg);
            snprintf(msg, sizeof(msg), "port '%s' bit '%s': description '%s' contains the Czech word '%s'", p->name ? p->name : "?",
                     p->bits[b].label ? p->bits[b].label : "?", d, io_text_czech_word(d) ? io_text_czech_word(d) : "");
            TEST_ASSERT_NULL_MESSAGE(io_text_czech_word(d), msg);
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(texts > 100, "the catalog of this build has texts to check");
    /* seznam nemá prázdný ani zdvojený text (zdvojený by byl v .pot jednou, ale značí chybu při úpravě) */
    for (size_t k = 0; k < g_io_catalog_msgids_count; k++) {
        TEST_ASSERT_TRUE(g_io_catalog_msgids[k] && g_io_catalog_msgids[k][0]);
        for (size_t j = k + 1; j < g_io_catalog_msgids_count; j++) {
            TEST_ASSERT_TRUE_MESSAGE(strcmp(g_io_catalog_msgids[k], g_io_catalog_msgids[j]) != 0, g_io_catalog_msgids[k]);
        }
    }
    TEST_ASSERT_EQUAL_STRING("", io_catalog_tr(NULL));
    TEST_ASSERT_EQUAL_STRING("", io_catalog_tr(""));
    /* bez katalogu překladů (testy) vrací originál */
    TEST_ASSERT_EQUAL_STRING("unused", io_catalog_tr("unused"));
}

/**
 * @brief Položka základního katalogu portů podle adresy.
 * @param addr Adresa portu. @return Popis portu, nebo NULL.
 */
static const st_IO_PORT_DESC *io_catalog_port(uint16_t addr)
{
    for (size_t i = 0; i < g_io_ports_count; i++) {
        if (g_io_ports[i].addr == addr) return &g_io_ports[i];
    }
    return NULL;
}

/**
 * @brief Popis bitu portu podle indexu bitu (jen jednobitové položky).
 * @param p Port. @param bit Index bitu 0..7. @return Popis bitu, nebo NULL.
 */
static const st_IO_BIT_DESC *io_catalog_bit(const st_IO_PORT_DESC *p, int bit)
{
    for (size_t b = 0; p && p->bits && b < p->bit_count; b++) {
        if (p->bits[b].bit_index == bit && p->bits[b].bit_count == 1) return &p->bits[b];
    }
    return NULL;
}

/**
 * @brief Obsahuje popis bitu daný text? Selže se zprávou s celým popisem.
 * @param p Port. @param bit Index bitu. @param want Hledaný text.
 */
static void io_expect_bit_text(const st_IO_PORT_DESC *p, int bit, const char *want)
{
    char msg[256];
    const st_IO_BIT_DESC *d = io_catalog_bit(p, bit);
    snprintf(msg, sizeof(msg), "port 0x%02X bit %d: '%s' should contain '%s'", p ? p->addr : 0, bit,
             (d && d->description) ? d->description : "(no bit)", want);
    TEST_ASSERT_TRUE_MESSAGE(d && d->description && strstr(d->description, want), msg);
}

/**
 * @brief S21: Z80 PIO - významy bitů portu A a B podle zapojení MZ-800.
 *
 * Zdroj: báze mz800-knowledge `reference/agent/hw/07-pio-z80.md` (tabulky
 * Port A a Port B) a emulace `pioz80_port_get_raw_input()`: PA0 a PA1 jsou
 * vstupy stavu tiskárny (BUSY /RDA, /STA), PA2 a PA3 nezapojené vstupy na
 * zemi (čtou 0), PA4 invertovaný OUT0 obvodu 8253 (bez hradlování PC0,
 * proto ne "audio gate"), PA5 VBLN aktivní v 0, PA6 reset tiskárny IRT,
 * PA7 strobe; data tiskárny jdou portem B (PB0 až PB7, výstup). Do S20
 * katalog uváděl PA0 až PA3 jako data tiskárny a port B bez bitů.
 */
static void test_s21_pio_catalog_meanings(void)
{
    const st_IO_PORT_DESC *pa = io_catalog_port(0x00FE);
    const st_IO_PORT_DESC *pb = io_catalog_port(0x00FF);
    TEST_ASSERT_NOT_NULL_MESSAGE(pa, "Z80 PIO port A data (0xFE) is in the catalog");
    TEST_ASSERT_NOT_NULL_MESSAGE(pb, "Z80 PIO port B data (0xFF) is in the catalog");

    io_expect_bit_text(pa, 0, "BUSY");
    io_expect_bit_text(pa, 0, "IN)");
    io_expect_bit_text(pa, 1, "/STA");
    io_expect_bit_text(pa, 1, "IN)");
    io_expect_bit_text(pa, 2, "Not connected");
    io_expect_bit_text(pa, 3, "Not connected");
    io_expect_bit_text(pa, 4, "Inverted CTC0 OUT0");
    io_expect_bit_text(pa, 5, "0 = vertical blanking");
    io_expect_bit_text(pa, 6, "reset");
    io_expect_bit_text(pa, 6, "(OUT)");
    io_expect_bit_text(pa, 7, "strobe");
    io_expect_bit_text(pa, 7, "(OUT)");
    for (int bit = 0; bit < 8; bit++) {
        const st_IO_BIT_DESC *d = io_catalog_bit(pa, bit);
        char msg[160];
        snprintf(msg, sizeof(msg), "port A bit %d: no printer data and no audio gate ('%s')", bit, d ? d->description : "");
        TEST_ASSERT_TRUE_MESSAGE(d && !strstr(d->description, "data") && !strstr(d->description, "audio gate"), msg);
    }
    TEST_ASSERT_NOT_NULL_MESSAGE(pa->long_name, "port A long name");
    TEST_ASSERT_NULL_MESSAGE(strstr(pa->long_name, "Printer data"), pa->long_name);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(pa->long_name, "status"), pa->long_name);

    TEST_ASSERT_EQUAL_STRING_MESSAGE("Printer data (OUT)", pb->long_name, "port B long name");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(8, pb->bit_count, "port B has eight bits");
    for (int bit = 0; bit < 8; bit++) {
        char want[40], label[8];
        snprintf(want, sizeof(want), "Printer data bit %d (OUT)", bit);
        snprintf(label, sizeof(label), "PB%d", bit);
        const st_IO_BIT_DESC *d = io_catalog_bit(pb, bit);
        TEST_ASSERT_NOT_NULL_MESSAGE(d, label);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(label, d->label, label);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(want, d->description, label);
    }
}

/* ================================================================
 * Měření
 * ================================================================ */

/**
 * @brief Celé číslo z proměnné prostředí.
 * @param name Jméno proměnné.
 * @param def  Hodnota, když proměnná chybí nebo je prázdná.
 * @return Hodnota proměnné.
 */
static int io_env_int(const char *name, int def)
{
    const gchar *v = g_getenv(name);
    return (v && *v) ? atoi(v) : def;
}

/**
 * @brief Změří čas snímku okna s plnou historií 50000 událostí a přibývajícími událostmi (jen s MZTEST_IOW_PERF).
 *
 * Čas snímku = NewFrame() až Render() jednoho okna I/O Ports bez rendereru
 * (rozvržení a seznamy kreslení na procesoru; rasterizace se neměří).
 */
static void test_perf_report(void)
{
    if (!g_getenv("MZTEST_IOW_PERF")) {
        TEST_IGNORE_MESSAGE("set MZTEST_IOW_PERF=1 to measure");
        return;
    }
    const gchar *filter = g_getenv("MZTEST_IOW_PERF_FILTER");
    const int tab = io_env_int("MZTEST_IOW_PERF_TAB", 1);
    const int frames = io_env_int("MZTEST_IOW_PERF_FRAMES", 30);
    const int add = io_env_int("MZTEST_IOW_PERF_ADD", 2000);

    io_history_set_capacity(IO_HISTORY_MAX_CAPACITY);
    io_record(IO_HISTORY_MAX_CAPACITY + 1000u);
    TEST_ASSERT_EQUAL_UINT(IO_HISTORY_MAX_CAPACITY, g_io_history.count);

    io_window_test_reset();
    ImGuiContext *ctx = io_context_create();
    io_window_test_select_tab(tab);
    io_window_test_set_history_filter(filter ? filter : "");
    /* zahřátí: první snímky měří písma a sloupce */
    for (int i = 0; i < 4; i++) {
        io_record((size_t)add);
        io_frame();
    }
    double sum = 0.0, worst = 0.0;
    for (int i = 0; i < frames; i++) {
        io_record((size_t)add);
        const gint64 t0 = g_get_monotonic_time();
        io_frame();
        const double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
        sum += ms;
        if (ms > worst) worst = ms;
    }
    printf("IOW_PERF tab=%d filter='%s' add=%d frames=%d mean_ms=%.3f max_ms=%.3f\n", tab, filter ? filter : "", add, frames,
           sum / (double)frames, worst);

    /* úplný přepočet seznamu viditelných událostí: změna textu filtru */
    double rebuild_sum = 0.0;
    const int rebuilds = 5;
    for (int i = 0; i < rebuilds; i++) {
        char f2[160];
        snprintf(f2, sizeof(f2), "%s%s", filter ? filter : "", (i & 1) ? "" : " !value:FF");
        io_window_test_set_history_filter(f2);
        const gint64 t0 = g_get_monotonic_time();
        io_frame();
        rebuild_sum += (double)(g_get_monotonic_time() - t0) / 1000.0;
    }
    printf("IOW_PERF_REBUILD tab=%d filter='%s' mean_ms=%.3f\n", tab, filter ? filter : "", rebuild_sum / (double)rebuilds);
    fflush(stdout);
    s_open = false;
    io_frame();
    s_open = true;
    io_context_destroy(ctx);
    io_history_set_capacity(IO_HISTORY_DEFAULT_CAPACITY);
}

/** @brief Vstupní bod testů. */
int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_history_seq_survives_ring_overflow);
    RUN_TEST(test_history_seq_whole_ring_replaced);
    RUN_TEST(test_history_snapshot_is_stable);
    RUN_TEST(test_catalog_ports_have_sections);
    RUN_TEST(test_catalog_texts_have_msgids);
    RUN_TEST(test_s21_pio_catalog_meanings);
    RUN_TEST(test_overview_devices);
    RUN_TEST(test_overview_devices_follow_filter);
    RUN_TEST(test_overview_expand_port);
    RUN_TEST(test_overview_track_and_reset);
    RUN_TEST(test_overview_no_heat_without_tracking);
    RUN_TEST(test_overview_context_menu);
    RUN_TEST(test_request_show_port);
    RUN_TEST(test_view_capacity_confirm);
    RUN_TEST(test_view_heat_dialog);
    RUN_TEST(test_history_selection_keeps_event);
    RUN_TEST(test_history_filter);
    RUN_TEST(test_history_row_menu);
    RUN_TEST(test_history_row_menu_survives_scroll);
    RUN_TEST(test_history_follow);
    RUN_TEST(test_history_clear_and_empty_states);
    RUN_TEST(test_perf_report);
    const int result = UNITY_END();
    mztest_teardown();
    return result;
}
