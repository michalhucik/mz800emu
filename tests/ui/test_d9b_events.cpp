/**
 * @file   test_d9b_events.cpp
 * @brief  Testy okna Events (src/ui-imgui/debugger/eventview) bez okna systému a měření času jeho snímku.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Ring
 * událostí, filtr a dekodér jsou skutečné (jádro emulátoru); pomocné
 * funkce fronty dbgapi (dbg_ui_eventlog_*()), pauzu a skoky do jiných oken
 * nahrazují stuby tohoto souboru.
 *
 * Měření: s proměnnou prostředí MZTEST_EVW_PERF=1 test test_perf_report()
 * naplní ring na 200000 událostí, každý snímek přidá další (běžící
 * emulace) a vypíše střední a nejdelší čas snímku okna. Volby:
 * MZTEST_EVW_PERF_FILTER (výraz filtru, výchozí prázdný),
 * MZTEST_EVW_PERF_FRAMES (počet měřených snímků, výchozí 30),
 * MZTEST_EVW_PERF_ADD (počet nových událostí na snímek, výchozí 2000),
 * MZTEST_EVW_PERF_GROUP (0 až 3 = Group By, výchozí 0).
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
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
}

extern "C" {
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/dbgapi_emu.h"
#include "emulator/debugger/dbgapi_ui.h"
}
#include "emulator/debugger/trace/eventlog.h"
#include "emulator/debugger/trace/eventlog_trigger.h"
#include "emulator/debugger/eventlog_filter.h"
#include "gdg/video.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/eventview/event_viewer_logic.h"
#include "ui-imgui/debugger/eventview/event_viewer_window.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/* ================================================================
 * Stuby pomocných funkcí fronty dbgapi a skoků
 * ================================================================ */

/** @brief Počet volání stubu dbg_ui_pause(). */
static int s_pause_calls = 0;
/** @brief Počet volání stubu dbg_ui_pause_toggle() (Alt+P okna i napodobených globálních zkratek). */
static int s_pause_toggle_calls = 0;
/** @brief Počet volání stubu dbg_disasm_show_in_slot() a adresa posledního. */
static int s_disasm_calls = 0;
static unsigned s_disasm_addr = 0;
/** @brief Počet volání stubu io_window_request_show_port() a adresa posledního. */
static int s_io_calls = 0;
static unsigned s_io_addr = 0;
/** @brief Počet volání stubu dbg_ui_eventlog_trigger_set() s filtrem (zapnutí) a bez něj (vypnutí). */
static int s_trigger_set_calls = 0, s_trigger_off_calls = 0;
/** @brief Počet volání stubu dbg_ui_eventlog_import_file(). */
static int s_import_calls = 0;

extern "C" bool dbg_ui_pause(void)
{
    s_pause_calls++;
    return true;
}
extern "C" bool dbg_ui_pause_toggle(void)
{
    s_pause_toggle_calls++;
    return true;
}

/**
 * @brief Napodobené globální zkratky emulátoru: Alt+P (bez Shift a Ctrl) přepne pauzu jako imgui_global_shortcuts().
 *
 * Rám okna (ui_window_end()) je volá při fokusu okna Events; skutečné
 * zkratky potřebují celé jádro.
 */
static void ev_global_shortcuts(void)
{
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyAlt && !io.KeyShift && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P, false)) (void)dbg_ui_pause_toggle();
}
void dbg_disasm_show_in_slot(int slot_idx, uint16_t addr)
{
    (void)slot_idx;
    s_disasm_calls++;
    s_disasm_addr = addr;
}
extern "C" void io_window_request_show_port(uint16_t addr)
{
    s_io_calls++;
    s_io_addr = addr;
}

/**
 * @brief Stub změny režimu záznamu: zapíše režim přímo (v testu neběží emu vlákno).
 * @param mode       Nový režim (en_EVENTLOG_MODE).
 * @param out_active Výstup: g_eventlog_active po přepočtu; smí být NULL.
 * @return Vždy true.
 */
extern "C" bool dbg_ui_eventlog_set_mode(uint32_t mode, bool *out_active)
{
    g_eventlog_config.mode = (en_EVENTLOG_MODE)mode;
    eventlog_recompute_active(1);
    if (out_active) *out_active = g_eventlog_active != 0;
    return true;
}

/**
 * @brief Stub změny masky kategorií: zapíše masku přímo.
 * @param mask Nová maska.
 * @return Vždy true.
 */
extern "C" bool dbg_ui_eventlog_set_mask(uint64_t mask)
{
    g_eventlog_active_mask = mask;
    g_eventlog_config.categories_mask = mask;
    return true;
}

/**
 * @brief Stub importu: zavolá import jádra přímo.
 * @param path            Cesta souboru.
 * @param out_rc          Výstup: návratový kód importu; smí být NULL.
 * @param out_count_after Výstup: počet událostí po importu; smí být NULL.
 * @return true = import uspěl.
 */
extern "C" bool dbg_ui_eventlog_import_file(const char *path, int *out_rc, uint32_t *out_count_after)
{
    s_import_calls++;
    const int rc = eventlog_import_from_file(path);
    if (out_rc) *out_rc = rc;
    if (out_count_after) *out_count_after = (uint32_t)eventlog_get_count();
    return rc == 0;
}

/**
 * @brief Stub nastavení triggeru: zavolá jádro přímo (v testu neběží emu vlákno).
 * @param kind   Druh triggeru.
 * @param filter Nový filtr (vlastnictví přebírá jádro), NULL = vypnout.
 * @param name   Jméno markeru (AUTOMARK), jinak NULL.
 * @return Výsledek eventlog_trigger_set().
 */
extern "C" bool dbg_ui_eventlog_trigger_set(uint32_t kind, struct st_EVENTLOG_FILTER *filter, const char *name)
{
    if (filter) s_trigger_set_calls++;
    else s_trigger_off_calls++;
    st_EVENTLOG_FILTER *old = NULL;
    const bool ok = eventlog_trigger_set((en_EVENTLOG_TRIGGER_KIND)kind, filter, name, &old);
    if (ok) eventlog_filter_free(old);
    else eventlog_filter_free(filter);
    return ok;
}

extern "C" bool dbg_ui_eventlog_trigger_clear_matches(uint32_t kind)
{
    return eventlog_trigger_clear_matches((en_EVENTLOG_TRIGGER_KIND)kind);
}

/** @brief Stub přípravy souborového dialogu (skutečná je v ui-imgui/filechooser). */
void imgui_filechooser_prepare_config(baseui_fchooser_category_t cat, IGFD::FileDialogConfig &config)
{
    (void)cat;
    (void)config;
}

/* ================================================================
 * Kontext ImGui a vstup
 * ================================================================ */

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @return Vytvořený kontext (je aktuální); ruší ho ev_context_destroy().
 */
static ImGuiContext *ev_context_create(void)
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
 * @brief Zruší kontext z ev_context_create().
 * @param ctx Kontext.
 */
static void ev_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Příznak otevření okna Events, který testy předávají oknu. */
static bool s_open = true;

/** @brief Jeden snímek s oknem Events (pevná poloha a velikost 980 x 560 logických px). */
static void ev_frame(void)
{
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(40.0f, 40.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(ui_px(980.0f), ui_px(560.0f)), ImGuiCond_Always);
    event_viewer_window_render(&s_open);
    ImGui::Render();
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void ev_frames(int n)
{
    for (int i = 0; i < n; i++) ev_frame();
}

/* ================================================================
 * Ring událostí
 * ================================================================ */

/** @brief Počet událostí na snímek ve zkušebních datech. */
#define EV_PER_FRAME 2000u

/** @brief Pořadové číslo příští zkušební události (od začátku testu). */
static uint64_t s_ev_serial = 0;

/**
 * @brief Zapíše do ringu jednu zkušební událost a doplní jí čas (v testu neběží GDG).
 *
 * Událost číslo n leží ve snímku n / EV_PER_FRAME rovnoměrně přes jeho
 * pixelové takty. Kategorie: 5 % cpu_int, 10 % iorq_out, 5 % psg, zbytek
 * gdg_video; PC se střídá mezi 2048 adresami od 0x1000.
 */
static void ev_record_one(void)
{
    const uint64_t n = s_ev_serial++;
    const unsigned r = (unsigned)(n % 20u);
    uint8_t cat = EVENTLOG_CAT_GDG_VIDEO;
    if (r == 0) cat = EVENTLOG_CAT_CPU_INT;
    else if (r == 1 || r == 2) cat = EVENTLOG_CAT_IORQ_OUT;
    else if (r == 3) cat = EVENTLOG_CAT_PSG;
    eventlog_record(cat, (uint8_t)(n & 1u), (uint16_t)(0x1000u + (unsigned)((n * 37u) & 0x7FFu)), (uint32_t)n);
    const size_t cap = g_eventlog.capacity;
    st_EVENTLOG_EVENT *e = &g_eventlog.events[(g_eventlog.head + cap - 1) % cap];
    const uint32_t ticks = (uint32_t)VIDEO_SCREEN_WIDTH * (uint32_t)VIDEO_SCREEN_HEIGHT;
    const uint32_t in_frame = (uint32_t)(n % EV_PER_FRAME);
    e->screens_total = (uint32_t)(n / EV_PER_FRAME);
    e->pxclk_in_screen = in_frame * (ticks / EV_PER_FRAME);
    e->pxclk_total = (uint64_t)e->screens_total * ticks + e->pxclk_in_screen;
}

/**
 * @brief Zapíše do ringu několik zkušebních událostí.
 * @param n Počet událostí.
 */
static void ev_record(size_t n)
{
    for (size_t i = 0; i < n; i++) ev_record_one();
}

/** @brief Kořen konfigurace, do které test registruje sekci okna. */
static st_CFGROOT *s_cfg_root = NULL;
/** @brief Cesta dočasného INI souboru. */
static char *s_ini_path = NULL;

/**
 * @brief Zaregistruje sekci [EVENT_VIEWER_WINDOW] okna nad dočasným INI (výchozí hodnoty jako v aplikaci).
 * @param filter Výraz filtru zapsaný do INI před načtením; NULL nebo prázdný = bez filtru.
 * @param group  Hodnota klíče group_by (0 až 3).
 */
static void ev_register_cfg(const char *filter, int group)
{
    s_ini_path = g_build_filename(g_get_tmp_dir(), "mz_d9b_events_test.ini", NULL);
    g_remove(s_ini_path);
    FILE *f = g_fopen(s_ini_path, "w");
    if (f) {
        fprintf(f, "[EVENT_VIEWER_WINDOW]\n");
        if (filter && *filter) fprintf(f, "filter_expression = %s\n", filter);
        fprintf(f, "group_by = 0x%02x\n", (unsigned)group);
        fclose(f);
    }
    s_cfg_root = cfgroot_new(s_ini_path);
    st_CFGMODULE *m = cfgroot_register_new_module(s_cfg_root, (char *)"EVENT_VIEWER_WINDOW");
    event_viewer_window_register_persistence(m);
    cfgmodule_parse(m);
    cfgmodule_propagate(m);
}

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    memset(&s_gui, 0, sizeof(s_gui));
    s_open = true;
    s_ev_serial = 0;
    s_pause_calls = 0;
    s_pause_toggle_calls = 0;
    ui_window_set_global_shortcuts(ev_global_shortcuts);
    s_disasm_calls = 0;
    s_io_calls = 0;
    s_trigger_set_calls = 0;
    s_trigger_off_calls = 0;
    s_import_calls = 0;
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) ev_context_destroy(ImGui::GetCurrentContext());
    /* spouštěče, které po sobě nechal neúspěšný test */
    (void)dbg_ui_eventlog_trigger_set((uint32_t)EVENTLOG_TRIGGER_PAUSE, NULL, NULL);
    (void)dbg_ui_eventlog_trigger_set((uint32_t)EVENTLOG_TRIGGER_AUTOMARK, NULL, NULL);
}

/* ================================================================
 * Identita události a seznam viditelných řádků (bez ImGui)
 * ================================================================ */

/**
 * @brief Přečte stav ringu do polohy v pořadových číslech okna.
 * @param pos Poloha.
 * @return Návratová hodnota evw_ring_pos_update().
 */
static bool ev_pos_read(st_EVW_RING_POS *pos)
{
    return evw_ring_pos_update(pos, g_eventlog.segment, g_eventlog.next_seq, eventlog_get_count());
}

/** @brief Převod seq <-> index: hranice ringu, vypadlá a budoucí událost. */
static void test_seq_index_conversion(void)
{
    /* ring, který ještě nepřetekl: seq = index */
    TEST_ASSERT_EQUAL_INT64(0, evw_seq_to_index(0, 5, 5));
    TEST_ASSERT_EQUAL_INT64(4, evw_seq_to_index(4, 5, 5));
    TEST_ASSERT_EQUAL_INT64(-1, evw_seq_to_index(5, 5, 5));
    TEST_ASSERT_EQUAL_INT64(-1, evw_seq_to_index(EVW_SEQ_NONE, 5, 5));
    TEST_ASSERT_EQUAL_UINT64(3, evw_index_to_seq(3, 5, 5));
    TEST_ASSERT_EQUAL_UINT64(EVW_SEQ_NONE, evw_index_to_seq(5, 5, 5));
    /* po přetečení: kapacita 5, zapsáno 8 událostí, v ringu jsou seq 3 až 7 */
    TEST_ASSERT_EQUAL_INT64_MESSAGE(0, evw_seq_to_index(3, 8, 5), "the oldest surviving event must map to index 0");
    TEST_ASSERT_EQUAL_INT64(4, evw_seq_to_index(7, 8, 5));
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, evw_seq_to_index(2, 8, 5), "an overwritten event must not map to an index");
    TEST_ASSERT_EQUAL_INT64(-1, evw_seq_to_index(8, 8, 5));
    TEST_ASSERT_EQUAL_UINT64(3, evw_index_to_seq(0, 8, 5));
    TEST_ASSERT_EQUAL_UINT64(7, evw_index_to_seq(4, 8, 5));
    /* prázdný ring */
    TEST_ASSERT_EQUAL_INT64(-1, evw_seq_to_index(0, 0, 0));
    TEST_ASSERT_EQUAL_UINT64(EVW_SEQ_NONE, evw_index_to_seq(0, 0, 0));
}

/**
 * @brief Výběr drží identitu události: po přetečení ringu ukazuje seq na tutéž událost, vypadlá událost výběr ruší (V86).
 */
static void test_selection_survives_ring_overflow(void)
{
    eventlog_destroy();
    eventlog_init(EVENTLOG_MIN_CAPACITY);
    const size_t cap = g_eventlog.capacity;
    ev_record(cap - 10);
    st_EVW_RING_POS pos = {};
    TEST_ASSERT_TRUE_MESSAGE(ev_pos_read(&pos), "the first read must report a new segment");
    /* "vybraná" událost: index 100, payload = její pořadí */
    const st_EVENTLOG_EVENT *e = eventlog_get_event(100);
    TEST_ASSERT_NOT_NULL(e);
    const uint32_t payload = e->payload;
    const uint64_t seq = evw_index_to_seq(100, pos.end_seq, pos.count);

    /* ring přeteče o 40 událostí: nejstarších 40 vypadlo, indexy se posunuly */
    ev_record(50);
    TEST_ASSERT_FALSE_MESSAGE(ev_pos_read(&pos), "new events must not invalidate the sequence numbers");
    const int64_t idx = evw_seq_to_index(seq, pos.end_seq, pos.count);
    TEST_ASSERT_EQUAL_INT64_MESSAGE(60, idx, "the selected event moved 40 places towards the start of the ring");
    e = eventlog_get_event((size_t)idx);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(payload, e->payload, "the sequence number must still address the same event");

    /* další přetečení vybranou událost přepíše: výběr zaniká */
    ev_record(100);
    ev_pos_read(&pos);
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, evw_seq_to_index(seq, pos.end_seq, pos.count), "an event that left the ring must not be selected");

    /* vyprázdnění ringu = nový segment: pořadová čísla přestávají platit */
    eventlog_clear();
    TEST_ASSERT_TRUE_MESSAGE(ev_pos_read(&pos), "clearing the ring must invalidate the sequence numbers");
    TEST_ASSERT_EQUAL_UINT64(0, pos.end_seq);
    eventlog_destroy();
}

/** @brief Import nechá čítač ringu na nule: poloha si dopočítá posun a další události identitu neztratí. */
static void test_ring_pos_after_import_like_state(void)
{
    st_EVW_RING_POS pos = {};
    /* stav po importu 300 událostí: čítač 0, počet 300 */
    TEST_ASSERT_TRUE(evw_ring_pos_update(&pos, 7, 0, 300));
    TEST_ASSERT_EQUAL_UINT64(300, pos.end_seq);
    const uint64_t seq_last = evw_index_to_seq(299, pos.end_seq, pos.count);
    /* pět nových událostí v témže segmentu, ring se ještě nezaplnil */
    TEST_ASSERT_FALSE(evw_ring_pos_update(&pos, 7, 5, 305));
    TEST_ASSERT_EQUAL_UINT64(305, pos.end_seq);
    TEST_ASSERT_EQUAL_INT64(299, evw_seq_to_index(seq_last, pos.end_seq, pos.count));
    /* ring kapacity 310 přeteče: čítač 20, počet 310, vypadlo 10 nejstarších */
    TEST_ASSERT_FALSE(evw_ring_pos_update(&pos, 7, 20, 310));
    TEST_ASSERT_EQUAL_INT64(289, evw_seq_to_index(seq_last, pos.end_seq, pos.count));
    /* jiný segment */
    TEST_ASSERT_TRUE(evw_ring_pos_update(&pos, 8, 0, 0));
}

/** @brief Seznam pořadových čísel: odebírání zepředu, hledání, zhutnění. */
static void test_seq_list(void)
{
    st_EVW_SEQ_LIST l;
    for (uint64_t s = 10; s < 30; s += 2) l.push(s);
    TEST_ASSERT_EQUAL_UINT(10, l.size());
    TEST_ASSERT_EQUAL_INT64(0, l.find(10));
    TEST_ASSERT_EQUAL_INT64(9, l.find(28));
    TEST_ASSERT_EQUAL_INT64(-1, l.find(11));
    TEST_ASSERT_EQUAL_UINT(1, l.lower_bound(11));
    TEST_ASSERT_EQUAL_UINT(10, l.lower_bound(29));
    /* vypadnou seq menší než 15: 10, 12, 14 */
    TEST_ASSERT_EQUAL_UINT_MESSAGE(3, l.trim(15), "trim must drop the events that left the ring");
    TEST_ASSERT_EQUAL_UINT(7, l.size());
    TEST_ASSERT_EQUAL_UINT64(16, l.at(0));
    TEST_ASSERT_EQUAL_INT64(-1, l.find(14));
    TEST_ASSERT_EQUAL_INT64(0, l.find(16));
    /* odebrání většiny: seznam se zhutní a dál platí */
    TEST_ASSERT_EQUAL_UINT(6, l.trim(28));
    TEST_ASSERT_EQUAL_UINT(1, l.size());
    TEST_ASSERT_EQUAL_UINT64(28, l.at(0));
    l.push(40);
    TEST_ASSERT_EQUAL_INT64(1, l.find(40));
    TEST_ASSERT_EQUAL_UINT(2, l.trim(1000));
    TEST_ASSERT_EQUAL_UINT(0, l.size());
}

/* ================================================================
 * Okno: vstup myší a klávesnicí
 * ================================================================ */

/**
 * @brief Klikne levým tlačítkem do středu obdélníku značky ui_test_mark() (čtyři snímky).
 * @param mark Jméno značky.
 */
static void ev_click_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    ev_frame();
    io.AddMouseButtonEvent(0, true);
    ev_frame();
    io.AddMouseButtonEvent(0, false);
    ev_frame();
    ev_frame();
}

/**
 * @brief Dvakrát rychle klikne do středu obdélníku značky (dvojklik).
 * @param mark Jméno značky.
 */
static void ev_double_click_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    ev_frame();
    for (int i = 0; i < 2; i++) {
        io.AddMouseButtonEvent(0, true);
        ev_frame();
        io.AddMouseButtonEvent(0, false);
        ev_frame();
    }
    ev_frame();
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void ev_key(ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    ev_frame();
    io.AddKeyEvent(key, false);
    ev_frame();
}

/** @brief Odsune ukazatel myši mimo okna. */
static void ev_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    ev_frame();
}

/**
 * @brief Napíše text do právě rozepsaného pole.
 * @param text Text (UTF-8).
 */
static void ev_type(const char *text)
{
    ImGui::GetIO().AddInputCharactersUTF8(text);
    ev_frames(2);
}

/**
 * @brief Najde rolovací oblast tabulky Log (potomek okna Events s největším svislým rozsahem posunu).
 * @return Okno ImGui, nebo NULL.
 */
static ImGuiWindow *ev_scroll_child(void)
{
    ImGuiWindow *root = ImGui::FindWindowByName("###event_viewer_window");
    if (!root) return NULL;
    ImGuiWindow *best = NULL;
    for (ImGuiWindow *w : GImGui->Windows) {
        if (w == root || w->RootWindow != root || !w->WasActive) continue;
        if (!best || w->ScrollMax.y > best->ScrollMax.y) best = w;
    }
    return best;
}

/**
 * @brief Počet zkušebních událostí dané kategorie mezi posledními @p count zapsanými.
 * @param count Kolik posledních událostí (nejvýš tolik je v ringu).
 * @param cat   Kategorie.
 * @return Počet.
 */
static size_t ev_count_cat(size_t count, uint8_t cat)
{
    size_t n = 0;
    for (size_t i = 0; i < count; i++) {
        const st_EVENTLOG_EVENT *e = eventlog_get_event(eventlog_get_count() - 1 - i);
        if (e && e->category == cat) n++;
    }
    return n;
}

/**
 * @brief Připraví ring kapacity EVENTLOG_MIN_CAPACITY s @p events událostmi, okno ve výchozím stavu a kontext ImGui.
 * @param events Počet zkušebních událostí.
 * @return Kontext ImGui; ruší ho ev_window_end().
 */
static ImGuiContext *ev_window_begin(size_t events)
{
    eventlog_destroy();
    eventlog_init(EVENTLOG_MIN_CAPACITY);
    g_eventlog_config.mode = EVENTLOG_MODE_OFF;
    g_eventlog_active_mask = UINT64_C(0xFFFFFFFFFFFFFFFF);
    g_eventlog_config.categories_mask = g_eventlog_active_mask;
    ev_record(events);
    event_viewer_window_test_reset();
    ImGuiContext *ctx = ev_context_create();
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    ev_frames(4);
    return ctx;
}

/**
 * @brief Uklidí po ev_window_begin(): vypne spouštěče, zruší kontext a ring.
 * @param ctx Kontext z ev_window_begin().
 */
static void ev_window_end(ImGuiContext *ctx)
{
    (void)dbg_ui_eventlog_trigger_set((uint32_t)EVENTLOG_TRIGGER_PAUSE, NULL, NULL);
    (void)dbg_ui_eventlog_trigger_set((uint32_t)EVENTLOG_TRIGGER_AUTOMARK, NULL, NULL);
    s_open = false;
    ev_frame();
    s_open = true;
    ev_context_destroy(ctx);
    eventlog_destroy();
}

/* ================================================================
 * Okno: testy
 * ================================================================ */

/**
 * @brief Znovuotevření okna zapne Follow a zruší výběr (V85).
 */
static void test_reopen_resets_follow_and_selection(void)
{
    ImGuiContext *ctx = ev_window_begin(500);
    TEST_ASSERT_EQUAL_UINT(500, event_viewer_window_test_shown());
    TEST_ASSERT_TRUE_MESSAGE(event_viewer_window_test_follow(), "Follow is on by default");

    /* výběr řádku vypne Follow, aby vybraný řádek neodjel */
    ev_click_mark("evw.row0");
    ev_mouse_away();
    TEST_ASSERT_TRUE_MESSAGE(event_viewer_window_test_selected_payload() >= 0, "a click must select the row");
    TEST_ASSERT_FALSE_MESSAGE(event_viewer_window_test_follow(), "selecting a row must switch Follow off");

    /* zavřít a znovu otevřít */
    s_open = false;
    ev_frames(2);
    s_open = true;
    ev_frames(3);
    TEST_ASSERT_TRUE_MESSAGE(event_viewer_window_test_follow(), "reopening the window must switch Follow on");
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, event_viewer_window_test_selected_payload(), "reopening the window must clear the selection");
    ev_window_end(ctx);
}

/**
 * @brief Filtr psaný do pole zúží řádky; položka nabídky Presets filtr přepíše; nové události se do seznamu doplňují.
 */
static void test_filter_and_presets(void)
{
    ImGuiContext *ctx = ev_window_begin(1000);
    TEST_ASSERT_EQUAL_UINT(1000, event_viewer_window_test_shown());

    ev_click_mark("evw.filter");
    ev_type("cat:psg");
    ev_frames(2);
    TEST_ASSERT_EQUAL_STRING("cat:psg", event_viewer_window_test_filter());
    const size_t psg = ev_count_cat(1000, EVENTLOG_CAT_PSG);
    TEST_ASSERT_TRUE(psg > 0 && psg < 1000);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(psg, event_viewer_window_test_shown(), "the filter must keep only the psg events");

    /* přírůstek ringu: seznam se doplní o nové shody */
    ev_record(200);
    ev_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(ev_count_cat(1200, EVENTLOG_CAT_PSG), event_viewer_window_test_shown(),
                                   "new events must be added to the filtered list");

    /* Presets > první rychlý filtr (Only IRQ) */
    ev_click_mark("evw.presets");
    ev_click_mark("evw.preset_q0");
    ev_mouse_away();
    ev_frames(2);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("cat:cpu_int,cpu_pin_edge,irq_ack_im2", event_viewer_window_test_filter(),
                                     "the quick filter must replace the filter text");
    TEST_ASSERT_EQUAL_UINT(ev_count_cat(1200, EVENTLOG_CAT_CPU_INT), event_viewer_window_test_shown());

    /* maska kategorií řádky skryje také (přepočet seznamu) */
    g_eventlog_active_mask &= ~(UINT64_C(1) << EVENTLOG_CAT_CPU_INT);
    ev_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, event_viewer_window_test_shown(), "a masked category must not be listed");
    ev_window_end(ctx);
}

/**
 * @brief Follow drží konec, odrolování kolečkem ho vypne, stisk ho zapne a skočí na konec.
 */
static void test_follow(void)
{
    ImGuiContext *ctx = ev_window_begin(2000);
    ImGuiIO &io = ImGui::GetIO();
    ImGuiWindow *inner = ev_scroll_child();
    TEST_ASSERT_NOT_NULL(inner);
    TEST_ASSERT_TRUE_MESSAGE(inner->ScrollMax.y > 100.0f, "the table must be scrollable");
    TEST_ASSERT_FLOAT_WITHIN(0.5f, inner->ScrollMax.y, inner->Scroll.y);

    ev_record(50);
    ev_frames(4);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "new events must keep the table at the end");

    const ImVec2 c = inner->InnerRect.GetCenter();
    io.AddMousePosEvent(c.x, c.y);
    ev_frames(2);
    io.AddMouseWheelEvent(0.0f, 3.0f);
    ev_frames(3);
    TEST_ASSERT_FALSE_MESSAGE(event_viewer_window_test_follow(), "scrolling up must switch Follow off");
    const float held_y = inner->Scroll.y;
    ev_record(50);
    ev_frames(4);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, held_y, inner->Scroll.y);

    ev_click_mark("evw.follow");
    TEST_ASSERT_TRUE_MESSAGE(event_viewer_window_test_follow(), "a click must switch Follow on");
    ev_mouse_away();
    ev_frames(3);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "switching Follow on must jump to the end");
    ev_window_end(ctx);
}

/**
 * @brief Hvězda v řádku založí záložku události; skok na další záložku ji vybere a vypne Follow; dotaz smaže záložky.
 */
static void test_bookmark_star_and_jump(void)
{
    ImGuiContext *ctx = ev_window_begin(2000);
    TEST_ASSERT_EQUAL_UINT(0, event_viewer_window_test_bookmarks());

    ev_click_mark("evw.star0");
    ev_mouse_away();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, event_viewer_window_test_bookmarks(), "a click on the star must bookmark the event");
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, event_viewer_window_test_selected_payload(), "the star must not select the row");

    /* skok na další záložku (bez výběru hledá od začátku) */
    ev_click_mark("evw.bm_next");
    ev_mouse_away();
    ev_frames(3);
    const long long sel = event_viewer_window_test_selected_payload();
    TEST_ASSERT_TRUE_MESSAGE(sel >= 0, "the jump must select the bookmarked event");
    TEST_ASSERT_FALSE_MESSAGE(event_viewer_window_test_follow(), "the jump must switch Follow off");
    TEST_ASSERT_EQUAL_INT(0, event_viewer_window_test_tab());
    /* vybraná událost je vidět: první vykreslený řádek leží nejvýš o výšku okna před ní */
    ImGuiWindow *inner = ev_scroll_child();
    TEST_ASSERT_NOT_NULL(inner);
    TEST_ASSERT_TRUE_MESSAGE(inner->Scroll.y < inner->ScrollMax.y, "the table must scroll to the bookmark");

    /* druhá hvězda: tabulka stojí na první záložce uprostřed, nahoře je teď starší událost */
    ev_click_mark("evw.star0");
    ev_mouse_away();
    TEST_ASSERT_EQUAL_UINT(2, event_viewer_window_test_bookmarks());
    ev_click_mark("evw.bm_next");
    ev_mouse_away();
    TEST_ASSERT_EQUAL_INT64_MESSAGE(sel, event_viewer_window_test_selected_payload(), "there is no newer bookmark: the selection stays");
    ev_click_mark("evw.bm_prev");
    ev_mouse_away();
    ev_frames(2);
    const long long sel2 = event_viewer_window_test_selected_payload();
    TEST_ASSERT_TRUE_MESSAGE(sel2 >= 0 && sel2 < sel, "the previous bookmark must be an older event");
    ev_click_mark("evw.bm_next");
    ev_mouse_away();
    TEST_ASSERT_EQUAL_INT64_MESSAGE(sel, event_viewer_window_test_selected_payload(), "the next bookmark must be the first one again");

    /* View > Clear All Bookmarks...: dotaz, Esc nic nesmaže, Enter smaže */
    ev_click_mark("evw.menu_view");
    ev_click_mark("evw.bm_clear");
    ev_mouse_away();
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "clearing the bookmarks must ask first");
    TEST_ASSERT_EQUAL_UINT(2, event_viewer_window_test_bookmarks());
    ev_key(ImGuiKey_Escape);
    ev_frame();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(2, event_viewer_window_test_bookmarks(), "Esc must keep the bookmarks");
    ev_click_mark("evw.menu_view");
    ev_click_mark("evw.bm_clear");
    ev_mouse_away();
    ev_frames(2);
    ev_frames(3);
    ev_click_mark("ui.modal_ok");
    ev_frame();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, event_viewer_window_test_bookmarks(), "the red button must remove the bookmarks");
    ev_window_end(ctx);
}

/**
 * @brief Dvojklik na řádek pozastaví emulaci, ukáže PC události v disassembleru a vypne Follow.
 */
static void test_double_click_pauses(void)
{
    ImGuiContext *ctx = ev_window_begin(500);
    ev_double_click_mark("evw.row0");
    ev_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_pause_calls, "a double click must pause the emulation once");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_disasm_calls, "a double click must show the PC in the disassembler");
    const long long payload = event_viewer_window_test_selected_payload();
    TEST_ASSERT_TRUE(payload >= 0);
    /* PC zkušební události plyne z jejího pořadí (payload) */
    TEST_ASSERT_EQUAL_HEX16(0x1000u + (unsigned)(((uint64_t)payload * 37u) & 0x7FFu), s_disasm_addr);
    TEST_ASSERT_FALSE_MESSAGE(event_viewer_window_test_follow(), "a double click must switch Follow off");
    ev_window_end(ctx);
}

/**
 * @brief Alt+P v okně Events přepne pauzu právě jednou (11a).
 *
 * Okno má vlastní Alt+P; globální zkratky v rámu okna (ui_window_end())
 * ho nesmí vykonat podruhé, jinak by se pauza přepnula dvakrát a nic by se
 * nestalo.
 */
static void test_alt_p_toggles_pause_once(void)
{
    ImGuiContext *ctx = ev_window_begin(100);
    ImGuiIO &io = ImGui::GetIO();
    /* fokus oknu klikem do titulku (okno leží na 40, 40) */
    io.AddMousePosEvent(300.0f, 50.0f);
    ev_frame();
    io.AddMouseButtonEvent(0, true);
    ev_frame();
    io.AddMouseButtonEvent(0, false);
    ev_frame();
    ev_mouse_away();
    io.AddKeyEvent(ImGuiMod_Alt, true);
    io.AddKeyEvent(ImGuiKey_P, true);
    ev_frame();
    io.AddKeyEvent(ImGuiKey_P, false);
    io.AddKeyEvent(ImGuiMod_Alt, false);
    ev_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_pause_toggle_calls, "Alt+P in the Events window toggles the pause exactly once");
    ev_window_end(ctx);
}

/**
 * @brief View > Group By > Category seskupí řádky podle kategorie a vypne Follow; skupiny sledují přírůstek ringu.
 */
static void test_group_by_category(void)
{
    ImGuiContext *ctx = ev_window_begin(1000);
    ev_click_mark("evw.menu_view");
    ev_click_mark("evw.view_group");
    ev_click_mark("evw.group_cat");
    ev_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, event_viewer_window_test_group_by(), "the menu item must switch grouping to Category");
    TEST_ASSERT_FALSE_MESSAGE(event_viewer_window_test_follow(), "grouping must switch Follow off");
    ev_key(ImGuiKey_Escape);
    ev_frames(3);
    /* zkušební data mají čtyři kategorie */
    TEST_ASSERT_EQUAL_UINT_MESSAGE(4, event_viewer_window_test_group_count(), "one group per category");

    /* filtr na jednu kategorii nechá jedinou skupinu */
    ev_click_mark("evw.filter");
    ev_type("cat:psg");
    ev_frames(3);
    TEST_ASSERT_EQUAL_UINT(1, event_viewer_window_test_group_count());
    ev_window_end(ctx);
}

/**
 * @brief Záložka Triggers: zapnutí Pause on match s výrazem nastaví spouštěč v jádře a označí záložku.
 */
static void test_pause_on_match(void)
{
    ImGuiContext *ctx = ev_window_begin(100);
    ui_tabs_request_select("evw_tabs", 2);
    ev_frames(3);
    TEST_ASSERT_EQUAL_INT(2, event_viewer_window_test_tab());
    TEST_ASSERT_EQUAL_INT(UI_TAB_MARK_NONE, ui_widgets_test_tab_mark(2));

    /* zapnutí bez výrazu spouštěč nenastaví */
    ev_click_mark("evw.pause_enable");
    ev_mouse_away();
    st_EVENTLOG_TRIGGER_STATUS st;
    eventlog_trigger_get_status(EVENTLOG_TRIGGER_PAUSE, &st);
    TEST_ASSERT_FALSE_MESSAGE(st.armed, "an empty expression must not arm the trigger");

    ev_click_mark("evw.pause_expr");
    ev_type("cat:psg");
    ev_frames(2);
    eventlog_trigger_get_status(EVENTLOG_TRIGGER_PAUSE, &st);
    TEST_ASSERT_TRUE_MESSAGE(st.armed, "Pause on match with an expression must arm the trigger");
    TEST_ASSERT_TRUE(s_trigger_set_calls > 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(UI_TAB_MARK_ACCENT, ui_widgets_test_tab_mark(2), "an armed trigger must mark the Triggers tab");

    /* vypnutí zaškrtávátkem spouštěč zruší */
    ev_click_mark("evw.pause_enable");
    ev_mouse_away();
    eventlog_trigger_get_status(EVENTLOG_TRIGGER_PAUSE, &st);
    TEST_ASSERT_FALSE_MESSAGE(st.armed, "switching the checkbox off must disarm the trigger");
    ev_window_end(ctx);
}

/**
 * @brief Dotazy a prázdné stavy: File > Clear... se ptá a Esc nic nesmaže; "Recording is off" má tlačítko, které zapne záznam.
 */
static void test_confirm_clear_and_empty_state(void)
{
    ImGuiContext *ctx = ev_window_begin(300);
    ev_click_mark("evw.menu_file");
    ev_click_mark("evw.file_clear");
    ev_mouse_away();
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Clear must ask before it empties the ring");
    TEST_ASSERT_EQUAL_UINT(300, eventlog_get_count());
    ev_key(ImGuiKey_Escape);
    ev_frame();
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    TEST_ASSERT_EQUAL_UINT_MESSAGE(300, eventlog_get_count(), "Esc must keep the events");

    /* prázdný ring a vypnutý záznam: tlačítko prázdného stavu přepne režim */
    eventlog_clear();
    ev_frames(3);
    TEST_ASSERT_EQUAL_UINT(0, event_viewer_window_test_shown());
    TEST_ASSERT_EQUAL_INT(EVENTLOG_MODE_OFF, g_eventlog_config.mode);
    ev_click_mark("evw.empty_action");
    ev_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(EVENTLOG_MODE_WHEN_WINDOW_OPEN, g_eventlog_config.mode,
                                  "the empty state button must switch the mode to While window is open");

    /* filtr bez shody: tlačítko prázdného stavu filtr smaže */
    ev_record(100);
    ev_frames(2);
    ev_click_mark("evw.filter");
    ev_type("cat:fdc");
    ev_frames(2);
    TEST_ASSERT_EQUAL_UINT(0, event_viewer_window_test_shown());
    ev_click_mark("evw.empty_action");
    ev_mouse_away();
    ev_frames(2);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", event_viewer_window_test_filter(), "Clear Filter must empty the filter");
    TEST_ASSERT_EQUAL_UINT(100, event_viewer_window_test_shown());
    g_eventlog_config.mode = EVENTLOG_MODE_OFF;
    eventlog_recompute_active(1);
    ev_window_end(ctx);
}

/** @brief Stav simulovaného emu vlákna, které obsluhuje frontu dbgapi (test_clear_removes_bookmarks()). */
typedef struct {
    gint stop;  /**< 1 = ukončit smyčku (atomicky). */
    gint clear; /**< Počet vyzvednutých DBGAPI_CMD_EVENTLOG_CLEAR. */
} st_EV_FAKE_EMU;

/**
 * @brief Tělo simulovaného emu vlákna: vyzvedne příkaz z fronty, vykoná ho jádrem (dbgapi_emu_dispatch()) a dokončí.
 * @param user_data st_EV_FAKE_EMU*
 * @return NULL
 */
static gpointer ev_fake_emu_thread(gpointer user_data)
{
    st_EV_FAKE_EMU *fe = (st_EV_FAKE_EMU *)user_data;
    while (!g_atomic_int_get(&fe->stop)) {
        st_DBGAPI_CMDRQ *rq = dbgapi_emu_dequeue(&g_dbgapi_cmdrq_queue);
        if (!rq) {
            (void)dbgapi_emu_wait_for_cmd(&g_dbgapi_cmdrq_queue, 5);
            continue;
        }
        if ((rq->cmd & DBGAPI_CMD_MASK) == DBGAPI_CMD_EVENTLOG_CLEAR) g_atomic_int_inc(&fe->clear);
        dbgapi_emu_dispatch(rq);
        dbgapi_emu_complete(rq);
    }
    return NULL;
}

/**
 * @brief File > Clear... smaže i záložky událostí: počet u hvězdy je po vyprázdnění ringu 0.
 *
 * Záložky drží okno (klíč snímek a pozice v něm), ne jádro. Dřív je
 * vyprázdnění ringu nechalo a hvězda ukazovala počet záložek událostí,
 * které už v ringu nejsou. Ring vyprázdní jádro přes frontu dbgapi; test
 * proto pouští simulované emu vlákno.
 */
static void test_clear_removes_bookmarks(void)
{
    dbgapi_init(&g_dbgapi_cmdrq_queue);
    ImGuiContext *ctx = ev_window_begin(300);
    ev_click_mark("evw.star0");
    ev_mouse_away();
    TEST_ASSERT_EQUAL_UINT(1, event_viewer_window_test_bookmarks());

    st_EV_FAKE_EMU fe;
    memset(&fe, 0, sizeof(fe));
    GThread *t = g_thread_new("fake-emu", ev_fake_emu_thread, &fe);
    ev_click_mark("evw.menu_file");
    ev_click_mark("evw.file_clear");
    ev_mouse_away();
    ev_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Clear must ask first");
    ev_frames(3);
    ev_click_mark("ui.modal_ok");
    ev_frames(2);
    g_atomic_int_set(&fe.stop, 1);
    g_thread_join(t);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_atomic_int_get(&fe.clear), "the red button must send the clear command");
    TEST_ASSERT_EQUAL_UINT(0, eventlog_get_count());
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, event_viewer_window_test_bookmarks(), "clearing the ring must remove the bookmarks of its events");
    ev_window_end(ctx);
    dbgapi_destroy(&g_dbgapi_cmdrq_queue);
}

/**
 * @brief Výběr v okně drží událost: po přetečení ringu ukazuje na tutéž, po jejím vypadnutí se zruší (V86).
 */
static void test_window_selection_keeps_event(void)
{
    ImGuiContext *ctx = ev_window_begin(EVENTLOG_MIN_CAPACITY - 20);
    ev_click_mark("evw.row0");
    ev_mouse_away();
    const long long payload = event_viewer_window_test_selected_payload();
    TEST_ASSERT_TRUE(payload >= 0);

    /* ring přeteče o 80 událostí: indexy se posunou, výběr ne */
    ev_record(100);
    ev_frames(3);
    TEST_ASSERT_EQUAL_INT64_MESSAGE(payload, event_viewer_window_test_selected_payload(),
                                    "the selection must stay on the same event after the ring wraps");

    /* vybraná událost z ringu vypadne */
    ev_record(EVENTLOG_MIN_CAPACITY);
    ev_frames(3);
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, event_viewer_window_test_selected_payload(),
                                    "the selection must be cleared when the event leaves the ring");
    TEST_ASSERT_EQUAL_UINT(EVENTLOG_MIN_CAPACITY, event_viewer_window_test_shown());
    ev_window_end(ctx);
}

/**
 * @brief Pravý klik na řádek otevře kontextovou nabídku a vybere řádek; nabídka vydrží, i když událost odroluje (V97).
 */
static void test_row_context_menu(void)
{
    ImGuiContext *ctx = ev_window_begin(2000);
    ImGuiIO &io = ImGui::GetIO();
    const ImVec4 r = ui_test_rect("evw.row0");
    TEST_ASSERT_TRUE(r.z > r.x && r.w > r.y);
    /* pravý klik u levého okraje řádku (sloupec Pxclk), ne nad textem sloupce Detail */
    io.AddMousePosEvent(r.x + 20.0f, (r.y + r.w) * 0.5f);
    ev_frame();
    io.AddMouseButtonEvent(1, true);
    ev_frame();
    io.AddMouseButtonEvent(1, false);
    ev_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "a right click anywhere on the row must open the menu");
    TEST_ASSERT_TRUE_MESSAGE(event_viewer_window_test_selected_payload() >= 0, "a right click must select the row");
    TEST_ASSERT_FALSE_MESSAGE(event_viewer_window_test_follow(), "selecting a row with the right button must switch Follow off");
    ev_mouse_away();

    /* nové události přibývají pod vybraným řádkem (Follow je vypnutý), nabídka zůstává */
    ev_record(500);
    ev_frames(3);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "the menu must stay open when its row scrolls away");
    /* událost z ringu vypadne: nabídka nesmí číst mimo ring */
    ev_record(EVENTLOG_MIN_CAPACITY);
    ev_frames(3);
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    /* klik mimo nabídku ji zavře */
    ev_click_mark("evw.filter");
    ev_mouse_away();
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    ev_window_end(ctx);
}

/**
 * @brief Export a import přes nabídku File: zprávy ve stavovém řádku, dotaz před nahrazením, import při zapnutém Follow.
 *
 * Soubor exportu vzniká pod výchozím jménem v pracovním adresáři testu a test ho po sobě smaže.
 */
static void test_export_import(void)
{
    ImGuiContext *ctx = ev_window_begin(700);
    g_remove("eventlog_dump.evlog");

    /* File > Export... > Enter (Save) */
    ev_click_mark("evw.menu_file");
    ev_click_mark("evw.file_export");
    ev_mouse_away();
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Export... must open the dialog");
    ev_frames(2);
    ev_key(ImGuiKey_Enter);
    ev_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Enter must save and close the dialog");
    TEST_ASSERT_TRUE_MESSAGE(strstr(event_viewer_window_test_status(), "Exported 700 events") != NULL, event_viewer_window_test_status());
    TEST_ASSERT_TRUE(g_file_test("eventlog_dump.evlog", G_FILE_TEST_EXISTS));

    /* mezitím přibudou události; import je má nahradit obsahem souboru */
    ev_record(300);
    ev_frames(2);
    TEST_ASSERT_EQUAL_UINT(1000, event_viewer_window_test_shown());
    ev_click_mark("evw.menu_file");
    ev_click_mark("evw.file_import");
    ev_mouse_away();
    ev_frames(2);
    ev_key(ImGuiKey_Enter); /* Load: platný soubor otevře dotaz */
    ev_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "a valid file must ask before it replaces the ring");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_import_calls, "the import must wait for the confirmation");
    ev_frames(3);
    ev_click_mark("ui.modal_ok"); /* Replace */
    ev_frames(3);
    TEST_ASSERT_EQUAL_INT(1, s_import_calls);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(700, eventlog_get_count(), "the ring must hold the imported events");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(700, event_viewer_window_test_shown(), "the list must be rebuilt after the import");
    TEST_ASSERT_TRUE_MESSAGE(strstr(event_viewer_window_test_status(), "Imported 700 events") != NULL, event_viewer_window_test_status());

    /* po importu (čítač ringu začíná od nuly) běží záznam dál: seznam i Follow drží krok a výběr se neztrácí */
    TEST_ASSERT_TRUE(event_viewer_window_test_follow());
    ev_click_mark("evw.row0");
    ev_mouse_away();
    const long long payload = event_viewer_window_test_selected_payload();
    TEST_ASSERT_TRUE(payload >= 0);
    /* výběr řádku Follow vypnul; znovu zapnout */
    ev_click_mark("evw.follow");
    ev_mouse_away();
    TEST_ASSERT_TRUE(event_viewer_window_test_follow());
    ev_record(500);
    ev_frames(3);
    TEST_ASSERT_EQUAL_UINT(1200, event_viewer_window_test_shown());
    TEST_ASSERT_EQUAL_INT64_MESSAGE(payload, event_viewer_window_test_selected_payload(), "the selection must survive new events after an import");
    ImGuiWindow *inner = ev_scroll_child();
    TEST_ASSERT_NOT_NULL(inner);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "Follow must keep the table at the end after an import");

    /* neplatný soubor: hláška v modálu, modál zůstává, import se nevolá */
    g_remove("eventlog_dump.evlog");
    ev_click_mark("evw.menu_file");
    ev_click_mark("evw.file_import");
    ev_mouse_away();
    ev_frames(2);
    ev_key(ImGuiKey_Enter);
    ev_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "a missing file must keep the dialog open");
    TEST_ASSERT_EQUAL_INT(1, s_import_calls);
    ev_key(ImGuiKey_Escape);
    ev_frames(2);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    ev_window_end(ctx);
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
static int ev_env_int(const char *name, int def)
{
    const gchar *v = g_getenv(name);
    return (v && *v) ? atoi(v) : def;
}

/**
 * @brief Změří čas snímku okna s plným ringem 200000 událostí a přibývajícími událostmi (jen s MZTEST_EVW_PERF).
 *
 * Čas snímku = NewFrame() až Render() jednoho okna Events bez rendereru
 * (rozvržení a seznamy kreslení na procesoru; rasterizace se neměří).
 */
static void test_perf_report(void)
{
    if (!g_getenv("MZTEST_EVW_PERF")) {
        TEST_IGNORE_MESSAGE("set MZTEST_EVW_PERF=1 to measure");
        return;
    }
    const gchar *filter = g_getenv("MZTEST_EVW_PERF_FILTER");
    const int frames = ev_env_int("MZTEST_EVW_PERF_FRAMES", 30);
    const int add = ev_env_int("MZTEST_EVW_PERF_ADD", 2000);
    const int group = ev_env_int("MZTEST_EVW_PERF_GROUP", 0);

    eventlog_destroy();
    eventlog_init(EVENTLOG_MAX_CAPACITY);
    g_eventlog_active_mask = UINT64_C(0xFFFFFFFFFFFFFFFF);
    event_viewer_window_test_reset();
    ev_register_cfg(filter, group);
    ev_record(EVENTLOG_MAX_CAPACITY + 1000u);
    TEST_ASSERT_EQUAL_UINT(EVENTLOG_MAX_CAPACITY, eventlog_get_count());

    ImGuiContext *ctx = ev_context_create();
    /* zahřátí: první snímky měří písma a sloupce */
    for (int i = 0; i < 3; i++) {
        ev_record((size_t)add);
        ev_frame();
    }
    double sum = 0.0, worst = 0.0;
    for (int i = 0; i < frames; i++) {
        ev_record((size_t)add);
        const gint64 t0 = g_get_monotonic_time();
        ev_frame();
        const double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
        sum += ms;
        if (ms > worst) worst = ms;
    }
    printf("EVW_PERF filter='%s' group=%d add=%d frames=%d mean_ms=%.3f max_ms=%.3f\n", filter ? filter : "", group, add, frames,
           sum / (double)frames, worst);

    /* úplný přepočet seznamu viditelných událostí (jako po změně filtru): vynutí ho změna masky kategorií */
    double rebuild_sum = 0.0;
    const int rebuilds = 5;
    for (int i = 0; i < rebuilds; i++) {
        g_eventlog_active_mask ^= (UINT64_C(1) << EVENTLOG_CAT_FDC);
        const gint64 t0 = g_get_monotonic_time();
        ev_frame();
        rebuild_sum += (double)(g_get_monotonic_time() - t0) / 1000.0;
    }
    printf("EVW_PERF_REBUILD filter='%s' group=%d mean_ms=%.3f\n", filter ? filter : "", group, rebuild_sum / (double)rebuilds);
    fflush(stdout);
    ev_context_destroy(ctx);
    cfgroot_destroy(s_cfg_root);
    s_cfg_root = NULL;
    g_remove(s_ini_path);
    g_free(s_ini_path);
    s_ini_path = NULL;
    eventlog_destroy();
}

/**
 * @brief Snímek s oknem Events nad příznakem g_gui->showEventViewerWindow (jako main_window.cpp).
 */
static void ev_frame_gui(void)
{
    ImGui::NewFrame();
    event_viewer_window_render(&g_gui->showEventViewerWindow);
    ImGui::Render();
}

/**
 * @brief window_open = 1 z INI načtené až po vzniku g_gui (debugger_init() po iface_init()) okno otevře (S45b).
 *
 * Pořadí jako při startu aplikace: event_viewer_window_apply_persisted()
 * v iface_init() čte ještě výchozí 0, INI načte až debugger_init() na
 * vlákně emulátoru, okno kreslí main_window.cpp až po inicializaci
 * debuggeru. Hodnota se uplatní jednou: zavřené okno už znovu neotevře.
 */
static void test_window_open_from_ini_after_init(void)
{
    eventlog_destroy();
    eventlog_init(EVENTLOG_MIN_CAPACITY);
    g_eventlog_config.mode = EVENTLOG_MODE_OFF;
    event_viewer_window_test_reset();
    s_gui.showEventViewerWindow = false;

    /* iface_init(): INI ještě nenačtené */
    event_viewer_window_apply_persisted();
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showEventViewerWindow, "before the INI is read the window stays closed");

    /* debugger_init(): načtení INI s window_open = 1 */
    s_ini_path = g_build_filename(g_get_tmp_dir(), "mz_d9b_events_open_test.ini", NULL);
    g_remove(s_ini_path);
    FILE *f = g_fopen(s_ini_path, "w");
    TEST_ASSERT_NOT_NULL(f);
    fprintf(f, "[EVENT_VIEWER_WINDOW]\nwindow_open = 1\n");
    fclose(f);
    s_cfg_root = cfgroot_new(s_ini_path);
    st_CFGMODULE *m = cfgroot_register_new_module(s_cfg_root, (char *)"EVENT_VIEWER_WINDOW");
    event_viewer_window_register_persistence(m);
    cfgmodule_parse(m);
    cfgmodule_propagate(m);

    /* první snímky po inicializaci debuggeru */
    ImGuiContext *ctx = ev_context_create();
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    ev_frame_gui();
    ev_frame_gui();
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showEventViewerWindow, "window_open = 1 read after iface_init() must open the window");
    ImGuiWindow *w = ImGui::FindWindowByName("Events###event_viewer_window");
    TEST_ASSERT_NOT_NULL_MESSAGE(w, "the Events window must be drawn");
    TEST_ASSERT_TRUE(w->Active || w->WasActive);

    /* zavření (nabídka): hodnota z INI se už znovu neuplatní */
    s_gui.showEventViewerWindow = false;
    ev_frame_gui();
    ev_frame_gui();
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showEventViewerWindow, "the INI value applies once, a closed window stays closed");

    ev_context_destroy(ctx);
    cfgroot_destroy(s_cfg_root);
    s_cfg_root = NULL;
    g_remove(s_ini_path);
    g_free(s_ini_path);
    s_ini_path = NULL;
    event_viewer_window_test_reset();
    eventlog_destroy();
}

/** @brief Vstupní bod testů. */
int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_seq_index_conversion);
    RUN_TEST(test_selection_survives_ring_overflow);
    RUN_TEST(test_ring_pos_after_import_like_state);
    RUN_TEST(test_seq_list);
    RUN_TEST(test_reopen_resets_follow_and_selection);
    RUN_TEST(test_filter_and_presets);
    RUN_TEST(test_follow);
    RUN_TEST(test_bookmark_star_and_jump);
    RUN_TEST(test_double_click_pauses);
    RUN_TEST(test_alt_p_toggles_pause_once);
    RUN_TEST(test_group_by_category);
    RUN_TEST(test_pause_on_match);
    RUN_TEST(test_confirm_clear_and_empty_state);
    RUN_TEST(test_clear_removes_bookmarks);
    RUN_TEST(test_window_selection_keeps_event);
    RUN_TEST(test_row_context_menu);
    RUN_TEST(test_export_import);
    RUN_TEST(test_window_open_from_ini_after_init);
    RUN_TEST(test_perf_report);
    const int result = UNITY_END();
    mztest_teardown();
    return result;
}
