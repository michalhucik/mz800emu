/**
 * @file   test_uikit_table.cpp
 * @brief  Testy sdílených prvků tabulkových nástrojů (src/ui-imgui/uikit/ui_table_tool).
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení
 * (ut_context_create()). Geometrie se čte z testovacích funkcí prvků
 * (ui_table_tool_test_*()) a z obdélníků položek ImGui; myš a klávesy se
 * vkládají do fronty událostí ImGui. Písma se berou z MZTEST_UI_RES_DIR;
 * bez nich testy běží s vestavěným písmem.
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

#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

extern "C" {
#include "unity.h"
}

/** @brief Šířka testovacího okna v logických px, když ji test nezadá. */
#define UT_WIN_W 640.0f

/** @brief Dvojice složek měřítka UI, ve kterých se geometrie ověřuje. */
static const struct {
    float monitor; /**< měřítko monitoru */
    int percent;   /**< ruční měřítko v procentech */
} k_scales[] = {{1.0f, 100}, {1.75f, 100}, {1.0f, 75}, {1.75f, 150}};

/** @brief Počet položek k_scales. */
#define UT_SCALE_COUNT ((int)(sizeof(k_scales) / sizeof(k_scales[0])))

/** @brief Šířka okna příštích snímků ut_frame() v logických px. */
static float s_win_w = UT_WIN_W;

static void ut_context_destroy(ImGuiContext *ctx);

/** @brief Příprava před testem (rozhraní Unity): měřítko UI 1,0 a výchozí šířka okna. */
void setUp(void)
{
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_win_w = UT_WIN_W;
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) ut_context_destroy(ImGui::GetCurrentContext());
}

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @return Vytvořený kontext (je aktuální); ruší ho ut_context_destroy().
 */
static ImGuiContext *ut_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(4000.0f, 3000.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z ut_context_create().
 * @param ctx Kontext; textury atlasu se označí za zrušené (renderer neexistuje).
 */
static void ut_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/**
 * @brief Nastaví měřítko UI a přenese ho do ImGui.
 * @param index Index do k_scales.
 * @pre Mimo snímek ImGui.
 */
static void ut_set_scale(int index)
{
    ui_scale_set_monitor(k_scales[index].monitor);
    ui_scale_set_user_percent(k_scales[index].percent);
    ui_scale_apply_to_imgui();
}

/**
 * @brief Jeden snímek s testovacím oknem šířky s_win_w, jehož obsah kreslí @p draw.
 * @param draw Funkce bez parametrů volaná uvnitř okna.
 */
template <typename F> static void ut_frame(F draw)
{
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(20.0f, 20.0f));
    ImGui::SetNextWindowSize(ImVec2(ui_px(s_win_w), ui_px(480.0f)));
    ImGui::Begin("Table###ut_win", NULL, ImGuiWindowFlags_NoSavedSettings);
    draw();
    ImGui::End();
    ImGui::EndFrame();
}

/**
 * @brief Klikne levým tlačítkem na bod (čtyři snímky).
 * @param p    Bod v souřadnicích obrazovky.
 * @param draw Obsah okna jako u ut_frame().
 */
template <typename F> static void ut_click(ImVec2 p, F draw)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    ut_frame(draw);
    io.AddMouseButtonEvent(0, true);
    ut_frame(draw);
    io.AddMouseButtonEvent(0, false);
    ut_frame(draw);
    ut_frame(draw);
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key  Klávesa.
 * @param draw Obsah okna jako u ut_frame().
 */
template <typename F> static void ut_key(ImGuiKey key, F draw)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    ut_frame(draw);
    io.AddKeyEvent(key, false);
    ut_frame(draw);
}

/** @brief Převede čtveřici (x0, y0, x1, y1) na obdélník. */
static ImRect ut_rect4(const ImVec4 &v)
{
    return ImRect(v.x, v.y, v.z, v.w);
}

/** @brief Obdélník poslední položky ImGui. */
static ImRect ut_item_rect(void)
{
    return ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
}

/** @brief Hledání podřetězce: velikost písmen, písmena s diakritikou, prázdná jehla. */
static void test_filter_match(void)
{
    TEST_ASSERT_TRUE(ui_filter_match("", "anything"));
    TEST_ASSERT_TRUE(ui_filter_match(NULL, "anything"));
    TEST_ASSERT_TRUE(ui_filter_match("", NULL));
    TEST_ASSERT_FALSE(ui_filter_match("a", NULL));
    TEST_ASSERT_TRUE(ui_filter_match("LOOP", "main_loop"));
    TEST_ASSERT_TRUE(ui_filter_match("loop", "MAIN_LOOP"));
    TEST_ASSERT_TRUE(ui_filter_match("in_l", "main_loop"));
    TEST_ASSERT_FALSE(ui_filter_match("loops", "main_loop"));
    TEST_ASSERT_FALSE(ui_filter_match("main_loop_longer", "main_loop"));
    /* písmena s diakritikou se srovnávají bez ohledu na velikost */
    TEST_ASSERT_TRUE(ui_filter_match("\xC5\xBDLU\xC5\xA4", "p\xC5\x99\xC3\xADli\xC5\xA1 \xC5\xBElu\xC5\xA5ou\xC4\x8Dk\xC3\xBD"));
    TEST_ASSERT_TRUE(ui_filter_match("\xC5\xBElu\xC5\xA5", "\xC5\xBDLU\xC5\xA4OU\xC4\x8CK\xC3\x9D"));
    /* diakritika se nezanedbává */
    TEST_ASSERT_FALSE(ui_filter_match("zlut", "\xC5\xBElu\xC5\xA5ou\xC4\x8Dk\xC3\xBD"));
    /* ASCII jehla v textu s diakritikou */
    TEST_ASSERT_TRUE(ui_filter_match("OU", "\xC5\xBElu\xC5\xA5ou\xC4\x8Dk\xC3\xBD"));
}

/** @brief Filtr: pole má zadanou šířku a výšku prvku, počet leží uvnitř pole u pravé hrany; čtyři měřítka. */
static void test_filter_field_geometry(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        char buf[64] = "";
        ImRect item;
        auto draw = [&]() {
            ui_filter_field("flt", buf, sizeof(buf), "Filter by name or comment", 5, 1482, 240.0f);
            item = ut_item_rect();
        };
        ut_frame(draw);
        ut_frame(draw);
        ImVec4 f4, c4;
        ui_table_tool_test_filter_rects(&f4, &c4);
        const ImRect field = ut_rect4(f4), count = ut_rect4(c4);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(240.0f), field.GetWidth(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, ui_px(UI_CONTROL_H), field.GetHeight(), msg);
        /* poslední položka je celé pole */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, field.GetWidth(), item.GetWidth(), msg);
        /* počet má nenulovou šířku, leží uvnitř pole a končí u jeho pravé hrany */
        TEST_ASSERT_TRUE_MESSAGE(count.GetWidth() > 1.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(count.Min.y >= field.Min.y && count.Max.y <= field.Max.y, msg);
        TEST_ASSERT_TRUE_MESSAGE(count.Max.x <= field.Max.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(field.Max.x - count.Max.x <= ui_px(UI_BUTTON_PAD_X) + 1.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(count.Min.x > field.GetCenter().x, msg);
    }
    ut_context_destroy(ctx);
}

/** @brief Třístavové "vybrat vše": kreslený stav podle počtů a návratová hodnota po kliknutí. */
static void test_select_all_tristate(void)
{
    ImGuiContext *ctx = ut_context_create();
    static const struct {
        size_t selected, total;
        int state;  /**< očekávaný kreslený stav */
        int result; /**< očekávaná návratová hodnota po kliknutí */
    } k_cases[] = {{0, 5, 0, 1}, {2, 5, 1, 1}, {5, 5, 2, 0}, {0, 0, 0, -1}};
    for (int i = 0; i < (int)(sizeof(k_cases) / sizeof(k_cases[0])); i++) {
        char msg[64];
        snprintf(msg, sizeof(msg), "case %d", i);
        int last = -1, hits = 0;
        auto draw = [&]() {
            const int r = ui_select_all_header("selall", k_cases[i].selected, k_cases[i].total);
            if (r >= 0) {
                last = r;
                hits++;
            }
        };
        ut_frame(draw);
        ut_frame(draw);
        ImVec4 r4;
        TEST_ASSERT_EQUAL_INT_MESSAGE(k_cases[i].state, ui_table_tool_test_select_all(&r4), msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, last, msg);
        const ImRect r = ut_rect4(r4);
        TEST_ASSERT_TRUE_MESSAGE(r.GetWidth() >= ui_px(UI_CHECKBOX_SIZE) - 0.5f, msg);
        ut_click(r.GetCenter(), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(k_cases[i].result, last, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(k_cases[i].result >= 0 ? 1 : 0, hits, msg);
        /* ukazatel pryč, aby další případ nezačínal nad prvkem */
        ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
        ut_frame(draw);
    }
    ut_context_destroy(ctx);
}

/**
 * @brief Nástrojová lišta: pravá skupina končí na pravém okraji obsahu; v úzkém okně se nejdřív zúží na ikony
 *        a nikdy nepřekryje levou skupinu.
 */
static void test_toolbar_right_alignment(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        char buf[32] = "";
        ImRect left_last, right_first, right_last;
        float content_max_x = 0.0f;
        auto draw = [&]() {
            content_max_x = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            ui_toolbar_begin("tb");
            ui_toolbar_button("Add##tb_add", ICON_LC_PLUS, true, "Add a row.");
            ui_filter_field("flt", buf, sizeof(buf), "Filter", 0, 0, 200.0f);
            left_last = ut_item_rect();
            ui_toolbar_right();
            ui_toolbar_text("2 selected");
            right_first = ut_item_rect();
            ui_toolbar_button("Set 0##tb_set0", NULL, true, NULL);
            ui_toolbar_button("Delete##tb_del", ICON_LC_TRASH_2, true, "Delete selected rows.");
            right_last = ut_item_rect();
            ui_toolbar_end();
        };

        /* široké okno: plné popisky, pravá skupina u pravého okraje, všechny prvky v jedné řadě */
        s_win_w = 760.0f;
        for (int i = 0; i < 3; i++) ut_frame(draw);
        TEST_ASSERT_FALSE_MESSAGE(ui_table_tool_test_toolbar_compact(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, content_max_x, right_last.Max.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(right_first.Min.x >= left_last.Max.x + ui_px(UI_TOOLBAR_GROUP_GAP) - 1.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, left_last.Min.y, right_last.Min.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, ui_px(UI_CONTROL_H), right_last.GetHeight(), msg);
        const float full_delete_w = right_last.GetWidth();

        /* užší okno: tlačítko s ikonou se zúží na ikonu, skupina dál končí na pravém okraji */
        s_win_w = 480.0f;
        for (int i = 0; i < 4; i++) ut_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(ui_table_tool_test_toolbar_compact(), msg);
        TEST_ASSERT_TRUE_MESSAGE(right_last.GetWidth() < full_delete_w - 1.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, content_max_x, right_last.Max.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(right_first.Min.x >= left_last.Max.x + ui_px(UI_TOOLBAR_GROUP_GAP) - 1.0f, msg);

        /* velmi úzké okno: pravá skupina přeteče za okraj, levou nepřekryje */
        s_win_w = 300.0f;
        for (int i = 0; i < 4; i++) ut_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(right_first.Min.x >= left_last.Max.x + ui_px(UI_TOOLBAR_GROUP_GAP) - 1.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(right_last.Max.x > content_max_x, msg);

        /* zpět na široké: popisky se vrátí */
        s_win_w = 760.0f;
        for (int i = 0; i < 4; i++) ut_frame(draw);
        TEST_ASSERT_FALSE_MESSAGE(ui_table_tool_test_toolbar_compact(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, full_delete_w, right_last.GetWidth(), msg);
    }
    ut_context_destroy(ctx);
}

/** @brief Prázdný stav: blok je vodorovně i svisle uprostřed zbylé plochy a tlačítko hlásí stisk. */
static void test_empty_state_centered(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        int pressed = 0;
        ImRect button;
        auto draw = [&]() {
            ImGui::TextUnformatted("toolbar stand-in");
            if (ui_empty_state(ICON_LC_BOOKMARK, "No bookmarks yet", "Add one here, or from the disassembly with a right-click.",
                               "Add Bookmark##ut_empty_add"))
                pressed++;
            button = ut_item_rect();
        };
        ut_frame(draw);
        ut_frame(draw);
        ImVec4 b4, a4;
        ui_table_tool_test_empty_rects(&b4, &a4);
        const ImRect block = ut_rect4(b4), area = ut_rect4(a4);
        TEST_ASSERT_TRUE_MESSAGE(block.GetWidth() > 10.0f && block.GetHeight() > ui_px(UI_EMPTY_ICON), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.5f, area.GetCenter().x, block.GetCenter().x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.5f, area.GetCenter().y, block.GetCenter().y, msg);
        TEST_ASSERT_TRUE_MESSAGE(area.Contains(block), msg);
        /* tlačítko je poslední položka, leží v bloku a je vodorovně na středu */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.5f, area.GetCenter().x, button.GetCenter().x, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, pressed, msg);
        ut_click(button.GetCenter(), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, pressed, msg);
        ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
        ut_frame(draw);
    }
    ut_context_destroy(ctx);
}

/**
 * @brief Enter a Esc, které vyřídily potvrzovací modál, nedostane hlavní tlačítko ani Esc okna pod ním.
 *
 * Okno kreslí dotaz a za ním vlastní patičku s hlavním tlačítkem (pořadí,
 * ve kterém okno po zavření dotazu dostane fokus ještě v témže snímku), a
 * před dotazem i za ním se ptá na Esc (ui_window_escape_pressed() a holé
 * ImGui::IsKeyPressed()).
 */
static void test_confirm_modal_keys_not_seen_below(void)
{
    ImGuiContext *ctx = ut_context_create();
    bool open = false;
    bool destructive = true;
    int results = 0, footer_presses = 0, esc_after = 0, enter_after = 0;
    auto draw = [&]() {
        if (ui_confirm_modal("ut_confirm_keys", &open, "Delete rows?", "Delete 3 selected rows?", "Delete##ut_keys_yes", destructive) >= 0) results++;
        if (open && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) enter_after++;
        const bool esc_seen = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        const char *labels[2] = {"Cancel##ut_keys_cancel", "OK##ut_keys_ok"};
        ui_dialog_footer_begin(NULL, labels, 2);
        (void)ui_dialog_footer_button(labels[0], UI_BUTTON_DEFAULT);
        if (ui_dialog_footer_button(labels[1], UI_BUTTON_PRIMARY)) footer_presses++;
        ui_dialog_footer_end();
        if (esc_seen) esc_after++;
    };
    for (int i = 0; i < 3; i++) ut_frame(draw);

    /* bez dotazu Enter patří patičce okna */
    ut_key(ImGuiKey_Enter, draw);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, footer_presses, "without a question Enter must press the primary button");

    /* Enter v dotazu s nevratnou akcí: nepotvrdí a patička okna ho nedostane */
    open = true;
    for (int i = 0; i < 3; i++) ut_frame(draw);
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    ut_key(ImGuiKey_Enter, draw);
    ut_frame(draw);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, results, "Enter must not confirm a destructive question");
    TEST_ASSERT_TRUE(open);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, footer_presses, "Enter in the question must not press the primary button below it");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, enter_after, "Enter in the question must not be seen by the window below it");

    /* Enter v dotazu bez nevratné akce: potvrdí, patička okna ho nedostane */
    destructive = false;
    ut_frame(draw);
    ut_key(ImGuiKey_Enter, draw);
    ut_frame(draw);
    TEST_ASSERT_EQUAL_INT(1, results);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, footer_presses, "Enter that confirmed the question must not press the primary button below it");
    destructive = true;

    /* Esc v dotazu: dotaz zruší, kód okna za dotazem Esc nevidí */
    open = true;
    for (int i = 0; i < 3; i++) ut_frame(draw);
    ut_key(ImGuiKey_Escape, draw);
    ut_frame(draw);
    TEST_ASSERT_EQUAL_INT(2, results);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, esc_after, "Esc that cancelled the question must not be seen by the window below it");
    ut_context_destroy(ctx);
}

/**
 * @brief Řádky textu potvrzovacího modálu mají běžné řádkování textu (krok 13-0, zkoušky po S10).
 *
 * Text o třech řádcích (dva "\n") musí modál zvýšit proti jednořádkovému
 * právě o dvě výšky řádku písma, jako víceřádkový text ImGui. Dřív kreslil
 * ut_text_wrapped_at_spaces() každý řádek jako samostatnou položku s mezerou
 * položek (ItemSpacing.y) a modál byl o dvě mezery vyšší. Ověřuje se při
 * měřítku 1,0 a 1,75; mezera za posledním řádkem (před tlačítky) zůstává,
 * takže jednořádkový modál má výšku jako dřív.
 */
static void test_confirm_modal_line_height(void)
{
    ImGuiContext *ctx = ut_context_create();
    static const char *const texts[2] = {
        "Delete 3 selected rows?",
        "Delete 3 selected rows?\nThe rows cannot be restored.\nContinue?",
    };
    for (int si = 0; si < 2; si++) {
        ut_set_scale(si);
        float h[2] = {0.0f, 0.0f};
        float line_h = 0.0f;
        for (int t = 0; t < 2; t++) {
            bool open = true;
            auto draw = [&]() {
                line_h = ImGui::GetTextLineHeight();
                (void)ui_confirm_modal("ut_lh", &open, "Delete rows?", texts[t], "Delete##ut_lh_yes", true);
            };
            for (int i = 0; i < 4; i++) ut_frame(draw);
            ImGuiWindow *w = ImGui::FindWindowByName("###ut_lh");
            TEST_ASSERT_NOT_NULL_MESSAGE(w, "the confirmation modal must be open");
            h[t] = w->Size.y;
            ut_key(ImGuiKey_Escape, draw);
            ut_frame(draw);
            TEST_ASSERT_FALSE(open);
        }
        char msg[160];
        snprintf(msg, sizeof(msg), "scale %d: three lines must add two text line heights (2 x %.1f), got %.1f", si, line_h,
                 h[1] - h[0]);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, 2.0f * line_h, h[1] - h[0], msg);
    }
    ut_context_destroy(ctx);
}

/** @brief Potvrzovací modál: zavřený a čekající vrací -1, Enter potvrdí (1), Esc zruší (0); *open se vynuluje. */
static void test_confirm_modal_result(void)
{
    ImGuiContext *ctx = ut_context_create();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    bool open = false;
    int last = -1, results = 0;
    auto draw = [&]() {
        const int r = ui_confirm_modal("ut_confirm", &open, "Delete rows?", "Delete 3 selected rows?", "Delete##ut_confirm_yes", true);
        if (r >= 0) {
            last = r;
            results++;
        }
    };
    /* zavřený modál nic nehlásí */
    ut_frame(draw);
    ut_frame(draw);
    TEST_ASSERT_EQUAL_INT(0, results);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));

    /* otevřený čeká */
    open = true;
    for (int i = 0; i < 3; i++) ut_frame(draw);
    TEST_ASSERT_EQUAL_INT(0, results);
    TEST_ASSERT_TRUE(open);
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));

    /* Enter nevratnou akci nepotvrdí */
    ut_key(ImGuiKey_Enter, draw);
    ut_frame(draw);
    TEST_ASSERT_EQUAL_INT(0, results);
    TEST_ASSERT_TRUE(open);

    /* Tab na Cancel a na Delete, Enter na zaměřeném tlačítku potvrdí */
    for (int i = 0; i < 3 && results == 0; i++) {
        ut_key(ImGuiKey_Tab, draw);
        const ImVec4 ok = ui_test_rect("ui.modal_ok");
        const ImRect nav = GImGui->NavWindow ? ImGui::WindowRectRelToAbs(GImGui->NavWindow, GImGui->NavWindow->NavRectRel[GImGui->NavLayer]) : ImRect();
        if (fabsf(nav.Min.x - ok.x) > 1.0f) continue;
        ut_key(ImGuiKey_Enter, draw);
        ut_frame(draw);
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, results, "Enter with the keyboard focus on the red button must confirm");
    TEST_ASSERT_EQUAL_INT(1, last);
    TEST_ASSERT_FALSE(open);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));

    /* Esc zruší */
    open = true;
    for (int i = 0; i < 3; i++) ut_frame(draw);
    ut_key(ImGuiKey_Escape, draw);
    ut_frame(draw);
    TEST_ASSERT_EQUAL_INT(2, results);
    TEST_ASSERT_EQUAL_INT(0, last);
    TEST_ASSERT_FALSE(open);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    ut_context_destroy(ctx);
}

/** @brief Buňka tabulky nástroje hlásí dvojklik (dva kliky krátce po sobě), jeden klik ne. */
static void test_cell_double_click(void)
{
    ImGuiContext *ctx = ut_context_create();
    int doubles = 0, doubles2 = 0;
    ImRect cell, cell2;
    auto draw = [&]() {
        if (!ui_tool_table_begin("##ut_table", 2, ImGuiTableFlags_NoSavedSettings)) return;
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, ui_px(80.0f));
        ui_tool_table_headers();
        ui_tool_table_row(false);
        bool dbl = false;
        ui_tool_cell_text("##name", "main_loop", UI_COL_TEXT, true, false, &dbl);
        cell = ut_item_rect();
        if (dbl) doubles++;
        /* druhý řádek: buňka za jiným prvkem na stejném řádku (značka původu před jménem) */
        ui_tool_table_row(false);
        ImGui::Dummy(ImVec2(ui_px(10.0f), ui_px(UI_TOOL_ROW_H)));
        ImGui::SameLine(0.0f, ui_px(4.0f));
        bool dbl2 = false;
        ui_tool_cell_text("##name2", "after_badge", UI_COL_TEXT, false, false, &dbl2);
        cell2 = ut_item_rect();
        if (dbl2) doubles2++;
        ui_tool_table_end();
    };
    ut_frame(draw);
    ut_frame(draw);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, ui_px(UI_TOOL_ROW_H), cell.GetHeight());
    ut_click(cell.GetCenter(), draw);
    TEST_ASSERT_EQUAL_INT(0, doubles);
    /* pauza delší než doba dvojkliku, pak dva kliky po sobě */
    ImGui::GetIO().DeltaTime = 1.0f;
    ut_frame(draw);
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ut_click(cell.GetCenter(), draw);
    ut_click(cell.GetCenter(), draw);
    TEST_ASSERT_EQUAL_INT(1, doubles);
    ImGui::GetIO().DeltaTime = 1.0f;
    ut_frame(draw);
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ut_click(cell2.GetCenter(), draw);
    ut_click(cell2.GetCenter(), draw);
    TEST_ASSERT_EQUAL_INT(1, doubles2);
    TEST_ASSERT_EQUAL_INT(1, doubles);
    ut_context_destroy(ctx);
}

/**
 * @brief Follow: zapnutý drží tabulku na konci i s novými řádky, odrolování nahoru ho vypne, stisk ho zapne
 *        a tabulka skočí na konec; zkrácení obsahu ho nevypne.
 */
static void test_follow_scroll_up_disables(void)
{
    ImGuiContext *ctx = ut_context_create();
    ImGuiIO &io = ImGui::GetIO();
    bool follow = true;
    int rows = 200, toggles = 0;
    ImGuiWindow *inner = NULL;
    ImRect toggle;
    auto draw = [&]() {
        ui_toolbar_begin("tb");
        if (ui_follow_toggle(&follow)) toggles++;
        toggle = ut_item_rect();
        ui_toolbar_end();
        if (!ui_tool_table_begin("##ut_log", 1, ImGuiTableFlags_NoSavedSettings)) return;
        ImGui::TableSetupColumn("Entry", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ui_tool_table_headers();
        ImGuiListClipper clip;
        clip.Begin(rows, ui_px(UI_TOOL_ROW_H));
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
                char text[32];
                snprintf(text, sizeof(text), "entry %d", i);
                ImGui::PushID(i);
                ui_tool_table_row(false);
                ui_tool_cell_text("##c", text, UI_COL_TEXT, true, false, NULL);
                ImGui::PopID();
            }
        }
        ui_follow_apply(&follow);
        inner = ImGui::GetCurrentWindow();
        ui_tool_table_end();
    };
    auto frames = [&](int n) {
        for (int i = 0; i < n; i++) ut_frame(draw);
    };

    /* zapnutý přepínač drží tabulku na konci */
    frames(4);
    TEST_ASSERT_NOT_NULL(inner);
    TEST_ASSERT_TRUE_MESSAGE(inner->ScrollMax.y > ui_px(UI_TOOL_ROW_H), "the table must be scrollable");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "Follow must keep the table at the end");

    /* nové řádky: stále na konci */
    rows += 50;
    frames(4);
    TEST_ASSERT_TRUE(follow);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "new rows must keep the table at the end");

    /* odrolování kolečkem nahoru přepínač vypne */
    const ImRect area = inner->InnerRect;
    io.AddMousePosEvent(area.GetCenter().x, area.GetCenter().y);
    frames(2);
    io.AddMouseWheelEvent(0.0f, 3.0f);
    frames(3);
    TEST_ASSERT_FALSE_MESSAGE(follow, "scrolling up must switch Follow off");
    TEST_ASSERT_TRUE_MESSAGE(inner->Scroll.y < inner->ScrollMax.y - 1.0f, "the table must stay where the user scrolled");
    TEST_ASSERT_EQUAL_INT(0, toggles);

    /* nové řádky při vypnutém přepínači posun nemění */
    const float held_y = inner->Scroll.y;
    rows += 50;
    frames(4);
    TEST_ASSERT_FALSE(follow);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, held_y, inner->Scroll.y, "with Follow off new rows must not move the table");

    /* stisk přepínač zapne a tabulka skočí na konec */
    ut_click(toggle.GetCenter(), draw);
    TEST_ASSERT_TRUE_MESSAGE(follow, "a click must switch Follow on");
    TEST_ASSERT_EQUAL_INT(1, toggles);
    io.AddMousePosEvent(-100.0f, -100.0f);
    frames(3);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, inner->ScrollMax.y, inner->Scroll.y, "switching Follow on must jump to the end");

    /* zkrácení obsahu (smazání záznamu, filtr) přepínač nevypne */
    rows = 100;
    frames(4);
    TEST_ASSERT_TRUE_MESSAGE(follow, "shorter content must not switch Follow off");
    TEST_ASSERT_FLOAT_WITHIN(0.5f, inner->ScrollMax.y, inner->Scroll.y);
    rows = 2;
    frames(4);
    TEST_ASSERT_TRUE(follow);
    rows = 300;
    frames(4);
    TEST_ASSERT_TRUE(follow);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, inner->ScrollMax.y, inner->Scroll.y);
    ut_context_destroy(ctx);
}

/**
 * @brief Řada polí s popisky nad sebou: prvky mají společnou horní hranu a zadanou šířku, popisek leží nad prvkem;
 *        čtyři měřítka.
 */
static void test_labeled_row_baseline(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        char from[8] = "1200";
        int mode = 0, records = 65536;
        const char *modes[2] = {"Ring (keep newest)", "Fill (keep first)"};
        ImRect field, combo, number, button, group;
        ImVec4 label_from, label_button;
        float row_y = 0.0f;
        auto draw = [&]() {
            row_y = ImGui::GetCursorScreenPos().y;
            ui_labeled_begin("From", 80.0f);
            ImGui::InputText("##from", from, sizeof(from));
            field = ut_item_rect();
            ui_labeled_end();
            group = ut_item_rect();
            label_from = ui_table_tool_test_labeled_rect();
            ImGui::SameLine(0.0f, ui_px(UI_LABELED_ROW_GAP));
            ui_labeled_begin("Mode", 190.0f);
            ui_combo("##mode", &mode, modes, 2);
            combo = ut_item_rect();
            ui_labeled_end();
            ImGui::SameLine(0.0f, ui_px(UI_LABELED_ROW_GAP));
            ui_labeled_begin("Records", 100.0f);
            ImGui::InputInt("##records", &records, 0, 0);
            number = ut_item_rect();
            ui_labeled_end();
            ImGui::SameLine(0.0f, ui_px(UI_LABELED_ROW_GAP));
            ui_labeled_begin(NULL, 0.0f);
            ui_button("Start##ut_start", UI_BUTTON_PRIMARY);
            button = ut_item_rect();
            ui_labeled_end();
            label_button = ui_table_tool_test_labeled_rect();
        };
        ut_frame(draw);
        ut_frame(draw);
        /* společná horní hrana a výška prvků */
        TEST_ASSERT_TRUE_MESSAGE(field.GetHeight() > 1.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field.Min.y, combo.Min.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field.Min.y, number.Min.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field.Min.y, button.Min.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, ui_px(UI_CONTROL_H), field.GetHeight(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, ui_px(UI_CONTROL_H), combo.GetHeight(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, ui_px(UI_CONTROL_H), button.GetHeight(), msg);
        /* zadané šířky */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(80.0f), field.GetWidth(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(190.0f), combo.GetWidth(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(100.0f), number.GetWidth(), msg);
        /* popisek leží nad prvkem, začíná na horní hraně řady a prázdný zabírá stejnou výšku */
        const ImRect lf = ut_rect4(label_from), lb = ut_rect4(label_button);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, row_y, lf.Min.y, msg);
        TEST_ASSERT_TRUE_MESSAGE(lf.GetHeight() > 1.0f && lf.Max.y <= field.Min.y + 0.5f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, lf.GetHeight(), lb.GetHeight(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field.Min.x, lf.Min.x, msg);
        /* řada je jeden řádek: pole leží vedle sebe a celé pole má výšku ui_labeled_height() */
        TEST_ASSERT_TRUE_MESSAGE(combo.Min.x >= field.Max.x + ui_px(UI_LABELED_ROW_GAP) - 1.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(button.Min.x >= number.Max.x + ui_px(UI_LABELED_ROW_GAP) - 1.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_labeled_height(), group.GetHeight(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, field.Max.y, group.Max.y, msg);
    }
    ut_context_destroy(ctx);
}

/** @brief Pruh stavu záznamu: přes šířku obsahu, výška UI_RECORD_STRIP_H, další prvek pod ním; čtyři měřítka. */
static void test_record_strip_geometry(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        ImRect strip, next;
        float avail = 0.0f;
        auto draw = [&]() {
            avail = floorf(ImGui::GetContentRegionAvail().x);
            ui_record_strip_ex(UI_STATUS_OK, "RECORDING", "Range: all memory", "(all memory: emulation is slower)",
                               "1842 of 65536 writes, overwritten 0, dropped 0, 2.0 MB");
            strip = ut_item_rect();
            ImGui::TextUnformatted("below");
            next = ut_item_rect();
        };
        ut_frame(draw);
        ut_frame(draw);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, avail, strip.GetWidth(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, ui_px(UI_RECORD_STRIP_H), strip.GetHeight(), msg);
        TEST_ASSERT_TRUE_MESSAGE(next.Min.y >= strip.Max.y, msg);
    }
    ut_context_destroy(ctx);
}

/** @brief Lišta s prázdnou pravou skupinou: další prvek okna začíná vlevo pod lištou, ne u pravého okraje. */
static void test_toolbar_empty_right_group(void)
{
    ImGuiContext *ctx = ut_context_create();
    ImRect button, below;
    float left_x = 0.0f;
    auto draw = [&]() {
        left_x = ImGui::GetCursorScreenPos().x;
        ui_toolbar_begin("tb");
        ui_toolbar_button("Sample##tb_sample", ICON_LC_CAMERA, true, NULL);
        button = ut_item_rect();
        ui_toolbar_right();
        ui_toolbar_end();
        ImGui::TextUnformatted("below");
        below = ut_item_rect();
    };
    ut_frame(draw);
    ut_frame(draw);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, left_x, below.Min.x, "the item after a toolbar with an empty right group must start at the left");
    TEST_ASSERT_TRUE(below.Min.y >= button.Max.y);
    ut_context_destroy(ctx);
}

/**
 * @brief Lišta nemění polohu ani výšku podle obsahu filtru: pole filtru i prvky za ním stojí stejně s prázdným
 *        textem, s textem (křížek, kratší počet shod) i s chybou výrazu.
 */
static void test_toolbar_stable_with_filter_text(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        char buf[64] = "";
        size_t shown = 336;
        bool error = false;
        ImRect field, after, right_last, below;
        auto draw = [&]() {
            ui_toolbar_begin("tb");
            /* zástupný text delší než zadaná šířka: pole se rozšiřuje podle něj a podle počtu */
            ui_filter_field_ex("flt", buf, sizeof(buf), "cat:cpu_int pc:4000-40FF (! negates)", shown, 336, 120.0f, ICON_LC_FUNNEL, error);
            field = ut_item_rect();
            ui_toolbar_button("Presets##tb_presets", NULL, true, NULL);
            after = ut_item_rect();
            ui_toolbar_right();
            ui_toolbar_button("Clear##tb_clear", ICON_LC_TRASH_2, true, NULL);
            right_last = ut_item_rect();
            ui_toolbar_end();
            ImGui::TextUnformatted("below");
            below = ut_item_rect();
        };
        s_win_w = 900.0f;
        ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
        for (int i = 0; i < 3; i++) ut_frame(draw);
        const ImRect field0 = field, after0 = after, right0 = right_last, below0 = below;
        TEST_ASSERT_TRUE_MESSAGE(field0.GetWidth() > ui_px(120.0f) + 1.0f, msg);

        /* text ve filtru, méně shod (kratší počet) */
        snprintf(buf, sizeof(buf), "cat:psg");
        shown = 48;
        for (int i = 0; i < 3; i++) ut_frame(draw);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field0.Min.x, field.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field0.Max.x, field.Max.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field0.Min.y, field.Min.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field0.Max.y, field.Max.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, after0.Min.x, after.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, right0.Min.x, right_last.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, below0.Min.y, below.Min.y, msg);

        /* chyba výrazu, žádná shoda (nejkratší počet) */
        snprintf(buf, sizeof(buf), "cat:");
        shown = 0;
        error = true;
        for (int i = 0; i < 3; i++) ut_frame(draw);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field0.Max.x, field.Max.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, after0.Min.x, after.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, after0.Min.y, after.Min.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, right0.Min.x, right_last.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, below0.Min.y, below.Min.y, msg);
    }
    ut_context_destroy(ctx);
}

/**
 * @brief Zalomená nápověda prázdného stavu má na středu každý řádek, ne jen nejdelší (I/O Ports, "No I/O events yet").
 *
 * Měří se přímo kreslené znaky: prázdný stav bez ikony, věty a tlačítka
 * kreslí vedlejší barvou jen nápovědu, vrcholy znaků se rozdělí do řádků
 * podle výšky písma a u každého řádku se porovná střed s středem plochy.
 */
static void test_empty_state_hint_lines_centered(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        const char *hint = "History records I/O events while tracking is on. The program has written or read nothing.";
        auto draw = [&]() { (void)ui_empty_state_ex(NULL, NULL, hint, NULL, NULL); };
        s_win_w = 340.0f;
        ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
        for (int i = 0; i < 3; i++) ut_frame(draw);
        ImVec4 b4, a4;
        ui_table_tool_test_empty_rects(&b4, &a4);
        const ImRect block = ut_rect4(b4), area = ut_rect4(a4);
        ImGuiWindow *w = ImGui::FindWindowByName("###ut_win");
        TEST_ASSERT_NOT_NULL(w);
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const float fs = ImGui::GetFontSize();
        ImGui::PopFont();
        const ImU32 col = ui_col(UI_COL_TEXT_SECONDARY);
        float lmin[8], lmax[8];
        for (int i = 0; i < 8; i++) {
            lmin[i] = FLT_MAX;
            lmax[i] = -FLT_MAX;
        }
        int lines = 0;
        /* znak = čtveřice vrcholů (ImDrawList::PrimRectUV()); řádek podle svislého středu znaku */
        const ImVector<ImDrawVert> &vb = w->DrawList->VtxBuffer;
        for (int i = 0; i + 3 < vb.Size; i++) {
            const bool quad = vb[i].col == col && vb[i + 1].col == col && vb[i + 2].col == col && vb[i + 3].col == col &&
                              vb[i].pos.y == vb[i + 1].pos.y && vb[i + 2].pos.y == vb[i + 3].pos.y && vb[i].pos.x == vb[i + 3].pos.x &&
                              vb[i + 1].pos.x == vb[i + 2].pos.x;
            if (!quad) continue;
            i += 3;
            const int q = i - 3;
            const float gy = (vb[q].pos.y + vb[q + 2].pos.y) * 0.5f;
            if (gy < block.Min.y || gy > block.Max.y) continue;
            const int li = (int)((gy - block.Min.y) / fs);
            if (li < 0 || li >= 8) continue;
            const float x0 = ImMin(vb[q].pos.x, vb[q + 2].pos.x), x1 = ImMax(vb[q].pos.x, vb[q + 2].pos.x);
            if (x0 < lmin[li]) lmin[li] = x0;
            if (x1 > lmax[li]) lmax[li] = x1;
            if (li + 1 > lines) lines = li + 1;
        }
        char msg[96];
        snprintf(msg, sizeof(msg), "scale %.3f: the hint must wrap", ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(lines >= 2, msg);
        for (int li = 0; li < lines; li++) {
            if (lmin[li] > lmax[li]) continue;
            snprintf(msg, sizeof(msg), "scale %.3f: hint line %d must be centered", ui_scale_get(), li + 1);
            /* tolerance: boční mezery prvního a posledního znaku řádku */
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(ui_px(3.0f), area.GetCenter().x, (lmin[li] + lmax[li]) * 0.5f, msg);
        }
    }
    s_win_w = UT_WIN_W;
    ut_context_destroy(ctx);
}

/**
 * @brief Prvky lišty za filtrem nezmění polohu se změnou celkového počtu záznamů (Events po Clear, ring za běhu).
 *
 * Přechody 999 -> 1000 -> 999 a 0 -> 50000 -> 0 bez ohlášené kapacity
 * (okna Variables, Watch, ...) a 0 -> 200000 -> 0 s kapacitou 200000
 * ohlášenou ui_filter_set_next_capacity() (Events). Ve všech měřítkách UI.
 */
static void test_toolbar_stable_with_total_change(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char buf[64] = "";
        size_t shown = 999, total = 999, capacity = 0;
        ImRect field, after;
        auto draw = [&]() {
            ui_toolbar_begin("tb_total");
            /* zástupný text delší než zadaná šířka: šířku pole určuje zástupný text a místo pro počet */
            if (capacity) ui_filter_set_next_capacity(capacity);
            ui_filter_field_ex("flt", buf, sizeof(buf), "cat:cpu_int pc:4000-40FF (! negates)", shown, total, 120.0f, ICON_LC_FUNNEL, false);
            field = ut_item_rect();
            ui_toolbar_button("Presets##tb_total_presets", NULL, true, NULL);
            after = ut_item_rect();
            ui_toolbar_end();
        };
        s_win_w = 900.0f;
        ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
        const size_t steps[][3] = {
            {999, 999, 0}, {1000, 1000, 0}, {999, 999, 0}, {0, 0, 0}, {50000, 50000, 0}, {0, 0, 0},
        };
        ImRect field0, after0;
        for (size_t k = 0; k < sizeof(steps) / sizeof(steps[0]); k++) {
            shown = steps[k][0];
            total = steps[k][1];
            capacity = steps[k][2];
            for (int i = 0; i < 3; i++) ut_frame(draw);
            char msg[96];
            snprintf(msg, sizeof(msg), "scale %.3f, total %zu", ui_scale_get(), total);
            if (k == 0) {
                field0 = field;
                after0 = after;
                continue;
            }
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field0.Max.x, field.Max.x, msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, after0.Min.x, after.Min.x, msg);
        }

        /* s ohlášenou kapacitou ringu (Events 200000): stabilní od prvního snímku, i když ring je prázdný */
        const size_t cap_steps[][3] = {{0, 0, 200000}, {200000, 200000, 200000}, {12, 150000, 200000}, {0, 0, 200000}};
        for (size_t k = 0; k < sizeof(cap_steps) / sizeof(cap_steps[0]); k++) {
            shown = cap_steps[k][0];
            total = cap_steps[k][1];
            capacity = cap_steps[k][2];
            for (int i = 0; i < 3; i++) ut_frame(draw);
            char msg[96];
            snprintf(msg, sizeof(msg), "scale %.3f, capacity %zu, total %zu", ui_scale_get(), capacity, total);
            if (k == 0) {
                field0 = field;
                after0 = after;
                continue;
            }
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, field0.Max.x, field.Max.x, msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, after0.Min.x, after.Min.x, msg);
        }
    }
    ut_context_destroy(ctx);
}

/** @brief Filtr s chybou: červený rámeček; bez chyby rámeček prvku; jiná ikona nemění rozměr pole. */
static void test_filter_field_error_frame(void)
{
    ImGuiContext *ctx = ut_context_create();
    char buf[64] = "cat:";
    bool error = true;
    const char *icon = ICON_LC_FUNNEL;
    auto draw = [&]() { ui_filter_field_ex("flt", buf, sizeof(buf), "cat:cpu_int pc:4000-40FF", 0, 50000, 240.0f, icon, error); };
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    ut_frame(draw);
    ut_frame(draw);
    ImVec4 f_err;
    ui_table_tool_test_filter_rects(&f_err, NULL);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(ui_col(UI_COL_RED), ui_table_tool_test_filter_border(), "an invalid filter must have a red frame");

    error = false;
    icon = NULL;
    ut_frame(draw);
    ut_frame(draw);
    ImVec4 f_ok;
    ui_table_tool_test_filter_rects(&f_ok, NULL);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(ui_col(UI_COL_BORDER_CONTROL), ui_table_tool_test_filter_border(), "a valid idle filter must have the control frame");
    TEST_ASSERT_FLOAT_WITHIN(0.5f, ut_rect4(f_err).GetWidth(), ut_rect4(f_ok).GetWidth());
    TEST_ASSERT_FLOAT_WITHIN(0.5f, ut_rect4(f_err).GetHeight(), ut_rect4(f_ok).GetHeight());
    ut_context_destroy(ctx);
}

/** @brief Tabulka bez vlastního posuvu je vysoká podle řádků a další prvek leží pod ní; s posuvem vyplní zbytek okna. */
static void test_tool_table_inline_height(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        bool scroll = false;
        ImRect table, below;
        float avail_h = 0.0f;
        const int rows = 3;
        auto draw = [&]() {
            avail_h = ImGui::GetContentRegionAvail().y;
            if (ui_tool_table_begin_ex("tbl", 2, ImGuiTableFlags_None, scroll)) {
                ImGui::TableSetupColumn("A");
                ImGui::TableSetupColumn("B");
                ui_tool_table_headers();
                for (int r = 0; r < rows; r++) {
                    ui_tool_table_row(false);
                    ImGui::PushID(r);
                    ui_tool_cell_text("##a", "a", UI_COL_TEXT, false, false, NULL);
                    ImGui::TableSetColumnIndex(1);
                    ui_tool_cell_text("##b", "b", UI_COL_TEXT, false, false, NULL);
                    ImGui::PopID();
                }
                ui_tool_table_end();
            }
            table = ut_item_rect();
            ImGui::TextUnformatted("below");
            below = ut_item_rect();
        };
        ut_frame(draw);
        ut_frame(draw);
        /* záhlaví + tři řádky; linky mezi řádky a rám přidají nejvýš pár pixelů */
        const float want = (float)(rows + 1) * ui_px(UI_TOOL_ROW_H);
        TEST_ASSERT_TRUE_MESSAGE(table.GetHeight() >= want - 1.0f && table.GetHeight() <= want + 8.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(below.Min.y >= table.Max.y - 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(below.Min.y < table.Max.y + ui_px(40.0f), msg);

        scroll = true;
        ut_frame(draw);
        ut_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(table.GetHeight() > avail_h - ui_px(8.0f), msg);
    }
    ut_context_destroy(ctx);
}

/** @brief Stavový řádek s barvou podle stavu: úspěch zeleně, chyba červeně, klid vedlejší barvou. */
static void test_statusline_tone(void)
{
    ImGuiContext *ctx = ut_context_create();
    en_UI_STATUS tone = UI_STATUS_OK;
    auto draw = [&]() { ui_statusline_tone("Exported 212 events to events.evlog", tone, "Total 50000"); };
    ut_frame(draw);
    TEST_ASSERT_EQUAL_HEX32(ui_col(UI_COL_GREEN_TEXT), ui_table_tool_test_statusline_color());
    tone = UI_STATUS_ERROR;
    ut_frame(draw);
    TEST_ASSERT_EQUAL_HEX32(ui_col(UI_COL_RED_TEXT), ui_table_tool_test_statusline_color());
    tone = UI_STATUS_WARN;
    ut_frame(draw);
    TEST_ASSERT_EQUAL_HEX32(ui_col(UI_COL_AMBER), ui_table_tool_test_statusline_color());
    tone = UI_STATUS_IDLE;
    ut_frame(draw);
    TEST_ASSERT_EQUAL_HEX32(ui_col(UI_COL_TEXT_SECONDARY), ui_table_tool_test_statusline_color());
    /* dosavadní podoba: chyba červeně, jinak vedlejší barvou */
    ut_frame([&]() { ui_statusline("failed", true, NULL); });
    TEST_ASSERT_EQUAL_HEX32(ui_col(UI_COL_RED_TEXT), ui_table_tool_test_statusline_color());
    ut_frame([&]() { ui_statusline("saved", false, NULL); });
    TEST_ASSERT_EQUAL_HEX32(ui_col(UI_COL_TEXT_SECONDARY), ui_table_tool_test_statusline_color());
    ut_context_destroy(ctx);
}

/**
 * @brief Pruh upozornění: výška UI_NOTICE_BAR_H, tlačítko vpravo uvnitř pruhu, klik vrátí true, další prvek pod pruhem.
 *
 * Také pasivní buňky tabulky: klik na ně projde na položku přes celý řádek
 * (Selectable kreslená před nimi), a pravý text stavového řádku se pozná
 * pod ukazatelem myši.
 */
static void test_notice_bar_and_static_cells(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        bool pressed = false;
        int presses = 0;
        ImRect bar, button, next;
        auto draw = [&]() {
            pressed = ui_notice_bar("nb", "The range changed. The listing below still shows 0x1200-0x12FF.", "Refresh##nb", ICON_LC_REFRESH_CW);
            if (pressed) presses++;
            bar = ut_rect4(ui_test_rect("ui.notice"));
            button = ut_rect4(ui_test_rect("ui.notice_action"));
            ImGui::Button("next");
            next = ut_item_rect();
        };
        ut_frame(draw);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %d", s);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(UI_NOTICE_BAR_H), bar.GetHeight(), msg);
        TEST_ASSERT_TRUE_MESSAGE(button.Min.x > bar.Min.x && button.Max.x <= bar.Max.x + 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(button.Min.y >= bar.Min.y - 0.5f && button.Max.y <= bar.Max.y + 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(next.Min.y >= bar.Max.y, msg);
        ut_click(button.GetCenter(), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, presses, msg);
        ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
        ut_frame(draw);
    }
    ut_set_scale(0);

    /* pasivní buňka nebere klik položce řádku */
    int row_clicks = 0;
    ImRect cell;
    auto table = [&]() {
        if (ui_tool_table_begin("st", 2, ImGuiTableFlags_None)) {
            ImGui::TableSetupColumn("A", ImGuiTableColumnFlags_WidthFixed, ui_px(80.0f));
            ImGui::TableSetupColumn("B", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ui_tool_table_headers();
            ui_tool_table_row(false);
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                                  ImVec2(0.0f, ui_px(UI_TOOL_ROW_H))))
                row_clicks++;
            ImGui::SetCursorScreenPos(pos);
            ui_tool_cell_static_hex(0x1234, 4, UI_COL_TEXT);
            ImGui::TableSetColumnIndex(1);
            ui_tool_cell_static("text", UI_COL_TEXT, false, false);
            cell = ut_item_rect();
            ui_tool_table_end();
        }
    };
    ut_frame(table);
    ut_frame(table);
    ut_click(cell.GetCenter(), table);
    TEST_ASSERT_EQUAL_INT(1, row_clicks);

    /* bublina pravého textu stavového řádku */
    bool hovered = false;
    auto status = [&]() {
        ImGui::Dummy(ImVec2(10.0f, 10.0f));
        ui_statusline("left", false, "Depth 3 (max 9)");
        hovered = ui_statusline_right_hovered();
    };
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    ut_frame(status);
    TEST_ASSERT_FALSE(hovered);
    /* pravý text končí u pravého okraje obsahu okna, na spodním řádku */
    ImGuiWindow *w = ImGui::FindWindowByName("Table###ut_win");
    TEST_ASSERT_NOT_NULL(w);
    const ImVec2 p(w->ContentRegionRect.Max.x - ui_px(10.0f), w->ContentRegionRect.Max.y - ui_px(UI_STATUSLINE_H) * 0.5f);
    ImGui::GetIO().AddMousePosEvent(p.x, p.y);
    ut_frame(status);
    ut_frame(status);
    TEST_ASSERT_TRUE(hovered);
    ut_context_destroy(ctx);
}

/** @brief Lišta záložek se značkami: značka se zapamatuje u své záložky a nemění šířku záložek ani zvolenou záložku. */
static void test_tabs_bar_marks(void)
{
    ImGuiContext *ctx = ut_context_create();
    static const char *const labels[4] = {"Log##t0", "Strip##t1", "Triggers##t2", "Recording##t3"};
    const en_UI_TAB_MARK marks[4] = {UI_TAB_MARK_NONE, UI_TAB_MARK_NONE, UI_TAB_MARK_ACCENT, UI_TAB_MARK_ERROR};
    int active = -1;
    ImRect last_marked, last_plain;
    ut_frame([&]() {
        active = ui_tabs_bar_marked("marked", labels, 4, marks);
        last_marked = ut_rect4(ui_widgets_test_tab_rect());
    });
    TEST_ASSERT_EQUAL_INT(0, active);
    TEST_ASSERT_EQUAL_INT(UI_TAB_MARK_NONE, ui_widgets_test_tab_mark(0));
    TEST_ASSERT_EQUAL_INT(UI_TAB_MARK_NONE, ui_widgets_test_tab_mark(1));
    TEST_ASSERT_EQUAL_INT_MESSAGE(UI_TAB_MARK_ACCENT, ui_widgets_test_tab_mark(2), "the third tab must carry the accent mark");
    TEST_ASSERT_EQUAL_INT_MESSAGE(UI_TAB_MARK_ERROR, ui_widgets_test_tab_mark(3), "the fourth tab must carry the error mark");
    ut_frame([&]() {
        (void)ui_tabs_bar_marked("plain", labels, 4, NULL);
        last_plain = ut_rect4(ui_widgets_test_tab_rect());
    });
    TEST_ASSERT_EQUAL_INT(UI_TAB_MARK_NONE, ui_widgets_test_tab_mark(2));
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, last_plain.Min.x, last_marked.Min.x, "a mark must not move the tabs");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, last_plain.GetWidth(), last_marked.GetWidth(), "a mark must not change the tab width");
    ut_context_destroy(ctx);
}

/**
 * @brief Modál zprávy: čeká s -1, Enter i Esc ho zavřou (1, *open = false) a okno pod ním klávesu nevidí.
 */
static void test_message_modal_keys(void)
{
    ImGuiContext *ctx = ut_context_create();
    bool open = false;
    int closed = 0, last = 0, enter_below = 0, esc_below = 0;
    auto draw = [&]() {
        last = ui_message_modal("ut_msg", &open, "Export Error", "Cannot open 'x.csv' for writing.");
        if (last == 1) closed++;
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false)) enter_below++;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) esc_below++;
    };
    ut_frame(draw);
    TEST_ASSERT_EQUAL_INT(-1, last);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));

    open = true;
    for (int i = 0; i < 3; i++) ut_frame(draw);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "the message must open");
    TEST_ASSERT_EQUAL_INT(-1, last);
    ut_key(ImGuiKey_Enter, draw);
    ut_frame(draw);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, closed, "Enter must close the message");
    TEST_ASSERT_FALSE(open);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, enter_below, "Enter that closed the message must not be seen below it");

    open = true;
    for (int i = 0; i < 3; i++) ut_frame(draw);
    ut_key(ImGuiKey_Escape, draw);
    ut_frame(draw);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, closed, "Esc must close the message");
    TEST_ASSERT_FALSE(open);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, esc_below, "Esc that closed the message must not be seen below it");
    ut_context_destroy(ctx);
}

/**
 * @brief Proužek podílu leží uprostřed řádku a výplň má délku podle podílu; záhlaví s bublinami řadí klikem a ukazuje bublinu.
 */
static void test_cell_bar_and_header_tips(void)
{
    ImGuiContext *ctx = ut_context_create();
    float fraction = 0.25f;
    int sort_col = -1;
    ImRect row, track, fill, header0;
    static const char *const tips[3] = {"Tip of A", NULL, "Tip of C"};
    auto table = [&]() {
        if (ui_tool_table_begin("bar", 3, ImGuiTableFlags_Sortable)) {
            ImGui::TableSetupColumn("A", ImGuiTableColumnFlags_WidthFixed, ui_px(80.0f));
            ImGui::TableSetupColumn("##bar", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, ui_px(120.0f));
            ImGui::TableSetupColumn("C", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ui_tool_table_headers_tips(tips);
            ImGuiTableSortSpecs *specs = ImGui::TableGetSortSpecs();
            if (specs && specs->SpecsCount > 0) sort_col = specs->Specs[0].ColumnIndex;
            ImGuiTable *t = ImGui::GetCurrentTable();
            header0 = ImRect(t->Columns[0].MinX, t->RowPosY1, t->Columns[0].MaxX, t->RowPosY1 + ui_px(UI_TOOL_ROW_H));
            ui_tool_table_row(false);
            ui_tool_cell_static("x", UI_COL_TEXT, false, false);
            ImGui::TableSetColumnIndex(1);
            ui_tool_cell_bar(fraction);
            row = ImRect(0.0f, t->RowPosY1, 1.0f, t->RowPosY1 + ui_px(UI_TOOL_ROW_H));
            ImVec4 tr, fl;
            ui_table_tool_test_bar_rects(&tr, &fl);
            track = ut_rect4(tr);
            fill = ut_rect4(fl);
            ui_tool_table_end();
        }
    };
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    ut_frame(table);
    ut_frame(table);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, ui_px(UI_TOOL_BAR_H), track.GetHeight(), "the bar has UI_TOOL_BAR_H");
    TEST_ASSERT_TRUE_MESSAGE(track.GetWidth() > ui_px(60.0f), "the bar spans the cell");
    const float row_mid = (row.Min.y + row.Max.y) * 0.5f;
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, row_mid, (track.Min.y + track.Max.y) * 0.5f, "the bar is centred in the row");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, track.GetWidth() * 0.25f, fill.GetWidth(), "the fill length follows the fraction");
    TEST_ASSERT_FLOAT_WITHIN(0.5f, track.Min.x, fill.Min.x);
    fraction = 0.0f;
    ut_frame(table);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, 0.0f, fill.GetWidth(), "a zero fraction has no fill");
    fraction = 7.0f;
    ut_frame(table);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, track.GetWidth(), fill.GetWidth(), "the fraction is clamped to 1");

    /* bublina záhlaví sloupce A se zpožděním */
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(header0.Min.x + 4.0f, (header0.Min.y + header0.Max.y) * 0.5f);
    for (int i = 0; i < 60; i++) ut_frame(table);
    ImGuiWindow *tip = ImGui::FindWindowByName("##Tooltip_00");
    TEST_ASSERT_NOT_NULL_MESSAGE(tip, "hovering a header must show its tooltip");
    TEST_ASSERT_TRUE_MESSAGE(tip->Active || tip->WasActive, "hovering a header must show its tooltip");
    /* klik na záhlaví řadí */
    ut_click(ImVec2(header0.Min.x + 4.0f, (header0.Min.y + header0.Max.y) * 0.5f), table);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, sort_col, "a click on the header must sort by its column");
    ut_context_destroy(ctx);
}

/** @brief Stavový řádek s kontrolkou: kontrolka u levého okraje uprostřed řádku, levý text za ní. */
static void test_statusline_led(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %d", s);
        ImVec4 led(0, 0, 0, 0);
        float left_x = 0.0f;
        ut_frame([&]() {
            ImGui::Dummy(ImVec2(10.0f, 10.0f));
            ui_statusline_led(UI_STATUS_OK, "Running", UI_STATUS_OK, "Calls 5");
            ui_table_tool_test_statusline_led(&led, &left_x);
        });
        ImGuiWindow *w = ImGui::FindWindowByName("Table###ut_win");
        TEST_ASSERT_NOT_NULL(w);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, ui_px(UI_LED_SIZE), led.z - led.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, w->ContentRegionRect.Min.x, led.x, msg);
        const float line_mid = w->ContentRegionRect.Max.y - (ui_px(UI_STATUSLINE_H) - ui_border_px()) * 0.5f;
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.5f, line_mid, (led.y + led.w) * 0.5f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, led.z + ui_px(UI_STATUSLINE_LED_GAP), left_x, msg);
    }
    ut_set_scale(0);
    ut_context_destroy(ctx);
}

/**
 * @brief Stavový řádek s přepínači: čtverce u pravého okraje uprostřed řádku, stisk obrátí stav a vrátí index.
 */
static void test_statusline_led_toggles(void)
{
    ImGuiContext *ctx = ut_context_create();
    bool st[3] = { true, false, false };
    int pressed = -2;
    auto draw = [&]() {
        ImGui::Dummy(ImVec2(10.0f, 10.0f));
        const st_UI_STATUSLINE_TOGGLE t[3] = {
            { "##ut_sl_a", ICON_LC_CIRCLE_DOT, "A", &st[0], "Toggle A", "ut.sl_a" },
            { "##ut_sl_b", ICON_LC_GRID_2X2, "B", &st[1], "Toggle B", "ut.sl_b" },
            { "##ut_sl_c", ICON_LC_FILE_CODE, "C", &st[2], "Toggle C", "ut.sl_c" },
        };
        pressed = ui_statusline_led_toggles(UI_STATUS_WARN, "Paused  |  Loaded GAME.MZF: 0x1200-0x3A7F, 10368 B, exec 0x1200",
                                            UI_STATUS_IDLE, t, 3);
    };
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %d", s);
        ut_frame(draw);
        ImGuiWindow *w = ImGui::FindWindowByName("Table###ut_win");
        TEST_ASSERT_NOT_NULL(w);
        const ImRect a = ut_rect4(ui_test_rect("ut.sl_a")), b = ut_rect4(ui_test_rect("ut.sl_b")), c = ut_rect4(ui_test_rect("ut.sl_c"));
        const float side = ui_px(UI_STATUSLINE_TOGGLE);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, side, a.GetWidth(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, side, c.GetHeight(), msg);
        /* poslední přepínač končí u pravého okraje obsahu, mezery UI_STATUSLINE_TOGGLE_GAP */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, w->ContentRegionRect.Max.x, c.Max.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(UI_STATUSLINE_TOGGLE_GAP), b.Min.x - a.Max.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(UI_STATUSLINE_TOGGLE_GAP), c.Min.x - b.Max.x, msg);
        /* svisle uprostřed řádku pod linkou */
        const float line_mid = w->ContentRegionRect.Max.y - (ui_px(UI_STATUSLINE_H) - ui_border_px()) * 0.5f;
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.5f, line_mid, (b.Min.y + b.Max.y) * 0.5f, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, pressed, msg);
    }
    ut_set_scale(0);

    /* stisk prostředního přepínače: jen jeho stav se obrátí, vrací se jeho index */
    ut_frame(draw);
    const ImVec2 pb = ut_rect4(ui_test_rect("ut.sl_b")).GetCenter();
    int seen = -1;
    auto draw_seen = [&]() {
        draw();
        if (pressed >= 0) seen = pressed;
    };
    ut_click(pb, draw_seen);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, seen, "a click on the second toggle returns its index");
    TEST_ASSERT_TRUE_MESSAGE(st[0], "the first toggle keeps its state");
    TEST_ASSERT_TRUE_MESSAGE(st[1], "the second toggle is switched on");
    TEST_ASSERT_FALSE_MESSAGE(st[2], "the third toggle keeps its state");
    ut_click(pb, draw_seen);
    TEST_ASSERT_FALSE_MESSAGE(st[1], "a second click switches the toggle off");
    ut_context_destroy(ctx);
}

/**
 * @brief D14: stavový řádek se stavem a zprávou: kontrolka, stav, zpráva v barvě závažnosti, pravý text; zpráva se zkrátí.
 */
static void test_statusline_state(void)
{
    ImGuiContext *ctx = ut_context_create();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %d", s);
        ImVec4 led, state, message, right;
        const char *text = "Opened games.tmz, blocks: 5";
        en_UI_STATUS tone = UI_STATUS_IDLE;
        float avail_w = 0.0f;
        auto draw = [&]() {
            ImGui::Dummy(ImVec2(10.0f, 10.0f));
            avail_w = ui_statusline_state_message_width("Playing", "Block 2 / 5 | 01:05.8 | 1:1");
            ui_statusline_state(UI_STATUS_OK, "Playing", text, NULL, tone, "Block 2 / 5 | 01:05.8 | 1:1");
            ui_statusline_state_rects(&led, &state, &message);
            right = ui_statusline_right_rect();
        };
        ut_frame(draw);
        ImGuiWindow *w = ImGui::FindWindowByName("Table###ut_win");
        TEST_ASSERT_NOT_NULL(w);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, w->ContentRegionRect.Min.x, led.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(led.z <= state.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(state.z < message.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(message.z < right.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, w->ContentRegionRect.Max.x, right.z, msg);
        TEST_ASSERT_TRUE_MESSAGE(message.z - message.x <= avail_w + 0.5f, msg);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(ImGui::GetColorU32(UI_COL_TEXT_SECONDARY), ui_table_tool_test_statusline_color(), msg);
        tone = UI_STATUS_WARN;
        ut_frame(draw);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(ImGui::GetColorU32(UI_COL_AMBER), ui_table_tool_test_statusline_color(), msg);
        tone = UI_STATUS_ERROR;
        ut_frame(draw);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(ImGui::GetColorU32(UI_COL_RED_TEXT), ui_table_tool_test_statusline_color(), msg);
        /* dlouhá zpráva: nejvýš šířka mezi stavem a pravým textem, stav a pravý text na místě */
        const float state_x = state.x, right_x = right.x;
        text = "Block 4: files found in the recording: 3. Use Analyze recording to add them to the tape as separate blocks. "
               "Block 4: files found in the recording: 3. Use Analyze recording to add them to the tape as separate blocks.";
        ut_frame(draw);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, state_x, state.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, right_x, right.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(message.z <= right.x - ui_px(UI_STATUSLINE_GAP) + 0.5f, msg);
        /* bez zprávy: jen stav a pravý text */
        text = NULL;
        ut_frame(draw);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, 0.0f, message.z - message.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(state.z > state.x, msg);
    }
    ut_set_scale(0);
    ut_context_destroy(ctx);
}

/**
 * @brief D14: ikonové tlačítko s rozměry volajícího drží šířku i bez písma ikon; prvek bez navigace nedostane kliknutím fokus.
 *
 * Tlačítko decku okna Virtual CMT má ImGuiItemFlags_NoNav. Bez příznaku
 * ImGuiButtonFlags_NoNavFocus by ho kliknutí myší udělalo položkou navigace
 * a mezerník by ho stiskl znovu (přepínač Blocks to od S12 dělal).
 */
static void test_icon_button_styled_no_nav_focus(void)
{
    ImGuiContext *ctx = ut_context_create();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ut_set_scale(0);
    int presses = 0, toggles = 0;
    bool state = false;
    ImRect icon_r, toggle_r;
    auto draw = [&]() {
        const st_UI_ICON_BUTTON_STYLE style = {ui_px(36.0f), ui_px(36.0f), 0.0f, UI_COL_RED, 0u, 0u};
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ui_icon_button_styled("##ut_play", ICON_LC_PLAY, "a very long fallback text", false, true, &style)) presses++;
        icon_r = ut_item_rect();
        ImGui::SameLine();
        if (ui_toggle_button_sized("Blocks##ut_blocks", ICON_LC_LIST, &state, NULL, 0.0f, ui_px(22.0f))) toggles++;
        toggle_r = ut_item_rect();
        ImGui::PopItemFlag();
    };
    for (int i = 0; i < 3; i++) ut_frame(draw);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, ui_px(36.0f), icon_r.GetWidth());
    TEST_ASSERT_FLOAT_WITHIN(0.5f, ui_px(36.0f), icon_r.GetHeight());
    TEST_ASSERT_FLOAT_WITHIN(0.5f, ui_px(22.0f), toggle_r.GetHeight());
    TEST_ASSERT_TRUE(ui_table_tool_test_icon_buttons_drawn() >= 1);
    ImGuiIO &io = ImGui::GetIO();
    ut_click(icon_r.GetCenter(), draw);
    TEST_ASSERT_EQUAL_INT(1, presses);
    io.AddMousePosEvent(-100.0f, -100.0f);
    ut_frame(draw);
    /* Tab zviditelní navigaci klávesnicí (na prvek bez navigace nedojde); mezerník pak aktivuje položku navigace */
    ut_key(ImGuiKey_Tab, draw);
    ut_key(ImGuiKey_DownArrow, draw);
    ut_key(ImGuiKey_Space, draw);
    ut_key(ImGuiKey_Enter, draw);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, presses, "Space or Enter after a mouse click must not press a button without navigation again");
    ut_click(toggle_r.GetCenter(), draw);
    TEST_ASSERT_EQUAL_INT(1, toggles);
    TEST_ASSERT_TRUE(state);
    io.AddMousePosEvent(-100.0f, -100.0f);
    ut_frame(draw);
    ut_key(ImGuiKey_Tab, draw);
    ut_key(ImGuiKey_DownArrow, draw);
    ut_key(ImGuiKey_Space, draw);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, toggles, "Space after a mouse click must not toggle a toggle without navigation again");
    TEST_ASSERT_TRUE(state);
    ut_context_destroy(ctx);
}

/**
 * @brief Vypnutý přepínač má popisek v hlavní barvě textu jako tlačítko, ne v tlumené; stav ukazuje plocha a linka.
 */
static void test_toggle_off_text_color(void)
{
    ImGuiContext *ctx = ut_context_create();
    ut_set_scale(0);
    bool off = false, on = true;
    /* počty vrcholů barev textu a akcentu v přepínačích: [0] vypnutý, [1] zapnutý */
    int main_text[2] = {0, 0}, dim_text[2] = {0, 0}, accent[2] = {0, 0};
    auto draw = [&]() {
        bool *states[2] = {&off, &on};
        const char *labels[2] = {"Echo##ut_off", "Blocks##ut_on"};
        for (int k = 0; k < 2; k++) {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const int from = dl->VtxBuffer.Size;
            ui_toggle_button_sized(labels[k], ICON_LC_LIST, states[k], NULL, 0.0f, 0.0f);
            main_text[k] = dim_text[k] = accent[k] = 0;
            for (int i = from; i < dl->VtxBuffer.Size; i++) {
                const ImU32 c = dl->VtxBuffer[i].col;
                if (c == ImGui::GetColorU32(UI_COL_TEXT)) main_text[k]++;
                if (c == ImGui::GetColorU32(UI_COL_TEXT_SECONDARY)) dim_text[k]++;
                if (c == ImGui::GetColorU32(UI_COL_ACCENT)) accent[k]++;
            }
        }
    };
    for (int i = 0; i < 3; i++) ut_frame(draw);
    for (int k = 0; k < 2; k++) {
        TEST_ASSERT_TRUE_MESSAGE(main_text[k] > 0, k ? "on" : "off");
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, dim_text[k], k ? "on" : "off");
    }
    TEST_ASSERT_EQUAL_INT(0, accent[0]);
    TEST_ASSERT_TRUE(accent[1] > 0);
    ut_context_destroy(ctx);
}

/** @brief Co test pravé skupiny řádku nabídky zjistil o posledním snímku (ut_menubar_frame()). */
struct st_UT_MENUBAR {
    ImRect bar;          /**< řádek nabídky okna */
    ImRect menu_last;    /**< poslední nabídka (View) */
    ImRect prev, next;   /**< šipky stránek */
    ImRect text;         /**< text stránky; platí jen na úrovni UI_MENUBAR_LEVEL_FULL */
    ImRect regions, layers; /**< přepínače */
    float content_right; /**< pravý okraj obsahu okna */
    float body_y;        /**< svislá poloha prvního prvku pod řádkem nabídky */
    float content_w;     /**< šířka obsahu okna z minulého snímku (ContentSize.x) */
    float need;          /**< návratová hodnota ui_menubar_right_end() */
    int level;           /**< úroveň zúžení snímku */
    int presses;         /**< počet stisků šipky předchozí stránky */
    bool regions_on;     /**< stav přepínače Regions */
    bool layers_on;      /**< stav přepínače Layers */
};

/**
 * @brief Jeden snímek okna s řádkem nabídky File, Edit, View a volitelně s pravou skupinou jako v okně Memory Browser.
 * @param m      Zjištění o snímku a stav přepínačů.
 * @param win_w  Šířka okna v px.
 * @param group  true = kreslit pravou skupinu.
 */
static void ut_menubar_frame(st_UT_MENUBAR *m, float win_w, bool group)
{
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(20.0f, 20.0f));
    ImGui::SetNextWindowSize(ImVec2(win_w, ui_px(300.0f)));
    ImGui::Begin(group ? "Bar###ut_mbar" : "Plain###ut_mbar_plain", NULL, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar);
    ImGuiWindow *w = ImGui::GetCurrentWindow();
    if (ui_tool_menubar_begin()) {
        if (ImGui::BeginMenu("File")) ImGui::EndMenu();
        if (ImGui::BeginMenu("Edit")) ImGui::EndMenu();
        if (ImGui::BeginMenu("View")) ImGui::EndMenu();
        m->menu_last = ut_item_rect();
        if (group) {
            ui_menubar_right_begin("ut_grp");
            m->level = ui_menubar_right_level();
            if (ui_menubar_icon_button("##ut_prev", ICON_LC_CHEVRON_UP, "<", true, "Previous page (PgUp)")) m->presses++;
            m->prev = ut_item_rect();
            ui_menubar_icon_button("##ut_next", ICON_LC_CHEVRON_DOWN, ">", false, "Next page (PgDn)");
            m->next = ut_item_rect();
            ui_menubar_text("Page 3 of 256", "Page 888 of 888");
            if (m->level == UI_MENUBAR_LEVEL_FULL) m->text = ut_item_rect();
            ui_menubar_toggle("Regions##ut_regions", ICON_LC_PANEL_LEFT, &m->regions_on, "Toggle Regions sidebar");
            m->regions = ut_item_rect();
            ui_menubar_toggle("Layers##ut_layers", ICON_LC_LAYERS, &m->layers_on, "Toggle Layers side panel");
            m->layers = ut_item_rect();
            m->need = ui_menubar_right_end();
        }
        ui_tool_menubar_end();
    }
    m->bar = w->MenuBarRect();
    m->content_right = w->Pos.x + w->Size.x - w->WindowPadding.x;
    m->body_y = ImGui::GetCursorScreenPos().y;
    m->content_w = w->ContentSize.x;
    ImGui::TextUnformatted("body");
    ImGui::End();
    ImGui::EndFrame();
}

/**
 * @brief S19: pravá skupina plochých prvků v řádku nabídky (šipky stránek, text, přepínače); čtyři měřítka.
 *
 * Prvky leží v řádku nabídky u pravého okraje obsahu, řádek nabídky ani
 * obsah okna nezvětšují. V úzkém okně nejdřív zmizí text, pak popisky
 * přepínačů (zůstanou ikony s popiskem v bublině); nic nepřekryje nabídky
 * a nic nepřesáhne pravý okraj, dokud má okno aspoň šířku z
 * ui_menubar_right_end(). Přepínač a tlačítko reagují na klik.
 */
static void test_menubar_right_group(void)
{
    ImGuiContext *ctx = ut_context_create();
    ImGuiIO &io = ImGui::GetIO();
    for (int s = 0; s < UT_SCALE_COUNT; s++) {
        ut_set_scale(s);
        char msg[96];
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        st_UT_MENUBAR plain, m;
        memset(&plain, 0, sizeof(plain));
        memset(&m, 0, sizeof(m));
        m.layers_on = true;
        const float wide = ui_px(900.0f);
        for (int i = 0; i < 3; i++) ut_menubar_frame(&plain, wide, false);
        for (int i = 0; i < 4; i++) ut_menubar_frame(&m, wide, true);

        /* široké okno: vše, v řádku nabídky, vpravo; řádek nabídky a obsah jako bez skupiny */
        TEST_ASSERT_EQUAL_INT_MESSAGE(UI_MENUBAR_LEVEL_FULL, m.level, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, plain.bar.GetHeight(), m.bar.GetHeight(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, plain.body_y, m.body_y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, plain.content_w, m.content_w, msg);
        const ImRect *const items[] = {&m.prev, &m.next, &m.text, &m.regions, &m.layers};
        float x = m.menu_last.Max.x;
        for (const ImRect *r : items) {
            TEST_ASSERT_TRUE_MESSAGE(r->GetWidth() > 0.0f && r->GetHeight() > 0.0f, msg);
            TEST_ASSERT_TRUE_MESSAGE(r->Min.y >= m.bar.Min.y && r->Max.y <= m.bar.Max.y, msg);
            TEST_ASSERT_TRUE_MESSAGE(r->Min.x >= x, msg);
            x = r->Max.x;
        }
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, m.content_right, m.layers.Max.x, msg);
        const float regions_full_w = m.regions.GetWidth();
        int lvl = -1;
        const ImVec4 grp = ui_table_tool_test_menubar_right(&lvl);
        TEST_ASSERT_EQUAL_INT_MESSAGE(UI_MENUBAR_LEVEL_FULL, lvl, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, m.prev.Min.x, grp.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, m.layers.Max.x, grp.z, msg);

        /* klik: přepínač obrátí stav, tlačítko hlásí stisk, zakázané ne */
        const bool regions_before = m.regions_on;
        for (int k = 0; k < 2; k++) {
            const ImVec2 p = (k == 0) ? m.regions.GetCenter() : m.prev.GetCenter();
            io.AddMousePosEvent(p.x, p.y);
            ut_menubar_frame(&m, wide, true);
            io.AddMouseButtonEvent(0, true);
            ut_menubar_frame(&m, wide, true);
            io.AddMouseButtonEvent(0, false);
            ut_menubar_frame(&m, wide, true);
            ut_menubar_frame(&m, wide, true);
        }
        TEST_ASSERT_TRUE_MESSAGE(m.regions_on != regions_before, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, m.presses, msg);
        io.AddMousePosEvent(-100.0f, -100.0f);
        ut_menubar_frame(&m, wide, true);

        /* zužování: úroveň jen roste, projde všechny tři, nic nepřekryje nabídky ani nepřesáhne okraj */
        const float need = m.need;
        TEST_ASSERT_TRUE_MESSAGE(need > 0.0f && need < wide, msg);
        int last_level = UI_MENUBAR_LEVEL_FULL;
        bool seen[UI_MENUBAR_LEVEL__COUNT] = {false, false, false};
        for (float w = wide; w >= need; w -= ui_px(6.0f)) {
            for (int i = 0; i < 2; i++) ut_menubar_frame(&m, w, true);
            snprintf(msg, sizeof(msg), "scale %.3f width %.0f level %d", ui_scale_get(), w, m.level);
            TEST_ASSERT_TRUE_MESSAGE(m.level >= last_level, msg);
            last_level = m.level;
            seen[m.level] = true;
            TEST_ASSERT_TRUE_MESSAGE(m.prev.Min.x >= m.menu_last.Max.x, msg);
            TEST_ASSERT_TRUE_MESSAGE(m.layers.Max.x <= m.content_right + 0.5f, msg);
            TEST_ASSERT_TRUE_MESSAGE(m.next.Min.x >= m.prev.Max.x && m.regions.Min.x >= m.next.Max.x && m.layers.Min.x >= m.regions.Max.x, msg);
            if (m.level == UI_MENUBAR_LEVEL_FULL) TEST_ASSERT_TRUE_MESSAGE(m.text.Min.x >= m.next.Max.x && m.regions.Min.x >= m.text.Max.x, msg);
            if (m.level == UI_MENUBAR_LEVEL_NO_TEXT) TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, regions_full_w, m.regions.GetWidth(), msg);
            if (m.level == UI_MENUBAR_LEVEL_ICONS) TEST_ASSERT_TRUE_MESSAGE(m.regions.GetWidth() < regions_full_w * 0.6f, msg);
        }
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(seen[0] && seen[1] && seen[2], msg);

        /* nejmenší šířka z ui_menubar_right_end(): jen ikony, vejde se */
        for (int i = 0; i < 3; i++) ut_menubar_frame(&m, need, true);
        TEST_ASSERT_EQUAL_INT_MESSAGE(UI_MENUBAR_LEVEL_ICONS, m.level, msg);
        TEST_ASSERT_TRUE_MESSAGE(m.prev.Min.x >= m.menu_last.Max.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(m.layers.Max.x <= m.content_right + 0.5f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, plain.bar.GetHeight(), m.bar.GetHeight(), msg);

        /* jen ikona: popisek je první řádek bubliny */
        io.AddMousePosEvent(m.regions.GetCenter().x, m.regions.GetCenter().y);
        bool tip_seen = false;
        for (int i = 0; i < 60 && !tip_seen; i++) {
            ut_menubar_frame(&m, need, true);
            const char *tip = ui_widgets_test_tooltip_text();
            tip_seen = tip && strncmp(tip, "Regions\n", 8) == 0;
        }
        TEST_ASSERT_TRUE_MESSAGE(tip_seen, msg);
        io.AddMousePosEvent(-100.0f, -100.0f);
        for (int i = 0; i < 2; i++) ut_menubar_frame(&m, wide, true);
    }
    ut_context_destroy(ctx);
}

/** @brief Vstupní bod testů. */
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_filter_match);
    RUN_TEST(test_filter_field_geometry);
    RUN_TEST(test_select_all_tristate);
    RUN_TEST(test_toolbar_right_alignment);
    RUN_TEST(test_empty_state_centered);
    RUN_TEST(test_empty_state_hint_lines_centered);
    RUN_TEST(test_confirm_modal_result);
    RUN_TEST(test_confirm_modal_line_height);
    RUN_TEST(test_confirm_modal_keys_not_seen_below);
    RUN_TEST(test_cell_double_click);
    RUN_TEST(test_follow_scroll_up_disables);
    RUN_TEST(test_labeled_row_baseline);
    RUN_TEST(test_record_strip_geometry);
    RUN_TEST(test_toolbar_empty_right_group);
    RUN_TEST(test_toolbar_stable_with_filter_text);
    RUN_TEST(test_toolbar_stable_with_total_change);
    RUN_TEST(test_filter_field_error_frame);
    RUN_TEST(test_tool_table_inline_height);
    RUN_TEST(test_statusline_tone);
    RUN_TEST(test_tabs_bar_marks);
    RUN_TEST(test_notice_bar_and_static_cells);
    RUN_TEST(test_message_modal_keys);
    RUN_TEST(test_cell_bar_and_header_tips);
    RUN_TEST(test_statusline_led);
    RUN_TEST(test_statusline_led_toggles);
    RUN_TEST(test_statusline_state);
    RUN_TEST(test_icon_button_styled_no_nav_focus);
    RUN_TEST(test_toggle_off_text_color);
    RUN_TEST(test_menubar_right_group);
    return UNITY_END();
}
