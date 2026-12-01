/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_sprite.h
 * @brief Sprity PCG MZ-1500 pro okno PCG Editor: obdélník kódů znaků, sejmutí z obrazovky a z archu, obraz a textový export.
 *
 * Sprite je pojmenovaný obdélník W x H buněk; každá buňka nese kód znaku PCG (0 až 3FFh),
 * nebo je prázdná. Sprite drží jen **kódy**: kresba se bere z rovin, které dodá volající
 * (živý stroj, zmrazený snímek nebo projekt).
 *
 * Textový export (mz1500_pcg_export_text()) skládá zdroj ASM (direktivy DB a DW, zápis hex
 * podle stylu báze: velká písmena, přípona `h`, nula na začátku, když by číslo začínalo
 * písmenem) nebo řádky hex 24 bajtů na znak. Že výstup ASM přeloží konkrétní assembler,
 * není ověřené [neověřeno]; tvar je určený pro pasmo a podobné assemblery.
 *
 * Čisté jádro bez závislosti na emulátoru (jen `<stdint.h>`, `<stdbool.h>`, `<stddef.h>`,
 * `<string.h>`, `<stdio.h>` a modul mz1500_pcg_view.h): nečte globály jádra, nealokuje a nemá
 * podmínky na `MZARCH`, takže se dá testovat jako STANDALONE.
 *
 * @par Vlákna
 * Funkce nemají stav ani synchronizaci; jsou reentrantní a smí je volat kterékoli
 * vlákno nad daty, která mu patří.
 */

#ifndef MZ1500_PCG_SPRITE_H
#define MZ1500_PCG_SPRITE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "mz1500_pcg_view.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Největší šířka spritu v buňkách (šířka obrazovky). */
#define PCG_SPRITE_W_MAX    40
/** @brief Největší výška spritu v buňkách (výška obrazovky). */
#define PCG_SPRITE_H_MAX    25
/** @brief Velikost pole jména včetně ukončovací nuly; jméno má 1 až 31 bajtů UTF-8 bez řídicích znaků. */
#define PCG_SPRITE_NAME_MAX 32
/** @brief Hodnota prázdné buňky spritu. */
#define PCG_SPRITE_EMPTY    (-1)
/** @brief Největší počet spritů v okně a v projektu. */
#define PCG_SPRITES_MAX     256

/**
 * @brief Sprite: pojmenovaný obdélník kódů znaků PCG.
 *
 * Invarianty platného spritu: `name` splňuje mz1500_pcg_sprite_name_valid(); `w` 1 až
 * @ref PCG_SPRITE_W_MAX, `h` 1 až @ref PCG_SPRITE_H_MAX; buňka `cell[y][x]` uvnitř w x h je
 * kód 0 až 3FFh nebo @ref PCG_SPRITE_EMPTY, buňky mimo w x h jsou vždy @ref PCG_SPRITE_EMPTY.
 * Struktura má asi 2 KB; volající ji smí mít na zásobníku.
 */
typedef struct st_PCG_SPRITE {
    char     name[PCG_SPRITE_NAME_MAX];                 /**< jméno (UTF-8, ukončené nulou) */
    unsigned w, h;                                      /**< rozměr v buňkách */
    int16_t  cell[PCG_SPRITE_H_MAX][PCG_SPRITE_W_MAX];  /**< [y][x]: kód 0 až 3FFh nebo PCG_SPRITE_EMPTY; mimo w x h EMPTY */
} st_PCG_SPRITE;

/**
 * @brief Je jméno spritu platné?
 *
 * Platné jméno má 1 až 31 bajtů, je správně utvořené UTF-8 podle RFC 3629 (oddíl 4: vedoucí
 * bajt 00h až 7Fh, 0C2h až 0DFh, 0E0h až 0EFh nebo 0F0h až 0F4h s odpovídajícím počtem
 * pokračovacích bajtů; bez přeplněných tvarů, bez surrogátů U+D800 až U+DFFF a bez bodů nad
 * U+10FFFF) a neobsahuje řídicí znaky (bajty pod 20h, 7Fh a znaky C1 U+0080 až U+009F).
 *
 * @param name Jméno; NULL = neplatné.
 * @return true = platné.
 */
bool mz1500_pcg_sprite_name_valid(const char *name);

/**
 * @brief Založí prázdný sprite daného rozměru a jména.
 * @param[out] s   Sprite; nesmí být NULL. Při neúspěchu se nemění.
 * @param name     Jméno (mz1500_pcg_sprite_name_valid()).
 * @param w        Šířka 1 až @ref PCG_SPRITE_W_MAX.
 * @param h        Výška 1 až @ref PCG_SPRITE_H_MAX.
 * @return false = neplatný rozměr nebo jméno; jinak true a všechny buňky jsou prázdné.
 */
bool mz1500_pcg_sprite_init(st_PCG_SPRITE *s, const char *name, unsigned w, unsigned h);

/**
 * @brief Změní rozměr spritu.
 *
 * Obsah vlevo nahoře zůstane; přidané buňky jsou prázdné, odebrané se vymažou (zůstane
 * invariant "mimo w x h prázdné").
 *
 * @param s Sprite; nesmí být NULL. Při neúspěchu se nemění.
 * @param w Nová šířka 1 až @ref PCG_SPRITE_W_MAX.
 * @param h Nová výška 1 až @ref PCG_SPRITE_H_MAX.
 * @return false = neplatný rozměr.
 */
bool mz1500_pcg_sprite_resize(st_PCG_SPRITE *s, unsigned w, unsigned h);

/**
 * @brief Sejme sprite z obdélníku buněk obrazovky.
 *
 * Buňka s povoleným PCG (bit 3 bajtu PCGHI) dá kód `((hi & 0xC0) << 2) | code`, buňka bez
 * PCG je prázdná. Rozměr spritu je w x h; jméno se nemění.
 *
 * @param s         Sprite; nesmí být NULL. Při neúspěchu se nemění.
 * @param vram_code Dolních 8 bitů kódu PCG pro 1024 buněk (VRAM 0D400h); nesmí být NULL.
 * @param vram_hi   Bajty PCGHI pro 1024 buněk (VRAM 0DC00h); nesmí být NULL.
 * @param col0      Levý sloupec obdélníku (0 až 39).
 * @param row0      Horní řádek obdélníku (0 až 24).
 * @param w         Šířka 1 až 40.
 * @param h         Výška 1 až 25.
 * @return false = obdélník přesahuje obrazovku 40 x 25 nebo je prázdný.
 */
bool mz1500_pcg_sprite_grab_screen(st_PCG_SPRITE *s, const uint8_t vram_code[1024], const uint8_t vram_hi[1024],
                                   unsigned col0, unsigned row0, unsigned w, unsigned h);

/**
 * @brief Sprite z obdélníku pozic archu: pozice se znakem dá jeho kód, prázdné místo prázdnou buňku.
 *
 * Rozměr spritu je w x h; jméno se nemění.
 *
 * @param s    Sprite; nesmí být NULL. Při neúspěchu se nemění.
 * @param a    Sestavené rozvržení archu; NULL nebo prázdné = neúspěch.
 * @param col0 Levý sloupec obdélníku.
 * @param row0 Horní řádek obdélníku.
 * @param w    Šířka 1 až @ref PCG_SPRITE_W_MAX.
 * @param h    Výška 1 až @ref PCG_SPRITE_H_MAX.
 * @return false = obdélník přesahuje arch nebo meze spritu.
 */
bool mz1500_pcg_sprite_from_sheet(st_PCG_SPRITE *s, const st_PCG_VIEW_ARRANGE *a,
                                  unsigned col0, unsigned row0, unsigned w, unsigned h);

/**
 * @brief Nastaví nebo vyprázdní jednu buňku spritu.
 * @param s    Sprite; nesmí být NULL.
 * @param x    Sloupec 0 až w - 1.
 * @param y    Řádek 0 až h - 1.
 * @param code Kód 0 až 3FFh, nebo -1 (@ref PCG_SPRITE_EMPTY) = vyprázdnit.
 * @return false = buňka mimo sprite nebo kód mimo rozsah (sprite se nemění).
 */
bool mz1500_pcg_sprite_set_cell(st_PCG_SPRITE *s, unsigned x, unsigned y, int code);

/**
 * @brief Jedinečné kódy spritu v pořadí prvního výskytu (po řádcích, zleva doprava).
 * @param s   Sprite; nesmí být NULL.
 * @param[out] out Kódy; nesmí být NULL (místo pro @ref PCG_SPRITE_W_MAX * @ref PCG_SPRITE_H_MAX položek).
 * @return Počet kódů (0 u spritu z prázdných buněk).
 */
unsigned mz1500_pcg_sprite_chars(const st_PCG_SPRITE *s, uint16_t out[PCG_SPRITE_W_MAX * PCG_SPRITE_H_MAX]);

/**
 * @brief Vykreslí sprite do bufferu RGBA (w * 8) x (h * 8) bodů.
 *
 * Buňka s kódem se kreslí mz1500_pcg_view_render_char() (průhledný index má barvu `colors[0]`,
 * tj. alfu 0); prázdná buňka má všechny body {0, 0, 0, 0}.
 *
 * @param plane  Tři roviny; nesmí být NULL.
 * @param s      Sprite; nesmí být NULL.
 * @param planes Pohled.
 * @param colors Barvy indexů z mz1500_pcg_view_colors(); nesmí být NULL.
 * @param[out] dst Buffer aspoň stride * h * 8 bajtů; nesmí být NULL.
 * @param stride Délka řádku v bajtech, aspoň w * 8 * 4.
 */
void mz1500_pcg_sprite_render(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_SPRITE *s,
                              en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4], uint8_t *dst, size_t stride);

/**
 * @brief Rozměr obrázku exportu spritu (jako mz1500_pcg_view_export_size() pro w x h buněk).
 * @param s     Sprite; nesmí být NULL.
 * @param scale Zvětšení 1 až @ref PCG_VIEW_EXPORT_SCALE_MAX.
 * @param grid  Mřížka mezi buňkami (čára 1 bod).
 * @param[out] w Šířka v bodech; nesmí být NULL.
 * @param[out] h Výška v bodech; nesmí být NULL.
 */
void mz1500_pcg_sprite_export_size(const st_PCG_SPRITE *s, unsigned scale, bool grid, unsigned *w, unsigned *h);

/**
 * @brief Složí obrázek RGBA pro export spritu (stejná pravidla jako mz1500_pcg_view_export_compose()).
 *
 * Bod znaku je čtverec scale x scale. Průhledné body (index 0) a prázdné buňky mají při
 * `transparent == false` barvu {0, 0, 0, 255}, při `transparent == true` {0, 0, 0, 0}. Čára
 * mřížky mezi buňkami má barvu @ref PCG_VIEW_EXPORT_GRID_RGB a alfu 255.
 *
 * @param plane       Tři roviny; nesmí být NULL.
 * @param s           Sprite; nesmí být NULL.
 * @param planes      Pohled.
 * @param colors      Barvy indexů; nesmí být NULL.
 * @param scale       Zvětšení 1 až @ref PCG_VIEW_EXPORT_SCALE_MAX.
 * @param grid        Mřížka mezi buňkami.
 * @param transparent Zachovat průhlednost.
 * @param[out] dst    Buffer těsných řádků, 4 bajty na bod, rozměr podle mz1500_pcg_sprite_export_size().
 * @return false (nic se nezapíše), když rozměr spritu je mimo meze nebo `scale` mimo rozsah.
 */
bool mz1500_pcg_sprite_export_compose(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_SPRITE *s,
                                      en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4],
                                      unsigned scale, bool grid, bool transparent, uint8_t *dst);

/** @brief Tvar textového exportu znaků (mz1500_pcg_export_text()). */
typedef enum en_PCG_TEXT_FORMAT {
    PCG_TEXT_ASM_BY_CHAR = 0,   /**< ASM: po znacích, řádek komentáře s kódem a tři řádky DB na znak (modrá, červená, zelená) */
    PCG_TEXT_ASM_BY_PLANE,      /**< ASM: tři bloky po rovinách (modrá, červená, zelená), řádek DB na znak */
    PCG_TEXT_HEX24              /**< řádek na znak: kód, dvojtečka, mezera a 48 hex číslic (modrá, červená, zelená) */
} en_PCG_TEXT_FORMAT;

/**
 * @brief Platné návěští ASM ze jména.
 *
 * Znaky mimo `A-Z a-z 0-9 _` se nahradí `_` (znak UTF-8 o více bajtech jedním `_`); prázdné
 * jméno nebo jméno, které nezačíná písmenem, dostane předponu `pcg_` (např. `3d hero` ->
 * `pcg_3d_hero`); výsledek se ořízne na 31 znaků. Funkce je idempotentní: platné návěští
 * se nemění.
 *
 * @param name Jméno; NULL = prázdné.
 * @param[out] out Návěští ukončené nulou; nesmí být NULL.
 * @param size Velikost výstupu (32 stačí vždy); při menší se ořízne dál, 0 = nic.
 */
void mz1500_pcg_asm_label(const char *name, char *out, size_t size);

/**
 * @brief Textový export znaků (a volitelně mapy spritu) do bufferu.
 *
 * Zakončení řádku LF (i za posledním řádkem). Varianty ASM začínají hlavičkou
 *
 *     ; PCG characters for Sharp MZ-1500, exported by PCG Editor
 *     ; <N> characters, 24 bytes each: plane 1 (blue), plane 2 (red), plane 3 (green),
 *     ; 8 bytes per plane from the top row, bit 7 = left dot
 *
 * (u N = 1 `1 character`). Za ní, oddělené vždy jedním prázdným řádkem, přijde mapa (jen
 * s @p map != NULL: řádek `<label>_map:` s komentářem `; <W> x <H> cells, row by row, 0FFFFh =
 * empty cell` od sloupce 32, nebo jednou mezerou za delším návěštím, a řádek `DW` na řádek
 * spritu) a data znaků podle @p fmt. Řádek dat: 8 mezer, direktiva, 6 mezer, hodnoty oddělené
 * čárkou bez mezer, u DB mezera, `; ` a komentář. Zápis hex: bajt dvě číslice + `h` (0A0h až
 * 0FFh s nulou navíc), slovo čtyři číslice + `h` (0A000h až 0FFFFh s nulou navíc, prázdná
 * buňka 0FFFFh), kód v komentáři tři číslice + `h`. @ref PCG_TEXT_HEX24 je bez hlavičky
 * a bez mapy: řádek `04C: ` a 48 hex číslic velkými písmeny.
 *
 * @param plane Tři roviny; nesmí být NULL.
 * @param codes Kódy znaků v pořadí výstupu (vyšší bity se odříznou maskou 3FFh); smí být NULL při n = 0.
 * @param n     Počet kódů.
 * @param map   Sprite pro mapu buněk; NULL = bez mapy (výběr znaků).
 * @param label Návěští; upraví se mz1500_pcg_asm_label() (platné návěští beze změny).
 * @param fmt   Tvar výstupu.
 * @param[out] buf  Výstup; smí být NULL při size = 0.
 * @param size  Velikost výstupu; při menší než potřebné se text zkrátí a ukončí nulou (je-li size > 0).
 * @return Délka celého textu bez nuly (jako snprintf), nezávisle na @p size.
 */
size_t mz1500_pcg_export_text(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const uint16_t *codes, unsigned n,
                              const st_PCG_SPRITE *map, const char *label, en_PCG_TEXT_FORMAT fmt,
                              char *buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* MZ1500_PCG_SPRITE_H */
