/**
 * @file   ui_widgets.cpp
 * @brief  Sdílené prvky oken: pole cesty, rozbalovací pole, segmentový přepínač, posuvníky s hodnotou, číselné pole s kroky,
 *         záložky oddílů, ukazatel úrovně, přepínací tlačítko s ikonou, klávesový štítek, řádek seznamu,
 *         přepínací štítky, číselná pole hex a desítkově, informační řádek, tabulka se společným stylem.
 *
 * Popis rozhraní je v ui_widgets.h. Prvky se kreslí přes ImDrawList
 * z tokenů barev; vstup řeší ImGui::ButtonBehavior() a navigace ImGui
 * (fokus klávesnice kreslí ImGui::RenderNavCursor()).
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
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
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
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

/** @brief [test] Rám textové části naposledy kresleného pole cesty (x0, y0, x1, y1). */
static ImVec4 s_test_path_field(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Rám tlačítka naposledy kresleného pole cesty. */
static ImVec4 s_test_path_button(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Obdélník zkráceného textu naposledy kresleného pole cesty. */
static ImVec4 s_test_path_text(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Text poslední bubliny uikit (uw_tooltip_show()). */
static char s_test_tooltip[512];
/** @brief [test] Číslo snímku ImGui, ve kterém se ukázala s_test_tooltip; -1 = žádná. */
static int s_test_tooltip_frame = -1;

/* ================================================================
 * Pomocné funkce
 * ================================================================ */

/** @brief Je současná položka zakázaná (ImGui::BeginDisabled())? */
static bool uw_is_disabled(void)
{
    return (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
}

/** @brief Nastavil volající šířku příští položky (ImGui::SetNextItemWidth())? */
static bool uw_has_next_width(void)
{
    return (GImGui->NextItemData.HasFlags & ImGuiNextItemDataFlags_HasWidth) != 0;
}

/**
 * @brief Posun textu základního písma od horní hrany prvku výšky @p h (svislé vystředění).
 * @param h Výška prvku v pixelech.
 * @return (h - velikost písma) / 2, nejméně 0.
 */
static float uw_text_offset(float h)
{
    const float off = (h - ImGui::GetFontSize()) * 0.5f;
    return (off > 0.0f) ? off : 0.0f;
}

/**
 * @brief Má prvek fokus klávesnice a smí zpracovat klávesy (jeho okno má fokus, nic jiného není aktivní)?
 * @param id     ID prvku.
 * @param window Okno prvku.
 */
static bool uw_nav_focused(ImGuiID id, ImGuiWindow *window)
{
    const ImGuiContext &g = *GImGui;
    return g.NavId == id && g.NavWindow && g.NavWindow->RootWindow == window->RootWindow && (g.ActiveId == 0 || g.ActiveId == id);
}

/**
 * @brief Vykreslí text současným písmem; při přetečení ho zkrátí výpustkou.
 * @param dl    Seznam kreslení.
 * @param pos   Levý horní roh textu.
 * @param max_w Největší šířka v pixelech.
 * @param text  Text (celý řetězec).
 * @param col   Barva (už s průhledností stylu).
 * @return true = text se nevešel a byl zkrácen.
 */
static bool uw_render_text(ImDrawList *dl, ImVec2 pos, float max_w, const char *text, ImU32 col)
{
    if (!text || !*text) return false;
    if (max_w <= 0.0f) return true;
    const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
    pos = ImVec2(floorf(pos.x), floorf(pos.y));
    if (ts.x <= max_w + 0.5f) {
        dl->AddText(pos, col, text);
        return false;
    }
    /* RenderTextEllipsis() bere barvu ze stylu a násobí ji průhledností stylu: předat barvu bez ní */
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 1.0f);
    ImGui::RenderTextEllipsis(dl, pos, ImVec2(pos.x + max_w, pos.y + ts.y), pos.x + max_w, text, NULL, &ts);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    return true;
}

/** @brief Podíl šířky zalomení, od kterého se řádek bubliny bere jako ručně zalomený odstavec (ui_tooltip_reflow()). */
#define UW_TOOLTIP_REFLOW_RATIO 0.6f

/**
 * @brief true = bajt je první bajt znaku, kterým věta nebo položka končí (konec řádku pak není měkký zlom).
 * @param end Ukazatel ZA poslední znak řádku; @p begin je začátek řádku.
 */
static bool uw_line_ends_sentence(const char *begin, const char *end)
{
    while (end > begin && (end[-1] == ' ' || end[-1] == '\t')) end--;
    if (end == begin) return true;
    const char c = end[-1];
    if (c == '.' || c == ':' || c == ';' || c == '!' || c == '?' || c == ')') return true;
    /* ideografická tečka U+3002 a plnoširoké ! ? : (UTF-8 E3 80 82, EF BC 81, EF BC 9F, EF BC 9A) */
    if (end - begin >= 3) {
        const unsigned char *u = (const unsigned char *)end - 3;
        if (u[0] == 0xE3 && u[1] == 0x80 && u[2] == 0x82) return true;
        if (u[0] == 0xEF && u[1] == 0xBC && (u[2] == 0x81 || u[2] == 0x9F || u[2] == 0x9A)) return true;
    }
    return false;
}

/** @brief true = řádek začíná jako položka výčtu ("- ", "* ", číslo s tečkou) nebo je prázdný. */
static bool uw_line_starts_item(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '\0' || *s == '\n') return true;
    if ((*s == '-' || *s == '*') && s[1] == ' ') return true;
    if (*s >= '0' && *s <= '9') {
        while (*s >= '0' && *s <= '9') s++;
        if (*s == '.' || *s == ')') return true;
    }
    return false;
}

size_t ui_tooltip_reflow(const char *text, float wrap_w, char *out, size_t out_size)
{
    if (!out || out_size == 0) return 0;
    out[0] = '\0';
    if (!text) return 0;
    size_t n = 0;
    const char *line = text;
    while (*line) {
        const char *eol = strchr(line, '\n');
        const size_t len = eol ? (size_t)(eol - line) : strlen(line);
        if (n + len + 2 >= out_size) {
            /* nevejde se: zbytek beze změny, zkrácený na velikost bufferu */
            snprintf(out + n, out_size - n, "%s", line);
            return strlen(out);
        }
        memcpy(out + n, line, len);
        n += len;
        if (!eol) break;
        const char *next = eol + 1;
        /* měkký zlom: dlouhý řádek uprostřed věty, za kterým nenásleduje položka výčtu ani prázdný řádek */
        const bool soft = wrap_w > 0.0f && len > 0 && !uw_line_ends_sentence(line, eol) && !uw_line_starts_item(next) &&
                          ImGui::CalcTextSize(line, eol, false).x > wrap_w * UW_TOOLTIP_REFLOW_RATIO;
        if (soft) {
            /* mezi znaky písem bez mezer (od U+3000, UTF-8 od bajtu E3) se mezera nevkládá */
            const bool cjk = (unsigned char)next[0] >= 0xE3 && len >= 3 && (unsigned char)eol[-3] >= 0xE3;
            if (!cjk && eol[-1] != ' ') out[n++] = ' ';
        } else {
            out[n++] = '\n';
        }
        line = next;
    }
    out[n] = '\0';
    return n;
}

/**
 * @brief Tooltip s textem zalomeným na UI_TOOLTIP_WRAP (bez testu ukazatele myši).
 *
 * Ruční konce řádků uvnitř vět (texty psané pro bublinu bez zalamování)
 * se před kreslením spojí (ui_tooltip_reflow()), jinak by se dlouhý řádek
 * zalomil a za ním zůstal krátký zbytek. Zkratky ukazuje podle platformy
 * (ui_shortcut_text()).
 *
 * @param text Text.
 */
static void uw_tooltip_show(const char *text)
{
    if (!text || !*text) return;
    /* písmo a zalamování se vyjmou před EndTooltip() (UiTooltipScope): okno bubliny jinak končí
     * s písmem navíc (kontrola ImGui "Missing PopFont()") a po něm by se vyjmulo písmo volajícího */
    UiTooltipScope tip;
    if (!tip) return;
    const std::string shown = ui_shortcut_text(text);
    snprintf(s_test_tooltip, sizeof(s_test_tooltip), "%s", shown.c_str());
    s_test_tooltip_frame = ImGui::GetFrameCount();
    static char s_flow[2048];
    const float wrap_w = ui_px(UI_TOOLTIP_WRAP) - ImGui::GetCursorPosX();
    ui_tooltip_reflow(shown.c_str(), wrap_w, s_flow, sizeof(s_flow));
    ImGui::TextUnformatted(s_flow);
}

void ui_tooltip_show(const char *text)
{
    uw_tooltip_show(text);
}

void ui_tooltip_next_at(float x, float y)
{
    /* BeginTooltip() nastavuje polohu u ukazatele jen tehdy, když ji volající nenastavil sám */
    ImGui::SetNextWindowPos(ImVec2(floorf(x), floorf(y)), ImGuiCond_Always);
}

void ui_tooltip_showf(const char *fmt, ...)
{
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    ImFormatStringV(buf, sizeof(buf), fmt, args);
    va_end(args);
    uw_tooltip_show(buf);
}

void ui_tooltipf(const char *fmt, ...)
{
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    ImFormatStringV(buf, sizeof(buf), fmt, args);
    va_end(args);
    ui_tooltip(buf);
}

/** @brief ID pole pro psaní, do kterého uživatel od posledního pohybu myši psal (bublina ui_tooltip() se skrývá); 0 = žádné. */
static ImGuiID s_tip_typing_id = 0;

void ui_tooltip(const char *text)
{
    if (!text || !*text) return;
    ImGuiHoveredFlags flags = ImGuiHoveredFlags_ForTooltip;
    /* pole pro psaní: bublina jen pod myší. ImGui jinak bere prvek s fokusem klávesnice
     * za "hovered" a bublina pole (např. HEX v hledání Memory Browseru) visela po celou
     * dobu psaní nad sousedními prvky, i když myš stála jinde */
    const ImGuiContext &g = *GImGui;
    if (g.LastItemData.ItemFlags & ImGuiItemFlags_Inputable) flags |= ImGuiHoveredFlags_NoNavOverride;
    /* do pole se právě píše: bublina zmizí a vrátí se, až se nad polem pohne myš (zkoušky myší K2: bublina
     * pole adresy výpisu ležela při psaní přes první řádek výpisu, myš po kliknutí do pole stála na místě).
     * Platí i pro pole uzavřené ve skupině (ImGui::EndGroup() hlásí ID aktivního prvku skupiny). */
    const ImGuiID id = g.LastItemData.ID;
    if (id != 0 && g.ActiveId == id && g.InputTextState.ID == id) {
        if (ImGui::IsItemEdited() || g.IO.InputQueueCharacters.Size > 0) s_tip_typing_id = id;
        else if ((g.IO.MouseDelta.x != 0.0f || g.IO.MouseDelta.y != 0.0f) && s_tip_typing_id == id) s_tip_typing_id = 0;
        if (s_tip_typing_id == id) return;
    } else if (id != 0 && s_tip_typing_id == id) {
        s_tip_typing_id = 0;
    }
    if (ImGui::IsItemHovered(flags)) uw_tooltip_show(text);
}

float ui_help_marker_width(void)
{
    return ui_px(UI_ROW_GAP) + ui_px(UI_ICON_SIZE);
}

void ui_help_marker(const char *text)
{
    if (!text || !*text) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    const float h = ui_px(UI_CONTROL_H);
    const float side = ui_px(UI_ICON_SIZE);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + side, pos.y + h));
    /* účaří jako u prvku výšky UI_CONTROL_H, aby značka řádek nezvýšila ani neposunula */
    ImGui::ItemSize(bb.GetSize(), uw_text_offset(h));
    if (!ImGui::ItemAdd(bb, 0)) return;
    const ImU32 col = ui_col(UI_COL_TEXT_SECONDARY);
    if (!ui_draw_icon(window->DrawList, ImVec2(pos.x, floorf(pos.y + (h - side) * 0.5f)), side, ICON_LC_CIRCLE_HELP, col)) {
        /* bez písma ikon: text, oříznutý na šířku značky se nekreslí přes sousední prvek */
        const ImVec2 ts = ImGui::CalcTextSize("?", NULL, false);
        window->DrawList->AddText(ImVec2(floorf(pos.x + (side - ts.x) * 0.5f), floorf(pos.y + (h - ts.y) * 0.5f)), col, "?");
    }
    ui_tooltip(text);
}

/* ================================================================
 * Pole cesty
 * ================================================================ */

/**
 * @brief Jádro pole cesty (ui_path_field(), ui_path_field_readonly()).
 * @param id             Řetězec pro ID prvku.
 * @param buf            Buffer s cestou; u pole jen pro čtení se nemění.
 * @param buf_size       Velikost bufferu v bajtech.
 * @param placeholder    Zástupný text; NULL = žádný.
 * @param browse_clicked Výstup stisku tlačítka; NULL = pole bez tlačítka.
 * @param readonly       true = text nejde změnit.
 * @return true = uživatel změnil text.
 */
static bool uw_path_field(const char *id, char *buf, int buf_size, const char *placeholder, bool *browse_clicked, bool readonly)
{
    if (browse_clicked) *browse_clicked = false;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id || !buf || buf_size <= 0) return false;
    ImGuiContext &g = *GImGui;

    const float total_w = floorf(ImGui::CalcItemWidth());
    g.NextItemData.ClearFlags();
    const float h = ui_px(UI_CONTROL_H);
    const float rounding = ui_px(UI_RADIUS_CONTROL);
    const float bw = ui_border_px();
    const bool has_button = browse_clicked != NULL;

    const char *browse = _L("Browse...");
    const float btn_w = has_button ? ceilf(ImGui::CalcTextSize(browse, NULL, true).x) + 2.0f * ui_px(UI_BUTTON_PAD_X) : 0.0f;
    float field_w = total_w - btn_w;
    const float field_min = ui_px(UI_PATH_FIELD_MIN_W);
    if (field_w < field_min) field_w = field_min;

    const ImVec2 pos = window->DC.CursorPos;
    const ImRect field_bb(pos, ImVec2(pos.x + field_w, pos.y + h));
    const ImRect total_bb(pos, ImVec2(pos.x + field_w + btn_w, pos.y + h));
    ImDrawList *dl = window->DrawList;

    ImGui::BeginGroup();
    ImGui::PushID(id);
    ui_layout_push();
    const float pad_x = ImGui::GetStyle().FramePadding.x;
    const ImGuiID input_id = window->GetID("##path");

    /* hodnota neproporcionálním písmem, zástupný text základním */
    const bool empty = buf[0] == '\0';
    const char *shown = empty ? (placeholder ? placeholder : "") : buf;
    ImFont *font = empty ? ui_font_text() : ui_font_mono();
    if (font) ImGui::PushFont(font, 0.0f);

    /* mimo úpravu se text, který se nevejde, kreslí zkrácený: pole ho kreslí průhledně a přes něj jde text s výpustkou */
    const float inner_w = field_w - 2.0f * pad_x;
    const bool will_edit = g.ActiveId == input_id || g.NavActivateId == input_id ||
                           (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && field_bb.Contains(g.IO.MousePos));
    const bool truncate = !will_edit && *shown && ImGui::CalcTextSize(shown, NULL, false).x > inner_w + 0.5f;

    /* pole kreslí rám se všemi rohy zaoblenými: výřezy u tlačítka se předem vyplní barvou pole */
    if (has_button) dl->AddRectFilled(ImVec2(field_bb.Max.x - rounding, field_bb.Min.y), field_bb.Max, ImGui::GetColorU32(ImGuiCol_FrameBg));

    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, rounding);
    if (truncate) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    }
    ImGui::SetNextItemWidth(field_w);
    const bool changed = ImGui::InputTextWithHint("##path", placeholder ? placeholder : "", buf, (size_t)buf_size,
                                                  readonly ? ImGuiInputTextFlags_ReadOnly : ImGuiInputTextFlags_None);
    const bool field_hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
    if (truncate) ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);

    s_test_path_text = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    if (truncate && g.ActiveId != input_id) {
        const ImVec2 text_pos(field_bb.Min.x + pad_x, field_bb.Min.y + uw_text_offset(h));
        uw_render_text(dl, text_pos, inner_w, shown, ImGui::GetColorU32(empty ? ImGuiCol_TextDisabled : ImGuiCol_Text));
        s_test_path_text = ImVec4(floorf(text_pos.x), floorf(text_pos.y), floorf(text_pos.x) + inner_w, floorf(text_pos.y) + ImGui::GetFontSize());
        if (field_hovered) uw_tooltip_show(shown);
    }
    if (font) ImGui::PopFont();

    ImRect button_bb(field_bb.Max.x, field_bb.Min.y, field_bb.Max.x, field_bb.Min.y);
    if (has_button) {
        ImGui::SameLine(0.0f, 0.0f);
        *browse_clicked = ui_button_ex(browse, UI_BUTTON_DEFAULT, ImVec2(btn_w, h), ImDrawFlags_RoundCornersRight);
        button_bb = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    }
    /* společný okraj přes pole i tlačítko */
    dl->AddRect(total_bb.Min, total_bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, bw);

    ui_layout_pop();
    ImGui::PopID();
    ImGui::EndGroup();

    s_test_path_field = ImVec4(field_bb.Min.x, field_bb.Min.y, field_bb.Max.x, field_bb.Max.y);
    s_test_path_button = ImVec4(button_bb.Min.x, button_bb.Min.y, button_bb.Max.x, button_bb.Max.y);
    return changed;
}

bool ui_path_field(const char *id, char *buf, int buf_size, const char *placeholder, bool *browse_clicked)
{
    return uw_path_field(id, buf, buf_size, placeholder, browse_clicked, false);
}

void ui_path_field_readonly(const char *id, const char *text, const char *placeholder, bool *browse_clicked)
{
    if (browse_clicked) *browse_clicked = false;
    if (!text) return;
    /* pole jen pro čtení do bufferu nezapisuje */
    uw_path_field(id, const_cast<char *>(text), (int)strlen(text) + 1, placeholder, browse_clicked, true);
}

void ui_widgets_test_path_rects(ImVec4 *field, ImVec4 *button, ImVec4 *text)
{
    if (field) *field = s_test_path_field;
    if (button) *button = s_test_path_button;
    if (text) *text = s_test_path_text;
}

/* ================================================================
 * Rozbalovací pole
 * ================================================================ */

bool ui_combo_begin(const char *id, const char *preview)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id) return false;

    const float w = floorf(ImGui::CalcItemWidth());
    const float h = ui_px(UI_CONTROL_H);
    const ImVec2 pos = window->DC.CursorPos;
    ImDrawList *dl = window->DrawList;
    /* barvy teď: po otevření rolety je současným oknem roleta */
    const ImU32 col_text = ui_col(UI_COL_TEXT);
    const ImU32 col_chevron = ui_col(UI_COL_TEXT_SECONDARY);

    /* ID bez viditelného popisku */
    char name[128];
    ImFormatString(name, sizeof(name), "%s%s", (id[0] == '#' && id[1] == '#') ? "" : "##", id);

    ui_layout_push();
    const float pad_x = ImGui::GetStyle().FramePadding.x;
    ImGui::SetNextItemWidth(w);
    /* rám, chování a roletu dělá ImGui; náhled a šipku kreslí obal */
    const bool open = ImGui::BeginCombo(name, "", ImGuiComboFlags_NoArrowButton);

    const float chevron = ui_px(UI_COMBO_CHEVRON);
    const ImVec2 chevron_pos(pos.x + w - pad_x - chevron, floorf(pos.y + (h - chevron) * 0.5f));
    if (!ui_draw_icon(dl, chevron_pos, chevron, ICON_LC_CHEVRON_DOWN, col_chevron)) {
        /* bez písma ikon: šipka ImGui */
        ImGui::RenderArrow(dl, ImVec2(chevron_pos.x, pos.y + uw_text_offset(h)), col_chevron, ImGuiDir_Down, chevron / ImGui::GetFontSize());
    }
    const float text_max = chevron_pos.x - ui_px(UI_ROW_GAP) - (pos.x + pad_x);
    uw_render_text(dl, ImVec2(pos.x + pad_x, pos.y + uw_text_offset(h)), text_max, preview, col_text);

    if (!open) ui_layout_pop();
    return open;
}

void ui_combo_end(void)
{
    ImGui::EndCombo();
    ui_layout_pop();
}

bool ui_combo(const char *id, int *value, const char *const *items, int count)
{
    if (!value || !items) return false;
    const int cur = *value;
    const char *preview = (cur >= 0 && cur < count && items[cur]) ? items[cur] : "";
    bool changed = false;
    if (ui_combo_begin(id, preview)) {
        for (int i = 0; i < count; i++) {
            const bool selected = (i == cur);
            ImGui::PushID(i);
            if (ImGui::Selectable(items[i] ? items[i] : "", selected) && !selected) {
                *value = i;
                changed = true;
            }
            ImGui::PopID();
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ui_combo_end();
    }
    return changed;
}

float ui_combo_fit_width(const char *const *items, int count)
{
    float w = 0.0f;
    if (items) {
        for (int i = 0; i < count; i++) {
            if (!items[i]) continue;
            const float t = ImGui::CalcTextSize(items[i], NULL, true).x;
            if (t > w) w = t;
        }
    }
    return ceilf(w) + 2.0f * ui_px(UI_CONTROL_PAD_X) + ui_px(UI_ROW_GAP) + ui_px(UI_COMBO_CHEVRON) + 1.0f;
}

float ui_segmented_fit_width(const char *const *labels, int count)
{
    float w = 0.0f;
    if (labels) {
        for (int i = 0; i < count; i++) {
            if (!labels[i]) continue;
            const float t = ImGui::CalcTextSize(labels[i], NULL, false).x;
            if (t > w) w = t;
        }
    }
    return (float)((count > 0) ? count : 0) * (ceilf(w) + 2.0f * ui_px(UI_BUTTON_PAD_X) + 1.0f);
}

float ui_path_field_fit_width(const char *placeholder)
{
    const float text = placeholder ? ImGui::CalcTextSize(placeholder, NULL, false).x : 0.0f;
    const float btn = ceilf(ImGui::CalcTextSize(_L("Browse..."), NULL, true).x) + 2.0f * ui_px(UI_BUTTON_PAD_X);
    return ceilf(text) + 2.0f * ui_px(UI_CONTROL_PAD_X) + 1.0f + btn;
}

/* ================================================================
 * Segmentový přepínač
 * ================================================================ */

bool ui_segmented(const char *id_str, const char *const *labels, int count, int *value)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !labels || !value || count < 1) return false;
    IM_ASSERT(count <= UI_SEGMENT_MAX && "ui_segmented: too many segments");
    if (count > UI_SEGMENT_MAX) count = UI_SEGMENT_MAX;
    ImGuiContext &g = *GImGui;
    const ImGuiID id = window->GetID(id_str);

    const float h = ui_px(UI_CONTROL_H);
    const float pad = ui_px(UI_BUTTON_PAD_X);
    float text_w[UI_SEGMENT_MAX];
    float max_w = 0.0f;
    for (int i = 0; i < count; i++) {
        text_w[i] = ImGui::CalcTextSize(labels[i] ? labels[i] : "", NULL, false).x;
        if (text_w[i] > max_w) max_w = text_w[i];
    }
    /* šířka: daná volajícím, jinak podle nejširšího popisku */
    float total = uw_has_next_width() ? floorf(ImGui::CalcItemWidth()) : (float)count * (ceilf(max_w) + 2.0f * pad);
    if (total < (float)count) total = (float)count;

    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + total, pos.y + h));
    ImGui::ItemSize(bb.GetSize(), uw_text_offset(h));
    if (!ImGui::ItemAdd(bb, id)) return false;

    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    const bool disabled = uw_is_disabled();

    const float seg_w = total / (float)count;
    int cur = *value;
    if (cur < 0) cur = -1; /* žádný segment není zvolený */
    if (cur > count - 1) cur = count - 1;
    int next = cur;
    int hot = -1; /* segment pod ukazatelem myši */
    if (hovered || held) {
        hot = (int)floorf((g.IO.MousePos.x - bb.Min.x) / seg_w);
        if (hot < 0) hot = 0;
        if (hot > count - 1) hot = count - 1;
    }

    if (!disabled) {
        if (pressed) {
            /* klávesnice (mezerník, Enter) přejde na další volbu, myš zvolí segment pod ukazatelem */
            const bool by_nav = g.NavActivateId == id || g.NavActivatePressedId == id;
            if (by_nav) next = (cur + 1) % count;
            else if (hot >= 0) next = hot;
        }
        if (uw_nav_focused(id, window)) {
            /* vodorovné šipky patří při fokusu přepínači (navigace je příští snímek nedostane) */
            ImGui::SetKeyOwner(ImGuiKey_LeftArrow, id);
            ImGui::SetKeyOwner(ImGuiKey_RightArrow, id);
            bool key = false;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, id)) {
                if (next > 0) next--;
                key = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, id)) {
                if (next < count - 1) next++;
                key = true;
            }
            if (key) ImGui::SetNavCursorVisible(true);
        }
    }
    const bool changed = next != cur;
    if (changed) {
        *value = next;
        cur = next;
        ImGui::MarkItemEdited(id);
    }

    const float rounding = ui_px(UI_RADIUS_CONTROL);
    const float bw = ui_border_px();
    const float line_w = ui_px(UI_ACCENT_LINE_W);
    const float text_y = floorf(bb.Min.y + uw_text_offset(h));
    ImDrawList *dl = window->DrawList;
    ImGui::RenderNavCursor(bb, id);
    for (int i = 0; i < count; i++) {
        const float x0 = (i == 0) ? bb.Min.x : floorf(bb.Min.x + seg_w * (float)i);
        const float x1 = (i == count - 1) ? bb.Max.x : floorf(bb.Min.x + seg_w * (float)(i + 1));
        const ImRect seg(ImVec2(x0, bb.Min.y), ImVec2(x1, bb.Max.y));
        const ImDrawFlags corners = ((i == 0) ? ImDrawFlags_RoundCornersLeft : 0) | ((i == count - 1) ? ImDrawFlags_RoundCornersRight : 0);
        const ImDrawFlags fill_flags = corners ? corners : ImDrawFlags_RoundCornersNone;
        const bool selected = (i == cur);
        if (selected) {
            dl->AddRectFilled(seg.Min, seg.Max, ui_col(UI_COL_SELECTED), rounding, fill_flags);
            /* akcentní linka dole; u krajních segmentů uhne zaoblení */
            const float lx0 = seg.Min.x + ((i == 0) ? rounding : 0.0f);
            const float lx1 = seg.Max.x - ((i == count - 1) ? rounding : 0.0f);
            dl->AddRectFilled(ImVec2(lx0, seg.Max.y - bw - line_w), ImVec2(lx1, seg.Max.y - bw), ui_col(UI_COL_ACCENT));
        } else if (!disabled && i == hot) {
            dl->AddRectFilled(seg.Min, seg.Max, ui_col(held ? UI_COL_PRESSED : UI_COL_RAISED), rounding, fill_flags);
        }
        if (i > 0) dl->AddRectFilled(ImVec2(seg.Min.x, seg.Min.y + bw), ImVec2(seg.Min.x + bw, seg.Max.y - bw), ui_col(UI_COL_BORDER_STRONG));

        const char *label = labels[i] ? labels[i] : "";
        float inner = seg.GetWidth() - 2.0f * pad;
        if (inner < text_w[i]) inner = seg.GetWidth() - 2.0f * bw; /* úzký segment: text až k okrajům */
        const float shown_w = (text_w[i] < inner) ? text_w[i] : inner;
        const float tx = seg.Min.x + (seg.GetWidth() - shown_w) * 0.5f;
        uw_render_text(dl, ImVec2(tx, text_y), inner, label, ui_col(selected ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY));
    }
    dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, bw);
    return changed;
}

/* ================================================================
 * Posuvník s hodnotou
 * ================================================================ */

/**
 * @brief Popis posuvníku pro uw_slider_core().
 *
 * Invarianty: `max > min`; `fmt` je NULL právě u celočíselného posuvníku;
 * `key_step > 0`; `step >= 0`.
 */
struct st_UW_SLIDER {
    float min;        /**< nejmenší hodnota */
    float max;        /**< největší hodnota */
    float key_step;   /**< krok šipek vlevo a vpravo */
    const char *fmt;  /**< formát hodnoty (jeden argument double); NULL = celé číslo "%d" */
    bool has_reset;   /**< dvojklik nastaví `reset` */
    float reset;      /**< hodnota po dvojkliku */
    bool has_mark;    /**< na drážce je značka na hodnotě `mark` */
    float mark;       /**< hodnota značky */
    float snap;       /**< pásmo přichycení tažení ke značce na každou stranu; 0 = bez přichycení */
    float step;       /**< krok hodnoty počítaný od `min` (platí i pro šipky místo `key_step`); 0 = bez kroku */
};

/** @brief ID posuvníku, který po dvojkliku drží hodnotu reset do puštění tlačítka myši; 0 = žádný. */
static ImGuiID s_slider_reset_hold = 0;
/** @brief Nejmenší šířka pole hodnoty pro příští posuvník (ui_slider_set_next_value_width()); 0 = nenastaveno. */
static float s_slider_next_value_w = 0.0f;
/** @brief ID posuvníku, do jehož pole hodnoty uživatel právě píše; 0 = žádný. */
static ImGuiID s_slider_edit_id = 0;
/** @brief Číslo snímku, ve kterém bylo pole hodnoty posuvníku s_slider_edit_id naposledy aktivní. */
static int s_slider_edit_frame = -1;
/** @brief Rozepsaný text pole hodnoty posuvníku s_slider_edit_id. */
static char s_slider_edit_text[32] = "";
/** @brief [test] Pásmo drážky naposledy kresleného posuvníku. */
static ImVec4 s_test_slider_track(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Pole hodnoty naposledy kresleného posuvníku. */
static ImVec4 s_test_slider_box(0.0f, 0.0f, 0.0f, 0.0f);

/**
 * @brief Text hodnoty posuvníku.
 * @param buf Výstupní buffer.
 * @param n   Velikost bufferu.
 * @param s   Popis posuvníku.
 * @param v   Hodnota.
 */
static void uw_slider_text(char *buf, size_t n, const st_UW_SLIDER *s, float v)
{
    if (s->fmt) snprintf(buf, n, s->fmt, (double)v);
    else snprintf(buf, n, "%d", (int)floorf(v + 0.5f));
}

/**
 * @brief Hodnota posuvníku s krokem.
 * @param s Popis posuvníku (`step > 0`).
 * @param n Pořadí kroku od minima.
 * @return `min + n * step`; počítá se v double, aby se chyba násobením nehromadila.
 */
static float uw_slider_at_step(const st_UW_SLIDER *s, double n)
{
    return (float)((double)s->min + n * (double)s->step);
}

/**
 * @brief Zaokrouhlí hodnotu na to, co posuvník zobrazuje.
 *
 * Celočíselný posuvník na celé číslo, desetinný na přesnost formátu
 * (hodnota se zformátuje a přečte zpět; když text nezačíná číslem, zůstane
 * hodnota nezaokrouhlená). S krokem na nejbližší `min + n * step`; `max`
 * platí vždy, i když na krok nevychází. Výsledek je v mezích rozsahu.
 *
 * @param s Popis posuvníku.
 * @param v Hodnota.
 * @return Zaokrouhlená hodnota.
 */
static float uw_slider_round(const st_UW_SLIDER *s, float v)
{
    if (s->step > 0.0f) {
        const float raw = v;
        v = uw_slider_at_step(s, floor(((double)raw - s->min) / s->step + 0.5));
        if (fabsf(s->max - raw) < fabsf(v - raw)) v = s->max;
    } else if (!s->fmt) {
        v = floorf(v + 0.5f);
    } else {
        char text[48];
        snprintf(text, sizeof(text), s->fmt, (double)v);
        char *end = NULL;
        const double parsed = strtod(text, &end);
        if (end != text) v = (float)parsed;
    }
    if (v < s->min) v = s->min;
    if (v > s->max) v = s->max;
    return v;
}

/**
 * @brief Hodnota po stisku šipky.
 *
 * S krokem nejbližší násobek ve směru šipky, i když @p v na krok nevychází
 * (maximum mimo krok, hodnota od aplikace); jinak posun o `key_step`.
 *
 * @param s   Popis posuvníku.
 * @param v   Současná hodnota.
 * @param dir -1 = vlevo, 1 = vpravo.
 * @return Nová hodnota v mezích rozsahu.
 */
static float uw_slider_key(const st_UW_SLIDER *s, float v, int dir)
{
    if (!(s->step > 0.0f)) return uw_slider_round(s, v + (float)dir * s->key_step);
    /* tolerance: hodnota na kroku se nesmí zaokrouhlením počítat jako těsně vedle něj */
    const double n = ((double)v - s->min) / s->step;
    const float nv = uw_slider_at_step(s, dir < 0 ? ceil(n - 1e-3) - 1.0 : floor(n + 1e-3) + 1.0);
    return nv < s->min ? s->min : (nv > s->max ? s->max : nv);
}

/**
 * @brief Krok šipek desetinného posuvníku: jednotka posledního místa formátu.
 * @param fmt Formát printf, např. "%.1f dB".
 * @return 10^-přesnost; 1, když formát přesnost neuvádí.
 */
static float uw_slider_fmt_step(const char *fmt)
{
    const char *p = fmt ? strchr(fmt, '%') : NULL;
    while (p && p[1] == '%') p = strchr(p + 2, '%');
    if (!p) return 1.0f;
    p++;
    while (*p && *p != '.' && !((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))) p++;
    if (*p != '.') return 1.0f;
    int prec = atoi(p + 1);
    if (prec < 0) prec = 0;
    if (prec > 6) prec = 6;
    float step = 1.0f;
    for (int i = 0; i < prec; i++) step *= 0.1f;
    return step;
}

/**
 * @brief Textové pole na místě pole hodnoty posuvníku (zápis hodnoty číslem).
 *
 * Pole sdílí ID s posuvníkem (ImGui::TempInputText()), takže fokus i stav
 * aktivního prvku zůstávají posuvníku. Píše se do s_slider_edit_text.
 * Rozvržení okna ani poslední položka se voláním nemění.
 *
 * @param window Okno posuvníku.
 * @param id     ID posuvníku.
 * @param box    Rám pole hodnoty.
 * @param init   true = první snímek zápisu: pole převezme aktivitu a označí celý text.
 * @return true = pole je po volání aktivní (uživatel dál píše); false = zápis skončil.
 * @pre Při init = false je pole aktivní (ImGui::TempInputIsActive(id)).
 */
static bool uw_slider_edit_input(ImGuiWindow *window, ImGuiID id, const ImRect &box, bool init)
{
    ImGuiContext &g = *GImGui;
    /* InputText volá ItemSize(): rozvržení okna a poslední položku (posuvník) vrátit */
    const ImGuiLastItemData item_backup = g.LastItemData;
    const ImVec2 cursor_pos = window->DC.CursorPos;
    const ImVec2 cursor_pos_prev_line = window->DC.CursorPosPrevLine;
    const ImVec2 cursor_max_pos = window->DC.CursorMaxPos;
    const ImVec2 ideal_max_pos = window->DC.IdealMaxPos;
    const ImVec2 curr_line_size = window->DC.CurrLineSize;
    const ImVec2 prev_line_size = window->DC.PrevLineSize;
    const float curr_line_text_base = window->DC.CurrLineTextBaseOffset;
    const float prev_line_text_base = window->DC.PrevLineTextBaseOffset;
    const bool is_same_line = window->DC.IsSameLine;
    const bool is_set_pos = window->DC.IsSetPos;

    /* První snímek: InputText se sám aktivuje jen klikem uvnitř svého rámu nebo aktivací z navigace.
     * Zápis začíná i Ctrl+klikem na drážku (mimo rám), proto se pro toto jedno volání ohlásí aktivace
     * z navigace s předností zápisu; hodnoty navigace se hned vrátí. */
    const ImGuiID nav_activate_id = g.NavActivateId;
    const ImGuiActivateFlags nav_activate_flags = g.NavActivateFlags;
    if (init) {
        g.NavActivateId = id;
        g.NavActivateFlags = ImGuiActivateFlags_PreferInput;
    }

    const float h = box.GetHeight();
    {
        UiMonoFontScope mono;
        float pad_y = floorf((h - ImGui::GetFontSize()) * 0.5f);
        if (pad_y < 0.0f) pad_y = 0.0f;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ui_px(UI_CONTROL_PAD_X), pad_y));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ui_px(UI_RADIUS_CONTROL));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        /* prázdný popisek pod ID posuvníku dá textovému poli totéž ID a nic nekreslí vedle rámu */
        ImGui::PushOverrideID(id);
        /* EnterReturnsTrue: Enter patří poli (potvrdí hodnotu), hlavní tlačítko dialogu ho nedostane
         * (ui_form.cpp, ui_form_text_owns_enter()) */
        ImGui::TempInputText(box, id, "", s_slider_edit_text, (int)sizeof(s_slider_edit_text),
                             ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll |
                                 ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopID();
        ImGui::PopStyleVar(3);
    }
    window->DrawList->AddRect(box.Min, box.Max, ui_col(UI_COL_ACCENT), ui_px(UI_RADIUS_CONTROL), ui_border_px());

    g.NavActivateId = nav_activate_id;
    g.NavActivateFlags = nav_activate_flags;
    window->DC.CursorPos = cursor_pos;
    window->DC.CursorPosPrevLine = cursor_pos_prev_line;
    window->DC.CursorMaxPos = cursor_max_pos;
    window->DC.IdealMaxPos = ideal_max_pos;
    window->DC.CurrLineSize = curr_line_size;
    window->DC.PrevLineSize = prev_line_size;
    window->DC.CurrLineTextBaseOffset = curr_line_text_base;
    window->DC.PrevLineTextBaseOffset = prev_line_text_base;
    window->DC.IsSameLine = is_same_line;
    window->DC.IsSetPos = is_set_pos;
    g.LastItemData = item_backup;
    return ImGui::TempInputIsActive(id);
}

/**
 * @brief Společné jádro posuvníků s hodnotou v poli vpravo.
 *
 * Chování a vzhled popisují ui_slider_int() a ui_slider_float_mark().
 *
 * @param id_str Řetězec pro ID prvku.
 * @param value  Hodnota; mění se jen zásahem uživatele.
 * @param s      Popis posuvníku.
 * @return true = hodnota se změnila.
 */
static bool uw_slider_core(const char *id_str, float *value, const st_UW_SLIDER *s)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImGuiContext &g = *GImGui;
    const ImGuiID id = window->GetID(id_str);

    const float h = ui_px(UI_CONTROL_H);
    const float knob_r = ui_px(UI_SLIDER_KNOB_R);
    const float gap = ui_px(UI_SLIDER_VALUE_GAP);
    const float pad_x = ui_px(UI_CONTROL_PAD_X);

    /* pole hodnoty podle nejširší hodnoty rozsahu, neproporcionálním písmem */
    char text[48];
    float box_w = 0.0f;
    {
        UiMonoFontScope mono;
        uw_slider_text(text, sizeof(text), s, s->min);
        box_w = ImGui::CalcTextSize(text).x;
        uw_slider_text(text, sizeof(text), s, s->max);
        box_w = ImMax(box_w, ImGui::CalcTextSize(text).x);
        if (s->has_reset) {
            uw_slider_text(text, sizeof(text), s, s->reset);
            box_w = ImMax(box_w, ImGui::CalcTextSize(text).x);
        }
        box_w = ceilf(box_w) + 2.0f * pad_x;
    }
    const float box_min = ui_px(UI_SLIDER_VALUE_MIN_W);
    if (box_w < box_min) box_w = box_min;
    /* šířka pole vyžádaná volajícím platí jen pro tento posuvník */
    if (box_w < s_slider_next_value_w) box_w = floorf(s_slider_next_value_w);
    s_slider_next_value_w = 0.0f;

    float total = floorf(ImGui::CalcItemWidth());
    const float total_min = ui_px(UI_SLIDER_TRACK_MIN_W) + 2.0f * knob_r + gap + box_w;
    if (total < total_min) total = total_min;

    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + total, pos.y + h));
    ImGui::ItemSize(bb.GetSize(), uw_text_offset(h));
    if (!ImGui::ItemAdd(bb, id)) return false;

    /* jezdec se pohybuje mezi x0 a x1; drážka ho přesahuje o poloměr, takže začíná na levé hraně prvku */
    const float x0 = bb.Min.x + knob_r;
    const float x1 = bb.Max.x - box_w - gap - knob_r;
    /* tažení bere jen pásmo drážky: klik na pole hodnoty hodnotu nemění, začne zápis číslem */
    const ImRect track_bb(bb.Min, ImVec2(x1 + knob_r, bb.Max.y));
    const ImRect box(ImVec2(bb.Max.x - box_w, bb.Min.y), bb.Max);
    const bool disabled = uw_is_disabled();
    /* zápis číslem trvá, dokud je textové pole aktivní; posuvník, který se snímek nekreslil, zápis ztrácí */
    const bool was_editing = s_slider_edit_id == id && s_slider_edit_frame == g.FrameCount - 1;
    if (s_slider_edit_id == id && !was_editing) s_slider_edit_id = 0;
    bool editing = was_editing && !disabled && ImGui::TempInputIsActive(id);
    bool edit_init = false;
    bool hovered = false, held = false;
    /* při zápisu patří aktivita textovému poli: chování tlačítka by ji po puštění myši zrušilo */
    if (!editing) ImGui::ButtonBehavior(track_bb, id, &hovered, &held);

    const float old = *value;
    float v = old;
    if (v < s->min) v = s->min;
    if (v > s->max) v = s->max;
    bool touched = false;
    if (!disabled && !editing && !was_editing) {
        /* zápis číslem začíná klikem na pole hodnoty nebo Ctrl+klikem na drážku;
         * druhé ItemHoverable() se stejným ID jako ButtonBehavior() drážky je záměr (jedna položka,
         * dvě plochy): bez ImGuiItemFlags_AllowDuplicateId ho ImGui počítá jako další položku
         * a při najetí myší ukáže "Programmer error: 2 visible items with conflicting ID!" */
        const bool box_hovered = ImGui::ItemHoverable(box, id, g.LastItemData.ItemFlags | ImGuiItemFlags_AllowDuplicateId);
        if (box_hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
        const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        if (clicked && (box_hovered || (hovered && g.IO.KeyCtrl))) {
            /* do pole jde číslo bez jednotky */
            uw_slider_text(text, sizeof(text), s, v);
            char *end = NULL;
            if (s->fmt) (void)strtod(text, &end);
            if (end && end != text) *end = 0;
            snprintf(s_slider_edit_text, sizeof(s_slider_edit_text), "%.*s", (int)sizeof(s_slider_edit_text) - 1, text);
            editing = true;
            edit_init = true;
            held = false;
            if (s_slider_reset_hold == id) s_slider_reset_hold = 0;
        }
    }
    if (editing) {
        const bool still = uw_slider_edit_input(window, id, box, edit_init);
        if (still) {
            s_slider_edit_id = id;
            s_slider_edit_frame = g.FrameCount;
        }
        editing = still;
    }
    if (was_editing && !editing) {
        /* zápis skončil (Enter, Tab, klik jinam): hodnotu zapsat zaokrouhlenou a oříznutou; Esc ji zahodí */
        s_slider_edit_id = 0;
        if (!disabled && !ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            char *end = NULL;
            const double parsed = strtod(s_slider_edit_text, &end);
            if (end != s_slider_edit_text) {
                v = uw_slider_round(s, (float)parsed);
                touched = true;
            }
        }
    } else if (!disabled && !editing) {
        if (s->has_reset && hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) s_slider_reset_hold = id;
        if (s_slider_reset_hold == id) {
            /* po dvojkliku drží hodnotu reset, dokud uživatel tlačítko nepustí (druhý stisk by jinak táhl) */
            v = s->reset;
            touched = true;
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) s_slider_reset_hold = 0;
        } else if (held && g.ActiveIdSource == ImGuiInputSource_Mouse) {
            float t = (g.IO.MousePos.x - x0) / (x1 - x0);
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            v = uw_slider_round(s, s->min + t * (s->max - s->min));
            if (s->has_mark && s->snap > 0.0f && fabsf(v - s->mark) <= s->snap) v = s->mark;
            touched = true;
        }
        if (uw_nav_focused(id, window)) {
            /* vodorovné šipky a Home / End patří při fokusu posuvníku */
            ImGui::SetKeyOwner(ImGuiKey_LeftArrow, id);
            ImGui::SetKeyOwner(ImGuiKey_RightArrow, id);
            ImGui::SetKeyOwner(ImGuiKey_Home, id);
            ImGui::SetKeyOwner(ImGuiKey_End, id);
            float nv = v;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, id)) nv = uw_slider_key(s, nv, -1);
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, id)) nv = uw_slider_key(s, nv, 1);
            if (ImGui::IsKeyPressed(ImGuiKey_Home, 0, id)) nv = s->min;
            if (ImGui::IsKeyPressed(ImGuiKey_End, 0, id)) nv = s->max;
            if (nv != v) {
                v = nv;
                touched = true;
                ImGui::SetNavCursorVisible(true);
            }
        }
    } else if (disabled && s_slider_reset_hold == id) {
        s_slider_reset_hold = 0;
    }
    /* hodnotu volajícího mění jen zásah uživatele; hodnota mimo rozsah se jinak jen kreslí omezená */
    const bool changed = touched && v != old;
    if (changed) {
        *value = v;
        /* ImGui::MarkItemEdited() žádá ID aktivní teď nebo v minulém snímku, nebo žádný aktivní prvek:
         * tažení (aktivní), klávesy (uw_nav_focused(): nic jiného aktivní není), zápis číslem (textové
         * pole se stejným ID bylo aktivní v minulém snímku) */
        ImGui::MarkItemEdited(id);
    }

    ImDrawList *dl = window->DrawList;
    ImGui::RenderNavCursor(bb, id);
    const float cy = floorf(bb.Min.y + h * 0.5f);
    const float th = ui_px(UI_SLIDER_TRACK_H) * 0.5f;
    const float kx = floorf(x0 + (x1 - x0) * ((v - s->min) / (s->max - s->min)));
    dl->AddRectFilled(ImVec2(x0 - knob_r, cy - th), ImVec2(x1 + knob_r, cy + th), ui_col(UI_COL_MUTED), th);
    dl->AddRectFilled(ImVec2(x0 - knob_r, cy - th), ImVec2(kx, cy + th), ui_col(UI_COL_ACCENT), th);
    if (s->has_mark && s->mark >= s->min && s->mark <= s->max) {
        /* značka pod drážkou */
        const float mx = floorf(x0 + (x1 - x0) * ((s->mark - s->min) / (s->max - s->min)));
        const float my = cy + ui_px(UI_SLIDER_MARK_OFF);
        dl->AddRectFilled(ImVec2(mx, my), ImVec2(mx + ui_border_px(), my + ui_px(UI_SLIDER_MARK_H)), ui_col(UI_COL_TEXT_SECONDARY));
    }
    /* zakázaný jezdec je zeslabený průhledností: pod něj plná plocha, aby jím neprosvítala drážka */
    if (disabled) dl->AddCircleFilled(ImVec2(kx, cy), knob_r, UI_COL_PANEL);
    dl->AddCircleFilled(ImVec2(kx, cy), knob_r, ui_col(UI_COL_KNOB));
    if (!disabled && (hovered || held)) dl->AddCircle(ImVec2(kx, cy), knob_r + ui_border_px(), ui_col(UI_COL_ACCENT), 0, ui_px(UI_ACCENT_LINE_W));

    /* pole hodnoty: v klidu ukazatel (plocha karty, slabší okraj než u pole, do kterého se píše);
     * při zápisu číslem je na jeho místě textové pole z uw_slider_edit_input() */
    const float rounding = ui_px(UI_RADIUS_CONTROL);
    if (!editing) {
        dl->AddRectFilled(box.Min, box.Max, ui_col(UI_COL_CARD), rounding);
        dl->AddRect(box.Min, box.Max, ui_col(UI_COL_BORDER_STRONG), rounding, ui_border_px());
        uw_slider_text(text, sizeof(text), s, v);
        UiMonoFontScope mono;
        const ImVec2 ts = ImGui::CalcTextSize(text);
        dl->AddText(ImVec2(floorf(box.Max.x - pad_x - ts.x), floorf(bb.Min.y + (h - ImGui::GetFontSize()) * 0.5f)), ui_col(UI_COL_TEXT), text);
    }
    s_test_slider_track = ImVec4(track_bb.Min.x, track_bb.Min.y, track_bb.Max.x, track_bb.Max.y);
    s_test_slider_box = ImVec4(box.Min.x, box.Min.y, box.Max.x, box.Max.y);
    return changed;
}

void ui_slider_set_next_value_width(float width_px)
{
    s_slider_next_value_w = (width_px > 0.0f) ? width_px : 0.0f;
}

void ui_widgets_test_slider_rects(ImVec4 *track, ImVec4 *box)
{
    if (track) *track = s_test_slider_track;
    if (box) *box = s_test_slider_box;
}

bool ui_slider_int(const char *id_str, int *value, int min, int max)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !value || max <= min) {
        s_slider_next_value_w = 0.0f;
        return false;
    }
    const st_UW_SLIDER s = {(float)min, (float)max, 1.0f, NULL, false, 0.0f, false, 0.0f, 0.0f, 0.0f};
    float v = (float)*value;
    if (!uw_slider_core(id_str, &v, &s)) return false;
    *value = (int)floorf(v + 0.5f);
    return true;
}

/**
 * @brief Společné tělo desetinných posuvníků.
 * @param id_str      Řetězec pro ID prvku.
 * @param value       Hodnota.
 * @param min         Nejmenší hodnota.
 * @param max         Největší hodnota.
 * @param step        Krok hodnoty; <= 0 = bez kroku (přesnost formátu).
 * @param fmt         Formát hodnoty.
 * @param reset_value Hodnota po dvojkliku; mimo rozsah = žádná.
 * @param mark_value  Hodnota značky; mimo rozsah = žádná.
 * @param snap_range  Pásmo přichycení ke značce.
 * @return true = hodnota se změnila.
 */
static bool uw_slider_float(const char *id_str, float *value, float min, float max, float step, const char *fmt,
                            float reset_value, float mark_value, float snap_range)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !value || !fmt || !(max > min)) {
        s_slider_next_value_w = 0.0f;
        return false;
    }
    st_UW_SLIDER s;
    s.min = min;
    s.max = max;
    s.key_step = uw_slider_fmt_step(fmt);
    s.fmt = fmt;
    s.has_reset = reset_value >= min && reset_value <= max;
    s.reset = s.has_reset ? reset_value : min;
    s.has_mark = mark_value >= min && mark_value <= max;
    s.mark = s.has_mark ? mark_value : min;
    s.snap = (s.has_mark && snap_range > 0.0f) ? snap_range : 0.0f;
    s.step = step > 0.0f ? step : 0.0f;
    return uw_slider_core(id_str, value, &s);
}

bool ui_slider_float_mark(const char *id_str, float *value, float min, float max, const char *fmt, float reset_value,
                          float mark_value, float snap_range)
{
    return uw_slider_float(id_str, value, min, max, 0.0f, fmt, reset_value, mark_value, snap_range);
}

bool ui_slider_float_step(const char *id_str, float *value, float min, float max, float step, const char *fmt, float reset_value)
{
    return uw_slider_float(id_str, value, min, max, step, fmt, reset_value, min - 1.0f, 0.0f);
}

bool ui_slider_float(const char *id_str, float *value, float min, float max, const char *fmt, float reset_value)
{
    /* značka mimo rozsah = žádná */
    return ui_slider_float_mark(id_str, value, min, max, fmt, reset_value, min - 1.0f, 0.0f);
}

/* ================================================================
 * Číselné pole s kroky
 * ================================================================ */

/** @brief ID textového pole číselného pole s kroky, do kterého uživatel právě píše; 0 = žádné. */
static ImGuiID s_stepper_edit_id = 0;
/** @brief Číslo snímku, ve kterém bylo pole s_stepper_edit_id naposledy aktivní. */
static int s_stepper_edit_frame = -1;
/** @brief Rozepsaný text pole s_stepper_edit_id (stav z posledního snímku, kdy bylo aktivní). */
static char s_stepper_edit_text[24] = "";
/** @brief [test] Rám textové části naposledy kresleného číselného pole. */
static ImVec4 s_test_stepper_field(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Rám tlačítka - naposledy kresleného číselného pole. */
static ImVec4 s_test_stepper_minus(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Rám tlačítka + naposledy kresleného číselného pole. */
static ImVec4 s_test_stepper_plus(0.0f, 0.0f, 0.0f, 0.0f);

/**
 * @brief Tlačítko kroku číselného pole: čtverec s ikonou, při držení opakuje stisk.
 * @param id      ID tlačítka ("##dec", "##inc").
 * @param icon    Ikona Lucide.
 * @param fallback Znak kreslený místo ikony, když písmo ikon chybí.
 * @param size    Strana čtverce v pixelech.
 * @param corners Zaoblené rohy.
 * @return true = stisk (i opakovaný při držení).
 */
static bool uw_stepper_button(const char *id, const char *icon, const char *fallback, float size, ImDrawFlags corners)
{
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    const bool pressed = ui_button_ex(id, UI_BUTTON_DEFAULT, ImVec2(size, size), corners);
    ImGui::PopItemFlag();
    const ImVec2 p = ImGui::GetItemRectMin();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float is = ui_px(UI_ICON_SIZE);
    const ImU32 col = ui_col(UI_COL_TEXT);
    if (!ui_draw_icon(dl, ImVec2(floorf(p.x + (size - is) * 0.5f), floorf(p.y + (size - is) * 0.5f)), is, icon, col)) {
        const ImVec2 ts = ImGui::CalcTextSize(fallback);
        dl->AddText(ImVec2(floorf(p.x + (size - ts.x) * 0.5f), floorf(p.y + (size - ts.y) * 0.5f)), col, fallback);
    }
    return pressed;
}

float ui_stepper_field_width(int min, int max)
{
    char tmp[24];
    float field_w = 0.0f;
    {
        UiMonoFontScope mono;
        snprintf(tmp, sizeof(tmp), "%d", min);
        field_w = ImGui::CalcTextSize(tmp).x;
        snprintf(tmp, sizeof(tmp), "%d", max);
        field_w = ImMax(field_w, ImGui::CalcTextSize(tmp).x);
    }
    field_w = ceilf(field_w) + 2.0f * ui_px(UI_CONTROL_PAD_X) + ui_px(UI_STEPPER_FIELD_SLACK);
    if (field_w < ui_px(UI_STEPPER_FIELD_MIN_W)) field_w = ui_px(UI_STEPPER_FIELD_MIN_W);
    return field_w;
}

float ui_stepper_width(float field_width_px, const char *range_hint)
{
    float w = field_width_px + 2.0f * ui_px(UI_CONTROL_H);
    if (range_hint && *range_hint) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        w += ui_px(UI_STEPPER_HINT_GAP) + ceilf(ImGui::CalcTextSize(range_hint, NULL, false).x);
        ImGui::PopFont();
    }
    return w;
}

bool ui_stepper_int(const char *id_str, int *value, int min, int max, int step, const char *range_hint)
{
    return ui_stepper_int_ex(id_str, value, min, max, step, 0, 0.0f, range_hint);
}

bool ui_stepper_int_ex(const char *id_str, int *value, int min, int max, int step, int step_fast, float field_width_px,
                       const char *range_hint)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !value || max < min) return false;
    ImGuiContext &g = *GImGui;
    /* šířku položky od volajícího (řádek formuláře) prvek nepoužívá */
    g.NextItemData.ClearFlags();
    if (step < 1) step = 1;
    if (step_fast < 1) step_fast = step;

    const float h = ui_px(UI_CONTROL_H);
    const float rounding = ui_px(UI_RADIUS_CONTROL);
    const float bw = ui_border_px();

    char buf[24];
    const float field_w = (field_width_px > 0.0f) ? floorf(field_width_px) : ui_stepper_field_width(min, max);

    const ImVec2 pos = window->DC.CursorPos;
    const ImRect field_bb(pos, ImVec2(pos.x + field_w, pos.y + h));
    const ImRect total_bb(pos, ImVec2(pos.x + field_w + 2.0f * h, pos.y + h));
    ImDrawList *dl = window->DrawList;

    ImGui::BeginGroup();
    ImGui::PushID(id_str);
    ui_layout_push();
    const ImGuiID input_id = window->GetID("##value");
    const int old = *value;
    int nv = old;
    snprintf(buf, sizeof(buf), "%d", old);
    const bool was_editing = s_stepper_edit_id == input_id && s_stepper_edit_frame == g.FrameCount - 1;

    /* pole kreslí rám se všemi rohy zaoblenými: výřezy u tlačítek se předem vyplní barvou pole */
    dl->AddRectFilled(ImVec2(field_bb.Max.x - rounding, field_bb.Min.y), field_bb.Max, ImGui::GetColorU32(ImGuiCol_FrameBg));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, rounding);
    bool edited = false;
    {
        UiMonoFontScope mono;
        ImGui::SetNextItemWidth(field_w);
        edited = ImGui::InputText("##value", buf, sizeof(buf), ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll);
    }
    ImGui::PopStyleVar(2);

    if (g.ActiveId == input_id) {
        /* uživatel píše: text si pamatovat, hodnotu zatím neměnit */
        snprintf(s_stepper_edit_text, sizeof(s_stepper_edit_text), "%s", buf);
        s_stepper_edit_id = input_id;
        s_stepper_edit_frame = g.FrameCount;
    } else if (was_editing) {
        /* pole bylo dokončeno (Enter, Tab, klik jinam): zapsat a oříznout; Esc zápis zahodí */
        s_stepper_edit_id = 0;
        if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            const char *src = edited ? buf : s_stepper_edit_text;
            char *end = NULL;
            const long parsed = strtol(src, &end, 10);
            if (end != src) nv = (parsed < (long)min) ? min : ((parsed > (long)max) ? max : (int)parsed);
        }
    }

    ImGui::SameLine(0.0f, 0.0f);
    const bool dec = uw_stepper_button("##dec", ICON_LC_MINUS, "-", h, ImDrawFlags_RoundCornersNone);
    const ImRect minus_bb(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImGui::SameLine(0.0f, 0.0f);
    const bool inc = uw_stepper_button("##inc", ICON_LC_PLUS, "+", h, ImDrawFlags_RoundCornersRight);
    const ImRect plus_bb(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    if (dec || inc) {
        /* krok v mezích; 64 bitů kvůli přetečení u krajních hodnot */
        const long long st = g.IO.KeyCtrl ? (long long)step_fast : (long long)step;
        long long t = (long long)nv + (inc ? st : -st);
        if (t < (long long)min) t = min;
        if (t > (long long)max) t = max;
        nv = (int)t;
    }
    /* společný okraj přes pole i tlačítka */
    dl->AddRect(total_bb.Min, total_bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, bw);

    if (range_hint && *range_hint) {
        ImGui::SameLine(0.0f, ui_px(UI_STEPPER_HINT_GAP));
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const ImVec2 ts = ImGui::CalcTextSize(range_hint, NULL, false);
        const ImVec2 p = window->DC.CursorPos;
        const ImRect hint_bb(ImVec2(p.x, pos.y), ImVec2(p.x + ceilf(ts.x), pos.y + h));
        ImGui::ItemSize(hint_bb.GetSize(), uw_text_offset(h));
        if (ImGui::ItemAdd(hint_bb, 0)) dl->AddText(ImVec2(floorf(p.x), floorf(pos.y + (h - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), range_hint);
        ImGui::PopFont();
    }

    ui_layout_pop();
    ImGui::PopID();
    ImGui::EndGroup();

    s_test_stepper_field = ImVec4(field_bb.Min.x, field_bb.Min.y, field_bb.Max.x, field_bb.Max.y);
    s_test_stepper_minus = ImVec4(minus_bb.Min.x, minus_bb.Min.y, minus_bb.Max.x, minus_bb.Max.y);
    s_test_stepper_plus = ImVec4(plus_bb.Min.x, plus_bb.Min.y, plus_bb.Max.x, plus_bb.Max.y);

    if (nv == old) return false;
    *value = nv;
    return true;
}

void ui_widgets_test_stepper_rects(ImVec4 *field, ImVec4 *minus, ImVec4 *plus)
{
    if (field) *field = s_test_stepper_field;
    if (minus) *minus = s_test_stepper_minus;
    if (plus) *plus = s_test_stepper_plus;
}

/* ================================================================
 * Záložky oddílů
 * ================================================================ */

/** @brief Počet lišt záložek, jejichž stav se pamatuje (nejdéle nepoužitá se přepíše). */
#define UW_TABS_POOL 8
/** @brief Největší délka ID lišty v žádosti ui_tabs_request_select(), včetně ukončovací nuly. */
#define UW_TABS_REQUEST_ID_MAX 64

/**
 * @brief Část stavu rozvržení okna, kterou skryté tělo záložky nesmí změnit.
 */
struct st_UW_TABS_DC {
    ImVec2 cursor_pos;           /**< DC.CursorPos */
    ImVec2 cursor_pos_prev_line; /**< DC.CursorPosPrevLine */
    ImVec2 cursor_max_pos;       /**< DC.CursorMaxPos */
    ImVec2 ideal_max_pos;        /**< DC.IdealMaxPos */
    ImVec2 curr_line_size;       /**< DC.CurrLineSize */
    ImVec2 prev_line_size;       /**< DC.PrevLineSize */
    float curr_line_text_base;   /**< DC.CurrLineTextBaseOffset */
    float prev_line_text_base;   /**< DC.PrevLineTextBaseOffset */
    bool is_same_line;           /**< DC.IsSameLine */
    bool is_set_pos;             /**< DC.IsSetPos */
};

/**
 * @brief Stav jedné lišty záložek.
 *
 * Trvalá část (id až max_h) přežívá mezi snímky, zbytek platí mezi
 * ui_tabs_begin() a ui_tabs_end(). Invarianty: `active` je v rozsahu 0 až
 * UI_TABS_MAX - 1; `max_w` a `max_h` jsou největší rozměry těl změřených
 * od posledního zneplatnění (nové otevření okna, změna měřítka UI nebo
 * popisku záložky).
 */
struct st_UW_TABS {
    ImGuiID id;                        /**< ID lišty; 0 = volná položka */
    ImGuiContext *ctx;                 /**< kontext ImGui, ve kterém lišta žije */
    int last_frame;                    /**< snímek posledního vykreslení */
    int active;                        /**< index aktivní záložky */
    int count_prev;                    /**< počet záložek v minulém snímku */
    float scale;                       /**< měřítko UI, při kterém se měřila těla */
    float font_size;                   /**< velikost písma, při které se měřila těla */
    ImGuiID label_hash[UI_TABS_MAX];   /**< otisk popisku záložky */
    bool measured[UI_TABS_MAX];        /**< tělo záložky je změřené */
    float max_w;                       /**< největší šířka těla */
    float max_h;                       /**< největší výška těla */
    bool focus_request;                /**< aktivní záložka má při vykreslení dostat fokus klávesnice */

    int count;                         /**< počet záložek přidaných v tomto snímku */
    int next_active;                   /**< záložka zvolená v tomto snímku; -1 = beze změny */
    ImVec2 bar_pos;                    /**< levý horní roh lišty */
    float bar_x;                       /**< levá hrana příští záložky */
    float width;                       /**< šířka lišty (zbývající šířka obsahu) */
    float bar_h;                       /**< výška lišty */
    ImVec2 body_pos;                   /**< levý horní roh těla */
    int cur;                           /**< index naposledy přidané záložky */
    bool cur_wants_body;               /**< ui_tab() pro `cur` vrátila true */
    bool body_open;                    /**< tělo je otevřené */
    bool body_hidden;                  /**< otevřené tělo se kreslí skrytě */
    st_UW_TABS_DC saved;               /**< stav rozvržení před tělem */
};

/** @brief Stavy lišt záložek. */
static st_UW_TABS s_tabs_pool[UW_TABS_POOL];
/** @brief Otevřená lišta (mezi ui_tabs_begin() a ui_tabs_end()); NULL = žádná. */
static st_UW_TABS *s_tabs = NULL;
/** @brief ID lišty z ui_tabs_request_select(); prázdné = žádná žádost. */
static char s_tabs_request_id[UW_TABS_REQUEST_ID_MAX] = "";
/** @brief Index záložky z ui_tabs_request_select(). */
static int s_tabs_request_index = 0;
/** @brief [test] Rám naposledy kreslené záložky. */
static ImVec4 s_test_tab_rect(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Značky (en_UI_TAB_MARK) záložek naposledy kreslené lišty. */
static int s_test_tab_marks[UI_TABS_MAX];

/**
 * @brief Najde stav lišty podle ID, nebo pro ni uvolní nejdéle nepoužitou položku.
 * @param id  ID lišty.
 * @param ctx Současný kontext ImGui.
 * @return Stav lišty; nová položka je vynulovaná (kromě id a ctx).
 */
static st_UW_TABS *uw_tabs_find(ImGuiID id, ImGuiContext *ctx)
{
    st_UW_TABS *oldest = &s_tabs_pool[0];
    for (int i = 0; i < UW_TABS_POOL; i++) {
        st_UW_TABS *t = &s_tabs_pool[i];
        if (t->id == id && t->ctx == ctx) return t;
        if (t->id == 0) {
            oldest = t;
            break;
        }
        if (t->ctx != ctx || t->last_frame < oldest->last_frame) oldest = t;
    }
    *oldest = st_UW_TABS();
    oldest->id = id;
    oldest->ctx = ctx;
    oldest->last_frame = -1;
    return oldest;
}

/**
 * @brief Zneplatní změřené rozměry těl lišty.
 * @param t Stav lišty.
 */
static void uw_tabs_invalidate(st_UW_TABS *t)
{
    for (int i = 0; i < UI_TABS_MAX; i++) t->measured[i] = false;
    t->max_w = 0.0f;
    t->max_h = 0.0f;
}

void ui_tabs_request_select(const char *id, int index)
{
    snprintf(s_tabs_request_id, sizeof(s_tabs_request_id), "%s", id ? id : "");
    s_tabs_request_index = (index > 0) ? index : 0;
}

float ui_tabs_fit_width(const char *const *labels, int count)
{
    float w = 0.0f;
    int n = 0;
    if (labels) {
        for (int i = 0; i < count; i++) {
            if (!labels[i]) continue;
            w += ceilf(ImGui::CalcTextSize(labels[i], NULL, true).x) + 2.0f * ui_px(UI_TAB_PAD_X);
            n++;
        }
    }
    if (n > 1) w += (float)(n - 1) * ui_px(UI_TAB_GAP);
    return w;
}

bool ui_tabs_begin(const char *id_str)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str) return false;
    IM_ASSERT(!s_tabs && "ui_tabs_begin: tab bars do not nest");
    ImGuiContext &g = *GImGui;

    st_UW_TABS *t = uw_tabs_find(window->GetID(id_str), &g);
    const bool fresh = t->last_frame != g.FrameCount - 1 && t->last_frame != g.FrameCount;
    if (fresh || t->scale != ui_scale_get() || t->font_size != ImGui::GetFontSize()) uw_tabs_invalidate(t);
    t->scale = ui_scale_get();
    t->font_size = ImGui::GetFontSize();
    if (fresh) t->focus_request = false;
    if (s_tabs_request_id[0] && strcmp(s_tabs_request_id, id_str) == 0) {
        t->active = (s_tabs_request_index < UI_TABS_MAX) ? s_tabs_request_index : UI_TABS_MAX - 1;
        s_tabs_request_id[0] = '\0';
    }
    if (t->count > 0) t->count_prev = t->count;
    if (t->count_prev > 0 && t->active >= t->count_prev) t->active = t->count_prev - 1;

    t->count = 0;
    t->next_active = -1;
    for (int i = 0; i < UI_TABS_MAX; i++) s_test_tab_marks[i] = (int)UI_TAB_MARK_NONE;
    t->bar_pos = window->DC.CursorPos;
    t->bar_x = t->bar_pos.x;
    t->width = floorf(ImGui::GetContentRegionAvail().x);
    t->bar_h = ui_px(UI_TAB_H);
    t->body_pos = ImVec2(t->bar_pos.x, t->bar_pos.y + t->bar_h + ui_px(UI_GROUP_GAP));
    t->cur = -1;
    t->cur_wants_body = false;
    t->body_open = false;
    t->body_hidden = false;

    /* linka pod lištou přes šířku obsahu */
    const float bw = ui_border_px();
    window->DrawList->AddRectFilled(ImVec2(t->bar_pos.x, t->bar_pos.y + t->bar_h - bw), ImVec2(t->bar_pos.x + t->width, t->bar_pos.y + t->bar_h),
                                    ui_col(UI_COL_BORDER));
    ImGui::PushID(id_str);
    s_tabs = t;
    return true;
}

bool ui_tab(const char *label)
{
    st_UW_TABS *t = s_tabs;
    if (!t || !label) return false;
    IM_ASSERT(!t->body_open && "ui_tab: previous tab body is still open");
    IM_ASSERT(t->count < UI_TABS_MAX && "ui_tab: too many tabs");
    if (t->count >= UI_TABS_MAX) {
        t->cur_wants_body = false;
        return false;
    }
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    const int i = t->count++;
    t->cur = i;

    /* změna popisku (jazyk) mění rozměry: těla se změří znovu */
    const ImGuiID hash = ImHashStr(label);
    if (t->label_hash[i] != hash) {
        t->label_hash[i] = hash;
        uw_tabs_invalidate(t);
    }

    const bool is_active = (i == t->active);
    const ImGuiID id = window->GetID(label);
    const ImVec2 label_size = ImGui::CalcTextSize(label, NULL, true);
    const float w = ceilf(label_size.x) + 2.0f * ui_px(UI_TAB_PAD_X);
    const ImRect bb(ImVec2(t->bar_x, t->bar_pos.y), ImVec2(t->bar_x + w, t->bar_pos.y + t->bar_h));
    t->bar_x += w + ui_px(UI_TAB_GAP);
    s_test_tab_rect = ImVec4(bb.Min.x, bb.Min.y, bb.Max.x, bb.Max.y);

    /* nevybraná záložka není zastávkou klávesnice; rozvržení okna řídí lišta sama (ui_tabs_end()) */
    if (!is_active) ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const bool added = ImGui::ItemAdd(bb, id);
    bool hovered = false, held = false;
    bool pressed = false;
    if (added) pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    if (!is_active) ImGui::PopItemFlag();
    const bool disabled = uw_is_disabled();

    if (added) {
        if (pressed && !disabled && !is_active) t->next_active = i;
        if (is_active && !disabled) {
            if (t->focus_request) {
                /* záložka zvolená šipkou přebírá fokus klávesnice */
                ImGui::SetFocusID(id, window);
                ImGui::SetNavCursorVisible(true);
                t->focus_request = false;
            } else if (uw_nav_focused(id, window)) {
                /* vodorovné šipky patří při fokusu liště */
                ImGui::SetKeyOwner(ImGuiKey_LeftArrow, id);
                ImGui::SetKeyOwner(ImGuiKey_RightArrow, id);
                int next = i;
                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, id) && next > 0) next--;
                if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, id) && next < t->count_prev - 1) next++;
                if (next != i) {
                    t->next_active = next;
                    t->focus_request = true;
                }
            }
        }

        ImDrawList *dl = window->DrawList;
        ImGui::RenderNavCursor(bb, id);
        if (is_active) {
            const float line_w = ui_px(UI_ACCENT_LINE_W);
            dl->AddRectFilled(ImVec2(bb.Min.x, bb.Max.y - line_w), bb.Max, ui_col(UI_COL_ACCENT));
        }
        const ImU32 col = ui_col((is_active || (!disabled && (hovered || held))) ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY);
        const float ty = floorf(bb.Min.y + (t->bar_h - ui_px(UI_ACCENT_LINE_W) - ImGui::GetFontSize()) * 0.5f);
        dl->AddText(ImVec2(floorf(bb.Min.x + ui_px(UI_TAB_PAD_X)), ty), col, label, ImGui::FindRenderedTextEnd(label));
    }

    t->cur_wants_body = is_active || !t->measured[i];
    return t->cur_wants_body;
}

void ui_tab_mark_error(void)
{
    ui_tab_mark(UI_TAB_MARK_ERROR);
}

void ui_tab_mark(en_UI_TAB_MARK mark)
{
    st_UW_TABS *t = s_tabs;
    if (!t || t->cur < 0 || mark == UI_TAB_MARK_NONE) return;
    if (t->cur < UI_TABS_MAX) s_test_tab_marks[t->cur] = (int)mark;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    /* tečka v pravém okraji záložky (za popiskem), v horní třetině výšky lišty */
    const float r = ui_px(3.0f);
    const ImVec2 c(floorf(s_test_tab_rect.z - ui_px(UI_TAB_PAD_X) * 0.5f), floorf(s_test_tab_rect.y + t->bar_h * 0.3f));
    window->DrawList->AddCircleFilled(c, r, ui_col(mark == UI_TAB_MARK_ERROR ? UI_COL_RED : UI_COL_ACCENT));
}

void ui_tabs_body_begin(const char *id)
{
    st_UW_TABS *t = s_tabs;
    IM_ASSERT(t && t->cur >= 0 && t->cur_wants_body && !t->body_open && "ui_tabs_body_begin: call right after ui_tab() returned true");
    if (!t || t->cur < 0 || t->body_open) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();

    st_UW_TABS_DC &d = t->saved;
    d.cursor_pos = window->DC.CursorPos;
    d.cursor_pos_prev_line = window->DC.CursorPosPrevLine;
    d.cursor_max_pos = window->DC.CursorMaxPos;
    d.ideal_max_pos = window->DC.IdealMaxPos;
    d.curr_line_size = window->DC.CurrLineSize;
    d.prev_line_size = window->DC.PrevLineSize;
    d.curr_line_text_base = window->DC.CurrLineTextBaseOffset;
    d.prev_line_text_base = window->DC.PrevLineTextBaseOffset;
    d.is_same_line = window->DC.IsSameLine;
    d.is_set_pos = window->DC.IsSetPos;

    window->DC.CursorPos = t->body_pos;
    window->DC.CursorPosPrevLine = t->body_pos;
    window->DC.CurrLineSize = ImVec2(0.0f, 0.0f);
    window->DC.PrevLineSize = ImVec2(0.0f, 0.0f);
    window->DC.CurrLineTextBaseOffset = 0.0f;
    window->DC.PrevLineTextBaseOffset = 0.0f;
    window->DC.IsSameLine = false;
    window->DC.IsSetPos = false;

    t->body_open = true;
    t->body_hidden = (t->cur != t->active);
    if (t->body_hidden) {
        /* jen měření: nic se neukáže a nic nereaguje (prázdný ořez mimo plochu obrazovek) */
        ImGui::PushClipRect(ImVec2(-1.0e6f, -1.0e6f), ImVec2(-1.0e6f, -1.0e6f), false);
        ImGui::BeginDisabled(true);
    }
    ImGui::PushID(id ? id : "ui_tabs_body");
    ImGui::BeginGroup();
}

void ui_tabs_body_end(void)
{
    st_UW_TABS *t = s_tabs;
    IM_ASSERT(t && t->body_open && "ui_tabs_body_end: no open tab body");
    if (!t || !t->body_open) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();

    ImGui::EndGroup();
    ImGui::PopID();
    const ImVec2 size = ImGui::GetItemRectSize();
    if (size.x > t->max_w) t->max_w = ceilf(size.x);
    if (size.y > t->max_h) t->max_h = ceilf(size.y);
    t->measured[t->cur] = true;
    if (t->body_hidden) {
        ImGui::EndDisabled();
        ImGui::PopClipRect();
    }

    /* rozvržení okna řídí lišta: plochu těla vyhradí ui_tabs_end() */
    const st_UW_TABS_DC &d = t->saved;
    window->DC.CursorPos = d.cursor_pos;
    window->DC.CursorPosPrevLine = d.cursor_pos_prev_line;
    window->DC.CursorMaxPos = d.cursor_max_pos;
    window->DC.IdealMaxPos = d.ideal_max_pos;
    window->DC.CurrLineSize = d.curr_line_size;
    window->DC.PrevLineSize = d.prev_line_size;
    window->DC.CurrLineTextBaseOffset = d.curr_line_text_base;
    window->DC.PrevLineTextBaseOffset = d.prev_line_text_base;
    window->DC.IsSameLine = d.is_same_line;
    window->DC.IsSetPos = d.is_set_pos;
    t->body_open = false;
    t->body_hidden = false;
}

bool ui_tabs_body_hidden(void)
{
    return s_tabs && s_tabs->body_open && s_tabs->body_hidden;
}

void ui_tabs_end(void)
{
    st_UW_TABS *t = s_tabs;
    IM_ASSERT(t && "ui_tabs_end: no open tab bar");
    if (!t) return;
    IM_ASSERT(!t->body_open && "ui_tabs_end: tab body is still open");
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImGuiContext &g = *GImGui;

    if (t->next_active >= 0) t->active = t->next_active;
    if (t->count > 0 && t->active >= t->count) t->active = t->count - 1;
    if (t->active < 0) t->active = 0;
    t->last_frame = g.FrameCount;

    /* lišta: šířka obsahu, nejméně šířka záložek */
    float bar_w = t->bar_x - ((t->count > 0) ? ui_px(UI_TAB_GAP) : 0.0f) - t->bar_pos.x;
    if (bar_w < t->width) bar_w = t->width;
    window->DC.CursorPos = t->bar_pos;
    window->DC.IsSameLine = false;
    ImGui::ItemSize(ImVec2(bar_w, t->bar_h));

    /* plocha těla o velikosti největší záložky */
    window->DC.CursorPos = t->body_pos;
    const ImRect body(t->body_pos, ImVec2(t->body_pos.x + t->max_w, t->body_pos.y + t->max_h));
    ImGui::ItemSize(body.GetSize());
    ImGui::ItemAdd(body, 0);

    ImGui::PopID();
    s_tabs = NULL;
}

int ui_tabs_bar(const char *id, const char *const *labels, int count)
{
    return ui_tabs_bar_marked(id, labels, count, NULL);
}

int ui_tabs_bar_marked(const char *id, const char *const *labels, int count, const en_UI_TAB_MARK *marks)
{
    if (!labels || count < 1 || !ui_tabs_begin(id)) return 0;
    st_UW_TABS *t = s_tabs;
    for (int i = 0; i < count && i < UI_TABS_MAX; i++) {
        (void)ui_tab(labels[i]);
        if (marks) ui_tab_mark(marks[i]);
    }
    ui_tabs_end();
    return t->active;
}

ImVec4 ui_widgets_test_tab_rect(void)
{
    return s_test_tab_rect;
}

int ui_widgets_test_tab_mark(int index)
{
    return (index >= 0 && index < UI_TABS_MAX) ? s_test_tab_marks[index] : (int)UI_TAB_MARK_NONE;
}

/* ================================================================
 * Ukazatel úrovně
 * ================================================================ */

void ui_level_meter(const char *id, float level, float warn_from, float width_logical)
{
    (void)id;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    ImGuiContext &g = *GImGui;

    float w = (width_logical > 0.0f) ? ui_px(width_logical) : (uw_has_next_width() ? floorf(ImGui::CalcItemWidth()) : ui_px(UI_METER_DEFAULT_W));
    g.NextItemData.ClearFlags();
    const float gap = ui_px(UI_METER_SEG_GAP);
    const float seg_nominal = ui_px(UI_METER_SEG_W);
    if (w < seg_nominal) w = seg_nominal;
    const float h = ui_px(UI_CONTROL_H);
    const float mh = ui_px(UI_METER_H);

    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + h));
    ImGui::ItemSize(bb.GetSize(), uw_text_offset(h));
    if (!ImGui::ItemAdd(bb, 0)) return;

    int n = (int)floorf((w + gap) / (seg_nominal + gap));
    if (n < 1) n = 1;
    /* nečíslo se kreslí jako ticho */
    if (!(level > 0.0f)) level = 0.0f;
    if (level > 1.0f) level = 1.0f;
    int lit = (int)(level * (float)n + 0.5f);
    if (lit > n) lit = n;
    const int warn = (warn_from > 1.0f) ? n : ((warn_from > 0.0f) ? (int)ceilf(warn_from * (float)n - 0.001f) : 0);

    /* segmenty rovnoměrně přes šířku, hrany na celých pixelech */
    const float pitch = (w + gap) / (float)n;
    const float y0 = floorf(pos.y + (h - mh) * 0.5f);
    ImDrawList *dl = window->DrawList;
    const ImU32 col_off = ui_col(UI_COL_BORDER);
    const ImU32 col_on = ui_col(UI_COL_GREEN);
    const ImU32 col_warn = ui_col(UI_COL_AMBER);
    for (int j = 0; j < n; j++) {
        const float sx0 = floorf(pos.x + pitch * (float)j);
        float sx1 = (j == n - 1) ? bb.Max.x : floorf(pos.x + pitch * (float)(j + 1)) - gap;
        if (sx1 < sx0 + 1.0f) sx1 = sx0 + 1.0f;
        dl->AddRectFilled(ImVec2(sx0, y0), ImVec2(sx1, y0 + mh), (j < lit) ? ((j >= warn) ? col_warn : col_on) : col_off);
    }
}

/* ================================================================
 * Přepínací tlačítko s ikonou
 * ================================================================ */

bool ui_icon_toggle(const char *id_str, const char *icon_off, const char *icon_on, bool *state, const char *tooltip)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !state) return false;
    ImGuiContext &g = *GImGui;
    g.NextItemData.ClearFlags();
    const ImGuiID id = window->GetID(id_str);

    const float size = ui_px(UI_CONTROL_H);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + size, pos.y + size));
    ImGui::ItemSize(bb.GetSize(), uw_text_offset(size));
    if (!ImGui::ItemAdd(bb, id)) return false;

    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    const bool disabled = uw_is_disabled();
    const bool toggled = pressed && !disabled;
    if (toggled) {
        *state = !*state;
        ImGui::MarkItemEdited(id);
    }
    const bool on = *state;

    ImU32 fill = on ? UI_COL_SELECTED : UI_COL_RAISED;
    if (!disabled && held) fill = UI_COL_PRESSED;
    else if (!disabled && hovered) fill = UI_COL_BORDER;

    const float rounding = ui_px(UI_RADIUS_CONTROL);
    const float bw = ui_border_px();
    ImDrawList *dl = window->DrawList;
    ImGui::RenderNavCursor(bb, id);
    dl->AddRectFilled(bb.Min, bb.Max, ui_col(fill), rounding);
    if (on) dl->AddRectFilled(ImVec2(bb.Min.x + rounding, bb.Max.y - bw - ui_px(UI_ACCENT_LINE_W)), ImVec2(bb.Max.x - rounding, bb.Max.y - bw), ui_col(UI_COL_ACCENT));
    dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, bw);

    const float is = ui_px(UI_ICON_SIZE);
    const ImVec2 ip(floorf(bb.Min.x + (size - is) * 0.5f), floorf(bb.Min.y + (size - is) * 0.5f));
    const ImU32 col = ui_col(UI_COL_TEXT);
    if (!ui_draw_icon(dl, ip, is, on ? icon_on : icon_off, col)) {
        /* bez písma ikon: zapnutý stav vyplněný čtvereček, vypnutý prázdný */
        const float q = floorf(is * 0.25f);
        const ImVec2 a(ip.x + q, ip.y + q), b(ip.x + is - q, ip.y + is - q);
        if (on) dl->AddRectFilled(a, b, col);
        else dl->AddRect(a, b, col, 0.0f, bw);
    }
    ui_tooltip(tooltip);
    return toggled;
}

/* ================================================================
 * Odkaz v textu
 * ================================================================ */

/** @brief Obdélník (x0, y0, x1, y1) posledního odkazu ui_link() nakresleného s podtržením (pro testy). */
static ImVec4 s_link_underlined_rect(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief Číslo snímku ImGui, ve kterém se s_link_underlined_rect zapsal; -1 = ještě nikdy. */
static int s_link_underlined_frame = -1;
/** @brief Kontext ImGui, ke kterému s_link_underlined_frame patří (testy střídají kontexty). */
static ImGuiContext *s_link_underlined_ctx = NULL;

ImVec4 ui_link_test_underlined_rect(void)
{
    if (s_link_underlined_ctx != GImGui || s_link_underlined_frame != GImGui->FrameCount)
        return ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    return s_link_underlined_rect;
}

bool ui_link(const char *label)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !label) return false;
    const ImGuiID id = window->GetID(label);
    const char *label_end = ImGui::FindRenderedTextEnd(label);

    /* plocha je jen text: výška řádku textu, žádný rámeček ani odsazení */
    const ImVec2 pos(window->DC.CursorPos.x, window->DC.CursorPos.y + window->DC.CurrLineTextBaseOffset);
    const ImVec2 size = ImGui::CalcTextSize(label, label_end, false);
    const ImRect bb(pos, ImVec2(pos.x + size.x, pos.y + size.y));
    ImGui::ItemSize(size, 0.0f);
    if (!ImGui::ItemAdd(bb, id)) return false;

    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    ImGui::RenderNavCursor(bb, id);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    /* barva odkazů z tokenů (ImGuiCol_TextLink = UI_COL_ACCENT_TEXT, ui_theme.cpp); podtržení jen pod myší a při stisku */
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_TextLink);
    if (hovered || held) {
        /* linka v dolní části řádku textu, uvnitř plochy prvku (neprodlužuje řádek) */
        const float bw = ui_border_px();
        const float line_y = floorf(bb.Max.y - bw);
        window->DrawList->AddRectFilled(ImVec2(bb.Min.x, line_y), ImVec2(bb.Max.x, line_y + bw), col);
        s_link_underlined_rect = ImVec4(bb.Min.x, bb.Min.y, bb.Max.x, bb.Max.y);
        s_link_underlined_frame = GImGui->FrameCount;
        s_link_underlined_ctx = GImGui;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::RenderText(bb.Min, label, label_end, false);
    ImGui::PopStyleColor();
    return pressed;
}

/* ================================================================
 * Klávesový štítek
 * ================================================================ */

void ui_keycap(const char *keys)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !keys || !*keys) return;

    /* řádek textu základního písma, na který se štítek svisle středí */
    const float line_h = ImGui::GetFontSize();
    const float line_off = window->DC.CurrLineTextBaseOffset;

    const std::string shown = ui_shortcut_text(keys);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const ImVec2 ts = ImGui::CalcTextSize(shown.c_str(), NULL, false);
    const float h = floorf(ImGui::GetFontSize() + 2.0f * ui_px(UI_KEYCAP_PAD_Y));
    float w = ceilf(ts.x) + 2.0f * ui_px(UI_KEYCAP_PAD_X);
    if (w < h) w = h;

    float off = floorf(line_off + (line_h - h) * 0.5f);
    if (off < 0.0f) off = 0.0f;
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(ImVec2(pos.x, pos.y + off), ImVec2(pos.x + w, pos.y + off + h));
    /* položka sahá od horní hrany řádku, aby se řádek nezmenšil; účaří se předává dál */
    ImGui::ItemSize(ImVec2(w, off + h), line_off);
    if (ImGui::ItemAdd(bb, 0)) {
        ImDrawList *dl = window->DrawList;
        dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER_STRONG), ui_px(UI_KEYCAP_RADIUS), ui_border_px());
        dl->AddText(ImVec2(floorf(bb.Min.x + (w - ts.x) * 0.5f), floorf(bb.Min.y + (h - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), shown.c_str());
    }
    ImGui::PopFont();
}

void ui_hint_keycap(const char *keys, const char *text)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const bool has_keys = keys && *keys;
    const bool has_text = text && *text;
    if (!has_keys && !has_text) return;

    /* pravý okraj obsahu okna vůči oknu: mez zalomení textu (nezávisí na šířce dosavadního obsahu) */
    const float wrap_x = window->DC.CursorPos.x + floorf(ImGui::GetContentRegionAvail().x) - window->Pos.x + window->Scroll.x;
    ImGui::BeginGroup();
    float cap_y = window->DC.CursorPos.y, cap_h = 0.0f;
    if (has_keys) {
        /* štítek bez posunu na řádek textu: řádek nápovědy začíná jeho horní hranou */
        window->DC.CurrLineTextBaseOffset = 0.0f;
        /* ui_keycap() středí na řádek výšky základního písma; je-li štítek nižší, posune se dolů a text s ním */
        ui_keycap(keys);
        cap_y = ImGui::GetItemRectMin().y;
        cap_h = ImGui::GetItemRectSize().y;
        if (has_text) ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    }
    if (has_text) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const float fs = ImGui::GetFontSize();
        /* první řádek textu svisle na střed štítku; další řádky pod začátkem textu */
        window->DC.CursorPos.y = cap_y + floorf((cap_h > fs) ? (cap_h - fs) * 0.5f : 0.0f);
        window->DC.CurrLineTextBaseOffset = 0.0f;
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
        ImGui::PushTextWrapPos(wrap_x);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
    ImGui::EndGroup();
}

/* ================================================================
 * Řádek seznamu
 * ================================================================ */

float ui_list_row_fit_width(float icon_w, const char *label)
{
    const float pad = ui_px(UI_LIST_ROW_PAD_X);
    const float text = label ? ImGui::CalcTextSize(label, NULL, false).x : 0.0f;
    /* stejné složení jako v ui_list_row(): okraj, ikona, okraj, text, okraj, zaškrtnutí, okraj */
    return pad + ((icon_w > 0.0f) ? ui_px(icon_w) + pad : 0.0f) + ceilf(text) + 1.0f + pad + ui_px(UI_LIST_ROW_CHECK) + pad;
}

bool ui_list_row(const char *id_str, ImTextureID icon, float icon_w, float icon_h, const char *label, bool selected)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str) return false;
    const ImGuiID id = window->GetID(id_str);

    const float h = ui_px(UI_LIST_ROW_H);
    const float w = floorf(uw_has_next_width() ? ImGui::CalcItemWidth() : ImGui::GetContentRegionAvail().x);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + h));
    /* řádky na sebe navazují bez mezery */
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    ImGui::ItemSize(bb.GetSize(), uw_text_offset(h));
    ImGui::PopStyleVar();
    if (!ImGui::ItemAdd(bb, id)) return false;

    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    const bool disabled = uw_is_disabled();

    const float rounding = ui_px(UI_RADIUS_CONTROL);
    const float pad = ui_px(UI_LIST_ROW_PAD_X);
    ImDrawList *dl = window->DrawList;
    ImGui::RenderNavCursor(bb, id);
    if (selected) {
        dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_SELECTED), rounding);
        /* akcentní pruh vlevo: zaoblený obdélník oříznutý na šířku pruhu */
        const float bar = ui_px(UI_ACCENT_LINE_W) + ui_border_px();
        dl->PushClipRect(bb.Min, ImVec2(bb.Min.x + bar, bb.Max.y), true);
        dl->AddRectFilled(bb.Min, ImVec2(bb.Min.x + 2.0f * rounding + bar, bb.Max.y), ui_col(UI_COL_ACCENT), rounding, ImDrawFlags_RoundCornersLeft);
        dl->PopClipRect();
    } else if (!disabled && (hovered || held)) {
        dl->AddRectFilled(bb.Min, bb.Max, ui_col(held ? UI_COL_PRESSED : UI_COL_RAISED), rounding);
    }

    float x = bb.Min.x + pad;
    if (icon_w > 0.0f) {
        const float iw = ui_px(icon_w), ih = ui_px(icon_h);
        if (icon != ImTextureID_Invalid && ih > 0.0f) {
            const ImVec2 imin(x, floorf(bb.Min.y + (h - ih) * 0.5f));
            dl->AddImage(ImTextureRef(icon), imin, ImVec2(imin.x + iw, imin.y + ih), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), ui_col(IM_COL32_WHITE));
        }
        x += iw + pad;
    }
    /* vpravo místo pro zaškrtnutí, i u nevybraného řádku (text se při změně výběru nepřelévá) */
    const float check = ui_px(UI_LIST_ROW_CHECK);
    const float text_max = bb.Max.x - pad - check - pad - x;
    uw_render_text(dl, ImVec2(x, bb.Min.y + uw_text_offset(h)), text_max, label, ui_col(UI_COL_TEXT));
    if (selected) ui_draw_icon(dl, ImVec2(bb.Max.x - pad - check, floorf(bb.Min.y + (h - check) * 0.5f)), check, ICON_LC_CHECK, ui_col(UI_COL_ACCENT));
    return pressed && !disabled;
}

/* ================================================================
 * Přepínací štítky
 * ================================================================ */

/** @brief [test] Rámy štítků naposledy kreslené řady. */
static ImVec4 s_test_chip_rects[UI_CHIPS_MAX];
/** @brief [test] Počet platných položek s_test_chip_rects. */
static int s_test_chip_count = 0;

/**
 * @brief Šířka jednoho štítku: nejširší popisek neproporcionálním písmem s okraji, nejméně výška prvku.
 * @param labels Popisky.
 * @param count  Počet popisků.
 * @return Šířka v pixelech.
 */
static float uw_chip_width(const char *const *labels, int count)
{
    UiMonoFontScope mono;
    float w = 0.0f;
    for (int i = 0; i < count; i++) {
        const float t = ImGui::CalcTextSize(labels[i] ? labels[i] : "", NULL, false).x;
        if (t > w) w = t;
    }
    w = ceilf(w) + 2.0f * ui_px(UI_CHIP_PAD_X);
    const float h = ui_px(UI_CONTROL_H);
    return (w < h) ? h : w;
}

float ui_toggle_chips_fit_width(const char *const *labels, int count)
{
    if (!labels || count < 1) return 0.0f;
    if (count > UI_CHIPS_MAX) count = UI_CHIPS_MAX;
    return (float)count * uw_chip_width(labels, count) + (float)(count - 1) * ui_px(UI_ROW_GAP);
}

bool ui_toggle_chips(const char *id_str, const char *const *labels, bool *states, int count)
{
    return ui_toggle_chips_ex(id_str, labels, states, count, 0u);
}

bool ui_toggle_chips_ex(const char *id_str, const char *const *labels, bool *states, int count, unsigned int disabled_mask)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !labels || !states || count < 1) return false;
    IM_ASSERT(count <= UI_CHIPS_MAX && "ui_toggle_chips: too many chips");
    if (count > UI_CHIPS_MAX) count = UI_CHIPS_MAX;
    ImGuiContext &g = *GImGui;

    const float h = ui_px(UI_CONTROL_H);
    const float chip_w = uw_chip_width(labels, count);
    float gap = ui_px(UI_ROW_GAP);
    if (uw_has_next_width() && count > 1) {
        /* zadaná šířka: štítky se rozloží od levé hrany k pravé */
        const float spread = (floorf(ImGui::CalcItemWidth()) - (float)count * chip_w) / (float)(count - 1);
        if (spread > gap) gap = spread;
    }
    g.NextItemData.ClearFlags();

    const float rounding = ui_px(UI_RADIUS_CONTROL);
    const float bw = ui_border_px();
    const float line_w = ui_px(UI_ACCENT_LINE_W);
    const ImVec2 origin = window->DC.CursorPos;
    ImDrawList *dl = window->DrawList;
    const bool disabled = uw_is_disabled();
    bool changed = false;

    ImGui::BeginGroup();
    ImGui::PushID(id_str);
    UiMonoFontScope mono;
    for (int i = 0; i < count; i++) {
        const float x0 = floorf(origin.x + (float)i * (chip_w + gap));
        const ImRect bb(ImVec2(x0, origin.y), ImVec2(x0 + chip_w, origin.y + h));
        const ImGuiID id = window->GetID(i);
        /* zakázaný štítek: příznak položky (ButtonBehavior nereaguje, navigace ho přeskočí) a průhlednost kresby */
        const bool chip_off = (i < 32) && ((disabled_mask >> i) & 1u) != 0;
        const bool chip_disabled = disabled || chip_off;
        if (chip_off) ImGui::BeginDisabled(true);
        window->DC.CursorPos = bb.Min;
        if (i > 0) ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        ImGui::ItemSize(bb.GetSize(), uw_text_offset(h));
        const bool added = ImGui::ItemAdd(bb, id);
        if (i > 0) ImGui::PopItemFlag();
        s_test_chip_rects[i] = ImVec4(bb.Min.x, bb.Min.y, bb.Max.x, bb.Max.y);
        if (i + 1 < count) ImGui::SameLine(0.0f, 0.0f);
        if (!added) {
            if (chip_off) ImGui::EndDisabled();
            continue;
        }

        bool hovered = false, held = false;
        const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
        if (pressed && !chip_disabled) {
            states[i] = !states[i];
            changed = true;
            ImGui::MarkItemEdited(id);
        }
        const bool on = states[i];

        ImGui::RenderNavCursor(bb, id);
        if (!chip_disabled && held) dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_PRESSED), rounding);
        else if (on) dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_SELECTED), rounding);
        else if (!chip_disabled && hovered) dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_RAISED), rounding);
        /* zapnutý stav má navíc linku u spodní hrany: je poznat i bez barvy */
        if (on) dl->AddRectFilled(ImVec2(bb.Min.x + rounding, bb.Max.y - bw - line_w), ImVec2(bb.Max.x - rounding, bb.Max.y - bw), ui_col(UI_COL_ACCENT));
        dl->AddRect(bb.Min, bb.Max, ui_col(on ? UI_COL_ACCENT : UI_COL_BORDER_CONTROL), rounding, bw);

        const char *label = labels[i] ? labels[i] : "";
        const ImVec2 ts = ImGui::CalcTextSize(label, NULL, false);
        dl->AddText(ImVec2(floorf(bb.Min.x + (chip_w - ts.x) * 0.5f), floorf(bb.Min.y + uw_text_offset(h))),
                    ui_col(on ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY), label);
        if (chip_off) ImGui::EndDisabled();
    }
    s_test_chip_count = count;
    ImGui::PopID();
    ImGui::EndGroup();
    return changed;
}

ImVec4 ui_widgets_test_chip_rect(int index)
{
    if (index < 0 || index >= s_test_chip_count) return ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    return s_test_chip_rects[index];
}

/* ================================================================
 * Číselná pole hex a desítkově
 * ================================================================ */

/** @brief Největší počet znaků textu číselného pole (bez ukončovací nuly). */
#define UW_NUM_TEXT_MAX 10

/** @brief ID číselného pole, do kterého uživatel právě píše; 0 = žádné. */
static ImGuiID s_num_edit_id = 0;
/** @brief Číslo snímku, ve kterém bylo pole s_num_edit_id naposledy aktivní. */
static int s_num_edit_frame = -1;
/** @brief Rozepsaný text pole s_num_edit_id (stav z posledního snímku, kdy bylo aktivní). */
static char s_num_edit_text[UW_NUM_TEXT_MAX + 1] = "";
/** @brief Hodnota pole s_num_edit_id z doby před úpravou (vrací ji Esc). */
static unsigned int s_num_edit_revert = 0;
/** @brief Hodnota určující šířku příštího ui_hexdec_field(); 0 = podle jeho max. */
static unsigned int s_hexdec_next_layout_max = 0;
/** @brief [test] Rám hex pole naposledy kresleného ui_hexdec_field(). */
static ImVec4 s_test_hexdec_hex(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Rám desítkového pole naposledy kresleného ui_hexdec_field(). */
static ImVec4 s_test_hexdec_dec(0.0f, 0.0f, 0.0f, 0.0f);

/**
 * @brief Filtr znaků desítkového pole: jen číslice 0 až 9.
 * @param data Data zpětného volání ImGui (EventChar).
 * @return 0 = znak přijmout, 1 = zahodit.
 */
static int uw_num_filter_digits(ImGuiInputTextCallbackData *data)
{
    return (data->EventChar >= '0' && data->EventChar <= '9') ? 0 : 1;
}

/**
 * @brief Počet číslic hodnoty v dané soustavě.
 * @param v    Hodnota.
 * @param base Soustava (10 nebo 16).
 * @return Počet číslic, nejméně 1.
 */
static int uw_num_digits(unsigned int v, unsigned int base)
{
    int n = 1;
    while (v >= base) {
        v /= base;
        n++;
    }
    return n;
}

/**
 * @brief Šířka číselného pole pro daný počet znaků neproporcionálního písma (text + okraje + místo pro kurzor).
 * @param chars Počet znaků.
 * @return Šířka v pixelech.
 */
static float uw_num_field_width(int chars)
{
    UiMonoFontScope mono;
    const float digit = ImGui::CalcTextSize("0", NULL, false).x;
    return ceilf(digit * (float)chars) + 2.0f * ui_px(UI_CONTROL_PAD_X) + ui_px(UI_NUM_FIELD_SLACK);
}

/**
 * @brief Převede text číselného pole na hodnotu oříznutou do rozsahu.
 * @param text Text pole (jen číslice dané soustavy; prázdný = 0).
 * @param base Soustava (10 nebo 16).
 * @param max  Největší hodnota.
 * @return Hodnota 0 až @p max.
 */
static unsigned int uw_num_parse(const char *text, int base, unsigned int max)
{
    const unsigned long long v = strtoull(text, NULL, base);
    return (v > (unsigned long long)max) ? max : (unsigned int)v;
}

/**
 * @brief Jádro číselných polí: textové pole ImGui nad hodnotou bez znaménka.
 *
 * Kreslí ImGui::InputText() neproporcionálním písmem se současným stylem
 * (rám a okraje nastavuje volající). Mimo úpravu ukazuje hodnotu, při
 * úpravě drží rozepsaný text ImGui. Hodnota se mění hned při psaní
 * (oříznutá do rozsahu); po dokončení pole se zapíše oříznutá hodnota
 * z posledního textu, Esc vrátí hodnotu z doby před úpravou.
 *
 * Nevolá ImGui::MarkItemEdited(): pole si úpravu hlásí samo, dokud je aktivní.
 *
 * @param label     ID pole ("##hex").
 * @param value     Hodnota.
 * @param max       Největší hodnota.
 * @param base      Soustava: 10 nebo 16.
 * @param pad       Počet číslic, na který se hex hodnota doplní nulami (u desítkové se nepoužije).
 * @param max_chars Největší počet znaků, které pole přijme (nejvýš UW_NUM_TEXT_MAX).
 * @param width     Šířka pole v pixelech.
 * @return true = hodnota se v tomto snímku změnila.
 */
static bool uw_num_input(const char *label, unsigned int *value, unsigned int max, int base, int pad, int max_chars, float width)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImGuiContext &g = *GImGui;
    const ImGuiID input_id = window->GetID(label);
    if (max_chars > UW_NUM_TEXT_MAX) max_chars = UW_NUM_TEXT_MAX;
    if (max_chars < 1) max_chars = 1;

    const unsigned int old = *value;
    char buf[UW_NUM_TEXT_MAX + 1];
    if (base == 16) snprintf(buf, sizeof(buf), "%0*X", pad, old);
    else snprintf(buf, sizeof(buf), "%u", old);
    /* hodnota širší než pole (chyba volajícího): text se zkrátí zleva, aby se vešel */
    const size_t len = strlen(buf);
    if (len > (size_t)max_chars) memmove(buf, buf + (len - (size_t)max_chars), (size_t)max_chars + 1);

    const bool was_editing = s_num_edit_id == input_id && s_num_edit_frame == g.FrameCount - 1;
    bool edited = false;
    {
        UiMonoFontScope mono;
        ImGui::SetNextItemWidth(width);
        if (base == 16) {
            edited = ImGui::InputText(label, buf, (size_t)max_chars + 1,
                                      ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_AutoSelectAll);
        } else {
            edited = ImGui::InputText(label, buf, (size_t)max_chars + 1, ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_AutoSelectAll,
                                      uw_num_filter_digits);
        }
    }

    unsigned int nv = old;
    if (g.ActiveId == input_id) {
        /* uživatel píše: hodnota se mění hned, text pole zůstává jeho */
        if (!was_editing) s_num_edit_revert = old;
        snprintf(s_num_edit_text, sizeof(s_num_edit_text), "%s", buf);
        s_num_edit_id = input_id;
        s_num_edit_frame = g.FrameCount;
        nv = uw_num_parse(buf, base, max);
    } else if (was_editing) {
        /* pole bylo dokončeno (Enter, Tab, klik jinam); Esc vrací původní hodnotu */
        s_num_edit_id = 0;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) nv = s_num_edit_revert;
        else nv = uw_num_parse(edited ? buf : s_num_edit_text, base, max);
    }
    if (nv == old) return false;
    *value = nv;
    return true;
}

/**
 * @brief Hex pole s předponou "0x" uvnitř rámu.
 *
 * @param label  ID textového pole.
 * @param value  Hodnota.
 * @param max    Největší hodnota.
 * @param digits Počet číslic, na který se hodnota doplňuje nulami a podle kterého se počítá šířka.
 * @param max_chars Největší počet znaků, které pole přijme.
 * @param[out] rect Rám pole včetně předpony; smí být NULL.
 * @return true = hodnota se změnila.
 * @post Poslední položkou ImGui je celé pole (skupina).
 */
static bool uw_hex_prefixed(const char *label, unsigned int *value, unsigned int max, int digits, int max_chars, ImVec4 *rect)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImGuiContext &g = *GImGui;
    const float h = ui_px(UI_CONTROL_H);
    const float pad_x = ui_px(UI_CONTROL_PAD_X);
    const float rounding = ui_px(UI_RADIUS_CONTROL);
    float prefix_w = 0.0f;
    {
        UiMonoFontScope mono;
        prefix_w = ceilf(ImGui::CalcTextSize("0x", NULL, false).x);
    }
    /* textové pole bez levého okraje navazuje na předponu */
    const float input_w = uw_num_field_width(digits) - pad_x;
    const float lead_w = pad_x + prefix_w;
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + lead_w + input_w, pos.y + h));
    const ImGuiID input_id = window->GetID(label);
    ImDrawList *dl = window->DrawList;

    ImGui::BeginGroup();
    /* rám přes předponu i pole; plocha podle stavu textového pole z minulého snímku */
    const bool active = g.ActiveId == input_id;
    const bool hovered = g.HoveredIdPreviousFrame == input_id;
    dl->AddRectFilled(bb.Min, bb.Max, ImGui::GetColorU32(active ? ImGuiCol_FrameBgActive : (hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg)), rounding);
    {
        UiMonoFontScope mono;
        dl->AddText(ImVec2(floorf(pos.x + pad_x), floorf(pos.y + uw_text_offset(h))), ui_col(UI_COL_TEXT_SECONDARY), "0x");
    }
    ImGui::Dummy(ImVec2(lead_w, h));
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, ImGui::GetStyle().FramePadding.y));
    const bool changed = uw_num_input(label, value, max, 16, digits, max_chars, input_w);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3);
    dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, ui_border_px());
    ImGui::EndGroup();
    if (rect) *rect = ImVec4(bb.Min.x, bb.Min.y, bb.Max.x, bb.Max.y);
    return changed;
}

void ui_hexdec_set_next_layout_max(unsigned int layout_max)
{
    s_hexdec_next_layout_max = layout_max;
}

float ui_hexdec_field_width(unsigned int layout_max)
{
    float prefix_w = 0.0f;
    {
        UiMonoFontScope mono;
        prefix_w = ceilf(ImGui::CalcTextSize("0x", NULL, false).x);
    }
    return prefix_w + uw_num_field_width(uw_num_digits(layout_max, 16)) + ui_px(UI_ROW_GAP) + uw_num_field_width(uw_num_digits(layout_max, 10));
}

bool ui_hexdec_field(const char *id_str, unsigned int *value, unsigned int max)
{
    const unsigned int layout_max = (s_hexdec_next_layout_max > max) ? s_hexdec_next_layout_max : max;
    s_hexdec_next_layout_max = 0;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !value) return false;
    GImGui->NextItemData.ClearFlags();

    const int hex_digits = uw_num_digits(layout_max, 16);
    const int dec_digits = uw_num_digits(layout_max, 10);
    ImGui::BeginGroup();
    ImGui::PushID(id_str);
    ui_layout_push();
    bool changed = uw_hex_prefixed("##hex", value, max, hex_digits, 8, &s_test_hexdec_hex);
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    if (uw_num_input("##dec", value, max, 10, 0, UW_NUM_TEXT_MAX, uw_num_field_width(dec_digits))) changed = true;
    s_test_hexdec_dec = ImVec4(ImGui::GetItemRectMin().x, ImGui::GetItemRectMin().y, ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y);
    ui_layout_pop();
    ImGui::PopID();
    ImGui::EndGroup();
    return changed;
}

void ui_widgets_test_hexdec_rects(ImVec4 *hex, ImVec4 *dec)
{
    if (hex) *hex = s_test_hexdec_hex;
    if (dec) *dec = s_test_hexdec_dec;
}

/**
 * @brief Největší hodnota hex pole o daném počtu číslic.
 * @param digits Počet číslic 1 až 8.
 * @return 16^digits - 1.
 */
static unsigned int uw_hex_digits_max(int digits)
{
    return (digits >= 8) ? 0xFFFFFFFFu : ((1u << (4 * digits)) - 1u);
}

bool ui_hex_field(const char *id_str, unsigned int *value, int digits)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !value) return false;
    GImGui->NextItemData.ClearFlags();
    if (digits < 1) digits = 1;
    if (digits > 8) digits = 8;
    ImGui::PushID(id_str);
    ui_layout_push();
    const bool changed = uw_num_input("##hex", value, uw_hex_digits_max(digits), 16, digits, digits, uw_num_field_width(digits));
    ui_layout_pop();
    ImGui::PopID();
    return changed;
}

bool ui_hex_field_prefixed(const char *id_str, unsigned int *value, int digits)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !value) return false;
    GImGui->NextItemData.ClearFlags();
    if (digits < 1) digits = 1;
    if (digits > 8) digits = 8;
    ImGui::PushID(id_str);
    ui_layout_push();
    const bool changed = uw_hex_prefixed("##hex", value, uw_hex_digits_max(digits), digits, digits, NULL);
    ui_layout_pop();
    ImGui::PopID();
    return changed;
}

bool ui_dec_field(const char *id_str, unsigned int *value, unsigned int max)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id_str || !value) return false;
    GImGui->NextItemData.ClearFlags();
    ImGui::PushID(id_str);
    ui_layout_push();
    const bool changed = uw_num_input("##dec", value, max, 10, 0, UW_NUM_TEXT_MAX, uw_num_field_width(uw_num_digits(max, 10)));
    ui_layout_pop();
    ImGui::PopID();
    return changed;
}

/* ================================================================
 * Informační řádek
 * ================================================================ */

/** @brief [test] Levá hrana hodnoty naposledy kresleného informačního řádku. */
static float s_test_info_value_x = 0.0f;

/**
 * @brief Nakreslí jméno informačního řádku a vrátí levou hranu sloupce hodnot.
 *
 * Sloupec jmen má šířku nejširšího jména z minulého snímku (v tomto snímku
 * nejméně dosud nejširšího); stav drží úložiště okna pod současným
 * zásobníkem ID, takže ho sdílejí všechny druhy informačních řádků.
 *
 * @param window Současné okno.
 * @param name   Jméno údaje (ne NULL).
 * @return Souřadnice x hodnoty v pixelech obrazovky (celé číslo).
 * @pre Platí písmo UI_FONT_SMALL; kurzor okna je na začátku řádku.
 */
static float uw_info_row_name(ImGuiWindow *window, const char *name)
{
    ImGuiContext &g = *GImGui;
    const float name_w = ceilf(ImGui::CalcTextSize(name, NULL, false).x);
    ImGuiStorage *st = window->DC.StateStorage;
    const ImGuiID key_frame = window->GetID("##ui_info_frame");
    const ImGuiID key_last = window->GetID("##ui_info_last");
    const ImGuiID key_cur = window->GetID("##ui_info_cur");
    if (st->GetInt(key_frame, -1) != g.FrameCount) {
        st->SetFloat(key_last, st->GetFloat(key_cur, 0.0f));
        st->SetFloat(key_cur, 0.0f);
        st->SetInt(key_frame, g.FrameCount);
    }
    float cur = st->GetFloat(key_cur, 0.0f);
    if (name_w > cur) {
        cur = name_w;
        st->SetFloat(key_cur, cur);
    }
    const float last = st->GetFloat(key_last, 0.0f);
    const float col_w = (last > cur) ? last : cur;
    const ImVec2 pos = window->DC.CursorPos;
    window->DrawList->AddText(ImVec2(floorf(pos.x), floorf(pos.y)), ui_col(UI_COL_TEXT_SECONDARY), name);
    return floorf(pos.x + col_w + ui_px(UI_INFO_NAME_GAP));
}

/**
 * @brief Token barvy textu pro stav.
 * @param status Stav.
 * @param idle   Token pro UI_STATUS_IDLE (a pro UI_STATUS_OK u informačního řádku volí volající sám).
 * @return Token UI_COL_*.
 */
static ImU32 uw_status_text_col(en_UI_STATUS status, ImU32 idle)
{
    switch (status) {
    case UI_STATUS_OK: return UI_COL_GREEN_TEXT;
    case UI_STATUS_WARN: return UI_COL_AMBER;
    case UI_STATUS_ERROR:
    case UI_STATUS_REC: return UI_COL_RED_TEXT;
    case UI_STATUS_IDLE: break;
    }
    return idle;
}

void ui_info_row_wrapped(const char *name, const char *value, bool mono, en_UI_STATUS tone)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!name) name = "";
    if (!value) value = "";

    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float fs = ImGui::GetFontSize();
    const ImVec2 pos = window->DC.CursorPos;
    const float right = pos.x + floorf(ImGui::GetContentRegionAvail().x);
    const float value_x = uw_info_row_name(window, name);
    float wrap_w = right - value_x;
    if (wrap_w < ui_px(UI_PATH_FIELD_MIN_W)) wrap_w = ui_px(UI_PATH_FIELD_MIN_W);
    const ImU32 col = (tone == UI_STATUS_WARN || tone == UI_STATUS_ERROR) ? uw_status_text_col(tone, UI_COL_TEXT) : UI_COL_TEXT;
    ImVec2 ts(0.0f, fs);
    {
        ImFont *font = mono ? ui_font_mono() : NULL;
        if (font) ImGui::PushFont(font, 0.0f);
        if (*value) {
            ts = ImGui::CalcTextSize(value, NULL, false, wrap_w);
            window->DrawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(value_x, floorf(pos.y)), ui_col(col), value, NULL, wrap_w);
        }
        if (font) ImGui::PopFont();
    }
    const float h = (ts.y > fs) ? ts.y : fs;
    const ImRect bb(pos, ImVec2(value_x + ceilf(ts.x), pos.y + ceilf(h)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, ui_px(UI_INFO_ROW_GAP)));
    ImGui::ItemSize(bb.GetSize());
    ImGui::PopStyleVar();
    ImGui::ItemAdd(bb, 0);
    ImGui::PopFont();
    s_test_info_value_x = value_x;
}

void ui_info_row_path(const char *name, const char *path)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!name) name = "";

    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const ImVec2 pos = window->DC.CursorPos;
    const float right = pos.x + floorf(ImGui::GetContentRegionAvail().x);
    const float value_x = uw_info_row_name(window, name);
    float max_w = right - value_x;
    if (max_w < ui_px(UI_PATH_FIELD_MIN_W)) max_w = ui_px(UI_PATH_FIELD_MIN_W);
    window->DC.CursorPos = ImVec2(value_x, pos.y);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, ui_px(UI_INFO_ROW_GAP)));
    ui_path_text(path, max_w);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    s_test_info_value_x = value_x;
}

void ui_info_row(const char *name, const char *value, bool mono)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    ImGuiContext &g = *GImGui;
    if (!name) name = "";
    if (!value) value = "";

    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float fs = ImGui::GetFontSize();
    const float name_w = ceilf(ImGui::CalcTextSize(name, NULL, false).x);

    /* sloupec jmen: nejširší jméno z minulého snímku, v tomto snímku nejméně dosud nejširší */
    ImGuiStorage *st = window->DC.StateStorage;
    const ImGuiID key_frame = window->GetID("##ui_info_frame");
    const ImGuiID key_last = window->GetID("##ui_info_last");
    const ImGuiID key_cur = window->GetID("##ui_info_cur");
    if (st->GetInt(key_frame, -1) != g.FrameCount) {
        st->SetFloat(key_last, st->GetFloat(key_cur, 0.0f));
        st->SetFloat(key_cur, 0.0f);
        st->SetInt(key_frame, g.FrameCount);
    }
    float cur = st->GetFloat(key_cur, 0.0f);
    if (name_w > cur) {
        cur = name_w;
        st->SetFloat(key_cur, cur);
    }
    const float last = st->GetFloat(key_last, 0.0f);
    const float col_w = (last > cur) ? last : cur;

    const ImVec2 pos = window->DC.CursorPos;
    const float value_x = floorf(pos.x + col_w + ui_px(UI_INFO_NAME_GAP));
    ImDrawList *dl = window->DrawList;
    dl->AddText(ImVec2(floorf(pos.x), floorf(pos.y)), ui_col(UI_COL_TEXT_SECONDARY), name);
    float value_w = 0.0f;
    {
        ImFont *font = mono ? ui_font_mono() : NULL;
        if (font) ImGui::PushFont(font, 0.0f);
        value_w = ceilf(ImGui::CalcTextSize(value, NULL, false).x);
        dl->AddText(ImVec2(value_x, floorf(pos.y)), ui_col(UI_COL_TEXT), value);
        if (font) ImGui::PopFont();
    }
    const ImRect bb(pos, ImVec2(value_x + value_w, pos.y + ceilf(fs)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, ui_px(UI_INFO_ROW_GAP)));
    ImGui::ItemSize(bb.GetSize());
    ImGui::PopStyleVar();
    ImGui::ItemAdd(bb, 0);
    ImGui::PopFont();
    s_test_info_value_x = value_x;
}

float ui_widgets_test_info_value_x(void)
{
    return s_test_info_value_x;
}

/* ================================================================
 * Tabulka se společným stylem
 * ================================================================ */

/** @brief Počet barev stylu, které ui_table_begin_ex() vkládá. */
#define UW_TABLE_COLORS 5
/** @brief Počet proměnných stylu, které ui_table_begin_ex() vkládá (mimo ui_layout_push()). */
#define UW_TABLE_VARS 1

bool ui_table_begin(const char *id, int columns)
{
    return ui_table_begin_ex(id, columns, UI_TABLE_ROW_H);
}

bool ui_table_begin_ex(const char *id, int columns, float row_h_logical)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !id || columns < 1) return false;

    ui_layout_push();
    /* svislý okraj buňky doplňuje výšku ovládacího prvku na výšku řádku */
    float pad_y = floorf((ui_px(row_h_logical) - ui_px(UI_CONTROL_H)) * 0.5f);
    if (pad_y < 0.0f) pad_y = 0.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ui_px(UI_TABLE_CELL_PAD_X), pad_y));
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, UI_COL_RAISED);
    ImGui::PushStyleColor(ImGuiCol_TableRowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, UI_COL_CARD);
    ImGui::PushStyleColor(ImGuiCol_TableBorderLight, UI_COL_BORDER);
    ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, UI_COL_BORDER);
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_SizingFixedFit |
                                  ImGuiTableFlags_NoSavedSettings;
    if (!ImGui::BeginTable(id, columns, flags)) {
        ImGui::PopStyleColor(UW_TABLE_COLORS);
        ImGui::PopStyleVar(UW_TABLE_VARS);
        ui_layout_pop();
        return false;
    }
    return true;
}

void ui_table_headers(void)
{
    const int columns = ImGui::TableGetColumnCount();
    if (columns <= 0) return;
    const float h = ui_px(UI_CONTROL_H);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float fs = ImGui::GetFontSize();
    for (int c = 0; c < columns; c++) {
        if (!ImGui::TableSetColumnIndex(c)) continue;
        const char *name = ImGui::TableGetColumnName(c);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 ts = ImGui::CalcTextSize(name, NULL, true);
        ImGui::GetWindowDrawList()->AddText(ImVec2(floorf(p.x), floorf(p.y + (h - fs) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), name,
                                            ImGui::FindRenderedTextEnd(name));
        ImGui::Dummy(ImVec2(ceilf(ts.x), h));
    }
    ImGui::PopFont();
}

void ui_table_row(void)
{
    ImGui::TableNextRow();
}

void ui_table_text(const char *text, bool mono, bool secondary)
{
    if (!text) return;
    ImFont *font = mono ? ui_font_mono() : NULL;
    if (font) ImGui::PushFont(font, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, secondary ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    if (font) ImGui::PopFont();
}

void ui_table_end(void)
{
    ImGui::EndTable();
    ImGui::PopStyleColor(UW_TABLE_COLORS);
    ImGui::PopStyleVar(UW_TABLE_VARS);
    ui_layout_pop();
}

/* ================================================================
 * Kontrolka a stavový pruh
 * ================================================================ */

void ui_draw_sampler_nearest_begin(ImDrawList *dl)
{
    const ImDrawCallback cb = ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest;
    if (cb != NULL)
    {
        dl->AddCallback(cb, NULL);
    };
}

void ui_draw_sampler_nearest_end(ImDrawList *dl)
{
    const ImDrawCallback cb = ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear;
    if (cb != NULL)
    {
        dl->AddCallback(cb, NULL);
    };
}

void ui_led_draw(ImDrawList *dl, ImVec2 min, float d, en_UI_STATUS status)
{
    const ImVec2 c(min.x + d * 0.5f, min.y + d * 0.5f);
    const float r = d * 0.5f;
    switch (status) {
    case UI_STATUS_OK: dl->AddCircleFilled(c, r, ui_col(UI_COL_GREEN)); break;
    case UI_STATUS_WARN: dl->AddCircleFilled(c, r, ui_col(UI_COL_AMBER)); break;
    case UI_STATUS_ERROR:
    case UI_STATUS_REC: dl->AddCircleFilled(c, r, ui_col(UI_COL_RED)); break;
    case UI_STATUS_IDLE:
    default: {
        const float t = ui_px(UI_LED_RING_W);
        dl->AddCircle(c, r - t * 0.5f, ui_col(UI_COL_TEXT_SECONDARY), 0, t);
        break;
    }
    }
}

void ui_led(en_UI_STATUS status)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const float d = ui_px(UI_LED_SIZE);
    /* řádek textu základního písma, na který se kontrolka svisle středí */
    const float line_h = ImGui::GetFontSize();
    const float line_off = window->DC.CurrLineTextBaseOffset;
    float off = floorf(line_off + (line_h - d) * 0.5f);
    if (off < 0.0f) off = 0.0f;
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(ImVec2(pos.x, pos.y + off), ImVec2(pos.x + d, pos.y + off + d));
    /* položka sahá od horní hrany řádku, aby se řádek nezmenšil; účaří se předává dál */
    ImGui::ItemSize(ImVec2(d, off + d), line_off);
    if (ImGui::ItemAdd(bb, 0)) ui_led_draw(window->DrawList, bb.Min, d, status);
}

void ui_status_strip(en_UI_STATUS status, const char *label, const char *value)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const float avail = floorf(ImGui::GetContentRegionAvail().x);
    const float h = ui_px(UI_STATUS_STRIP_H);
    const float pad = ui_px(UI_STATUS_STRIP_PAD_X);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + avail, pos.y + h));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, 0)) return;

    ImDrawList *dl = window->DrawList;
    const float rounding = ui_px(UI_RADIUS_CONTROL);
    dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_CARD), rounding);
    dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER), rounding, ui_border_px());

    const float d = ui_px(UI_LED_SIZE);
    ui_led_draw(dl, ImVec2(bb.Min.x + pad, floorf(bb.Min.y + (h - d) * 0.5f)), d, status);

    /* hodnota vpravo; popisek dostane zbytek šířky */
    float label_right = bb.Max.x - pad;
    if (value && *value) {
        ImGui::PushFont(ui_font_mono(), UI_STATUS_VALUE_FONT);
        const ImVec2 ts = ImGui::CalcTextSize(value, NULL, false);
        const float vx = floorf(bb.Max.x - pad - ceilf(ts.x));
        dl->AddText(ImVec2(vx, floorf(bb.Min.y + (h - ts.y) * 0.5f)), ui_col(UI_COL_TEXT), value);
        ImGui::PopFont();
        label_right = vx - ui_px(UI_GROUP_GAP);
    }
    if (label && *label) {
        ImGui::PushFont(ui_font_bold(), UI_STATUS_LABEL_FONT);
        const float lx = bb.Min.x + pad + d + ui_px(UI_ROW_GAP);
        const float fs = ImGui::GetFontSize();
        uw_render_text(dl, ImVec2(lx, bb.Min.y + (h - fs) * 0.5f), label_right - lx, label,
                       ui_col(uw_status_text_col(status, UI_COL_TEXT_SECONDARY)));
        ImGui::PopFont();
    }
}

void ui_text_upper(char *buf, int size, const char *text)
{
    if (!buf || size <= 0) return;
    buf[0] = '\0';
    if (!text || !*text) return;
    gchar *upper = g_utf8_strup(text, -1);
    if (!upper) return;
    /* zkrácení na hranici znaku */
    size_t n = strlen(upper);
    if (n >= (size_t)size) {
        const gchar *cut = g_utf8_find_prev_char(upper, upper + size);
        n = cut ? (size_t)(cut - upper) : 0;
    }
    memcpy(buf, upper, n);
    buf[n] = '\0';
    g_free(upper);
}

/* ================================================================
 * Tlačítko akce se zkratkou
 * ================================================================ */

/** @brief [test] Rám tlačítka naposledy kresleného ui_action_button(). */
static ImVec4 s_test_action_button(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Rám štítku zkratky naposledy kresleného ui_action_button(). */
static ImVec4 s_test_action_keycap(0.0f, 0.0f, 0.0f, 0.0f);

float ui_keycap_width(const char *keys)
{
    if (!keys || !*keys) return 0.0f;
    const std::string shown = ui_shortcut_text(keys);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const ImVec2 ts = ImGui::CalcTextSize(shown.c_str(), NULL, false);
    const float h = floorf(ImGui::GetFontSize() + 2.0f * ui_px(UI_KEYCAP_PAD_Y));
    float w = ceilf(ts.x) + 2.0f * ui_px(UI_KEYCAP_PAD_X);
    if (w < h) w = h;
    ImGui::PopFont();
    return w;
}

float ui_action_fit_width(const char *const *labels, int count)
{
    float w = 0.0f;
    for (int i = 0; labels && i < count; i++) {
        if (!labels[i]) continue;
        const float lw = ImGui::CalcTextSize(labels[i], NULL, true).x;
        if (lw > w) w = lw;
    }
    w = ceilf(w) + 2.0f * ui_px(UI_BUTTON_PAD_X);
    const float min_w = ui_px(UI_ACTION_MIN_W);
    return (w < min_w) ? min_w : w;
}

float ui_action_row_width(const char *const *labels, int label_count, const char *const *shortcuts, int shortcut_count)
{
    float w = ui_action_fit_width(labels, label_count);
    float cap_w = 0.0f;
    for (int i = 0; shortcuts && i < shortcut_count; i++) {
        const float cw = ui_keycap_width(shortcuts[i]);
        if (cw > cap_w) cap_w = cw;
    }
    float max_w = floorf(ImGui::GetContentRegionAvail().x);
    if (cap_w > 0.0f) max_w -= cap_w + ui_px(UI_ROW_GAP);
    if (w > max_w) w = max_w;
    const float min_w = ui_px(UI_CONTROL_H);
    return (w < min_w) ? min_w : w;
}

bool ui_action_button(const char *label, en_UI_BUTTON kind, float width_px, const char *shortcut)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !label) return false;
    ImGuiContext &g = *GImGui;
    const bool pressed = ui_button_ex(label, kind, ImVec2(width_px, 0.0f), 0);
    const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
    s_test_action_button = ImVec4(bmin.x, bmin.y, bmax.x, bmax.y);
    s_test_action_keycap = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    if (shortcut && *shortcut) {
        ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
        /* štítek se kreslí plnou barvou i u zakázaného tlačítka: zkratka má být čitelná vždy */
        const bool disabled = uw_is_disabled();
        if (disabled) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, g.DisabledAlphaBackup);
        ui_keycap(shortcut);
        if (disabled) ImGui::PopStyleVar();
        const ImVec2 kmin = ImGui::GetItemRectMin(), kmax = ImGui::GetItemRectMax();
        s_test_action_keycap = ImVec4(kmin.x, kmin.y, kmax.x, kmax.y);
    }
    return pressed;
}

void ui_widgets_test_action_rects(ImVec4 *button, ImVec4 *keycap)
{
    if (button) *button = s_test_action_button;
    if (keycap) *keycap = s_test_action_keycap;
}

/* ================================================================
 * Text cesty
 * ================================================================ */

/** @brief Největší délka cesty v bajtech, kterou ui_path_text() zpracuje (delší se zkrátí na konci). */
#define UW_PATH_TEXT_MAX 2048

/** @brief [test] Text naposledy nakreslený ui_path_text(). */
static char s_test_path_elided[UW_PATH_TEXT_MAX + 8] = "";

/**
 * @brief Počet bajtů, které zabírá znak UTF-8 na začátku textu.
 * @param text Začátek znaku.
 * @param end  Konec textu.
 * @return Počet bajtů (nejméně 1, i u neplatné sekvence); 0 na konci textu.
 */
static int uw_utf8_char_bytes(const char *text, const char *end)
{
    if (text >= end) return 0;
    unsigned int c = 0;
    const int n = ImTextCharFromUtf8(&c, text, end);
    return (n > 0) ? n : 1;
}

/**
 * @brief Složí zkrácenou cestu: prvních @p head znaků, "..." a posledních @p tail znaků.
 * @param[out] out   Výstup (velikost aspoň UW_PATH_TEXT_MAX + 8).
 * @param      path  Cesta (platné UTF-8).
 * @param      chars Počet znaků cesty.
 * @param      head  Počet znaků ze začátku.
 * @param      tail  Počet znaků z konce (head + tail <= chars).
 */
static void uw_path_elide(char *out, const char *path, int chars, int head, int tail)
{
    const char *end = path + strlen(path);
    const char *h = path;
    for (int i = 0; i < head && h < end; i++) h += uw_utf8_char_bytes(h, end);
    const char *t = path;
    for (int i = 0; i < chars - tail && t < end; i++) t += uw_utf8_char_bytes(t, end);
    const size_t hn = (size_t)(h - path), tn = (size_t)(end - t);
    memcpy(out, path, hn);
    memcpy(out + hn, "...", 3);
    memcpy(out + hn + 3, t, tn);
    out[hn + 3 + tn] = '\0';
}

void ui_path_text(const char *path, float max_width_px)
{
    ui_path_text_colored(path, max_width_px, UI_COL_TEXT);
}

void ui_path_text_colored(const char *path, float max_width_px, unsigned int col_token)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!path) path = "";
    if (max_width_px <= 0.0f) max_width_px = floorf(ImGui::GetContentRegionAvail().x);

    /* pracovní kopie omezené délky, zkrácená na hranici znaku */
    char src[UW_PATH_TEXT_MAX];
    {
        const char *end = path + strlen(path);
        const char *p = path;
        while (p < end) {
            const int n = uw_utf8_char_bytes(p, end);
            if (n <= 0 || (size_t)(p - path) + (size_t)n >= sizeof(src)) break;
            p += n;
        }
        memcpy(src, path, (size_t)(p - path));
        src[p - path] = '\0';
    }

    UiMonoFontScope mono;
    const float fs = ImGui::GetFontSize();
    char *shown = s_test_path_elided;
    snprintf(s_test_path_elided, sizeof(s_test_path_elided), "%s", src);
    float w = ImGui::CalcTextSize(src, NULL, false).x;
    const bool elided = w > max_width_px + 0.5f;
    if (elided) {
        const int chars = ImTextCountCharsFromUtf8(src, NULL);
        /* nejvíc ponechaných znaků, se kterými se text vejde: půlením (šířka s počtem znaků roste) */
        int lo = 0, hi = chars - 1;
        while (lo < hi) {
            const int mid = (lo + hi + 1) / 2;
            uw_path_elide(shown, src, chars, (mid + 1) / 2, mid / 2);
            if (ImGui::CalcTextSize(shown, NULL, false).x <= max_width_px + 0.5f) lo = mid;
            else hi = mid - 1;
        }
        uw_path_elide(shown, src, chars, (lo + 1) / 2, lo / 2);
        w = ImGui::CalcTextSize(shown, NULL, false).x;
    }

    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + ceilf(w), pos.y + ceilf(fs)));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, 0)) return;
    if (*shown) window->DrawList->AddText(ImVec2(floorf(pos.x), floorf(pos.y)), ui_col(col_token), shown);
    if (elided) ui_tooltip(path);
}

const char *ui_widgets_test_path_text(void)
{
    return s_test_path_elided;
}

const char *ui_widgets_test_tooltip_text(void)
{
    return (s_test_tooltip_frame == ImGui::GetFrameCount()) ? s_test_tooltip : NULL;
}

/* ================================================================
 * Tabulka hodnot
 * ================================================================ */

/**
 * @brief Stav otevřené tabulky hodnot (mezi ui_value_table_begin() a ui_value_table_end()).
 *
 * Invarianty: `x0 <= value_right <= unit_x <= right`; hodnoty se během tabulky nemění.
 */
struct st_UW_VALUE_TABLE {
    bool active;       /**< tabulka je otevřená */
    float x0;          /**< levá hrana tabulky */
    float right;       /**< pravá hrana tabulky */
    float unit_x;      /**< levá hrana sloupce jednotek */
    float value_right; /**< společná pravá hrana hodnot */
};

/** @brief Stav tabulky hodnot. */
static st_UW_VALUE_TABLE s_value_table;
/** @brief [test] Obdélník hodnoty naposledy kresleného řádku tabulky hodnot. */
static ImVec4 s_test_value_rect(0.0f, 0.0f, 0.0f, 0.0f);
/** @brief [test] Obdélník jednotky naposledy kresleného řádku tabulky hodnot. */
static ImVec4 s_test_unit_rect(0.0f, 0.0f, 0.0f, 0.0f);

bool ui_value_table_begin(const char *id, const char *const *units, int unit_count)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(!s_value_table.active && "ui_value_table_begin: value tables do not nest");
    if (window->SkipItems) return false;

    float unit_w = 0.0f;
    for (int i = 0; units && i < unit_count; i++) {
        if (!units[i]) continue;
        const float w = ImGui::CalcTextSize(units[i], NULL, false).x;
        if (w > unit_w) unit_w = w;
    }
    unit_w = ceilf(unit_w);

    s_value_table.active = true;
    s_value_table.x0 = window->DC.CursorPos.x;
    s_value_table.right = s_value_table.x0 + floorf(ImGui::GetContentRegionAvail().x);
    s_value_table.unit_x = s_value_table.right - unit_w;
    s_value_table.value_right = (unit_w > 0.0f) ? s_value_table.unit_x - ui_px(UI_VALUE_UNIT_GAP) : s_value_table.right;
    ImGui::PushID(id ? id : "ui_value_table");
    /* řádky na sebe navazují bez mezery */
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    return true;
}

void ui_value_row(const char *name, const char *value, const char *unit)
{
    if (!s_value_table.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!name) name = "";
    if (!value) value = "";

    const st_UW_VALUE_TABLE &t = s_value_table;
    const float h = ui_px(UI_VALUE_ROW_H);
    const ImVec2 pos(t.x0, window->DC.CursorPos.y);
    const ImRect bb(pos, ImVec2(t.right, pos.y + h));
    window->DC.CursorPos = pos;
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, 0)) return;

    ImDrawList *dl = window->DrawList;
    const float ty = floorf(pos.y + (h - ImGui::GetFontSize()) * 0.5f);
    float value_x = t.value_right;
    {
        UiMonoFontScope mono;
        const ImVec2 ts = ImGui::CalcTextSize(value, NULL, false);
        value_x = floorf(t.value_right - ceilf(ts.x));
        if (*value) dl->AddText(ImVec2(value_x, floorf(pos.y + (h - ts.y) * 0.5f)), ui_col(UI_COL_TEXT), value);
        s_test_value_rect = ImVec4(value_x, pos.y, t.value_right, pos.y + h);
    }
    uw_render_text(dl, ImVec2(pos.x, ty), value_x - ui_px(UI_VALUE_NAME_GAP) - pos.x, name, ui_col(UI_COL_TEXT_SECONDARY));
    s_test_unit_rect = ImVec4(t.unit_x, pos.y, t.unit_x, pos.y + h);
    if (unit && *unit) {
        const float uw = ceilf(ImGui::CalcTextSize(unit, NULL, false).x);
        dl->AddText(ImVec2(floorf(t.unit_x), ty), ui_col(UI_COL_TEXT_SECONDARY), unit);
        s_test_unit_rect.z = t.unit_x + uw;
    }
}

void ui_value_table_divider(void)
{
    if (!s_value_table.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    ui_gap(UI_ROW_GAP);
    const float bw = ui_border_px();
    const ImVec2 p(s_value_table.x0, window->DC.CursorPos.y);
    window->DC.CursorPos = p;
    window->DrawList->AddRectFilled(p, ImVec2(s_value_table.right, p.y + bw), ui_col(UI_COL_BORDER));
    ImGui::ItemSize(ImVec2(s_value_table.right - s_value_table.x0, bw));
    ui_gap(UI_ROW_GAP);
}

void ui_value_table_end(void)
{
    if (!s_value_table.active) return;
    s_value_table.active = false;
    ImGui::PopStyleVar();
    ImGui::PopID();
    ui_gap(UI_ROW_GAP);
}

void ui_widgets_test_value_row_rects(ImVec4 *value, ImVec4 *unit)
{
    if (value) *value = s_test_value_rect;
    if (unit) *unit = s_test_unit_rect;
}

/* ================================================================
 * Tenký ukazatel průběhu
 * ================================================================ */

void ui_progress_thin(float fraction)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!(fraction > 0.0f)) fraction = 0.0f;
    if (fraction > 1.0f) fraction = 1.0f;
    const float avail = floorf(ImGui::GetContentRegionAvail().x);
    const float h = ui_px(UI_PROGRESS_THIN_H);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + avail, pos.y + h));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, 0)) return;
    ImDrawList *dl = window->DrawList;
    const float r = h * 0.5f;
    dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_RAISED), r);
    const float fw = floorf(avail * fraction);
    if (fw >= h) dl->AddRectFilled(bb.Min, ImVec2(bb.Min.x + fw, bb.Max.y), ui_col(UI_COL_ACCENT), r);
}
