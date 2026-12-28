/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_draw.h
 * @brief Kreslení do obrázku VRAM (st_VRAM_PIC) v kódech bodů: čára, obdélník, výplň, kopie a vložení.
 *
 * Tvary se nejdřív vyznačí do masky bodů (@ref VRAM_DRAW_POINTS bajtů, řádky po šířce plochy režimu)
 * a pak se jednou použijí na roviny. Bod, přes který tah vede dvakrát, se tak změní jen jednou
 * (důležité u EXOR). Platí jen pro grafické režimy (DMD 0..7).
 *
 * @par Vlákna
 * Funkce nemají stav; smí je volat kterékoli vlákno nad daty, která mu patří.
 */

#ifndef VRAM_DRAW_H
#define VRAM_DRAW_H

#include <stdbool.h>
#include <stdint.h>

#include "vram_pic.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Bajtů masky (největší plocha 640 x 200). */
#define VRAM_DRAW_POINTS (VRAM_SIM_CANVAS_MAX_W * VRAM_SIM_CANVAS_H)

/** @brief Jak bod zapsat; jména podle režimů zápisu WF, které na stroji dělají totéž s vybranými body. */
typedef enum en_VRAM_DRAW_OP {
    VRAM_DRAW_PSET = 0, /**< bod dostane kód barvy */
    VRAM_DRAW_EXOR,     /**< kód bodu XOR kód barvy */
    VRAM_DRAW_OR,       /**< kód bodu OR kód barvy */
    VRAM_DRAW_RESET,    /**< bity kódu barvy se v bodu vynulují */
    VRAM_DRAW_OP_COUNT  /**< počet způsobů */
} en_VRAM_DRAW_OP;

/** @brief Štětec. */
typedef struct st_VRAM_DRAW_BRUSH {
    uint8_t code;       /**< kód barvy 0..15 */
    uint8_t plane_mask; /**< roviny I..IV (bity 0..3), do kterých se smí zapsat */
    int op;             /**< en_VRAM_DRAW_OP */
} st_VRAM_DRAW_BRUSH;

/**
 * @brief Výřez obrázku v kódech bodů.
 *
 * Invariant: `w * h` bodů je platných, řádky těsně za sebou; `w == 0` = prázdný.
 */
typedef struct st_VRAM_DRAW_CLIP {
    int w, h;                        /**< rozměr v bodech */
    uint8_t codes[VRAM_DRAW_POINTS]; /**< kódy bodů */
} st_VRAM_DRAW_CLIP;

/** @brief Šířka plochy režimu v bodech: 320 nebo 640. */
int vram_draw_width(int dmd);

/** @brief Kód bodu 0..15; -1 mimo plochu nebo v režimu MZ-700. */
int vram_draw_code(const st_VRAM_PIC *p, int x, int y);

/** @brief Vyznačí čáru včetně obou konců; body mimo plochu šířky @p w vynechá. */
void vram_draw_mask_line(uint8_t *mask, int w, int x0, int y0, int x1, int y1);

/** @brief Vyznačí obdélník daný protilehlými rohy (obrys, nebo celý s @p filled); body mimo plochu vynechá. */
void vram_draw_mask_rect(uint8_t *mask, int w, int x0, int y0, int x1, int y1, bool filled);

/** @brief Vyznačí souvislou oblast téhož kódu kolem bodu (sousedé vodorovně a svisle); mimo plochu nic. */
void vram_draw_mask_fill(uint8_t *mask, const st_VRAM_PIC *p, int x, int y);

/** @brief Použije štětec na všechny vyznačené body (maska != 0). Roviny mimo masku štětce se nezmění. */
void vram_draw_apply(st_VRAM_PIC *p, const uint8_t *mask, const st_VRAM_DRAW_BRUSH *b);

/**
 * @brief Zkopíruje obdélník daný protilehlými rohy, oříznutý plochou.
 * @param[out] c Výřez; obdélník celý mimo plochu dá prázdný.
 */
void vram_draw_copy(const st_VRAM_PIC *p, int x0, int y0, int x1, int y1, st_VRAM_DRAW_CLIP *c);

/**
 * @brief Vloží výřez levým horním rohem na (x, y); body mimo plochu vynechá.
 *
 * Kód barvy bere z výřezu (z @p b jen roviny a způsob). Bity kódu, které režim nemá, se ztratí.
 */
void vram_draw_paste(st_VRAM_PIC *p, const st_VRAM_DRAW_CLIP *c, int x, int y, const st_VRAM_DRAW_BRUSH *b);

#ifdef __cplusplus
}
#endif

#endif /* VRAM_DRAW_H */
