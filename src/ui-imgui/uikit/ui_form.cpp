/**
 * @file   ui_form.cpp
 * @brief  Sdílené prvky formulářů: rozestupy z tokenů, formulář o dvou sloupcích, tlačítko, zaškrtávátko, patička dialogu.
 *
 * Popis rozhraní a skladby okna je v ui_form.h. Stav otevřeného formuláře
 * a otevřené patičky drží modul ve statických proměnných (formuláře ani
 * patičky se nevnořují, kreslí jen UI vlákno).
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
#include <string.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

/** @brief Podíl bílé přimíchané do výplně zaškrtnutého zaškrtávátka pod ukazatelem myši. */
#define UI_FORM_ACCENT_HOVER_MIX 0.14f
/** @brief Podíl barvy plochy okna přimíchané do výplně stisknutého hlavního tlačítka a zaškrtávátka. */
#define UI_FORM_PRIMARY_HELD_MIX 0.22f
/** @brief Podíl bílé přimíchané do výplně tlačítka běžící akce (UI_BUTTON_RUNNING) pod ukazatelem myši. */
#define UI_FORM_RUNNING_HOVER_MIX 0.14f
/** @brief Mezera mezi ikonou a popiskem tlačítka s ikonou v logických px. */
#define UI_FORM_BUTTON_ICON_GAP 8.0f

/**
 * @brief Stav otevřeného formuláře (mezi ui_form_begin() a ui_form_end()).
 *
 * Invarianty: při `active` platí `control_x == x0 + label_w` a
 * `right == control_x + control_w`; souřadnice jsou v pixelech obrazovky.
 */
struct st_UI_FORM_STATE {
    bool active;     /**< formulář je otevřený */
    bool first;      /**< ve formuláři ještě nebyl řádek, oddíl ani nápověda */
    float x0;        /**< levá hrana formuláře a sloupce popisků */
    float label_w;   /**< šířka sloupce popisků včetně mezery UI_FORM_LABEL_GAP; 0 = bez sloupce popisků */
    float control_x; /**< levá hrana sloupce prvků */
    float control_w; /**< šířka sloupce prvků */
    float right;     /**< pravá hrana formuláře */
};

/** @brief Největší počet tlačítek patičky, jejichž polohu si patička počítá předem (další leží u pravého okraje). */
#define UI_FORM_FOOTER_BUTTONS_MAX 8

/**
 * @brief Stav otevřené patičky dialogu (mezi ui_dialog_footer_begin() a ui_dialog_footer_end()).
 *
 * Invarianty: `count`, `btn_w` a `buttons_x` jsou spočítané z popisků
 * předaných ui_dialog_footer_begin() a během patičky se nemění; `index` je
 * počet už přidaných tlačítek.
 */
struct st_UI_FOOTER_STATE {
    bool active;       /**< patička je otevřená */
    float x0;          /**< levá hrana obsahu */
    float right;       /**< pravá hrana obsahu */
    float row_y;       /**< horní hrana řady tlačítek */
    float row_h;       /**< výška řady (tlačítko nebo vyšší nápověda) */
    float btn_w;       /**< šířka každého tlačítka */
    float buttons_x;   /**< levá hrana prvního tlačítka */
    float hint_y;      /**< horní hrana patičky pod linkou: řádek nápovědy nad tlačítky, jinak row_y */
    int count;         /**< ohlášený počet tlačítek */
    int index;         /**< počet tlačítek přidaných v tomto snímku */
    int rows;          /**< počet řad tlačítek (1; víc, když se tlačítka nevejdou do šířky obsahu) */
    float bx[UI_FORM_FOOTER_BUTTONS_MAX];  /**< levá hrana každého tlačítka */
    float bw[UI_FORM_FOOTER_BUTTONS_MAX];  /**< šířka každého tlačítka */
    int brow[UI_FORM_FOOTER_BUTTONS_MAX];  /**< řada každého tlačítka (0 = první) */
};

/** @brief Stav formuláře. */
static st_UI_FORM_STATE s_form;
/** @brief Šířka sloupce prvků, kterou žádá ui_form_set_next_control_need() pro příští formulář; 0 = bez žádosti. */
static float s_form_next_control_need = 0.0f;
/** @brief Stav patičky dialogu. */
static st_UI_FOOTER_STATE s_footer;
/** @brief Šířka, do které se mají vejít tlačítka příští patičky (ui_dialog_footer_set_next_fit_width()); 0 = bez omezení. */
static float s_footer_next_fit_w = 0.0f;
/** @brief Patička byla otevřená se zalomením tlačítek (šířky podle popisků, případně víc řad). */
static bool s_footer_fitted = false;
/** @brief Číslo snímku ImGui, ve kterém při kreslení patičky mělo fokus textové pole s vlastním Enter; -1 = žádný. */
static int s_text_enter_frame = -1;

/* ================================================================
 * Pomocné funkce
 * ================================================================ */

ImU32 ui_col(ImU32 token)
{
    return ImGui::GetColorU32(token);
}

float ui_border_px(void)
{
    return ui_px(UI_BORDER_W);
}

/**
 * @brief Smíchá dva tokeny barev do neprůhledné barvy.
 * @param base Token podkladu.
 * @param over Token přimíchávané barvy.
 * @param t    Podíl @p over, 0 až 1.
 * @return Neprůhledná barva `base * (1 - t) + over * t` po složkách.
 */
static ImU32 ui_form_mix(ImU32 base, ImU32 over, float t)
{
    const ImVec4 a = ImGui::ColorConvertU32ToFloat4(base);
    const ImVec4 b = ImGui::ColorConvertU32ToFloat4(over);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f));
}

ImU32 ui_button_primary_fill(bool hovered, bool held)
{
    if (held) return ui_form_mix(UI_COL_ACCENT_FILL, UI_COL_PANEL, UI_FORM_PRIMARY_HELD_MIX);
    if (hovered) return ui_form_mix(UI_COL_ACCENT_FILL, UI_COL_ON_ACCENT, UI_BUTTON_PRIMARY_HOVER_MIX);
    return UI_COL_ACCENT_FILL;
}

/** @brief Je současná položka zakázaná (ImGui::BeginDisabled())? */
static bool ui_form_is_disabled(void)
{
    return (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
}

bool ui_draw_icon(ImDrawList *dl, ImVec2 pos, float size, const char *icon, ImU32 color)
{
    if (!dl || !icon || !*icon || size <= 0.0f) return false;
    ImFont *font = ui_font_icons();
    if (!font) return false;
    unsigned int c = 0;
    ImTextCharFromUtf8(&c, icon, NULL);
    const float font_size = floorf(size * UI_ICON_FONT_SCALE);
    ImFontBaked *baked = font->GetFontBaked(font_size);
    const ImFontGlyph *glyph = baked ? baked->FindGlyphNoFallback((ImWchar)c) : NULL;
    if (!glyph) return false;
    /* kresbu glyfu vystředit ve čtverci (řádkové metriky písma se pro ikony nehodí) */
    const float gx = pos.x + (size - (glyph->X1 - glyph->X0)) * 0.5f - glyph->X0;
    const float gy = pos.y + (size - (glyph->Y1 - glyph->Y0)) * 0.5f - glyph->Y0;
    dl->AddText(font, font_size, ImVec2(floorf(gx + 0.5f), floorf(gy + 0.5f)), color, icon);
    return true;
}

/* ================================================================
 * Rozestupy
 * ================================================================ */

void ui_layout_push(void)
{
    const float h = ui_px(UI_CONTROL_H);
    float pad_y = (h - ImGui::GetFontSize()) * 0.5f;
    if (pad_y < 0.0f) pad_y = 0.0f;
    const float gap = ui_px(UI_ROW_GAP);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ui_px(UI_CONTROL_PAD_X), pad_y));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(gap, gap));
}

void ui_layout_pop(void)
{
    ImGui::PopStyleVar(3);
}

void ui_gap(float logical_px)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    /* začátek obsahu: žádný předchozí řádek, od kterého by se mezera měřila */
    if (window->DC.CursorPos.y <= window->DC.CursorStartPos.y) return;
    const float gap = (logical_px > 0.0f) ? ui_px(logical_px) : 0.0f;
    window->DC.CursorPos.y = floorf(window->DC.CursorPosPrevLine.y + window->DC.PrevLineSize.y + gap);
}

/* ================================================================
 * Formulář
 * ================================================================ */

bool ui_form_begin(const char *id, const char *const *labels, int label_count)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    /* žádost o šířku sloupce prvků platí jen pro toto volání, i když se formulář nekreslí */
    const float control_need = s_form_next_control_need;
    s_form_next_control_need = 0.0f;
    if (window->SkipItems) return false;
    IM_ASSERT(!s_form.active && "ui_form_begin: forms do not nest");

    ImGui::PushID(id ? id : "ui_form");
    ui_layout_push();
    /* plocha polí tmavší než plocha tlačítek; okraj pole (barva okraje stylu) nese kontrast 3:1 */
    ImGui::PushStyleColor(ImGuiCol_FrameBg, UI_COL_CARD);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, UI_COL_RAISED);

    const float avail = floorf(ImGui::GetContentRegionAvail().x);
    const float gap = ui_px(UI_FORM_LABEL_GAP);
    float text_w = 0.0f;
    if (labels) {
        for (int i = 0; i < label_count; i++) {
            if (!labels[i]) continue;
            const float w = ImGui::CalcTextSize(labels[i], NULL, false).x;
            if (w > text_w) text_w = w;
        }
    }
    text_w = ceilf(text_w);

    float label_w = 0.0f;
    if (text_w > 0.0f) {
        /* nejdelší popisek + mezera, nejvýš daný podíl šířky; text popisku ale vždy aspoň nejmenší šířku.
         * Zná-li volající potřebnou šířku prvků, dostane sloupec popisků místo podílu zbytek šířky. */
        float cap = floorf(avail * UI_FORM_LABEL_MAX_FRAC) - gap;
        if (control_need > 0.0f) cap = avail - ceilf(control_need) - gap;
        const float min_w = ui_px(UI_FORM_LABEL_MIN_W);
        if (cap < min_w) cap = min_w;
        label_w = ((text_w < cap) ? text_w : cap) + gap;
    }
    float control_w = avail - label_w;
    const float control_min = ui_px(UI_FORM_CONTROL_MIN_W);
    if (control_w < control_min) control_w = control_min;

    s_form.active = true;
    s_form.first = true;
    s_form.x0 = window->DC.CursorPos.x;
    s_form.label_w = label_w;
    s_form.control_x = s_form.x0 + label_w;
    s_form.control_w = control_w;
    s_form.right = s_form.control_x + control_w;
    return true;
}

void ui_form_set_next_control_need(float width_px)
{
    s_form_next_control_need = (width_px > 0.0f) ? width_px : 0.0f;
}

void ui_form_end(void)
{
    IM_ASSERT(s_form.active && "ui_form_end: no open form");
    if (!s_form.active) return;
    s_form.active = false;
    ImGui::PopStyleColor(2);
    ui_layout_pop();
    ImGui::PopID();
}

void ui_form_row(const char *label)
{
    if (!s_form.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    s_form.first = false;
    if (label && *label && s_form.label_w > 0.0f) {
        window->DC.CursorPos.x = s_form.x0;
        ImGui::AlignTextToFramePadding();
        /* zalomení na šířku sloupce popisků bez mezery; pozice je vůči oknu */
        const float wrap_x = s_form.control_x - ui_px(UI_FORM_LABEL_GAP);
        ImGui::PushTextWrapPos(wrap_x - window->Pos.x + window->Scroll.x);
        ImGui::TextUnformatted(label);
        ImGui::PopTextWrapPos();
        ImGui::SameLine(0.0f, 0.0f);
    }
    window->DC.CursorPos.x = s_form.control_x;
    ImGui::SetNextItemWidth(s_form.control_w);
}

void ui_form_row_nolabel(void)
{
    ui_form_row(NULL);
}

void ui_form_row_wide(void)
{
    if (!s_form.active) return;
    s_form.first = false;
    ImGui::GetCurrentWindow()->DC.CursorPos.x = s_form.x0;
}

float ui_form_fit_window_width(float default_w, const char *const *labels, int label_count, float control_px)
{
    float text_w = 0.0f;
    if (labels) {
        for (int i = 0; i < label_count; i++) {
            if (!labels[i]) continue;
            const float w = ImGui::CalcTextSize(labels[i], NULL, false).x;
            if (w > text_w) text_w = w;
        }
    }
    const float label_w = (text_w > 0.0f) ? ceilf(text_w) + ui_px(UI_FORM_LABEL_GAP) : 0.0f;
    const float control_min = ui_px(UI_FORM_CONTROL_MIN_W);
    if (control_px < control_min) control_px = control_min;
    /* formulář: popisky a prvek vedle sebe, popisky nejvýš svůj podíl šířky (o pixel víc kvůli zaokrouhlení) */
    float form_w = label_w + ceilf(control_px);
    const float by_frac = ceilf(label_w / UI_FORM_LABEL_MAX_FRAC) + 1.0f;
    if (form_w < by_frac) form_w = by_frac;
    const float scale = ui_px(1000.0f) / 1000.0f;
    float w = (scale > 0.0f) ? ceilf((form_w + 2.0f * ui_px(UI_WINDOW_PAD)) / scale) : default_w;
    if (w > UI_FORM_WINDOW_MAX_W) w = UI_FORM_WINDOW_MAX_W;
    if (w < default_w) w = default_w;
    return w;
}

void ui_divider(void)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    ui_gap(UI_GROUP_GAP);
    const float avail = floorf(ImGui::GetContentRegionAvail().x);
    const ImVec2 p = window->DC.CursorPos;
    const float bw = ui_border_px();
    window->DrawList->AddRectFilled(p, ImVec2(p.x + avail, p.y + bw), ui_col(UI_COL_BORDER));
    ImGui::ItemSize(ImVec2(avail, bw));
    ui_gap(UI_GROUP_GAP);
}

float ui_form_control_width(void)
{
    return s_form.active ? s_form.control_w : 0.0f;
}

void ui_form_section(const char *caption)
{
    ui_form_section_value(caption, NULL);
}

void ui_form_section_value(const char *caption, const char *value)
{
    if (!s_form.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!s_form.first) ui_gap(UI_GROUP_GAP);
    s_form.first = false;

    window->DC.CursorPos.x = s_form.x0;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImFont *font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    const ImVec2 p = window->DC.CursorPos;
    float x = p.x;

    gchar *upper = (caption && *caption) ? g_utf8_strup(caption, -1) : NULL;
    if (upper) {
        /* verzálky prostrkaně: znak po znaku */
        const float tracking = fs * UI_FORM_SECTION_TRACKING;
        const ImU32 col = ui_col(UI_COL_TEXT_SECONDARY);
        const char *s = upper;
        const char *s_end = upper + strlen(upper);
        while (s < s_end) {
            unsigned int c = 0;
            const int bytes = ImTextCharFromUtf8(&c, s, s_end);
            if (bytes <= 0) break;
            window->DrawList->AddText(font, fs, ImVec2(x, p.y), col, s, s + bytes);
            x += font->CalcTextSizeA(fs, FLT_MAX, 0.0f, s, s + bytes).x + tracking;
            s += bytes;
        }
        g_free(upper);
        x = ceilf(x) + ui_px(UI_FORM_SECTION_LINE_GAP);
    }
    /* údaj na pravé hraně formuláře; linka končí před ním */
    float line_right = s_form.right;
    if (value && *value) {
        const float vw = ceilf(ImGui::CalcTextSize(value, NULL, false).x);
        window->DrawList->AddText(ImVec2(floorf(s_form.right - vw), p.y), ui_col(UI_COL_TEXT_SECONDARY), value);
        line_right = floorf(s_form.right - vw) - ui_px(UI_FORM_SECTION_LINE_GAP);
    }
    /* linka od nadpisu k pravé hraně formuláře (k údaji), ve výšce středu verzálek */
    if (x < line_right) {
        const float bw = ui_border_px();
        const float y = floorf(p.y + (fs - bw) * 0.5f);
        window->DrawList->AddRectFilled(ImVec2(x, y), ImVec2(line_right, y + bw), ui_col(UI_COL_BORDER));
    }
    ImGui::PopFont();

    const ImRect bb(p, ImVec2(s_form.right, p.y + ceilf(fs)));
    ImGui::ItemSize(bb.GetSize());
    ImGui::ItemAdd(bb, 0);
}

/**
 * @brief Jádro nápovědy formuláře (ui_form_hint(), ui_form_hint_wide()).
 * @param text Přeložený text; NULL nebo prázdný = nic.
 * @param x    Levá hrana textu v pixelech obrazovky.
 */
static void ui_form_hint_at(const char *text, float x);

void ui_form_hint(const char *text)
{
    ui_form_hint_at(text, s_form.control_x);
}

void ui_form_hint_wide(const char *text)
{
    ui_form_hint_at(text, s_form.x0);
}

static void ui_form_hint_at(const char *text, float x)
{
    if (!s_form.active || !text || !*text) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    ui_gap(s_form.first ? 0.0f : UI_FORM_HINT_GAP);
    s_form.first = false;
    window->DC.CursorPos.x = x;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::PushTextWrapPos(s_form.right - window->Pos.x + window->Scroll.x);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void ui_form_hint_wide_reserved(const char *text, const char *const *variants, int variant_count)
{
    if (!s_form.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const bool has_text = (text && *text);
    /* výška nejvyšší varianty (i kresleného textu) po zalomení na šířku formuláře, písmem nápovědy */
    const float wrap_w = s_form.right - s_form.x0;
    float need_h = 0.0f;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    for (int i = -1; i < variant_count; i++) {
        const char *t = (i < 0) ? text : (variants ? variants[i] : NULL);
        if (!t || !*t) continue;
        const float h = ImGui::CalcTextSize(t, NULL, false, wrap_w).y;
        if (h > need_h) need_h = h;
    }
    ImGui::PopFont();
    if (need_h <= 0.0f) return;

    if (has_text) {
        ui_form_hint_at(text, s_form.x0);
        /* doplnění do vyhrazené výšky: jen posun kurzoru (ItemSize bez ItemAdd), text zůstává posledním prvkem */
        const float text_h = window->DC.PrevLineSize.y;
        if (need_h > text_h) {
            window->DC.CursorPos = ImVec2(s_form.x0, window->DC.CursorPosPrevLine.y + text_h);
            ImGui::ItemSize(ImVec2(0.0f, need_h - text_h));
        }
        return;
    }
    /* bez textu: stejná mezera jako před nápovědou a prázdné místo ve výšce nejvyšší varianty */
    ui_gap(s_form.first ? 0.0f : UI_FORM_HINT_GAP);
    s_form.first = false;
    window->DC.CursorPos.x = s_form.x0;
    ImGui::ItemSize(ImVec2(0.0f, need_h));
}

void ui_form_disabled_begin(bool disabled)
{
    ImGui::BeginDisabled(disabled);
}

void ui_form_disabled_end(void)
{
    ImGui::EndDisabled();
}

/* ================================================================
 * Tlačítko a zaškrtávátko
 * ================================================================ */

/**
 * @brief Je v písmu ikon glyf dané ikony (ui_draw_icon() by ji nakreslila)?
 * @param icon Kód ikony (ICON_LC_*); NULL = ne.
 */
static bool ui_form_icon_available(const char *icon)
{
    ImFont *font = ui_font_icons();
    if (!font || !icon || !*icon) return false;
    unsigned int c = 0;
    if (ImTextCharFromUtf8(&c, icon, icon + strlen(icon)) <= 0) return false;
    ImFontBaked *baked = font->GetFontBaked(floorf(ui_px(UI_ICON_SIZE) * UI_ICON_FONT_SCALE));
    return baked && baked->FindGlyphNoFallback((ImWchar)c) != NULL;
}

float ui_button_icon_fit_width(const char *label, const char *icon)
{
    float w = ceilf(ImGui::CalcTextSize(label ? label : "", NULL, true).x) + 2.0f * ui_px(UI_BUTTON_PAD_X);
    if (ui_form_icon_available(icon)) w += ui_px(UI_ICON_SIZE) + ui_px(UI_FORM_BUTTON_ICON_GAP);
    return w;
}

/**
 * @brief Jádro tlačítka: ui_button_ex() a ui_button_icon().
 * @param label   Popisek; část od "##" se nekreslí a slouží jako ID.
 * @param icon    Kód ikony kreslené před popiskem; NULL nebo nedostupná = bez ikony.
 * @param kind    Druh tlačítka.
 * @param size    Velikost v pixelech; složka <= 0 = šířka podle obsahu, výška ui_px(UI_CONTROL_H).
 * @param corners Zaoblené rohy; 0 = všechny.
 * @return true = tlačítko bylo stisknuto.
 */
static bool ui_form_button_core(const char *label, const char *icon, en_UI_BUTTON kind, ImVec2 size, ImDrawFlags corners)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !label) return false;
    const ImGuiID id = window->GetID(label);
    const ImVec2 label_size = ImGui::CalcTextSize(label, NULL, true);
    const float pad_x = ui_px(UI_BUTTON_PAD_X);
    const bool has_icon = ui_form_icon_available(icon);
    const float icon_w = has_icon ? ui_px(UI_ICON_SIZE) + ui_px(UI_FORM_BUTTON_ICON_GAP) : 0.0f;
    const float w = (size.x > 0.0f) ? floorf(size.x) : ceilf(label_size.x) + icon_w + 2.0f * pad_x;
    const float h = (size.y > 0.0f) ? floorf(size.y) : ui_px(UI_CONTROL_H);

    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + h));
    float base_y = (h - ImGui::GetFontSize()) * 0.5f;
    if (base_y < 0.0f) base_y = 0.0f;
    ImGui::ItemSize(bb.GetSize(), base_y);
    if (!ImGui::ItemAdd(bb, id)) return false;

    bool hovered = false, held = false;
    /* prvek bez navigace (ImGuiItemFlags_NoNav) nedostane kliknutím fokus navigace: mezerník ho pak znovu nestiskne */
    const ImGuiButtonFlags bflags =
        (GImGui->CurrentItemFlags & ImGuiItemFlags_NoNav) ? (ImGuiButtonFlags)ImGuiButtonFlags_NoNavFocus : (ImGuiButtonFlags)ImGuiButtonFlags_None;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held, bflags);
    const bool disabled = ui_form_is_disabled();

    ImU32 fill, text;
    if (kind == UI_BUTTON_PRIMARY) {
        fill = ui_button_primary_fill(!disabled && hovered, !disabled && held);
        text = UI_COL_ON_ACCENT;
    } else if (kind == UI_BUTTON_DANGER) {
        fill = UI_COL_RED_FILL;
        if (!disabled && held) fill = ui_form_mix(UI_COL_RED_FILL, UI_COL_PANEL, UI_FORM_PRIMARY_HELD_MIX);
        else if (!disabled && hovered) fill = ui_form_mix(UI_COL_RED_FILL, UI_COL_ON_ACCENT, UI_BUTTON_PRIMARY_HOVER_MIX);
        text = UI_COL_ON_ACCENT;
    } else if (kind == UI_BUTTON_RUNNING) {
        fill = UI_COL_GREEN;
        if (!disabled && held) fill = ui_form_mix(UI_COL_GREEN, UI_COL_PANEL, UI_FORM_PRIMARY_HELD_MIX);
        else if (!disabled && hovered) fill = ui_form_mix(UI_COL_GREEN, UI_COL_ON_ACCENT, UI_FORM_RUNNING_HOVER_MIX);
        text = UI_COL_PANEL;
    } else {
        fill = UI_COL_RAISED;
        if (!disabled && held) fill = UI_COL_PRESSED;
        else if (!disabled && hovered) fill = UI_COL_BORDER;
        text = UI_COL_TEXT;
    }

    const float rounding = ui_px(UI_RADIUS_CONTROL);
    const ImDrawFlags flags = corners ? corners : ImDrawFlags_RoundCornersAll;
    ImDrawList *dl = window->DrawList;
    ImGui::RenderNavCursor(bb, id);
    dl->AddRectFilled(bb.Min, bb.Max, ui_col(fill), rounding, flags);
    if (kind == UI_BUTTON_DEFAULT) dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, flags, ui_border_px());

    const float clip_pad = (w > 2.0f * pad_x + 1.0f) ? ui_px(UI_ROW_GAP * 0.5f) : 0.0f;
    float text_x0 = bb.Min.x + clip_pad;
    if (has_icon) {
        /* ikona a popisek jako celek na střed tlačítka */
        const float is = ui_px(UI_ICON_SIZE);
        float x = floorf(bb.Min.x + (w - (icon_w + label_size.x)) * 0.5f);
        if (x < bb.Min.x + clip_pad) x = bb.Min.x + clip_pad;
        ui_draw_icon(dl, ImVec2(x, floorf(bb.Min.y + (h - is) * 0.5f)), is, icon, ui_col(text));
        text_x0 = x + icon_w;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, text);
    if (has_icon) {
        ImGui::RenderTextClipped(ImVec2(text_x0, bb.Min.y), ImVec2(bb.Max.x - clip_pad, bb.Max.y), label, NULL, &label_size, ImVec2(0.0f, 0.5f), &bb);
    } else {
        ImGui::RenderTextClipped(ImVec2(text_x0, bb.Min.y), ImVec2(bb.Max.x - clip_pad, bb.Max.y), label, NULL, &label_size, ImVec2(0.5f, 0.5f), &bb);
    }
    ImGui::PopStyleColor();
    return pressed;
}

bool ui_button_ex(const char *label, en_UI_BUTTON kind, ImVec2 size, ImDrawFlags corners)
{
    return ui_form_button_core(label, NULL, kind, size, corners);
}

bool ui_button_icon(const char *label, const char *icon, en_UI_BUTTON kind, float width_px)
{
    return ui_form_button_core(label, icon, kind, ImVec2(width_px, 0.0f), 0);
}

bool ui_button_icon_sized(const char *label, const char *icon, en_UI_BUTTON kind, ImVec2 size)
{
    return ui_form_button_core(label, icon, kind, size, 0);
}

bool ui_button(const char *label, en_UI_BUTTON kind)
{
    return ui_button_ex(label, kind, ImVec2(0.0f, 0.0f), 0);
}

bool ui_checkbox(const char *label, bool *value)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !label || !value) return false;
    const ImGuiID id = window->GetID(label);
    const ImVec2 label_size = ImGui::CalcTextSize(label, NULL, true);
    const float h = ui_px(UI_CONTROL_H);
    const float box = ui_px(UI_CHECKBOX_SIZE);
    const float gap = ui_px(UI_ROW_GAP);
    const float fs = ImGui::GetFontSize();

    const ImVec2 pos = window->DC.CursorPos;
    const float w = box + ((label_size.x > 0.0f) ? gap + ceilf(label_size.x) : 0.0f);
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + h));
    float base_y = (h - fs) * 0.5f;
    if (base_y < 0.0f) base_y = 0.0f;
    ImGui::ItemSize(bb.GetSize(), base_y);
    if (!ImGui::ItemAdd(bb, id)) return false;

    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    const bool disabled = ui_form_is_disabled();
    if (pressed) {
        *value = !*value;
        ImGui::MarkItemEdited(id);
    }

    const ImVec2 box_min(pos.x, floorf(pos.y + (h - box) * 0.5f));
    const ImVec2 box_max(box_min.x + box, box_min.y + box);
    const float rounding = ui_px(UI_CHECKBOX_RADIUS);
    ImDrawList *dl = window->DrawList;
    ImGui::RenderNavCursor(bb, id);
    if (*value) {
        ImU32 fill = UI_COL_ACCENT;
        if (!disabled && held) fill = ui_form_mix(UI_COL_ACCENT, UI_COL_PANEL, UI_FORM_PRIMARY_HELD_MIX);
        else if (!disabled && hovered) fill = ui_form_mix(UI_COL_ACCENT, UI_COL_ON_ACCENT, UI_FORM_ACCENT_HOVER_MIX);
        dl->AddRectFilled(box_min, box_max, ui_col(fill), rounding);
        const ImU32 mark = ui_col(UI_COL_ON_ACCENT);
        const float icon = floorf(box * 0.8f);
        const float off = floorf((box - icon) * 0.5f);
        if (!ui_draw_icon(dl, ImVec2(box_min.x + off, box_min.y + off), icon, ICON_LC_CHECK, mark)) {
            /* bez písma ikon: značka ImGui */
            const float m = floorf(box * 0.2f);
            ImGui::RenderCheckMark(dl, ImVec2(box_min.x + m, box_min.y + m), mark, box - 2.0f * m);
        }
    } else {
        const ImU32 fill = (!disabled && held) ? UI_COL_PRESSED : ((!disabled && hovered) ? UI_COL_BORDER : UI_COL_RAISED);
        dl->AddRectFilled(box_min, box_max, ui_col(fill), rounding);
        dl->AddRect(box_min, box_max, ui_col(UI_COL_BORDER_CONTROL), rounding, 0, ui_border_px());
    }

    if (label_size.x > 0.0f) {
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT);
        ImGui::RenderText(ImVec2(box_max.x + gap, floorf(pos.y + (h - fs) * 0.5f)), label);
        ImGui::PopStyleColor();
    }
    return pressed;
}

/* ================================================================
 * Patička dialogu
 * ================================================================ */

/**
 * @brief Má právě fokus textové pole, které si klávesu Enter zpracovává samo?
 * @return true = aktivní položkou je textové pole s ImGuiInputTextFlags_EnterReturnsTrue nebo víceřádkové.
 */
static bool ui_form_text_owns_enter(void)
{
    const ImGuiContext &g = *GImGui;
    if (g.ActiveId == 0 || g.ActiveId != g.InputTextState.ID) return false;
    return (g.InputTextState.Flags & (ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_Multiline)) != 0;
}

/**
 * @brief Patří právě stisknutý Enter hlavnímu tlačítku patičky?
 *
 * Pravidla jsou v popisu ui_dialog_footer_button(). Textové pole s vlastním
 * Enter se pozná ze stavu při kreslení patičky v minulém snímku (pole se
 * kreslí před patičkou a po Enteru už aktivní být nemusí).
 *
 * @param id ID hlavního tlačítka.
 * @return true = tlačítko se má chovat jako stisknuté.
 * @pre Voláno hned po vykreslení hlavního tlačítka (platí jeho příznaky položky).
 */
static bool ui_form_enter_for_primary(ImGuiID id)
{
    const ImGuiContext &g = *GImGui;
    if (ui_form_is_disabled()) return false;
    /* bez hierarchie popupů: Enter v dotazu nebo okénku otevřeném z tohoto okna patří jim, ne patičce pod nimi */
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy)) return false;
    if (g.IO.KeyCtrl || g.IO.KeyAlt || g.IO.KeyShift || g.IO.KeySuper) return false;
    if (!ImGui::IsKeyPressed(ImGuiKey_Enter, false) && !ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) return false;
    /* okno se teprve objevuje: Enter stiskl uživatel dřív, než okno viděl (Enter v souborovém
     * dialogu Load otevřel týmž snímkem modál rozsahu a ten se jím hned potvrdil a načetl paměť) */
    if (g.CurrentWindow && g.CurrentWindow->RootWindow && g.CurrentWindow->RootWindow->Appearing) return false;
    if (ui_form_text_owns_enter() || s_text_enter_frame == g.FrameCount - 1) return false;
    /* Enter aktivuje prvek s viditelným fokusem klávesnice; běžné textové pole se nepočítá */
    if (g.NavActivateId != 0 && g.NavActivateId != id && g.NavActivateId != g.InputTextState.ID) return false;
    return true;
}

/**
 * @brief Jádro otevření patičky dialogu (ui_dialog_footer_begin(), ui_dialog_footer_begin_error()).
 * @param hint     Text vlevo od tlačítek; NULL nebo prázdný = žádný.
 * @param hint_col Token barvy textu.
 * @param labels   Popisky tlačítek.
 * @param count    Počet popisků.
 * @param keys     Text zkratky pro klávesový štítek před textem (ui_hint_keycap()); NULL = text bez štítku.
 *                 Se štítkem i bez něj leží nápověda vlevo od tlačítek, jen když se tam vejde celá na jeden
 *                 řádek; jinak má vlastní řádek nad tlačítky (s_footer.hint_y), zalomený na šířku obsahu.
 */
static void ui_form_footer_begin(const char *hint, ImU32 hint_col, const char *const *labels, int count, const char *keys)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(!s_footer.active && "ui_dialog_footer_begin: footers do not nest");
    s_footer.active = false;
    if (window->SkipItems) return;
    if (!labels || count < 0) count = 0;

    ImGui::PushID("##ui_dialog_footer");
    ui_layout_push();
    const float gap = ui_px(UI_ROW_GAP);
    const float h = ui_px(UI_CONTROL_H);

    /* oddělovací linka přes šířku obsahu */
    ui_gap(UI_GROUP_GAP);
    const float x0 = window->DC.CursorPos.x;
    /* šířka patičky: zbývající šířka obsahu, nebo šířka, kterou předem řekl dialog s pevnou šířkou obsahu
     * (ui_dialog_footer_set_next_fit_width()): okno s automatickou velikostí by se s patičkou přes zbývající
     * šířku už nikdy nezúžilo (linka patičky drží šířku minulého snímku) */
    const float fit_w = s_footer_next_fit_w;
    s_footer_next_fit_w = 0.0f;
    const float avail = (fit_w > 0.0f) ? floorf(fit_w) : floorf(ImGui::GetContentRegionAvail().x);
    const float right = x0 + avail;
    const float bw = ui_border_px();
    const ImVec2 line = window->DC.CursorPos;
    window->DrawList->AddRectFilled(line, ImVec2(right, line.y + bw), ui_col(UI_COL_BORDER));
    ImGui::ItemSize(ImVec2(avail, bw));
    ui_gap(UI_GROUP_GAP);

    /* šířka tlačítek z popisků tohoto snímku: nejširší popisek + okraje, nejméně minimum */
    float label_w = 0.0f;
    for (int i = 0; i < count; i++) {
        if (!labels[i]) continue;
        const float w = ImGui::CalcTextSize(labels[i], NULL, true).x;
        if (w > label_w) label_w = w;
    }
    float btn_w = ceilf(label_w) + ui_px(UI_FOOTER_BUTTON_PAD_W);
    const float btn_min = ui_px(UI_FOOTER_BUTTON_MIN_W);
    if (btn_w < btn_min) btn_w = btn_min;
    const int n = count;
    const float buttons_w = (n > 0) ? (float)n * btn_w + (float)(n - 1) * gap : 0.0f;
    float buttons_x = right - buttons_w;
    if (buttons_x < x0) buttons_x = x0;

    s_footer.active = true;
    s_footer.x0 = x0;
    s_footer.right = right;
    s_footer.row_y = window->DC.CursorPos.y;
    s_footer.row_h = h;
    s_footer.btn_w = btn_w;
    s_footer.buttons_x = buttons_x;
    s_footer.count = n;
    s_footer.index = 0;
    s_footer.hint_y = s_footer.row_y;
    /* poloha každého tlačítka: stejně široká v jedné řadě; nevejdou-li se do šířky obsahu (dlouhé popisky tří
     * tlačítek v úzkém dialogu), šířka každého podle jeho popisku, a nevejdou-li se ani tak, víc řad pod sebou,
     * každá u pravého okraje (tlačítka nikdy nepřetečou přes okraj okna, pořadí zůstává) */
    s_footer.rows = 1;
    const int nb = (n < UI_FORM_FOOTER_BUTTONS_MAX) ? n : UI_FORM_FOOTER_BUTTONS_MAX;
    for (int i = 0; i < nb; i++) {
        s_footer.bx[i] = buttons_x + (float)i * (btn_w + gap);
        s_footer.bw[i] = btn_w;
        s_footer.brow[i] = 0;
    }
    /* jen když volající řekl, do jaké šířky se tlačítka musí vejít (ui_dialog_footer_set_next_fit_width()): okno
     * s automatickou velikostí zbývající šířku předem nezná a tlačítka ho přetečením rozšíří */
    if (nb > 1 && fit_w > 0.0f && buttons_w > fit_w + 0.5f) {
        const float fit_right = x0 + fit_w;
        for (int i = 0; i < nb; i++)
            s_footer.bw[i] = ceilf(ImGui::CalcTextSize(labels[i] ? labels[i] : "", NULL, true).x) + ui_px(UI_FOOTER_BUTTON_PAD_W);
        int first = 0, row = 0;
        while (first < nb) {
            int last = first;
            float line_w = s_footer.bw[first];
            while (last + 1 < nb && line_w + gap + s_footer.bw[last + 1] <= fit_w + 0.5f) {
                last++;
                line_w += gap + s_footer.bw[last];
            }
            float x = fit_right - line_w;
            if (x < x0) x = x0;
            for (int k = first; k <= last; k++) {
                s_footer.bx[k] = x;
                s_footer.brow[k] = row;
                x += s_footer.bw[k] + gap;
            }
            first = last + 1;
            row++;
        }
        s_footer.rows = row;
        s_footer.row_h = (float)row * h + (float)(row - 1) * gap;
        s_footer.buttons_x = x0;
        s_footer_fitted = true;
    } else {
        s_footer_fitted = false;
    }

    if (keys && *keys) {
        /* klávesový štítek a text: vlevo od tlačítek, když se vejdou na jeden řádek, jinak na vlastním řádku nad nimi */
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const float fs = ImGui::GetFontSize();
        const float text_w = (hint && *hint) ? ceilf(ImGui::CalcTextSize(hint, NULL, false).x) + gap : 0.0f;
        ImGui::PopFont();
        const float cap_h = floorf(fs + 2.0f * ui_px(UI_KEYCAP_PAD_Y));
        const float hint_w = ui_keycap_width(keys) + text_w;
        const bool beside = (n == 0) || (x0 + hint_w + ui_px(UI_GROUP_GAP) <= buttons_x);
        if (n == 0) {
            /* patička bez tlačítek: řádek má výšku nápovědy (text se zalamuje na šířku obsahu) */
            ui_hint_keycap(keys, hint);
            s_footer.row_h = ImGui::GetItemRectMax().y - s_footer.row_y;
        } else if (beside) {
            window->DC.CursorPos = ImVec2(x0, s_footer.row_y + floorf((h - cap_h) * 0.5f));
            ui_hint_keycap(keys, hint);
        } else {
            ui_hint_keycap(keys, hint);
            ui_gap(UI_ROW_GAP);
            s_footer.hint_y = s_footer.row_y;
            s_footer.row_y = window->DC.CursorPos.y;
        }
    } else if (hint && *hint) {
        /*
         * Nápověda nebo hláška: vlevo od tlačítek, jen když se tam vejde celá na
         * jeden řádek (svisle vystředěná na výšku tlačítka); jinak na vlastním
         * řádku nad tlačítky, zalomená na šířku obsahu - stejné pravidlo jako
         * u klávesového štítku. Dřív se zalamovala do místa vlevo od tlačítek,
         * zdola omezeného na šířku tlačítka: v úzkém modálu (Inline Assembler,
         * tři tlačítka) vznikl sloupec po slovech a text přetekl pod první
         * tlačítko (V5, S10 Z2).
         */
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const float fs = ImGui::GetFontSize();
        const float full_w = right - x0;
        const float one_line_w = ceilf(ImGui::CalcTextSize(hint, NULL, false).x);
        const bool beside = (n == 0) || (x0 + one_line_w + ui_px(UI_GROUP_GAP) <= buttons_x);
        if (beside) {
            const float wrap_w = (n > 0) ? one_line_w + 1.0f : full_w;
            const ImVec2 ts = ImGui::CalcTextSize(hint, NULL, false, wrap_w);
            float off_y = floorf((h - ts.y) * 0.5f);
            const float off_min = floorf((h - fs) * 0.5f);
            if (off_y < 0.0f || ts.y > fs * 1.5f) off_y = (off_min > 0.0f) ? off_min : 0.0f;
            window->DrawList->AddText(ImGui::GetFont(), fs, ImVec2(x0, s_footer.row_y + off_y), ui_col(hint_col), hint, NULL, wrap_w);
            if (off_y + ts.y > s_footer.row_h) s_footer.row_h = ceilf(off_y + ts.y);
        } else {
            const ImVec2 ts = ImGui::CalcTextSize(hint, NULL, false, full_w);
            window->DrawList->AddText(ImGui::GetFont(), fs, ImVec2(x0, s_footer.row_y), ui_col(hint_col), hint, NULL, full_w);
            s_footer.hint_y = s_footer.row_y;
            s_footer.row_y = s_footer.hint_y + ceilf(ts.y) + ui_px(UI_ROW_GAP);
        }
        ImGui::PopFont();
    }
}

void ui_dialog_footer_set_next_fit_width(float width_px)
{
    s_footer_next_fit_w = (width_px > 0.0f) ? width_px : 0.0f;
}

/** @brief Plochy hlášek naposledy otevřené patičky ui_dialog_footer_begin_messages() (nulová = vynechaná). */
static ImVec4 s_footer_msg_rects[UI_FOOTER_MESSAGES_MAX];

void ui_dialog_footer_begin_messages(const st_UI_FOOTER_MESSAGE *messages, int message_count, const char *const *labels, int count)
{
    for (int i = 0; i < UI_FOOTER_MESSAGES_MAX; i++) s_footer_msg_rects[i] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    /* linka, mezery a rozvržení tlačítek společné; hlášky pak posunou řadu tlačítek dolů */
    ui_form_footer_begin(NULL, UI_COL_TEXT_SECONDARY, labels, count, NULL);
    if (!s_footer.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (!messages || message_count < 0) message_count = 0;
    if (message_count > UI_FOOTER_MESSAGES_MAX) message_count = UI_FOOTER_MESSAGES_MAX;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float fs = ImGui::GetFontSize();
    const float full_w = s_footer.right - s_footer.x0;
    const float line_gap = ui_px(UI_FORM_HINT_GAP);
    float y = s_footer.row_y;
    int drawn = 0;
    for (int i = 0; i < message_count; i++) {
        const char *text = messages[i].text;
        if (!text || !*text) continue;
        ImU32 col = UI_COL_TEXT_SECONDARY;
        if (messages[i].tone == UI_FOOTER_TONE_WARN) col = UI_COL_AMBER;
        else if (messages[i].tone == UI_FOOTER_TONE_ERROR) col = UI_COL_RED_TEXT;
        if (drawn > 0) y += line_gap;
        const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false, full_w);
        window->DrawList->AddText(ImGui::GetFont(), fs, ImVec2(s_footer.x0, y), ui_col(col), text, NULL, full_w);
        s_footer_msg_rects[i] = ImVec4(s_footer.x0, y, s_footer.x0 + ceilf(ts.x), y + ceilf(ts.y));
        y += ceilf(ts.y);
        drawn++;
    }
    /* bez hlášky vyhrazený jeden řádek: dialog při objevení hlášky neposkočí o celý řádek */
    if (drawn == 0) y += fs;
    ImGui::PopFont();
    s_footer.hint_y = s_footer.row_y;
    s_footer.row_y = y + ui_px(UI_ROW_GAP);
}

ImVec4 ui_dialog_footer_message_rect(int index)
{
    if (index < 0 || index >= UI_FOOTER_MESSAGES_MAX) return ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    return s_footer_msg_rects[index];
}

bool ui_dialog_footer_left_button(const char *label, const char *icon)
{
    if (!s_footer.active || !label) return false;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    window->DC.CursorPos = ImVec2(s_footer.x0, s_footer.row_y);
    return ui_form_button_core(label, icon, UI_BUTTON_DEFAULT, ImVec2(0.0f, 0.0f), 0);
}

void ui_dialog_footer_begin(const char *hint, const char *const *labels, int count)
{
    ui_form_footer_begin(hint, UI_COL_TEXT_SECONDARY, labels, count, NULL);
}

void ui_dialog_footer_begin_keycap(const char *keys, const char *text, const char *const *labels, int count)
{
    ui_form_footer_begin(text, UI_COL_TEXT_SECONDARY, labels, count, (keys && *keys) ? keys : NULL);
}

void ui_dialog_footer_begin_error(const char *error, const char *const *labels, int count)
{
    ui_form_footer_begin(error, UI_COL_RED_TEXT, labels, count, NULL);
}

bool ui_dialog_footer_button(const char *label, en_UI_BUTTON kind)
{
    return ui_dialog_footer_button_ex(label, kind, kind == UI_BUTTON_PRIMARY || kind == UI_BUTTON_DANGER);
}

bool ui_dialog_footer_button_ex(const char *label, en_UI_BUTTON kind, bool takes_enter)
{
    if (!s_footer.active || !label) return false;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    const int i = s_footer.index++;
    IM_ASSERT(i < s_footer.count && "ui_dialog_footer_button: more buttons than labels given to ui_dialog_footer_begin");
    const float gap = ui_px(UI_ROW_GAP);
    /* tlačítko nad ohlášený počet (chyba volajícího) končí na pravém okraji */
    const bool planned = i < s_footer.count && i < UI_FORM_FOOTER_BUTTONS_MAX;
    float x = planned ? s_footer.bx[i] : s_footer.right - s_footer.btn_w;
    if (x < s_footer.x0) x = s_footer.x0;
    const float bw = planned ? s_footer.bw[i] : s_footer.btn_w;
    const float row_step = ui_px(UI_CONTROL_H) + gap;
    window->DC.CursorPos = ImVec2(x, s_footer.row_y + (planned ? (float)s_footer.brow[i] * row_step : 0.0f));

    bool pressed = ui_button_ex(label, kind, ImVec2(bw, 0.0f), 0);
    if (takes_enter && !pressed && ui_form_enter_for_primary(window->GetID(label))) pressed = true;
    return pressed;
}

void ui_modal_consume_keys(void)
{
    static const ImGuiKey keys[] = {ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Escape};
    for (ImGuiKey key : keys) {
        /* GetKeyData() vlastníka nezkoumá: zamyká se i klávesa, kterou už někdo zamkl */
        if (ImGui::GetKeyData(key)->Down) ImGui::SetKeyOwner(key, ImGuiKeyOwner_Any, ImGuiInputFlags_LockThisFrame);
    }
}

void ui_dialog_footer_end(void)
{
    if (!s_footer.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    s_footer.active = false;

    if (ui_form_text_owns_enter()) s_text_enter_frame = GImGui->FrameCount;

    /* řada patičky jako jedna položka toku: šířka obsahu, nejméně šířka tlačítek */
    const float gap = ui_px(UI_ROW_GAP);
    const float buttons_w = (s_footer.index > 0) ? (float)s_footer.index * s_footer.btn_w + (float)(s_footer.index - 1) * gap : 0.0f;
    float w = s_footer.right - s_footer.x0;
    /* tlačítka podle popisků nebo ve více řadách se do šířky obsahu vešla (ui_form_footer_begin()) */
    if (w < buttons_w && !s_footer_fitted) w = buttons_w;
    /* položka sahá od řádku nápovědy (je-li nad tlačítky) po spodní hranu řady tlačítek */
    window->DC.CursorPos = ImVec2(s_footer.x0, s_footer.hint_y);
    const ImRect bb(window->DC.CursorPos, ImVec2(s_footer.x0 + w, s_footer.row_y + s_footer.row_h));
    ImGui::ItemSize(bb.GetSize());
    ImGui::ItemAdd(bb, 0);

    ui_layout_pop();
    ImGui::PopID();
}
