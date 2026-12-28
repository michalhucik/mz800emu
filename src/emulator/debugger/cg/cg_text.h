/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_text.h
 * @brief Úpravy textu obrazovky 40 x 25: tvary v buňkách, složení atributu a sesbíraná změna buněk.
 *
 * Buňka má index `řádek * 40 + sloupec`; změny se vedou podle offsetu ve VRAM znaků (týž ve VRAM
 * atributů), protože offset řádku určuje stroj (cg_screen_cell_offset()).
 *
 * @par Vlákna
 * Funkce nemají stav; smí je volat kterékoli vlákno nad daty, která mu patří.
 */

#ifndef CG_TEXT_H
#define CG_TEXT_H

#include <stdbool.h>
#include <stdint.h>

#include "cg_screen.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Změna jedné buňky; bajt se mění, když se jeho stav před a po liší. */
typedef struct st_CG_TEXT_CHANGE {
    uint16_t off;  /**< offset ve VRAM znaků i atributů, 0 až 3FFh */
    uint8_t chr0;  /**< kód před */
    uint8_t attr0; /**< atribut před */
    uint8_t chr1;  /**< kód po */
    uint8_t attr1; /**< atribut po */
} st_CG_TEXT_CHANGE;

/**
 * @brief Sesbíraná změna (jeden krok undo).
 * Invariant: `n` položek, každý offset nejvýš jednou.
 */
typedef struct st_CG_TEXT_EDIT {
    unsigned n;                         /**< počet položek */
    st_CG_TEXT_CHANGE c[CG_SCREEN_VRAM]; /**< změny */
} st_CG_TEXT_EDIT;

/** @brief Co se do buňky píše. */
typedef struct st_CG_TEXT_BRUSH {
    bool chr;       /**< psát znak: kód a sadu (bit 7 atributu) */
    bool color;     /**< psát barvy (bity 6 až 4 a 2 až 0 atributu) */
    unsigned glyph; /**< glyf `sada * 256 + kód` */
    unsigned fg;    /**< barva popředí 0 až 7 */
    unsigned bg;    /**< barva pozadí 0 až 7 */
} st_CG_TEXT_BRUSH;

/** @brief Vyznačí buňky čáry včetně obou konců; konce musí ležet v ploše 40 x 25. */
void cg_text_line(bool mask[CG_SCREEN_CELLS], unsigned c0, unsigned r0, unsigned c1, unsigned r1);

/** @brief Vyznačí obdélník daný protilehlými rohy v ploše 40 x 25: obrys, nebo s @p filled celý. */
void cg_text_rect(bool mask[CG_SCREEN_CELLS], unsigned c0, unsigned r0, unsigned c1, unsigned r1, bool filled);

/** @brief Vyznačí souvislou oblast buněk s týmž kódem i atributem (sousedé vodorovně a svisle). */
void cg_text_fill(bool mask[CG_SCREEN_CELLS], const st_CG_SCREEN_SRC *s, unsigned col, unsigned row);

/**
 * @brief Připíše do @p e změny vyznačených buněk štětcem; buňky beze změny vynechá.
 *
 * Buňka, která už v @p e je, si nechá stav před a změní se jí stav po. Bit 3 atributu se nemění nikdy.
 *
 * @param[in,out] e Změna.
 * @param s    Současný text (čtou se `chr`, `attr`, `row_off`).
 * @param mask Vyznačené buňky.
 * @param b    Štětec.
 * @return Počet buněk, které se změnily proti @p s.
 */
unsigned cg_text_paint(st_CG_TEXT_EDIT *e, const st_CG_SCREEN_SRC *s, const bool mask[CG_SCREEN_CELLS], const st_CG_TEXT_BRUSH *b);

/** @brief Obrátí změnu (stav před a po se prohodí). */
void cg_text_reverse(st_CG_TEXT_EDIT *e);

#ifdef __cplusplus
}
#endif

#endif /* CG_TEXT_H */
