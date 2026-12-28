/**
 * @file   ui_table_tool.cpp
 * @brief  Implementace sdílených prvků tabulkových nástrojů (viz ui_table_tool.h).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_shortcut.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

/** @brief Počet barev stylu, které vkládá ui_tool_table_begin(). */
#define UT_TABLE_COLORS 8
/** @brief Počet proměnných stylu, které vkládá ui_tool_table_begin() nad ui_layout_push(). */
#define UT_TABLE_VARS 2
/** @brief Největší délka jména sloupce v záhlaví včetně přípony ID. */
#define UT_HEADER_MAX 96
/** @brief Mezera mezi ikonou, větou, nápovědou a tlačítkem prázdného stavu v logických px. */
#define UT_EMPTY_GAP 8.0f
/** @brief Mezera mezi nápovědou a tlačítkem prázdného stavu v logických px. */
#define UT_EMPTY_ACTION_GAP 16.0f
/** @brief Největší šířka nápovědy prázdného stavu v logických px. */
#define UT_EMPTY_HINT_MAX_W 420.0f
/** @brief Největší délka jména modálu složeného z titulku a ID, včetně ukončovací nuly. */
#define UT_MODAL_NAME_MAX 256
/** @brief Mezera mezi ikonou a popiskem přepínacího tlačítka lišty v logických px (jako u ui_button_icon()). */
#define UT_TOGGLE_ICON_GAP 8.0f
/** @brief Cíl svislého posunu "za koncem obsahu" pro ui_follow_apply(); ImGui ho ořízne na skutečný konec. */
#define UT_FOLLOW_SCROLL_TARGET 1.0e9f

/**
 * @brief Stav právě kreslené nástrojové lišty.
 *
 * Invariant: `active` je true jen mezi ui_toolbar_begin() a ui_toolbar_end().
 */
struct UtToolbar {
    bool active;       /**< lišta je otevřená */
    bool first;        /**< další prvek je první v řadě (bez ImGui::SameLine()) */
    bool right;        /**< kreslí se pravá skupina */
    bool compact;      /**< tlačítka pravé skupiny s ikonou se kreslí jen jako ikona */
    bool has_left;     /**< levá skupina má aspoň jeden prvek */
    float left_end_x;  /**< pravá hrana levé skupiny */
    float right_x0;    /**< levá hrana pravé skupiny */
    float full_extra;  /**< o kolik by pravá skupina byla širší s plnými popisky */
    float shrink;      /**< o kolik má filtr levé skupiny zúžit (z minulého snímku) */
    float shrink_applied; /**< o kolik se filtr v tomto snímku skutečně zúžil */
    float grow;        /**< o kolik je filtr širší než zadaná šířka (kvůli zástupnému textu) */
    ImGuiID id_shrink; /**< klíč uloženého zúžení filtru */
    float content_max; /**< pravý okraj obsahu okna */
    float row_y;       /**< horní hrana řady */
    ImGuiID id_width;  /**< klíč uložené šířky pravé skupiny */
    ImGuiID id_compact; /**< klíč uloženého rozhodnutí o zúžení */
};

/** @brief Stav nástrojové lišty (jedna lišta naráz). */
static UtToolbar s_tb;
/** @brief [test] Zúžení naposledy kreslené lišty. */
static bool s_test_tb_compact = false;
/** @brief [test] Rám naposledy kresleného filtru a obdélník jeho počtu. */
static ImVec4 s_test_filter_field, s_test_filter_count;
/** @brief [test] Barva rámečku naposledy kresleného filtru. */
static ImU32 s_test_filter_border = 0;
/** @brief [test] Barva levého textu naposledy kresleného stavového řádku (0 = bez textu). */
static ImU32 s_test_statusline_color = 0;
/** @brief [test] Rám a stav naposledy kresleného "vybrat vše". */
static ImVec4 s_test_selall_rect;
static int s_test_selall_state = 0;
/** @brief [test] Blok a plocha naposledy kresleného prázdného stavu. */
static ImVec4 s_test_empty_block, s_test_empty_area;
/** @brief [test] Nadpis naposledy kresleného prázdného stavu (ukazatel volajícího, platí do konce snímku). */
static const char *s_test_empty_title = NULL;
/** @brief [test] Podklad a výplň naposledy kresleného proužku podílu. */
static ImRect s_test_bar_track, s_test_bar_fill;
/** @brief [test] Kontrolka naposledy kresleného stavového řádku (nulová bez kontrolky) a začátek jeho levého textu. */
static ImRect s_test_status_led;
static float s_test_status_left_x = 0.0f;
/** @brief [test] Kopie levého textu naposledy kresleného stavového řádku. */
static char s_test_status_left_text[512];
/** @brief [test] Největší počet sloupců, jejichž bubliny záhlaví si pamatuje ui_table_tool_test_header_tip(). */
#define UT_TEST_HEADER_TIPS 32
/** @brief [test] Bubliny záhlaví naposledy kreslené tabulky (ukazatele volajícího; NULL = sloupec bez bubliny). */
static const char *s_test_header_tips[UT_TEST_HEADER_TIPS];
/** @brief Výška řádku právě otevřené tabulky nástroje v pixelech. */
static float s_table_row_h = 0.0f;

/**
 * @brief Bublina se zalomeným textem pro poslední položku, i když je zakázaná; zkratky podle platformy (ui_shortcut_text()).
 * @param text Text; NULL nebo prázdný = nic.
 */
static void ut_tooltip(const char *text)
{
    if (!text || !*text) return;
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) return;
    /* písmo a zalamování se vyjmou před EndTooltip() (UiTooltipScope) */
    if (UiTooltipScope tip{}) {
        ImGui::TextUnformatted(ui_shortcut_text(text).c_str());
    }
}

/**
 * @brief Posun účaří textu vystředěného v prvku dané výšky (pro ImGui::ItemSize()).
 *
 * Prvky jednoho řádku (i řádku tabulky) musí hlásit stejné účaří, jinak
 * ImGui řádek zvětší o jejich rozdíl.
 *
 * @param h Výška prvku v pixelech.
 * @return Vzdálenost horní hrany prvku od horní hrany textu základní velikosti.
 */
static float ut_baseline(float h)
{
    const float y = (h - ImGui::GetFontSize()) * 0.5f;
    return (y > 0.0f) ? floorf(y) : 0.0f;
}

/**
 * @brief Je ikona dostupná v písmu ikon?
 * @param icon Kód ikony; NULL = ne.
 * @return true = ui_draw_icon() ji nakreslí.
 */
static bool ut_icon_available(const char *icon)
{
    if (!icon || !*icon) return false;
    ImFont *font = ui_font_icons();
    if (!font) return false;
    unsigned int c = 0;
    ImTextCharFromUtf8(&c, icon, NULL);
    ImFontBaked *baked = font->GetFontBaked(floorf(ui_px(UI_ICON_SIZE) * UI_ICON_FONT_SCALE));
    return baked && baked->FindGlyphNoFallback((ImWchar)c) != NULL;
}

/* ================================================================
 * Nabídková lišta okna
 * ================================================================ */

bool ui_tool_menubar_begin(void)
{
    return ImGui::BeginMenuBar();
}

void ui_tool_menubar_end(void)
{
    ImGui::EndMenuBar();
}

/* ================================================================
 * Pravá skupina plochých prvků v řádku nabídky
 * ================================================================ */

/**
 * @brief Stav právě kreslené pravé skupiny řádku nabídky.
 *
 * Invarianty: `active` je true jen mezi ui_menubar_right_begin()
 * a ui_menubar_right_end(); `w[L]` je šířka dosud ohlášených prvků na
 * úrovni L včetně mezer mezi nimi; při `measure` se nic nekreslí.
 */
struct UtMenuRight {
    bool active;                          /**< skupina je otevřená */
    bool measure;                         /**< měřicí snímek: šířky nejsou známé, prvky se nekreslí */
    int level;                            /**< úroveň zúžení tohoto snímku (en_UI_MENUBAR_LEVEL) */
    float x0;                             /**< levá hrana skupiny na úrovni `level` */
    float y;                              /**< horní hrana prvků */
    float h;                              /**< výška prvků */
    float left_end;                       /**< konec nabídek (levá mez skupiny bez mezery) */
    float right_edge;                     /**< pravý okraj obsahu okna */
    float w[UI_MENUBAR_LEVEL__COUNT];     /**< šířka skupiny podle úrovně */
    int n[UI_MENUBAR_LEVEL__COUNT];       /**< počet prvků kreslených na úrovni */
    ImGuiID id_w[UI_MENUBAR_LEVEL__COUNT]; /**< klíče uložených šířek */
};

/** @brief Stav pravé skupiny řádku nabídky (jedna naráz). */
static UtMenuRight s_mr;
/** @brief [test] Úroveň a obdélník naposledy kreslené pravé skupiny řádku nabídky. */
static int s_test_mr_level = -1;
static ImVec4 s_test_mr_rect;

/**
 * @brief Zařadí prvek do pravé skupiny řádku nabídky a vrátí jeho místo v tomto snímku.
 *
 * @param widths Šířka prvku na každé úrovni v px; záporná = na úrovni se nekreslí.
 * @param[out] bb Obdélník prvku na úrovni tohoto snímku.
 * @return true = prvek se v tomto snímku kreslí do @p bb; false = nekreslí se (úroveň ho schovává, měřicí snímek).
 * @pre s_mr.active.
 */
static bool ut_mr_place(const float widths[UI_MENUBAR_LEVEL__COUNT], ImRect *bb)
{
    const float gap = ui_px(UI_MENUBAR_ITEM_GAP);
    bool draw = false;
    for (int l = 0; l < UI_MENUBAR_LEVEL__COUNT; l++) {
        if (widths[l] < 0.0f) continue;
        const float x = s_mr.w[l] + (s_mr.n[l] > 0 ? gap : 0.0f);
        if (l == s_mr.level && !s_mr.measure) {
            *bb = ImRect(s_mr.x0 + x, s_mr.y, s_mr.x0 + x + widths[l], s_mr.y + s_mr.h);
            draw = true;
        }
        s_mr.w[l] = x + widths[l];
        s_mr.n[l]++;
    }
    return draw;
}

/**
 * @brief Bublina posledního prvku pravé skupiny řádku nabídky, i když je zakázaný; text zaznamená pro testy.
 * @param text Přeložený text; NULL nebo prázdný = nic.
 * @pre Hned po prvku (ImGui::ItemAdd()).
 */
static void ut_mr_tooltip(const char *text)
{
    if (!text || !*text) return;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ui_tooltip_show(text);
}

void ui_menubar_right_begin(const char *id)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(!s_mr.active && "ui_menubar_right_begin: groups do not nest");
    ImGui::PushID(id ? id : "ui_menubar_right");
    memset(&s_mr, 0, sizeof(s_mr));
    s_mr.active = true;
    const ImRect bar = window->MenuBarRect();
    const float inset = ui_px(UI_MENUBAR_ITEM_INSET);
    s_mr.y = floorf(bar.Min.y + inset);
    s_mr.h = floorf(bar.GetHeight() - 2.0f * inset);
    /* kurzor řádku nabídky stojí za poslední nabídkou (včetně její mezery) */
    s_mr.left_end = window->DC.CursorPos.x;
    s_mr.right_edge = floorf(window->Pos.x + window->Size.x - window->WindowPadding.x);
    static const char *const keys[UI_MENUBAR_LEVEL__COUNT] = {"##mr_w0", "##mr_w1", "##mr_w2"};
    float stored[UI_MENUBAR_LEVEL__COUNT];
    float widest = 0.0f;
    for (int l = 0; l < UI_MENUBAR_LEVEL__COUNT; l++) {
        s_mr.id_w[l] = window->GetID(keys[l]);
        stored[l] = window->StateStorage.GetFloat(s_mr.id_w[l], 0.0f);
        if (stored[l] > widest) widest = stored[l];
    }
    s_mr.measure = widest <= 0.0f;
    const float min_x = s_mr.left_end + ui_px(UI_TOOLBAR_GROUP_GAP);
    s_mr.level = UI_MENUBAR_LEVEL_ICONS;
    for (int l = 0; l < UI_MENUBAR_LEVEL__COUNT; l++) {
        if (s_mr.right_edge - stored[l] >= min_x) {
            s_mr.level = l;
            break;
        }
    }
    s_mr.x0 = floorf(s_mr.right_edge - stored[s_mr.level]);
    if (s_mr.x0 < min_x) s_mr.x0 = min_x;
}

en_UI_MENUBAR_LEVEL ui_menubar_right_level(void)
{
    return (en_UI_MENUBAR_LEVEL)s_mr.level;
}

bool ui_menubar_icon_button(const char *id, const char *icon, const char *fallback, bool enabled, const char *tooltip)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (!s_mr.active || window->SkipItems || !id) return false;
    const float is = ui_px(UI_ICON_SIZE);
    float w = is + 2.0f * ui_px(UI_MENUBAR_ITEM_PAD_X);
    const bool has_icon = ut_icon_available(icon);
    if (!has_icon && fallback && *fallback) {
        const float tw = ceilf(ImGui::CalcTextSize(fallback, NULL, true).x) + 2.0f * ui_px(UI_MENUBAR_ITEM_PAD_X);
        if (tw > w) w = tw;
    }
    const float widths[UI_MENUBAR_LEVEL__COUNT] = {w, w, w};
    ImRect bb;
    if (!ut_mr_place(widths, &bb)) return false;
    const ImGuiID iid = window->GetID(id);
    bool pressed = false;
    ImGui::BeginDisabled(!enabled);
    /* bez ImGui::ItemSize(): prvek leží na pevném místě a řádek nabídky ani obsah okna nezvětšuje */
    if (ImGui::ItemAdd(bb, iid)) {
        bool hovered = false, held = false;
        pressed = ImGui::ButtonBehavior(bb, iid, &hovered, &held, ImGuiButtonFlags_NoNavFocus);
        ImDrawList *dl = window->DrawList;
        ImGui::RenderNavCursor(bb, iid);
        if (hovered || held) dl->AddRectFilled(bb.Min, bb.Max, ui_col(held ? UI_COL_PRESSED : UI_COL_RAISED), ui_px(UI_RADIUS_CONTROL));
        const ImU32 col = ui_col(hovered ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY);
        if (has_icon) {
            ui_draw_icon(dl, ImVec2(floorf(bb.Min.x + (bb.GetWidth() - is) * 0.5f), floorf(bb.Min.y + (bb.GetHeight() - is) * 0.5f)), is, icon, col);
        } else if (fallback && *fallback) {
            const ImVec2 ts = ImGui::CalcTextSize(fallback, NULL, true);
            dl->AddText(ImVec2(floorf(bb.Min.x + (bb.GetWidth() - ts.x) * 0.5f), floorf(bb.Min.y + (bb.GetHeight() - ts.y) * 0.5f)), col,
                        fallback, ImGui::FindRenderedTextEnd(fallback));
        }
    }
    ImGui::EndDisabled();
    ut_mr_tooltip(tooltip);
    return pressed && enabled;
}

void ui_menubar_text(const char *text, const char *widest)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (!s_mr.active || window->SkipItems || !text || !*text) return;
    if (!widest || !*widest) widest = text;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float tw = ceilf(ImGui::CalcTextSize(widest, NULL, false).x);
    const float w = tw + 2.0f * ui_px(UI_MENUBAR_ITEM_PAD_X);
    const float widths[UI_MENUBAR_LEVEL__COUNT] = {w, -1.0f, -1.0f};
    ImRect bb;
    if (ut_mr_place(widths, &bb) && ImGui::ItemAdd(bb, 0)) {
        const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
        window->DrawList->AddText(ImVec2(floorf(bb.Max.x - ui_px(UI_MENUBAR_ITEM_PAD_X) - ts.x), floorf(bb.Min.y + (bb.GetHeight() - ts.y) * 0.5f)),
                                  ui_col(UI_COL_TEXT_SECONDARY), text);
    }
    ImGui::PopFont();
}

bool ui_menubar_toggle(const char *label, const char *icon, bool *state, const char *tooltip)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (!s_mr.active || window->SkipItems || !label || !state) return false;
    const bool has_icon = ut_icon_available(icon);
    const float is = ui_px(UI_ICON_SIZE);
    const float pad = ui_px(UI_MENUBAR_ITEM_PAD_X);
    const ImVec2 ls = ImGui::CalcTextSize(label, NULL, true);
    const float icon_w = has_icon ? is + ui_px(UI_MENUBAR_ITEM_GAP) : 0.0f;
    const float full_w = ceilf(icon_w + ls.x) + 2.0f * pad;
    const float icon_only_w = is + 2.0f * pad;
    const float widths[UI_MENUBAR_LEVEL__COUNT] = {full_w, full_w, has_icon ? icon_only_w : full_w};
    const bool icon_only = has_icon && s_mr.level >= UI_MENUBAR_LEVEL_ICONS;
    ImRect bb;
    if (!ut_mr_place(widths, &bb)) return false;
    const ImGuiID iid = window->GetID(label);
    bool pressed = false;
    if (ImGui::ItemAdd(bb, iid)) {
        bool hovered = false, held = false;
        pressed = ImGui::ButtonBehavior(bb, iid, &hovered, &held, ImGuiButtonFlags_NoNavFocus);
        if (pressed) *state = !*state;
        const bool on = *state;
        ImDrawList *dl = window->DrawList;
        const float rounding = ui_px(UI_RADIUS_CONTROL);
        ImGui::RenderNavCursor(bb, iid);
        if (held) dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_PRESSED), rounding);
        else if (on) dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_SELECTED), rounding);
        else if (hovered) dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_RAISED), rounding);
        if (on) {
            /* akcentní linka u spodní hrany jako ui_toolbar_toggle(): zapnutý stav je poznat i bez barvy plochy */
            const float lw = ui_px(UI_ACCENT_LINE_W);
            const float lx = ImMin(rounding, bb.GetWidth() * 0.25f);
            dl->AddRectFilled(ImVec2(bb.Min.x + lx, bb.Max.y - lw), ImVec2(bb.Max.x - lx, bb.Max.y), ui_col(UI_COL_ACCENT));
        }
        const ImU32 text = ui_col((on || hovered) ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY);
        float x = bb.Min.x + pad;
        if (has_icon) ui_draw_icon(dl, ImVec2(floorf(x), floorf(bb.Min.y + (bb.GetHeight() - is) * 0.5f)), is, icon, text);
        x += icon_w;
        if (!icon_only)
            dl->AddText(ImVec2(floorf(x), floorf(bb.Min.y + (bb.GetHeight() - ls.y) * 0.5f)), text, label, ImGui::FindRenderedTextEnd(label));
    }
    if (icon_only) {
        /* popisek bez přípony ID jako první řádek bubliny */
        const char *end = ImGui::FindRenderedTextEnd(label);
        char tip[512];
        if (tooltip && *tooltip) snprintf(tip, sizeof(tip), "%.*s\n%s", (int)(end - label), label, tooltip);
        else snprintf(tip, sizeof(tip), "%.*s", (int)(end - label), label);
        ut_mr_tooltip(tip);
    } else {
        ut_mr_tooltip(tooltip);
    }
    return pressed;
}

float ui_menubar_right_end(void)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(s_mr.active && "ui_menubar_right_end: no group is open");
    for (int l = 0; l < UI_MENUBAR_LEVEL__COUNT; l++) window->StateStorage.SetFloat(s_mr.id_w[l], ceilf(s_mr.w[l]));
    if (s_mr.measure) {
        s_test_mr_level = -1;
        s_test_mr_rect = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    } else {
        s_test_mr_level = s_mr.level;
        s_test_mr_rect = ImVec4(s_mr.x0, s_mr.y, s_mr.x0 + s_mr.w[s_mr.level], s_mr.y + s_mr.h);
    }
    const float need = (s_mr.left_end - window->Pos.x) + ui_px(UI_TOOLBAR_GROUP_GAP) + ceilf(s_mr.w[UI_MENUBAR_LEVEL_ICONS])
                       + window->WindowPadding.x;
    s_mr.active = false;
    ImGui::PopID();
    return ceilf(need);
}

ImVec4 ui_table_tool_test_menubar_right(int *level)
{
    if (level) *level = s_test_mr_level;
    return s_test_mr_rect;
}

/* ================================================================
 * Nástrojová lišta
 * ================================================================ */

void ui_toolbar_begin(const char *id)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(!s_tb.active && "ui_toolbar_begin: toolbars do not nest");
    ImGui::PushID(id ? id : "ui_toolbar");
    ui_layout_push();
    /* prvek lišty není výchozím fokusem navigace okna (zkoušky myší K1): okno otevřené z nabídky klávesnicí by jinak
     * mělo rámeček fokusu a bublinu na prvním tlačítku lišty a Enter by ho stiskl; náhradu bez jiného kandidáta
     * zahodí ui_window_end(). Tab a šipky na prvky lišty dojdou dál. */
    ImGui::PushItemFlag(ImGuiItemFlags_NoNavDefaultFocus, true);
    memset(&s_tb, 0, sizeof(s_tb));
    s_tb.active = true;
    s_tb.first = true;
    s_tb.id_width = window->GetID("##tb_right_w");
    s_tb.id_compact = window->GetID("##tb_compact");
    s_tb.compact = window->StateStorage.GetBool(s_tb.id_compact, false);
    s_tb.id_shrink = window->GetID("##tb_shrink");
    s_tb.shrink = window->StateStorage.GetFloat(s_tb.id_shrink, 0.0f);
    s_tb.content_max = window->DC.CursorPos.x + ImGui::GetContentRegionAvail().x;
    s_tb.row_y = window->DC.CursorPos.y;
    s_tb.left_end_x = window->DC.CursorPos.x;
}

void ui_toolbar_item(void)
{
    if (!s_tb.active) return;
    if (!s_tb.first) ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    s_tb.first = false;
}

bool ui_toolbar_button(const char *label, const char *icon, bool enabled, const char *tooltip)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !label) return false;
    ui_toolbar_item();
    const bool has_icon = ut_icon_available(icon);
    const float full_w = ui_button_icon_fit_width(label, has_icon ? icon : NULL);
    const bool compact = s_tb.active && s_tb.right && s_tb.compact && has_icon;
    bool pressed;
    ImGui::BeginDisabled(!enabled);
    if (compact) {
        /* jen ikona: čtverec, popisek slouží jako ID a jde do bubliny */
        const float side = ui_px(UI_CONTROL_H);
        ImGui::PushID(label);
        const ImVec2 pos = window->DC.CursorPos;
        pressed = ui_button_ex("##icon_only", UI_BUTTON_DEFAULT, ImVec2(side, side), 0);
        const float is = ui_px(UI_ICON_SIZE);
        ui_draw_icon(window->DrawList, ImVec2(floorf(pos.x + (side - is) * 0.5f), floorf(pos.y + (side - is) * 0.5f)), is, icon,
                     ui_col(UI_COL_TEXT));
        ImGui::PopID();
        s_tb.full_extra += full_w - side;
    } else {
        pressed = ui_button_icon(label, has_icon ? icon : NULL, UI_BUTTON_DEFAULT, 0.0f);
    }
    ImGui::EndDisabled();
    if (compact) {
        /* popisek bez přípony ID jako první věta bubliny */
        const char *end = ImGui::FindRenderedTextEnd(label);
        char tip[512];
        if (tooltip && *tooltip) snprintf(tip, sizeof(tip), "%.*s\n%s", (int)(end - label), label, tooltip);
        else snprintf(tip, sizeof(tip), "%.*s", (int)(end - label), label);
        ut_tooltip(tip);
    } else {
        ut_tooltip(tooltip);
    }
    return pressed && enabled;
}

void ui_toolbar_text(const char *text)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !text || !*text) return;
    ui_toolbar_item();
    const float h = ui_px(UI_CONTROL_H);
    /* účaří jako u tlačítek lišty (základní písmo), i když se text kreslí menším */
    const float base_y = ut_baseline(h);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + ceilf(ts.x), pos.y + h));
    ImGui::ItemSize(bb.GetSize(), base_y);
    if (ImGui::ItemAdd(bb, 0))
        window->DrawList->AddText(ImVec2(pos.x, floorf(pos.y + (h - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), text);
    ImGui::PopFont();
}

void ui_toolbar_right(void)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (!s_tb.active || s_tb.right) return;
    /* pravá hrana levé skupiny = konec posledního prvku řady */
    s_tb.has_left = !s_tb.first;
    if (s_tb.has_left) s_tb.left_end_x = window->DC.CursorPosPrevLine.x;
    s_tb.right = true;
    const float stored_w = window->StateStorage.GetFloat(s_tb.id_width, 0.0f);
    float x = floorf(s_tb.content_max - stored_w);
    const float min_x = s_tb.has_left ? s_tb.left_end_x + ui_px(UI_TOOLBAR_GROUP_GAP) : s_tb.left_end_x;
    if (x < min_x) x = min_x;
    s_tb.right_x0 = x;
    if (s_tb.has_left) ImGui::SameLine(0.0f, 0.0f);
    window->DC.CursorPos.x = x;
    /* první prvek pravé skupiny se klade přímo na kurzor */
    s_tb.first = true;
}

void ui_toolbar_end(void)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(s_tb.active && "ui_toolbar_end: no toolbar is open");
    if (s_tb.right && s_tb.first && !window->SkipItems) {
        /* prázdná pravá skupina: kurzor stojí u pravého okraje na rozdělaném řádku; prvek nulové šířky řádek uzavře,
         * aby další prvek okna začínal vlevo pod lištou */
        ImGui::Dummy(ImVec2(0.0f, ui_px(UI_CONTROL_H)));
    }
    if (s_tb.right && !window->SkipItems) {
        /* šířka pravé skupiny pro příští snímek a rozhodnutí, zda se obě skupiny vejdou s plnými popisky */
        const float drawn_w = s_tb.first ? 0.0f : window->DC.CursorPosPrevLine.x - s_tb.right_x0;
        window->StateStorage.SetFloat(s_tb.id_width, ceilf(drawn_w));
        const float gap = s_tb.has_left ? ui_px(UI_TOOLBAR_GROUP_GAP) : 0.0f;
        /* levá skupina s filtrem v plné šířce; o zúžení tlačítek na ikony rozhoduje filtr v zadané šířce */
        const float left_full = s_tb.left_end_x + s_tb.shrink_applied;
        const float need_full = left_full - s_tb.grow + gap + drawn_w + s_tb.full_extra;
        const bool compact = need_full > s_tb.content_max + 0.5f;
        window->StateStorage.SetBool(s_tb.id_compact, compact);
        /* co se nevejde ani tak, ubere se příště filtru (až po UI_FILTER_MIN_W) */
        const float over = left_full + gap + drawn_w - s_tb.content_max;
        window->StateStorage.SetFloat(s_tb.id_shrink, over > 0.0f ? ceilf(over) : 0.0f);
        s_test_tb_compact = s_tb.compact;
    } else {
        s_test_tb_compact = false;
    }
    s_tb.active = false;
    ImGui::PopItemFlag();
    ui_layout_pop();
    ImGui::PopID();
}

/* ================================================================
 * Filtr
 * ================================================================ */

/** @brief Kapacita ohlášená ui_filter_set_next_capacity() pro nejbližší pole filtru (0 = žádná). */
static size_t s_filter_next_capacity = 0;

void ui_filter_set_next_capacity(size_t capacity)
{
    s_filter_next_capacity = capacity;
}

bool ui_filter_field(const char *id, char *buf, int buf_size, const char *placeholder, size_t shown, size_t total,
                     float width_logical)
{
    return ui_filter_field_ex(id, buf, buf_size, placeholder, shown, total, width_logical, NULL, false);
}

bool ui_filter_field_ex(const char *id, char *buf, int buf_size, const char *placeholder, size_t shown, size_t total,
                        float width_logical, const char *icon, bool error)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (!icon || !*icon) icon = ICON_LC_SEARCH;
    /* ohlášená kapacita platí jen pro toto pole, i když se nekreslí */
    const size_t capacity = s_filter_next_capacity;
    s_filter_next_capacity = 0;
    if (window->SkipItems || !id || !buf || buf_size <= 0) return false;
    ui_toolbar_item();

    const float h = ui_px(UI_CONTROL_H);
    float w = floorf(ui_px(width_logical));
    const float pad = ui_px(UI_CONTROL_PAD_X);
    const float is = ui_px(UI_ICON_SIZE);
    const float gap = ui_px(UI_ROW_GAP * 0.5f);
    char count[48];
    snprintf(count, sizeof(count), "%zu / %zu", shown, total);
    if (s_tb.active && !s_tb.right) {
        /* v liště: pole se rozšíří, aby se vešel celý zástupný text, a zúží, když se lišta do okna nevejde.
         * Místo pro počet se nebere z právě kresleného počtu, ale z rezervy "N / N" (UI_FILTER_COUNT_DIGITS
         * číslic, víc pro ohlášenou kapacitu nebo větší počet), která se v okně jen zvětšuje: jinak by se pole
         * se změnou počtu číslic (psaní do filtru, 999 -> 1000, smazání záznamů) zúžilo a prvky za ním poskočily */
        size_t widest = shown > total ? shown : total;
        if (capacity > widest) widest = capacity;
        int digits = 1;
        for (size_t v = widest; v >= 10; v /= 10) digits++;
        if (digits < UI_FILTER_COUNT_DIGITS) digits = UI_FILTER_COUNT_DIGITS;
        /* rezerva se pamatuje v číslicích (ne v px), aby po změně měřítka UI odpovídala písmu */
        const ImGuiID count_key = ImHashStr("##ui_filter_count_digits", 0, window->GetID(id));
        const int stored_digits = window->StateStorage.GetInt(count_key, 0);
        if (stored_digits > digits) digits = stored_digits;
        if (digits > 20) digits = 20;
        window->StateStorage.SetInt(count_key, digits);
        char count_max[48];
        snprintf(count_max, sizeof(count_max), "%0*d / %0*d", digits, 0, digits, 0);
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        const float count_w = ImGui::CalcTextSize(count_max, NULL, false).x;
        ImGui::PopFont();
        const float hint_w = placeholder ? ImGui::CalcTextSize(placeholder, NULL, false).x : 0.0f;
        const float fit = ceilf(pad + is + gap + hint_w + 2.0f * gap + count_w + pad);
        const float base = w;
        if (fit > w) w = fit;
        s_tb.grow = w - base;
        float min_w = ui_px(UI_FILTER_MIN_W);
        if (min_w > w) min_w = w;
        float cut = s_tb.shrink;
        if (cut > w - min_w) cut = w - min_w;
        if (cut < 0.0f) cut = 0.0f;
        w -= cut;
        s_tb.shrink_applied = cut;
    }
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + h));
    const float rounding = ui_px(UI_RADIUS_CONTROL);
    ImDrawList *dl = window->DrawList;
    bool changed = false;

    ImGui::BeginGroup();
    ImGui::PushID(id);
    dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_CARD), rounding);

    /* ikona vlevo (lupa, u filtru výrazem trychtýř) */
    float x = bb.Min.x + pad;
    const bool has_icons = ut_icon_available(icon);
    if (has_icons) {
        ui_draw_icon(dl, ImVec2(x, floorf(bb.Min.y + (h - is) * 0.5f)), is, icon, ui_col(UI_COL_TEXT_SECONDARY));
        x += is + gap;
    }

    /* počet vpravo, před ním křížek (jen u neprázdného textu) */
    ImFont *mono = ui_font_mono();
    ImGui::PushFont(mono, UI_FONT_SMALL);
    const ImVec2 cs = ImGui::CalcTextSize(count, NULL, false);
    const float count_x = floorf(bb.Max.x - pad - cs.x);
    const ImVec2 count_pos(count_x, floorf(bb.Min.y + (h - cs.y) * 0.5f));
    dl->AddText(count_pos, ui_col(UI_COL_TEXT_SECONDARY), count);
    ImGui::PopFont();
    s_test_filter_count = ImVec4(count_pos.x, count_pos.y, count_pos.x + cs.x, count_pos.y + cs.y);

    float right = count_x - gap;
    const bool has_text = buf[0] != '\0';
    const float clear_w = is + gap;
    if (has_text) right -= clear_w;

    /* textová část bez vlastního rámu */
    float text_w = right - x;
    if (text_w < ui_px(UI_FILTER_TEXT_MIN_W)) text_w = ui_px(UI_FILTER_TEXT_MIN_W);
    ImGui::SetCursorScreenPos(ImVec2(x, bb.Min.y));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    float pad_y = floorf((h - ImGui::GetFontSize()) * 0.5f);
    if (pad_y < 0.0f) pad_y = 0.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, pad_y));
    ImGui::SetNextItemWidth(text_w);
    const ImVec2 text_pos(x, bb.Min.y + pad_y);
    if (ImGui::InputText("##text", buf, (size_t)buf_size)) changed = true;
    const bool active = ImGui::IsItemActive();
    const bool hovered = ImGui::IsItemHovered();
    if (!buf[0] && placeholder && *placeholder) {
        /* zástupný text kreslí pole samo: co se nevejde, zkrátí výpustkou (ImGui by text jen ořízl) */
        const ImVec2 hs = ImGui::CalcTextSize(placeholder, NULL, false);
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_DISABLED));
        ImGui::RenderTextEllipsis(dl, text_pos, ImVec2(x + text_w, text_pos.y + hs.y), x + text_w, placeholder, NULL, &hs);
        ImGui::PopStyleColor();
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);

    if (has_text) {
        const ImVec2 cp(right + gap * 0.5f, floorf(bb.Min.y + (h - is) * 0.5f));
        ImGui::SetCursorScreenPos(ImVec2(right, bb.Min.y));
        const bool pressed = ImGui::InvisibleButton("##clear", ImVec2(clear_w, h));
        const ImU32 col = ui_col(ImGui::IsItemHovered() ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY);
        if (!ui_draw_icon(dl, cp, is, ICON_LC_X, col)) dl->AddText(ImVec2(cp.x + is * 0.25f, floorf(bb.Min.y + (h - ImGui::GetFontSize()) * 0.5f)), col, "x");
        {
            UiTextFontScope font;
            ut_tooltip(_("Clear the filter text."));
        }
        if (pressed) {
            buf[0] = '\0';
            changed = true;
        }
    }

    /* neplatný text má červený rámeček v každém stavu pole */
    const ImU32 border = ui_col(error ? UI_COL_RED : (active ? UI_COL_ACCENT : (hovered ? UI_COL_TEXT_SECONDARY : UI_COL_BORDER_CONTROL)));
    dl->AddRect(bb.Min, bb.Max, border, rounding, ui_border_px());
    s_test_filter_border = border;
    ImGui::PopID();
    /* skupina zabere přesně rám pole */
    ImGui::SetCursorScreenPos(bb.Min);
    ImGui::Dummy(bb.GetSize());
    ImGui::EndGroup();
    s_test_filter_field = ImVec4(bb.Min.x, bb.Min.y, bb.Max.x, bb.Max.y);
    return changed;
}

/**
 * @brief Je text čistě ASCII?
 * @param s Text ukončený nulou.
 * @return true = všechny bajty jsou pod 0x80.
 */
static bool ut_is_ascii(const char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s >= 0x80) return false;
    return true;
}

bool ui_filter_match(const char *needle, const char *haystack)
{
    if (!needle || !*needle) return true;
    if (!haystack) return false;
    if (ut_is_ascii(needle) && ut_is_ascii(haystack)) {
        const size_t nl = strlen(needle), hl = strlen(haystack);
        if (nl > hl) return false;
        for (size_t i = 0; i + nl <= hl; i++) {
            size_t j = 0;
            for (; j < nl; j++)
                if (g_ascii_tolower(haystack[i + j]) != g_ascii_tolower(needle[j])) break;
            if (j == nl) return true;
        }
        return false;
    }
    gchar *n = g_utf8_casefold(needle, -1);
    gchar *h = g_utf8_casefold(haystack, -1);
    const bool found = n && h && strstr(h, n) != NULL;
    g_free(n);
    g_free(h);
    return found;
}

/* ================================================================
 * Třístavové "vybrat vše"
 * ================================================================ */

int ui_select_all_header(const char *id, size_t selected, size_t total)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id) return -1;
    const int state = (total > 0 && selected >= total) ? 2 : (selected > 0 ? 1 : 0);
    const float h = ui_px(UI_CONTROL_H);
    const float box = ui_px(UI_CHECKBOX_SIZE);
    const ImGuiID iid = window->GetID(id);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + box, pos.y + h));
    s_test_selall_rect = ImVec4(bb.Min.x, bb.Min.y, bb.Max.x, bb.Max.y);
    s_test_selall_state = state;
    ImGui::ItemSize(bb.GetSize(), ut_baseline(bb.GetHeight()));
    const bool disabled = (total == 0);
    ImGui::BeginDisabled(disabled);
    int result = -1;
    if (ImGui::ItemAdd(bb, iid)) {
        bool hovered = false, held = false;
        const bool pressed = ImGui::ButtonBehavior(bb, iid, &hovered, &held);
        if (pressed && !disabled) result = (state == 2) ? 0 : 1;

        const ImVec2 bmin(pos.x, floorf(pos.y + (h - box) * 0.5f));
        const ImVec2 bmax(bmin.x + box, bmin.y + box);
        const float rounding = ui_px(UI_CHECKBOX_RADIUS);
        ImDrawList *dl = window->DrawList;
        ImGui::RenderNavCursor(bb, iid);
        if (state == 0) {
            dl->AddRectFilled(bmin, bmax, ui_col(hovered && !disabled ? UI_COL_RAISED : UI_COL_CARD), rounding);
            dl->AddRect(bmin, bmax, ui_col(UI_COL_BORDER_CONTROL), rounding, ui_border_px());
        } else {
            dl->AddRectFilled(bmin, bmax, ui_col(UI_COL_ACCENT), rounding);
            const ImU32 mark = ui_col(UI_COL_ON_ACCENT);
            const float icon = floorf(box * 0.8f);
            const float off = floorf((box - icon) * 0.5f);
            if (!ui_draw_icon(dl, ImVec2(bmin.x + off, bmin.y + off), icon, state == 2 ? ICON_LC_CHECK : ICON_LC_MINUS, mark)) {
                /* bez písma ikon: značka ImGui, u částečného výběru vodorovná čárka */
                const float m = floorf(box * 0.2f);
                if (state == 2) ImGui::RenderCheckMark(dl, ImVec2(bmin.x + m, bmin.y + m), mark, box - 2.0f * m);
                else dl->AddRectFilled(ImVec2(bmin.x + m, floorf(bmin.y + box * 0.5f - 1.0f)), ImVec2(bmax.x - m, floorf(bmin.y + box * 0.5f + 1.0f)), mark);
            }
        }
    }
    ImGui::EndDisabled();
    {
        UiTextFontScope font;
        ut_tooltip(state == 2 ? _("Deselect all shown rows.") : _("Select all shown rows."));
    }
    return result;
}

/* ================================================================
 * Tabulka nástroje
 * ================================================================ */

bool ui_tool_table_begin(const char *id, int columns, ImGuiTableFlags extra)
{
    return ui_tool_table_begin_ex(id, columns, extra, true);
}

bool ui_tool_table_begin_ex(const char *id, int columns, ImGuiTableFlags extra, bool scroll)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id || columns < 1) return false;

    ui_layout_push();
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ui_px(UI_TOOL_CELL_PAD_X), 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, UI_COL_RAISED);
    ImGui::PushStyleColor(ImGuiCol_TableRowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, UI_COL_CARD);
    ImGui::PushStyleColor(ImGuiCol_TableBorderLight, UI_COL_BORDER);
    ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, UI_COL_BORDER);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, UI_COL_PANEL);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, UI_COL_RAISED);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, UI_COL_PRESSED);
    /* bez vlastního posuvu je tabulka vysoká podle řádků (záhlaví pak nemá kde zamrznout) */
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersOuter |
                                  (scroll ? ImGuiTableFlags_ScrollY : ImGuiTableFlags_None) | ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_SizingFixedFit | extra;
    if (!ImGui::BeginTable(id, columns, flags, ImVec2(0.0f, 0.0f))) {
        ImGui::PopStyleColor(UT_TABLE_COLORS);
        ImGui::PopStyleVar(UT_TABLE_VARS);
        ui_layout_pop();
        return false;
    }
    if (scroll) ImGui::TableSetupScrollFreeze(0, 1);
    s_table_row_h = ui_px(UI_TOOL_ROW_H);
    return true;
}

void ui_tool_table_headers(void)
{
    ui_tool_table_headers_tips(NULL);
}

void ui_tool_table_headers_tips(const char *const *tips)
{
    const int columns = ImGui::TableGetColumnCount();
    if (columns <= 0) return;
    for (int c = 0; c < UT_TEST_HEADER_TIPS; c++) s_test_header_tips[c] = (tips && c < columns) ? tips[c] : NULL;
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers, s_table_row_h);
    ImGuiTable *table = ImGui::GetCurrentTable();
    const float row_y = table ? table->RowPosY1 : ImGui::GetCursorScreenPos().y;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float fs = ImGui::GetFontSize();
    for (int c = 0; c < columns; c++) {
        if (!ImGui::TableSetColumnIndex(c)) continue;
        const char *name = ImGui::TableGetColumnName(c);
        const char *end = name ? ImGui::FindRenderedTextEnd(name) : NULL;
        char shown[UT_HEADER_MAX], upper[UT_HEADER_MAX], label[32];
        snprintf(shown, sizeof(shown), "%.*s", name ? (int)(end - name) : 0, name ? name : "");
        ui_text_upper(upper, sizeof(upper), shown);
        const float x = ImGui::GetCursorScreenPos().x;
        /* prázdný TableHeader() nese chování záhlaví (změna šířky tahem); text se kreslí zvlášť na střed řádku */
        snprintf(label, sizeof(label), "##hdr%d", c);
        ImGui::TableHeader(label);
        if (tips && tips[c]) ut_tooltip(tips[c]);
        if (upper[0])
            ImGui::GetWindowDrawList()->AddText(ImVec2(floorf(x), floorf(row_y + (s_table_row_h - fs) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), upper);
    }
    ImGui::PopFont();
}

void ui_tool_table_row(bool selected)
{
    ImGui::TableNextRow(ImGuiTableRowFlags_None, s_table_row_h);
    ImGui::TableSetColumnIndex(0);
    if (!selected) return;
    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui_col(UI_COL_SELECTED));
    ImGuiTable *table = ImGui::GetCurrentTable();
    if (!table) return;
    /* akcentní pruh u levé hrany prvního sloupce (uvnitř jeho ořezu) */
    const float x = table->Columns[0].MinX;
    const float y = table->RowPosY1;
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x, y), ImVec2(x + ui_px(UI_ACCENT_LINE_W), y + s_table_row_h), ui_col(UI_COL_ACCENT));
}

bool ui_tool_cell_text(const char *id, const char *text, unsigned int col_token, bool mono, bool right, bool *double_clicked)
{
    if (double_clicked) *double_clicked = false;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id) return false;
    const float h = (s_table_row_h > 0.0f) ? s_table_row_h : ui_px(UI_TOOL_ROW_H);
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + (w > 1.0f ? w : 1.0f), pos.y + h));
    const ImGuiID iid = window->GetID(id);
    ImGui::ItemSize(bb.GetSize(), ut_baseline(bb.GetHeight()));
    if (!ImGui::ItemAdd(bb, iid)) return false;
    bool hovered = false, held = false;
    ImGui::ButtonBehavior(bb, iid, &hovered, &held, ImGuiButtonFlags_PressedOnClick | ImGuiButtonFlags_AllowOverlap);
    if (hovered && double_clicked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) *double_clicked = true;
    ImDrawList *dl = window->DrawList;
    if (hovered && double_clicked) dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_RAISED));
    if (text && *text) {
        ImFont *font = mono ? ui_font_mono() : NULL;
        if (font) ImGui::PushFont(font, 0.0f);
        const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(col_token));
        if (!right && ts.x > bb.GetWidth()) {
            const float ty = floorf(bb.Min.y + (h - ts.y) * 0.5f);
            ImGui::RenderTextEllipsis(dl, ImVec2(bb.Min.x, ty), ImVec2(bb.Max.x, ty + ts.y), bb.Max.x, text, NULL, &ts);
        } else {
            ImGui::RenderTextClipped(bb.Min, bb.Max, text, NULL, &ts, ImVec2(right ? 1.0f : 0.0f, 0.5f), &bb);
        }
        ImGui::PopStyleColor();
        if (font) ImGui::PopFont();
    }
    return hovered;
}

bool ui_tool_cell_hex(const char *id, unsigned int value, int digits, bool *double_clicked)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (double_clicked) *double_clicked = false;
    if (window->SkipItems || !id) return false;
    if (digits < 1) digits = 1;
    if (digits > 8) digits = 8;
    const ImVec2 pos = window->DC.CursorPos;
    const float h = (s_table_row_h > 0.0f) ? s_table_row_h : ui_px(UI_TOOL_ROW_H);
    /* buňka bez textu nese chování; číslo se kreslí zvlášť dvěma barvami */
    const bool hovered = ui_tool_cell_text(id, NULL, UI_COL_TEXT, true, false, double_clicked);
    char num[16];
    snprintf(num, sizeof(num), "%0*X", digits, value);
    UiMonoFontScope mono;
    const float fs = ImGui::GetFontSize();
    const float y = floorf(pos.y + (h - fs) * 0.5f);
    const float prefix_w = ImGui::CalcTextSize("0x", NULL, false).x;
    window->DrawList->AddText(ImVec2(pos.x, y), ui_col(UI_COL_TEXT_SECONDARY), "0x");
    window->DrawList->AddText(ImVec2(pos.x + prefix_w, y), ui_col(UI_COL_TEXT), num);
    return hovered;
}

bool ui_tool_icon_button(const char *id, const char *icon, const char *fallback, const char *tooltip)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id) return false;
    const float side = ui_px(UI_CONTROL_H);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + side, pos.y + side));
    const ImGuiID iid = window->GetID(id);
    ImGui::ItemSize(bb.GetSize(), ut_baseline(bb.GetHeight()));
    if (!ImGui::ItemAdd(bb, iid)) return false;
    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, iid, &hovered, &held);
    ImDrawList *dl = window->DrawList;
    ImGui::RenderNavCursor(bb, iid);
    if (hovered || held) dl->AddRectFilled(bb.Min, bb.Max, ui_col(held ? UI_COL_PRESSED : UI_COL_RAISED), ui_px(UI_RADIUS_CONTROL));
    const ImU32 col = ui_col(hovered ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY);
    const float is = ui_px(UI_ICON_SIZE);
    if (!ui_draw_icon(dl, ImVec2(floorf(pos.x + (side - is) * 0.5f), floorf(pos.y + (side - is) * 0.5f)), is, icon, col) && fallback) {
        const ImVec2 ts = ImGui::CalcTextSize(fallback, NULL, false);
        dl->AddText(ImVec2(floorf(pos.x + (side - ts.x) * 0.5f), floorf(pos.y + (side - ts.y) * 0.5f)), col, fallback);
    }
    ut_tooltip(tooltip);
    return pressed;
}

void ui_tool_table_end(void)
{
    ImGui::EndTable();
    ImGui::PopStyleColor(UT_TABLE_COLORS);
    ImGui::PopStyleVar(UT_TABLE_VARS);
    ui_layout_pop();
    s_table_row_h = 0.0f;
}

/**
 * @brief Ohlásí pasivní buňku přes celou šířku a výšku buňky (položka bez ID, nebere myš).
 * @param[out] bb Obdélník buňky.
 * @return true = buňka je viditelná a má se kreslit.
 */
static bool ut_static_cell(ImRect *bb)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    const float h = (s_table_row_h > 0.0f) ? s_table_row_h : ui_px(UI_TOOL_ROW_H);
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = window->DC.CursorPos;
    *bb = ImRect(pos, ImVec2(pos.x + (w > 1.0f ? w : 1.0f), pos.y + h));
    ImGui::ItemSize(bb->GetSize(), ut_baseline(bb->GetHeight()));
    return ImGui::ItemAdd(*bb, 0);
}

void ui_tool_cell_static(const char *text, unsigned int col_token, bool mono, bool right)
{
    ImRect bb;
    if (!ut_static_cell(&bb) || !text || !*text) return;
    ImFont *font = mono ? ui_font_mono() : NULL;
    if (font) ImGui::PushFont(font, 0.0f);
    const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImGui::PushStyleColor(ImGuiCol_Text, ui_col(col_token));
    if (!right && ts.x > bb.GetWidth()) {
        const float ty = floorf(bb.Min.y + (bb.GetHeight() - ts.y) * 0.5f);
        ImGui::RenderTextEllipsis(dl, ImVec2(bb.Min.x, ty), ImVec2(bb.Max.x, ty + ts.y), bb.Max.x, text, NULL, &ts);
    } else {
        ImGui::RenderTextClipped(bb.Min, bb.Max, text, NULL, &ts, ImVec2(right ? 1.0f : 0.0f, 0.5f), &bb);
    }
    ImGui::PopStyleColor();
    if (font) ImGui::PopFont();
}

void ui_tool_cell_static_hex(unsigned int value, int digits, unsigned int col_token)
{
    ImRect bb;
    if (!ut_static_cell(&bb)) return;
    if (digits < 1) digits = 1;
    if (digits > 8) digits = 8;
    char num[16];
    snprintf(num, sizeof(num), "%0*X", digits, value);
    UiMonoFontScope mono;
    const float fs = ImGui::GetFontSize();
    const float y = floorf(bb.Min.y + (bb.GetHeight() - fs) * 0.5f);
    const float prefix_w = ImGui::CalcTextSize("0x", NULL, false).x;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(bb.Min, bb.Max, true);
    dl->AddText(ImVec2(bb.Min.x, y), ui_col(UI_COL_TEXT_SECONDARY), "0x");
    dl->AddText(ImVec2(bb.Min.x + prefix_w, y), ui_col(col_token), num);
    dl->PopClipRect();
}

void ui_tool_cell_bar(float fraction)
{
    ImRect bb;
    s_test_bar_track = ImRect(0.0f, 0.0f, 0.0f, 0.0f);
    s_test_bar_fill = ImRect(0.0f, 0.0f, 0.0f, 0.0f);
    if (!ut_static_cell(&bb)) return;
    /* NaN neprojde žádným porovnáním: ořízne se na 0 */
    if (!(fraction > 0.0f)) fraction = 0.0f;
    if (fraction > 1.0f) fraction = 1.0f;
    const float h = ui_px(UI_TOOL_BAR_H);
    const float y = floorf(bb.Min.y + (bb.GetHeight() - h) * 0.5f);
    const ImRect track(ImVec2(bb.Min.x, y), ImVec2(bb.Max.x, y + h));
    float fill_w = floorf(track.GetWidth() * fraction + 0.5f);
    if (fraction > 0.0f && fill_w < 1.0f) fill_w = 1.0f;
    const ImRect fill(track.Min, ImVec2(track.Min.x + fill_w, track.Max.y));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float r = h * 0.5f;
    dl->AddRectFilled(track.Min, track.Max, ui_col(UI_COL_RAISED), r);
    if (fill_w > 0.0f) dl->AddRectFilled(fill.Min, fill.Max, ui_col(UI_COL_ACCENT), r);
    s_test_bar_track = track;
    s_test_bar_fill = fill;
}

/* ================================================================
 * Pruh upozornění
 * ================================================================ */

bool ui_notice_bar(const char *id, const char *text, const char *action, const char *action_icon)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    ImGui::PushID(id ? id : "ui_notice");
    const float h = ui_px(UI_NOTICE_BAR_H);
    const float w = floorf(ImGui::GetContentRegionAvail().x);
    const ImVec2 pos(floorf(window->DC.CursorPos.x), floorf(window->DC.CursorPos.y));
    const ImRect bb(pos, ImVec2(pos.x + (w > 1.0f ? w : 1.0f), pos.y + h));
    ImDrawList *dl = window->DrawList;
    const ImU32 amber = ui_col(UI_COL_AMBER);
    /* podklad: jantarová s nízkou průhledností (zachová průhlednost stylu, kterou nese ui_col()) */
    const unsigned alpha = ((amber >> IM_COL32_A_SHIFT) & 0xFFu) * (unsigned)UI_NOTICE_BAR_TINT_ALPHA / 255u;
    const ImU32 tint = (amber & ~IM_COL32_A_MASK) | ((ImU32)alpha << IM_COL32_A_SHIFT);
    const float radius = ui_px(UI_RADIUS_CONTROL);
    dl->AddRectFilled(bb.Min, bb.Max, tint, radius);
    dl->AddRect(bb.Min, bb.Max, amber, radius, ui_border_px());

    const float pad = ui_px(UI_NOTICE_BAR_PAD_X);
    const float gap = ui_px(UI_ROW_GAP);
    const float is = ui_px(UI_ICON_SIZE);
    float x = bb.Min.x + pad;
    if (ui_draw_icon(dl, ImVec2(x, floorf(bb.Min.y + (h - is) * 0.5f)), is, ICON_LC_TRIANGLE_ALERT, amber)) x += is + gap;

    /* tlačítko vpravo; text končí před ním */
    const float bw = action ? ui_button_icon_fit_width(action, action_icon) : 0.0f;
    const float bx = floorf(bb.Max.x - pad - bw);
    const float text_max = action ? bx - gap : bb.Max.x - pad;
    bool truncated = false;
    if (text && *text) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
        const float ty = floorf(bb.Min.y + (h - ts.y) * 0.5f);
        truncated = ts.x > text_max - x;
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT));
        ImGui::RenderTextEllipsis(dl, ImVec2(x, ty), ImVec2(text_max, ty + ts.y), text_max, text, NULL, &ts);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }

    bool pressed = false;
    if (action) {
        ImGui::SetCursorScreenPos(ImVec2(bx, floorf(bb.Min.y + (h - ui_px(UI_CONTROL_H)) * 0.5f)));
        pressed = ui_button_icon(action, action_icon, UI_BUTTON_DEFAULT, bw);
        ui_test_mark("ui.notice_action");
    }
    /* celý pruh jako položka bez ID (bublina zkráceného textu); kurzor pod pruh */
    ImGui::SetCursorScreenPos(pos);
    ImGui::ItemSize(bb.GetSize(), 0.0f);
    if (ImGui::ItemAdd(bb, 0)) {
        ui_test_mark("ui.notice");
        if (truncated && !(action && ImGui::IsMouseHoveringRect(ImVec2(bx, bb.Min.y), bb.Max))) ut_tooltip(text);
    }
    ImGui::PopID();
    return pressed;
}

/* ================================================================
 * Prázdný stav
 * ================================================================ */

/**
 * @brief Nakreslí text zalomený na danou šířku tak, že je na středu každý řádek zvlášť.
 *
 * Řádky se lámou stejně jako v ImGui::CalcTextSize() se šířkou zalomení
 * (ImFont::CalcWordWrapPosition(), mezery na začátku zalomeného řádku se
 * vynechají, znak '\n' řádek ukončí), počet řádků tedy odpovídá výšce,
 * kterou pro text spočítá CalcTextSize().
 *
 * @param dl        Seznam kreslení.
 * @param cx        Vodorovný střed řádků.
 * @param y         Horní hrana prvního řádku.
 * @param text      Text (UTF-8, ukončený nulou).
 * @param wrap_w    Šířka zalomení v px (> 0).
 * @param col       Barva.
 * @pre Platné písmo je to, kterým se má kreslit.
 */
static void ut_draw_centered_wrapped(ImDrawList *dl, float cx, float y, const char *text, float wrap_w, ImU32 col)
{
    ImFont *font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    const char *s = text;
    const char *end = text + strlen(text);
    while (s < end) {
        const char *eol = font->CalcWordWrapPosition(fs, s, end, wrap_w);
        const char *nl = (const char *)memchr(s, '\n', (size_t)(end - s));
        bool hard_break = false;
        if (nl && nl < eol) {
            eol = nl;
            hard_break = true;
        } else if (eol <= s) {
            /* slovo širší než řádek: aspoň jeden znak, jinak by smyčka stála */
            unsigned int c = 0;
            eol = s + ImTextCharFromUtf8(&c, s, end);
        }
        const char *vis_end = eol;
        while (vis_end > s && (vis_end[-1] == ' ' || vis_end[-1] == '\t')) vis_end--;
        const float w = ImGui::CalcTextSize(s, vis_end, false).x;
        dl->AddText(font, fs, ImVec2(floorf(cx - w * 0.5f), y), col, s, vis_end);
        y += fs;
        s = eol;
        if (hard_break) s++;
        else
            while (s < end && (*s == ' ' || *s == '\t')) s++;
    }
}

bool ui_empty_state(const char *icon, const char *title, const char *hint, const char *action)
{
    return ui_empty_state_ex(icon, title, hint, action, ICON_LC_PLUS);
}

bool ui_empty_state_ex(const char *icon, const char *title, const char *hint, const char *action, const char *action_icon)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    const ImVec2 origin = window->DC.CursorPos;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImRect area(origin, ImVec2(origin.x + avail.x, origin.y + avail.y));
    const float gap = ui_px(UT_EMPTY_GAP);
    const bool has_icon = ut_icon_available(icon);
    /* Velikost písma ikony (strana x UI_ICON_FONT_SCALE) se drží lichá: rasterizér stb_truetype u ikony
     * bookmark při velikosti přesně 100 px (měřítko 2,625) končí assertem "sy1 > y_final-0.01f". Ostatní
     * ikon tohoto modulu a oken dávky prošlo ve všech velikostech 8 až 140 px. Proč zrovna
     * 100 px, nevím (hypotéza: kulaté měřítko 0,1 klade hrany přesně na řádky rastru). */
    float icon_side = ui_px(UI_EMPTY_ICON);
    if (((int)floorf(icon_side * UI_ICON_FONT_SCALE)) % 2 == 0) icon_side -= 1.0f;

    /* rozměry částí */
    ImVec2 title_size(0.0f, 0.0f), hint_size(0.0f, 0.0f);
    if (title && *title) {
        ImGui::PushFont(NULL, UI_EMPTY_TITLE_FONT);
        title_size = ImGui::CalcTextSize(title, NULL, false);
        ImGui::PopFont();
    }
    float hint_wrap = ui_px(UT_EMPTY_HINT_MAX_W);
    if (hint_wrap > avail.x) hint_wrap = avail.x;
    if (hint && *hint) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        hint_size = ImGui::CalcTextSize(hint, NULL, false, hint_wrap);
        ImGui::PopFont();
    }
    const float button_w = action ? ui_button_icon_fit_width(action, action_icon) : 0.0f;
    const float button_h = action ? ui_px(UI_CONTROL_H) : 0.0f;

    float block_h = 0.0f, block_w = 0.0f;
    if (has_icon) block_h += icon_side + gap;
    if (title_size.y > 0.0f) block_h += title_size.y + gap * 0.5f;
    if (hint_size.y > 0.0f) block_h += hint_size.y;
    if (action) block_h += ui_px(UT_EMPTY_ACTION_GAP) + button_h;
    block_w = ImMax(ImMax(has_icon ? icon_side : 0.0f, title_size.x), ImMax(hint_size.x, button_w));

    const float cx = floorf(area.Min.x + avail.x * 0.5f);
    float y = floorf(area.Min.y + (avail.y - block_h) * 0.5f);
    if (y < area.Min.y) y = area.Min.y;
    const float y0 = y;
    ImDrawList *dl = window->DrawList;

    if (has_icon) {
        ui_draw_icon(dl, ImVec2(floorf(cx - icon_side * 0.5f), y), icon_side, icon, ui_col(UI_COL_TEXT_SECONDARY));
        y += icon_side + gap;
    }
    if (title_size.y > 0.0f) {
        ImGui::PushFont(NULL, UI_EMPTY_TITLE_FONT);
        dl->AddText(ImVec2(floorf(cx - title_size.x * 0.5f), y), ui_col(UI_COL_TEXT), title);
        ImGui::PopFont();
        y += title_size.y + gap * 0.5f;
    }
    if (hint_size.y > 0.0f) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        ut_draw_centered_wrapped(dl, cx, y, hint, hint_wrap, ui_col(UI_COL_TEXT_SECONDARY));
        ImGui::PopFont();
        y += hint_size.y;
    }
    bool pressed = false;
    if (action) {
        y += ui_px(UT_EMPTY_ACTION_GAP);
        ImGui::SetCursorScreenPos(ImVec2(floorf(cx - button_w * 0.5f), y));
        pressed = ui_button_icon(action, action_icon, UI_BUTTON_DEFAULT, button_w);
        y += button_h;
    } else {
        ImGui::SetCursorScreenPos(ImVec2(floorf(cx - block_w * 0.5f), y0));
        ImGui::Dummy(ImVec2(block_w, block_h));
    }
    s_test_empty_block = ImVec4(floorf(cx - block_w * 0.5f), y0, floorf(cx - block_w * 0.5f) + block_w, y0 + block_h);
    s_test_empty_area = ImVec4(area.Min.x, area.Min.y, area.Max.x, area.Max.y);
    s_test_empty_title = title;
    return pressed;
}

/* ================================================================
 * Stavový řádek
 * ================================================================ */

/** @brief Plocha pravého textu naposledy kresleného stavového řádku (nulová = bez pravého textu). */
static ImRect s_statusline_right;
/** @brief Okno naposledy kresleného stavového řádku. */
static ImGuiWindow *s_statusline_window = NULL;
/** @brief Vlastní bublina levé části příštího stavového řádku (ui_statusline_set_next_left_tooltip()); NULL = výchozí. */
static const char *s_statusline_next_left_tip = NULL;

void ui_statusline_set_next_left_tooltip(const char *text)
{
    s_statusline_next_left_tip = (text && *text) ? text : NULL;
}

bool ui_statusline_right_hovered(void)
{
    if (s_statusline_right.GetWidth() <= 0.0f || s_statusline_window == NULL) return false;
    if (s_statusline_window != ImGui::GetCurrentWindow()) return false;
    if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_None)) return false;
    return ImGui::IsMouseHoveringRect(s_statusline_right.Min, s_statusline_right.Max, false);
}

void ui_statusline_right_tooltip(const char *text)
{
    if (ui_statusline_right_hovered()) ui_tooltip_show(text);
}

ImVec4 ui_statusline_right_rect(void)
{
    return ImVec4(s_statusline_right.Min.x, s_statusline_right.Min.y, s_statusline_right.Max.x, s_statusline_right.Max.y);
}

float ui_statusline_height(void)
{
    return ui_px(UI_STATUSLINE_H) + ui_px(UI_ROW_GAP * 0.5f);
}

void ui_statusline(const char *left, bool left_is_error, const char *right)
{
    ui_statusline_tone(left, left_is_error ? UI_STATUS_ERROR : UI_STATUS_IDLE, right);
}

static int ut_statusline(bool has_led, en_UI_STATUS led, const char *left, en_UI_STATUS tone, const char *right,
                         const st_UI_STATUSLINE_TOGGLE *toggles, int count);

void ui_statusline_tone(const char *left, en_UI_STATUS tone, const char *right)
{
    (void)ut_statusline(false, UI_STATUS_IDLE, left, tone, right, NULL, 0);
}

void ui_statusline_led(en_UI_STATUS led, const char *left, en_UI_STATUS tone, const char *right)
{
    (void)ut_statusline(true, led, left, tone, right, NULL, 0);
}

int ui_statusline_led_toggles(en_UI_STATUS led, const char *left, en_UI_STATUS tone, const st_UI_STATUSLINE_TOGGLE *toggles, int count)
{
    return ut_statusline(true, led, left, tone, NULL, toggles, count);
}

static ImGuiButtonFlags ut_button_flags(void);

/**
 * @brief Jeden přepínač stavového řádku (ui_statusline_led_toggles()) na zadané pozici.
 * @param t    Přepínač; @c t->id a @c t->state nejsou NULL.
 * @param p    Levý horní roh čtverce.
 * @param side Strana čtverce v px.
 * @return true = stisknut (stav @c t->state je už obrácený).
 * @pre Uvnitř okna; platí základní velikost písma (bublina ji přebírá).
 * @post Poslední položkou ImGui je přepínač (bublina a značka ui_test_mark() patří jemu).
 */
static bool ut_statusline_toggle(const st_UI_STATUSLINE_TOGGLE *t, ImVec2 p, float side)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImGui::SetCursorScreenPos(p);
    const ImRect bb(p, ImVec2(p.x + side, p.y + side));
    const ImGuiID iid = window->GetID(t->id);
    ImGui::ItemSize(bb.GetSize());
    bool pressed = false;
    if (ImGui::ItemAdd(bb, iid)) {
        bool hovered = false, held = false;
        pressed = ImGui::ButtonBehavior(bb, iid, &hovered, &held, ut_button_flags());
        const bool on = *t->state;
        ImDrawList *dl = window->DrawList;
        const float rounding = ui_px(UI_STATUSLINE_TOGGLE_RADIUS);
        /* vypnutý bez plochy: stavový řádek zůstává klidný, plocha jen pod myší */
        ImU32 fill = 0;
        if (held) fill = UI_COL_PRESSED;
        else if (on) fill = hovered ? UI_COL_BORDER : UI_COL_SELECTED;
        else if (hovered) fill = UI_COL_RAISED;
        ImGui::RenderNavCursor(bb, iid);
        if (fill) dl->AddRectFilled(bb.Min, bb.Max, ui_col(fill), rounding);
        if (on) {
            /* akcentní linka u spodní hrany uvnitř zaoblení, jako ui_toolbar_icon_toggle() */
            const float lw = ui_px(UI_ACCENT_LINE_W);
            dl->AddRectFilled(ImVec2(bb.Min.x + rounding, bb.Max.y - lw), ImVec2(bb.Max.x - rounding, bb.Max.y), ui_col(UI_COL_ACCENT));
        }
        const ImU32 col = ui_col((on || hovered) ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY);
        if (ut_icon_available(t->icon)) {
            const float is = ui_px(UI_STATUSLINE_TOGGLE_ICON);
            ui_draw_icon(dl, ImVec2(floorf(p.x + (side - is) * 0.5f), floorf(p.y + (side - is) * 0.5f)), is, t->icon, col);
        } else if (t->fallback && *t->fallback) {
            /* náhradní text malým písmem stavového řádku, oříznutý na čtverec */
            ImGui::PushFont(NULL, UI_FONT_SMALL);
            const ImVec2 ts = ImGui::CalcTextSize(t->fallback, NULL, true);
            dl->PushClipRect(bb.Min, bb.Max, true);
            dl->AddText(ImVec2(floorf(p.x + (side - ts.x) * 0.5f), floorf(p.y + (side - ts.y) * 0.5f)), col, t->fallback,
                        ImGui::FindRenderedTextEnd(t->fallback));
            dl->PopClipRect();
            ImGui::PopFont();
        }
    }
    if (t->tooltip && *t->tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ui_tooltip_show(t->tooltip);
    if (t->test_mark) ui_test_mark(t->test_mark);
    if (pressed) *t->state = !*t->state;
    return pressed;
}

/**
 * @brief Společné tělo stavových řádků (ui_statusline_tone(), ui_statusline_led()).
 * @param has_led true = před levým textem kontrolka stavu @p led.
 * @param led     Stav kontrolky (jen s @p has_led).
 * @param left    Text vlevo; NULL nebo prázdný = nic.
 * @param tone    Barva levého textu.
 * @param right   Text vpravo; NULL nebo prázdný = nic. S přepínači se nekreslí (přepínače mají přednost).
 * @param toggles Přepínače vpravo (ui_statusline_led_toggles()); NULL = žádné.
 * @param count   Počet prvků @p toggles.
 * @return Index stisknutého přepínače, jinak -1.
 */
static int ut_statusline(bool has_led, en_UI_STATUS led, const char *left, en_UI_STATUS tone, const char *right,
                         const st_UI_STATUSLINE_TOGGLE *toggles, int count)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    /* vlastní bublina platí jen pro tento řádek */
    const char *own_tip = s_statusline_next_left_tip;
    s_statusline_next_left_tip = NULL;
    s_test_statusline_color = 0;
    s_test_status_led = ImRect(0.0f, 0.0f, 0.0f, 0.0f);
    s_test_status_left_x = 0.0f;
    g_strlcpy(s_test_status_left_text, left ? left : "", sizeof(s_test_status_left_text));
    if (window->SkipItems) return -1;
    if (!toggles || count < 0) count = 0;
    if (count > 0) right = NULL;
    ImU32 left_token = UI_COL_TEXT_SECONDARY;
    switch (tone) {
        case UI_STATUS_OK: left_token = UI_COL_GREEN_TEXT; break;
        case UI_STATUS_WARN: left_token = UI_COL_AMBER; break;
        case UI_STATUS_ERROR:
        case UI_STATUS_REC: left_token = UI_COL_RED_TEXT; break;
        case UI_STATUS_IDLE:
        default: break;
    }
    const float h = ui_px(UI_STATUSLINE_H);
    const float avail = floorf(ImGui::GetContentRegionAvail().x);
    /* řádek leží u spodního okraje obsahu, ať nad ním zbylo místa kolik chce */
    const float bottom = window->DC.CursorPos.y + ImGui::GetContentRegionAvail().y;
    ImVec2 pos(window->DC.CursorPos.x, floorf(bottom - h));
    if (pos.y < window->DC.CursorPos.y) pos.y = window->DC.CursorPos.y;
    ImDrawList *dl = window->DrawList;
    dl->AddRectFilled(pos, ImVec2(pos.x + avail, pos.y + ui_border_px()), ui_col(UI_COL_BORDER));

    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float fs = ImGui::GetFontSize();
    const float ty = floorf(pos.y + ui_border_px() + (h - ui_border_px() - fs) * 0.5f);
    float right_w = 0.0f;
    s_statusline_right = ImRect(0.0f, 0.0f, 0.0f, 0.0f);
    s_statusline_window = window;
    if (right && *right) {
        right_w = ceilf(ImGui::CalcTextSize(right, NULL, false).x);
        dl->AddText(ImVec2(pos.x + avail - right_w, ty), ui_col(UI_COL_TEXT_SECONDARY), right);
        /* plocha pro bublinu: celá výška řádku pod linkou */
        s_statusline_right = ImRect(ImVec2(pos.x + avail - right_w, pos.y + ui_border_px()), ImVec2(pos.x + avail, pos.y + h));
    }
    /* přepínače vpravo: čtverce, před nimi svislá linka s mezerou UI_ROW_GAP z obou stran */
    const float tside = ui_px(UI_STATUSLINE_TOGGLE);
    const float tgap = ui_px(UI_STATUSLINE_TOGGLE_GAP);
    const float toggles_w = count > 0 ? (float)count * tside + (float)(count - 1) * tgap : 0.0f;
    const float toggles_x = pos.x + avail - toggles_w;
    const float sep_x = floorf(toggles_x - ui_px(UI_ROW_GAP) - ui_border_px());
    if (count > 0) {
        const float inset = floorf((h - ui_border_px()) * 0.25f);
        dl->AddRectFilled(ImVec2(sep_x, pos.y + ui_border_px() + inset), ImVec2(sep_x + ui_border_px(), pos.y + h - inset),
                          ui_col(UI_COL_BORDER));
    }
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y));
    bool truncated = false;
    float left_max = avail - (right_w > 0.0f ? right_w + ui_px(UI_STATUSLINE_GAP) : 0.0f);
    if (count > 0) left_max = sep_x - ui_px(UI_ROW_GAP) - pos.x;
    float left_x = pos.x;
    if (has_led) {
        /* kontrolka svisle uprostřed řádku pod linkou, text za ní */
        const float d = ui_px(UI_LED_SIZE);
        const ImVec2 lp(pos.x, floorf(pos.y + ui_border_px() + (h - ui_border_px() - d) * 0.5f));
        ui_led_draw(dl, lp, d, led);
        s_test_status_led = ImRect(lp, ImVec2(lp.x + d, lp.y + d));
        left_x = pos.x + d + ui_px(UI_STATUSLINE_LED_GAP);
        left_max -= d + ui_px(UI_STATUSLINE_LED_GAP);
    }
    s_test_status_left_x = left_x;
    if (left_max < 0.0f) left_max = 0.0f;
    if (left && *left) {
        const ImVec2 ts = ImGui::CalcTextSize(left, NULL, false);
        truncated = ts.x > left_max;
        const ImRect tb(ImVec2(left_x, ty), ImVec2(left_x + left_max, ty + fs));
        s_test_statusline_color = ui_col(left_token);
        ImGui::PushStyleColor(ImGuiCol_Text, s_test_statusline_color);
        ImGui::RenderTextEllipsis(dl, tb.Min, tb.Max, tb.Max.x, left, NULL, &ts);
        ImGui::PopStyleColor();
    }
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(left_max > 1.0f ? left_max : 1.0f, h));
    if (own_tip) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ui_tooltip_show(own_tip);
    } else if (truncated) {
        ut_tooltip(left);
    }
    int pressed = -1;
    if (count > 0) {
        /* jako prvky nástrojové lišty: nejsou výchozím fokusem navigace okna */
        ImGui::PushItemFlag(ImGuiItemFlags_NoNavDefaultFocus, true);
        const float ty0 = floorf(pos.y + ui_border_px() + (h - ui_border_px() - tside) * 0.5f);
        for (int i = 0; i < count; i++) {
            const st_UI_STATUSLINE_TOGGLE *t = &toggles[i];
            if (!t->id || !t->state) continue;
            ImGui::PushID(i);
            if (ut_statusline_toggle(t, ImVec2(toggles_x + (float)i * (tside + tgap), ty0), tside) && pressed < 0) pressed = i;
            ImGui::PopID();
        }
        ImGui::PopItemFlag();
    }
    return pressed;
}

/** @brief Plochy částí naposledy kresleného ui_statusline_state() (kontrolka, stav, zpráva). */
static ImRect s_statusline_state_led, s_statusline_state_text, s_statusline_state_msg;

/**
 * @brief Vodorovné rozvržení ui_statusline_state(): začátek textu stavu, linky a zprávy a šířka pro zprávu.
 *
 * @param x0        Levý okraj řádku.
 * @param avail     Šířka řádku.
 * @param state     Text stavu; NULL nebo prázdný = bez textu.
 * @param right     Text vpravo; NULL nebo prázdný = nic.
 * @param[out] state_x  Začátek textu stavu.
 * @param[out] sep_x    Poloha svislé linky za stavem.
 * @param[out] msg_x    Začátek zprávy.
 * @param[out] right_w  Šířka pravého textu.
 * @return Šířka pro zprávu v px (>= 0).
 * @pre Platné písmo je UI_FONT_SMALL (texty se měří jím).
 */
static float ut_statusline_state_layout(float x0, float avail, const char *state, const char *right, float *state_x, float *sep_x,
                                        float *msg_x, float *right_w)
{
    const float d = ui_px(UI_LED_SIZE);
    const float gap = ui_px(UI_ROW_GAP);
    const float rw = (right && *right) ? ceilf(ImGui::CalcTextSize(right, NULL, false).x) : 0.0f;
    const float sx = x0 + d + ui_px(UI_STATUSLINE_LED_GAP);
    const float sw = (state && *state) ? ceilf(ImGui::CalcTextSize(state, NULL, false).x) : 0.0f;
    const float lx = floorf(sx + sw + gap);
    const float mx = lx + ui_border_px() + gap;
    float mw = x0 + avail - (rw > 0.0f ? rw + ui_px(UI_STATUSLINE_GAP) : 0.0f) - mx;
    if (mw < 0.0f) mw = 0.0f;
    if (state_x) *state_x = sx;
    if (sep_x) *sep_x = lx;
    if (msg_x) *msg_x = mx;
    if (right_w) *right_w = rw;
    return floorf(mw);
}

float ui_statusline_state_message_width(const char *state, const char *right)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float w = ut_statusline_state_layout(window->DC.CursorPos.x, floorf(ImGui::GetContentRegionAvail().x), state, right, NULL, NULL, NULL, NULL);
    ImGui::PopFont();
    return w;
}

void ui_statusline_state_rects(ImVec4 *led, ImVec4 *state, ImVec4 *message)
{
    if (led) *led = ImVec4(s_statusline_state_led.Min.x, s_statusline_state_led.Min.y, s_statusline_state_led.Max.x, s_statusline_state_led.Max.y);
    if (state) *state = ImVec4(s_statusline_state_text.Min.x, s_statusline_state_text.Min.y, s_statusline_state_text.Max.x, s_statusline_state_text.Max.y);
    if (message) *message = ImVec4(s_statusline_state_msg.Min.x, s_statusline_state_msg.Min.y, s_statusline_state_msg.Max.x, s_statusline_state_msg.Max.y);
}

void ui_statusline_state(en_UI_STATUS led, const char *state, const char *message, const char *message_full, en_UI_STATUS tone,
                         const char *right)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    s_statusline_next_left_tip = NULL;
    s_test_statusline_color = 0;
    s_test_status_led = ImRect(0.0f, 0.0f, 0.0f, 0.0f);
    s_test_status_left_x = 0.0f;
    g_strlcpy(s_test_status_left_text, message ? message : "", sizeof(s_test_status_left_text));
    s_statusline_state_led = s_statusline_state_text = s_statusline_state_msg = ImRect(0.0f, 0.0f, 0.0f, 0.0f);
    s_statusline_right = ImRect(0.0f, 0.0f, 0.0f, 0.0f);
    s_statusline_window = window;
    if (window->SkipItems) return;
    ImU32 msg_token = UI_COL_TEXT_SECONDARY;
    switch (tone) {
        case UI_STATUS_OK: msg_token = UI_COL_GREEN_TEXT; break;
        case UI_STATUS_WARN: msg_token = UI_COL_AMBER; break;
        case UI_STATUS_ERROR:
        case UI_STATUS_REC: msg_token = UI_COL_RED_TEXT; break;
        case UI_STATUS_IDLE:
        default: break;
    }
    const float h = ui_px(UI_STATUSLINE_H);
    const float bw = ui_border_px();
    const float avail = floorf(ImGui::GetContentRegionAvail().x);
    /* řádek leží u spodního okraje obsahu jako ui_statusline() */
    const float bottom = window->DC.CursorPos.y + ImGui::GetContentRegionAvail().y;
    ImVec2 pos(window->DC.CursorPos.x, floorf(bottom - h));
    if (pos.y < window->DC.CursorPos.y) pos.y = window->DC.CursorPos.y;
    ImDrawList *dl = window->DrawList;
    dl->AddRectFilled(pos, ImVec2(pos.x + avail, pos.y + bw), ui_col(UI_COL_BORDER));

    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float fs = ImGui::GetFontSize();
    const float ty = floorf(pos.y + bw + (h - bw - fs) * 0.5f);
    float state_x = 0.0f, sep_x = 0.0f, msg_x = 0.0f, right_w = 0.0f;
    const float msg_w = ut_statusline_state_layout(pos.x, avail, state, right, &state_x, &sep_x, &msg_x, &right_w);
    if (right_w > 0.0f) {
        dl->AddText(ImVec2(pos.x + avail - right_w, ty), ui_col(UI_COL_TEXT_SECONDARY), right);
        s_statusline_right = ImRect(ImVec2(pos.x + avail - right_w, pos.y + bw), ImVec2(pos.x + avail, pos.y + h));
    }
    /* kontrolka a stav: nezkracují se (okno má šířku, při které se vejdou) */
    const float d = ui_px(UI_LED_SIZE);
    const ImVec2 lp(pos.x, floorf(pos.y + bw + (h - bw - d) * 0.5f));
    ui_led_draw(dl, lp, d, led);
    s_statusline_state_led = ImRect(lp, ImVec2(lp.x + d, lp.y + d));
    s_test_status_led = s_statusline_state_led;
    s_test_status_left_x = state_x;
    if (state && *state) {
        const ImVec2 ss = ImGui::CalcTextSize(state, NULL, false);
        dl->AddText(ImVec2(state_x, ty), ui_col(UI_COL_TEXT), state);
        s_statusline_state_text = ImRect(ImVec2(state_x, ty), ImVec2(state_x + ceilf(ss.x), ty + fs));
    }
    bool truncated = false;
    const bool has_msg = message && *message && msg_w >= 1.0f;
    if (has_msg) {
        /* svislá linka mezi stavem a zprávou jen se zprávou */
        const float inset = floorf((h - bw) * 0.25f);
        dl->AddRectFilled(ImVec2(sep_x, pos.y + bw + inset), ImVec2(sep_x + bw, pos.y + h - inset), ui_col(UI_COL_BORDER));
        const ImVec2 ts = ImGui::CalcTextSize(message, NULL, false);
        truncated = ts.x > msg_w + 0.5f;
        const ImRect tb(ImVec2(msg_x, ty), ImVec2(msg_x + msg_w, ty + fs));
        s_test_statusline_color = ui_col(msg_token);
        ImGui::PushStyleColor(ImGuiCol_Text, s_test_statusline_color);
        ImGui::RenderTextEllipsis(dl, tb.Min, tb.Max, tb.Max.x, message, NULL, &ts);
        ImGui::PopStyleColor();
        s_statusline_state_msg = ImRect(tb.Min, ImVec2(msg_x + ImMin(ceilf(ts.x), msg_w), ty + fs));
    }
    ImGui::PopFont();
    /* položka toku přes stav (bez bubliny) a položka zprávy (bublina s celou zprávou) */
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(ImMax(msg_x - pos.x, 1.0f), h));
    if (has_msg) {
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::Dummy(ImVec2(ImMax(s_statusline_state_msg.GetWidth(), 1.0f), h));
        const bool differs = message_full && *message_full && strcmp(message_full, message) != 0;
        if (differs) ut_tooltip(message_full);
        else if (truncated) ut_tooltip(message);
    }
}

/* ================================================================
 * Seznam skupin
 * ================================================================ */

int ui_group_list(const char *id, const char *caption, const char *const *names, const size_t *counts, int count, int selected,
                  float width_logical)
{
    ImGuiWindow *parent = ImGui::GetCurrentWindow();
    if (parent->SkipItems || !id) return -1;
    /* značky řádků pro testy oken (jména musí být řetězcové konstanty, ui_test_mark() si je nekopíruje) */
    static const char *const k_row_marks[] = {"ui.group0", "ui.group1", "ui.group2", "ui.group3", "ui.group4", "ui.group5"};
    int clicked = -1;
    if (ui_group_panel_begin(id, width_logical)) {
        ui_group_panel_caption(caption);
        for (int i = 0; i < count; i++) {
            char row_id[32];
            snprintf(row_id, sizeof(row_id), "##group%d", i);
            if (ui_group_panel_row(row_id, names ? names[i] : NULL, counts ? counts[i] : (size_t)0, i == selected, 0, NULL, NULL)) clicked = i;
            if (i < (int)(sizeof(k_row_marks) / sizeof(k_row_marks[0]))) ui_test_mark(k_row_marks[i]);
        }
    }
    ui_group_panel_end();
    return clicked;
}

/** @brief Šířka otevřeného levého panelu v pixelech (včetně dělicí linky); 0 = žádný panel není otevřený. */
static float s_group_panel_w = 0.0f;
/** @brief Kreslí se otevřený levý panel (ui_group_panel_begin() vrátila true)? */
static bool s_group_panel_open = false;

bool ui_group_panel_begin(const char *id, float width_logical)
{
    const float w = floorf(ui_px(width_logical));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    s_group_panel_open = ImGui::BeginChild(id ? id : "##ui_group_panel", ImVec2(w, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_None);
    s_group_panel_w = w;
    return s_group_panel_open;
}

void ui_group_panel_caption(const char *caption)
{
    if (!s_group_panel_open || !caption || !*caption) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    const float row_h = ui_px(UI_GROUP_ROW_H);
    char upper[UT_HEADER_MAX];
    ui_text_upper(upper, sizeof(upper), caption);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const ImVec2 p = window->DC.CursorPos;
    window->DrawList->AddText(ImVec2(p.x + ui_px(UI_GROUP_PAD_X), floorf(p.y + (row_h - ImGui::GetFontSize()) * 0.5f)),
                              ui_col(UI_COL_TEXT_SECONDARY), upper);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x - ui_border_px(), row_h));
}

bool ui_group_panel_row(const char *id, const char *name, size_t count, bool selected, int indent, bool *checked, bool *check_changed)
{
    if (check_changed) *check_changed = false;
    if (!s_group_panel_open || !id) return false;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImDrawList *dl = window->DrawList;
    const float pad = ui_px(UI_GROUP_PAD_X);
    const float row_h = ui_px(UI_GROUP_ROW_H);
    /* šířka obsahu panelu (bez svislého posuvníku) mínus dělicí linka */
    const float inner_w = ImGui::GetContentRegionAvail().x - ui_border_px();
    const ImVec2 p = window->DC.CursorPos;
    const ImRect bb(p, ImVec2(p.x + inner_w, p.y + row_h));
    const ImGuiID iid = window->GetID(id);
    bool picked = false;
    ImGui::ItemSize(bb.GetSize(), 0.0f);
    if (!ImGui::ItemAdd(bb, iid)) return false;

    float x = bb.Min.x + pad + ui_px(UI_GROUP_INDENT) * (float)((indent > 0) ? indent : 0);
    const float box = ui_px(UI_LIST_ROW_CHECK);
    const ImRect box_bb(ImVec2(x, floorf(bb.Min.y + (row_h - box) * 0.5f)), ImVec2(x + box, floorf(bb.Min.y + (row_h - box) * 0.5f) + box));
    bool hovered = false, held = false;
    if (ImGui::ButtonBehavior(bb, iid, &hovered, &held)) {
        /* stisk na zaškrtávátku (s okrajem pro myš) přepíná, jinde vybírá; klávesnice vybírá */
        const ImVec2 m = ImGui::GetIO().MousePos;
        const bool by_mouse = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
        const float slack = ui_px(4.0f);
        if (checked && by_mouse && m.x >= box_bb.Min.x - slack && m.x <= box_bb.Max.x + slack) {
            *checked = !*checked;
            if (check_changed) *check_changed = true;
        } else {
            picked = true;
        }
    }
    if (selected) {
        dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_SELECTED));
        dl->AddRectFilled(bb.Min, ImVec2(bb.Min.x + ui_px(UI_ACCENT_LINE_W), bb.Max.y), ui_col(UI_COL_ACCENT));
    } else if (hovered) {
        dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_RAISED));
    }
    ImGui::RenderNavCursor(bb, iid);

    if (checked) {
        const float rounding = ui_px(UI_CHECKBOX_RADIUS);
        if (*checked) {
            dl->AddRectFilled(box_bb.Min, box_bb.Max, ui_col(UI_COL_ACCENT), rounding);
            const float icon = floorf(box * 0.8f);
            const float off = floorf((box - icon) * 0.5f);
            if (!ui_draw_icon(dl, ImVec2(box_bb.Min.x + off, box_bb.Min.y + off), icon, ICON_LC_CHECK, ui_col(UI_COL_ON_ACCENT))) {
                const float mk = floorf(box * 0.2f);
                ImGui::RenderCheckMark(dl, ImVec2(box_bb.Min.x + mk, box_bb.Min.y + mk), ui_col(UI_COL_ON_ACCENT), box - 2.0f * mk);
            }
        } else {
            dl->AddRectFilled(box_bb.Min, box_bb.Max, ui_col(UI_COL_RAISED), rounding);
            dl->AddRect(box_bb.Min, box_bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, ui_border_px());
        }
        x = box_bb.Max.x + ui_px(UI_ROW_GAP);
    }

    /* počet vpravo */
    char num[32];
    snprintf(num, sizeof(num), "%zu", count);
    ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
    const ImVec2 ns = ImGui::CalcTextSize(num, NULL, false);
    const float nx = floorf(bb.Max.x - pad - ns.x);
    dl->AddText(ImVec2(nx, floorf(bb.Min.y + (row_h - ns.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), num);
    ImGui::PopFont();
    /* jméno vlevo, oříznuté před počtem */
    const char *text = name ? name : "";
    const bool dim = !selected && count == 0;
    ImGui::PushFont(NULL, UI_GROUP_NAME_FONT);
    const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
    const ImRect tb(ImVec2(x, bb.Min.y), ImVec2(nx - ui_px(UI_ROW_GAP), bb.Max.y));
    if (tb.Max.x > tb.Min.x) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(dim ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT));
        ImGui::RenderTextClipped(tb.Min, tb.Max, text, NULL, &ts, ImVec2(0.0f, 0.5f), &tb);
        ImGui::PopStyleColor();
    }
    ImGui::PopFont();
    return picked;
}

void ui_group_panel_end(void)
{
    if (s_group_panel_open) {
        /* dělicí linka u pravé hrany panelu přes celou jeho výšku */
        ImGuiWindow *window = ImGui::GetCurrentWindow();
        const ImVec2 wp = window->Pos;
        const float w = s_group_panel_w;
        ImGui::PushClipRect(wp, ImVec2(wp.x + w, wp.y + window->Size.y), false);
        window->DrawList->AddRectFilled(ImVec2(wp.x + w - ui_border_px(), wp.y), ImVec2(wp.x + w, wp.y + window->Size.y), ui_col(UI_COL_BORDER));
        ImGui::PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    s_group_panel_open = false;
    s_group_panel_w = 0.0f;
}

/* ================================================================
 * Modály
 * ================================================================ */

/**
 * @brief Společné tělo modálů s tlačítky (ui_choice_modal(), ui_message_modal()).
 *
 * @param id          Stabilní ID modálu bez "###".
 * @param open        Řídí viditelnost; nesmí být NULL.
 * @param title       Přeložený titulek.
 * @param text        Přeložený text.
 * @param labels      Popisky tlačítek voleb (tvar z _L()), 1 až UI_CHOICE_MAX; poslední je hlavní (Enter).
 * @param count       Počet voleb.
 * @param destructive true = poslední volba je nevratná (červené tlačítko).
 * @param with_cancel true = vlevo tlačítko Cancel a Esc ruší (-2); false = bez Cancel a Esc volí poslední volbu.
 * @return Index zvolené volby, -2 = zrušeno, -1 = čeká.
 */
static int ut_choice_modal(const char *id, bool *open, const char *title, const char *text, const char *const *labels, int count,
                           bool destructive, bool with_cancel);

/**
 * @brief Nakreslí text zalomený jen na mezerách a na '\n' (ne za interpunkcí jako ImGui).
 *
 * ImGui zalamuje i za interpunkcí před písmenem (imgui_draw.cpp,
 * ImFontCalcWordWrapPositionEx(): ".X"), takže jméno souboru
 * "d12-missing.mzf" skončilo na dvou řádcích ("d12-missing." / "mzf",
 * zkouška loadmzf 13, S9 Z3). Tady se řádek láme jen mezi slovy oddělenými
 * mezerou; slovo, které se samo na řádek nevejde, zalomí ImGui po svém
 * (jinak by přečnívalo). Mezery na konci a na začátku zalomeného řádku se
 * nekreslí; prázdný řádek ('\n\n') zůstane.
 *
 * Řádky mají běžné řádkování textu (výška řádku písma, jako víceřádkový
 * TextUnformatted()): každý řádek je samostatná položka ImGui, proto se
 * mezi nimi svislá mezera položek (ItemSpacing.y) potlačí a platí jen za
 * posledním řádkem. Dřív ji měl každý řádek a modál se třemi řádky byl
 * o dvě mezery vyšší (zkoušky po S10, potvrzovací modály o 14 px).
 *
 * @param text   Text (UTF-8, zakončený nulou); NULL = nic.
 * @param wrap_w Šířka řádku v px (> 0).
 * @pre Uvnitř okna ImGui; aktuální písmo je písmo textu.
 * @post Kurzor je pod posledním řádkem textu a mezerou položek za ním.
 */
static void ut_text_wrapped_at_spaces(const char *text, float wrap_w)
{
    if (!text) return;
    const char *end = text + strlen(text);
    const char *s = text;
    /* mezi řádky bez mezery položek; poslední řádek se kreslí už s mezerou stylu */
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    bool spacing_pushed = true;
    for (;;) {
        const char *para_end = (const char *)memchr(s, '\n', (size_t)(end - s));
        if (!para_end) para_end = end;
        const char *line = s;
        for (;;) {
            /* nejdelší začátek řádku, který končí před mezerou a vejde se */
            const char *cut = NULL;
            const char *p = line;
            while (p < para_end) {
                const char *we = p;
                while (we < para_end && *we != ' ') we++;
                if (ImGui::CalcTextSize(line, we).x > wrap_w) break;
                cut = we;
                p = we;
                while (p < para_end && *p == ' ') p++;
            }
            /* první slovo širší než řádek zalomí ImGui (jinak by přečnívalo) */
            const bool too_long = (cut == NULL);
            if (too_long) {
                cut = line;
                while (cut < para_end && *cut != ' ') cut++;
            }
            const char *next = cut;
            while (next < para_end && *next == ' ') next++;
            /* poslední řádek celého textu: mezera položek za ním jako za každým textem */
            if (next >= para_end && para_end >= end && spacing_pushed) {
                ImGui::PopStyleVar();
                spacing_pushed = false;
            }
            if (too_long) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap_w);
                ImGui::TextUnformatted(line, cut);
                ImGui::PopTextWrapPos();
            } else {
                ImGui::TextUnformatted(line, cut);
            }
            line = next;
            if (line >= para_end) break;
        }
        if (para_end >= end) break;
        s = para_end + 1;
    }
    if (spacing_pushed) ImGui::PopStyleVar();
}

int ui_choice_modal(const char *id, bool *open, const char *title, const char *text, const char *const *labels, int count,
                    bool destructive)
{
    return ut_choice_modal(id, open, title, text, labels, count, destructive, true);
}

int ui_message_modal(const char *id, bool *open, const char *title, const char *text)
{
    const char *labels[1] = {_L("OK##ui_modal_ok")};
    return (ut_choice_modal(id, open, title, text, labels, 1, false, false) == 0) ? 1 : -1;
}

static int ut_choice_modal(const char *id, bool *open, const char *title, const char *text, const char *const *labels, int count,
                           bool destructive, bool with_cancel)
{
    if (!id || !open || !labels || count < 1) return -1;
    if (count > UI_CHOICE_MAX) count = UI_CHOICE_MAX;
    char name[UT_MODAL_NAME_MAX];
    const char *t = title ? title : "";
    const char *t_end = ImGui::FindRenderedTextEnd(t);
    snprintf(name, sizeof(name), "%.*s###%s", (int)(t_end - t), t, id);
    if (!*open) return -1;
    if (!ImGui::IsPopupOpen(name)) ImGui::OpenPopup(name);

    int result = -1;
    /* nad oknem, které se ptá, ne nad hlavním oknem emulátoru (text se zalamuje na pevnou šířku, velikost se nemění) */
    ui_modal_center_next(NULL);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ui_layout_push();
        /* text určuje šířku modálu: nejméně šířka pro tlačítka, nejvýš UI_CONFIRM_WRAP;
         * zalamuje se jen na mezerách (jméno souboru se nerozdělí za tečkou, S9 Z3) */
        const float wrap = ui_px(UI_CONFIRM_WRAP);
        ut_text_wrapped_at_spaces(text ? text : "", wrap);
        float need = 0.0f;
        const char *all[UI_CHOICE_MAX + 1];
        const char *cancel = _L("Cancel##ui_modal_cancel");
        /* tlačítka zleva: Cancel (jen s with_cancel), pak volby */
        const int first = with_cancel ? 1 : 0;
        if (with_cancel) all[0] = cancel;
        for (int i = 0; i < count; i++) all[i + first] = labels[i];
        const int buttons = count + first;
        for (int i = 0; i < buttons; i++) {
            float bw = ceilf(ImGui::CalcTextSize(all[i], NULL, true).x) + ui_px(UI_FOOTER_BUTTON_PAD_W);
            if (bw < ui_px(UI_FOOTER_BUTTON_MIN_W)) bw = ui_px(UI_FOOTER_BUTTON_MIN_W);
            if (bw > need) need = bw;
        }
        need = need * (float)buttons + ui_px(UI_ROW_GAP) * (float)(buttons - 1);
        ImGui::Dummy(ImVec2(need, 0.0f));

        ui_dialog_footer_begin(NULL, all, buttons);
        if (with_cancel && ui_dialog_footer_button(cancel, UI_BUTTON_DEFAULT)) result = -2;
        for (int i = 0; i < count; i++) {
            const bool last = (i == count - 1);
            /* poslední volba je hlavní; nevratná akce má červenou výplň */
            const en_UI_BUTTON kind = !last ? UI_BUTTON_DEFAULT : (destructive ? UI_BUTTON_DANGER : UI_BUTTON_PRIMARY);
            if (ui_dialog_footer_button(labels[i], kind)) result = i;
            if (last) ui_test_mark("ui.modal_ok");
        }
        ui_dialog_footer_end();
        /* Esc ruší; modál bez Cancel (zpráva) zavře jako jeho jediné tlačítko */
        if (result == -1 && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) result = with_cancel ? -2 : count - 1;
        ui_layout_pop();
        if (result != -1) {
            /* Enter nebo Esc, které dotaz vyřídily, nesmí v tomto snímku dostat okno pod ním */
            ui_modal_consume_keys();
            ImGui::CloseCurrentPopup();
        } else if (destructive) {
            /* Enter nevratnou akci nepotvrzuje a dotaz zůstává: nesmí ho dostat ani okno pod ním */
            ui_modal_consume_keys();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    if (result != -1) *open = false;
    return result;
}

void ui_modal_center_next(int *recenter_frames)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImGuiWindow *root = (window && window->RootWindow) ? window->RootWindow : window;
    const ImVec2 center = root ? ImVec2(root->Pos.x + root->Size.x * 0.5f, root->Pos.y + root->Size.y * 0.5f)
                               : ImGui::GetMainViewport()->GetCenter();
    ImGuiCond cond = ImGuiCond_Appearing;
    if (recenter_frames && *recenter_frames > 0) {
        cond = ImGuiCond_Always;
        (*recenter_frames)--;
    }
    ImGui::SetNextWindowPos(center, cond, ImVec2(0.5f, 0.5f));
}

int ui_confirm_modal(const char *id, bool *open, const char *title, const char *text, const char *confirm_label, bool destructive)
{
    const char *labels[1] = {confirm_label};
    const int r = ui_choice_modal(id, open, title, text, labels, 1, destructive);
    if (r == 0) return 1;
    if (r == -2) return 0;
    return -1;
}

/* ================================================================
 * Prvky oken záznamů
 * ================================================================ */

/** @brief [test] Místo popisku naposledy kresleného ui_labeled_begin(). */
static ImVec4 s_test_labeled_rect;

/** @brief [test] Snímek, ve kterém se naposledy kreslil přepínač ut_toggle(), a kolik se jich v něm kreslilo. */
static int s_test_toggle_frame = -1;
/** @brief [test] Počet přepínačů nakreslených ve snímku s_test_toggle_frame. */
static int s_test_toggle_count = 0;

/**
 * @brief Příznaky chování tlačítka podle příznaků položky: prvek bez navigace nedostane po kliknutí fokus navigace.
 *
 * ImGui::ButtonBehavior() po kliknutí myší nastaví tlačítko jako položku
 * navigace (SetFocusID()) i tehdy, když má položka ImGuiItemFlags_NoNav;
 * mezerník nebo Enter by ho pak stiskly znovu. S ImGuiButtonFlags_NoNavFocus
 * kliknutí jen zaostří okno.
 *
 * @return ImGuiButtonFlags_NoNavFocus, je-li nastavený ImGuiItemFlags_NoNav (ImGui::PushItemFlag()), jinak 0.
 */
static ImGuiButtonFlags ut_button_flags(void)
{
    return (GImGui->CurrentItemFlags & ImGuiItemFlags_NoNav) ? (ImGuiButtonFlags)ImGuiButtonFlags_NoNavFocus : (ImGuiButtonFlags)ImGuiButtonFlags_None;
}

/**
 * @brief Jádro přepínacího tlačítka se stavem: ui_toolbar_toggle() a ui_toggle_button_sized().
 *
 * @param label   Popisek; část od "##" se nekreslí a slouží jako ID.
 * @param icon    Kód ikony; NULL = bez ikony.
 * @param state   Stav; stisk ho obrátí.
 * @param tooltip Přeložený text bubliny; NULL = žádná.
 * @param size_w  Šířka v px; <= 0 = podle obsahu (v zúžené pravé skupině lišty čtverec jen s ikonou).
 * @param size_h  Výška v px; <= 0 = ui_px(UI_CONTROL_H).
 * @return true = uživatel stav přepnul.
 */
static bool ut_toggle(const char *label, const char *icon, bool *state, const char *tooltip, float size_w, float size_h)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !label || !state) return false;
    ui_toolbar_item();
    const bool has_icon = ut_icon_available(icon);
    const bool compact = size_w <= 0.0f && s_tb.active && s_tb.right && s_tb.compact && has_icon;
    const float h = size_h > 0.0f ? size_h : ui_px(UI_CONTROL_H);
    const float is = ui_px(UI_ICON_SIZE);
    const float full_w = size_w > 0.0f ? size_w : ui_button_icon_fit_width(label, has_icon ? icon : NULL);
    const float w = compact ? h : full_w;
    if (compact) s_tb.full_extra += full_w - w;
    if (s_test_toggle_frame != ImGui::GetFrameCount()) {
        s_test_toggle_frame = ImGui::GetFrameCount();
        s_test_toggle_count = 0;
    }
    s_test_toggle_count++;

    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + h));
    const ImGuiID id = window->GetID(label);
    ImGui::ItemSize(bb.GetSize(), ut_baseline(h));
    bool pressed = false;
    if (ImGui::ItemAdd(bb, id)) {
        bool hovered = false, held = false;
        /* prvek bez navigace (ImGuiItemFlags_NoNav) nedostane kliknutím fokus navigace: mezerník ho pak znovu nepřepne */
        pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held, ut_button_flags());
        if (pressed) *state = !*state;
        const bool on = *state;

        ImDrawList *dl = window->DrawList;
        const float rounding = ui_px(UI_RADIUS_CONTROL);
        ImU32 fill = on ? UI_COL_SELECTED : UI_COL_RAISED;
        if (held) fill = UI_COL_PRESSED;
        else if (hovered) fill = UI_COL_BORDER;
        ImGui::RenderNavCursor(bb, id);
        dl->AddRectFilled(bb.Min, bb.Max, ui_col(fill), rounding);
        dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, ui_border_px());
        if (on) {
            /* akcentní linka u spodní hrany uvnitř zaoblení: zapnutý stav je poznat i bez barvy plochy */
            const float lw = ui_px(UI_ACCENT_LINE_W);
            dl->AddRectFilled(ImVec2(bb.Min.x + rounding, bb.Max.y - lw - ui_border_px()), ImVec2(bb.Max.x - rounding, bb.Max.y - ui_border_px()),
                              ui_col(UI_COL_ACCENT));
        }
        /* vypnutý přepínač je dál prvek, na který jde kliknout: tlumený text by vypadal jako zakázané tlačítko */
        const ImU32 text = ui_col(UI_COL_TEXT);
        if (compact) {
            ui_draw_icon(dl, ImVec2(floorf(pos.x + (w - is) * 0.5f), floorf(pos.y + (h - is) * 0.5f)), is, icon, text);
        } else {
            const ImVec2 ls = ImGui::CalcTextSize(label, NULL, true);
            const float icon_w = has_icon ? is + ui_px(UT_TOGGLE_ICON_GAP) : 0.0f;
            float x = floorf(bb.Min.x + (w - (icon_w + ls.x)) * 0.5f);
            if (has_icon) ui_draw_icon(dl, ImVec2(x, floorf(pos.y + (h - is) * 0.5f)), is, icon, text);
            x += icon_w;
            dl->AddText(ImVec2(x, floorf(pos.y + (h - ls.y) * 0.5f)), text, label, ImGui::FindRenderedTextEnd(label));
        }
    }
    if (compact) {
        const char *end = ImGui::FindRenderedTextEnd(label);
        char tip[512];
        if (tooltip && *tooltip) snprintf(tip, sizeof(tip), "%.*s\n%s", (int)(end - label), label, tooltip);
        else snprintf(tip, sizeof(tip), "%.*s", (int)(end - label), label);
        ut_tooltip(tip);
    } else {
        ut_tooltip(tooltip);
    }
    return pressed;
}

bool ui_toolbar_toggle(const char *label, const char *icon, bool *state, const char *tooltip)
{
    return ut_toggle(label, icon, state, tooltip, 0.0f, 0.0f);
}

bool ui_toggle_button_sized(const char *label, const char *icon, bool *state, const char *tooltip, float width_px, float height_px)
{
    return ut_toggle(label, icon, state, tooltip, width_px, height_px);
}

int ui_table_tool_test_toggles_drawn(void)
{
    return s_test_toggle_frame == ImGui::GetFrameCount() ? s_test_toggle_count : 0;
}

/** @brief [test] Snímek, ve kterém se naposledy kreslilo ikonové tlačítko ut_icon_square(). */
static int s_test_icon_frame = -1;
/** @brief [test] Počet ikonových tlačítek nakreslených ve snímku s_test_icon_frame. */
static int s_test_icon_count = 0;

int ui_table_tool_test_icon_buttons_drawn(void)
{
    return s_test_icon_frame == ImGui::GetFrameCount() ? s_test_icon_count : 0;
}

/**
 * @brief Společné tělo ui_toolbar_icon_button(), ui_toolbar_icon_toggle() a ui_icon_button_styled().
 * @param id       Řetězec pro ID prvku.
 * @param icon     Kód ikony.
 * @param fallback Text místo ikony bez písma ikon; NULL = nic.
 * @param on       true = kreslit zapnutý stav (plocha výběru a akcentní linka).
 * @param enabled  false = zakázané (průhlednost stylu, stisk se nehlásí).
 * @param tooltip  Text bubliny; NULL = žádná.
 * @param style    Rozměry a barvy volajícího; NULL = čtverec UI_CONTROL_H, který se bez písma ikon rozšíří podle @p fallback.
 * @return true = stisknuto (jen povolené).
 */
static bool ut_icon_square(const char *id, const char *icon, const char *fallback, bool on, bool enabled, const char *tooltip,
                           const st_UI_ICON_BUTTON_STYLE *style)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id) return false;
    ui_toolbar_item();
    if (s_test_icon_frame != ImGui::GetFrameCount()) {
        s_test_icon_frame = ImGui::GetFrameCount();
        s_test_icon_count = 0;
    }
    s_test_icon_count++;
    const bool has_icon = ut_icon_available(icon);
    const float h = (style && style->height_px > 0.0f) ? floorf(style->height_px) : ui_px(UI_CONTROL_H);
    const float is = (style && style->icon_px > 0.0f) ? floorf(style->icon_px) : ui_px(UI_ICON_SIZE);
    float w = (style && style->width_px > 0.0f) ? floorf(style->width_px) : h;
    if (!style && !has_icon && fallback && *fallback) {
        const float tw = ImGui::CalcTextSize(fallback, NULL, true).x + 2.0f * ui_px(UI_CONTROL_PAD_X);
        if (tw > w) w = ceilf(tw);
    }
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + h));
    const ImGuiID iid = window->GetID(id);
    ImGui::BeginDisabled(!enabled);
    ImGui::ItemSize(bb.GetSize(), ut_baseline(h));
    bool pressed = false;
    if (ImGui::ItemAdd(bb, iid)) {
        bool hovered = false, held = false;
        pressed = ImGui::ButtonBehavior(bb, iid, &hovered, &held, ut_button_flags());
        ImDrawList *dl = window->DrawList;
        const float rounding = ui_px(UI_RADIUS_CONTROL);
        ImU32 fill = on ? ((style && style->on_fill) ? style->on_fill : UI_COL_SELECTED) : UI_COL_RAISED;
        if (held) fill = UI_COL_PRESSED;
        else if (hovered) fill = UI_COL_BORDER;
        ImGui::RenderNavCursor(bb, iid);
        dl->AddRectFilled(bb.Min, bb.Max, ui_col(fill), rounding);
        dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, ui_border_px());
        if (on) {
            /* akcentní linka u spodní hrany uvnitř zaoblení, jako ui_toolbar_toggle() */
            const float lw = ui_px(UI_ACCENT_LINE_W);
            dl->AddRectFilled(ImVec2(bb.Min.x + rounding, bb.Max.y - lw - ui_border_px()), ImVec2(bb.Max.x - rounding, bb.Max.y - ui_border_px()),
                              ui_col((style && style->on_line) ? style->on_line : UI_COL_ACCENT));
        }
        const ImU32 col = ui_col((style && style->icon_col) ? style->icon_col : UI_COL_TEXT);
        if (has_icon) {
            ui_draw_icon(dl, ImVec2(floorf(pos.x + (w - is) * 0.5f), floorf(pos.y + (h - is) * 0.5f)), is, icon, col);
        } else if (fallback && *fallback) {
            const ImVec2 ts = ImGui::CalcTextSize(fallback, NULL, true);
            /* pevná šířka (style): text delší než tlačítko se ořízne na jeho plochu */
            dl->PushClipRect(bb.Min, bb.Max, true);
            dl->AddText(ImVec2(floorf(pos.x + (w - ts.x) * 0.5f), floorf(pos.y + (h - ts.y) * 0.5f)), col, fallback,
                        ImGui::FindRenderedTextEnd(fallback));
            dl->PopClipRect();
        }
    }
    ImGui::EndDisabled();
    /* bublina i u zakázaného tlačítka (říká, co tlačítko dělá a proč nejde); ui_tooltip_show() ji zaznamená i pro testy */
    if (tooltip && *tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
        ui_tooltip_show(tooltip);
    return pressed && enabled;
}

bool ui_icon_button_styled(const char *id, const char *icon, const char *fallback, bool on, bool enabled, const st_UI_ICON_BUTTON_STYLE *style)
{
    static const st_UI_ICON_BUTTON_STYLE s_default = {0.0f, 0.0f, 0.0f, 0u, 0u, 0u};
    return ut_icon_square(id, icon, fallback, on, enabled, NULL, style ? style : &s_default);
}

bool ui_toolbar_icon_button(const char *id, const char *icon, const char *fallback, bool enabled, const char *tooltip)
{
    return ut_icon_square(id, icon, fallback, false, enabled, tooltip, NULL);
}

bool ui_toolbar_icon_toggle(const char *id, const char *icon, const char *fallback, bool *state, const char *tooltip)
{
    if (!state) return false;
    const bool pressed = ut_icon_square(id, icon, fallback, *state, true, tooltip, NULL);
    if (pressed) *state = !*state;
    return pressed;
}

void ui_toolbar_separator(void)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    ui_toolbar_item();
    const float h = ui_px(UI_CONTROL_H);
    const float lw = ui_border_px();
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + lw, pos.y + h));
    ImGui::ItemSize(bb.GetSize(), ut_baseline(h));
    if (!ImGui::ItemAdd(bb, 0)) return;
    const float inset = floorf(h * 0.125f);
    window->DrawList->AddRectFilled(ImVec2(pos.x, pos.y + inset), ImVec2(pos.x + lw, pos.y + h - inset), ui_col(UI_COL_BORDER));
}

bool ui_follow_toggle(bool *follow)
{
    if (!follow) return false;
    return ui_toolbar_toggle(_L("Follow##ui_follow"), ICON_LC_ARROW_DOWN_TO_LINE, follow,
                             _("Keep the table at the newest row. Scrolling up switches it off."));
}

void ui_follow_apply(bool *follow)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (!follow) return;
    const ImGuiID key = window->GetID("##ui_follow_prev_y");
    const float prev_y = window->StateStorage.GetFloat(key, -1.0f);
    const float y = window->Scroll.y;
    /* posun se zmenšil a není na konci: odroloval uživatel (zkrácený obsah nechá posun na konci) */
    if (*follow && prev_y >= 0.0f && y < prev_y - 0.5f && y < window->ScrollMax.y - 1.0f) *follow = false;
    window->StateStorage.SetFloat(key, y);
    /* cíl za koncem obsahu: ImGui ho při příštím Begin() ořízne na nový konec, i když v tomto snímku přibyly řádky */
    if (*follow) ImGui::SetScrollY(window, UT_FOLLOW_SCROLL_TARGET);
}

/**
 * @brief Barva textu stavu pro popisek pruhu záznamu.
 * @param status Stav.
 * @return Token barvy (UI_COL_*).
 */
static ImU32 ut_status_text_col(en_UI_STATUS status)
{
    switch (status) {
    case UI_STATUS_OK: return UI_COL_GREEN_TEXT;
    case UI_STATUS_WARN: return UI_COL_AMBER;
    case UI_STATUS_ERROR:
    case UI_STATUS_REC: return UI_COL_RED_TEXT;
    case UI_STATUS_IDLE:
    default: return UI_COL_TEXT_SECONDARY;
    }
}

/**
 * @brief Nakreslí text na jeden řádek, při přetečení zkrácený výpustkou.
 * @param dl    Seznam kreslení.
 * @param pos   Levý horní roh textu.
 * @param max_x Pravá mez textu.
 * @param text  Text.
 * @param col   Barva.
 * @return Šířka, kterou text zabral (nejvýš max_x - pos.x; 0, když není místo).
 * @pre Platné písmo je to, kterým se má kreslit.
 */
static float ut_text_ellipsis(ImDrawList *dl, ImVec2 pos, float max_x, const char *text, ImU32 col)
{
    if (!text || !*text || max_x <= pos.x + 1.0f) return 0.0f;
    const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::RenderTextEllipsis(dl, ImVec2(floorf(pos.x), floorf(pos.y)), ImVec2(max_x, floorf(pos.y) + ts.y), max_x, text, NULL, &ts);
    ImGui::PopStyleColor();
    return ImMin(ts.x, max_x - pos.x);
}

void ui_record_strip(en_UI_STATUS status, const char *label, const char *info, const char *right)
{
    ui_record_strip_ex(status, label, info, NULL, right);
}

void ui_record_strip_ex(en_UI_STATUS status, const char *label, const char *info, const char *warn, const char *right)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const float avail = floorf(ImGui::GetContentRegionAvail().x);
    const float h = ui_px(UI_RECORD_STRIP_H);
    const float pad = ui_px(UI_RECORD_STRIP_PAD_X);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + avail, pos.y + h));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, 0)) return;

    ImDrawList *dl = window->DrawList;
    const float rounding = ui_px(UI_RADIUS_CONTROL);
    dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_CARD), rounding);
    dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER), rounding, ui_border_px());

    /* kontrolka: klid je dutý kroužek (liší se tvarem, ne jen barvou) */
    const float d = ui_px(UI_LED_SIZE);
    const ImVec2 c(bb.Min.x + pad + d * 0.5f, floorf(bb.Min.y + h * 0.5f));
    if (status == UI_STATUS_IDLE) {
        const float t = ui_px(UI_LED_RING_W);
        dl->AddCircle(c, d * 0.5f - t * 0.5f, ui_col(UI_COL_TEXT_SECONDARY), 0, t);
    } else {
        const ImU32 led = (status == UI_STATUS_OK) ? UI_COL_GREEN : ((status == UI_STATUS_WARN) ? UI_COL_AMBER : UI_COL_RED);
        dl->AddCircleFilled(c, d * 0.5f, ui_col(led));
    }

    /* údaje vpravo; texty vlevo dostanou zbytek šířky */
    float left_max = bb.Max.x - pad;
    if (right && *right) {
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        const ImVec2 ts = ImGui::CalcTextSize(right, NULL, false);
        float rx = floorf(bb.Max.x - pad - ceilf(ts.x));
        /* pravý text (počty) má přednost před rozsahem vlevo, ale popisek stavu musí zůstat vidět: nejvýš 70 % pruhu */
        const float min_rx = floorf(bb.Min.x + avail * 0.3f);
        if (rx < min_rx) rx = min_rx;
        ut_text_ellipsis(dl, ImVec2(rx, bb.Min.y + (h - ts.y) * 0.5f), bb.Max.x - pad, right, ui_col(UI_COL_TEXT));
        ImGui::PopFont();
        left_max = rx - ui_px(UI_GROUP_GAP);
    }
    float x = bb.Min.x + pad + d + ui_px(UI_ROW_GAP);
    if (label && *label) {
        ImGui::PushFont(ui_font_bold(), UI_RECORD_LABEL_FONT);
        x += ut_text_ellipsis(dl, ImVec2(x, bb.Min.y + (h - ImGui::GetFontSize()) * 0.5f), left_max, label, ui_col(ut_status_text_col(status)));
        ImGui::PopFont();
        x += ui_px(UI_GROUP_GAP);
    }
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float ty = bb.Min.y + (h - ImGui::GetFontSize()) * 0.5f;
    if (info && *info) x += ut_text_ellipsis(dl, ImVec2(x, ty), left_max, info, ui_col(UI_COL_TEXT_SECONDARY)) + ui_px(UI_ROW_GAP);
    if (warn && *warn) ut_text_ellipsis(dl, ImVec2(x, ty), left_max, warn, ui_col(UI_COL_AMBER));
    ImGui::PopFont();
}

/**
 * @brief Výška místa pro popisek pole ui_labeled_begin() včetně mezery pod ním.
 * @return Výška v pixelech (celé číslo).
 */
static float ut_labeled_label_h(void)
{
    /* malé písmo v pixelech: logická velikost krát měřítko, které ImGui přidává písmu */
    return ceilf(ui_px(UI_FONT_SMALL)) + ui_px(UI_LABELED_GAP);
}

float ui_labeled_height(void)
{
    return ut_labeled_label_h() + ui_px(UI_CONTROL_H);
}

void ui_labeled_begin(const char *label, float width_logical)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImGui::BeginGroup();
    ui_layout_push();
    const ImVec2 pos = window->DC.CursorPos;
    const float lh = ut_labeled_label_h();
    float lw = 0.0f;
    if (label && *label && !window->SkipItems) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        lw = ceilf(ImGui::CalcTextSize(label, NULL, true).x);
        window->DrawList->AddText(ImVec2(floorf(pos.x), floorf(pos.y)), ui_col(UI_COL_TEXT_SECONDARY), label, ImGui::FindRenderedTextEnd(label));
        ImGui::PopFont();
    }
    s_test_labeled_rect = ImVec4(pos.x, pos.y, pos.x + lw, pos.y + lh - ui_px(UI_LABELED_GAP));
    /* popisek zabere přesně lh bez rozestupu stylu, aby prvky řady začínaly ve stejné výšce */
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::Dummy(ImVec2(lw, lh));
    ImGui::PopStyleVar();
    if (width_logical > 0.0f) ImGui::SetNextItemWidth(floorf(ui_px(width_logical)));
}

void ui_labeled_end(void)
{
    ui_layout_pop();
    ImGui::EndGroup();
}

/* ================================================================
 * Testovací přístup
 * ================================================================ */

ImVec4 ui_table_tool_test_labeled_rect(void)
{
    return s_test_labeled_rect;
}

/** @brief [test] Jedna značka ui_test_mark(). */
struct UtTestMark {
    const char *name; /**< jméno (řetězcový literál volajícího); NULL = volné místo */
    ImVec4 rect;      /**< obdélník položky */
};

/** @brief [test] Značky ui_test_mark(); plní se od začátku, neuvolňují se. */
static UtTestMark s_test_marks[UI_TEST_MARKS_MAX];

/**
 * @brief Najde značku podle jména.
 * @param name   Jméno.
 * @param create true = neexistující značku založit, je-li místo.
 * @return Značka, nebo NULL.
 */
static UtTestMark *ut_test_mark_find(const char *name, bool create)
{
    if (!name) return NULL;
    for (int i = 0; i < UI_TEST_MARKS_MAX; i++) {
        UtTestMark *m = &s_test_marks[i];
        if (!m->name) {
            if (!create) return NULL;
            m->name = name;
            return m;
        }
        if (m->name == name || strcmp(m->name, name) == 0) return m;
    }
    return NULL;
}

void ui_test_mark(const char *name)
{
    UtTestMark *m = ut_test_mark_find(name, true);
    if (!m) return;
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    m->rect = ImVec4(a.x, a.y, b.x, b.y);
}

ImVec4 ui_test_rect(const char *name)
{
    const UtTestMark *m = ut_test_mark_find(name, false);
    return m ? m->rect : ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
}

void ui_table_tool_test_filter_rects(ImVec4 *field, ImVec4 *count)
{
    if (field) *field = s_test_filter_field;
    if (count) *count = s_test_filter_count;
}

ImU32 ui_table_tool_test_filter_border(void)
{
    return s_test_filter_border;
}

ImU32 ui_table_tool_test_statusline_color(void)
{
    return s_test_statusline_color;
}

int ui_table_tool_test_select_all(ImVec4 *rect)
{
    if (rect) *rect = s_test_selall_rect;
    return s_test_selall_state;
}

const char *ui_table_tool_test_empty_title(void)
{
    return s_test_empty_title;
}

void ui_table_tool_test_empty_rects(ImVec4 *block, ImVec4 *area)
{
    if (block) *block = s_test_empty_block;
    if (area) *area = s_test_empty_area;
}

bool ui_table_tool_test_toolbar_compact(void)
{
    return s_test_tb_compact;
}

const char *ui_table_tool_test_statusline_left(void)
{
    return s_test_status_left_text;
}

const char *ui_table_tool_test_header_tip(int column)
{
    return (column >= 0 && column < UT_TEST_HEADER_TIPS) ? s_test_header_tips[column] : NULL;
}

void ui_table_tool_test_bar_rects(ImVec4 *track, ImVec4 *fill)
{
    if (track) *track = ImVec4(s_test_bar_track.Min.x, s_test_bar_track.Min.y, s_test_bar_track.Max.x, s_test_bar_track.Max.y);
    if (fill) *fill = ImVec4(s_test_bar_fill.Min.x, s_test_bar_fill.Min.y, s_test_bar_fill.Max.x, s_test_bar_fill.Max.y);
}

void ui_table_tool_test_statusline_led(ImVec4 *led, float *left_x)
{
    if (led) *led = ImVec4(s_test_status_led.Min.x, s_test_status_led.Min.y, s_test_status_led.Max.x, s_test_status_led.Max.y);
    if (left_x) *left_x = s_test_status_left_x;
}
