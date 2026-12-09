/**
 * @file   ui_theme.h
 * @brief  Vzhled oken UI: naplnění ImGuiStyle (barvy a rozměry) ze sdílených tokenů.
 *
 * Jediné místo, které určuje barvy a rozměry výchozích prvků Dear ImGui pro
 * okna emulátoru. Barvy se berou z tokenů UI_COL_* (ui_tokens.h), rozměry
 * z maker UI_THEME_* v logických pixelech; na skutečné pixely je převádí
 * jedno volání ImGuiStyle::ScaleAllSizes().
 *
 * Rozměry stylu jsou hustší než rozestupy formulářů z tokenů (UI_WINDOW_PAD,
 * UI_ROW_GAP, UI_CONTROL_H): styl platí i pro hustá okna debuggeru a ta by
 * s rozestupy formuláře výrazně narostla. Rozestupy formulářů si vezmou
 * sdílené prvky formuláře přímo z tokenů.
 *
 * Hodnoty jsou zvolené měřením prohlídky oken (2026-11-20): před zavedením
 * škálovaného stylu měla okna při měřítku 1,75 výchozí neškálované rozměry
 * ImGui (odsazení okna 8 px, pole 4 x 3 px, řádky 4 px). S odsazením okna
 * 12, polem 8 x 5 a řádky 6 logických pixelů narostla okna s velikostí podle
 * obsahu při 1,75 o 40 % na výšku (medián), se zvolenými hodnotami o 7 %.
 * Vodorovný okraj pole 4 odpovídá dosavadnímu stavu při měřítku 1,0, takže
 * pole s pevnou šířkou neztrácejí místo pro text.
 *
 * Overlay menu se stylem oken neřídí: po dobu svého kreslení si styl ImGui
 * nahrazuje vlastním (overlay_style_push()).
 *
 * @par Vlákna
 * Jen UI vlákno.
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

#ifndef UI_THEME_H
#define UI_THEME_H

#ifdef __cplusplus
#include "libs/imgui/imgui.h"
#endif

/* ================================================================
 * Rozměry stylu v logických pixelech (násobí je ScaleAllSizes())
 * ================================================================ */

/** @brief Vnitřní okraj okna, vodorovně i svisle (`style.WindowPadding`). */
#define UI_THEME_WINDOW_PAD 8.0f
/** @brief Vodorovný vnitřní okraj pole a tlačítka (`style.FramePadding.x`). */
#define UI_THEME_FRAME_PAD_X 4.0f
/** @brief Svislý vnitřní okraj pole a tlačítka (`style.FramePadding.y`); výška prvku = písmo + 2 x tato hodnota. */
#define UI_THEME_FRAME_PAD_Y 3.0f
/** @brief Vodorovný rozestup prvků na řádku (`style.ItemSpacing.x`). */
#define UI_THEME_ITEM_GAP_X 8.0f
/** @brief Svislý rozestup řádků (`style.ItemSpacing.y`). */
#define UI_THEME_ITEM_GAP_Y 2.0f
/** @brief Rozestup uvnitř složeného prvku, např. mezi polem a jeho popiskem (`style.ItemInnerSpacing`). */
#define UI_THEME_INNER_GAP 4.0f
/** @brief Vodorovný vnitřní okraj buňky tabulky (`style.CellPadding.x`). */
#define UI_THEME_CELL_PAD_X 5.0f
/** @brief Svislý vnitřní okraj buňky tabulky (`style.CellPadding.y`). */
#define UI_THEME_CELL_PAD_Y 2.0f
/** @brief Šířka posuvníku okna (`style.ScrollbarSize`). */
#define UI_THEME_SCROLLBAR_W 12.0f
/** @brief Zaoblení jezdce posuvníku hodnoty (`style.GrabRounding`). */
#define UI_THEME_GRAB_RADIUS 4.0f
/** @brief Nejmenší délka jezdce posuvníku (`style.GrabMinSize`). */
#define UI_THEME_GRAB_MIN 12.0f
/** @brief Odsazení vnořené úrovně stromu (`style.IndentSpacing`). */
#define UI_THEME_INDENT 16.0f
/** @brief Tloušťka okraje okna, pole, popupu a tabů (1 logický pixel; převádí se zvlášť, viz ui_theme_apply()). */
#define UI_THEME_BORDER 1.0f

#ifdef __cplusplus

/**
 * @brief Naplní pole barev stylu ImGui ze sdílených tokenů.
 *
 * Zapíše všech ImGuiCol_COUNT slotů; žádný nenechá na původní hodnotě.
 * Okno má plochu UI_COL_PANEL (neprůhlednou, kvůli viewportům), titulek
 * UI_COL_CARD, pole a tlačítka UI_COL_RAISED s okrajem UI_COL_BORDER_CONTROL,
 * výběr a aktivní prvky odstín UI_COL_ACCENT, text UI_COL_TEXT
 * a UI_COL_TEXT_DISABLED, oddělovače UI_COL_BORDER.
 *
 * @param[out] colors Pole o ImGuiCol_COUNT prvcích (např. `ImGuiStyle::Colors`); nesmí být NULL.
 * @post Všechny prvky pole jsou přepsané.
 */
void ui_theme_fill_colors(ImVec4 *colors);

extern "C" {
#endif

/**
 * @brief Naplní styl aktuálního kontextu ImGui vzhledem oken UI v daném měřítku.
 *
 * Pokaždé začíná z čerstvého `ImGuiStyle`: zapíše barvy (ui_theme_fill_colors()),
 * rozměry v logických pixelech (UI_THEME_*, zaoblení z UI_RADIUS_CONTROL)
 * a právě jednou zavolá `ScaleAllSizes(scale)`. Opakované volání ani změna
 * měřítka proto rozměry nenásobí. Tloušťky okrajů a čáry oddělovače
 * (`SeparatorSize`) se po ScaleAllSizes() přepisují na `scale` zaokrouhlené
 * na celé pixely, nejméně 1 (ScaleAllSizes() je od ImGui 1.92.7 ořezává dolů).
 * `WindowRounding` je 0 a `WindowBg` neprůhledné (okna ve vlastních viewportech).
 *
 * Měřítko písma (`FontSizeBase`, `FontScaleMain`, `FontScaleDpi`) funkce
 * nemění; přenáší ho ze stylu, který nahrazuje (nastavuje je
 * ui_scale_apply_to_imgui(), která tuto funkci volá).
 *
 * @param scale Měřítko UI (ui_scale_get()); neplatná hodnota (nula, záporná, NaN) se bere jako 1,0.
 * @pre UI vlákno. Bez aktuálního kontextu ImGui nedělá nic. Nevolat mezi
 *      overlay_style_push() a overlay_style_pop() (overlay styl při návratu vrací).
 * @post Styl aktuálního kontextu odpovídá tokenům a měřítku @p scale; dřívější úpravy stylu jsou zahozené.
 */
void ui_theme_apply(float scale);

#ifdef __cplusplus
}
#endif

#endif /* UI_THEME_H */
