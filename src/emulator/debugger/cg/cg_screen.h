/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_screen.h
 * @brief Mapa textu obrazovky 40 x 25 pro okno Character Generator: skládání bodů, údaje o buňce,
 *        počty použití znaků a převod mezi glyfem obrazovky a znakem zdroje.
 *
 * Čisté jádro bez závislosti na emulátoru (jen `<stdint.h>`, `<stdbool.h>`, `<stddef.h>`,
 * `<string.h>` a cg_glyph.h): nečte globály jádra, nealokuje (buffery dává volající) a nemá
 * podmínky na `MZARCH`.
 *
 * Pravidlo buňky je opsané z vykreslovačů textu (`mz700_framebuffer.c`, `mz800_framebuffer.c`
 * pro DMD 08h až 0Bh, vrstva textu `mz1500_framebuffer.c`) a je na všech strojích stejné:
 *  - buňka má kód znaku K (bajt VRAM znaků) a atribut A (bajt VRAM atributů na témže offsetu);
 *  - bit 7 atributu volí sadu (sada 2 leží v generátoru od 800h), bity 6 až 4 jsou popředí,
 *    bity 2 až 0 pozadí (barvy atributu 0 až 7);
 *  - bajt řádku r znaku je `gen[((A & 80h) << 4) | (K * 8) + r]`, **levý bod je bit 0**;
 *  - bod svítí -> popředí, jinak pozadí;
 *  - MZ-1500 navíc převádí barvu atributu paletou portu 0F1h (osm položek, i při vypnuté vrstvě
 *    PCG; `framebuffer_MZ1500_palette_colormap()` v `mz1500_framebuffer.c`): barva bodu je
 *    `paleta[barva atributu]`. Paletu dává volající (@ref st_CG_SCREEN_SRC::palette); bez ní
 *    (MZ-800, MZ-700) je barva bodu barva atributu.
 *
 * Offset první buňky řádku textu je bez dalšího údaje `r * 40`. Na MZ-800 ho určuje čítač
 * adresy řádku GDG (`(čítač * 40) mod 1024`); offset buňky pak přetéká na 1024 (komentář
 * `mz800_gdg.h` u `row_addr`, změřeno na stroji). Proto modul bere volitelné pole offsetů.
 *
 * Mapa ukazuje stav v jednom okamžiku: změnu generátoru, režimu nebo obsahu VRAM uprostřed
 * snímku neukáže.
 *
 * Shodu s vykreslovačem hlídá e2e test `mcp_cg_text_screen` (pravidlo v testu proti snímku
 * obrazovky emulátoru); jednotkový test `cg_screen` porovnává modul s týmž pravidlem.
 *
 * @par Vlákna
 * Funkce nemají stav ani synchronizaci; jsou reentrantní a smí je volat kterékoli vlákno nad
 * daty, která mu patří.
 */

/* strážce vložení má jiné jméno než makro výšky mapy CG_SCREEN_H */
#ifndef CG_SCREEN_MODULE_H
#define CG_SCREEN_MODULE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cg_glyph.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Počet sloupců buněk textu. */
#define CG_SCREEN_COLS 40u
/** @brief Počet řádků buněk textu. */
#define CG_SCREEN_ROWS 25u
/** @brief Počet buněk textu (`CG_SCREEN_COLS * CG_SCREEN_ROWS`). */
#define CG_SCREEN_CELLS 1000u
/** @brief Bajtů VRAM znaků i atributů, které modul čte; offset buňky přetéká na tuto hodnotu. */
#define CG_SCREEN_VRAM 1024u
/** @brief Šířka mapy v bodech (jeden bod mapy na bod znaku). */
#define CG_SCREEN_W 320u
/** @brief Výška mapy v bodech. */
#define CG_SCREEN_H 200u
/** @brief Bajtů generátoru: dvě sady po 256 znacích po 8 bajtech, sada 2 od 800h. */
#define CG_SCREEN_GEN_BYTES 4096u
/** @brief Počet glyfů obrazovky; glyf = sada * 256 + kód. */
#define CG_SCREEN_GLYPHS 512u
/** @brief Návratová hodnota cg_screen_cell_offset() pro buňku mimo 40 x 25. */
#define CG_SCREEN_NO_OFFSET 0xFFFFu

/**
 * @brief Zdroj dat mapy; modul ho jen čte a nepamatuje si ho.
 *
 * `chr` a `attr` nesmí být NULL. `gen` nesmí být NULL pro cg_screen_render(); funkce, které
 * generátor nečtou (cg_screen_cell_offset(), cg_screen_cell(), cg_screen_usage()), ho smějí dostat
 * NULL. Hodnoty `row_off` nad 3FFh se berou modulo 1024. Z položek `palette` se berou jen dolní tři
 * bity. Člen `palette` je poslední, takže inicializace se čtyřmi členy dá NULL (barvy atributu).
 */
typedef struct st_CG_SCREEN_SRC {
    const uint8_t *chr;       /**< @ref CG_SCREEN_VRAM bajtů: kódy znaků */
    const uint8_t *attr;      /**< @ref CG_SCREEN_VRAM bajtů: atributy (týž offset jako kód) */
    const uint8_t *gen;       /**< @ref CG_SCREEN_GEN_BYTES bajtů generátoru, levý bod = bit 0 */
    const uint16_t *row_off;  /**< @ref CG_SCREEN_ROWS offsetů první buňky řádku (0 až 3FFh); NULL = `r * 40` */
    const uint8_t *palette;   /**< 8 položek: barva atributu -> barva na obrazovce (MZ-1500, port 0F1h); NULL = beze změny */
} st_CG_SCREEN_SRC;

/**
 * @brief Offset buňky ve VRAM znaků (týž ve VRAM atributů).
 *
 * Offset = `(první buňka řádku + col) & 3FFh`; první buňka řádku je `row_off[row]`, při
 * `row_off == NULL` `row * 40`.
 *
 * @param s   Zdroj; nesmí být NULL (čte se jen `row_off`).
 * @param col Sloupec 0 až 39.
 * @param row Řádek 0 až 24.
 * @return Offset 0 až 3FFh; @ref CG_SCREEN_NO_OFFSET pro buňku mimo 40 x 25.
 */
unsigned cg_screen_cell_offset(const st_CG_SCREEN_SRC *s, unsigned col, unsigned row);

/**
 * @brief Leží řádky textu tam, kde v ustáleném režimu (offset řádku r je `r * 40`)?
 * @param row_off Pole @ref CG_SCREEN_ROWS offsetů, nebo NULL.
 * @return true, když je @p row_off NULL nebo `row_off[r] == r * 40` pro všech 25 řádků.
 */
bool cg_screen_rows_regular(const uint16_t *row_off);

/**
 * @brief Údaje o jedné buňce textu.
 *
 * Invarianty: `cell = row * 40 + col` < 1000; `vram_off` 0 až 3FFh; `set` = bit 7 `attr`;
 * `fg` = bity 6 až 4 `attr`; `bg` = bity 2 až 0 `attr`; `glyph = set * 256 + code`. `fg` a `bg` jsou
 * barvy atributu; barvu na obrazovce (po paletě MZ-1500) dává cg_screen_color().
 */
typedef struct st_CG_SCREEN_CELL {
    unsigned col;      /**< sloupec 0 až 39 */
    unsigned row;      /**< řádek 0 až 24 */
    unsigned cell;     /**< index buňky `row * 40 + col` */
    unsigned vram_off; /**< offset ve VRAM znaků i atributů (cg_screen_cell_offset()) */
    uint8_t code;      /**< kód znaku */
    uint8_t attr;      /**< atribut */
    unsigned set;      /**< sada: 0 nebo 1 (bit 7 atributu) */
    unsigned fg;       /**< barva popředí 0 až 7 */
    unsigned bg;       /**< barva pozadí 0 až 7 */
    unsigned glyph;    /**< glyf obrazovky `set * 256 + code` */
} st_CG_SCREEN_CELL;

/**
 * @brief Údaje o buňce textu.
 * @param s   Zdroj; nesmí být NULL (čtou se `chr`, `attr`, `row_off`).
 * @param col Sloupec.
 * @param row Řádek.
 * @param[out] out Údaje; nesmí být NULL. Při neúspěchu se nemění.
 * @return false pro buňku mimo 40 x 25; jinak true.
 */
bool cg_screen_cell(const st_CG_SCREEN_SRC *s, unsigned col, unsigned row, st_CG_SCREEN_CELL *out);

/**
 * @brief Barva na obrazovce pro barvu atributu (jediné místo převodu paletou).
 * @param s     Zdroj; nesmí být NULL (čte se jen `palette`).
 * @param color Barva atributu; vyšší bity než 2 se odříznou.
 * @return `palette[color] & 7`, bez palety `color & 7`.
 */
unsigned cg_screen_color(const st_CG_SCREEN_SRC *s, unsigned color);

/**
 * @brief Složí mapu: barvu stroje každého bodu 320 x 200.
 *
 * Bod (x, y) patří buňce (x div 8, y div 8) a bodu znaku (x mod 8, y mod 8); svítí, když
 * `(gen[(set << 11) | (code * 8) + (y mod 8)] >> (x mod 8)) & 1`; barva bodu je pak
 * cg_screen_color() z `fg`, jinak z `bg`. Čtou se jen buňky 40 x 25; bajty VRAM, na které žádná
 * buňka neukazuje, vliv nemají.
 *
 * @param s Zdroj; nesmí být NULL, `gen` také ne.
 * @param[out] out Barvy stroje 0 až 7 (na obrazovce, po paletě); přepíše se celé pole. Nesmí být NULL.
 */
void cg_screen_render(const st_CG_SCREEN_SRC *s, uint8_t out[CG_SCREEN_H][CG_SCREEN_W]);

/**
 * @brief Převede barvy stroje mapy na RGBA.
 *
 * Barva c (vyšší bity než 2 se odříznou) dá `color_rgb[cg_glyph_color_to_igrb(c)]` s alfou 255.
 * Zapíše se jen prvních 1280 bajtů každého řádku cíle.
 *
 * @param colors    Barvy z cg_screen_render(); nesmí být NULL.
 * @param color_rgb Tabulka barev displeje, 16 položek 0x00RRGGBB; nesmí být NULL.
 * @param[out] dst  Levý horní bod cíle (bajty R, G, B, A); @ref CG_SCREEN_H řádků. Nesmí být NULL.
 * @param stride    Délka řádku cíle v bajtech; aspoň 1280.
 */
void cg_screen_to_rgba(const uint8_t colors[CG_SCREEN_H][CG_SCREEN_W], const uint32_t color_rgb[16], uint8_t *dst, size_t stride);

/** @brief Největší zvětšení výřezu mapy (cg_screen_compose()). */
#define CG_SCREEN_COMPOSE_SCALE_MAX 8u

/**
 * @brief Složí výřez mapy (obdélník buněk) zvětšený celým násobkem do RGBA.
 *
 * Body skládá cg_screen_render() (do @p work_colors, celá mapa) a barvy převádí
 * cg_glyph_color_rgba(); jiné pravidlo bodu ani barvy funkce nemá. Rozměr obrazu je
 * `cols * 8 * scale` x `rows * 8 * scale` bodů, řádky bez mezer, alfa 255.
 *
 * @param s           Zdroj; nesmí být NULL, `gen` také ne.
 * @param color_rgb   Tabulka barev displeje, 16 položek 0x00RRGGBB; nesmí být NULL.
 * @param col         Levý sloupec obdélníku.
 * @param row         Horní řádek obdélníku.
 * @param cols        Šířka obdélníku v buňkách (aspoň 1).
 * @param rows        Výška obdélníku v buňkách (aspoň 1).
 * @param scale       Zvětšení 1 až @ref CG_SCREEN_COMPOSE_SCALE_MAX.
 * @param work_colors Pracovní pole @ref CG_SCREEN_W * @ref CG_SCREEN_H bajtů (přepíše se); nesmí být NULL.
 * @param[out] dst    Cíl; nesmí být NULL.
 * @param dst_size    Velikost cíle v bajtech.
 * @param[out] w_px   Šířka obrazu v bodech; nesmí být NULL.
 * @param[out] h_px   Výška obrazu v bodech; nesmí být NULL.
 * @return false = obdélník mimo 40 x 25, prázdný, zvětšení mimo rozsah nebo malý cíl; výstupy se pak nemění.
 */
bool cg_screen_compose(const st_CG_SCREEN_SRC *s, const uint32_t color_rgb[16], unsigned col, unsigned row, unsigned cols, unsigned rows,
                       unsigned scale, uint8_t *work_colors, uint8_t *dst, size_t dst_size, unsigned *w_px, unsigned *h_px);

/**
 * @brief Počet buněk textu (0 až 1000) pro každý glyf obrazovky.
 *
 * Počítá se podle kódu a sady (bit 7 atributu), ne podle obrazu znaku. Součet všech položek je
 * vždy 1000.
 *
 * @param s Zdroj; nesmí být NULL (čtou se `chr`, `attr`, `row_off`).
 * @param[out] use Počty podle glyfu (sada * 256 + kód); přepíše se celé pole. Nesmí být NULL.
 */
void cg_screen_usage(const st_CG_SCREEN_SRC *s, uint16_t use[CG_SCREEN_GLYPHS]);

/**
 * @brief Glyf obrazovky -> index znaku zdroje se stavbou (sady, znaků v sadě, kód prvního znaku).
 *
 * Znak zdroje sady s s pořadím i má index `s * per_set + i` a kód `first_code + i` (rozvržení
 * okna). Jediné místo převodu mezi obrazovkou a zdrojem znaků; okno ani nástroje ho nepočítají
 * samy.
 *
 * @param glyph      Glyf `sada * 256 + kód`.
 * @param sets       Počet sad zdroje (1 nebo 2).
 * @param per_set    Znaků v sadě.
 * @param first_code Kód prvního znaku sady.
 * @return Index; -1 = zdroj glyf nemá (jedna sada a glyf sady 2, kód pod `first_code`, kód za
 *         koncem sady, glyf mimo 0 až 511, neplatná stavba).
 */
int cg_screen_glyph_to_index(unsigned glyph, unsigned sets, unsigned per_set, unsigned first_code);

/**
 * @brief Index znaku zdroje -> glyf obrazovky (inverze cg_screen_glyph_to_index()).
 * @param index      Index znaku zdroje.
 * @param sets       Počet sad zdroje (1 nebo 2).
 * @param per_set    Znaků v sadě.
 * @param first_code Kód prvního znaku sady.
 * @return Glyf 0 až 511; -1 = index mimo zdroj, kód přes 255 nebo neplatná stavba.
 */
int cg_screen_index_to_glyph(unsigned index, unsigned sets, unsigned per_set, unsigned first_code);

#ifdef __cplusplus
}
#endif

#endif /* CG_SCREEN_MODULE_H */
