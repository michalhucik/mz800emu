/**
 * @file   test_uikit_form.cpp
 * @brief  Testy sdílených prvků formulářů (src/ui-imgui/uikit/ui_form a ui_widgets).
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení a plní
 * seznamy kreslení (uf_context_create()). Geometrie se čte z obdélníků
 * položek ImGui, barvy a vykreslený text z vrcholů seznamu kreslení okna.
 * Vstup myši a klávesnice se simuluje událostmi ImGuiIO, každá událost má
 * svůj snímek. Písma se berou z MZTEST_UI_RES_DIR (adresář
 * ui_resources/imgui zdrojového stromu); bez nich testy běží s vestavěným
 * písmem (kontrola neproporcionálního písma u posuvníku se pak vynechá).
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

#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_shortcut.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"


extern "C" {
#include "unity.h"
}

/** @brief Šířka testovacího okna v logických px (výchozí šířka okna nastavení). */
#define UF_WIN_W 420.0f

/** @brief Právě platná šířka testovacího okna v logických px. */
static float s_win_w = UF_WIN_W;
/** @brief Byla načtena písma aplikace (jinak vestavěné písmo ImGui)? */
static bool s_fonts_loaded = false;

/** @brief Dvojice složek měřítka UI, ve kterých se geometrie ověřuje. */
static const struct {
    float monitor; /**< měřítko monitoru */
    int percent;   /**< ruční měřítko v procentech */
} k_scales[] = {{1.0f, 100}, {1.75f, 100}, {1.0f, 75}, {1.75f, 150}};

/** @brief Počet položek k_scales. */
#define UF_SCALE_COUNT ((int)(sizeof(k_scales) / sizeof(k_scales[0])))

/** @brief Příprava před testem (rozhraní Unity): měřítko UI 1,0 a výchozí šířka okna. */
void setUp(void)
{
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_win_w = UF_WIN_W;
}

static void uf_context_destroy(ImGuiContext *ctx);

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) uf_context_destroy(ImGui::GetCurrentContext());
}

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace a s navigací klávesnicí.
 * @return Vytvořený kontext (je aktuální); ruší ho uf_context_destroy().
 * @post s_fonts_loaded říká, zda se písma aplikace načetla.
 */
static ImGuiContext *uf_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(4000.0f, 3000.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    s_fonts_loaded = ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z uf_context_create().
 * @param ctx Kontext; textury atlasu se označí za zrušené (renderer neexistuje).
 */
static void uf_context_destroy(ImGuiContext *ctx)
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
static void uf_set_scale(int index)
{
    ui_scale_set_monitor(k_scales[index].monitor);
    ui_scale_set_user_percent(k_scales[index].percent);
    ui_scale_apply_to_imgui();
}

/**
 * @brief Jeden snímek s testovacím oknem šířky s_win_w, jehož obsah kreslí @p draw.
 * @param draw Funkce bez parametrů volaná uvnitř okna.
 */
template <typename F> static void uf_frame(F draw)
{
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(20.0f, 20.0f));
    ImGui::SetNextWindowSize(ImVec2(ui_px(s_win_w), ui_px(900.0f)));
    ImGui::Begin("Form###uf_win", NULL, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_HorizontalScrollbar);
    draw();
    ImGui::End();
    ImGui::EndFrame();
}

/**
 * @brief Klikne levým tlačítkem na bod (čtyři snímky).
 * @param p    Bod v souřadnicích obrazovky.
 * @param draw Obsah okna jako u uf_frame().
 */
template <typename F> static void uf_click(ImVec2 p, F draw)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    uf_frame(draw);
    io.AddMouseButtonEvent(0, true);
    uf_frame(draw);
    io.AddMouseButtonEvent(0, false);
    uf_frame(draw);
    uf_frame(draw);
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key  Klávesa.
 * @param draw Obsah okna jako u uf_frame().
 */
template <typename F> static void uf_key(ImGuiKey key, F draw)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    uf_frame(draw);
    io.AddKeyEvent(key, false);
    uf_frame(draw);
}

/** @brief Obdélník poslední položky ImGui. */
static ImRect uf_item_rect(void)
{
    return ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
}

/** @brief Střed obdélníku. */
static ImVec2 uf_center(const ImRect &r)
{
    return ImVec2(floorf((r.Min.x + r.Max.x) * 0.5f), floorf((r.Min.y + r.Max.y) * 0.5f));
}

/** @brief Pravý okraj obsahu okna v souřadnicích obrazovky (kurzor + zbývající šířka). */
static float uf_content_right(void)
{
    return ImGui::GetCursorScreenPos().x + floorf(ImGui::GetContentRegionAvail().x);
}

/**
 * @brief Je mezi vrcholy seznamu kreslení okna vrchol dané barvy uvnitř obdélníku?
 * @param vtx_from Index prvního zkoumaného vrcholu (velikost VtxBuffer před kreslením prvku).
 * @param r        Obdélník (zvětší se o 1 px kvůli vyhlazeným hranám).
 * @param col      Hledaná barva (přesná shoda včetně alfy).
 */
static bool uf_has_color(int vtx_from, ImRect r, ImU32 col)
{
    const ImDrawList *dl = ImGui::GetWindowDrawList();
    r.Expand(1.0f);
    for (int i = vtx_from; i < dl->VtxBuffer.Size; i++)
        if (dl->VtxBuffer[i].col == col && r.Contains(dl->VtxBuffer[i].pos)) return true;
    return false;
}

/** @brief Počet vrcholů seznamu kreslení současného okna. */
static int uf_vtx_count(void)
{
    return ImGui::GetWindowDrawList()->VtxBuffer.Size;
}

static int uf_color_extent(int vtx_from, ImU32 col, float *x0, float *x1);

/**
 * @brief Pole, kombo a posuvník ve třech řádcích formuláře mají společnou levou i pravou hranu.
 *
 * V každém měřítku navíc: výška prvku je přesně ui_px(UI_CONTROL_H), rozteč
 * řádků ui_px(UI_CONTROL_H) + ui_px(UI_ROW_GAP), pravá hrana prvků je pravý
 * okraj obsahu okna a ui_form_control_width() dává šířku prvků.
 */
static void test_form_controls_share_edges(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"Name", "Mode", "Compression level"};
    static const char *items[] = {"Basic", "Advanced"};
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        char buf[32] = "quicksave";
        int mode = 0, level = 6;
        ImRect field, combo, slider;
        float right = 0.0f, control_w = 0.0f;
        bool opened = false;
        auto draw = [&]() {
            right = uf_content_right();
            opened = ui_form_begin("edges", labels, 3);
            if (!opened) return;
            control_w = ui_form_control_width();
            ui_form_row(labels[0]);
            ImGui::InputText("##name", buf, sizeof(buf));
            field = uf_item_rect();
            ui_form_row(labels[1]);
            ImGui::Combo("##mode", &mode, items, 2);
            combo = uf_item_rect();
            ui_form_row(labels[2]);
            ImGui::SliderInt("##level", &level, 0, 9);
            slider = uf_item_rect();
            ui_form_end();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, field.Min.x, combo.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, field.Min.x, slider.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, field.Max.x, combo.Max.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, field.Max.x, slider.Max.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, right, field.Max.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, control_w, field.GetWidth(), msg);
        TEST_ASSERT_TRUE_MESSAGE(field.GetWidth() >= ui_px(UI_FORM_CONTROL_MIN_W), msg);
        /* výška prvku a rozteč řádků přesně z tokenů, na celých pixelech */
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), field.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), combo.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), slider.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H) + ui_px(UI_ROW_GAP), combo.Min.y - field.Min.y, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H) + ui_px(UI_ROW_GAP), slider.Min.y - combo.Min.y, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(floorf(field.Min.x), field.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(floorf(field.Min.y), field.Min.y, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Účaří popisku a textu v poli se liší nejvýš o 1 px.
 *
 * Popisek i text pole se kreslí stejným písmem, stačí tedy porovnat horní
 * hrany textu: obdélník popisku proti rámu pole posunutému o svislý okraj.
 * Hlídá i oddíl a nápovědu: nadpis oddílu leží nad řádkem, nápověda pod
 * prvkem ve sloupci prvků.
 */
static void test_form_label_baseline(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"File name"};
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        char buf[32] = "quicksave";
        ImRect label, field, section, hint;
        float pad_y = 0.0f, form_x = 0.0f;
        bool opened = false;
        auto draw = [&]() {
            form_x = ImGui::GetCursorScreenPos().x;
            opened = ui_form_begin("baseline", labels, 1);
            if (!opened) return;
            ui_form_section("Quick save");
            section = uf_item_rect();
            ui_form_row(labels[0]);
            label = uf_item_rect();
            pad_y = ImGui::GetStyle().FramePadding.y;
            ImGui::InputText("##name", buf, sizeof(buf));
            field = uf_item_rect();
            ui_form_hint("Without the extension.");
            hint = uf_item_rect();
            ui_form_end();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, floorf(field.Min.y + pad_y), floorf(label.Min.y), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, form_x, label.Min.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(label.Max.x <= field.Min.x, msg);
        /* oddíl nad řádkem přes šířku formuláře, mezera pod ním UI_ROW_GAP */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, form_x, section.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, field.Max.x, section.Max.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_ROW_GAP), field.Min.y - section.Max.y, msg);
        /* nápověda pod prvkem, ve sloupci prvků, menším písmem */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, field.Min.x, hint.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_FORM_HINT_GAP), hint.Min.y - field.Max.y, msg);
        TEST_ASSERT_TRUE_MESSAGE(hint.Max.x <= field.Max.x + 1.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(hint.GetHeight() < label.GetHeight(), msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Popisek o 60 znacích se nepřekrývá s polem a řádek je vyšší než jednořádkový.
 *
 * Sloupec popisků se rozšíří nejvýš na UI_FORM_LABEL_MAX_FRAC šířky
 * formuláře, delší popisek se zalomí; další řádek začíná až pod ním.
 */
static void test_form_long_label(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"A very long translated label that does not fit the column", "Short"};
    TEST_ASSERT_TRUE(strlen(labels[0]) >= 57);
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        char a[16] = "", b[16] = "";
        ImRect label1, field1, label2, field2;
        float form_x = 0.0f, right = 0.0f, font = 0.0f;
        bool opened = false;
        auto draw = [&]() {
            form_x = ImGui::GetCursorScreenPos().x;
            right = uf_content_right();
            font = ImGui::GetFontSize();
            opened = ui_form_begin("long", labels, 2);
            if (!opened) return;
            ui_form_row(labels[0]);
            label1 = uf_item_rect();
            ImGui::InputText("##a", a, sizeof(a));
            field1 = uf_item_rect();
            ui_form_row(labels[1]);
            label2 = uf_item_rect();
            ImGui::InputText("##b", b, sizeof(b));
            field2 = uf_item_rect();
            ui_form_end();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        TEST_ASSERT_TRUE_MESSAGE(label1.Max.x <= field1.Min.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(label1.Min.x >= form_x - 1.0f, msg);
        /* popisek je zalomený: aspoň dva řádky textu */
        TEST_ASSERT_TRUE_MESSAGE(label1.GetHeight() >= 2.0f * font - 1.0f, msg);
        /* sloupec popisků nepřesáhne svůj podíl, pole zůstává u pravého okraje */
        TEST_ASSERT_TRUE_MESSAGE(field1.Min.x - form_x <= ceilf((right - form_x) * UI_FORM_LABEL_MAX_FRAC) + 1.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, right, field1.Max.x, msg);
        /* řádek je vyšší než jednořádkový a další řádek začíná pod popiskem */
        TEST_ASSERT_TRUE_MESSAGE(field2.Min.y - field1.Min.y > ui_px(UI_CONTROL_H) + ui_px(UI_ROW_GAP), msg);
        TEST_ASSERT_TRUE_MESSAGE(label2.Min.y >= label1.Max.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, field1.Min.x, field2.Min.x, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Při šířce okna 60 % výchozí se žádné dva prvky formuláře nepřekrývají.
 *
 * Sloupec prvků se zúží nejvýš na UI_FORM_CONTROL_MIN_W; pak formulář
 * přeteče doprava (okno ukáže posuvník), sloupce se nepřekryjí.
 * Kontroluje se i ještě užší okno (30 %).
 */
static void test_form_narrow_window(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"Default directory", "Mode", "Compression level"};
    static const char *items[] = {"Basic", "Advanced"};
    static const float k_widths[] = {UF_WIN_W * 0.6f, UF_WIN_W * 0.3f};
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        for (float width : k_widths) {
            uf_set_scale(s);
            s_win_w = width;
            char buf[32] = "";
            int mode = 0, level = 6;
            bool check = false;
            ImRect r[8];
            int n = 0;
            bool opened = false;
            auto draw = [&]() {
                n = 0;
                opened = ui_form_begin("narrow", labels, 3);
                if (!opened) return;
                ui_form_row(labels[0]);
                r[n++] = uf_item_rect();
                ImGui::InputText("##dir", buf, sizeof(buf));
                r[n++] = uf_item_rect();
                ui_form_row(labels[1]);
                r[n++] = uf_item_rect();
                ImGui::Combo("##mode", &mode, items, 2);
                r[n++] = uf_item_rect();
                ui_form_row(labels[2]);
                r[n++] = uf_item_rect();
                ImGui::SliderInt("##level", &level, 0, 9);
                r[n++] = uf_item_rect();
                ui_form_row_nolabel();
                ui_checkbox("Include RAM disk content", &check);
                r[n++] = uf_item_rect();
                ui_form_end();
            };
            uf_frame(draw);
            uf_frame(draw);
            char msg[64];
            snprintf(msg, sizeof(msg), "scale %.3f width %.0f", (double)ui_scale_get(), (double)width);
            TEST_ASSERT_TRUE_MESSAGE(opened, msg);
            TEST_ASSERT_EQUAL_INT_MESSAGE(7, n, msg);
            for (int i = 0; i < n; i++) {
                TEST_ASSERT_TRUE_MESSAGE(r[i].GetWidth() > 0.0f && r[i].GetHeight() > 0.0f, msg);
                for (int j = i + 1; j < n; j++) TEST_ASSERT_FALSE_MESSAGE(r[i].Overlaps(r[j]), msg);
            }
            /* prvky drží nejmenší šířku a společné hrany */
            TEST_ASSERT_TRUE_MESSAGE(r[1].GetWidth() >= ui_px(UI_FORM_CONTROL_MIN_W), msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, r[1].Min.x, r[3].Min.x, msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, r[1].Max.x, r[5].Max.x, msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, r[1].Min.x, r[6].Min.x, msg);
            /* obsah přetekl: okno ukazuje vodorovný posuvník */
            TEST_ASSERT_TRUE_MESSAGE(ImGui::FindWindowByName("Form###uf_win")->ScrollbarX, msg);
        }
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Klik na prvek v zakázaném řádku nezmění hodnotu; v povoleném ano.
 *
 * Zakázaný řádek je navíc poznat: popisek i prvek se kreslí zeslabenou
 * barvou (alfa menší než u povoleného).
 */
static void test_form_disabled_row(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"Frozen pause limit", "Other speed"};
    bool off = false, on = false;
    int changes = 0;
    ImRect r_off, r_on, l_off, l_on;
    bool dim_label = false, full_label = false;
    auto draw = [&]() {
        if (!ui_form_begin("disabled", labels, 2)) return;
        const ImU32 text_full = ImGui::GetColorU32(ImGuiCol_Text);
        ui_form_disabled_begin(true);
        int v0 = uf_vtx_count();
        ui_form_row(labels[0]);
        l_off = uf_item_rect();
        dim_label = !uf_has_color(v0, l_off, text_full);
        if (ui_checkbox("Enabled##off", &off)) changes++;
        r_off = uf_item_rect();
        ui_form_disabled_end();
        ui_form_disabled_begin(false);
        v0 = uf_vtx_count();
        ui_form_row(labels[1]);
        l_on = uf_item_rect();
        full_label = uf_has_color(v0, l_on, text_full);
        if (ui_checkbox("Enabled##on", &on)) changes++;
        r_on = uf_item_rect();
        ui_form_disabled_end();
        ui_form_end();
    };
    uf_frame(draw);
    uf_frame(draw);
    TEST_ASSERT_TRUE(r_off.GetWidth() > 0.0f);
    TEST_ASSERT_TRUE(dim_label);
    TEST_ASSERT_TRUE(full_label);
    TEST_ASSERT_EQUAL_FLOAT(ui_px(UI_CONTROL_H), r_on.GetHeight());

    uf_click(uf_center(r_off), draw);
    TEST_ASSERT_FALSE(off);
    TEST_ASSERT_EQUAL_INT(0, changes);
    /* klik na čtverec zaškrtávátka (levý okraj prvku) */
    uf_click(ImVec2(r_off.Min.x + ui_px(UI_CHECKBOX_SIZE) * 0.5f, uf_center(r_off).y), draw);
    TEST_ASSERT_FALSE(off);

    uf_click(uf_center(r_on), draw);
    TEST_ASSERT_TRUE(on);
    TEST_ASSERT_EQUAL_INT(1, changes);
    uf_context_destroy(ctx);
}

/**
 * @brief Tlačítka patičky: stejná šířka, Cancel vlevo a OK vpravo u pravého okraje obsahu, hlavní s výplní UI_COL_ACCENT_FILL.
 *
 * Hlídá i mezeru UI_ROW_GAP mezi tlačítky, nejmenší šířku, výšku prvku,
 * šířku podle delšího popisku, nápovědu vlevo od tlačítek a samostatné
 * ui_button(): hlavní má výplň UI_COL_ACCENT_FILL, běžné ne. Tlačítka jsou
 * na místě už v prvním snímku okna a ve snímku, kdy se popisek změní
 * (změna jazyka).
 */
static void test_footer_buttons(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int variant = 0;
        ImRect cancel, ok, plain, primary;
        float right = 0.0f, label_w = 0.0f;
        bool ok_accent = false, cancel_accent = true, plain_accent = true, primary_accent = false;
        auto draw = [&]() {
            const char *buttons[] = {variant ? "Discard all changes##Cancel" : "Cancel", "OK"};
            int v0 = uf_vtx_count();
            ui_button("Plain", UI_BUTTON_DEFAULT);
            plain = uf_item_rect();
            plain_accent = uf_has_color(v0, plain, UI_COL_ACCENT_FILL);
            ImGui::SameLine();
            v0 = uf_vtx_count();
            ui_button("Apply", UI_BUTTON_PRIMARY);
            primary = uf_item_rect();
            primary_accent = uf_has_color(v0, primary, UI_COL_ACCENT_FILL);

            right = uf_content_right();
            label_w = ImGui::CalcTextSize(buttons[0], NULL, true).x;
            ui_dialog_footer_begin("Changes apply to the next recording.", buttons, 2);
            v0 = uf_vtx_count();
            ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT);
            cancel = uf_item_rect();
            cancel_accent = uf_has_color(v0, cancel, UI_COL_ACCENT_FILL);
            v0 = uf_vtx_count();
            ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY);
            ok = uf_item_rect();
            ok_accent = uf_has_color(v0, ok, UI_COL_ACCENT_FILL);
            ui_dialog_footer_end();
        };
        /* frame 0: první snímek okna; frame 1: ustálený; frame 2: snímek, ve kterém se popisek změnil; frame 3: ustálený */
        for (int frame = 0; frame < 4; frame++) {
            variant = (frame >= 2) ? 1 : 0;
            uf_frame(draw);
            char msg[64];
            snprintf(msg, sizeof(msg), "scale %.3f frame %d", (double)ui_scale_get(), frame);
            TEST_ASSERT_TRUE_MESSAGE(ok.GetWidth() > 0.0f, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(cancel.GetWidth(), ok.GetWidth(), msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, right, ok.Max.x, msg);
            TEST_ASSERT_TRUE_MESSAGE(cancel.Min.x < ok.Min.x, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_ROW_GAP), ok.Min.x - cancel.Max.x, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(cancel.Min.y, ok.Min.y, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), ok.GetHeight(), msg);
            if (variant == 0) TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_FOOTER_BUTTON_MIN_W), ok.GetWidth(), msg);
            else TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ceilf(label_w) + ui_px(UI_FOOTER_BUTTON_PAD_W), ok.GetWidth(), msg);
            TEST_ASSERT_TRUE_MESSAGE(ok_accent, msg);
            TEST_ASSERT_FALSE_MESSAGE(cancel_accent, msg);
            TEST_ASSERT_TRUE_MESSAGE(primary_accent, msg);
            TEST_ASSERT_FALSE_MESSAGE(plain_accent, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), plain.GetHeight(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), primary.GetHeight(), msg);
            /* patička leží pod tlačítky o dvě mezery skupin a linku */
            TEST_ASSERT_TRUE_MESSAGE(ok.Min.y - plain.Max.y >= 2.0f * ui_px(UI_GROUP_GAP), msg);
        }
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Relativní jas barvy podle WCAG 2.2.
 * @param col Barva (alfa se nepoužívá).
 * @return Jas 0 až 1.
 */
static double uf_luminance(ImU32 col)
{
    const int ch[3] = {(int)((col >> IM_COL32_R_SHIFT) & 0xFF), (int)((col >> IM_COL32_G_SHIFT) & 0xFF), (int)((col >> IM_COL32_B_SHIFT) & 0xFF)};
    static const double k[3] = {0.2126, 0.7152, 0.0722};
    double lum = 0.0;
    for (int i = 0; i < 3; i++) {
        const double c = ch[i] / 255.0;
        lum += k[i] * ((c <= 0.04045) ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4));
    }
    return lum;
}

/**
 * @brief Kontrastní poměr dvou barev podle WCAG 2.2.
 * @param a První barva.
 * @param b Druhá barva.
 * @return Poměr 1 až 21.
 */
static double uf_contrast(ImU32 a, ImU32 b)
{
    const double la = uf_luminance(a), lb = uf_luminance(b);
    return (la > lb) ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}

/**
 * @brief Hlavní tlačítko: bílý text má na výplni kontrast nejméně 4,5:1 a výplň proti ploše okna nejméně 3:1.
 *
 * Text 4,5:1 platí i pod ukazatelem myši a při stisku; kontrast výplně
 * proti ploše okna v klidu a pod myší. UI_COL_ACCENT sám by text neunesl
 * (proto vlastní token výplně) - test to hlídá, aby se výplň nevrátila.
 */
static void test_primary_button_contrast(void)
{
    const ImU32 rest = ui_button_primary_fill(false, false);
    const ImU32 hover = ui_button_primary_fill(true, false);
    const ImU32 held = ui_button_primary_fill(false, true);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_ACCENT_FILL, rest);
    TEST_ASSERT_TRUE(hover != rest);
    TEST_ASSERT_TRUE(held != rest);
    TEST_ASSERT_TRUE(uf_contrast(UI_COL_ON_ACCENT, rest) >= 4.5);
    TEST_ASSERT_TRUE(uf_contrast(UI_COL_ON_ACCENT, hover) >= 4.5);
    TEST_ASSERT_TRUE(uf_contrast(UI_COL_ON_ACCENT, held) >= 4.5);
    TEST_ASSERT_TRUE(uf_contrast(rest, UI_COL_PANEL) >= 3.0);
    TEST_ASSERT_TRUE(uf_contrast(hover, UI_COL_PANEL) >= 3.0);
    TEST_ASSERT_TRUE(uf_contrast(UI_COL_ON_ACCENT, UI_COL_ACCENT) < 4.5);
}

/**
 * @brief Pole ve formuláři má plochu UI_COL_CARD a okraj barvy stylu; mimo formulář plochu stylu.
 */
static void test_form_field_surface(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"Name"};
    char a[16] = "", b[16] = "";
    bool in_card = false, out_card = true, colors_restored = false;
    auto draw = [&]() {
        const ImVec4 before = ImGui::GetStyle().Colors[ImGuiCol_FrameBg];
        int v0 = uf_vtx_count();
        ImGui::InputText("##outside", b, sizeof(b));
        out_card = uf_has_color(v0, uf_item_rect(), UI_COL_CARD);
        if (!ui_form_begin("surface", labels, 1)) return;
        ui_form_row(labels[0]);
        v0 = uf_vtx_count();
        ImGui::InputText("##inside", a, sizeof(a));
        in_card = uf_has_color(v0, uf_item_rect(), UI_COL_CARD);
        ui_form_end();
        const ImVec4 after = ImGui::GetStyle().Colors[ImGuiCol_FrameBg];
        colors_restored = before.x == after.x && before.y == after.y && before.z == after.z && before.w == after.w;
    };
    uf_frame(draw);
    uf_frame(draw);
    TEST_ASSERT_TRUE(in_card);
    TEST_ASSERT_FALSE(out_card);
    TEST_ASSERT_TRUE(colors_restored);
    uf_context_destroy(ctx);
}

/**
 * @brief Rozbalovací pole: šířka sloupce prvků a výška z tokenů, šipka vpravo vedlejší barvou, klik otevře roletu a volba změní hodnotu.
 */
static void test_combo_chevron_and_select(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"Mode"};
    static const char *items[] = {"Basic", "Incremental", "Rotational"};
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int mode = 0, changes = 0;
        ImRect combo;
        float control_w = 0.0f, chev_x0 = 0.0f, chev_x1 = 0.0f;
        int chev_n = 0;
        auto draw = [&]() {
            if (!ui_form_begin("combo", labels, 1)) return;
            control_w = ui_form_control_width();
            ui_form_row(labels[0]);
            const int v0 = uf_vtx_count();
            if (ui_combo("##mode", &mode, items, 3)) changes++;
            combo = uf_item_rect();
            chev_n = uf_color_extent(v0, ImGui::GetColorU32(UI_COL_TEXT_SECONDARY), &chev_x0, &chev_x1);
            ui_form_end();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), combo.GetHeight(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, control_w, combo.GetWidth(), msg);
        /* šipka: vrcholy vedlejší barvy jen v pravé části pole, uvnitř okraje */
        TEST_ASSERT_TRUE_MESSAGE(chev_n > 0, msg);
        TEST_ASSERT_TRUE_MESSAGE(chev_x0 >= combo.Max.x - ui_px(UI_CONTROL_PAD_X) - ui_px(UI_COMBO_CHEVRON) - 1.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(chev_x1 <= combo.Max.x - ui_px(UI_CONTROL_PAD_X) + 1.0f, msg);

        /* klik otevře roletu; druhá položka leží pod polem */
        uf_click(uf_center(combo), draw);
        TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen((ImGuiID)0, ImGuiPopupFlags_AnyPopupId), msg);
        const ImGuiWindow *popup = ImGui::GetCurrentContext()->OpenPopupStack[0].Window;
        TEST_ASSERT_NOT_NULL_MESSAGE(popup, msg);
        TEST_ASSERT_TRUE_MESSAGE(popup->Size.x >= combo.GetWidth() - 1.0f, msg);
        const float row_h = (popup->ContentSize.y) / 3.0f;
        uf_click(ImVec2(popup->Pos.x + popup->Size.x * 0.5f, popup->Pos.y + popup->WindowPadding.y + row_h * 1.5f), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, mode, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, changes, msg);
        TEST_ASSERT_FALSE_MESSAGE(ImGui::IsPopupOpen((ImGuiID)0, ImGuiPopupFlags_AnyPopupId), msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Šířka okna z ui_form_fit_window_width() stačí: popisek se nezalomí a sloupec prvků má žádanou šířku.
 *
 * Hlídá i meze (nejméně výchozí šířka, nejvýš UI_FORM_WINDOW_MAX_W), řádek
 * přes celou šířku (začíná na levé hraně formuláře) a oddělovací linku
 * (mezera UI_GROUP_GAP nad i pod).
 */
static void test_form_fit_window_width(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"Nach dem Laden des Schnappschusses", "Modus"};
    static const char *items[] = {"Immer pausieren", "Vorheriger Zustand"};
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        float win_w = 0.0f, combo_px = 0.0f, small_w = 0.0f, huge_w = 0.0f;
        ImRect label, combo, wide, above, below;
        float form_x = 0.0f, font = 0.0f;
        int mode = 0;
        bool check = false;
        auto draw = [&]() {
            form_x = ImGui::GetCursorScreenPos().x;
            font = ImGui::GetFontSize();
            if (!ui_form_begin("fit", labels, 2)) return;
            ui_form_row(labels[0]);
            label = uf_item_rect();
            ui_combo("##mode", &mode, items, 2);
            combo = uf_item_rect();
            ui_form_row_wide();
            ui_checkbox("Wide", &check);
            wide = uf_item_rect();
            ui_form_end();
            above = wide;
            ui_divider();
            ui_button("Below", UI_BUTTON_DEFAULT);
            below = uf_item_rect();
        };
        /* měření mimo okno: základní písmo UI */
        ImGui::NewFrame();
        combo_px = ui_combo_fit_width(items, 2);
        win_w = ui_form_fit_window_width(200.0f, labels, 2, combo_px);
        small_w = ui_form_fit_window_width(420.0f, NULL, 0, 10.0f);
        huge_w = ui_form_fit_window_width(420.0f, labels, 2, ui_px(5000.0f));
        ImGui::EndFrame();
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(420.0f, small_w, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(UI_FORM_WINDOW_MAX_W, huge_w, msg);
        TEST_ASSERT_TRUE_MESSAGE(win_w > 200.0f && win_w < UI_FORM_WINDOW_MAX_W, msg);

        /* testovací okno má okraj stylu, ne UI_WINDOW_PAD: obsah je o rozdíl okrajů širší, než funkce počítala */
        s_win_w = win_w;
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(label.GetHeight() < 1.5f * font, msg);
        TEST_ASSERT_TRUE_MESSAGE(combo.GetWidth() >= combo_px - 1.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, form_x, wide.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(2.0f * ui_px(UI_GROUP_GAP) + ui_border_px(), below.Min.y - above.Max.y, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Šířka řádku seznamu z ui_list_row_fit_width() stačí na text bez zkrácení.
 *
 * Řádek té šířky kreslí text celý: vrcholy barvy textu sahají aspoň do
 * šířky textu (zkrácený text by končil dřív a přidal výpustku).
 */
static void test_list_row_fit_width(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *text = "Systemstandard des Betriebssystems (auto)";
    float fit = 0.0f, text_w = 0.0f, x0 = 0.0f, x1 = 0.0f;
    ImRect row;
    int n = 0;
    auto draw = [&]() {
        fit = ui_list_row_fit_width(24.0f, text);
        text_w = ImGui::CalcTextSize(text).x;
        ImGui::SetNextItemWidth(fit);
        const int v0 = uf_vtx_count();
        ui_list_row("row", ImTextureID_Invalid, 24.0f, 16.0f, text, false);
        row = uf_item_rect();
        n = uf_color_extent(v0, ImGui::GetColorU32(UI_COL_TEXT), &x0, &x1);
    };
    s_win_w = 700.0f;
    uf_frame(draw);
    uf_frame(draw);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, fit, row.GetWidth());
    TEST_ASSERT_TRUE(x1 - x0 >= text_w - 4.0f);
    TEST_ASSERT_TRUE(x1 <= row.Max.x - ui_px(UI_LIST_ROW_PAD_X) - ui_px(UI_LIST_ROW_CHECK));
    uf_context_destroy(ctx);
}

/**
 * @brief Enter v okně stiskne hlavní tlačítko patičky.
 *
 * Hlídá: Enter vrátí true u hlavního tlačítka a ne u Cancel; v textovém
 * poli s vlastním Enter (ImGuiInputTextFlags_EnterReturnsTrue) patří Enter
 * poli; v běžném textovém poli Enter stiskne hlavní tlačítko; zakázané
 * hlavní tlačítko na Enter nereaguje; Enter s viditelným fokusem klávesnice
 * na Cancel stiskne Cancel, ne hlavní tlačítko.
 */
static void test_footer_enter_activates_primary(void)
{
    ImGuiContext *ctx = uf_context_create();
    char own[16] = "", plain[16] = "";
    int ok_count = 0, cancel_count = 0, own_enter = 0;
    bool ok_disabled = false;
    ImRect r_own, r_plain, r_cancel;
    auto draw = [&]() {
        ui_layout_push();
        ImGui::SetNextItemWidth(ui_px(200.0f));
        if (ImGui::InputText("##own", own, sizeof(own), ImGuiInputTextFlags_EnterReturnsTrue)) own_enter++;
        r_own = uf_item_rect();
        ImGui::SetNextItemWidth(ui_px(200.0f));
        ImGui::InputText("##plain", plain, sizeof(plain));
        r_plain = uf_item_rect();
        ui_layout_pop();
        static const char *buttons[] = {"Cancel", "OK"};
        ui_dialog_footer_begin(NULL, buttons, 2);
        if (ui_dialog_footer_button("Cancel", UI_BUTTON_DEFAULT)) cancel_count++;
        r_cancel = uf_item_rect();
        if (ok_disabled) ImGui::BeginDisabled();
        if (ui_dialog_footer_button("OK", UI_BUTTON_PRIMARY)) ok_count++;
        if (ok_disabled) ImGui::EndDisabled();
        ui_dialog_footer_end();
    };
    for (int i = 0; i < 3; i++) uf_frame(draw);
    TEST_ASSERT_EQUAL_INT(0, ok_count);

    uf_key(ImGuiKey_Enter, draw);
    TEST_ASSERT_EQUAL_INT(1, ok_count);
    TEST_ASSERT_EQUAL_INT(0, cancel_count);
    uf_key(ImGuiKey_KeypadEnter, draw);
    TEST_ASSERT_EQUAL_INT(2, ok_count);

    /* jiná klávesa hlavní tlačítko nestiskne */
    uf_key(ImGuiKey_A, draw);
    TEST_ASSERT_EQUAL_INT(2, ok_count);

    /* textové pole s vlastním Enter: Enter patří poli */
    uf_click(uf_center(r_own), draw);
    uf_key(ImGuiKey_Enter, draw);
    TEST_ASSERT_EQUAL_INT(1, own_enter);
    TEST_ASSERT_EQUAL_INT(2, ok_count);

    /* běžné textové pole: Enter pole opustí a stiskne hlavní tlačítko */
    uf_click(uf_center(r_plain), draw);
    uf_key(ImGuiKey_Enter, draw);
    TEST_ASSERT_EQUAL_INT(3, ok_count);
    TEST_ASSERT_EQUAL_INT(1, own_enter);

    /* zakázané hlavní tlačítko */
    ok_disabled = true;
    uf_key(ImGuiKey_Enter, draw);
    TEST_ASSERT_EQUAL_INT(3, ok_count);
    ok_disabled = false;

    /* fokus klávesnice na Cancel (Tab z pole): Enter stiskne Cancel */
    uf_click(uf_center(r_plain), draw);
    uf_key(ImGuiKey_Tab, draw);
    uf_frame(draw);
    TEST_ASSERT_EQUAL_INT(0, cancel_count);
    uf_key(ImGuiKey_Enter, draw);
    TEST_ASSERT_EQUAL_INT(1, cancel_count);
    TEST_ASSERT_EQUAL_INT(3, ok_count);
    (void)r_cancel;
    uf_context_destroy(ctx);
}

/* ================================================================
 * Pole cesty, přepínač, posuvník, klávesový štítek, řádek seznamu
 * ================================================================ */

/**
 * @brief Největší a nejmenší souřadnice x vrcholů dané barvy přidaných od daného indexu.
 * @param vtx_from Index prvního zkoumaného vrcholu.
 * @param col      Barva (přesná shoda včetně alfy).
 * @param[out] x0  Nejmenší x; beze změny, když žádný vrchol neodpovídá.
 * @param[out] x1  Největší x; beze změny, když žádný vrchol neodpovídá.
 * @return Počet odpovídajících vrcholů.
 */
static int uf_color_extent(int vtx_from, ImU32 col, float *x0, float *x1)
{
    const ImDrawList *dl = ImGui::GetWindowDrawList();
    int n = 0;
    for (int i = vtx_from; i < dl->VtxBuffer.Size; i++) {
        if (dl->VtxBuffer[i].col != col) continue;
        const float x = dl->VtxBuffer[i].pos.x;
        if (n == 0 || x < *x0) *x0 = x;
        if (n == 0 || x > *x1) *x1 = x;
        n++;
    }
    return n;
}

/**
 * @brief Pole cesty: klik na tlačítko nastaví browse_clicked; pole a tlačítko mají dohromady šířku prvku bez mezery.
 *
 * Hlídá i výšku prvku, šířku danou řádkem formuláře i SetNextItemWidth(),
 * že klik do pole tlačítko nestiskne a že psaní do pole vrací změnu.
 */
static void test_path_field_browse(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"Output folder"};
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        char buf[64] = "";
        char buf2[64] = "";
        bool browse = false;
        int browse_count = 0, change_count = 0;
        ImRect total, total2;
        ImVec4 field(0, 0, 0, 0), button(0, 0, 0, 0);
        float control_w = 0.0f;
        auto draw = [&]() {
            if (ui_form_begin("path", labels, 1)) {
                control_w = ui_form_control_width();
                ui_form_row(labels[0]);
                if (ui_path_field("dir", buf, sizeof(buf), "Default (screenshots folder)", &browse)) change_count++;
                if (browse) browse_count++;
                total = uf_item_rect();
                ui_widgets_test_path_rects(&field, &button, NULL);
                ui_form_end();
            }
            ImGui::SetNextItemWidth(ui_px(300.0f));
            ui_path_field("plain", buf2, sizeof(buf2), NULL, NULL);
            total2 = uf_item_rect();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(control_w > 0.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, control_w, total.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), total.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(total.Min.x, field.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(field.z, button.x, msg); /* mezi polem a tlačítkem není mezera */
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(total.Max.x, button.z, msg);
        TEST_ASSERT_TRUE_MESSAGE(button.z - button.x > 0.0f && field.z - field.x >= ui_px(UI_PATH_FIELD_MIN_W), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(total.Min.y, button.y, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(total.Max.y, button.w, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(300.0f), total2.GetWidth(), msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, browse_count, msg);

        uf_click(ImVec2((button.x + button.z) * 0.5f, (button.y + button.w) * 0.5f), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, browse_count, msg);
        TEST_ASSERT_FALSE_MESSAGE(browse, msg);

        /* klik do pole tlačítko nestiskne; psaní vrací změnu */
        uf_click(ImVec2(field.x + ui_px(20.0f), (field.y + field.w) * 0.5f), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, browse_count, msg);
        ImGui::GetIO().AddInputCharacter('a');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("a", buf, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, change_count, msg);
        uf_key(ImGuiKey_Escape, draw);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Zástupný text i cesta delší než pole se kreslí zkrácené: vykreslený text nepřesáhne vnitřní šířku pole.
 *
 * Šířka vykresleného textu se čte z vrcholů seznamu kreslení (barva
 * zástupného textu, barva textu). Krátká cesta se nezkracuje.
 */
static void test_path_field_ellipsis(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *k_hint = "Default (screenshots folder in the emulator home directory)";
    static const char *k_long = "C:/Users/Somebody/Documents/Emulators/Sharp MZ-800/screenshots/2026";
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        char buf[128] = "";
        bool browse = false;
        ImVec4 field(0, 0, 0, 0), text(0, 0, 0, 0);
        float x0 = 0.0f, x1 = 0.0f, pad = 0.0f, full_w = 0.0f;
        int n = 0;
        ImU32 col = 0;
        auto draw = [&]() {
            col = ImGui::GetColorU32(buf[0] ? ImGuiCol_Text : ImGuiCol_TextDisabled);
            pad = ui_px(UI_CONTROL_PAD_X);
            const int v0 = uf_vtx_count();
            ImGui::SetNextItemWidth(ui_px(240.0f));
            /* s cestou bez tlačítka: jeho popisek má barvu textu a do měření by se započítal */
            ui_path_field("dir", buf, sizeof(buf), k_hint, buf[0] ? NULL : &browse);
            n = uf_color_extent(v0, col, &x0, &x1);
            ui_widgets_test_path_rects(&field, NULL, &text);
            if (buf[0]) {
                UiMonoFontScope mono;
                full_w = ImGui::CalcTextSize(buf).x;
            } else {
                full_w = ImGui::CalcTextSize(k_hint).x;
            }
        };
        char msg[64];
        for (int variant = 0; variant < 3; variant++) {
            snprintf(buf, sizeof(buf), "%s", variant == 0 ? "" : (variant == 1 ? k_long : "C:/a"));
            uf_frame(draw);
            uf_frame(draw);
            snprintf(msg, sizeof(msg), "scale %.3f variant %d", (double)ui_scale_get(), variant);
            const float inner = (field.z - field.x) - 2.0f * pad;
            TEST_ASSERT_TRUE_MESSAGE(inner > 0.0f, msg);
            TEST_ASSERT_TRUE_MESSAGE(n > 0, msg);
            TEST_ASSERT_TRUE_MESSAGE(x0 >= field.x + pad - 1.0f, msg);
            TEST_ASSERT_TRUE_MESSAGE(x1 <= field.z - pad + 1.0f, msg);
            if (variant < 2) {
                TEST_ASSERT_TRUE_MESSAGE(full_w > inner, msg);
                TEST_ASSERT_TRUE_MESSAGE(text.z > text.x, msg);
                TEST_ASSERT_TRUE_MESSAGE(x1 - x0 <= inner + 1.0f, msg);
                /* zkrácený text využívá většinu pole (výpustka na konci, ne prázdné pole) */
                TEST_ASSERT_TRUE_MESSAGE(x1 - x0 >= inner * 0.6f, msg);
            } else {
                TEST_ASSERT_TRUE_MESSAGE(full_w <= inner, msg);
                TEST_ASSERT_EQUAL_FLOAT_MESSAGE(0.0f, text.z - text.x, msg);
            }
        }
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Segmentový přepínač: klik na druhý segment nastaví hodnotu 1 a vrátí true; šipka vlevo vrátí 0.
 *
 * Hlídá i meze šipek (bez přetočení), mezerník (další volba s přetočením),
 * stejnou šířku segmentů, výšku prvku, plochu a akcentní linku zvoleného
 * segmentu, šířku podle popisků bez SetNextItemWidth() a zakázaný stav.
 */
static void test_segmented_click_and_keys(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *labels[] = {"Whole frame", "Picture", "Custom"};
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int value = 0, natural_value = 0, off_value = 1, none_value = -1;
        int changes = 0, off_changes = 0, none_changes = 0;
        bool none_selected = false;
        ImRect bb, natural, off, none;
        int sel_seg = -1, accent_seg = -1; /* segment, ve kterém leží plocha výběru a akcentní linka; -1 = nekreslí se */
        float max_label = 0.0f;
        auto draw = [&]() {
            const int v0 = uf_vtx_count();
            ImGui::SetNextItemWidth(ui_px(300.0f));
            if (ui_segmented("area", labels, 3, &value)) changes++;
            bb = uf_item_rect();
            float a = 0.0f, b = 0.0f;
            const float w = bb.GetWidth() / 3.0f;
            sel_seg = uf_color_extent(v0, UI_COL_SELECTED, &a, &b) ? (int)floorf(((a + b) * 0.5f - bb.Min.x) / w) : -1;
            accent_seg = uf_color_extent(v0, UI_COL_ACCENT, &a, &b) ? (int)floorf(((a + b) * 0.5f - bb.Min.x) / w) : -1;
            max_label = 0.0f;
            for (const char *l : labels) max_label = ImMax(max_label, ImGui::CalcTextSize(l).x);
            ui_segmented("natural", labels, 3, &natural_value);
            natural = uf_item_rect();
            ImGui::BeginDisabled();
            ImGui::SetNextItemWidth(ui_px(300.0f));
            if (ui_segmented("off", labels, 3, &off_value)) off_changes++;
            off = uf_item_rect();
            ImGui::EndDisabled();
            const int v1 = uf_vtx_count();
            ImGui::SetNextItemWidth(ui_px(300.0f));
            if (ui_segmented("none", labels, 3, &none_value)) none_changes++;
            none = uf_item_rect();
            none_selected = uf_has_color(v1, none, UI_COL_SELECTED);
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(300.0f), bb.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), bb.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(3.0f * (ceilf(max_label) + 2.0f * ui_px(UI_BUTTON_PAD_X)), natural.GetWidth(), msg);
        /* záporná hodnota: žádný segment není zvolený a hodnota se sama nemění */
        TEST_ASSERT_FALSE_MESSAGE(none_selected, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, none_value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, sel_seg, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, accent_seg, msg);

        const float seg_w = bb.GetWidth() / 3.0f;
        uf_click(ImVec2(bb.Min.x + seg_w * 1.5f, uf_center(bb).y), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, changes, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, sel_seg, msg);
        /* klik na zvolený segment nic nemění */
        uf_click(ImVec2(bb.Min.x + seg_w * 1.5f, uf_center(bb).y), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, changes, msg);

        uf_key(ImGuiKey_LeftArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, changes, msg);
        uf_key(ImGuiKey_LeftArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, changes, msg);
        uf_key(ImGuiKey_RightArrow, draw);
        uf_key(ImGuiKey_RightArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, value, msg);
        uf_key(ImGuiKey_RightArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(4, changes, msg);
        /* mezerník: další volba, za poslední první */
        uf_key(ImGuiKey_Space, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(5, changes, msg);
        /* šipky nepřesunuly fokus na jiný prvek */
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, natural_value, msg);

        uf_click(ImVec2(off.Min.x + seg_w * 2.5f, uf_center(off).y), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, off_value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, off_changes, msg);

        /* klik do přepínače bez výběru zvolí segment pod ukazatelem, třeba hned první */
        uf_click(ImVec2(none.Min.x + seg_w * 0.5f, uf_center(none).y), draw);
        ImGui::GetIO().AddMousePosEvent(none.Max.x + ui_px(300.0f), none.Max.y + ui_px(300.0f));
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, none_value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, none_changes, msg);
        TEST_ASSERT_TRUE_MESSAGE(none_selected, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Posuvník s hodnotou: hodnota 6 je vykreslená neproporcionálním písmem; tažení mění hodnotu v mezích.
 *
 * Písmo se pozná ze šířky čtyřúhelníku glyfu "6" v seznamu kreslení
 * (shodná s glyfem neproporcionálního písma). Hlídá i klik na pole hodnoty
 * (hodnotu nemění) a klávesy Home, End a šipky.
 */
static void test_slider_value_box(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int value = 6, changes = 0;
        ImRect bb;
        float x0 = 0.0f, x1 = 0.0f, mono_w = 0.0f, text_w = 0.0f;
        int n = 0;
        auto draw = [&]() {
            const int v0 = uf_vtx_count();
            ImGui::SetNextItemWidth(ui_px(260.0f));
            if (ui_slider_int("level", &value, 0, 9)) changes++;
            bb = uf_item_rect();
            n = uf_color_extent(v0, ImGui::GetColorU32(UI_COL_TEXT), &x0, &x1);
            if (ui_font_mono()) {
                const ImFontGlyph *g = ui_font_mono()->GetFontBaked(ImGui::GetFontSize())->FindGlyph((ImWchar)'6');
                mono_w = g->X1 - g->X0;
            }
            const ImFontGlyph *g = ImGui::GetFontBaked()->FindGlyph((ImWchar)'6');
            text_w = g->X1 - g->X0;
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(260.0f), bb.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), bb.GetHeight(), msg);
        /* hodnota je jediný text v barvě hlavního textu: jeden glyf, čtyři vrcholy, v pravé části prvku */
        TEST_ASSERT_EQUAL_INT_MESSAGE(4, n, msg);
        TEST_ASSERT_TRUE_MESSAGE(x0 > bb.Max.x - ui_px(UI_SLIDER_VALUE_MIN_W) - 1.0f && x1 <= bb.Max.x, msg);
        if (s_fonts_loaded && ui_font_mono()) {
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, mono_w, x1 - x0, msg);
            if (fabsf(mono_w - text_w) > 0.25f) TEST_ASSERT_TRUE_MESSAGE(fabsf((x1 - x0) - text_w) > 0.2f, msg);
        }

        /* tažení: za levý okraj dá minimum, za pravý maximum, uvnitř hodnotu mezi nimi */
        ImGuiIO &io = ImGui::GetIO();
        const float cy = uf_center(bb).y;
        io.AddMousePosEvent(bb.Min.x + ui_px(30.0f), cy);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        uf_frame(draw);
        io.AddMousePosEvent(bb.Min.x - 500.0f, cy);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, value, msg);
        io.AddMousePosEvent(bb.Max.x + 500.0f, cy);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(9, value, msg);
        io.AddMousePosEvent(bb.Min.x + ui_px(80.0f), cy);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(value > 0 && value < 9, msg);
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(changes >= 3, msg);

        /* klávesy při fokusu */
        const int mid = value;
        uf_key(ImGuiKey_RightArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(mid + 1, value, msg);
        uf_key(ImGuiKey_LeftArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(mid, value, msg);
        uf_key(ImGuiKey_Home, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, value, msg);
        uf_key(ImGuiKey_LeftArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, value, msg);
        uf_key(ImGuiKey_End, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(9, value, msg);

        /* klik na pole hodnoty hodnotu nemění (začne zápis číslem, Esc ho ukončí) */
        value = 4;
        uf_click(ImVec2(bb.Max.x - ui_px(6.0f), cy), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(4, value, msg);
        uf_key(ImGuiKey_Escape, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(4, value, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Řádek seznamu: klik vrátí true; vybraný řádek má jiné pozadí než nevybraný.
 *
 * Hlídá i výšku řádku, návaznost řádků bez mezery, šířku přes obsah okna,
 * šipku dolů (posun fokusu) s klávesou Enter a šipku nahoru s mezerníkem.
 */
static void test_list_row_selection(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *names[] = {"System default (auto)", "English", "Deutsch", "Polski"};
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int sel = 1, presses = 0;
        ImRect r[4];
        bool bg[4] = {false, false, false, false};
        float right = 0.0f;
        auto draw = [&]() {
            right = uf_content_right();
            for (int i = 0; i < 4; i++) {
                const int v0 = uf_vtx_count();
                if (ui_list_row(names[i], ImTextureID_Invalid, 24.0f, 16.0f, names[i], sel == i)) {
                    sel = i;
                    presses++;
                }
                r[i] = uf_item_rect();
                bg[i] = uf_has_color(v0, r[i], UI_COL_SELECTED);
            }
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        for (int i = 0; i < 4; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_LIST_ROW_H), r[i].GetHeight(), msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, right, r[i].Max.x, msg);
            if (i > 0) TEST_ASSERT_EQUAL_FLOAT_MESSAGE(r[i - 1].Max.y, r[i].Min.y, msg);
        }
        TEST_ASSERT_TRUE_MESSAGE(!bg[0] && bg[1] && !bg[2] && !bg[3], msg);

        uf_click(uf_center(r[2]), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, sel, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, presses, msg);
        TEST_ASSERT_TRUE_MESSAGE(!bg[0] && !bg[1] && bg[2] && !bg[3], msg);

        /* klávesnice: šipka dolů posune fokus na další řádek, Enter ho vybere */
        uf_key(ImGuiKey_DownArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, sel, msg);
        uf_key(ImGuiKey_Enter, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(3, sel, msg);
        uf_key(ImGuiKey_UpArrow, draw);
        uf_key(ImGuiKey_UpArrow, draw);
        uf_key(ImGuiKey_Space, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, sel, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(3, presses, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Klávesový štítek a řádek nápovědy: štítek má výšku malého písma s okraji, text leží vpravo a zalomí se do okna.
 */
static void test_keycap_hint(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        s_win_w = 260.0f;
        ImRect cap, row, row2;
        float right = 0.0f, small = 0.0f, base = 0.0f;
        auto draw = [&]() {
            right = uf_content_right();
            base = ImGui::GetFontSize();
            ImGui::PushFont(NULL, UI_FONT_SMALL);
            small = ImGui::GetFontSize();
            ImGui::PopFont();
            ui_keycap("Alt+F");
            cap = uf_item_rect();
            ui_hint_keycap("Alt+Shift+F", "Record Changed Frames saves emulated frames into a new folder.");
            row = uf_item_rect();
            ui_hint_keycap("Alt+Q", "Short.");
            row2 = uf_item_rect();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(small < base, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(floorf(small + 2.0f * ui_px(UI_KEYCAP_PAD_Y)), cap.GetHeight(), msg);
        TEST_ASSERT_TRUE_MESSAGE(cap.GetWidth() > cap.GetHeight(), msg);
        /* dlouhý text se zalomil do okna: řádek je vyšší než štítek a nepřesahuje obsah */
        TEST_ASSERT_TRUE_MESSAGE(row.Max.x <= right + 1.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(row.GetHeight() >= 2.0f * small, msg);
        TEST_ASSERT_TRUE_MESSAGE(row2.GetHeight() < 2.0f * small, msg);
        TEST_ASSERT_TRUE_MESSAGE(row2.Min.y >= row.Max.y, msg);
    }
    uf_context_destroy(ctx);
}

/* ================================================================
 * Záložky, číselné pole s kroky, desetinný posuvník, ukazatel úrovně, přepínací tlačítko
 * ================================================================ */

/**
 * @brief Souřadnice textury prvního vrcholu dané barvy přidaného od daného indexu.
 * @param vtx_from Index prvního zkoumaného vrcholu.
 * @param col      Barva (přesná shoda včetně alfy).
 * @param[out] uv  Souřadnice textury; beze změny, když žádný vrchol neodpovídá.
 * @return true = vrchol nalezen.
 */
static bool uf_first_uv(int vtx_from, ImU32 col, ImVec2 *uv)
{
    const ImDrawList *dl = ImGui::GetWindowDrawList();
    for (int i = vtx_from; i < dl->VtxBuffer.Size; i++) {
        if (dl->VtxBuffer[i].col != col) continue;
        *uv = dl->VtxBuffer[i].uv;
        return true;
    }
    return false;
}

/** @brief Převede ImVec4 (x0, y0, x1, y1) na obdélník. */
static ImRect uf_rect4(const ImVec4 &v)
{
    return ImRect(v.x, v.y, v.z, v.w);
}

/**
 * @brief Záložky: klik a šipky přepnou aktivní záložku, kreslí se tělo jen té aktivní, Tab vede z lišty do těla.
 *
 * Hlídá i výšku lišty, pořadí záložek zleva doprava bez překryvu a to, že
 * šipka za poslední (před první) záložku nic nemění.
 */
static void test_tabs_switch_click_and_keys(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *names[] = {"General", "Transitions", "Time base"};
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int shown = -1, shown_count = 0;
        ImRect tab[3];
        ImGuiID field_id = 0;
        char buf[16] = "";
        bool opened = false;
        auto draw = [&]() {
            shown = -1;
            shown_count = 0;
            opened = ui_tabs_begin("tabs_keys");
            if (!opened) return;
            for (int i = 0; i < 3; i++) {
                const bool body = ui_tab(names[i]);
                tab[i] = uf_rect4(ui_widgets_test_tab_rect());
                if (!body) continue;
                ui_tabs_body_begin(names[i]);
                if (!ui_tabs_body_hidden()) {
                    shown = i;
                    shown_count++;
                }
                ImGui::SetNextItemWidth(ui_px(120.0f));
                ImGui::InputText("##field", buf, sizeof(buf));
                if (!ui_tabs_body_hidden()) field_id = ImGui::GetItemID();
                ui_tabs_body_end();
            }
            ui_tabs_end();
        };
        ui_tabs_request_select("tabs_keys", 0);
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, shown, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, shown_count, msg);
        for (int i = 0; i < 3; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_TAB_H), tab[i].GetHeight(), msg);
            if (i > 0) TEST_ASSERT_TRUE_MESSAGE(tab[i].Min.x >= tab[i - 1].Max.x, msg);
        }

        /* klik */
        uf_click(uf_center(tab[2]), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, shown, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, shown_count, msg);
        uf_click(uf_center(tab[1]), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, shown, msg);

        /* šipky při fokusu záložky */
        uf_key(ImGuiKey_RightArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, shown, msg);
        uf_key(ImGuiKey_RightArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, shown, msg);
        uf_key(ImGuiKey_LeftArrow, draw);
        uf_key(ImGuiKey_LeftArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, shown, msg);
        uf_key(ImGuiKey_LeftArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, shown, msg);

        /* Tab z aktivní záložky vede do těla, ne na další záložku */
        uf_key(ImGuiKey_Tab, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, shown, msg);
        TEST_ASSERT_TRUE_MESSAGE(field_id != 0, msg);
        TEST_ASSERT_TRUE_MESSAGE(GImGui->NavId == field_id || GImGui->ActiveId == field_id, msg);
        /* rozepsané pole pustit, aby další měřítko začalo bez aktivního prvku */
        ImGui::ClearActiveID();
        uf_frame(draw);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Tělo záložek má velikost největší ze dvou záložek při obou přepnutích; prvek pod záložkami se nehýbe.
 *
 * Hlídá i to, že se tělo nevybrané záložky kreslí skrytě jen v prvním
 * snímku (měření) a potom už vůbec.
 */
static void test_tabs_body_keeps_size(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        ImRect body, below, tab[2];
        int hidden_draws = 0, visible = -1;
        auto draw = [&]() {
            hidden_draws = 0;
            visible = -1;
            if (!ui_tabs_begin("tabs_size")) return;
            if (ui_tab("Small")) {
                ui_tabs_body_begin("small");
                if (ui_tabs_body_hidden()) hidden_draws++;
                else visible = 0;
                ImGui::Dummy(ImVec2(ui_px(100.0f), ui_px(40.0f)));
                ui_tabs_body_end();
            }
            tab[0] = uf_rect4(ui_widgets_test_tab_rect());
            if (ui_tab("Large")) {
                ui_tabs_body_begin("large");
                if (ui_tabs_body_hidden()) hidden_draws++;
                else visible = 1;
                ImGui::Dummy(ImVec2(ui_px(160.0f), ui_px(60.0f)));
                ImGui::Dummy(ImVec2(ui_px(120.0f), ui_px(60.0f)));
                ui_tabs_body_end();
            }
            tab[1] = uf_rect4(ui_widgets_test_tab_rect());
            ui_tabs_end();
            body = uf_item_rect();
            ImGui::Dummy(ImVec2(ui_px(10.0f), ui_px(10.0f)));
            below = uf_item_rect();
        };
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        ui_tabs_request_select("tabs_size", 0);
        uf_frame(draw);
        /* první snímek po změně měřítka: nevybraná záložka se měří skrytě */
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, hidden_draws, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, visible, msg);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, hidden_draws, msg);

        const float gap_y = ImGui::GetStyle().ItemSpacing.y;
        const float want_w = ui_px(160.0f);
        const float want_h = 2.0f * ui_px(60.0f) + gap_y;
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, want_w, body.GetWidth(), msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, want_h, body.GetHeight(), msg);
        /* tělo leží pod lištou s mezerou skupiny */
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(tab[0].Max.y + ui_px(UI_GROUP_GAP), body.Min.y, msg);
        const ImRect body0 = body, below0 = below;

        uf_click(uf_center(tab[1]), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, visible, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, hidden_draws, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(body0.GetWidth(), body.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(body0.GetHeight(), body.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(below0.Min.y, below.Min.y, msg);

        uf_click(uf_center(tab[0]), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, visible, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(body0.GetWidth(), body.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(body0.GetHeight(), body.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(below0.Min.y, below.Min.y, msg);
        TEST_ASSERT_TRUE_MESSAGE(below.Min.y >= body.Max.y, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Číselné pole s kroky: zápis mimo rozsah se ořízne až po dokončení pole; tlačítko + na maximu nic nemění.
 *
 * Hlídá i geometrii (pole a tlačítka výšky prvku na sebe navazují bez
 * mezery, tlačítka jsou čtverce), krok tlačítka -, opakování kroku při
 * držení, Esc (zápis zahodí) a zakázaný stav.
 */
static void test_stepper_clamp_on_commit(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int value = 500, changes = 0, off_value = 7;
        ImRect bb, field, minus, plus, off_plus;
        auto draw = [&]() {
            if (ui_stepper_int("size", &value, 1, 1000, 1, "1 - 1000")) changes++;
            bb = uf_item_rect();
            ImVec4 f, m, p;
            ui_widgets_test_stepper_rects(&f, &m, &p);
            field = uf_rect4(f);
            minus = uf_rect4(m);
            plus = uf_rect4(p);
            ImGui::BeginDisabled();
            ui_stepper_int("off", &off_value, 0, 10, 1, NULL);
            ui_widgets_test_stepper_rects(NULL, NULL, &p);
            off_plus = uf_rect4(p);
            ImGui::EndDisabled();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        const float h = ui_px(UI_CONTROL_H);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, field.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, minus.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, minus.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, plus.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(field.Max.x, minus.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(minus.Max.x, plus.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, bb.GetHeight(), msg);
        /* text rozsahu leží vpravo od tlačítek */
        TEST_ASSERT_TRUE_MESSAGE(bb.Max.x > plus.Max.x + ui_px(UI_STEPPER_HINT_GAP), msg);

        /* zápis 99999: hodnota se nemění, dokud pole není dokončené */
        ImGuiIO &io = ImGui::GetIO();
        uf_click(uf_center(field), draw);
        for (int i = 0; i < 5; i++) {
            io.AddInputCharacter('9');
            uf_frame(draw);
        }
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(500, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, changes, msg);
        uf_key(ImGuiKey_Enter, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1000, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, changes, msg);

        /* + na maximu nic nezmění */
        uf_click(uf_center(plus), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1000, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, changes, msg);
        /* - ubere krok */
        uf_click(uf_center(minus), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(999, value, msg);

        /* Esc zápis zahodí */
        uf_click(uf_center(field), draw);
        io.AddInputCharacter('7');
        uf_frame(draw);
        uf_frame(draw);
        uf_key(ImGuiKey_Escape, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(999, value, msg);

        /* držení - opakuje krok */
        value = 500;
        const ImVec2 c = uf_center(minus);
        io.AddMousePosEvent(c.x, c.y);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        for (int i = 0; i < 90; i++) uf_frame(draw);
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(value < 498, msg);
        TEST_ASSERT_TRUE_MESSAGE(value >= 1, msg);

        /* zakázané pole na klik nereaguje */
        uf_click(uf_center(off_plus), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(7, off_value, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Desetinný posuvník: hodnota ve formátu "%.1f dB", tažení zaokrouhluje na formát, dvojklik vrátí reset.
 *
 * Text "-6.0 dB" se pozná z počtu glyfů v barvě hlavního textu (šest
 * viditelných znaků). Hlídá i posuvník bez resetu (dvojklik jen táhne)
 * a značku s přichycením (ui_slider_float_mark()).
 */
static void test_slider_float_format_and_reset(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        float value = -6.0f, plain = -30.0f, master = 150.0f;
        int n = 0;
        ImRect bb, track, box, plain_track, plain_box, master_track, master_box;
        auto draw = [&]() {
            ImVec4 t, b;
            const int v0 = uf_vtx_count();
            ImGui::SetNextItemWidth(ui_px(300.0f));
            ui_slider_float("gain", &value, -60.0f, 0.0f, "%.1f dB", 0.0f);
            bb = uf_item_rect();
            float a = 0.0f, c = 0.0f;
            n = uf_color_extent(v0, ImGui::GetColorU32(UI_COL_TEXT), &a, &c);
            ui_widgets_test_slider_rects(&t, &b);
            track = uf_rect4(t);
            box = uf_rect4(b);
            ImGui::SetNextItemWidth(ui_px(300.0f));
            ui_slider_set_next_value_width(ui_px(120.0f));
            ui_slider_float("plain", &plain, -60.0f, 0.0f, "%.1f dB", UI_SLIDER_NO_RESET);
            ui_widgets_test_slider_rects(&t, &b);
            plain_track = uf_rect4(t);
            plain_box = uf_rect4(b);
            ImGui::SetNextItemWidth(ui_px(300.0f));
            ui_slider_float_mark("master", &master, 0.0f, 200.0f, "%.0f %%", 100.0f, 100.0f, 4.0f);
            ui_widgets_test_slider_rects(&t, &b);
            master_track = uf_rect4(t);
            master_box = uf_rect4(b);
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(300.0f), bb.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), bb.GetHeight(), msg);
        /* "-6.0 dB": šest viditelných glyfů */
        TEST_ASSERT_EQUAL_INT_MESSAGE(6 * 4, n, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(bb.Max.x, box.Max.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(track.Max.x < box.Min.x, msg);
        /* vyžádaná šířka pole hodnoty platí jen pro jeden posuvník */
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(120.0f), plain_box.GetWidth(), msg);
        TEST_ASSERT_TRUE_MESSAGE(master_box.GetWidth() < ui_px(120.0f), msg);

        /* tažení zaokrouhluje na desetiny */
        ImGuiIO &io = ImGui::GetIO();
        const float knob = ui_px(UI_SLIDER_KNOB_R);
        const float cy = uf_center(bb).y;
        const float x0 = track.Min.x + knob, x1 = track.Max.x - knob;
        io.AddMousePosEvent(x0 + (x1 - x0) * 0.337f, cy);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        uf_frame(draw);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(value < -30.0f && value > -50.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.001f, roundf(value * 10.0f), value * 10.0f, msg);

        /* šipka = jednotka posledního místa formátu */
        const float before = value;
        uf_key(ImGuiKey_RightArrow, draw);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.001f, before + 0.1f, value, msg);

        /* dvojklik vrátí reset (0 dB) */
        for (int i = 0; i < 40; i++) uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(0.0f, value, msg);
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(0.0f, value, msg);

        /* bez resetu dvojklik jen táhne */
        for (int i = 0; i < 40; i++) uf_frame(draw);
        const float px0 = plain_track.Min.x + knob, px1 = plain_track.Max.x - knob;
        io.AddMousePosEvent(px0 + (px1 - px0) * 0.25f, uf_center(plain_track).y);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.5f, -45.0f, plain, msg);

        /* značka: tažení na 102 % se přichytí na 100 %, na 110 % ne */
        for (int i = 0; i < 40; i++) uf_frame(draw);
        const float mx0 = master_track.Min.x + knob, mx1 = master_track.Max.x - knob;
        io.AddMousePosEvent(mx0 + (mx1 - mx0) * 0.51f, uf_center(master_track).y);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(100.0f, master, msg);
        io.AddMousePosEvent(mx0 + (mx1 - mx0) * 0.55f, uf_center(master_track).y);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.5f, 110.0f, master, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.001f, roundf(master), master, msg);
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        uf_frame(draw);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Posuvník s krokem: 0,5 až 5 po 2 dá jen 0,5, 2,5, 4,5 a 5 (kraj mimo krok) tažením, šipkami i zápisem.
 */
static void test_slider_float_step(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        float value = 3.0f;
        ImRect track, box;
        auto draw = [&]() {
            ImVec4 t, b;
            ImGui::SetNextItemWidth(ui_px(300.0f));
            ui_slider_float_step("step", &value, 0.5f, 5.0f, 2.0f, "%.1f", UI_SLIDER_NO_RESET);
            ui_widgets_test_slider_rects(&t, &b);
            track = uf_rect4(t);
            box = uf_rect4(b);
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(3.0f, value, "the value is not touched without the user");

        /* tažení přes celou drážku: jen platné hodnoty, neklesají a projdou všechny */
        ImGuiIO &io = ImGui::GetIO();
        const float knob = ui_px(UI_SLIDER_KNOB_R);
        const float x0 = track.Min.x + knob, x1 = track.Max.x - knob;
        const float valid[4] = {0.5f, 2.5f, 4.5f, 5.0f};
        bool seen[4] = {false, false, false, false};
        io.AddMousePosEvent(x0, uf_center(track).y);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        uf_frame(draw);
        float last = 0.0f;
        for (int i = 0; i <= 60; i++) {
            io.AddMousePosEvent(x0 + (x1 - x0) * (float)i / 60.0f, uf_center(track).y);
            uf_frame(draw);
            uf_frame(draw);
            bool ok = false;
            for (int k = 0; k < 4; k++) {
                if (value == valid[k]) ok = seen[k] = true;
            }
            snprintf(msg, sizeof(msg), "scale %.3f, point %d, value %g", (double)ui_scale_get(), i, (double)value);
            TEST_ASSERT_TRUE_MESSAGE(ok && value >= last, msg);
            last = value;
        }
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        uf_frame(draw);
        for (int k = 0; k < 4; k++) TEST_ASSERT_TRUE_MESSAGE(seen[k], msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(5.0f, value, msg);

        /* šipky: z kraje mimo krok na sousední násobek a zpět */
        const float left[4] = {4.5f, 2.5f, 0.5f, 0.5f}, right[4] = {2.5f, 4.5f, 5.0f, 5.0f};
        for (int k = 0; k < 4; k++) {
            uf_key(ImGuiKey_LeftArrow, draw);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(left[k], value, msg);
        }
        for (int k = 0; k < 4; k++) {
            uf_key(ImGuiKey_RightArrow, draw);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(right[k], value, msg);
        }
        /* hodnota od aplikace mimo krok: nejbližší násobek ve směru šipky */
        value = 3.0f;
        uf_key(ImGuiKey_LeftArrow, draw);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(2.5f, value, msg);
        value = 3.0f;
        uf_key(ImGuiKey_RightArrow, draw);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(4.5f, value, msg);

        /* zápis číslem */
        const struct { const char *text; float want; } typed[3] = {{"3.1", 2.5f}, {"99", 5.0f}, {"0", 0.5f}};
        for (int k = 0; k < 3; k++) {
            uf_click(uf_center(box), draw);
            for (const char *p = typed[k].text; *p; p++) {
                io.AddInputCharacter((unsigned int)*p);
                uf_frame(draw);
            }
            uf_key(ImGuiKey_Enter, draw);
            uf_frame(draw);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(typed[k].want, value, typed[k].text);
        }
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Posuvník: zápis hodnoty číslem do pole hodnoty.
 *
 * Klik na pole hodnoty i Ctrl+klik na drážku začnou zápis; Enter hodnotu
 * potvrdí oříznutou do rozsahu a zaokrouhlenou na formát, Esc ji vrátí,
 * klik na jiný prvek ji potvrdí. Během psaní se hodnota nemění, poslední
 * položkou zůstává posuvník a prvek pod ním se neposune. Po zápisu jde
 * dál táhnout. Každý krok běží s asserty ImGui (ImGui::MarkItemEdited()
 * hlídá ID aktivního prvku), neúspěšný assert test ukončí.
 */
static void test_slider_value_entry(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int value = 4, changes = 0, edited = 0, clicks = 0;
        float gain = -6.0f;
        ImRect before_bb, bb, track, box, gain_bb, gain_box, below;
        auto draw = [&]() {
            ImVec4 t, b;
            if (ui_button("other", UI_BUTTON_DEFAULT)) clicks++;
            before_bb = uf_item_rect();
            ImGui::SetNextItemWidth(ui_px(260.0f));
            if (ui_slider_int("level", &value, 0, 9)) changes++;
            if (ImGui::IsItemEdited()) edited++;
            bb = uf_item_rect();
            ui_widgets_test_slider_rects(&t, &b);
            track = uf_rect4(t);
            box = uf_rect4(b);
            ImGui::SetNextItemWidth(ui_px(260.0f));
            ui_slider_float("gain", &gain, -60.0f, 0.0f, "%.1f dB", UI_SLIDER_NO_RESET);
            gain_bb = uf_item_rect();
            ui_widgets_test_slider_rects(NULL, &b);
            gain_box = uf_rect4(b);
            ImGui::TextUnformatted("below");
            below = uf_item_rect();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        ImGuiIO &io = ImGui::GetIO();
        const ImRect bb0 = bb, gain_bb0 = gain_bb, below0 = below;

        /* klik na pole hodnoty: zápis začne, hodnota se při psaní nemění, rozvržení drží */
        uf_click(uf_center(box), draw);
        TEST_ASSERT_TRUE_MESSAGE(ImGui::GetCurrentContext()->ActiveId != 0, msg);
        TEST_ASSERT_TRUE_MESSAGE(ImGui::GetIO().WantTextInput, msg);
        io.AddInputCharacter('7');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(4, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, changes, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(bb0.Min.x, bb.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(bb0.Max.x, bb.Max.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(bb0.Min.y, bb.Min.y, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(bb0.Max.y, bb.Max.y, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(gain_bb0.Min.x, gain_bb.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(gain_bb0.Min.y, gain_bb.Min.y, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(below0.Min.y, below.Min.y, msg);
        /* Enter potvrdí */
        uf_key(ImGuiKey_Enter, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(7, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, changes, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, edited, msg);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0, ImGui::GetCurrentContext()->ActiveId, msg);

        /* hodnota nad rozsah se ořízne */
        uf_click(uf_center(box), draw);
        io.AddInputCharacter('9');
        uf_frame(draw);
        io.AddInputCharacter('9');
        uf_frame(draw);
        uf_key(ImGuiKey_Enter, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(9, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, changes, msg);

        /* Esc zápis zahodí */
        uf_click(uf_center(box), draw);
        io.AddInputCharacter('2');
        uf_frame(draw);
        uf_frame(draw);
        uf_key(ImGuiKey_Escape, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(9, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, changes, msg);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0, ImGui::GetCurrentContext()->ActiveId, msg);

        /* Ctrl+klik na drážku: netáhne, začne zápis */
        const float cy = uf_center(track).y;
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        uf_frame(draw);
        uf_click(ImVec2(track.Min.x + ui_px(30.0f), cy), draw);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(9, value, msg);
        TEST_ASSERT_TRUE_MESSAGE(ImGui::GetIO().WantTextInput, msg);
        io.AddInputCharacter('3');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(9, value, msg);

        /* klik na jiný prvek zápis potvrdí (a prvek klik dostane) */
        uf_click(uf_center(before_bb), draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(3, value, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(3, changes, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, clicks, msg);

        /* po zápisu jde táhnout */
        io.AddMousePosEvent(track.Min.x + ui_px(30.0f), cy);
        uf_frame(draw);
        io.AddMouseButtonEvent(0, true);
        uf_frame(draw);
        io.AddMousePosEvent(track.Max.x + 500.0f, cy);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(9, value, msg);
        io.AddMouseButtonEvent(0, false);
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_FALSE_MESSAGE(ImGui::GetIO().WantTextInput, msg);

        /* desetinný posuvník: zaokrouhlení na formát, záporné číslo, oříznutí */
        uf_click(uf_center(gain_box), draw);
        for (const char *p = "-12.34"; *p; p++) {
            io.AddInputCharacter((unsigned int)*p);
            uf_frame(draw);
        }
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(-6.0f, gain, msg);
        uf_key(ImGuiKey_Enter, draw);
        uf_frame(draw);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.001f, -12.3f, gain, msg);
        uf_click(uf_center(gain_box), draw);
        io.AddInputCharacter('5');
        uf_frame(draw);
        uf_key(ImGuiKey_Enter, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(0.0f, gain, msg);
        /* text, který není číslo, hodnotu nezmění */
        uf_click(uf_center(gain_box), draw);
        io.AddInputCharacter('-');
        uf_frame(draw);
        uf_key(ImGuiKey_Enter, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(0.0f, gain, msg);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0, ImGui::GetCurrentContext()->ActiveId, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief S7 Z3a: najetí myší na drážku i na pole hodnoty posuvníku nedá hlášku ImGui o konfliktu ID.
 *
 * ImGui počítá volání ItemHoverable() s ID, které bylo minulý snímek pod
 * myší; počet nad 1 ukáže "Programmer error: N visible items with
 * conflicting ID!". Posuvník volal ItemHoverable() s týmž ID dvakrát
 * (v ButtonBehavior() drážky a pro pole hodnoty). Ověřuje se počítadlo
 * g.HoveredIdPreviousFrameItemCount po snímku a g.DebugDrawIdConflictsId
 * po dalším NewFrame() (podmínka hlášky), u celého i desetinného posuvníku
 * a u posuvníku se značkou, ve všech měřítkách. Drážka i pole se navíc
 * musí hlásit jako najeté (bublina a kurzor psaní se nesmí ztratit).
 */
static void test_slider_hover_no_id_conflict(void)
{
    ImGuiContext *ctx = uf_context_create();
    TEST_ASSERT_TRUE_MESSAGE(ImGui::GetIO().ConfigDebugHighlightIdConflicts, "ImGui must check ID conflicts as in the application");
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int level = 4;
        float gain = -6.0f, master = 100.0f;
        ImRect track[3], box[3];
        bool hovered[3] = {false, false, false};
        ImGuiID conflict = 0;
        auto draw = [&]() {
            ImVec4 t, b;
            /* podmínka hlášky: NewFrame() tohoto snímku našel v minulém snímku víc volání se stejným ID */
            conflict = GImGui->DebugDrawIdConflictsId;
            ImGui::SetNextItemWidth(ui_px(260.0f));
            ui_slider_int("level", &level, 0, 9);
            hovered[0] = ImGui::IsItemHovered();
            ui_widgets_test_slider_rects(&t, &b);
            track[0] = uf_rect4(t);
            box[0] = uf_rect4(b);
            ImGui::SetNextItemWidth(ui_px(260.0f));
            ui_slider_float("gain", &gain, -60.0f, 0.0f, "%.1f dB", 0.0f);
            hovered[1] = ImGui::IsItemHovered();
            ui_widgets_test_slider_rects(&t, &b);
            track[1] = uf_rect4(t);
            box[1] = uf_rect4(b);
            ImGui::SetNextItemWidth(ui_px(260.0f));
            ui_slider_float_mark("master", &master, 0.0f, 200.0f, "%.0f %%", 100.0f, 100.0f, 4.0f);
            hovered[2] = ImGui::IsItemHovered();
            ui_widgets_test_slider_rects(&t, &b);
            track[2] = uf_rect4(t);
            box[2] = uf_rect4(b);
        };
        uf_frame(draw);
        uf_frame(draw);
        ImGuiIO &io = ImGui::GetIO();
        for (int k = 0; k < 3; k++) {
            /* střed drážky, čtvrtina drážky a střed pole hodnoty */
            const ImVec2 points[3] = {uf_center(track[k]), ImVec2(floorf(track[k].Min.x + track[k].GetWidth() * 0.25f), uf_center(track[k]).y),
                                      uf_center(box[k])};
            for (int p = 0; p < 3; p++) {
                char msg[96];
                snprintf(msg, sizeof(msg), "scale %.3f, slider %d, point %d", (double)ui_scale_get(), k, p);
                io.AddMousePosEvent(points[p].x, points[p].y);
                uf_frame(draw);
                uf_frame(draw);
                uf_frame(draw);
                TEST_ASSERT_TRUE_MESSAGE(hovered[k], msg);
                TEST_ASSERT_TRUE_MESSAGE(GImGui->HoveredIdPreviousFrame != 0, msg);
                TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(1, GImGui->HoveredIdPreviousFrameItemCount, msg);
                TEST_ASSERT_EQUAL_UINT_MESSAGE(0, conflict, msg);
            }
        }
        io.AddMousePosEvent(-100.0f, -100.0f);
        uf_frame(draw);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Ukazatel úrovně: úroveň 0 nerozsvítí nic, 1 všechny segmenty; segmenty od warn_from výše mají jinou barvu.
 *
 * Segment je obdélník o čtyřech vrcholech, počty se čtou z barev vrcholů.
 * Hlídá i šířku, výšku řádku a šířku převzatou z ImGui::SetNextItemWidth().
 */
static void test_level_meter_segments(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        int off[4] = {0, 0, 0, 0}, green[4] = {0, 0, 0, 0}, amber[4] = {0, 0, 0, 0};
        ImRect bb[4];
        static const float levels[4] = {0.0f, 1.0f, 0.5f, 1.0f};
        static const float warns[4] = {0.75f, 0.75f, 0.75f, 2.0f};
        auto draw = [&]() {
            for (int i = 0; i < 4; i++) {
                const int v0 = uf_vtx_count();
                float a = 0.0f, b = 0.0f;
                ImGui::PushID(i);
                if (i == 3) {
                    ImGui::SetNextItemWidth(ui_px(200.0f));
                    ui_level_meter("meter", levels[i], warns[i], 0.0f);
                } else {
                    ui_level_meter("meter", levels[i], warns[i], 96.0f);
                }
                ImGui::PopID();
                bb[i] = uf_item_rect();
                off[i] = uf_color_extent(v0, ImGui::GetColorU32(UI_COL_BORDER), &a, &b) / 4;
                green[i] = uf_color_extent(v0, ImGui::GetColorU32(UI_COL_GREEN), &a, &b) / 4;
                amber[i] = uf_color_extent(v0, ImGui::GetColorU32(UI_COL_AMBER), &a, &b) / 4;
            }
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        const int n = off[0];
        TEST_ASSERT_TRUE_MESSAGE(n >= 8, msg);
        for (int i = 0; i < 3; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(96.0f), bb[i].GetWidth(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), bb[i].GetHeight(), msg);
            TEST_ASSERT_EQUAL_INT_MESSAGE(n, off[i] + green[i] + amber[i], msg);
        }
        /* úroveň 0: nic nesvítí */
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, green[0] + amber[0], msg);
        /* úroveň 1: svítí všechny, horní čtvrtina jantarově */
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, off[1], msg);
        TEST_ASSERT_TRUE_MESSAGE(amber[1] > 0 && green[1] > amber[1], msg);
        TEST_ASSERT_INT_WITHIN_MESSAGE(1, n / 4, amber[1], msg);
        /* úroveň 0,5: polovina, bez jantarových */
        TEST_ASSERT_INT_WITHIN_MESSAGE(1, n / 2, green[2], msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, amber[2], msg);
        /* šířka z položky, warn_from nad 1 = bez jantarových */
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(200.0f), bb[3].GetWidth(), msg);
        TEST_ASSERT_TRUE_MESSAGE(green[3] > n, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, amber[3] + off[3], msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Přepínací tlačítko s ikonou: klik přepne stav a vrátí true; zapnutý stav má jinou ikonu a plochu výběru.
 *
 * Ikona se pozná ze souřadnic textury prvního vrcholu v barvě textu (jen
 * s načteným písmem ikon). Hlídá i čtvercový rozměr a zakázaný stav.
 */
static void test_icon_toggle(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        bool state = false, off_state = false, selected = false, has_uv = false;
        int toggles = 0;
        ImRect bb, off;
        ImVec2 uv(0.0f, 0.0f);
        auto draw = [&]() {
            const int v0 = uf_vtx_count();
            if (ui_icon_toggle("mute", "\xee\x86\xab", "\xee\x86\xac", &state, "Mute")) toggles++;
            bb = uf_item_rect();
            selected = uf_has_color(v0, bb, ImGui::GetColorU32(UI_COL_SELECTED));
            has_uv = uf_first_uv(v0, ImGui::GetColorU32(UI_COL_TEXT), &uv);
            ImGui::BeginDisabled();
            ui_icon_toggle("off", "\xee\x86\xab", "\xee\x86\xac", &off_state, NULL);
            off = uf_item_rect();
            ImGui::EndDisabled();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), bb.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), bb.GetHeight(), msg);
        TEST_ASSERT_FALSE_MESSAGE(selected, msg);
        TEST_ASSERT_TRUE_MESSAGE(has_uv, msg);
        const ImVec2 uv_off = uv;

        uf_click(uf_center(bb), draw);
        /* ukazatel pryč, aby plochu neurčoval stav pod myší */
        ImGui::GetIO().AddMousePosEvent(bb.Max.x + ui_px(200.0f), bb.Max.y + ui_px(200.0f));
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(state, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, toggles, msg);
        TEST_ASSERT_TRUE_MESSAGE(selected, msg);
        TEST_ASSERT_TRUE_MESSAGE(has_uv, msg);
        if (s_fonts_loaded && ui_font_icons()) TEST_ASSERT_TRUE_MESSAGE(uv.x != uv_off.x || uv.y != uv_off.y, msg);

        uf_click(uf_center(bb), draw);
        TEST_ASSERT_FALSE_MESSAGE(state, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, toggles, msg);

        uf_click(uf_center(off), draw);
        TEST_ASSERT_FALSE_MESSAGE(off_state, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Přepínací štítky: klik a mezerník přepnou jen daný štítek; zapnutý stav se liší plochou i tvarem.
 *
 * Tvar se pozná z počtu vrcholů: zapnutý štítek kreslí navíc akcentní
 * linku u spodní hrany. Hlídá i geometrii (štítky stejně široké, výšky
 * prvku, v řadě; se zadanou šířkou končí poslední na pravé hraně)
 * a zakázaný stav.
 */
static void test_toggle_chips(void)
{
    static const char *const labels[] = {"E8", "E9", "EA", "EB", "EC", "ED", "EE", "EF"};
    static const char *const one[] = {"E8"};
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        bool st[8] = {true, true, true, true, true, true, true, true};
        bool wide_st[8] = {false};
        bool on = true, off = false, dis = false;
        int changes = 0, vtx_on = 0, vtx_off = 0;
        bool sel_on = false, sel_off = false;
        ImRect row, wide_row, chip[8], wide_chip[8], dis_chip;
        const float wide_w = ui_px(360.0f);
        auto draw = [&]() {
            if (ui_toggle_chips("ports", labels, st, 8)) changes++;
            row = uf_item_rect();
            for (int i = 0; i < 8; i++) chip[i] = uf_rect4(ui_widgets_test_chip_rect(i));
            ImGui::SetNextItemWidth(wide_w);
            ui_toggle_chips("wide", labels, wide_st, 8);
            wide_row = uf_item_rect();
            for (int i = 0; i < 8; i++) wide_chip[i] = uf_rect4(ui_widgets_test_chip_rect(i));
            int v0 = uf_vtx_count();
            ui_toggle_chips("on", one, &on, 1);
            vtx_on = uf_vtx_count() - v0;
            sel_on = uf_has_color(v0, uf_item_rect(), ImGui::GetColorU32(UI_COL_SELECTED));
            v0 = uf_vtx_count();
            ui_toggle_chips("off", one, &off, 1);
            vtx_off = uf_vtx_count() - v0;
            sel_off = uf_has_color(v0, uf_item_rect(), ImGui::GetColorU32(UI_COL_SELECTED));
            ImGui::BeginDisabled();
            ui_toggle_chips("dis", one, &dis, 1);
            dis_chip = uf_rect4(ui_widgets_test_chip_rect(0));
            ImGui::EndDisabled();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        const float h = ui_px(UI_CONTROL_H);
        for (int i = 0; i < 8; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, chip[i].GetHeight(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(chip[0].GetWidth(), chip[i].GetWidth(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(chip[0].Min.y, chip[i].Min.y, msg);
            if (i > 0) TEST_ASSERT_TRUE_MESSAGE(chip[i].Min.x >= chip[i - 1].Max.x + ui_px(UI_ROW_GAP) - 1.0f, msg);
        }
        TEST_ASSERT_TRUE_MESSAGE(chip[0].GetWidth() >= h, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(chip[0].Min.x, row.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(chip[7].Max.x, row.Max.x, msg);
        /* se zadanou šířkou se štítky rozloží: první vlevo, poslední končí na pravé hraně */
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(wide_row.Min.x, wide_chip[0].Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, wide_row.Min.x + wide_w, wide_chip[7].Max.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(chip[0].GetWidth(), wide_chip[3].GetWidth(), msg);

        /* zapnutý stav: plocha výběru a tvar navíc */
        TEST_ASSERT_TRUE_MESSAGE(sel_on, msg);
        TEST_ASSERT_FALSE_MESSAGE(sel_off, msg);
        TEST_ASSERT_TRUE_MESSAGE(vtx_on > vtx_off, msg);

        /* klik přepne jen daný štítek */
        uf_click(uf_center(chip[2]), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, changes, msg);
        for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_INT_MESSAGE(i != 2, st[i], msg);
        /* šipka vpravo přesune fokus klávesnice na sousední štítek (a ukáže ho), mezerník přepne jen ten */
        uf_key(ImGuiKey_RightArrow, draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, changes, msg);
        uf_key(ImGuiKey_Space, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, changes, msg);
        for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_INT_MESSAGE(i != 2 && i != 3, st[i], msg);
        uf_click(uf_center(chip[7]), draw);
        TEST_ASSERT_FALSE_MESSAGE(st[7], msg);
        TEST_ASSERT_TRUE_MESSAGE(st[6], msg);

        /* zakázaný štítek na klik nereaguje */
        uf_click(uf_center(dis_chip), draw);
        TEST_ASSERT_FALSE_MESSAGE(dis, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief ui_toggle_chips_ex(): zakázaný štítek v řadě nereaguje, ostatní ano; šířky jako u ui_toggle_chips().
 *
 * Okno Memory Heatmap má v řadě kanálů RGB, R, W, X, S štítek S zakázaný,
 * když je vypnuté Show S. Zakázaný štítek má stejnou šířku a polohu jako
 * v řadě bez zakázaných štítků (průhlednost kresby test nehlídá).
 */
static void test_toggle_chips_disabled_mask(void)
{
    static const char *const labels[] = {"RGB", "R", "W", "X", "S"};
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        bool st[5] = {true, false, false, false, false};
        bool plain[5] = {true, false, false, false, false};
        ImRect chip[5], plain_chip[5];
        int changes = 0;
        auto draw = [&]() {
            if (ui_toggle_chips_ex("chan", labels, st, 5, 1u << 4)) changes++;
            for (int i = 0; i < 5; i++) chip[i] = uf_rect4(ui_widgets_test_chip_rect(i));
            ui_toggle_chips("plain", labels, plain, 5);
            for (int i = 0; i < 5; i++) plain_chip[i] = uf_rect4(ui_widgets_test_chip_rect(i));
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        for (int i = 0; i < 5; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(plain_chip[i].GetWidth(), chip[i].GetWidth(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(plain_chip[i].Min.x - plain_chip[0].Min.x, chip[i].Min.x - chip[0].Min.x, msg);
        }
        /* zakázaný štítek S na klik nereaguje */
        uf_click(uf_center(chip[4]), draw);
        TEST_ASSERT_FALSE_MESSAGE(st[4], msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, changes, msg);
        /* povolený štítek W reaguje */
        uf_click(uf_center(chip[2]), draw);
        TEST_ASSERT_TRUE_MESSAGE(st[2], msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, changes, msg);
    }
    uf_context_destroy(ctx);
}

/** @brief Text právě upravovaného textového pole ImGui; "" = žádné pole není aktivní. */
static const char *uf_active_text(void)
{
    ImGuiInputTextState *st = ImGui::GetInputTextState(ImGui::GetActiveID());
    return (st && st->TextA.Data) ? st->TextA.Data : "";
}

/**
 * @brief Svázaná pole hex a desítkově: zápis do jednoho hned změní hodnotu, a tím druhé pole.
 *
 * Hodnota mimo rozsah: rozepsaný text zůstává, jak ho uživatel napsal,
 * hodnota volajícího je už při psaní v rozsahu a text se ořízne po
 * dokončení pole. Znak "g" hex pole nepřijme. Esc vrátí hodnotu z doby
 * před úpravou. Hlídá i geometrii (obě pole výšky prvku vedle sebe)
 * a zakázaný stav.
 */
static void test_hexdec_field_linked(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        unsigned int value = 0, off_value = 5;
        int changes = 0;
        ImRect bb, hex, dec, off_hex;
        auto draw = [&]() {
            if (ui_hexdec_field("from", &value, 0x7FFFFu)) changes++;
            bb = uf_item_rect();
            ImVec4 a, b;
            ui_widgets_test_hexdec_rects(&a, &b);
            hex = uf_rect4(a);
            dec = uf_rect4(b);
            ImGui::BeginDisabled();
            ui_hexdec_field("off", &off_value, 0xFFu);
            ui_widgets_test_hexdec_rects(&a, NULL);
            off_hex = uf_rect4(a);
            ImGui::EndDisabled();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        const float h = ui_px(UI_CONTROL_H);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, hex.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, dec.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(hex.Min.y, dec.Min.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, hex.Max.x + ui_px(UI_ROW_GAP), dec.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(hex.Min.x, bb.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(dec.Max.x, bb.Max.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(hex.GetWidth() > ui_px(40.0f), msg);

        ImGuiIO &io = ImGui::GetIO();
        /* "1F" do hex pole: hodnota 31 hned, bez dokončení */
        uf_click(ImVec2(hex.Max.x - ui_px(10.0f), uf_center(hex).y), draw);
        io.AddInputCharacter('1');
        uf_frame(draw);
        io.AddInputCharacter('F');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(31u, value, msg);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("1F", uf_active_text(), msg);
        /* znak "g" se nepřijme */
        io.AddInputCharacter('g');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("1F", uf_active_text(), msg);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(31u, value, msg);
        uf_key(ImGuiKey_Enter, draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(31u, value, msg);

        /* "255" do desítkového pole */
        uf_click(uf_center(dec), draw);
        for (const char *c = "255"; *c; c++) {
            io.AddInputCharacter((unsigned int)*c);
            uf_frame(draw);
        }
        uf_frame(draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(255u, value, msg);
        /* písmeno desítkové pole nepřijme */
        io.AddInputCharacter('a');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("255", uf_active_text(), msg);
        uf_key(ImGuiKey_Enter, draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(255u, value, msg);

        /* mimo rozsah: text zůstává, hodnota je v rozsahu; po dokončení platí největší hodnota */
        uf_click(uf_center(dec), draw);
        for (int i = 0; i < 7; i++) {
            io.AddInputCharacter('9');
            uf_frame(draw);
        }
        uf_frame(draw);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("9999999", uf_active_text(), msg);
        TEST_ASSERT_TRUE_MESSAGE(value <= 0x7FFFFu, msg);
        uf_key(ImGuiKey_Enter, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0x7FFFFu, value, msg);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", uf_active_text(), msg);

        /* Esc vrátí hodnotu z doby před úpravou */
        value = 77;
        uf_frame(draw);
        uf_click(ImVec2(hex.Max.x - ui_px(10.0f), uf_center(hex).y), draw);
        io.AddInputCharacter('1');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(1u, value, msg);
        uf_key(ImGuiKey_Escape, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(77u, value, msg);

        /* zakázané pole na klik nereaguje */
        uf_click(ImVec2(off_hex.Max.x - ui_px(10.0f), uf_center(off_hex).y), draw);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", uf_active_text(), msg);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(5u, off_value, msg);
        TEST_ASSERT_TRUE_MESSAGE(changes > 0, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Malé hex pole: pevný počet číslic, velká písmena, bez předpony; varianta s předponou a desítkové pole.
 *
 * Třetí číslici dvoumístné pole nepřijme. Pole s předponou je širší
 * o text "0x". Desítkové pole ořízne hodnotu do rozsahu.
 */
static void test_hex_field_digits(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        unsigned int type = 0x01, start = 0x1200, bank = 3;
        ImRect f2, f4p, fd;
        auto draw = [&]() {
            ui_hex_field("type", &type, 2);
            f2 = uf_item_rect();
            ui_hex_field_prefixed("start", &start, 4);
            f4p = uf_item_rect();
            ui_dec_field("bank", &bank, 63u);
            fd = uf_item_rect();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        const float h = ui_px(UI_CONTROL_H);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, f2.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, f4p.GetHeight(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(h, fd.GetHeight(), msg);
        TEST_ASSERT_TRUE_MESSAGE(f2.GetWidth() >= ui_px(2.0f * UI_CONTROL_PAD_X) + 2.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(f4p.GetWidth() > f2.GetWidth(), msg);

        ImGuiIO &io = ImGui::GetIO();
        uf_click(uf_center(f2), draw);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("01", uf_active_text(), msg);
        io.AddInputCharacter('a');
        uf_frame(draw);
        io.AddInputCharacter('b');
        uf_frame(draw);
        io.AddInputCharacter('c');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("AB", uf_active_text(), msg);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0xABu, type, msg);
        uf_key(ImGuiKey_Enter, draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0xABu, type, msg);

        /* pole s předponou: text pole předponu neobsahuje */
        uf_click(ImVec2(f4p.Max.x - ui_px(10.0f), uf_center(f4p).y), draw);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("1200", uf_active_text(), msg);
        io.AddInputCharacter('f');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0xFu, start, msg);
        uf_key(ImGuiKey_Enter, draw);

        /* desítkové pole: nad rozsah se ořízne */
        uf_click(uf_center(fd), draw);
        io.AddInputCharacter('9');
        uf_frame(draw);
        io.AddInputCharacter('9');
        uf_frame(draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(63u, bank, msg);
        uf_key(ImGuiKey_Enter, draw);
        uf_frame(draw);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(63u, bank, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Informační řádky mají společný sloupec hodnot; tabulka má řádky výšky UI_TABLE_ROW_H.
 *
 * Výška řádku tabulky smí být o pixel menší (svislý okraj buňky se
 * zaokrouhluje na celé pixely). Hlídá i pole cesty jen pro čtení: psaní
 * text nezmění, tlačítko funguje.
 */
static void test_info_row_table_readonly_path(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        float vx[3] = {0.0f, 0.0f, 0.0f};
        ImRect info[3], cell[3], path_field, path_btn;
        unsigned int v[3] = {0, 1, 2};
        bool opened = false;
        int browse_count = 0;
        char path[64] = "file.bin";
        auto draw = [&]() {
            ui_info_row("Type", "Peroutka & Hucik", false);
            info[0] = uf_item_rect();
            vx[0] = ui_widgets_test_info_value_x();
            ui_info_row("Bank size", "0x2000", true);
            info[1] = uf_item_rect();
            vx[1] = ui_widgets_test_info_value_x();
            ui_info_row("RAM 512 kB", "banks 0x00 - 0x3F", true);
            info[2] = uf_item_rect();
            vx[2] = ui_widgets_test_info_value_x();

            opened = ui_table_begin("map", 2);
            if (opened) {
                ImGui::TableSetupColumn("Address (hex)");
                ImGui::TableSetupColumn("Bank (hex)");
                ui_table_headers();
                for (int i = 0; i < 3; i++) {
                    ui_table_row();
                    ImGui::TableSetColumnIndex(0);
                    ui_table_text("0000 - 1FFF", true, false);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::PushID(i);
                    ui_hex_field("bank", &v[i], 2);
                    ImGui::PopID();
                    cell[i] = uf_item_rect();
                }
                ui_table_end();
            }
            bool browse = false;
            ImGui::SetNextItemWidth(ui_px(300.0f));
            ui_path_field_readonly("ro", path, "No file", &browse);
            if (browse) browse_count++;
            ImVec4 f, b;
            ui_widgets_test_path_rects(&f, &b, NULL);
            path_field = uf_rect4(f);
            path_btn = uf_rect4(b);
        };
        uf_frame(draw);
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(vx[0], vx[1], msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(vx[0], vx[2], msg);
        TEST_ASSERT_TRUE_MESSAGE(vx[0] > info[0].Min.x + ui_px(40.0f), msg);
        TEST_ASSERT_TRUE_MESSAGE(info[1].Min.y > info[0].Max.y, msg);
        TEST_ASSERT_TRUE_MESSAGE(info[1].Min.y - info[0].Min.y < ui_px(UI_CONTROL_H), msg);

        const float pitch = cell[1].Min.y - cell[0].Min.y;
        TEST_ASSERT_TRUE_MESSAGE(pitch <= ui_px(UI_TABLE_ROW_H) + 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(pitch >= ui_px(UI_TABLE_ROW_H) - 1.5f, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(pitch, cell[2].Min.y - cell[1].Min.y, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), cell[0].GetHeight(), msg);

        /* pole cesty jen pro čtení */
        ImGuiIO &io = ImGui::GetIO();
        uf_click(uf_center(path_field), draw);
        io.AddInputCharacter('x');
        uf_frame(draw);
        uf_frame(draw);
        uf_key(ImGuiKey_Enter, draw);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("file.bin", path, msg);
        uf_click(uf_center(path_btn), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, browse_count, msg);
    }
    uf_context_destroy(ctx);
}

/* ================================================================
 * Prvky ovladačů: tlačítko akce se zkratkou, text cesty, tabulka hodnot, stavový pruh
 * ================================================================ */

/**
 * @brief Tlačítko akce: má zadanou šířku, štítek zkratky začíná za ním a leží v jeho výšce; klik na štítek tlačítko nestiskne.
 */
static void test_action_button_geometry(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        ImRect btn, cap, btn2, cap2;
        float fit = 0.0f;
        int clicks = 0;
        auto draw = [&]() {
            const char *labels[] = {"Stop Recording", "Add Marker"};
            fit = ui_action_fit_width(labels, 2);
            ImVec4 b, c;
            if (ui_action_button("Stop Recording", UI_BUTTON_PRIMARY, fit, "Alt+O")) clicks++;
            ui_widgets_test_action_rects(&b, &c);
            btn = uf_rect4(b);
            cap = uf_rect4(c);
            ui_action_button("Add Marker", UI_BUTTON_DEFAULT, fit, NULL);
            ui_widgets_test_action_rects(&b, &c);
            btn2 = uf_rect4(b);
            cap2 = uf_rect4(c);
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(fit >= ui_px(UI_ACTION_MIN_W), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(fit, btn.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_CONTROL_H), btn.GetHeight(), msg);
        TEST_ASSERT_TRUE_MESSAGE(cap.GetWidth() > 0.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(cap.Min.x >= btn.Max.x + ui_px(UI_ROW_GAP) - 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(cap.Min.y >= btn.Min.y && cap.Max.y <= btn.Max.y, msg);
        /* štítek je svisle na středu tlačítka (na 1 px) */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, (btn.Min.y + btn.Max.y) * 0.5f, (cap.Min.y + cap.Max.y) * 0.5f, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(btn.Min.x, btn2.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(fit, btn2.GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(0.0f, cap2.GetWidth(), msg);
        TEST_ASSERT_TRUE_MESSAGE(btn2.Min.y >= btn.Max.y, msg);

        uf_click(uf_center(cap), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, clicks, msg);
        uf_click(uf_center(btn), draw);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, clicks, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Je řetězec platné UTF-8 (žádný znak neuříznutý uprostřed)?
 * @param text Řetězec ukončený nulou.
 */
static bool uf_utf8_valid(const char *text)
{
    const char *end = text + strlen(text);
    while (text < end) {
        unsigned int c = 0;
        const int n = ImTextCharFromUtf8(&c, text, end);
        if (n <= 0 || c == IM_UNICODE_CODEPOINT_INVALID) return false;
        text += n;
    }
    return true;
}

/**
 * @brief Text cesty: dlouhá cesta se zkrátí uprostřed do zadané šířky, krátká se nemění, znak s diakritikou se neuřízne.
 */
static void test_path_text_elide(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *k_long = "C:\\Users\\somebody\\AppData\\Roaming\\mz800emu\\screenshots\\series_0001";
    static const char *k_short = "C:\\a.png";
    /* cesta s vícebajtovými znaky po celé délce */
    static const char *k_diac = "C:\\U\xc5\xbeivatel\xc3\xa9\\\xc5\x98" "e\xc5\x99icha\\\xc5\xbdlu\xc5\xa5ou\xc4\x8dk\xc3\xbd k\xc5\xaf\xc5\x88\\\xc3\xbap\xc4\x9bl \xc4\x8f\xc3\xa1" "belsk\xc3\xa9 \xc3\xb3" "dy\\\xc5\xa1\xc4\x9b\xc5\x99\xc3\xad\xc4\x8d\xc3\xad\xc5\xbe\xc3\xbd\xc3\xa1.png";
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        char msg[64];
        ImRect r_long, r_short, r_empty;
        char d_long[256] = "", d_short[64] = "x", d_empty[8] = "x";
        const float max_w = ui_px(200.0f);
        auto draw = [&]() {
            ui_path_text(k_long, max_w);
            r_long = uf_item_rect();
            snprintf(d_long, sizeof(d_long), "%s", ui_widgets_test_path_text());
            ui_path_text(k_short, max_w);
            r_short = uf_item_rect();
            snprintf(d_short, sizeof(d_short), "%s", ui_widgets_test_path_text());
            ui_path_text("", max_w);
            r_empty = uf_item_rect();
            snprintf(d_empty, sizeof(d_empty), "%s", ui_widgets_test_path_text());
        };
        uf_frame(draw);
        uf_frame(draw);
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(d_long, "..."), msg);
        TEST_ASSERT_TRUE_MESSAGE(r_long.GetWidth() <= max_w + 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(r_long.GetWidth() > max_w * 0.6f, msg);
        TEST_ASSERT_TRUE_MESSAGE(strlen(d_long) < strlen(k_long), msg);
        /* zůstal začátek i konec cesty */
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, strncmp(d_long, "C:\\", 3), msg);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("01", d_long + strlen(d_long) - 2, msg);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(k_short, d_short, msg);
        TEST_ASSERT_TRUE_MESSAGE(r_short.GetWidth() > 0.0f && r_short.GetWidth() <= max_w, msg);
        TEST_ASSERT_TRUE_MESSAGE(r_short.Min.y >= r_long.Max.y, msg);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", d_empty, msg);
        TEST_ASSERT_TRUE_MESSAGE(r_empty.GetHeight() > 0.0f, msg);

        /* diakritika: v každé šířce platné UTF-8 a text v mezi */
        for (float w = 30.0f; w <= 520.0f; w += 7.0f) {
            ImRect r;
            char d[256] = "";
            const float mw = ui_px(w);
            auto draw2 = [&]() {
                ui_path_text(k_diac, mw);
                r = uf_item_rect();
                snprintf(d, sizeof(d), "%s", ui_widgets_test_path_text());
            };
            uf_frame(draw2);
            snprintf(msg, sizeof(msg), "scale %.3f width %.0f", (double)ui_scale_get(), (double)w);
            TEST_ASSERT_TRUE_MESSAGE(uf_utf8_valid(d), msg);
            TEST_ASSERT_TRUE_MESSAGE(d[0] != '\0', msg);
            if (strcmp(d, k_diac) != 0) {
                TEST_ASSERT_NOT_NULL_MESSAGE(strstr(d, "..."), msg);
                /* i nejužší podoba ("...") smí mez přesáhnout jen tehdy, když se do ní nevejde ani výpustka */
                if (strcmp(d, "...") != 0) TEST_ASSERT_TRUE_MESSAGE(r.GetWidth() <= mw + 0.5f, msg);
            }
        }
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Tabulka hodnot: hodnoty různé délky mají stejnou pravou hranu, jednotky stejnou levou, řádky stejnou výšku.
 */
static void test_value_table_right_edge(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        ImRect val[4], unit[4], row[4];
        float right = 0.0f;
        bool opened = false;
        auto draw = [&]() {
            static const char *units[] = {"ms", "s", "Hz"};
            static const struct {
                const char *name, *value, *unit;
            } rows[4] = {{"Reference frame time", "20.0000", "ms"},
                         {"Frames count", "3000", NULL},
                         {"Total width", "60.00", "s"},
                         {"Native GDG freq.", "17 734 475", "Hz"}};
            right = uf_content_right();
            opened = ui_value_table_begin("vt", units, 3);
            if (!opened) return;
            for (int i = 0; i < 4; i++) {
                ui_value_row(rows[i].name, rows[i].value, rows[i].unit);
                row[i] = uf_item_rect();
                ImVec4 v, u;
                ui_widgets_test_value_row_rects(&v, &u);
                val[i] = uf_rect4(v);
                unit[i] = uf_rect4(u);
            }
            ui_value_table_end();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        for (int i = 1; i < 4; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(val[0].Max.x, val[i].Max.x, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(unit[0].Min.x, unit[i].Min.x, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(row[0].GetHeight(), row[i].GetHeight(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(row[i - 1].Max.y, row[i].Min.y, msg);
        }
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_VALUE_ROW_H), row[0].GetHeight(), msg);
        /* hodnoty mají různou šířku, řádek bez jednotky má prázdnou buňku */
        TEST_ASSERT_TRUE_MESSAGE(val[3].GetWidth() > val[1].GetWidth(), msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(0.0f, unit[1].GetWidth(), msg);
        TEST_ASSERT_TRUE_MESSAGE(unit[0].GetWidth() > 0.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(unit[0].Min.x >= val[0].Max.x + ui_px(UI_VALUE_UNIT_GAP) - 0.5f, msg);
        /* nejširší jednotka končí na pravém okraji obsahu a nepřesahuje ho */
        float unit_max = unit[0].Max.x;
        for (int i = 1; i < 4; i++)
            if (unit[i].Max.x > unit_max) unit_max = unit[i].Max.x;
        TEST_ASSERT_TRUE_MESSAGE(unit_max <= right + 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(unit_max >= right - 1.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(val[0].Min.x > row[0].Min.x, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Rozpětí vzdáleností vrcholů dané barvy od bodu (největší minus nejmenší).
 *
 * Plný kruh má barevné vrcholy jen na obvodu (rozpětí blízké nule), obtažená
 * kružnice na vnitřní i vnější hraně čáry.
 *
 * @param vtx_from Index prvního zkoumaného vrcholu.
 * @param col      Barva (přesná shoda včetně alfy).
 * @param c        Bod, od kterého se vzdálenost měří.
 * @return Rozpětí v pixelech; -1 = žádný vrchol dané barvy.
 */
static float uf_radial_spread(int vtx_from, ImU32 col, ImVec2 c)
{
    const ImDrawList *dl = ImGui::GetWindowDrawList();
    float dmin = 0.0f, dmax = 0.0f;
    int n = 0;
    for (int i = vtx_from; i < dl->VtxBuffer.Size; i++) {
        if (dl->VtxBuffer[i].col != col) continue;
        const float dx = dl->VtxBuffer[i].pos.x - c.x, dy = dl->VtxBuffer[i].pos.y - c.y;
        const float d = sqrtf(dx * dx + dy * dy);
        if (n == 0 || d < dmin) dmin = d;
        if (n == 0 || d > dmax) dmax = d;
        n++;
    }
    return n ? dmax - dmin : -1.0f;
}

/**
 * @brief Stavový pruh má výšku UI_STATUS_STRIP_H a šířku obsahu okna; kontrolka má průměr UI_LED_SIZE a klid se liší tvarem.
 */
static void test_status_strip_height(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        ImRect strip[2], led[2], after;
        float left = 0.0f, right = 0.0f;
        float idle_spread = 0.0f, rec_spread = 0.0f;
        auto draw = [&]() {
            left = ImGui::GetCursorScreenPos().x;
            right = uf_content_right();
            ui_status_strip(UI_STATUS_REC, "RECORDING", "00:01:24");
            strip[0] = uf_item_rect();
            ui_status_strip(UI_STATUS_IDLE, "FRAME SERIES OFF", NULL);
            strip[1] = uf_item_rect();
            int v0 = uf_vtx_count();
            ui_led(UI_STATUS_IDLE);
            led[0] = uf_item_rect();
            idle_spread = uf_radial_spread(v0, ui_col(UI_COL_TEXT_SECONDARY), led[0].GetCenter());
            ImGui::SameLine();
            v0 = uf_vtx_count();
            ui_led(UI_STATUS_REC);
            led[1] = uf_item_rect();
            rec_spread = uf_radial_spread(v0, ui_col(UI_COL_RED), led[1].GetCenter());
            ImGui::TextUnformatted("after");
            after = uf_item_rect();
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        for (int i = 0; i < 2; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_STATUS_STRIP_H), strip[i].GetHeight(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(left, strip[i].Min.x, msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, right, strip[i].Max.x, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_LED_SIZE), led[i].GetWidth(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(ui_px(UI_LED_SIZE), led[i].GetHeight(), msg);
        }
        TEST_ASSERT_TRUE_MESSAGE(strip[1].Min.y >= strip[0].Max.y, msg);
        TEST_ASSERT_TRUE_MESSAGE(led[0].Min.y >= strip[1].Max.y, msg);
        /* klid se liší tvarem: plný kruh má barevné vrcholy jen na obvodu, kroužek na obou hranách čáry */
        TEST_ASSERT_TRUE_MESSAGE(rec_spread >= 0.0f && rec_spread < 0.6f, msg);
        TEST_ASSERT_TRUE_MESSAGE(idle_spread >= 1.0f, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Patička s klávesovým štítkem: nápověda leží vlevo od tlačítek, když se vejde, jinak nad nimi; nic se nepřekrývá.
 */
static void test_footer_keycap_hint(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        for (int narrow = 0; narrow < 2; narrow++) {
            s_win_w = narrow ? UI_CONTROLLER_W : 640.0f;
            ImRect b0, b1, foot;
            float right = 0.0f;
            int col_n = 0;
            float tx0 = 0.0f, tx1 = 0.0f;
            auto draw = [&]() {
                right = uf_content_right();
                const char *labels[] = {"Open Output Folder", "Settings..."};
                const int v0 = uf_vtx_count();
                ui_dialog_footer_begin_keycap("Alt+Shift+L", "show or hide", labels, 2);
                col_n = uf_color_extent(v0, ui_col(UI_COL_TEXT_SECONDARY), &tx0, &tx1);
                ui_dialog_footer_button(labels[0], UI_BUTTON_DEFAULT);
                b0 = uf_item_rect();
                ui_dialog_footer_button(labels[1], UI_BUTTON_DEFAULT);
                b1 = uf_item_rect();
                ui_dialog_footer_end();
                foot = uf_item_rect();
            };
            uf_frame(draw);
            uf_frame(draw);
            char msg[64];
            snprintf(msg, sizeof(msg), "scale %.3f narrow %d", (double)ui_scale_get(), narrow);
            TEST_ASSERT_TRUE_MESSAGE(col_n > 0, msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, right, b1.Max.x, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(b0.GetWidth(), b1.GetWidth(), msg);
            if (narrow) {
                /* nápověda nad tlačítky: patička je vyšší než řada tlačítek */
                TEST_ASSERT_TRUE_MESSAGE(foot.GetHeight() > b0.GetHeight() + ui_px(UI_FONT_SMALL), msg);
                TEST_ASSERT_TRUE_MESSAGE(tx1 <= right + 1.0f, msg);
            } else {
                /* nápověda vlevo od tlačítek na jejich řádku */
                TEST_ASSERT_TRUE_MESSAGE(tx1 <= b0.Min.x, msg);
                TEST_ASSERT_EQUAL_FLOAT_MESSAGE(b0.GetHeight(), foot.GetHeight(), msg);
            }
        }
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Obdélník vrcholů dané barvy přidaných od daného indexu.
 * @param vtx_from Index prvního zkoumaného vrcholu.
 * @param col      Barva (přesná shoda včetně alfy).
 * @param[out] box Obdélník vrcholů; beze změny, když žádný vrchol neodpovídá.
 * @return Počet odpovídajících vrcholů.
 */
static int uf_color_box(int vtx_from, ImU32 col, ImRect *box)
{
    const ImDrawList *dl = ImGui::GetWindowDrawList();
    int n = 0;
    for (int i = vtx_from; i < dl->VtxBuffer.Size; i++) {
        if (dl->VtxBuffer[i].col != col) continue;
        const ImVec2 p = dl->VtxBuffer[i].pos;
        if (n == 0) *box = ImRect(p, p);
        else box->Add(p);
        n++;
    }
    return n;
}

/**
 * @brief S10 Z2 (V5): hláška patičky vedle tlačítek jen na jeden řádek, jinak nad nimi přes šířku obsahu; nic se nepřekrývá.
 *
 * Zkouška iasm po S9 (snímky 04, 05): hláška Inline Assembleru o zápisu
 * do ROM se ve 357 px širokém modálu se třemi tlačítky vmáčkla do sloupce
 * asi 50 px (šířka zalomení zdola omezená na šířku tlačítka), zalomila na
 * 4 řádky a vlezla pod tlačítko Help. Ověřuje se hláška chyby
 * (ui_dialog_footer_begin_error()) v angličtině, češtině a němčině ve všech
 * měřítkách, v úzkém okně (jako modál Inline Assembler) a v širokém.
 */
static void test_footer_message_never_under_buttons(void)
{
    static const char *const texts[] = {
        "0xE8BD is read-only memory, nothing written",
        "0xE8BD je paměť jen pro čtení, nic se nezapsalo",
        "0xE8BD ist schreibgeschützter Speicher, nichts geschrieben",
    };
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        for (int narrow = 0; narrow < 2; narrow++) {
            for (int t = 0; t < 3; t++) {
                s_win_w = narrow ? 357.0f : 640.0f;
                ImRect b[3], foot, text;
                float right = 0.0f, x0 = 0.0f, one_line_w = 0.0f, line_h = 0.0f;
                int col_n = 0;
                auto draw = [&]() {
                    right = uf_content_right();
                    x0 = ImGui::GetCursorScreenPos().x;
                    ImGui::PushFont(NULL, UI_FONT_SMALL);
                    one_line_w = ImGui::CalcTextSize(texts[t]).x;
                    line_h = ImGui::GetFontSize();
                    ImGui::PopFont();
                    const char *labels[] = {"Help", "Cancel", "Apply"};
                    const int v0 = uf_vtx_count();
                    ui_dialog_footer_begin_error(texts[t], labels, 3);
                    col_n = uf_color_box(v0, ui_col(UI_COL_RED_TEXT), &text);
                    for (int i = 0; i < 3; i++) {
                        ui_dialog_footer_button(labels[i], i == 2 ? UI_BUTTON_PRIMARY : UI_BUTTON_DEFAULT);
                        b[i] = uf_item_rect();
                    }
                    ui_dialog_footer_end();
                    foot = uf_item_rect();
                };
                uf_frame(draw);
                uf_frame(draw);
                char msg[160];
                snprintf(msg, sizeof(msg), "scale %.3f, %s window, text \"%s\"", (double)ui_scale_get(), narrow ? "narrow" : "wide", texts[t]);
                TEST_ASSERT_TRUE_MESSAGE(col_n > 0, msg);
                TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, right, b[2].Max.x, msg);
                for (int i = 0; i < 3; i++) {
                    const bool overlap = text.Min.x < b[i].Max.x && text.Max.x > b[i].Min.x && text.Min.y < b[i].Max.y && text.Max.y > b[i].Min.y;
                    TEST_ASSERT_FALSE_MESSAGE(overlap, msg);
                }
                TEST_ASSERT_TRUE_MESSAGE(text.Min.x >= x0 - 1.0f && text.Max.x <= right + 1.0f, msg);
                const bool beside = text.Max.x <= b[0].Min.x;
                if (beside) {
                    /* vedle tlačítek jen na jednom řádku a na řadě tlačítek */
                    TEST_ASSERT_TRUE_MESSAGE(text.GetHeight() < 1.5f * line_h, msg);
                    TEST_ASSERT_TRUE_MESSAGE(text.Min.y >= b[0].Min.y - 1.0f && text.Max.y <= b[0].Max.y + 1.0f, msg);
                    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(b[0].GetHeight(), foot.GetHeight(), msg);
                } else {
                    /* nad tlačítky, zalomená na šířku obsahu (ne do úzkého sloupce), uvnitř položky patičky */
                    TEST_ASSERT_TRUE_MESSAGE(text.Max.y <= b[0].Min.y, msg);
                    TEST_ASSERT_TRUE_MESSAGE(foot.Min.y <= text.Min.y + 1.0f && foot.Max.y >= b[0].Max.y - 1.0f, msg);
                    const float avail = right - x0;
                    const int lines_max = (int)ceilf(one_line_w / (avail * 0.8f));
                    TEST_ASSERT_TRUE_MESSAGE(text.GetHeight() < ((float)lines_max + 0.5f) * line_h * 1.3f, msg);
                }
                /* v širokém okně se krátká anglická hláška vejde vedle tlačítek; v modálu Inline Assembleru ne */
                if (!narrow && t == 0) TEST_ASSERT_TRUE_MESSAGE(beside, msg);
                if (narrow) TEST_ASSERT_FALSE_MESSAGE(beside, msg);
            }
        }
    }
    s_win_w = UF_WIN_W;
    uf_context_destroy(ctx);
}

/**
 * @brief Žádost o šířku sloupce prvků: sloupec popisků dostane zbytek šířky formuláře místo podílu 45 %.
 *
 * Velká žádost zúží sloupec popisků (dlouhý popisek se zalomí, prvek má žádanou šířku);
 * malá žádost nechá popisek delší než 45 % šířky na jednom řádku. Žádost platí pro jeden formulář.
 */
static void test_form_control_need(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *k_label = "Aktualisierungsintervall";
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        s_win_w = 360.0f;
        float avail = 0.0f, w_big = 0.0f, w_small = 0.0f, w_none = 0.0f, w_after = 0.0f;
        ImRect l_big, l_small, l_none;
        float line = 0.0f;
        auto row = [&](const char *id, float need, float *w, ImRect *label) {
            const char *labels[] = {k_label};
            if (need > 0.0f) ui_form_set_next_control_need(need);
            if (!ui_form_begin(id, labels, 1)) return;
            ui_form_row(labels[0]);
            *label = uf_item_rect();
            *w = ui_form_control_width();
            int v = 3;
            ui_slider_int("##v", &v, 0, 9);
            ui_form_end();
        };
        auto draw = [&]() {
            avail = floorf(ImGui::GetContentRegionAvail().x);
            line = ImGui::GetFontSize();
            row("big", avail - ui_px(90.0f), &w_big, &l_big);
            row("small", ui_px(100.0f), &w_small, &l_small);
            row("none", 0.0f, &w_none, &l_none);
            ImRect dummy;
            row("after", 0.0f, &w_after, &dummy);
        };
        uf_frame(draw);
        uf_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        /* velká žádost: prvek má žádanou šířku, popisek se zalomil */
        TEST_ASSERT_TRUE_MESSAGE(w_big >= avail - ui_px(90.0f) - 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(l_big.GetHeight() > line * 1.5f, msg);
        /* malá žádost: popisek delší než 45 % šířky zůstal na jednom řádku a prvek má aspoň žádanou šířku */
        TEST_ASSERT_TRUE_MESSAGE(w_small >= ui_px(100.0f) - 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(w_small < w_none, msg);
        TEST_ASSERT_TRUE_MESSAGE(l_small.GetHeight() < line * 1.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(l_none.GetHeight() > line * 1.5f, msg);
        /* bez žádosti platí mez 45 % a žádost se nepřenáší do dalšího formuláře */
        TEST_ASSERT_TRUE_MESSAGE(w_none >= avail * (1.0f - UI_FORM_LABEL_MAX_FRAC) - 1.0f, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(w_none, w_after, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Šířka okna bubliny, která je v posledním snímku aktivní.
 * @return Šířka v px; 0 = žádná bublina.
 */
static float uf_tooltip_width(void)
{
    for (ImGuiWindow *w : GImGui->Windows)
        if ((w->Flags & ImGuiWindowFlags_Tooltip) && w->Active) return w->Size.x;
    return 0.0f;
}

/**
 * @brief Zkoušky myší K2: bublina textového pole zmizí, jakmile se do něj píše, a vrátí se s pohybem myši.
 *
 * Bublina pole adresy výpisu (pole ve skupině ImGui::BeginGroup()) zůstávala
 * při psaní a ležela přes první řádek výpisu: myš po kliknutí do pole stála
 * na místě a pole bylo pod ní. Bublina se má ukázat při najetí, zmizet při
 * psaní a vrátit se, až se myš nad polem pohne.
 */
static void test_tooltip_hides_while_typing(void)
{
    ImGuiContext *ctx = uf_context_create();
    static char buf[32];
    buf[0] = 0;
    ImRect field;
    auto draw = [&]() {
        ImGui::BeginGroup();
        ImGui::SetNextItemWidth(ui_px(200.0f));
        ImGui::InputTextWithHint("##uf_addr", "Address", buf, sizeof(buf));
        field = uf_item_rect();
        ImGui::EndGroup();
        ui_tooltip("Address or symbol name.");
    };
    ImGuiIO &io = ImGui::GetIO();
    auto seen = [&](int frames) {
        bool s = false;
        io.DeltaTime = 0.2f;
        for (int i = 0; i < frames; i++) {
            uf_frame(draw);
            const char *tip = ui_widgets_test_tooltip_text();
            if (tip && strstr(tip, "Address or symbol")) s = true;
        }
        io.DeltaTime = 1.0f / 60.0f;
        return s;
    };
    for (int i = 0; i < 3; i++) uf_frame(draw);
    const ImVec2 c = field.GetCenter();
    io.AddMousePosEvent(c.x, c.y);
    const bool hover = seen(6);
    /* klik do pole, myš zůstane stát; psaní */
    io.AddMouseButtonEvent(0, true);
    uf_frame(draw);
    io.AddMouseButtonEvent(0, false);
    uf_frame(draw);
    io.AddInputCharacter('1');
    uf_frame(draw);
    io.AddInputCharacter('2');
    const bool typing = seen(8);
    /* pohyb myši nad polem bublinu vrátí */
    io.AddMousePosEvent(c.x + 3.0f, c.y);
    const bool moved = seen(8);
    io.AddMousePosEvent(-100.0f, -100.0f);
    uf_frame(draw);
    TEST_ASSERT_EQUAL_STRING("12", buf);
    TEST_ASSERT_TRUE_MESSAGE(hover, "hovering the field shows its tooltip");
    TEST_ASSERT_FALSE_MESSAGE(typing, "the tooltip of a field must hide while the user types into it");
    TEST_ASSERT_TRUE_MESSAGE(moved, "moving the mouse over the field shows the tooltip again");
    uf_context_destroy(ctx);
}

/**
 * @brief D14: patička s hláškami nad tlačítky: hlášky na vlastních řádcích nad řadou tlačítek, bez hlášky vyhrazený řádek.
 *
 * Řada tlačítek leží v obou případech stejně vysoko (dialog při objevení
 * jedné hlášky neposkočí), hlavní tlačítko je úplně vpravo, Cancel vlevo od
 * něj a levé tlačítko (Reload) u levého okraje obsahu.
 */
static void test_footer_messages_above_buttons(void)
{
    ImGuiContext *ctx = uf_context_create();
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        int variant = 0;
        ImRect cancel, ok, reload;
        ImVec4 m0, m1;
        float left = 0.0f, right = 0.0f;
        auto draw = [&]() {
            const char *buttons[] = {"Cancel", "OK"};
            const st_UI_FOOTER_MESSAGE msgs[2] = {
                {variant >= 1 ? "The tape changed. Press Reload to read it again; your changes are kept." : NULL, UI_FOOTER_TONE_WARN},
                {variant >= 2 ? "The tape could not be edited." : NULL, UI_FOOTER_TONE_ERROR},
            };
            left = ImGui::GetCursorScreenPos().x;
            right = uf_content_right();
            ui_dialog_footer_begin_messages(msgs, 2, buttons, 2);
            m0 = ui_dialog_footer_message_rect(0);
            m1 = ui_dialog_footer_message_rect(1);
            (void)ui_dialog_footer_left_button("Reload", NULL);
            reload = uf_item_rect();
            (void)ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT);
            cancel = uf_item_rect();
            (void)ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY);
            ok = uf_item_rect();
            ui_dialog_footer_end();
        };
        for (int i = 0; i < 3; i++) uf_frame(draw);
        const float y_none = ok.Min.y;
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, 0.0f, m0.z - m0.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, right, ok.Max.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(cancel.Max.x <= ok.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, left, reload.Min.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, ok.Min.y, reload.Min.y, msg);
        TEST_ASSERT_TRUE_MESSAGE(reload.Max.x < cancel.Min.x, msg);
        variant = 1;
        for (int i = 0; i < 3; i++) uf_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(m0.z > m0.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(m0.w <= ok.Min.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, left, m0.x, msg);
        /* jedna hláška na jednom řádku: řada tlačítek stejně vysoko jako bez hlášky (o nejvýš 2 px zaokrouhlení) */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(2.0f, y_none, ok.Min.y, msg);
        variant = 2;
        for (int i = 0; i < 3; i++) uf_frame(draw);
        TEST_ASSERT_TRUE_MESSAGE(m1.y >= m0.w, msg);
        TEST_ASSERT_TRUE_MESSAGE(m1.w <= ok.Min.y, msg);
        TEST_ASSERT_TRUE_MESSAGE(ok.Min.y > y_none + 1.0f, msg);
    }
    uf_set_scale(0);
    uf_context_destroy(ctx);
}

/**
 * @brief D14: tlačítka patičky se s ohlášenou šířkou vejdou: nejdřív šířky podle popisků, pak víc řad u pravého okraje.
 */
static void test_footer_fit_width(void)
{
    ImGuiContext *ctx = uf_context_create();
    uf_set_scale(0);
    float fit = 0.0f, x0 = 0.0f;
    ImRect r[3];
    auto draw = [&]() {
        const char *buttons[] = {"Cancel", "Replace recording", "Add files after recording"};
        x0 = ImGui::GetCursorScreenPos().x;
        ui_dialog_footer_set_next_fit_width(fit);
        ui_dialog_footer_begin_messages(NULL, 0, buttons, 3);
        for (int i = 0; i < 3; i++) {
            (void)ui_dialog_footer_button_ex(buttons[i], i == 2 ? UI_BUTTON_PRIMARY : UI_BUTTON_DEFAULT, false);
            r[i] = uf_item_rect();
        }
        ui_dialog_footer_end();
    };
    /* bez omezení: stejně široká tlačítka v jedné řadě */
    for (int i = 0; i < 3; i++) uf_frame(draw);
    const float equal_w = r[0].GetWidth();
    TEST_ASSERT_FLOAT_WITHIN(0.5f, equal_w, r[2].GetWidth());
    TEST_ASSERT_FLOAT_WITHIN(0.5f, r[0].Min.y, r[2].Min.y);
    /* šířka, do které se stejně široká nevejdou, ale podle popisků ano: jedna řada, různé šířky, pravý okraj na mezi */
    fit = 3.0f * equal_w + 2.0f * ui_px(UI_ROW_GAP) - ui_px(40.0f);
    for (int i = 0; i < 3; i++) uf_frame(draw);
    TEST_ASSERT_TRUE(r[0].GetWidth() < r[2].GetWidth() - 1.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, r[0].Min.y, r[2].Min.y);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, x0 + fit, r[2].Max.x);
    TEST_ASSERT_TRUE(r[0].Min.x >= x0 - 0.5f);
    /* užší: víc řad, každá končí na mezi, pořadí zůstává (hlavní poslední) */
    fit = r[2].GetWidth() + ui_px(20.0f);
    for (int i = 0; i < 3; i++) uf_frame(draw);
    TEST_ASSERT_TRUE(r[2].Min.y > r[0].Min.y + 1.0f);
    TEST_ASSERT_TRUE(r[2].Min.y >= r[1].Min.y);
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_TRUE(r[i].Min.x >= x0 - 0.5f);
        TEST_ASSERT_TRUE(r[i].Max.x <= x0 + fit + 0.5f);
    }
    TEST_ASSERT_FLOAT_WITHIN(1.0f, x0 + fit, r[2].Max.x);
    uf_context_destroy(ctx);
}

/**
 * @brief Každá sdílená bublina zalamuje na jedinou šířku UI_TOOLTIP_WRAP (S12 Z1).
 *
 * Dlouhý text (i bez ručních konců řádků) nesmí bublinu roztáhnout přes
 * UI_TOOLTIP_WRAP + okraj okna: UiTooltipScope bez parametrů,
 * ui_tooltip_show() i tvar s formátem ui_tooltip_showf(). Krátká bublina
 * zůstává úzká.
 */
static void test_tooltip_always_wraps(void)
{
    ImGuiContext *ctx = uf_context_create();
    static const char *k_long = "Saves a PNG of every emulated frame that differs from the previous one into a new folder until "
                                "you stop it, together with a list of the frame numbers and the time of each of them.";
    for (int s = 0; s < UF_SCALE_COUNT; s++) {
        uf_set_scale(s);
        char msg[64];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        const float limit = ui_px(UI_TOOLTIP_WRAP) + ImGui::GetStyle().WindowPadding.x + 1.0f;
        const float one_line = ImGui::GetFontSize() * 1.5f;
        float h = 0.0f;
        auto scope = [&]() {
            if (UiTooltipScope tip{}) {
                ImGui::TextUnformatted(k_long);
                h = ImGui::GetItemRectSize().y;
            }
        };
        for (int i = 0; i < 3; i++) uf_frame(scope);
        TEST_ASSERT_TRUE_MESSAGE(uf_tooltip_width() > ui_px(UI_TOOLTIP_WRAP) * 0.7f, msg);
        TEST_ASSERT_TRUE_MESSAGE(uf_tooltip_width() <= limit, msg);
        TEST_ASSERT_TRUE_MESSAGE(h > one_line, msg);
        /* bublina nad oblastí menšího písma s vlastní velikostí písma zalamuje stejně */
        auto sized = [&]() {
            if (UiTooltipScope tip{true, UI_FONT_BASE}) ImGui::TextUnformatted(k_long);
        };
        for (int i = 0; i < 3; i++) uf_frame(sized);
        TEST_ASSERT_TRUE_MESSAGE(uf_tooltip_width() <= limit, msg);
        auto shown = [&]() { ui_tooltip_show(k_long); };
        for (int i = 0; i < 3; i++) uf_frame(shown);
        TEST_ASSERT_TRUE_MESSAGE(uf_tooltip_width() <= limit, msg);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(k_long, ui_widgets_test_tooltip_text(), msg);
        auto fmt = [&]() { ui_tooltip_showf("%s %d %%", k_long, 42); };
        for (int i = 0; i < 3; i++) uf_frame(fmt);
        TEST_ASSERT_TRUE_MESSAGE(uf_tooltip_width() <= limit, msg);
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ui_widgets_test_tooltip_text(), "of them. 42 %"), msg);
        auto small = [&]() { ui_tooltip_show("Close"); };
        for (int i = 0; i < 3; i++) uf_frame(small);
        TEST_ASSERT_TRUE_MESSAGE(uf_tooltip_width() > 0.0f && uf_tooltip_width() < ui_px(UI_TOOLTIP_WRAP) * 0.5f, msg);
    }
    uf_context_destroy(ctx);
}

/**
 * @brief Ruční konce řádků uvnitř vět se v bublině spojí, odstavce, výčty a krátké řádky zůstanou (S12 Z1).
 */
static void test_tooltip_reflow(void)
{
    ImGuiContext *ctx = uf_context_create();
    uf_set_scale(0);
    char out[512];
    auto run = [&](const char *text, float wrap) {
        uf_frame([&]() { ui_tooltip_reflow(text, wrap, out, sizeof(out)); });
        return (const char *)out;
    };
    const float wrap = ui_px(UI_TOOLTIP_WRAP);
    /* měkký zlom uprostřed věty: mezera */
    TEST_ASSERT_EQUAL_STRING("Plays the tape signal through the speaker while the tape is running.",
                             run("Plays the tape signal through the speaker while the tape\nis running.", wrap));
    /* konec věty, výčet, prázdný řádek a krátký řádek zůstávají */
    TEST_ASSERT_EQUAL_STRING("Left-click: focus primary Disassembly at the address of the register.\nRight-click: more.",
                             run("Left-click: focus primary Disassembly at the address of the register.\nRight-click: more.", wrap));
    TEST_ASSERT_EQUAL_STRING("Records what the sound hardware does into a new folder\n- psg.vgm\n- beeper.wav",
                             run("Records what the sound hardware does into a new folder\n- psg.vgm\n- beeper.wav", wrap));
    TEST_ASSERT_EQUAL_STRING("A long first paragraph without the final stop at its very end\n\nSecond",
                             run("A long first paragraph without the final stop at its very end\n\nSecond", wrap));
    TEST_ASSERT_EQUAL_STRING("Follow PC\nCtrl+F", run("Follow PC\nCtrl+F", wrap));
    /* bez šířky se nespojuje nic; mezera na konci řádku se nezdvojí */
    TEST_ASSERT_EQUAL_STRING("Plays the tape signal through the speaker while the tape\nis running.",
                             run("Plays the tape signal through the speaker while the tape\nis running.", 0.0f));
    TEST_ASSERT_EQUAL_STRING("Plays the tape signal through the speaker while the tape is running.",
                             run("Plays the tape signal through the speaker while the tape \nis running.", wrap));
    /* malý buffer: výsledek je zakončený a nepřeteče */
    char tiny[16];
    uf_frame([&]() { ui_tooltip_reflow("Plays the tape signal through the speaker\nis running.", wrap, tiny, sizeof(tiny)); });
    TEST_ASSERT_TRUE(strlen(tiny) < sizeof(tiny));
    TEST_ASSERT_EQUAL_STRING("", run(NULL, wrap));
    uf_context_destroy(ctx);
}

/**
 * @brief Na macOS ukáže sdílená bublina i klávesový štítek znak Cmd místo "Ctrl"; volající text nepřevádí.
 */
static void test_shortcut_in_tooltip_and_keycap(void)
{
    ImGuiContext *ctx = uf_context_create();
    ImGuiIO &io = ImGui::GetIO();
    float width[2] = { 0.0f, 0.0f };
    float drawn[2] = { 0.0f, 0.0f };
    for (int mac = 0; mac < 2; mac++) {
        io.ConfigMacOSXBehaviors = (mac != 0);
        uf_frame([&]() {
            width[mac] = ui_keycap_width("Alt+Ctrl+Enter");
            ui_keycap("Alt+Ctrl+Enter");
            drawn[mac] = ImGui::GetItemRectSize().x;
            ui_tooltip_show("Save (Ctrl+S)");
        });
        TEST_ASSERT_EQUAL_STRING(mac ? "Save (" UI_SHORTCUT_CMD "+S)" : "Save (Ctrl+S)", ui_widgets_test_tooltip_text());
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(width[mac], drawn[mac], "the measured keycap width is the drawn one");
    }
    TEST_ASSERT_TRUE_MESSAGE(width[1] < width[0], "the Cmd sign is narrower than Ctrl");
    uf_context_destroy(ctx);
}

/**
 * @brief Vstupní bod testu.
 * @return Počet neúspěšných testů (0 = vše prošlo).
 */
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_form_controls_share_edges);
    RUN_TEST(test_form_label_baseline);
    RUN_TEST(test_form_long_label);
    RUN_TEST(test_form_narrow_window);
    RUN_TEST(test_form_disabled_row);
    RUN_TEST(test_footer_buttons);
    RUN_TEST(test_primary_button_contrast);
    RUN_TEST(test_form_field_surface);
    RUN_TEST(test_combo_chevron_and_select);
    RUN_TEST(test_form_fit_window_width);
    RUN_TEST(test_list_row_fit_width);
    RUN_TEST(test_footer_enter_activates_primary);
    RUN_TEST(test_path_field_browse);
    RUN_TEST(test_path_field_ellipsis);
    RUN_TEST(test_segmented_click_and_keys);
    RUN_TEST(test_slider_value_box);
    RUN_TEST(test_list_row_selection);
    RUN_TEST(test_keycap_hint);
    RUN_TEST(test_tabs_switch_click_and_keys);
    RUN_TEST(test_tabs_body_keeps_size);
    RUN_TEST(test_stepper_clamp_on_commit);
    RUN_TEST(test_slider_float_format_and_reset);
    RUN_TEST(test_slider_float_step);
    RUN_TEST(test_slider_value_entry);
    RUN_TEST(test_slider_hover_no_id_conflict);
    RUN_TEST(test_level_meter_segments);
    RUN_TEST(test_icon_toggle);
    RUN_TEST(test_toggle_chips);
    RUN_TEST(test_toggle_chips_disabled_mask);
    RUN_TEST(test_hexdec_field_linked);
    RUN_TEST(test_hex_field_digits);
    RUN_TEST(test_info_row_table_readonly_path);
    RUN_TEST(test_action_button_geometry);
    RUN_TEST(test_path_text_elide);
    RUN_TEST(test_value_table_right_edge);
    RUN_TEST(test_status_strip_height);
    RUN_TEST(test_footer_keycap_hint);
    RUN_TEST(test_footer_message_never_under_buttons);
    RUN_TEST(test_form_control_need);
    RUN_TEST(test_tooltip_always_wraps);
    RUN_TEST(test_tooltip_hides_while_typing);
    RUN_TEST(test_footer_messages_above_buttons);
    RUN_TEST(test_footer_fit_width);
    RUN_TEST(test_tooltip_reflow);
    RUN_TEST(test_shortcut_in_tooltip_and_keycap);
    return UNITY_END();
}
