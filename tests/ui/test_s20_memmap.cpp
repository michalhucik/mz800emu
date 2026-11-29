/**
 * @file   test_s20_memmap.cpp
 * @brief  Testy okna Memory Map (krok S20): hodnoty ve sloupci MX jako odkaz bez rámečku.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui; polohy hodnot ve sloupci
 * MX se berou ze značek ui_test_mark() (memmap.mx_<řádek>). Stav MemExt
 * (g_memext) a bankování (g_memory) jsou skutečné globály jádra; zápisy
 * okna do fronty dbgapi nahrazují stuby tohoto souboru.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "hw-generic/memory/memext.h"
#include "mzarch/mz800/gdg/mz800_gdg.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/memmap/memmap_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/* ================================================================
 * Stuby fronty dbgapi (okno jimi mění bankování a DMD)
 * ================================================================ */

/** @brief Počet volání stubů fronty dbgapi (klik do sloupce MX žádné nesmí vyvolat). */
static int s_dbgapi_calls = 0;

bool dbg_ui_memmap_change_map(uint8_t clear_mask, uint8_t set_mask, uint8_t *map_after)
{
    (void)clear_mask;
    (void)set_mask;
    (void)map_after;
    s_dbgapi_calls++;
    return true;
}

bool dbg_ui_memmap_set_dmd(uint8_t dmd)
{
    (void)dmd;
    s_dbgapi_calls++;
    return true;
}

/** @brief Neproporcionální písmo (v aplikaci ho vrací myimgui.cpp). */
ImFont *myimgui_get_monospace_font(void)
{
    return ui_font_mono();
}

/* ================================================================
 * Kontext ImGui a vstup
 * ================================================================ */

/** @brief Testovací kontext ImGui. */
static ImGuiContext *s_ctx = NULL;
/** @brief Stav okna (jako g_gui->showMemoryMapWindow v aplikaci). */
static bool s_open = true;

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace v právě platném měřítku UI.
 * @return Vytvořený kontext (je aktuální).
 */
static ImGuiContext *mm_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; /* jako aplikace (myimgui.cpp) */
    io.DisplaySize = ImVec2(2400.0f, 1600.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/** @brief Zruší kontext z mm_context_create(). */
static void mm_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Okno Memory Map (ImGui), nebo NULL. */
static ImGuiWindow *mm_window(void)
{
    for (ImGuiWindow *w : GImGui->Windows)
        if (strstr(w->Name, "###memmap_window") && !(w->Flags & ImGuiWindowFlags_ChildWindow)) return w;
    return NULL;
}

/** @brief Výška řádku textu základního písma (ImGui::GetTextLineHeight()) změřená v posledním snímku. */
static float s_line_h = 0.0f;
/** @brief Šířka textu titulku "Memory Map - MZ-800" základním písmem změřená v posledním snímku. */
static float s_title_text_w = 0.0f;

/** @brief Jeden snímek s oknem Memory Map; zapíše s_line_h a s_title_text_w. */
static void mm_frame(void)
{
    ImGui::NewFrame();
    s_line_h = ImGui::GetTextLineHeight();
    s_title_text_w = ImGui::CalcTextSize("Memory Map - MZ-800").x;
    if (s_open) memmap_window_render(&s_open);
    ImGui::EndFrame();
}

/** @brief Několik snímků. */
static void mm_frames(int n)
{
    for (int i = 0; i < n; i++) mm_frame();
}

/** @brief Odsune myš mimo okno (jeden snímek). */
static void mm_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    mm_frame();
}

/** @brief Střed obdélníku značky. */
static ImVec2 mm_center(const ImVec4 &r)
{
    return ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
}

/** @brief Klikne levým tlačítkem do bodu (čtyři snímky), pak odsune myš. */
static void mm_click_at(ImVec2 p)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    mm_frame();
    io.AddMouseButtonEvent(0, true);
    mm_frame();
    io.AddMouseButtonEvent(0, false);
    mm_frame();
    mm_frame();
    mm_mouse_away();
}

/** @brief Stiskne a pustí klávesu (dva snímky). */
static void mm_key(ImGuiKey key)
{
    ImGui::GetIO().AddKeyEvent(key, true);
    mm_frame();
    ImGui::GetIO().AddKeyEvent(key, false);
    mm_frame();
}

/** @brief MemExt Luftner připojený, mapa řádku i = banka i (hodnota MX řádku 2 je "02"). */
static void mm_memext_luftner(void)
{
    g_memext.connection = MEMEXT_CONNECTION_YES;
    g_memext.type = MEMEXT_TYPE_LUFTNER;
    for (int i = 0; i < 16; i++) g_memext.map[i] = (uint32_t)i;
}

/** @brief Měřítka UI ověřovaná testem (monitor, ruční procenta), jako testy S19. */
static const struct {
    float monitor; /**< měřítko monitoru */
    int percent;   /**< ruční měřítko v procentech */
} k_scales[] = {{1.0f, 100}, {1.75f, 100}, {1.0f, 75}, {1.75f, 150}};

/**
 * @brief Stav okna jako v aplikaci po čisté instalaci: kompaktní režim, DMD v režimu MZ-700 (jako prohlídka oken).
 *
 * Kompaktní režim je nejužší rozvržení okna; na něm se ověřuje, že se
 * titulek vejde.
 */
static void mm_app_defaults(void)
{
    g_memmap_window.compact_mode = true;
    g_memmap_window.layout_dirty = false;
    g_gdg.regDMD = 0x08;
}

/** @brief Zruší kontext a vytvoří nový v měřítku k_scales[index]; okno otevřené. */
static void mm_restart(int index)
{
    mm_context_destroy(s_ctx);
    ui_scale_set_monitor(k_scales[index].monitor);
    ui_scale_set_user_percent(k_scales[index].percent);
    s_ctx = mm_context_create();
    s_open = true;
    s_gui.showMemextMapWindow = false;
    mm_app_defaults();
}

void setUp(void)
{
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_ctx = mm_context_create();
    s_open = true;
    s_gui.showMemextMapWindow = false;
    s_dbgapi_calls = 0;
    mm_memext_luftner();
    mm_app_defaults();
}

void tearDown(void)
{
    mm_context_destroy(s_ctx);
    s_ctx = NULL;
    g_memext.connection = MEMEXT_CONNECTION_NO;
}

/* ================================================================
 * Testy
 * ================================================================ */

/**
 * @brief S20: řádek tabulky je vysoký jako řádek textu; hodnota MX je odkaz vysoký jako text, bez rámečku.
 *
 * Dřív tlačítko s rámečkem (FramePadding) zvyšovalo každý řádek s hodnotou
 * MX a lichý řádek PEHU měl výplň Dummy stejně vysokou. Rozestup řádků
 * se rovná výšce řádku textu a okrajům buňky (CellPadding.y nahoře
 * a dole), u Luftner i PEHU; výška okna je stejná jako s odpojeným MemExt.
 * Čtyři měřítka.
 */
static void test_s20_mx_row_height(void)
{
    for (int s = 0; s < (int)(sizeof(k_scales) / sizeof(k_scales[0])); s++) {
        mm_restart(s);
        char msg[128];
        mm_memext_luftner();
        mm_frames(4);
        ImGuiWindow *w = mm_window();
        TEST_ASSERT_NOT_NULL(w);
        const float line_h = s_line_h;
        const float pitch_want = line_h + 2.0f * ImGui::GetStyle().CellPadding.y;
        const ImVec4 r0 = ui_test_rect("memmap.mx_0");
        const ImVec4 r1 = ui_test_rect("memmap.mx_1");
        const ImVec4 r15 = ui_test_rect("memmap.mx_15");
        snprintf(msg, sizeof(msg), "scale %.3f: link height %.2f, text line %.2f, row pitch %.2f, wanted %.2f", ui_scale_get(),
                 r0.w - r0.y, line_h, r1.y - r0.y, pitch_want);
        printf("S20 %s\n", msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, line_h, r0.w - r0.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, pitch_want, r1.y - r0.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, 15.0f * pitch_want, r15.y - r0.y, msg);
        const float h_luftner = w->Size.y;

        /* užší sloupec MX nesmí okno zúžit pod titulek (titulek se pak zkracuje výpustkou); místo pro text titulku
         * podle RenderWindowTitleBarContents() v ImGui: okraje FramePadding.x, zavírací tlačítko (FontSize) a dvakrát
         * ItemInnerSpacing.x. Okno je v kompaktním režimu (nejužší rozvržení, výchozí po instalaci) */
        const ImGuiStyle &st = ImGui::GetStyle();
        const float title_need = s_title_text_w + 2.0f * st.FramePadding.x + s_line_h + 2.0f * st.ItemInnerSpacing.x;
        snprintf(msg, sizeof(msg), "scale %.3f: compact window width %.1f, title needs %.1f", ui_scale_get(), w->Size.x, title_need);
        printf("S20 %s\n", msg);
        TEST_ASSERT_TRUE_MESSAGE(w->Size.x >= title_need - 0.5f, msg);
        /* normální režim (širší sloupec Banking): rozestup stejný */
        g_memmap_window.compact_mode = false;
        g_memmap_window.layout_dirty = true;
        mm_frames(4);
        const float w_normal = w->Size.x;
        mm_frames(8);
        snprintf(msg, sizeof(msg), "scale %.3f: normal window width %.1f, after 8 more frames %.1f, row pitch %.2f", ui_scale_get(),
                 w_normal, w->Size.x, ui_test_rect("memmap.mx_1").y - ui_test_rect("memmap.mx_0").y);
        printf("S20 %s\n", msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, w_normal, w->Size.x, msg); /* šířka ustálená, rozšíření MX nekmitá */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, pitch_want, ui_test_rect("memmap.mx_1").y - ui_test_rect("memmap.mx_0").y, msg);

        /* PEHU: hodnota jen na sudém řádku, lichý řádek bez výplně, stejný rozestup */
        g_memext.type = MEMEXT_TYPE_PEHU;
        g_memmap_window.layout_dirty = true; /* okno se přizpůsobí obsahu jako po přepnutí compact */
        mm_frames(4);
        const ImVec4 p0 = ui_test_rect("memmap.mx_0");
        const ImVec4 p2 = ui_test_rect("memmap.mx_2");
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, 2.0f * pitch_want, p2.y - p0.y, msg);
        const float h_pehu = w->Size.y;

        /* odpojený MemExt: jen text "--"; okno stejně vysoké */
        g_memext.connection = MEMEXT_CONNECTION_NO;
        g_memmap_window.layout_dirty = true;
        mm_frames(4);
        const float h_off = w->Size.y;
        snprintf(msg, sizeof(msg), "scale %.3f: window height Luftner %.1f, PEHU %.1f, disconnected %.1f", ui_scale_get(),
                 h_luftner, h_pehu, h_off);
        printf("S20 %s\n", msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, h_off, h_luftner, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, h_off, h_pehu, msg);
        g_memext.connection = MEMEXT_CONNECTION_YES;
        g_memext.type = MEMEXT_TYPE_LUFTNER;
    }
}

/**
 * @brief S20: klik na hodnotu MX otevře okno MemExt Map Settings; pod myší podtržení, kurzor ruky a bublina; klávesa Enter a mezerník.
 *
 * Klik mapu nemění (žádný příkaz fronty dbgapi). Bublina je ve sdílené
 * bublině (ui_tooltip_show()), text "MemExt page 0x02 - open MemExt map
 * settings". Odkaz s fokusem navigace se aktivuje klávesou Enter i mezerníkem.
 */
static void test_s20_mx_link_opens_settings(void)
{
    mm_frames(4);
    const ImVec4 r = ui_test_rect("memmap.mx_2");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "memmap.mx_2");

    /* pod myší: podtržení, kurzor ruky, bublina */
    const ImVec4 before = ui_link_test_underlined_rect();
    TEST_ASSERT_TRUE_MESSAGE(before.z <= before.x, "no link is underlined without the mouse");
    ImGui::GetIO().AddMousePosEvent(mm_center(r).x, mm_center(r).y);
    mm_frames(2);
    const ImVec4 u = ui_link_test_underlined_rect();
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, r.x, u.x, "the hovered value is underlined");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, r.y, u.y, "the hovered value is underlined");
    TEST_ASSERT_EQUAL_INT_MESSAGE(ImGuiMouseCursor_Hand, ImGui::GetMouseCursor(), "hand cursor over the value");
    const ImGuiID link_id = GImGui->HoveredId;
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, link_id, "the value is an item under the mouse");
    mm_frames(40); /* zpoždění bubliny */
    ImGuiWindow *tip = NULL;
    for (ImGuiWindow *w : GImGui->Windows)
        if ((w->Flags & ImGuiWindowFlags_Tooltip) && w->Active) tip = w;
    TEST_ASSERT_NOT_NULL_MESSAGE(tip, "a tooltip over the value");
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showMemextMapWindow, "hover alone does not open the settings");

    /* klik */
    mm_click_at(mm_center(r));
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showMemextMapWindow, "a click on the value opens MemExt Map Settings");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_dbgapi_calls, "the click does not change the map");
    const ImVec4 gone = ui_link_test_underlined_rect();
    TEST_ASSERT_TRUE_MESSAGE(gone.z <= gone.x, "no underline after the mouse left");

    /* klávesnice: odkaz s fokusem navigace, Enter a mezerník */
    const ImGuiKey keys[] = {ImGuiKey_Enter, ImGuiKey_Space};
    for (ImGuiKey k : keys) {
        s_gui.showMemextMapWindow = false;
        ImGuiWindow *w = mm_window();
        TEST_ASSERT_NOT_NULL(w);
        ImGui::FocusWindow(w);
        ImGui::SetFocusID(link_id, w);
        GImGui->NavCursorVisible = true;
        mm_frame();
        TEST_ASSERT_EQUAL_UINT_MESSAGE(link_id, GImGui->NavId, "the value has the navigation focus");
        mm_key(k);
        mm_frame();
        TEST_ASSERT_TRUE_MESSAGE(s_gui.showMemextMapWindow, k == ImGuiKey_Enter ? "Enter opens MemExt Map Settings"
                                                                                : "Space opens MemExt Map Settings");
    }
}

/**
 * @brief S20: s odpojeným MemExt je ve sloupci MX "--" bez reakce: klik nic neotevře, žádné podtržení ani kurzor ruky.
 */
static void test_s20_mx_disconnected_inert(void)
{
    mm_frames(4);
    const ImVec4 r = ui_test_rect("memmap.mx_2"); /* místo hodnoty z doby, kdy byl MemExt připojený */
    g_memext.connection = MEMEXT_CONNECTION_NO;
    g_memmap_window.layout_dirty = true;
    mm_frames(4);
    ImGui::GetIO().AddMousePosEvent(mm_center(r).x, mm_center(r).y);
    mm_frames(2);
    const ImVec4 u = ui_link_test_underlined_rect();
    TEST_ASSERT_TRUE_MESSAGE(u.z <= u.x, "no underline over --");
    TEST_ASSERT_NOT_EQUAL_MESSAGE(ImGuiMouseCursor_Hand, ImGui::GetMouseCursor(), "no hand cursor over --");
    mm_click_at(mm_center(r));
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showMemextMapWindow, "a click on -- opens nothing");
}

/**
 * @brief S21: "--" s odpojeným MemExt je ztlumenou barvou (ImGuiCol_TextDisabled), ne barvou běžného textu ani odkazu.
 *
 * Barvu bere z vrcholů seznamu kreslení okna (i jeho podřízených oken)
 * uvnitř obdélníku značky memmap.mx_2: všechny vrcholy s nenulovou
 * průhledností tam patří písmenům "--".
 */
static void test_s21_mx_disconnected_muted(void)
{
    mm_frames(4); /* nejdřív s MemExt: značka memmap.mx_2 existuje v každém případě */
    g_memext.connection = MEMEXT_CONNECTION_NO;
    g_memmap_window.layout_dirty = true;
    mm_mouse_away();
    mm_frames(4);
    const ImVec4 r = ui_test_rect("memmap.mx_2");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "memmap.mx_2");
    const ImU32 muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    TEST_ASSERT_NOT_EQUAL_MESSAGE(ImGui::GetColorU32(ImGuiCol_Text), muted, "the theme has a muted text color");
    int glyph_vtx = 0, wrong = 0;
    ImU32 wrong_col = 0;
    for (ImGuiWindow *w : GImGui->Windows) {
        if (!strstr(w->Name, "memmap_window") || !w->DrawList) continue;
        for (const ImDrawVert &v : w->DrawList->VtxBuffer) {
            if (v.pos.x < r.x || v.pos.x > r.z || v.pos.y < r.y || v.pos.y > r.w) continue;
            if ((v.col & IM_COL32_A_MASK) == 0) continue;
            glyph_vtx++;
            if (v.col != muted) {
                wrong++;
                wrong_col = v.col;
            }
        }
    }
    char msg[160];
    snprintf(msg, sizeof(msg), "-- is drawn in the cell (%d vertices)", glyph_vtx);
    TEST_ASSERT_TRUE_MESSAGE(glyph_vtx >= 4, msg);
    snprintf(msg, sizeof(msg), "-- uses ImGuiCol_TextDisabled 0x%08X: %d of %d vertices have 0x%08X", (unsigned)muted, wrong, glyph_vtx,
             (unsigned)wrong_col);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, wrong, msg);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_s20_mx_row_height);
    RUN_TEST(test_s20_mx_link_opens_settings);
    RUN_TEST(test_s20_mx_disconnected_inert);
    RUN_TEST(test_s21_mx_disconnected_muted);
    return UNITY_END();
}
