/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_file.h
 * @brief Soubory sady znaků PCG MZ-1500 pro okno PCG Editor: BIN po rovinách, BIN po znacích, PNG archu.
 *
 * Formáty (popis pro uživatele je v dokumentaci okna, `formats/pcg_charset.md`):
 *
 * - @ref PCG_FILE_BIN_PLANES - tři bloky po `count * 8` bajtech: modrá, červená, zelená rovina
 *   znaků `from` až `from + count - 1` (celá sada = 3 x 2000h bajtů, stejně jako paměť PCG);
 * - @ref PCG_FILE_BIN_CHARS - `count` bloků po 24 bajtech: 8 B modrá, 8 B červená, 8 B zelená
 *   (pořadí mz1500_pcg_edit_char_get() a exportu Hex okna);
 * - @ref PCG_FILE_PNG - obrázek archu 1 x 1 o šířce 32 znaků (256 bodů), bez mřížky, 1 bod na bod
 *   znaku; znak c leží na pozici (c % 32, c / 32). Obrázek pro uložení skládá okno (export archu
 *   s průhledným indexem 0); modul ho jen čte (mz1500_pcg_file_png_load()).
 *
 * Délka BIN souboru určuje počet znaků (`len / 24`); hlavička ani přípona se nečte.
 *
 * Čisté jádro bez závislosti na emulátoru (`<stdint.h>`, `<stdbool.h>`, `<stddef.h>`, `<string.h>`
 * a modul mz1500_pcg_edit.h); nealokuje a nemá podmínky na `MZARCH`, takže se dá testovat jako
 * STANDALONE.
 *
 * @par Vlákna
 * Bez stavu, reentrantní.
 */

#ifndef MZ1500_PCG_FILE_H
#define MZ1500_PCG_FILE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "mz1500_pcg_edit.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Formát souboru sady znaků. */
typedef enum en_PCG_FILE_FORMAT {
    PCG_FILE_BIN_PLANES = 0, /**< tři bloky po count * 8 B: modrá, červená, zelená (celá sada = 3 x 2000h) */
    PCG_FILE_BIN_CHARS,      /**< count bloků po 24 B: 8 B modrá, 8 B červená, 8 B zelená */
    PCG_FILE_PNG             /**< obrázek archu 1 x 1, šířka 32 znaků, 1 bod na bod znaku, bez mřížky */
} en_PCG_FILE_FORMAT;

/** @brief Největší délka BIN souboru: všech 1024 znaků po 24 bajtech (24576). */
#define PCG_FILE_BIN_MAX   (MZ1500_PCG_CHARS * PCG_EDIT_CHAR_BYTES)
/** @brief Šířka obrázku PNG sady v bodech (32 znaků). */
#define PCG_FILE_PNG_W     256
/** @brief Největší výška obrázku PNG sady v bodech (32 řádků znaků = 1024 znaků). */
#define PCG_FILE_PNG_H_MAX 256

/** @brief Výsledek načtení sady znaků. */
typedef enum en_PCG_FILE_ERR {
    PCG_FILE_OK = 0,            /**< načteno */
    PCG_FILE_ERR_EMPTY,         /**< prázdná data */
    PCG_FILE_ERR_SIZE,          /**< délka není násobek 24, je nad PCG_FILE_BIN_MAX, nebo formát není BIN */
    PCG_FILE_ERR_RANGE,         /**< from nad 3FFh nebo from + počet znaků nad 1024 */
    PCG_FILE_ERR_PNG_SIZE,      /**< šířka není 256 nebo výška není 8 až 256 v násobcích 8 */
    PCG_FILE_ERR_PNG_ALPHA,     /**< bod s alfou jinou než 0 a 255 */
    PCG_FILE_ERR_PNG_COLOR,     /**< barva, která není žádnou z barev indexů */
    PCG_FILE_ERR_PNG_AMBIGUOUS  /**< barva odpovídá dvěma indexům (paleta má dvě stejné barvy, nebo černou) */
} en_PCG_FILE_ERR;

/**
 * @brief Uloží znaky `from` až `from + count - 1` do bufferu ve formátu BIN.
 * @param plane    Tři roviny; nesmí být NULL.
 * @param fmt      @ref PCG_FILE_BIN_PLANES nebo @ref PCG_FILE_BIN_CHARS.
 * @param from     První znak 0 až 3FFh.
 * @param count    Počet znaků 1 až 1024 - from.
 * @param[out] out Buffer aspoň `24 * count` bajtů; nesmí být NULL.
 * @param out_size Velikost bufferu.
 * @return false (nic se nezapíše), když from nebo count jsou mimo meze, formát je PNG (nebo
 *         neplatný) nebo je buffer malý; jinak true a v `out` je přesně `24 * count` bajtů.
 */
bool mz1500_pcg_file_bin_save(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], en_PCG_FILE_FORMAT fmt,
                              unsigned from, unsigned count, uint8_t *out, size_t out_size);

/**
 * @brief Načte BIN soubor do znaků od `from`.
 *
 * Počet znaků je `len / 24`. Kontroly jdou v pořadí: prázdná data (@ref PCG_FILE_ERR_EMPTY),
 * formát a délka (@ref PCG_FILE_ERR_SIZE), rozsah znaků (@ref PCG_FILE_ERR_RANGE).
 *
 * @param data    Obsah souboru; smí být NULL jen při `len == 0`.
 * @param len     Délka obsahu.
 * @param fmt     @ref PCG_FILE_BIN_PLANES nebo @ref PCG_FILE_BIN_CHARS; jiný = @ref PCG_FILE_ERR_SIZE.
 * @param from    První cílový znak.
 * @param plane   Tři roviny; nesmí být NULL. Při chybě se nemění.
 * @param[out] count Počet načtených znaků; smí být NULL. Při chybě 0.
 * @param changed Množina znaků, jejichž bajty se změnily; smí být NULL.
 * @return @ref PCG_FILE_OK, nebo důvod chyby.
 */
en_PCG_FILE_ERR mz1500_pcg_file_bin_load(const uint8_t *data, size_t len, en_PCG_FILE_FORMAT fmt, unsigned from,
                                         uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned *count, st_PCG_EDIT_SET *changed);

/** @brief Podrobnosti načtení PNG: vadný bod při chybě, počet znaků při úspěchu. */
typedef struct st_PCG_FILE_PNG_INFO {
    unsigned x, y;         /**< první vadný bod (u chyb PNG_ALPHA, PNG_COLOR, PNG_AMBIGUOUS) */
    uint8_t  rgba[4];      /**< jeho barva R, G, B, A */
    unsigned idx_a, idx_b; /**< u PNG_AMBIGUOUS dva nejnižší indexy, kterým barva odpovídá (idx_a < idx_b) */
    unsigned chars;        /**< po úspěchu počet načtených znaků (výška / 8 * 32) */
} st_PCG_FILE_PNG_INFO;

/**
 * @brief Načte obrázek archu (RGBA) do znaků 0 až `h / 8 * 32 - 1`; ostatní znaky se nemění.
 *
 * Pravidlo barev: bod s alfou 0 = index 0. Bod s alfou 255 = index i (1 až 7), jehož `colors[i]`
 * má stejné R, G, B; neprůhledná černá (0, 0, 0) = index 0, pokud žádný index 1 až 7 nemá černou.
 * Bod, kterému odpovídají dva indexy (včetně černé s indexem 0), = @ref PCG_FILE_ERR_PNG_AMBIGUOUS.
 * Žádná shoda = @ref PCG_FILE_ERR_PNG_COLOR, jiná alfa = @ref PCG_FILE_ERR_PNG_ALPHA. Kontrola jde
 * po řádcích od (0, 0) a hlásí první vadný bod; roviny se mění, až když je celý obrázek v pořádku.
 *
 * @param rgba    Body po řádcích, každý řádek `stride` bajtů, bod 4 bajty R, G, B, A; nesmí být NULL.
 * @param w       Šířka (musí být @ref PCG_FILE_PNG_W).
 * @param h       Výška (8 až @ref PCG_FILE_PNG_H_MAX v násobcích 8).
 * @param stride  Bajtů na řádek, aspoň `4 * w`.
 * @param colors  Barvy indexů z mz1500_pcg_view_colors(..., PCG_VIEW_COLOR, volba palety, ...);
 *                index 0 se nečte (je průhledný), indexy 1 až 7 musí mít alfu 255.
 * @param plane   Tři roviny; nesmí být NULL. Při chybě se nemění.
 * @param changed Množina znaků, jejichž bajty se změnily; smí být NULL.
 * @param[out] info Podrobnosti; smí být NULL.
 * @return @ref PCG_FILE_OK, nebo důvod chyby (@ref PCG_FILE_ERR_PNG_SIZE i při `stride < 4 * w`).
 */
en_PCG_FILE_ERR mz1500_pcg_file_png_load(const uint8_t *rgba, unsigned w, unsigned h, size_t stride,
                                         const uint8_t colors[8][4], uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                                         st_PCG_EDIT_SET *changed, st_PCG_FILE_PNG_INFO *info);

#ifdef __cplusplus
}
#endif

#endif /* MZ1500_PCG_FILE_H */
