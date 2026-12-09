/**
 * @file   ui_theme.cpp
 * @brief  Vzhled oken UI: naplnění ImGuiStyle (barvy a rozměry) ze sdílených tokenů.
 *
 * Kontrakty jsou v ui_theme.h.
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

#include "libs/imgui/imgui.h"

#include "ui-imgui/uikit/ui_theme.h"
#include "ui-imgui/uikit/ui_tokens.h"

/**
 * @brief Převede token barvy na ImVec4 s danou průhledností.
 * @param col   Token barvy (ImU32, neprůhledný).
 * @param alpha Průhlednost 0 až 1, kterou se nahradí alfa tokenu.
 * @return Barva tokenu se složkou alfa @p alpha.
 */
static ImVec4 ui_theme_col(ImU32 col, float alpha = 1.0f)
{
    ImVec4 v = ImGui::ColorConvertU32ToFloat4(col);
    v.w = alpha;
    return v;
}

/**
 * @brief Smíchá dva tokeny barev do neprůhledné barvy.
 *
 * Slouží pro odstíny akcentu na ploše (výběr, stisknutý prvek): výsledek je
 * neprůhledný, takže nezávisí na tom, co leží pod prvkem.
 *
 * @param base Token podkladu.
 * @param over Token barvy, která se přimíchává.
 * @param t    Podíl @p over, 0 až 1.
 * @return Neprůhledná barva `base * (1 - t) + over * t` (po složkách v sRGB).
 */
static ImVec4 ui_theme_mix(ImU32 base, ImU32 over, float t)
{
    const ImVec4 a = ImGui::ColorConvertU32ToFloat4(base);
    const ImVec4 b = ImGui::ColorConvertU32ToFloat4(over);
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f);
}

void ui_theme_fill_colors(ImVec4 *colors)
{
    /* text */
    colors[ImGuiCol_Text] = ui_theme_col(UI_COL_TEXT);
    colors[ImGuiCol_TextDisabled] = ui_theme_col(UI_COL_TEXT_DISABLED);
    colors[ImGuiCol_TextLink] = ui_theme_col(UI_COL_ACCENT_TEXT);
    colors[ImGuiCol_TextSelectedBg] = ui_theme_col(UI_COL_ACCENT, 0.40f);
    colors[ImGuiCol_InputTextCursor] = ui_theme_col(UI_COL_TEXT);

    /* plochy oken; WindowBg neprůhledné, okno může ležet ve vlastním viewportu */
    colors[ImGuiCol_WindowBg] = ui_theme_col(UI_COL_PANEL);
    colors[ImGuiCol_ChildBg] = ui_theme_col(UI_COL_PANEL, 0.0f);
    colors[ImGuiCol_PopupBg] = ui_theme_col(UI_COL_CARD);
    colors[ImGuiCol_TitleBg] = ui_theme_col(UI_COL_CARD);
    colors[ImGuiCol_TitleBgActive] = ui_theme_col(UI_COL_SELECTED);
    colors[ImGuiCol_TitleBgCollapsed] = ui_theme_col(UI_COL_CARD);
    colors[ImGuiCol_MenuBarBg] = ui_theme_col(UI_COL_CARD);

    /* okraje: ImGui má jednu barvu pro okraj okna i pole, rozhoduje tedy požadavek na pole (3:1 proti ploše) */
    colors[ImGuiCol_Border] = ui_theme_col(UI_COL_BORDER_CONTROL);
    colors[ImGuiCol_BorderShadow] = ui_theme_col(UI_COL_PANEL, 0.0f);
    colors[ImGuiCol_Separator] = ui_theme_col(UI_COL_BORDER);
    colors[ImGuiCol_SeparatorHovered] = ui_theme_col(UI_COL_ACCENT, 0.78f);
    colors[ImGuiCol_SeparatorActive] = ui_theme_col(UI_COL_ACCENT);

    /* pole, zaškrtávátko, radio, drážka posuvníku */
    colors[ImGuiCol_FrameBg] = ui_theme_col(UI_COL_RAISED);
    colors[ImGuiCol_FrameBgHovered] = ui_theme_col(UI_COL_BORDER);
    colors[ImGuiCol_FrameBgActive] = ui_theme_mix(UI_COL_RAISED, UI_COL_ACCENT, 0.35f);
    /* zaškrtnuté políčko (ImGui od 1.92.8): stejné pozadí jako nezaškrtnuté, stav nese značka v akcentu */
    colors[ImGuiCol_CheckboxSelectedBg] = ui_theme_col(UI_COL_RAISED);
    colors[ImGuiCol_CheckMark] = ui_theme_col(UI_COL_ACCENT);
    colors[ImGuiCol_SliderGrab] = ui_theme_col(UI_COL_ACCENT);
    colors[ImGuiCol_SliderGrabActive] = ui_theme_col(UI_COL_ACCENT_TEXT);

    /* tlačítko: klid, pod myší (světlejší šedá), stisknuté (odstín akcentu) */
    colors[ImGuiCol_Button] = ui_theme_col(UI_COL_RAISED);
    colors[ImGuiCol_ButtonHovered] = ui_theme_col(UI_COL_BORDER);
    colors[ImGuiCol_ButtonActive] = ui_theme_mix(UI_COL_RAISED, UI_COL_ACCENT, 0.50f);

    /* výběr v seznamu, položka menu, sbalovací hlavička, uzel stromu */
    colors[ImGuiCol_Header] = ui_theme_mix(UI_COL_PANEL, UI_COL_ACCENT, 0.30f);
    colors[ImGuiCol_HeaderHovered] = ui_theme_mix(UI_COL_PANEL, UI_COL_ACCENT, 0.42f);
    colors[ImGuiCol_HeaderActive] = ui_theme_mix(UI_COL_PANEL, UI_COL_ACCENT, 0.55f);

    /* posuvník okna */
    colors[ImGuiCol_ScrollbarBg] = ui_theme_col(UI_COL_CARD);
    colors[ImGuiCol_ScrollbarGrab] = ui_theme_col(UI_COL_MUTED);
    colors[ImGuiCol_ScrollbarGrabHovered] = ui_theme_col(UI_COL_TEXT_SECONDARY);
    colors[ImGuiCol_ScrollbarGrabActive] = ui_theme_col(UI_COL_TEXT);

    /* úchyt změny velikosti okna */
    colors[ImGuiCol_ResizeGrip] = ui_theme_col(UI_COL_BORDER_CONTROL, 0.50f);
    colors[ImGuiCol_ResizeGripHovered] = ui_theme_col(UI_COL_ACCENT, 0.70f);
    colors[ImGuiCol_ResizeGripActive] = ui_theme_col(UI_COL_ACCENT);

    /* taby: zvolený nese odstín akcentu (nadtržení ImGui kreslí jen s příznakem tab baru, na který se nespoléháme) */
    colors[ImGuiCol_Tab] = ui_theme_col(UI_COL_RAISED);
    colors[ImGuiCol_TabHovered] = ui_theme_mix(UI_COL_PANEL, UI_COL_ACCENT, 0.50f);
    colors[ImGuiCol_TabSelected] = ui_theme_mix(UI_COL_PANEL, UI_COL_ACCENT, 0.38f);
    colors[ImGuiCol_TabSelectedOverline] = ui_theme_col(UI_COL_ACCENT);
    colors[ImGuiCol_TabDimmed] = ui_theme_col(UI_COL_CARD);
    colors[ImGuiCol_TabDimmedSelected] = ui_theme_mix(UI_COL_PANEL, UI_COL_ACCENT, 0.22f);
    colors[ImGuiCol_TabDimmedSelectedOverline] = ui_theme_col(UI_COL_BORDER_STRONG);

    /* docking je vypnutý; sloty se plní, aby žádný nezůstal na výchozí barvě ImGui */
    colors[ImGuiCol_DockingPreview] = ui_theme_col(UI_COL_ACCENT, 0.50f);
    colors[ImGuiCol_DockingEmptyBg] = ui_theme_col(UI_COL_PANEL);

    /* grafy */
    colors[ImGuiCol_PlotLines] = ui_theme_col(UI_COL_TEXT_SECONDARY);
    colors[ImGuiCol_PlotLinesHovered] = ui_theme_col(UI_COL_AMBER);
    colors[ImGuiCol_PlotHistogram] = ui_theme_col(UI_COL_ACCENT);
    colors[ImGuiCol_PlotHistogramHovered] = ui_theme_col(UI_COL_AMBER);

    /* tabulky */
    colors[ImGuiCol_TableHeaderBg] = ui_theme_col(UI_COL_RAISED);
    colors[ImGuiCol_TableBorderStrong] = ui_theme_col(UI_COL_BORDER_STRONG);
    colors[ImGuiCol_TableBorderLight] = ui_theme_col(UI_COL_BORDER);
    colors[ImGuiCol_TableRowBg] = ui_theme_col(UI_COL_PANEL, 0.0f);
    colors[ImGuiCol_TableRowBgAlt] = ui_theme_col(UI_COL_TEXT, 0.04f);

    /* strom, přetahování, značka neuložených změn */
    colors[ImGuiCol_TreeLines] = ui_theme_col(UI_COL_BORDER_STRONG);
    colors[ImGuiCol_DragDropTarget] = ui_theme_col(UI_COL_AMBER);
    colors[ImGuiCol_DragDropTargetBg] = ui_theme_col(UI_COL_AMBER, 0.10f);
    colors[ImGuiCol_UnsavedMarker] = ui_theme_col(UI_COL_AMBER);

    /* klávesová navigace a ztmavení pod modálním oknem */
    colors[ImGuiCol_NavCursor] = ui_theme_col(UI_COL_ACCENT);
    colors[ImGuiCol_NavWindowingHighlight] = ui_theme_col(UI_COL_TEXT, 0.70f);
    colors[ImGuiCol_NavWindowingDimBg] = ui_theme_col(UI_COL_PANEL, 0.40f);
    colors[ImGuiCol_ModalWindowDimBg] = ui_theme_col(UI_COL_PANEL, 0.60f);
}

void ui_theme_apply(float scale)
{
    if (!ImGui::GetCurrentContext()) return;
    /* porovnání s NaN je vždy nepravdivé, podmínka tedy NaN vyřadí */
    if (!(scale > 0.0f) || isinf(scale)) scale = 1.0f;

    ImGuiStyle &cur = ImGui::GetStyle();
    ImGuiStyle s; /* čerstvý styl: výchozí rozměry ImGui v neškálovaných pixelech */

    ui_theme_fill_colors(s.Colors);

    s.WindowPadding = ImVec2(UI_THEME_WINDOW_PAD, UI_THEME_WINDOW_PAD);
    s.WindowRounding = 0.0f; /* okno ve vlastním viewportu je obdélník */
    s.ChildRounding = UI_RADIUS_CONTROL;
    s.PopupRounding = UI_RADIUS_CONTROL;
    s.FramePadding = ImVec2(UI_THEME_FRAME_PAD_X, UI_THEME_FRAME_PAD_Y);
    s.FrameRounding = UI_RADIUS_CONTROL;
    s.ItemSpacing = ImVec2(UI_THEME_ITEM_GAP_X, UI_THEME_ITEM_GAP_Y);
    s.ItemInnerSpacing = ImVec2(UI_THEME_INNER_GAP, UI_THEME_INNER_GAP);
    s.CellPadding = ImVec2(UI_THEME_CELL_PAD_X, UI_THEME_CELL_PAD_Y);
    s.IndentSpacing = UI_THEME_INDENT;
    s.ScrollbarSize = UI_THEME_SCROLLBAR_W;
    s.ScrollbarRounding = UI_THEME_SCROLLBAR_W * 0.5f;
    s.GrabMinSize = UI_THEME_GRAB_MIN;
    s.GrabRounding = UI_THEME_GRAB_RADIUS;
    s.TabRounding = UI_RADIUS_CONTROL;

    s.ScaleAllSizes(scale);

    /* tloušťky okrajů a čáry oddělovače: 1 logický pixel zaokrouhlený na celé pixely, nejméně 1
     * (ScaleAllSizes() je od ImGui 1.92.7 škáluje ořezem dolů, 150 % by dalo 1 px místo 2 px) */
    float border = floorf(UI_THEME_BORDER * scale + 0.5f);
    if (border < 1.0f) border = 1.0f;
    s.WindowBorderSize = border;
    s.ChildBorderSize = border;
    s.PopupBorderSize = border;
    s.FrameBorderSize = border;
    s.TabBarBorderSize = border;
    s.TabBarOverlineSize = border;
    s.SeparatorSize = border;

    /* měřítko písma patří ui_scale_apply_to_imgui(); tady se jen přenáší */
    s.FontSizeBase = cur.FontSizeBase;
    s.FontScaleMain = cur.FontScaleMain;
    s.FontScaleDpi = cur.FontScaleDpi;
    s._NextFrameFontSizeBase = cur._NextFrameFontSizeBase;

    cur = s;
}
