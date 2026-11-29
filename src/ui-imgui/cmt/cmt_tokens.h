/**
 * @file   cmt_tokens.h
 * @brief  Pojmenované barevné tokeny okna Virtual CMT jako aliasy sdílených tokenů UI (ui_tokens.h).
 *
 * Jména CMT_TOK_* zůstávají z návrhu okna (SPEC v2, rozhodnutí D-G2-2
 * a D-G3-1 v devdoc/cmt.md), aby se kresba okna, dialogů kazety a okna
 * Tape check neměnila v desítkách míst. Hodnoty ale od kroku 13c
 * (rozhodnutí Michala 2026-11-24) bere každý token ze sdíleného tokenu
 * UI_COL_* (ui_tokens.h), stejně jako overlay menu: okno kazety má barvy
 * zbytku UI. Devět stavů, které sdílené tokeny neměly (pod myší, stisknutý,
 * zakázaná ikona, plocha nahrávání, zebra, hlavička tabulky, texty ve
 * vybraném řádku), přibylo do ui_tokens.h.
 *
 * Tokeny se aplikují PushStyleColor() uvnitř okna (cmt_window.cpp) nebo
 * kreslením DrawListem; globální téma aplikace se nemění.
 *
 * Kontrasty hlavních dvojic (WCAG 2) po přemapování jsou v devdoc/cmt.md,
 * oddíl "Rozhodnutí návrhu okna".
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

#ifndef CMT_TOKENS_H
#define CMT_TOKENS_H

#include "libs/imgui/imgui.h"
#include "ui-imgui/uikit/ui_tokens.h"

/* --- tokeny ze SPEC (tabulka Tokeny); v závorce dřívější hodnota okna --- */

/** @brief Pozadí okna a řádku zpráv: plocha okna UI_COL_PANEL (dřív #0F0F0F). */
static constexpr ImU32 CMT_TOK_BG = UI_COL_PANEL;
/** @brief Pozadí panelu decku, tabulky a vlastností: karta UI_COL_CARD (dřív #1A1A1E). */
static constexpr ImU32 CMT_TOK_PANEL = UI_COL_CARD;
/** @brief Dělicí čáry (1 px) a rámeček panelu, ne hrany ovládacích prvků (K13): UI_COL_BORDER (dřív #3A3A44). */
static constexpr ImU32 CMT_TOK_BORDER = UI_COL_BORDER;
/** @brief Hlavní text a ikony povolených tlačítek: UI_COL_TEXT (dřív #FFFFFF). */
static constexpr ImU32 CMT_TOK_TEXT = UI_COL_TEXT;
/** @brief Popisky, jednotky, ztlumené texty, řádek zpráv, tečka motoru: UI_COL_TEXT_SECONDARY (dřív #9A9AA6). */
static constexpr ImU32 CMT_TOK_TEXT_DIM = UI_COL_TEXT_SECONDARY;
/** @brief Ukazatel průběhu bloku, stav Direct load, výběr, čára místa vložení v tabulce bloků: UI_COL_ACCENT (dřív #4296FA). */
static constexpr ImU32 CMT_TOK_ACCENT = UI_COL_ACCENT;
/** @brief Stav Playing (text a tečka): UI_COL_GREEN_TEXT (dřív #5BD66B). */
static constexpr ImU32 CMT_TOK_PLAY = UI_COL_GREEN_TEXT;
/**
 * @brief Stav Recording (text) a ikona Record: UI_COL_RED_TEXT (dřív #FF5A5A).
 *
 * Jeden token pro text i ikonu: UI_COL_RED má na kartě jen 4,49:1 (pod
 * 4,5:1 pro text), proto text-varianta červené.
 */
static constexpr ImU32 CMT_TOK_REC = UI_COL_RED_TEXT;
/** @brief Waiting for motor, Paused, Modified, "This block cannot be loaded directly": UI_COL_AMBER (dřív #FFB333). */
static constexpr ImU32 CMT_TOK_WARN = UI_COL_AMBER;
/** @brief Zpráva s chybou v řádku zpráv: UI_COL_RED_TEXT (dřív #FF6666). */
static constexpr ImU32 CMT_TOK_ERROR = UI_COL_RED_TEXT;

/* --- tokeny navíc ze SPEC (K12, K13) --- */

/** @brief Plocha tlačítek, výběrů a neaktivních segmentů: UI_COL_RAISED (dřív #2E2E36). */
static constexpr ImU32 CMT_TOK_CONTROL = UI_COL_RAISED;
/** @brief Hrana ovládacích prvků: UI_COL_BORDER_CONTROL (dřív #6A6A78). */
static constexpr ImU32 CMT_TOK_CONTROL_BORDER = UI_COL_BORDER_CONTROL;
/** @brief Aktivní segment, primární tlačítko, zamáčknuté Blocks (bílý text): UI_COL_ACCENT_FILL (dřív #2B6CC4). */
static constexpr ImU32 CMT_TOK_SEGMENT_ON = UI_COL_ACCENT_FILL;

/* --- tokeny, které návrh nemá (D-G2-2, devdoc/cmt.md) --- */

/** @brief Plocha ovládacího prvku pod myší: UI_COL_CONTROL_HOVER (dřív #3A3A46). */
static constexpr ImU32 CMT_TOK_CONTROL_HOVER = UI_COL_CONTROL_HOVER;
/** @brief Plocha stisknutého ovládacího prvku: UI_COL_CONTROL_ACTIVE (dřív #464656). */
static constexpr ImU32 CMT_TOK_CONTROL_ACTIVE = UI_COL_CONTROL_ACTIVE;
/** @brief Aktivní segment / primární tlačítko pod myší: UI_COL_ACCENT_FILL_HOVER (dřív #3070C8). */
static constexpr ImU32 CMT_TOK_SEGMENT_ON_HOVER = UI_COL_ACCENT_FILL_HOVER;
/** @brief Ikona zakázaného tlačítka transportu: UI_COL_ICON_DISABLED (dřív #5A5A64). */
static constexpr ImU32 CMT_TOK_ICON_DISABLED = UI_COL_ICON_DISABLED;
/** @brief Plocha tlačítka Record při nahrávání: UI_COL_RED_BG (dřív #4A1C20). */
static constexpr ImU32 CMT_TOK_REC_ACTIVE_BG = UI_COL_RED_BG;

/* --- tabulka bloků (návrh K14 a tokeny navíc, D-G3-1, devdoc/cmt.md) --- */

/** @brief Ztlumený text ve vybraném řádku tabulky: UI_COL_TEXT_SECONDARY_SELECTED (dřív #B0B0BC). */
static constexpr ImU32 CMT_TOK_TEXT_DIM_SELECTED = UI_COL_TEXT_SECONDARY_SELECTED;
/** @brief Pozadí lichého řádku tabulky (zebra; sudé = panel): UI_COL_ROW_ALT (dřív #202026). */
static constexpr ImU32 CMT_TOK_ROW_ALT = UI_COL_ROW_ALT;
/** @brief Pozadí hlavičky tabulky: UI_COL_TABLE_HEADER (dřív #24242A). */
static constexpr ImU32 CMT_TOK_TABLE_HEADER = UI_COL_TABLE_HEADER;
/**
 * @brief Neprůhledné pozadí vybraného řádku tabulky: UI_COL_SELECTED (dřív modrý #28456B).
 *
 * Jako vybraný řádek ostatních tabulek UI (ui_tool_table_row()): šedá plocha
 * a pruh akcentu u levé hrany (pruh kreslí okno). Ztlumený text na ní má
 * 6,93:1, chybový 6,85:1.
 */
static constexpr ImU32 CMT_TOK_ROW_SELECTED = UI_COL_SELECTED;
/** @brief Chybový text ve vybraném řádku tabulky: UI_COL_RED_TEXT_SELECTED (dřív #FF9999). */
static constexpr ImU32 CMT_TOK_ERROR_SELECTED = UI_COL_RED_TEXT_SELECTED;

/* --- dialog analýzy záznamu --- */

/**
 * @brief Sloupce histogramu délek pulzů v dialogu Analyze recording: UI_COL_BORDER_CONTROL (dřív #6A6A78).
 *
 * Neutrální šedá: accent je jen pro značky krátkého a dlouhého pulzu
 * vybraného souboru, warn jen pro varování.
 */
static constexpr ImU32 CMT_TOK_HIST_BAR = UI_COL_BORDER_CONTROL;

#endif /* CMT_TOKENS_H */
