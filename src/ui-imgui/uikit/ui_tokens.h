/**
 * @file   ui_tokens.h
 * @brief  Sdílené tokeny vzhledu UI: barvy a rozměry v logických pixelech.
 *
 * Jediný zdroj barev a základních rozměrů pro okna emulátoru i pro overlay
 * menu (overlay_style.h z nich odvozuje své OVL_COL_* jako aliasy).
 *
 * Barvy jsou kroky škál Radix Colors (tmavé škály slate, blue, green, amber
 * a red; hodnoty ověřené proti src/dark.ts repa radix-ui/colors, commit
 * dbdb8547 z 2025-12-17). Každý token nese jméno role, ne jméno barvy;
 * krok škály je v komentáři.
 *
 * Rozměry jsou v logických pixelech: na skutečné pixely je převádí ui_px()
 * z ui_scale.h (logická hodnota krát měřítko UI).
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

#ifndef UI_TOKENS_H
#define UI_TOKENS_H

#include "libs/imgui/imgui.h"

/* ================================================================
 * Barvy (ImU32, neprůhledné)
 * ================================================================ */

/** @brief Plocha okna a plocha overlaye (slate 1). */
#define UI_COL_PANEL IM_COL32(0x11, 0x11, 0x13, 0xFF)
/** @brief Plocha karty (slate 2). */
#define UI_COL_CARD IM_COL32(0x18, 0x19, 0x1B, 0xFF)
/** @brief Plocha ovládacího prvku a prvku pod ukazatelem myši (slate 3). */
#define UI_COL_RAISED IM_COL32(0x21, 0x22, 0x25, 0xFF)
/** @brief Plocha vybraného prvku, např. zvoleného segmentu (slate 4). */
#define UI_COL_SELECTED IM_COL32(0x27, 0x2A, 0x2D, 0xFF)
/** @brief Plocha stisknutého prvku (slate 5). */
#define UI_COL_PRESSED IM_COL32(0x2E, 0x31, 0x35, 0xFF)
/** @brief Okraj karty a oddělovací linky (slate 6). */
#define UI_COL_BORDER IM_COL32(0x36, 0x3A, 0x3F, 0xFF)
/** @brief Okraj klávesového štítku, stavového štítku a zakázaného prvku (slate 7). */
#define UI_COL_BORDER_STRONG IM_COL32(0x43, 0x48, 0x4E, 0xFF)
/** @brief Vyplněná část drážky zakázaného posuvníku (slate 8); informaci nenese, proti kartě má jen 2,81:1. */
#define UI_COL_MUTED_DIM IM_COL32(0x5A, 0x61, 0x69, 0xFF)
/** @brief Zhasnutá kontrolka, tečka zakázaného stavu a drážka posuvníku (slate 9; kontrast proti kartě nejméně 3:1). */
#define UI_COL_MUTED IM_COL32(0x69, 0x6E, 0x77, 0xFF)
/** @brief Okraj ovládacího prvku: tlačítko, pole, přepínač, segmentová volba (slate 9; kontrast proti kartě nejméně 3:1). */
#define UI_COL_BORDER_CONTROL IM_COL32(0x69, 0x6E, 0x77, 0xFF)
/** @brief Text zakázaného prvku (slate 10; kontrast proti kartě nejméně 3:1). */
#define UI_COL_TEXT_DISABLED IM_COL32(0x77, 0x7B, 0x84, 0xFF)
/** @brief Vedlejší text: popisky, nápověda, nadpisy karet (slate 11). */
#define UI_COL_TEXT_SECONDARY IM_COL32(0xB0, 0xB4, 0xBA, 0xFF)
/** @brief Hlavní text (slate 12). */
#define UI_COL_TEXT IM_COL32(0xED, 0xEE, 0xF0, 0xFF)
/** @brief Akcent: obrys fokusu, výběr, aktivní prvek, zapnutý přepínač, výplň posuvníku (blue 9). */
#define UI_COL_ACCENT IM_COL32(0x00, 0x90, 0xFF, 0xFF)
/**
 * @brief Výplň hlavního tlačítka (blue 8).
 *
 * Tmavší než UI_COL_ACCENT, aby bílý text (UI_COL_ON_ACCENT) měl kontrast
 * nejméně 4,5:1 (má 5,07:1; na UI_COL_ACCENT jen 3,26:1). Proti ploše okna
 * (UI_COL_PANEL) má 3,72:1.
 */
#define UI_COL_ACCENT_FILL IM_COL32(0x28, 0x70, 0xBD, 0xFF)
/** @brief Text a ikona v barvě akcentu (blue 11). */
#define UI_COL_ACCENT_TEXT IM_COL32(0x70, 0xB8, 0xFF, 0xFF)
/** @brief Stav "činné": kontrolka mechaniky, běžící páska (green 9). */
#define UI_COL_GREEN IM_COL32(0x30, 0xA4, 0x6C, 0xFF)
/** @brief Text stavu "činné" (green 11). */
#define UI_COL_GREEN_TEXT IM_COL32(0x3D, 0xD6, 0x8C, 0xFF)
/** @brief Stav "pozor": neuložené změny, pauza; i jako text (amber 9). */
#define UI_COL_AMBER IM_COL32(0xFF, 0xC5, 0x3D, 0xFF)
/** @brief Nebezpečná akce a záznam, jen ikony a okraje (red 9). */
#define UI_COL_RED IM_COL32(0xE5, 0x48, 0x4D, 0xFF)
/** @brief Text nebezpečné akce (red 11; kontrast proti kartě nejméně 4,5:1). */
#define UI_COL_RED_TEXT IM_COL32(0xFF, 0x95, 0x92, 0xFF)
/**
 * @brief Výplň tlačítka nevratné akce (smazání, nahrazení): tmavší červená.
 *
 * Bílý text (UI_COL_ON_ACCENT) na ní má kontrast přibližně 5,4:1 (spočítáno
 * podle WCAG 2 z hodnot sRGB); na UI_COL_RED by měl méně než 4,5:1.
 */
#define UI_COL_RED_FILL IM_COL32(0xB5, 0x45, 0x48, 0xFF)
/** @brief Jezdec přepínače a posuvníku (bílá). */
#define UI_COL_KNOB IM_COL32(0xFF, 0xFF, 0xFF, 0xFF)
/** @brief Text a ikona na ploše v barvě akcentu nebo UI_COL_ACCENT_FILL: hlavní tlačítko, zaškrtnuté zaškrtávátko (bílá). */
#define UI_COL_ON_ACCENT IM_COL32(0xFF, 0xFF, 0xFF, 0xFF)

/* ----------------------------------------------------------------
 * Stavy vlastních prvků (krok 13c: tokeny okna Virtual CMT na sdílené)
 *
 * Okna, která kreslí ovládací prvky a tabulky sama (Virtual CMT), potřebují
 * stavy, které globální styl ImGui odvozuje uvnitř ui_theme.cpp. Tyto tokeny
 * je pojmenovávají. Nejsou to další kroky škál Radix: buď jsou to aliasy
 * tokenů výše (stejná barva jako odpovídající slot globálního stylu), nebo
 * směs dvou tokenů (podíl je u tokenu, spočítáno po složkách sRGB
 * a zaokrouhleno).
 * ---------------------------------------------------------------- */

/** @brief Plocha ovládacího prvku pod ukazatelem myši (jako ImGuiCol_ButtonHovered globálního stylu: alias UI_COL_BORDER). */
#define UI_COL_CONTROL_HOVER UI_COL_BORDER
/** @brief Plocha stisknutého ovládacího prvku nakresleného oknem (o krok světlejší než pod myší: alias UI_COL_BORDER_STRONG). */
#define UI_COL_CONTROL_ACTIVE UI_COL_BORDER_STRONG
/**
 * @brief Výplň hlavního tlačítka nebo zapnutého segmentu pod ukazatelem myši.
 *
 * UI_COL_ACCENT_FILL s 5 % bílé (UI_BUTTON_PRIMARY_HOVER_MIX, jako
 * ui_button_primary_fill() pod myší); bílý text na ní má kontrast 4,62:1
 * (spočítáno podle WCAG 2 z hodnot sRGB).
 */
#define UI_COL_ACCENT_FILL_HOVER IM_COL32(0x33, 0x77, 0xC0, 0xFF)
/** @brief Ikona zakázaného tlačítka kresleného oknem (jako text zakázaného prvku: alias UI_COL_TEXT_DISABLED). */
#define UI_COL_ICON_DISABLED UI_COL_TEXT_DISABLED
/** @brief Plocha tlačítka, jehož akce právě nahrává (Record při nahrávání): UI_COL_CARD a 25 % UI_COL_RED. */
#define UI_COL_RED_BG IM_COL32(0x4B, 0x25, 0x28, 0xFF)
/** @brief Vedlejší text ve vybraném řádku tabulky (na UI_COL_SELECTED; alias UI_COL_TEXT_SECONDARY, kontrast 6,93:1). */
#define UI_COL_TEXT_SECONDARY_SELECTED UI_COL_TEXT_SECONDARY
/** @brief Pozadí lichého řádku tabulky na kartě (zebra): UI_COL_CARD a 4 % UI_COL_TEXT (jako ImGuiCol_TableRowBgAlt na ploše okna). */
#define UI_COL_ROW_ALT IM_COL32(0x21, 0x22, 0x24, 0xFF)
/** @brief Pozadí hlavičky tabulky kreslené oknem (jako ImGuiCol_TableHeaderBg globálního stylu: alias UI_COL_RAISED). */
#define UI_COL_TABLE_HEADER UI_COL_RAISED
/** @brief Chybový text ve vybraném řádku tabulky (na UI_COL_SELECTED; alias UI_COL_RED_TEXT, kontrast 6,85:1). */
#define UI_COL_RED_TEXT_SELECTED UI_COL_RED_TEXT

/* ================================================================
 * Rozměry v logických pixelech (na pixely převádí ui_px())
 * ================================================================ */

/** @brief Krok mřížky rozestupů. */
#define UI_GRID 8.0f
/** @brief Vnitřní okraj okna. */
#define UI_WINDOW_PAD 16.0f
/** @brief Rozestup mezi řádky. */
#define UI_ROW_GAP 8.0f
/** @brief Rozestup mezi skupinami prvků. */
#define UI_GROUP_GAP 16.0f
/** @brief Výška ovládacího prvku (tlačítko, pole). */
#define UI_CONTROL_H 28.0f
/** @brief Zaoblení rohů ovládacího prvku. */
#define UI_RADIUS_CONTROL 6.0f
/** @brief Zaoblení rohů karty. */
#define UI_RADIUS_CARD 8.0f
/** @brief Základní velikost písma UI (výška řádku, jak ji bere ImGui) při měřítku 1,0. */
#define UI_FONT_BASE 16.0f
/**
 * @brief Velikost malého písma v logických px (nadpis oddílu, nápověda, klávesový štítek).
 * Předává se ImGui::PushFont(NULL, UI_FONT_SMALL); měřítko UI přidává ImGui (FontScaleMain x FontScaleDpi).
 */
#define UI_FONT_SMALL 12.0f
/** @brief Pevná logická šířka oken ovladačů (záznam videa, snímky, záznam zvuku, replay). */
#define UI_CONTROLLER_W 440.0f
/** @brief Společná logická šířka měřicích oken (FPS, Frame Timing, GDG, MAX SPEED). */
#define UI_MEASURE_W 360.0f
/** @brief Šířka, kterou v oddílu Settings potřebuje posuvník s hodnotou, v logických px (sloupec popisků dostane zbytek). */
#define UI_MEASURE_SLIDER_W 140.0f

#endif /* UI_TOKENS_H */
