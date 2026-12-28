/**
 * @file   test_d9a_windows.cpp
 * @brief  Testy oken MCP Activity, RAM Write Log a Memory Search (src/ui-imgui) bez okna systému.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui; polohy tlačítek se berou
 * ze značek ui_test_mark(), které okna kladou za své prvky. Pomocné funkce
 * fronty dbgapi (dbg_ui_ramlog(), dbg_ui_memsearch_sample(), ...) a skoky do
 * jiných oken nahrazují stuby tohoto souboru; jádro hledání v paměti
 * (emulator/debugger/memsearch) je skutečné.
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

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "emulator/debugger/memsearch/memsearch.h"
#include "emulator/debugger/trace/ramlog.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/bookmarks/bm_window.h"
#include "ui-imgui/debugger/breakpoints/bpt_window.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#include "ui-imgui/debugger/memsearch_window/memsearch_window.h"
#include "ui-imgui/debugger/ramlog_window/ramlog_window.h"
#include "ui-imgui/debugger/symbols/sym_window.h"
#include "ui-imgui/debugger/watch/watch_window.h"
#include "ui-imgui/mcp_activity/mcp_activity_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/* ================================================================
 * Stuby skoků do jiných oken
 * ================================================================ */

/** @brief Počet volání stubů skoku z okna MCP Activity. */
static int s_focus_calls = 0;

void bpt_window_focus_id(int bp_id)
{
    (void)bp_id;
    s_focus_calls++;
}
void watch_window_focus_id(int watch_id)
{
    (void)watch_id;
    s_focus_calls++;
}
void sym_window_focus_addr(uint16_t addr)
{
    (void)addr;
    s_focus_calls++;
}
void bm_window_focus_id(uint32_t bm_id)
{
    (void)bm_id;
    s_focus_calls++;
}

/* ================================================================
 * Stuby pomocných funkcí fronty dbgapi
 * ================================================================ */

/** @brief Výsledek, který stub dbg_ui_ramlog() vrací (false = vypršení času příkazu). */
static bool s_rl_ok = true;
/** @brief Stav záznamu zápisů, který stub vrací a operacemi mění. */
static st_RAMLOG_STATUS s_rl_status;
/** @brief Počty volání stubu podle operace (index en_DBGAPI_RAMLOG_OP). */
static int s_rl_ops[8];

/**
 * @brief Stub příkazu DBGAPI_CMD_RAMLOG: vede stav záznamu v s_rl_status a počítá operace.
 * @param p Parametr příkazu; vyplní se out_status a u RECENT nulový počet záznamů.
 * @return s_rl_ok.
 */
extern "C" bool dbg_ui_ramlog(st_DBGAPI_RAMLOG_PARAM *p)
{
    if ((unsigned)p->op < 8u) s_rl_ops[p->op]++;
    if (!s_rl_ok) return false;
    switch (p->op) {
        case DBGAPI_RAMLOG_OP_START:
            s_rl_status.active = true;
            s_rl_status.allocated = true;
            s_rl_status.segment++;
            s_rl_status.first_seq = 0;
            s_rl_status.next_seq = 0;
            s_rl_status.n_ranges = p->cfg.n_ranges;
            s_rl_status.ranges[0] = p->cfg.ranges[0];
            s_rl_status.capacity = p->cfg.capacity;
            break;
        case DBGAPI_RAMLOG_OP_STOP:
            s_rl_status.active = false;
            break;
        case DBGAPI_RAMLOG_OP_CLEAR:
            s_rl_status.segment++;
            s_rl_status.first_seq = 0;
            s_rl_status.next_seq = 0;
            break;
        default:
            break;
    }
    p->out_n_recs = 0;
    p->out_n_cells = 0;
    p->out_status = s_rl_status;
    return true;
}

/** @brief Výsledek, který stub dbg_ui_memsearch_sample() vrací. */
static bool s_ms_ok = true;
/** @brief Číslo snímku příštího vzorku stubu. */
static uint64_t s_ms_frame = 0;

/**
 * @brief Stub vzorku paměti: bajt na offsetu i má hodnotu i & 0xFF, všechny spany připojené.
 * @param spans      Nepoužito.
 * @param span_count Nepoužito.
 * @param sample     st_MEMSEARCH_SAMPLE, který se naplní.
 * @return s_ms_ok.
 */
extern "C" bool dbg_ui_memsearch_sample(const void *spans, uint32_t span_count, void *sample)
{
    (void)spans;
    (void)span_count;
    st_MEMSEARCH_SAMPLE *s = (st_MEMSEARCH_SAMPLE *)sample;
    for (uint32_t i = 0; i < s->size; i++) s->data[i] = (uint8_t)(i & 0xFFu);
    for (unsigned i = 0; i < s->span_count; i++) s->span_connected[i] = 1;
    s->frame = ++s_ms_frame;
    return s_ms_ok;
}

extern "C" bool dbg_ui_bp_create_with_init(st_DBGAPI_BP_UPDATE_PARAM *p, int *out_id)
{
    (void)p;
    if (out_id) *out_id = 1;
    return true;
}
/* Poslední zápis v historii kroku zpět (kontextová nabídka Memory Browseru, E5). */
extern "C" bool dbg_ui_step_back_available(const char **why) { if (why) *why = ""; return false; }
extern "C" bool dbg_ui_last_write(uint16_t addr, bool seek) { (void)addr; (void)seek; return false; }
extern "C" bool dbg_ui_freeze_add(int region_kind, int sub_id, uint32_t offset, uint8_t value)
{
    (void)region_kind;
    (void)sub_id;
    (void)offset;
    (void)value;
    return true;
}
extern "C" bool dbg_ui_freeze_remove(int region_kind, int sub_id, uint32_t offset)
{
    (void)region_kind;
    (void)sub_id;
    (void)offset;
    return true;
}
void membrowser_window_show_at(int region_kind, int sub_id, uint32_t offset)
{
    (void)region_kind;
    (void)sub_id;
    (void)offset;
}

/* ================================================================
 * Kontext ImGui a vstup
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
 * @brief Zruší kontext z dw_context_create().
 * @param ctx Kontext.
 */
static void dw_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Funkce, která v jednom snímku vykreslí zkoušené okno. */
typedef void (*dw_draw_fn)(void);

/** @brief Okno kreslené funkcí dw_frame(). */
static dw_draw_fn s_draw = NULL;

/** @brief Jeden snímek se zkoušeným oknem. */
static void dw_frame(void)
{
    ImGui::NewFrame();
    if (s_draw) s_draw();
    ImGui::EndFrame();
}

/**
 * @brief Několik snímků po sobě.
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

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void dw_key(ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    dw_frame();
    io.AddKeyEvent(key, false);
    dw_frame();
}

/** @brief Odsune ukazatel myši mimo okna. */
static void dw_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    dw_frame();
}

/**
 * @brief Najde rolovací oblast (vnitřní okno tabulky) uvnitř okna se stabilním ID.
 * @param window_id Jméno okna pro ImGui::FindWindowByName(), např. "###mcp_activity_window".
 * @return Potomek okna s největším svislým rozsahem posunu, nebo NULL.
 */
static ImGuiWindow *dw_scroll_child(const char *window_id)
{
    ImGuiWindow *root = ImGui::FindWindowByName(window_id);
    if (!root) return NULL;
    ImGuiWindow *best = NULL;
    for (ImGuiWindow *w : GImGui->Windows) {
        if (w == root || w->RootWindow != root || !w->WasActive) continue;
        if (!best || w->ScrollMax.y > best->ScrollMax.y) best = w;
    }
    return best;
}

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    memset(&s_gui, 0, sizeof(s_gui));
    s_focus_calls = 0;
    s_draw = NULL;
    s_rl_ok = true;
    memset(&s_rl_status, 0, sizeof(s_rl_status));
    memset(s_rl_ops, 0, sizeof(s_rl_ops));
    s_ms_ok = true;
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) dw_context_destroy(ImGui::GetCurrentContext());
    mcp_activity_window_shutdown();
}

/* ================================================================
 * MCP Activity
 * ================================================================ */

/** @brief Vykreslí okno MCP Activity. */
static void dw_draw_mcp(void)
{
    bool open = true;
    mcp_activity_window_render(&open);
}

/**
 * @brief Zapíše do záznamu akcí několik záznamů původu AI.
 * @param n Počet záznamů.
 */
static void dw_mcp_log(int n)
{
    for (int i = 0; i < n; i++)
        mcp_activity_window_log_action(DBGAPI_CMD_ORIGIN_MCP, DBGAPI_CMD_PAUSE, "pause", (uint64_t)g_get_monotonic_time(), 0, 0, false);
}

/**
 * @brief Pause zmrazí jen zobrazení: záznam do ringu běží dál a po uvolnění se ukážou i záznamy z doby pauzy (V71).
 */
static void test_mcp_pause_keeps_recording(void)
{
    ImGuiContext *ctx = dw_context_create();
    mcp_activity_window_init();
    s_draw = dw_draw_mcp;
    dw_mcp_log(3);
    dw_frames(3);
    TEST_ASSERT_EQUAL_UINT(3, mcp_activity_window_entry_count());
    TEST_ASSERT_EQUAL_UINT(3, mcp_activity_window_test_shown_count());

    /* stisk Pause v liště */
    dw_click_mark("mcp_act.pause");
    TEST_ASSERT_TRUE_MESSAGE(mcp_activity_window_is_paused(), "a click on Pause must pause the list");
    dw_mouse_away();

    dw_mcp_log(2);
    dw_frames(3);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(5, mcp_activity_window_entry_count(), "entries logged while paused must be recorded");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(3, mcp_activity_window_test_shown_count(), "the paused list must not change");

    /* ring mezitím přeteče: drží nejnovějších MCP_ACTIVITY_RING_MAX_ENTRIES, zobrazení se nemění */
    dw_mcp_log(MCP_ACTIVITY_RING_MAX_ENTRIES + 10);
    dw_frames(2);
    TEST_ASSERT_EQUAL_UINT(MCP_ACTIVITY_RING_MAX_ENTRIES, mcp_activity_window_entry_count());
    TEST_ASSERT_EQUAL_UINT(3, mcp_activity_window_test_shown_count());

    /* uvolnění: ukáže se, co je v ringu */
    dw_click_mark("mcp_act.pause");
    TEST_ASSERT_FALSE(mcp_activity_window_is_paused());
    dw_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(MCP_ACTIVITY_RING_MAX_ENTRIES, mcp_activity_window_test_shown_count(),
                                   "after resuming the list must show the entries recorded while paused");
    dw_context_destroy(ctx);
}

/**
 * @brief Follow v okně MCP Activity: drží konec, odrolování kolečkem ho vypne, stisk ho zapne a skočí na konec.
 */
static void test_mcp_follow(void)
{
    ImGuiContext *ctx = dw_context_create();
    ImGuiIO &io = ImGui::GetIO();
    mcp_activity_window_init();
    s_draw = dw_draw_mcp;
    dw_mcp_log(200);
    dw_frames(5);
    ImGuiWindow *inner = dw_scroll_child("###mcp_activity_window");
    TEST_ASSERT_NOT_NULL(inner);
    TEST_ASSERT_TRUE_MESSAGE(inner->ScrollMax.y > 100.0f, "the list must be scrollable");
    TEST_ASSERT_TRUE(mcp_activity_window_test_follow());
    TEST_ASSERT_FLOAT_WITHIN(0.5f, inner->ScrollMax.y, inner->Scroll.y);

    dw_mcp_log(20);
    dw_frames(4);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "new entries must keep the list at the end");

    const ImVec2 c = inner->InnerRect.GetCenter();
    io.AddMousePosEvent(c.x, c.y);
    dw_frames(2);
    io.AddMouseWheelEvent(0.0f, 3.0f);
    dw_frames(3);
    TEST_ASSERT_FALSE_MESSAGE(mcp_activity_window_test_follow(), "scrolling up must switch Follow off");
    const float held_y = inner->Scroll.y;
    dw_mcp_log(20);
    dw_frames(4);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, held_y, inner->Scroll.y);

    dw_click_mark("mcp_act.follow");
    TEST_ASSERT_TRUE_MESSAGE(mcp_activity_window_test_follow(), "a click must switch Follow on");
    dw_mouse_away();
    dw_frames(3);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "switching Follow on must jump to the end");
    dw_context_destroy(ctx);
}

/**
 * @brief Clear se před smazáním zeptá: Esc nic nesmaže, Enter smaže (V115).
 */
static void test_mcp_clear_asks(void)
{
    ImGuiContext *ctx = dw_context_create();
    mcp_activity_window_init();
    s_draw = dw_draw_mcp;
    dw_mcp_log(5);
    dw_frames(3);

    dw_click_mark("mcp_act.clear");
    dw_mouse_away();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(5, mcp_activity_window_entry_count(), "Clear must ask before it removes anything");
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Clear must open the confirmation");
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    TEST_ASSERT_EQUAL_UINT_MESSAGE(5, mcp_activity_window_entry_count(), "Esc must keep the entries");

    dw_click_mark("mcp_act.clear");
    dw_mouse_away();
    dw_frames(2);
    dw_frames(3);
    dw_click_mark("ui.modal_ok");
    dw_frame();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, mcp_activity_window_entry_count(), "the red button must clear the list");
    TEST_ASSERT_EQUAL_UINT(0, mcp_activity_window_test_shown_count());
    dw_context_destroy(ctx);
}

/* ================================================================
 * RAM Write Log
 * ================================================================ */

/** @brief Vykreslí okno RAM Write Log. */
static void dw_draw_ramlog(void)
{
    bool open = true;
    ramlog_window_render(&open);
}

/**
 * @brief Posune čas ImGui o víc, než je interval obnovy okna, a vykreslí dva snímky.
 *
 * Okno si čas příští obnovy drží mezi testy; nový kontext ImGui počítá čas od nuly.
 */
static void dw_ramlog_refresh(void)
{
    ImGuiIO &io = ImGui::GetIO();
    const float dt = io.DeltaTime;
    io.DeltaTime = 1000.0f;
    dw_frame();
    io.DeltaTime = 1.0f;
    dw_frame();
    io.DeltaTime = dt;
    dw_frame();
}

/**
 * @brief Chyba pravidelné obnovy zmizí po úspěšné obnově (V75).
 */
static void test_ramlog_refresh_error_clears(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_draw = dw_draw_ramlog;
    s_rl_ok = false;
    dw_ramlog_refresh();
    TEST_ASSERT_TRUE_MESSAGE(s_rl_ops[DBGAPI_RAMLOG_OP_RECENT] > 0, "the window must refresh periodically");
    TEST_ASSERT_TRUE_MESSAGE(ramlog_window_test_error()[0] != '\0', "a failed refresh must show an error");

    s_rl_ok = true;
    dw_ramlog_refresh();
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", ramlog_window_test_error(), "a successful refresh must clear the refresh error");
    dw_context_destroy(ctx);
}

/**
 * @brief Start / Stop jedním tlačítkem; Clear a Start nad logem se záznamy se ptají (V78, V115).
 */
static void test_ramlog_start_stop_clear(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_draw = dw_draw_ramlog;
    dw_ramlog_refresh();

    /* prázdný log: Start hned */
    dw_click_mark("ramlog.main");
    dw_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_rl_ops[DBGAPI_RAMLOG_OP_START], "Start on an empty log must start at once");
    TEST_ASSERT_TRUE(s_rl_status.active);
    TEST_ASSERT_EQUAL_STRING("", ramlog_window_test_error());

    /* totéž tlačítko je teď Stop */
    dw_frames(2);
    dw_click_mark("ramlog.main");
    dw_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_rl_ops[DBGAPI_RAMLOG_OP_STOP], "the main button must stop a running recording");
    TEST_ASSERT_EQUAL_INT(1, s_rl_ops[DBGAPI_RAMLOG_OP_START]);
    TEST_ASSERT_FALSE(s_rl_status.active);

    /* zastavený log se záznamy: Clear se ptá */
    s_rl_status.next_seq = 50;
    dw_ramlog_refresh();
    dw_click_mark("ramlog.clear");
    dw_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_rl_ops[DBGAPI_RAMLOG_OP_CLEAR], "Clear must ask before it empties the log");
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT(0, s_rl_ops[DBGAPI_RAMLOG_OP_CLEAR]);

    /* Start nad záznamy se ptá; Esc nic nespustí, Enter spustí */
    dw_click_mark("ramlog.main");
    dw_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_rl_ops[DBGAPI_RAMLOG_OP_START], "Start over recorded data must ask first");
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT(1, s_rl_ops[DBGAPI_RAMLOG_OP_START]);
    dw_click_mark("ramlog.main");
    dw_mouse_away();
    dw_frames(2);
    dw_frames(3);
    dw_click_mark("ui.modal_ok");
    dw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, s_rl_ops[DBGAPI_RAMLOG_OP_START], "the red button of the confirmation must start the recording");

    /* Clear potvrzený klávesou Enter */
    s_rl_status.next_seq = 50;
    dw_ramlog_refresh();
    dw_click_mark("ramlog.clear");
    dw_mouse_away();
    dw_frames(2);
    dw_frames(3);
    dw_click_mark("ui.modal_ok");
    dw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_rl_ops[DBGAPI_RAMLOG_OP_CLEAR], "the red button of the confirmation must clear the log");
    dw_context_destroy(ctx);
}

/**
 * @brief Dotaz z jiného okna otevře okno, přepne na záložku "Who wrote" a provede se.
 */
static void test_ramlog_query_switches_tab(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_draw = dw_draw_ramlog;
    dw_ramlog_refresh();
    TEST_ASSERT_EQUAL_INT(0, s_rl_ops[DBGAPI_RAMLOG_OP_WHO_WROTE]);
    ramlog_window_query_cpu(0x1200);
    TEST_ASSERT_TRUE(g_gui->showRamlogWindow);
    dw_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_rl_ops[DBGAPI_RAMLOG_OP_WHO_WROTE], "the query must run on the Who wrote tab");
    dw_context_destroy(ctx);
}

/* ================================================================
 * Memory Search
 * ================================================================ */

/** @brief Vykreslí okno Memory Search. */
static void dw_draw_memsearch(void)
{
    bool open = true;
    memsearch_window_render(&open);
}

/**
 * @brief New Search založí hledání, Apply Filter zúží kandidáty, nové hledání nad běžícím se ptá (V81, V115).
 */
static void test_memsearch_new_search_and_filter(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_draw = dw_draw_memsearch;
    dw_frames(3);
    TEST_ASSERT_EQUAL_INT64(-1, memsearch_window_test_candidates());

    /* první hledání začne hned, bez dotazu */
    dw_click_mark("ms.new");
    dw_mouse_away();
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    const long long all = memsearch_window_test_candidates();
    TEST_ASSERT_TRUE_MESSAGE(all >= 256, memsearch_window_test_message());

    /* Apply Filter: "equal to" hodnota 0 nad vzorkem, kde bajt i má hodnotu i & 0xFF */
    dw_frames(2);
    dw_click_mark("ms.apply");
    dw_mouse_away();
    const long long kept = memsearch_window_test_candidates();
    TEST_ASSERT_TRUE_MESSAGE(kept != all, memsearch_window_test_message()[0] ? memsearch_window_test_message() : "Apply Filter did not run");
    TEST_ASSERT_EQUAL_INT64_MESSAGE(all / 256, kept, "the filter must keep the bytes equal to 0");
    TEST_ASSERT_TRUE_MESSAGE(memsearch_window_test_message()[0] != '\0', "the status line must report the step");

    /* nové hledání nad běžícím: dotaz; Esc nic nezmění */
    dw_click_mark("ms.new");
    dw_mouse_away();
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "New Search over a running search must ask");
    TEST_ASSERT_EQUAL_INT64(kept, memsearch_window_test_candidates());
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT64(kept, memsearch_window_test_candidates());

    /* tlačítko potvrdí */
    dw_click_mark("ms.new");
    dw_mouse_away();
    dw_frames(2);
    dw_frames(3);
    dw_click_mark("ui.modal_ok");
    dw_frame();
    TEST_ASSERT_EQUAL_INT64_MESSAGE(all, memsearch_window_test_candidates(), "a confirmed New Search must start over");

    /* Undo po filtru vrací krok a zpráva se mění (V82) */
    dw_click_mark("ms.apply");
    dw_mouse_away();
    TEST_ASSERT_EQUAL_INT64(kept, memsearch_window_test_candidates());
    char removed[200];
    snprintf(removed, sizeof(removed), "%s", memsearch_window_test_message());
    dw_frames(2);
    dw_click_mark("ms.undo");
    dw_mouse_away();
    TEST_ASSERT_EQUAL_INT64(all, memsearch_window_test_candidates());
    TEST_ASSERT_TRUE_MESSAGE(strcmp(removed, memsearch_window_test_message()) != 0, "Undo must replace the message of the undone filter");
    dw_context_destroy(ctx);
}

/** @brief Vstupní bod testů. */
int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_mcp_pause_keeps_recording);
    RUN_TEST(test_mcp_follow);
    RUN_TEST(test_mcp_clear_asks);
    RUN_TEST(test_ramlog_refresh_error_clears);
    RUN_TEST(test_ramlog_start_stop_clear);
    RUN_TEST(test_ramlog_query_switches_tab);
    RUN_TEST(test_memsearch_new_search_and_filter);
    const int result = UNITY_END();
    mztest_teardown();
    return result;
}
