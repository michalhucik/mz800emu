/**
 * @file   test_d10c_stack.cpp
 * @brief  Testy oken zásobníku (Stack Monitor, Stack Regions, Stack History) a jejich logiky bez okna systému.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui. Příkazy dbgapi oken
 * (dbg_ui_stack_*() a další helpery z dbgapi_helpers.h) nahrazují stuby
 * tohoto souboru, které napodobují jádro: seznam regionů se stejnými
 * pravidly jako src/emulator/debugger/stack_regions.c (smazání posune
 * regiony za smazaným), historii SP a výpis paměti kolem SP z pole s_mem.
 * Takt obnovy debuggeru (g_dbg_ui.refresh.should_refresh) zapíná každý
 * snímek test.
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

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
#include "emulator/emulator.h"
}

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/sections/dbg_stack_logic.h"
#include "ui-imgui/debugger/sections/dbg_stack_panel.h"
#include "ui-imgui/debugger/stack_history_window/stack_history_window.h"
#include "ui-imgui/debugger/stack_regions_window/stack_regions_window.h"
#include "ui-imgui/debugger/stack_window/stack_window.h"
#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui_test_imgui_errors.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;
/** @brief Stav UI debuggeru, který jinak definuje debugger_state.cpp (takt obnovy řídí test). */
DebuggerUIState g_dbg_ui;

/* ================================================================
 * Napodobené jádro
 * ================================================================ */

/** @brief Seznam regionů napodobeného jádra. */
static st_DBGAPI_STACK_REGIONS_LIST_PARAM s_core;
/** @brief Paměť, ze které stub čte výpis kolem SP. */
static uint8_t s_mem[0x10000];
/** @brief SP napodobeného jádra. */
static uint16_t s_sp = 0x10E4;
/** @brief Záznam historie SP v napodobeném jádře. */
static bool s_hist_on = false;
/** @brief Vzorky historie napodobeného jádra (od nejstaršího). */
static st_DBGAPI_STACK_HISTORY_SAMPLE s_hist[DBGAPI_STACK_HISTORY_MAX];
/** @brief Počet vzorků s_hist. */
static uint32_t s_hist_n = 0;
/** @brief true = stuby příkazů (kromě čtení) selžou jako při vypršení limitu. */
static bool s_cmd_fail = false;
/** @brief Počty volání stubů. */
static int s_bp_init_calls = 0, s_bp_add_calls = 0, s_mem_write_calls = 0, s_pause_calls = 0, s_disasm_calls = 0, s_reset_calls = 0;
/** @brief Poslední práh breakpointu SP a adresa zápisu slova. */
static unsigned s_bp_threshold = 0, s_mem_write_addr = 0;
/** @brief Kolikrát napodobené globální zkratky (st_global_shortcuts()) přepnuly pauzu. */
static int s_shortcut_pause_toggles = 0;
/** @brief true = st_frame() na začátku snímku vykoná globální zkratky jako hlavní okno se svým fokusem. */
static bool s_main_runs_shortcuts = false;

/**
 * @brief Napodobené globální zkratky emulátoru: Alt+P (bez Shift a Ctrl) přepne pauzu.
 *
 * Skutečné imgui_global_shortcuts() potřebují celé jádro; test ověřuje rám
 * okna (kdy a kolikrát se zkratky vykonají), ne jednotlivé zkratky.
 */
static void st_global_shortcuts(void)
{
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyAlt && !io.KeyShift && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P, false)) s_shortcut_pause_toggles++;
}

/**
 * @brief Přidá region do napodobeného jádra se stejnými pravidly jako stack_regions_add().
 * @return Index nového regionu, nebo -1.
 */
static int core_add(const char *name, uint16_t base, uint16_t limit)
{
    if (s_core.count >= DBGAPI_STACK_REGIONS_MAX) return -1;
    if (!name || !name[0] || strlen(name) >= 32 || base <= limit) return -1;
    for (const char *p = name; *p; p++) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return -1;
    }
    for (int i = 0; i < s_core.count; i++) {
        if (strcmp(s_core.regions[i].name, name) == 0) return -1;
    }
    st_DBGAPI_STACK_REGION_INFO *r = &s_core.regions[s_core.count];
    memset(r, 0, sizeof(*r));
    g_strlcpy(r->name, name, sizeof(r->name));
    r->base = base;
    r->limit = limit;
    r->watermark = base;
    return s_core.count++;
}

extern "C" bool dbg_ui_stack_dump(st_DBGAPI_STACK_DUMP_PARAM *p)
{
    if (!p || !p->buf) return false;
    const uint32_t step = (s_sp & 1u) ? 1u : 2u;
    const uint16_t base = (uint16_t)(s_sp + (uint32_t)p->lines_above * step);
    p->addr = base;
    for (uint32_t i = 0; i < p->len; i++) p->buf[i] = s_mem[(uint16_t)(base - i)];
    p->sp_now = s_sp;
    p->sp_odd = (uint8_t)(s_sp & 1u);
    if (p->decode_buf) memset(p->decode_buf, 0, sizeof(st_DBGAPI_STACK_DECODE_INFO) * p->decode_count);
    return true;
}

extern "C" bool dbg_ui_stack_regions_list(st_DBGAPI_STACK_REGIONS_LIST_PARAM *p)
{
    if (!p) return false;
    *p = s_core;
    p->sp_now = s_sp;
    return true;
}

extern "C" bool dbg_ui_stack_regions_add(st_DBGAPI_STACK_REGIONS_ADD_PARAM *p)
{
    if (!p || s_cmd_fail) return false;
    p->result_index = core_add(p->name, p->base, p->limit);
    return true;
}

extern "C" bool dbg_ui_stack_regions_edit(st_DBGAPI_STACK_REGIONS_EDIT_PARAM *p)
{
    if (!p || s_cmd_fail || p->idx >= s_core.count) return false;
    /* jako stack_regions_edit(): překryv s jiným regionem (ne s upravovaným) úpravu odmítne */
    for (int i = 0; i < s_core.count; i++) {
        if (i == p->idx) continue;
        if (p->limit <= s_core.regions[i].base && p->base >= s_core.regions[i].limit) {
            p->success = false;
            return true;
        }
    }
    st_DBGAPI_STACK_REGION_INFO *r = &s_core.regions[p->idx];
    g_strlcpy(r->name, p->name, sizeof(r->name));
    r->base = p->base;
    r->limit = p->limit;
    r->watermark = p->base;
    r->push_count = r->pop_count = 0;
    p->success = true;
    return true;
}

extern "C" bool dbg_ui_stack_regions_remove(int index)
{
    if (s_cmd_fail || index < 0 || index >= s_core.count) return false;
    for (int i = index; i + 1 < s_core.count; i++) s_core.regions[i] = s_core.regions[i + 1];
    s_core.count--;
    memset(&s_core.regions[s_core.count], 0, sizeof(s_core.regions[0]));
    return true;
}

extern "C" bool dbg_ui_stack_regions_reset_watermark(int index)
{
    if (s_cmd_fail || index < 0 || index >= s_core.count) return false;
    s_reset_calls++;
    s_core.regions[index].watermark = s_core.regions[index].base;
    s_core.regions[index].push_count = s_core.regions[index].pop_count = 0;
    return true;
}

extern "C" bool dbg_ui_stack_history_enable(bool enable)
{
    if (s_cmd_fail) return false;
    s_hist_on = enable;
    if (!enable) s_hist_n = 0;
    return true;
}

extern "C" bool dbg_ui_stack_history_get(st_DBGAPI_STACK_HISTORY_GET_PARAM *p)
{
    if (!p) return false;
    p->active = s_hist_on ? 1u : 0u;
    p->count = 0;
    p->slope = 0.0f;
    if (p->samples && s_hist_on) {
        const uint32_t n = s_hist_n < p->max_count ? s_hist_n : p->max_count;
        memcpy(p->samples, s_hist, sizeof(s_hist[0]) * n);
        p->count = n;
    }
    return true;
}

extern "C" bool dbg_ui_bp_create_with_init(st_DBGAPI_BP_UPDATE_PARAM *p, int *out_id)
{
    s_bp_init_calls++;
    if (p) s_bp_threshold = p->sp_threshold;
    if (out_id) *out_id = 1;
    return !s_cmd_fail;
}

extern "C" bool dbg_ui_bp_add(uint16_t addr, int *out_id)
{
    (void)addr;
    s_bp_add_calls++;
    if (out_id) *out_id = 1;
    return !s_cmd_fail;
}

extern "C" bool dbg_ui_mem_write(uint16_t addr, const uint8_t *buf, uint16_t len)
{
    s_mem_write_calls++;
    s_mem_write_addr = addr;
    if (s_cmd_fail) return false;
    for (uint16_t i = 0; i < len; i++) s_mem[(uint16_t)(addr + i)] = buf[i];
    return true;
}

extern "C" bool dbg_ui_pause(void)
{
    s_pause_calls++;
    return true;
}

void dbg_disasm_show_in_slot(int slot_idx, uint16_t addr)
{
    (void)slot_idx;
    (void)addr;
    s_disasm_calls++;
}

void dbg_disassembled_frame_init(void) {}

extern "C" void dbg_refresh_request(void) {}

/* ================================================================
 * Kontext ImGui a vstup
 * ================================================================ */

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @return Vytvořený kontext (je aktuální); ruší ho st_context_destroy().
 */
static ImGuiContext *st_context_create(void)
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
 * @brief Zruší kontext z st_context_create().
 * @param ctx Kontext.
 */
static void st_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/**
 * @brief Jeden snímek: takt obnovy zapnutý, okna zásobníku na pevných místech vedle sebe, pak okna podle příznaků s_gui.
 *
 * Při s_main_runs_shortcuts nejdřív vykoná globální zkratky jako hlavní
 * okno se svým fokusem (pořadí jako v aplikaci: hlavní okno se kreslí
 * před okny nástrojů).
 */
static void st_frame(void)
{
    g_dbg_ui.refresh.should_refresh = true;
    ImGui::NewFrame();
    if (s_main_runs_shortcuts) (void)ui_window_global_shortcuts_run();
    /* okna se nesmí překrývat (klik na prvek jednoho by trefil druhé) */
    ImGui::SetWindowPos("###stack_window", ImVec2(20.0f, 20.0f));
    ImGui::SetWindowPos("###stack_regions_window", ImVec2(700.0f, 20.0f));
    ImGui::SetWindowPos("###stack_history_window", ImVec2(700.0f, 440.0f));
    stack_window_render(&s_gui.showStackWindow);
    stack_regions_window_render(&s_gui.showStackRegionsWindow);
    stack_history_window_render(&s_gui.showStackHistoryWindow);
    ImGui::EndFrame();
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void st_frames(int n)
{
    for (int i = 0; i < n; i++) st_frame();
}

/** @brief Odsune ukazatel myši mimo okna. */
static void st_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    st_frame();
}

/**
 * @brief Klikne levým tlačítkem do bodu (čtyři snímky), pak odsune myš.
 * @param x Vodorovně v px obrazovky.
 * @param y Svisle v px obrazovky.
 */
static void st_click_at(float x, float y)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    st_frame();
    io.AddMouseButtonEvent(0, true);
    st_frame();
    io.AddMouseButtonEvent(0, false);
    st_frame();
    st_frame();
    st_mouse_away();
}

/**
 * @brief Klikne na prvek označený ui_test_mark().
 * @param mark Jméno značky.
 */
static void st_click_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    st_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
}

/**
 * @brief Dvojklik na prvek označený ui_test_mark().
 * @param mark Jméno značky.
 */
static void st_dblclick_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    st_frame();
    for (int k = 0; k < 2; k++) {
        io.AddMouseButtonEvent(0, true);
        st_frame();
        io.AddMouseButtonEvent(0, false);
        st_frame();
    }
    st_frames(2);
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void st_key(ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    st_frame();
    io.AddKeyEvent(key, false);
    st_frame();
}

/**
 * @brief Napíše text do prvku s fokusem: Ctrl+A, text (dva snímky).
 * @param text Text.
 */
static void st_type_replace(const char *text)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_A, true);
    st_frame();
    io.AddKeyEvent(ImGuiKey_A, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    st_frame();
    io.AddInputCharactersUTF8(text);
    st_frame();
}

/** @brief Stiskne a pustí Alt+P (dva snímky). */
static void st_alt_p(void)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Alt, true);
    io.AddKeyEvent(ImGuiKey_P, true);
    st_frame();
    io.AddKeyEvent(ImGuiKey_P, false);
    io.AddKeyEvent(ImGuiMod_Alt, false);
    st_frame();
}

/** @brief Je otevřený nějaký popup nebo modál? */
static bool st_popup_open(void)
{
    return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
}

/**
 * @brief Přidá tři regiony do napodobeného jádra (a: 0x2000 až 0x1F00, b: 0x3000 až 0x2F00, c: 0x4000 až 0x3F00).
 */
static void st_core_abc(void)
{
    core_add("a", 0x2000, 0x1F00);
    core_add("b", 0x3000, 0x2F00);
    core_add("c", 0x4000, 0x3F00);
}

/* ================================================================
 * Logika bez ImGui
 * ================================================================ */

/**
 * @brief V127: Trend bere posledních 256 vzorků v regionu, ne prvních.
 *
 * Historie 1000 vzorků, všechny v regionu, SP roste s indexem: graf musí
 * končit posledním vzorkem a začínat 256. od konce.
 */
static void test_trend_takes_last_samples(void)
{
    static st_DBGAPI_STACK_HISTORY_SAMPLE s[1000];
    for (int i = 0; i < 1000; i++) {
        s[i].sp = (uint16_t)(0x1000 + i);
        s[i].cycles = (uint32_t)i;
    }
    float out[DBG_STACK_TREND_MAX];
    uint32_t in_region = 0;
    const uint32_t n = dbg_stack_trend_samples(s, 1000, 0x1000, 0x2000, out, DBG_STACK_TREND_MAX, &in_region);
    TEST_ASSERT_EQUAL_UINT32(DBG_STACK_TREND_MAX, n);
    TEST_ASSERT_EQUAL_UINT32(1000, in_region);
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE((float)(0x1000 + 999), out[n - 1], "the trend must end with the newest sample");
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE((float)(0x1000 + 1000 - DBG_STACK_TREND_MAX), out[0], "the trend must start 256 samples before the end");

    /* vzorky mimo region se přeskočí, pořadí zůstane časové */
    s[999].sp = 0x3000;
    const uint32_t n2 = dbg_stack_trend_samples(s, 1000, 0x1000, 0x2000, out, DBG_STACK_TREND_MAX, &in_region);
    TEST_ASSERT_EQUAL_UINT32(DBG_STACK_TREND_MAX, n2);
    TEST_ASSERT_EQUAL_UINT32(999, in_region);
    TEST_ASSERT_EQUAL_FLOAT((float)(0x1000 + 998), out[n2 - 1]);
}

/** @brief Hledání regionu podle jména a kontrola formuláře podle pravidel jádra. */
static void test_region_find_and_check(void)
{
    st_DBGAPI_STACK_REGIONS_LIST_PARAM l;
    memset(&l, 0, sizeof(l));
    g_strlcpy(l.regions[0].name, "main", 32);
    l.regions[0].base = 0x10F0;
    l.regions[0].limit = 0x0FF0;
    g_strlcpy(l.regions[1].name, "irq", 32);
    l.regions[1].base = 0xCFFF;
    l.regions[1].limit = 0xCF00;
    l.count = 2;
    TEST_ASSERT_EQUAL_INT(1, dbg_stack_region_find(&l, "irq"));
    TEST_ASSERT_EQUAL_INT(-1, dbg_stack_region_find(&l, "IRQ"));
    TEST_ASSERT_EQUAL_INT(-1, dbg_stack_region_find(&l, ""));

    int other = 0;
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_OK, dbg_stack_region_check(&l, -1, "game_1", 0xE000, 0xD000, &other));
    TEST_ASSERT_EQUAL_INT(-1, other);
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_NAME_EMPTY, dbg_stack_region_check(&l, -1, "", 0xE000, 0xD000, NULL));
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_NAME_CHARS, dbg_stack_region_check(&l, -1, "my stack", 0xE000, 0xD000, NULL));
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_NAME_LONG, dbg_stack_region_check(&l, -1, "a234567890123456789012345678901b", 0xE000, 0xD000, NULL));
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_RANGE, dbg_stack_region_check(&l, -1, "x", 0xD000, 0xD000, NULL));
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_NAME_DUP, dbg_stack_region_check(&l, -1, "irq", 0xE000, 0xD000, &other));
    TEST_ASSERT_EQUAL_INT(1, other);
    /* úprava: vlastní jméno i rozsah smí zůstat (se sebou se nesrovnává), překryv s jiným regionem ne */
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_OK, dbg_stack_region_check(&l, 1, "irq", 0xCFFF, 0xCF00, NULL));
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_OK, dbg_stack_region_check(&l, 1, "irq", 0xCFFF, 0xCE00, NULL));
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_OVERLAP, dbg_stack_region_check(&l, 1, "irq", 0x1000, 0x0F00, &other));
    TEST_ASSERT_EQUAL_INT(0, other);
    /* S3 Z1: přidání hlídá překryv stejně jako úprava */
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_OVERLAP, dbg_stack_region_check(&l, -1, "x", 0x1000, 0x0F00, &other));
    TEST_ASSERT_EQUAL_INT(0, other);
    l.count = DBGAPI_STACK_REGIONS_MAX;
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_FULL, dbg_stack_region_check(&l, -1, "x", 0xE000, 0xD000, NULL));
}

/** @brief S3 Z1: návrh rozsahu nového regionu bez překryvu (od SP, pod nejnižším, nad nejvyšším, žádný) a jména region_N. */
static void test_region_suggest(void)
{
    st_DBGAPI_STACK_REGIONS_LIST_PARAM l;
    memset(&l, 0, sizeof(l));
    uint16_t b = 0, lim = 0;
    /* bez regionů: rozsah od SP, pod 256 Limit 0 */
    TEST_ASSERT_TRUE(dbg_stack_region_suggest(&l, 0x10E4, &b, &lim));
    TEST_ASSERT_EQUAL_HEX16(0x10E4, b);
    TEST_ASSERT_EQUAL_HEX16(0x0FE4, lim);
    TEST_ASSERT_TRUE(dbg_stack_region_suggest(NULL, 0x0080, &b, &lim));
    TEST_ASSERT_EQUAL_HEX16(0x0080, b);
    TEST_ASSERT_EQUAL_HEX16(0x0000, lim);
    /* SP v regionu main: pod jeho Limitem (sudá Base) */
    g_strlcpy(l.regions[0].name, "main", 32);
    l.regions[0].base = 0x10F0;
    l.regions[0].limit = 0x0FF0;
    l.count = 1;
    TEST_ASSERT_TRUE(dbg_stack_region_suggest(&l, 0x10E4, &b, &lim));
    TEST_ASSERT_EQUAL_HEX16(0x0FEE, b);
    TEST_ASSERT_EQUAL_HEX16(0x0EEE, lim);
    TEST_ASSERT_EQUAL_INT(DBG_STACK_REGION_OK, dbg_stack_region_check(&l, -1, "x", b, lim, NULL));
    /* rozsah od SP volný: zůstane */
    TEST_ASSERT_TRUE(dbg_stack_region_suggest(&l, 0xD000, &b, &lim));
    TEST_ASSERT_EQUAL_HEX16(0xD000, b);
    /* dole místo není (Limit 0): nad nejvyšším regionem */
    l.regions[0].limit = 0x0000;
    TEST_ASSERT_TRUE(dbg_stack_region_suggest(&l, 0x10E4, &b, &lim));
    TEST_ASSERT_EQUAL_HEX16(0x10F2, lim);
    TEST_ASSERT_EQUAL_HEX16(0x11F2, b);
    /* ani nahoře místo není: false a preferovaný rozsah */
    l.regions[0].base = 0xFFFF;
    TEST_ASSERT_FALSE(dbg_stack_region_suggest(&l, 0x10E4, &b, &lim));
    TEST_ASSERT_EQUAL_HEX16(0x10E4, b);
    TEST_ASSERT_EQUAL_HEX16(0x0FE4, lim);

    /* jméno: nejmenší volné N (po smazání region_0 nesmí vzniknout duplicitní region_1) */
    char name[32];
    dbg_stack_region_suggest_name(NULL, name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("region_0", name);
    g_strlcpy(l.regions[0].name, "region_1", 32);
    dbg_stack_region_suggest_name(&l, name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("region_0", name);
    g_strlcpy(l.regions[1].name, "region_0", 32);
    l.count = 2;
    dbg_stack_region_suggest_name(&l, name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("region_2", name);
}

/* ================================================================
 * Výběr regionu
 * ================================================================ */

/**
 * @brief V124: vybraný region zůstane týž i po smazání regionu s nižším indexem.
 *
 * Regiony a, b, c; vybraný c (index 2). Smazání a (tlačítko Delete řádku
 * a Enter v dotazu) posune c na index 1: výběr musí dál ukazovat na c.
 */
static void test_selection_survives_removal(void)
{
    st_core_abc();
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackRegionsWindow = true;
    st_frames(2);
    TEST_ASSERT_EQUAL_INT(3, dbg_stack_panel_regions_count());
    dbg_stack_panel_set_selected(2);
    st_click_mark("regions.delete0");
    TEST_ASSERT_TRUE_MESSAGE(st_popup_open(), "Delete must ask first");
    st_frames(3);
    st_click_mark("ui.modal_ok");
    st_frames(2);
    TEST_ASSERT_EQUAL_INT(2, dbg_stack_panel_regions_count());
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dbg_stack_panel_get_selected(), "the selection must follow region c to index 1");
    TEST_ASSERT_EQUAL_STRING("c", dbg_stack_panel_selected_name());
    st_context_destroy(ctx);
}

/** @brief Smazání regionu: Esc v dotazu nic nesmaže a okno nezavře; smazání vybraného regionu výběr zruší. */
static void test_delete_asks_and_clears_selection(void)
{
    st_core_abc();
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackRegionsWindow = true;
    st_frames(2);
    st_click_mark("regions.row1");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("b", dbg_stack_panel_selected_name(), "a click on a row selects the region");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showStackWindow, "a click on a row opens the Stack Monitor");
    s_gui.showStackWindow = false;
    st_click_mark("regions.delete1");
    TEST_ASSERT_TRUE(st_popup_open());
    st_key(ImGuiKey_Escape);
    st_frames(2);
    TEST_ASSERT_FALSE(st_popup_open());
    TEST_ASSERT_EQUAL_INT_MESSAGE(3, s_core.count, "Esc must keep the region");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showStackRegionsWindow, "Esc in the question must not close the window");
    st_click_mark("regions.delete1");
    st_frames(3);
    st_click_mark("ui.modal_ok");
    st_frames(2);
    TEST_ASSERT_EQUAL_INT(2, s_core.count);
    TEST_ASSERT_EQUAL_STRING("a", s_core.regions[0].name);
    TEST_ASSERT_EQUAL_STRING("c", s_core.regions[1].name);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", dbg_stack_panel_selected_name(), "deleting the selected region clears the selection");
    st_context_destroy(ctx);
}

/** @brief Region smazaný jinudy (jádro, MCP) zruší výběr při příští obnově. */
static void test_selection_cleared_when_removed_elsewhere(void)
{
    st_core_abc();
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackRegionsWindow = true;
    st_frames(2);
    dbg_stack_panel_set_selected(1);
    dbg_ui_stack_regions_remove(1);
    st_frames(2);
    TEST_ASSERT_EQUAL_STRING("", dbg_stack_panel_selected_name());
    TEST_ASSERT_EQUAL_INT(-1, dbg_stack_panel_get_selected());
    st_context_destroy(ctx);
}

/** @brief Prázdný stav Stack Regions: tlačítko otevře modál Add; Enter přidá region (Base = SP) a vybere ho. */
static void test_add_region_enter(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackRegionsWindow = true;
    s_gui.showStackWindow = true;
    st_frames(3);
    TEST_ASSERT_EQUAL_STRING("No stack regions yet", ui_table_tool_test_empty_title());
    st_click_mark("regions.empty_action");
    TEST_ASSERT_TRUE(st_popup_open());
    /* modál patří oknu, ze kterého si o něj uživatel řekl: leží na středu okna Stack Regions */
    ImGuiWindow *rw = ImGui::FindWindowByName("###stack_regions_window");
    ImGuiWindow *mw = ImGui::FindWindowByName("Add Region###stack_region_form");
    TEST_ASSERT_NOT_NULL(rw);
    TEST_ASSERT_NOT_NULL_MESSAGE(mw, "the Add Region modal must be a window of its own");
    TEST_ASSERT_FLOAT_WITHIN(2.0f, rw->Pos.x + rw->Size.x * 0.5f, mw->Pos.x + mw->Size.x * 0.5f);
    TEST_ASSERT_FLOAT_WITHIN(2.0f, rw->Pos.y + rw->Size.y * 0.5f, mw->Pos.y + mw->Size.y * 0.5f);
    st_key(ImGuiKey_Enter);
    st_frames(2);
    TEST_ASSERT_FALSE(st_popup_open());
    TEST_ASSERT_EQUAL_INT(1, s_core.count);
    TEST_ASSERT_EQUAL_STRING("region_0", s_core.regions[0].name);
    TEST_ASSERT_EQUAL_HEX16(0x10E4, s_core.regions[0].base);
    TEST_ASSERT_EQUAL_HEX16(0x0FE4, s_core.regions[0].limit);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("region_0", dbg_stack_panel_selected_name(), "the new region is selected");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showStackRegionsWindow, "Enter in the modal must not reach the window below");
    st_context_destroy(ctx);
}

/** @brief Modál Add: neplatné jméno ukáže chybu a nic nepošle; Esc modál zavře, okno zůstane. */
static void test_add_region_invalid_name_and_esc(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackRegionsWindow = true;
    st_frames(3);
    st_click_mark("regions.add");
    TEST_ASSERT_TRUE(st_popup_open());
    /* pole Name má fokus od otevření */
    st_type_replace("my stack");
    st_frame();
    st_click_mark("stack.form_ok");
    TEST_ASSERT_TRUE_MESSAGE(st_popup_open(), "an invalid name keeps the modal open");
    TEST_ASSERT_EQUAL_STRING("The name may contain only letters A-Z, digits and _.", dbg_stack_panel_test_form_error());
    TEST_ASSERT_EQUAL_INT(0, s_core.count);
    st_key(ImGuiKey_Escape);
    st_frames(2);
    TEST_ASSERT_FALSE(st_popup_open());
    TEST_ASSERT_EQUAL_INT(0, s_core.count);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showStackRegionsWindow, "Esc in the modal must not close the window");
    st_context_destroy(ctx);
}

/** @brief Modál Edit: překryv s jiným regionem ukáže chybu; přejmenování vybraného regionu výběr zachová. */
static void test_edit_region_overlap_and_rename(void)
{
    st_core_abc();
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackRegionsWindow = true;
    st_frames(2);
    dbg_stack_panel_set_selected(2);
    st_click_mark("regions.edit2");
    TEST_ASSERT_TRUE(st_popup_open());
    st_click_mark("stack.form_limit");
    st_type_replace("2F80");
    st_key(ImGuiKey_Tab);
    st_click_mark("stack.form_ok");
    TEST_ASSERT_TRUE(st_popup_open());
    TEST_ASSERT_EQUAL_STRING("The range overlaps the region b.", dbg_stack_panel_test_form_error());
    st_click_mark("stack.form_limit");
    st_type_replace("3E00");
    st_key(ImGuiKey_Tab);
    st_click_mark("stack.form_name");
    st_type_replace("game");
    st_key(ImGuiKey_Enter);
    st_frames(2);
    TEST_ASSERT_FALSE(st_popup_open());
    TEST_ASSERT_EQUAL_STRING("game", s_core.regions[2].name);
    TEST_ASSERT_EQUAL_HEX16(0x3E00, s_core.regions[2].limit);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("game", dbg_stack_panel_selected_name(), "renaming the selected region keeps it selected");
    st_context_destroy(ctx);
}

/**
 * @brief S3 Z1: druhý Add předvyplní rozsah bez překryvu a oba regiony pak jde upravit.
 *
 * Zkouška myší 10c (snímky regions 11 a 17): druhý Add předvyplnil týž
 * rozsah jako první region, Enter ho přijal a Edit kteréhokoli z nich pak
 * i beze změny hlásil překryv s tím druhým.
 */
static void test_add_twice_no_overlap_then_edit(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackRegionsWindow = true;
    st_frames(3);
    st_click_mark("regions.empty_action");
    st_key(ImGuiKey_Enter);
    st_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_core.count);
    st_click_mark("regions.add");
    TEST_ASSERT_TRUE(st_popup_open());
    st_key(ImGuiKey_Enter);
    st_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(st_popup_open(), dbg_stack_panel_test_form_error());
    TEST_ASSERT_EQUAL_INT(2, s_core.count);
    const st_DBGAPI_STACK_REGION_INFO *a = &s_core.regions[0], *b = &s_core.regions[1];
    TEST_ASSERT_TRUE_MESSAGE(b->limit > a->base || b->base < a->limit, "the second Add must preset a range that does not overlap the first region");
    TEST_ASSERT_EQUAL_HEX16(0x10F0, a->base); /* bez okna Stack Monitor SP neznámý: 0x10F0 */
    TEST_ASSERT_EQUAL_HEX16(0x0FEE, b->base);
    TEST_ASSERT_EQUAL_HEX16(0x0EEE, b->limit);
    /* úprava beze změny: žádná chyba překryvu (ani se sebou), jádro ji přijme */
    for (int i = 0; i < 2; i++) {
        st_click_mark(i == 0 ? "regions.edit0" : "regions.edit1");
        TEST_ASSERT_TRUE(st_popup_open());
        st_key(ImGuiKey_Enter);
        st_frames(2);
        TEST_ASSERT_FALSE_MESSAGE(st_popup_open(), dbg_stack_panel_test_form_error());
    }
    st_context_destroy(ctx);
}

/** @brief S3 Z1: Add hlídá překryv jako Edit; bez volného rozsahu je chyba vidět hned po otevření modálu. */
static void test_add_overlap_error_before_confirm(void)
{
    core_add("lo", 0x7FFF, 0x0000);
    core_add("hi", 0xFFFF, 0x8000);
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackRegionsWindow = true;
    st_frames(3);
    st_click_mark("regions.add");
    TEST_ASSERT_TRUE(st_popup_open());
    st_frame();
    TEST_ASSERT_EQUAL_STRING("The range overlaps the region lo.", dbg_stack_panel_test_form_error());
    st_key(ImGuiKey_Enter);
    st_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(st_popup_open(), "an overlapping range keeps the modal open");
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, s_core.count, "an overlapping region must not be added");
    TEST_ASSERT_EQUAL_STRING("The range overlaps the region lo.", dbg_stack_panel_test_form_error());
    st_context_destroy(ctx);
}

/** @brief Reset Watermark v řádku i v liště Stack Monitoru (jen s vybraným regionem); selhání se ohlásí. */
static void test_reset_watermark(void)
{
    st_core_abc();
    s_core.regions[0].watermark = 0x1F10;
    s_core.regions[0].push_count = 5;
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackRegionsWindow = true;
    s_gui.showStackWindow = true;
    st_frames(3);
    st_click_mark("regions.reset0");
    TEST_ASSERT_EQUAL_INT(1, s_reset_calls);
    TEST_ASSERT_EQUAL_HEX16(0x2000, s_core.regions[0].watermark);
    /* lišta Stack Monitoru: bez výběru zakázané */
    st_click_mark("stack.resetw");
    TEST_ASSERT_EQUAL_INT(1, s_reset_calls);
    dbg_stack_panel_set_selected(1);
    st_frames(2);
    st_click_mark("stack.resetw");
    TEST_ASSERT_EQUAL_INT(2, s_reset_calls);
    s_cmd_fail = true;
    st_click_mark("stack.resetw");
    TEST_ASSERT_EQUAL_STRING("Min and the Push and Pop counters were not reset: the emulator did not respond.", dbg_stack_panel_test_message());
    TEST_ASSERT_TRUE(st_popup_open());
    st_key(ImGuiKey_Enter);
    st_frames(1);
    TEST_ASSERT_FALSE(st_popup_open());
    TEST_ASSERT_TRUE(s_gui.showStackWindow);
    st_context_destroy(ctx);
}

/** @brief Přepínač History: prázdný stav okna Stack History ho zapne, lišta ho vypne; stav sdílí Stack Monitor. */
static void test_history_toggle(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackHistoryWindow = true;
    st_frames(3);
    TEST_ASSERT_EQUAL_STRING("SP history is off", ui_table_tool_test_empty_title());
    st_click_mark("history.empty_action");
    TEST_ASSERT_TRUE(s_hist_on);
    TEST_ASSERT_TRUE(dbg_stack_panel_history_enabled());
    for (uint32_t i = 0; i < 300; i++) {
        s_hist[i].sp = (uint16_t)(0x10F0 - 2 * (i % 8));
        s_hist[i].cycles = i * 10;
    }
    s_hist_n = 300;
    st_frames(2);
    TEST_ASSERT_EQUAL_UINT32(300, dbg_stack_panel_history_count());
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ui_table_tool_test_statusline_left(), "Recording is on"), ui_table_tool_test_statusline_left());
    /* Stack Monitor ukazuje tutéž volbu */
    s_gui.showStackWindow = true;
    st_frames(2);
    st_click_mark("stack.history");
    TEST_ASSERT_FALSE_MESSAGE(s_hist_on, "History in the Stack Monitor switches the same recording off");
    TEST_ASSERT_EQUAL_UINT32(0, dbg_stack_panel_history_count());
    st_click_mark("history.record");
    TEST_ASSERT_TRUE(s_hist_on);
    /* selhání: stav zůstane, hlášení nad oknem, které se ptalo */
    s_cmd_fail = true;
    st_click_mark("history.record");
    TEST_ASSERT_TRUE(s_hist_on);
    TEST_ASSERT_TRUE(dbg_stack_panel_history_enabled());
    TEST_ASSERT_EQUAL_STRING("SP history was not switched: the emulator did not respond.", dbg_stack_panel_test_message());
    st_context_destroy(ctx);
}

/**
 * @brief S3 Z2: stav záznamu historie sleduje jádro i po prvním čtení (přepnutí jiným klientem, např. MCP).
 *
 * Dřív okno převzalo stav jen jednou: záznam zapnutý přes MCP pak okno
 * ukazovalo jako vypnutý (bez vzorků) a vypnutý přes MCP jako zapnutý.
 */
static void test_history_state_follows_core(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackHistoryWindow = true;
    st_frames(3);
    TEST_ASSERT_EQUAL_STRING("SP history is off", ui_table_tool_test_empty_title());
    /* jiný klient záznam zapne a jádro nasbírá vzorky */
    s_hist_on = true;
    for (uint32_t i = 0; i < 40; i++) {
        s_hist[i].sp = (uint16_t)(0x10F0 - 2 * (i % 4));
        s_hist[i].cycles = i * 10;
    }
    s_hist_n = 40;
    st_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(dbg_stack_panel_history_enabled(), "recording switched on elsewhere must show in the window");
    TEST_ASSERT_EQUAL_UINT32(40, dbg_stack_panel_history_count());
    /* jiný klient záznam vypne (jádro vzorky smaže) */
    s_hist_on = false;
    s_hist_n = 0;
    st_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(dbg_stack_panel_history_enabled(), "recording switched off elsewhere must show in the window");
    TEST_ASSERT_EQUAL_UINT32(0, dbg_stack_panel_history_count());
    TEST_ASSERT_EQUAL_STRING("SP history is off", ui_table_tool_test_empty_title());
    st_context_destroy(ctx);
}

/** @brief Záznam chyb ImGui testu bubliny grafu historie. */
static UiTestImguiErrors s_st_errors;

/**
 * @brief S7 Z3b: bublina vzorku nad grafem historie SP nechá zásobník písem v pořádku (Stack History i Stack Monitor).
 *
 * Před opravou žilo UiTextFontScope přes EndTooltip()
 * (dbg_stack_panel.cpp, graf historie): ImGui v End() okna bubliny
 * zaznamenalo "Missing PopFont()" a ladicí build aplikace při najetí na
 * graf s daty skončil assertem.
 */
static void test_history_plot_tooltip_font(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackHistoryWindow = true;
    st_frames(2);
    st_click_mark("history.empty_action");
    TEST_ASSERT_TRUE(s_hist_on);
    for (uint32_t i = 0; i < 120; i++) {
        s_hist[i].sp = (uint16_t)(0x10F0 - 2 * (i % 6));
        s_hist[i].cycles = i * 10;
    }
    s_hist_n = 120;
    st_frames(3);
    uit_errors_capture(&s_st_errors);
    const ImVec4 r = ui_test_rect("stack.history_plot");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "the history plot must be drawn");
    ImGuiIO &io = ImGui::GetIO();
    for (int i = 0; i < 4; i++) {
        io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
        st_frame();
    }
    char msg[320];
    snprintf(msg, sizeof(msg), "Stack History plot tooltip: ImGui reported '%s'", s_st_errors.first);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_st_errors.count, msg);
    TEST_ASSERT_TRUE_MESSAGE(uit_tooltip_shown(), "the sample tooltip must be shown over the plot");
    st_mouse_away();
    st_context_destroy(ctx);
}

/**
 * @brief S7 Z7: najetí na pravý text stavového řádku Stack History (Samples, Slope) ukáže vysvětlení sklonu.
 *
 * Okno volalo ui_tooltip(), který čeká na hover posledního prvku; tím je
 * ale Dummy přes levou část stavového řádku, takže bublina nepřišla nikdy.
 */
static void test_history_status_right_tooltip(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackHistoryWindow = true;
    st_frames(2);
    st_click_mark("history.empty_action");
    TEST_ASSERT_TRUE(s_hist_on);
    for (uint32_t i = 0; i < 60; i++) {
        s_hist[i].sp = (uint16_t)(0x10F0 - 2 * (i % 5));
        s_hist[i].cycles = i * 10;
    }
    s_hist_n = 60;
    st_frames(3);
    const ImVec4 r = ui_statusline_right_rect();
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "the status line has Samples and Slope on the right");
    ImGui::GetIO().AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    const char *tip = NULL;
    for (int i = 0; i < 4; i++) {
        st_frame();
        if (ui_widgets_test_tooltip_text()) tip = ui_widgets_test_tooltip_text();
    }
    TEST_ASSERT_NOT_NULL_MESSAGE(tip, "hovering Samples and Slope shows the slope tooltip");
    TEST_ASSERT_NOT_NULL(strstr(tip, "linear regression"));
    st_mouse_away();
    st_context_destroy(ctx);
}

/** @brief S3 Z2: zapnutý záznam bez vzorků v pauze emulace řekne, že vzorky přibývají jen za běhu. */
static void test_history_empty_when_paused(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackHistoryWindow = true;
    st_frames(2);
    st_click_mark("history.empty_action");
    TEST_ASSERT_TRUE(s_hist_on);
    g_emulator.paused = true;
    st_frames(2);
    TEST_ASSERT_EQUAL_STRING("The emulation is paused", ui_table_tool_test_empty_title());
    g_emulator.paused = false;
    st_frames(2);
    TEST_ASSERT_EQUAL_STRING("No samples yet", ui_table_tool_test_empty_title());
    st_context_destroy(ctx);
}

/** @brief Dvojklik na slovo zastaví emulaci a otevře úpravu; Esc ji zruší bez zápisu (okno zůstane), Enter zapíše slovo. */
static void test_word_edit(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackWindow = true;
    st_frames(3);
    st_dblclick_mark("stack.word_sp");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_pause_calls, "a double click pauses the emulation");
    const ImVec4 er = ui_test_rect("stack.word_edit");
    TEST_ASSERT_TRUE_MESSAGE(er.z > er.x, "the word edit field must be open");
    st_key(ImGuiKey_Escape);
    st_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_mem_write_calls);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showStackWindow, "Esc in the edit field must not close the window");
    st_frames(30); /* přes dobu dvojkliku: další dva kliky nesmí být třetí a čtvrtý */
    st_dblclick_mark("stack.word_sp");
    st_type_replace("BEEF");
    st_key(ImGuiKey_Enter);
    st_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_mem_write_calls);
    TEST_ASSERT_EQUAL_HEX16(0x10E4, s_mem_write_addr);
    TEST_ASSERT_EQUAL_HEX8(0xEF, s_mem[0x10E4]);
    TEST_ASSERT_EQUAL_HEX8(0xBE, s_mem[0x10E5]);
    st_context_destroy(ctx);
}

/**
 * @brief Změna slova svítí jantarově 0,5 s; slovo měněné stále (častěji než za 0,5 s) po prvním bliknutí nesvítí.
 *
 * Řádek SP je řádek 32 (výchozí). Čas zvýraznění vnucuje ui_change_test_set_time().
 */
static void test_word_change_highlight_calm(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackWindow = true;
    double t = 10.0;
    ui_change_test_set_time(t);
    st_frames(3);
    const int row = dbg_stack_panel_test_sp_row();
    TEST_ASSERT_FALSE(dbg_stack_panel_test_word_lit(row));
    s_mem[0x10E4] = 0x34;
    t += 1.0;
    ui_change_test_set_time(t);
    st_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(dbg_stack_panel_test_word_lit(row), "a single change after calm lights the word");
    t += 0.6;
    ui_change_test_set_time(t);
    st_frames(1);
    TEST_ASSERT_FALSE_MESSAGE(dbg_stack_panel_test_word_lit(row), "the highlight ends after 0.5 s");
    /* změny každých 0,1 s po dobu 2 s: nejvýš první půlsekundu svítí, pak ne */
    t += 1.0;
    bool lit_late = false;
    for (int k = 0; k < 20; k++) {
        s_mem[0x10E4] = (uint8_t)(0x40 + k);
        t += 0.1;
        ui_change_test_set_time(t);
        st_frames(1);
        if (k >= 6 && dbg_stack_panel_test_word_lit(row)) lit_late = true;
    }
    TEST_ASSERT_FALSE_MESSAGE(lit_late, "a word that keeps changing must not stay lit");
    ui_change_test_set_time(-1.0);
    st_context_destroy(ctx);
}

/**
 * @brief S40 M1: vlastní zápis slova úpravou po klidu svítí 0,5 s; řádek beze změny ani zrušená úprava nesvítí.
 *
 * Paměť změny upravovaného řádku se obnovuje i během úpravy (jako u CPU Registers), takže
 * po zavření editoru pozorování nezačíná znovu a zapsané slovo je změna po klidu. Čas
 * zvýraznění vnucuje ui_change_test_set_time(); řádek SP je výchozí řádek 32.
 */
static void test_word_edit_write_highlights(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackWindow = true;
    double t = 10.0;
    ui_change_test_set_time(t);
    st_frames(3);
    const int row = dbg_stack_panel_test_sp_row();
    const int other = row + 1;
    /* slovo klidné 1 s, pak úprava, která slovo nezmění: Esc */
    t += 1.0;
    ui_change_test_set_time(t);
    st_frames(2);
    st_dblclick_mark("stack.word_sp");
    t += 0.2;
    ui_change_test_set_time(t);
    st_key(ImGuiKey_Escape);
    st_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_mem_write_calls);
    TEST_ASSERT_FALSE_MESSAGE(dbg_stack_panel_test_word_lit(row), "a cancelled edit must not light the word");
    /* znovu klid, úprava se zápisem nové hodnoty */
    st_frames(30); /* přes dobu dvojkliku: další dva kliky nesmí být třetí a čtvrtý */
    t += 1.0;
    ui_change_test_set_time(t);
    st_frames(2);
    st_dblclick_mark("stack.word_sp");
    t += 0.2;
    ui_change_test_set_time(t);
    st_type_replace("BEEF");
    st_key(ImGuiKey_Enter);
    st_frames(1);
    TEST_ASSERT_EQUAL_INT(1, s_mem_write_calls);
    TEST_ASSERT_EQUAL_HEX8(0xEF, s_mem[0x10E4]);
    TEST_ASSERT_TRUE_MESSAGE(dbg_stack_panel_test_word_lit(row), "a word written by the edit after quiet lights up");
    TEST_ASSERT_FALSE_MESSAGE(dbg_stack_panel_test_word_lit(other), "a row that did not change during the edit stays dark");
    t += 0.4;
    ui_change_test_set_time(t);
    st_frames(1);
    TEST_ASSERT_TRUE_MESSAGE(dbg_stack_panel_test_word_lit(row), "the written word is still lit after 0.4 s");
    TEST_ASSERT_FALSE(dbg_stack_panel_test_word_lit(other));
    t += 0.2;
    ui_change_test_set_time(t);
    st_frames(1);
    TEST_ASSERT_FALSE_MESSAGE(dbg_stack_panel_test_word_lit(row), "the highlight of the written word ends after 0.5 s");
    ui_change_test_set_time(-1.0);
    st_context_destroy(ctx);
}

/** @brief Posuvník pozice SP nejde na horní řádek (řádek 0 by jádro četlo v absolutním režimu); Center SP dá řádek 20. */
static void test_slider_min_row_and_center(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackWindow = true;
    st_frames(3);
    const ImVec4 r = ui_test_rect("stack.slider");
    TEST_ASSERT_TRUE(r.w > r.y);
    ImGuiIO &io = ImGui::GetIO();
    const float x = (r.x + r.z) * 0.5f;
    /* tabulka je po otevření odrolovaná na řádek SP: nejdřív nahoru (tah mapuje jen viditelné řádky) */
    io.AddMousePosEvent(r.z + 80.0f, (r.y + r.w) * 0.5f);
    st_frame();
    io.AddMouseWheelEvent(0.0f, 40.0f);
    st_frames(3);
    io.AddMousePosEvent(x, (r.y + r.w) * 0.5f);
    st_frame();
    io.AddMouseButtonEvent(0, true);
    st_frame();
    io.AddMousePosEvent(x, r.y + 1.0f);
    st_frames(40); /* držení u horní hrany: tabulka se posouvá za řádkem SP, až k nejmenšímu řádku */
    io.AddMouseButtonEvent(0, false);
    st_frames(2);
    st_mouse_away();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dbg_stack_panel_test_sp_row(), "the SP row must stop at row 1");
    st_click_mark("stack.center");
    TEST_ASSERT_EQUAL_INT(20, dbg_stack_panel_test_sp_row());
    st_context_destroy(ctx);
}

/** @brief Breakpoint at SP-256 pošle práh SP - 256; selhání se ohlásí v okně. */
static void test_breakpoint_sp_minus_256(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackWindow = true;
    st_frames(3);
    st_click_mark("stack.bp");
    TEST_ASSERT_EQUAL_INT(1, s_bp_init_calls);
    TEST_ASSERT_EQUAL_HEX16(0x0FE4, s_bp_threshold);
    TEST_ASSERT_FALSE(st_popup_open());
    s_cmd_fail = true;
    st_click_mark("stack.bp");
    TEST_ASSERT_TRUE_MESSAGE(st_popup_open(), "a failed breakpoint is reported");
    TEST_ASSERT_EQUAL_STRING("The breakpoint was not created: the emulator did not respond.", dbg_stack_panel_test_message());
    st_context_destroy(ctx);
}

/** @brief Výchozí velikosti oken při měřítku 1,0: lišty se vejdou bez zúžení na ikony, okna do 1920 x 1040. */
static void test_default_sizes_toolbars_fit(void)
{
    st_core_abc();
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackWindow = true;
    st_frames(3);
    TEST_ASSERT_FALSE_MESSAGE(ui_table_tool_test_toolbar_compact(), "the Stack Monitor toolbar must fit at the default width");
    ImGuiWindow *w = ImGui::FindWindowByName("###stack_window");
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, STACK_WIN_W, w->Size.x);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, STACK_WIN_H, w->Size.y);
    TEST_ASSERT_TRUE(w->Size.y <= 1040.0f);
    s_gui.showStackWindow = false;
    s_gui.showStackRegionsWindow = true;
    st_frames(3);
    w = ImGui::FindWindowByName("###stack_regions_window");
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, STACK_REGIONS_WIN_W, w->Size.x);
    TEST_ASSERT_FALSE_MESSAGE(w->ScrollbarX, "the regions table must fit the default width");
    s_gui.showStackRegionsWindow = false;
    s_gui.showStackHistoryWindow = true;
    st_frames(3);
    w = ImGui::FindWindowByName("###stack_history_window");
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, STACK_HISTORY_WIN_W, w->Size.x);
    st_context_destroy(ctx);
}

/**
 * @brief Globální zkratky v okně nástroje (11a): Alt+P ve Stack History přepne pauzu; mimo okno, s otevřeným modálem
 *        a při psaní do pole ne.
 *
 * Fokus dostane okno klikem do titulku. Klik do prázdné plochy mimo okna
 * fokus zruší (zkratky pak patří hlavnímu oknu, které tu není).
 */
static void test_shortcuts_in_tool_window(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackHistoryWindow = true;
    st_frames(3);
    st_click_at(760.0f, 452.0f); /* titulek okna Stack History (poloha 700, 440) */
    st_alt_p();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_shortcut_pause_toggles, "Alt+P with the focus in Stack History toggles the pause");
    TEST_ASSERT_TRUE(s_gui.showStackHistoryWindow);

    /* bez fokusu okna nástroje se zkratky v rámu okna nevolají */
    st_click_at(2000.0f, 1500.0f);
    st_alt_p();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_shortcut_pause_toggles, "no tool window has the focus");

    /* otevřený modál: Alt+P nic */
    s_gui.showStackRegionsWindow = true;
    st_frames(2);
    st_click_mark("regions.add");
    TEST_ASSERT_TRUE(st_popup_open());
    st_alt_p();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_shortcut_pause_toggles, "a modal is open");
    st_key(ImGuiKey_Escape);
    st_frames(2);
    TEST_ASSERT_FALSE(st_popup_open());

    /* psaní do pole (úprava slova ve Stack Monitoru): Alt+P nic */
    s_gui.showStackWindow = true;
    st_frames(3);
    st_dblclick_mark("stack.word_sp");
    const ImVec4 er = ui_test_rect("stack.word_edit");
    TEST_ASSERT_TRUE_MESSAGE(er.z > er.x, "the word edit field must be open");
    TEST_ASSERT_TRUE_MESSAGE(ImGui::GetCurrentContext()->ActiveId != 0, "the word edit field must be active");
    st_alt_p();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_shortcut_pause_toggles, "a text field is being edited");
    st_key(ImGuiKey_Escape);
    st_frames(2);
    TEST_ASSERT_TRUE(s_gui.showStackWindow);
    st_context_destroy(ctx);
}

/**
 * @brief Globální zkratky nejvýš jednou za snímek: hlavní okno i okno nástroje s fokusem v témže snímku je vykonají jednou.
 *
 * Nastává, když zkratka z hlavního okna otevře okno nástroje: nové okno
 * dostane fokus hned ve snímku otevření.
 */
static void test_shortcuts_once_per_frame(void)
{
    ImGuiContext *ctx = st_context_create();
    s_gui.showStackHistoryWindow = true;
    st_frames(3);
    st_click_at(760.0f, 452.0f);
    s_main_runs_shortcuts = true;
    st_alt_p();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_shortcut_pause_toggles, "one press toggles the pause once");
    TEST_ASSERT_FALSE_MESSAGE(ui_window_global_shortcuts_run(), "the shortcuts already ran in this frame");
    s_main_runs_shortcuts = false;
    st_context_destroy(ctx);
}

/**
 * @brief S4 Z2: otevřená nabídka okna nástroje (View ve Stack History): Alt+P pauzu nepřepne; po zavření nabídky
 *        a po kliku do prázdné části nabídkové lišty ano.
 *
 * Zkouška myší 11a (sc 09 a 12) ukázala po kliku do prázdné lišty Alt+P bez
 * účinku a po otevření nabídky běžící emulaci. Test ověřuje rám okna
 * (ui_window_end()) s navigací klávesnicí jako v aplikaci; hlavní okno
 * zkratky nevolá (s_main_runs_shortcuts vypnuté), protože při fokusu okna
 * nástroje fokus nemá.
 */
static void test_shortcuts_blocked_under_tool_menu(void)
{
    ImGuiContext *ctx = st_context_create();
    /* jako aplikace (myimgui.cpp): Esc zavírá nabídky, Alt přepíná vrstvu nabídky */
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    s_gui.showStackHistoryWindow = true;
    st_frames(3);
    st_click_at(760.0f, 452.0f); /* titulek okna Stack History: fokus */
    st_click_mark("history.menu_view");
    TEST_ASSERT_TRUE_MESSAGE(st_popup_open(), "the View menu is open");
    st_alt_p();
    st_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_shortcut_pause_toggles, "Alt+P under an open menu of a tool window must not toggle the pause");
    TEST_ASSERT_TRUE_MESSAGE(st_popup_open(), "Alt+P keeps the menu open");

    st_key(ImGuiKey_Escape);
    st_frames(2);
    TEST_ASSERT_FALSE(st_popup_open());
    TEST_ASSERT_TRUE(s_gui.showStackHistoryWindow);
    st_mouse_away();
    st_alt_p();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_shortcut_pause_toggles, "after the menu closes, Alt+P in the window toggles the pause");

    /* klik do prázdné části nabídkové lišty (zkouška 11a, sc 08 a 09): okno má dál fokus, Alt+P přepne hned */
    const ImVec4 mv = ui_test_rect("history.menu_view");
    st_click_at(mv.z + 300.0f, (mv.y + mv.w) * 0.5f);
    st_alt_p();
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, s_shortcut_pause_toggles, "Alt+P after a click into the empty part of the menu bar toggles the pause");
    st_context_destroy(ctx);
}

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    ui_window_set_global_shortcuts(st_global_shortcuts);
    s_shortcut_pause_toggles = 0;
    s_main_runs_shortcuts = false;
    memset(&s_gui, 0, sizeof(s_gui));
    memset(&g_dbg_ui, 0, sizeof(g_dbg_ui));
    memset(&s_core, 0, sizeof(s_core));
    memset(s_mem, 0, sizeof(s_mem));
    s_sp = 0x10E4;
    s_hist_on = false;
    s_hist_n = 0;
    s_cmd_fail = false;
    s_bp_init_calls = s_bp_add_calls = s_mem_write_calls = s_pause_calls = s_disasm_calls = s_reset_calls = 0;
    s_bp_threshold = s_mem_write_addr = 0;
    dbg_stack_panel_test_reset();
    g_emulator.paused = false;
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    ui_change_test_set_time(-1.0);
    if (ImGui::GetCurrentContext()) st_context_destroy(ImGui::GetCurrentContext());
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_trend_takes_last_samples);
    RUN_TEST(test_region_find_and_check);
    RUN_TEST(test_region_suggest);
    RUN_TEST(test_selection_survives_removal);
    RUN_TEST(test_delete_asks_and_clears_selection);
    RUN_TEST(test_selection_cleared_when_removed_elsewhere);
    RUN_TEST(test_add_region_enter);
    RUN_TEST(test_add_region_invalid_name_and_esc);
    RUN_TEST(test_edit_region_overlap_and_rename);
    RUN_TEST(test_add_twice_no_overlap_then_edit);
    RUN_TEST(test_add_overlap_error_before_confirm);
    RUN_TEST(test_reset_watermark);
    RUN_TEST(test_history_toggle);
    RUN_TEST(test_history_state_follows_core);
    RUN_TEST(test_history_empty_when_paused);
    RUN_TEST(test_history_plot_tooltip_font);
    RUN_TEST(test_history_status_right_tooltip);
    RUN_TEST(test_word_edit);
    RUN_TEST(test_word_change_highlight_calm);
    RUN_TEST(test_word_edit_write_highlights);
    RUN_TEST(test_slider_min_row_and_center);
    RUN_TEST(test_breakpoint_sp_minus_256);
    RUN_TEST(test_default_sizes_toolbars_fit);
    RUN_TEST(test_shortcuts_in_tool_window);
    RUN_TEST(test_shortcuts_once_per_frame);
    RUN_TEST(test_shortcuts_blocked_under_tool_menu);
    const int result = UNITY_END();
    return result;
}
