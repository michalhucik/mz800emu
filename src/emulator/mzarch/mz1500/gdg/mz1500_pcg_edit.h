/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_edit.h
 * @brief Editace znaků PCG MZ-1500 pro okno PCG Editor: množina kódů, plátno, kreslení, transformace, schránka.
 *
 * Modul pracuje nad třemi rovinami PCG (modrá, červená, zelená po @ref MZ1500_PCG_PLANE_SIZE
 * bajtech), které dodá volající (pracovní kopie okna, roviny projektu). Do stroje nezapisuje;
 * zápis do stroje i do projektu dělá okno podle množiny změněných kódů, kterou operace vrací.
 *
 * Pravidla bodu (stejná jako mz1500_pcg_view.h): index bodu = bit roviny 1 + 2 * bit roviny 2
 * + 4 * bit roviny 3; levý bod znaku je bit 7; řádek y znaku `kód` leží v rovině na offsetu
 * `kód * 8 + y`. Bajty jednoho znaku se předávají jako 24 bajtů (@ref PCG_EDIT_CHAR_BYTES):
 * 8 bajtů modré, 8 červené, 8 zelené roviny (pořadí exportu Hex okna).
 *
 * **Plátno** (@ref st_PCG_EDIT_CANVAS) je obdélník pozic archu nejvýš 8 x 8 znaků, se kterým
 * se kreslí jako s jednou plochou (w * 8) x (h * 8) bodů. Kódy plátna jsou jedinečné
 * (rozvržení archu je bijekce); prázdná místa archu (-1) se nekreslí ani needitují.
 *
 * Společná pravidla operací, které mění roviny:
 *  - parametr `changed` smí být NULL; když není, přidají se do něj **jen kódy, jejichž
 *    24 bajtů se operací skutečně změnilo** (do množiny se jen přidává, nemaže se);
 *  - kód nad 3FFh v seznamu kódů se ignoruje.
 *
 * Čisté jádro bez závislosti na emulátoru (jen `<stdint.h>`, `<stdbool.h>`, `<stddef.h>`,
 * `<string.h>` a modul mz1500_pcg_view.h): nečte globály jádra, nealokuje a nemá podmínky
 * na `MZARCH`, takže se dá testovat jako STANDALONE.
 *
 * @par Vlákna
 * Funkce nemají stav ani synchronizaci; jsou reentrantní a smí je volat kterékoli vlákno nad
 * daty, která mu patří.
 */

#ifndef MZ1500_PCG_EDIT_H
#define MZ1500_PCG_EDIT_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "mz1500_pcg_view.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Největší rozměr plátna ve znacích (šířka i výška). */
#define PCG_EDIT_CANVAS_MAX 8
/** @brief Návratová hodnota mz1500_pcg_edit_get() pro bod mimo plátno nebo v prázdném místě archu. */
#define PCG_EDIT_NONE       0xFFu
/** @brief Bajtů jednoho znaku: 8 B modrá, 8 B červená, 8 B zelená rovina (pořadí exportu Hex). */
#define PCG_EDIT_CHAR_BYTES 24
/** @brief Největší počet pozic schránky (w * h). */
#define PCG_EDIT_CLIP_MAX   1024
/** @brief Největší počet úseků po sobě jdoucích kódů v množině (1024 kódů dá nejvýš 512 úseků). */
#define PCG_EDIT_RUNS_MAX   512

/**
 * @brief Množina kódů znaků 0 až 3FFh (bitová mapa).
 *
 * Kód c je v množině, když `bits[c >> 3] & (1 << (c & 7))`. Nulová struktura je prázdná
 * množina. Struktura má 128 bajtů; smí být na zásobníku.
 */
typedef struct st_PCG_EDIT_SET {
    uint8_t bits[MZ1500_PCG_CHARS / 8]; /**< bit kódu c = bits[c >> 3] & (1 << (c & 7)) */
} st_PCG_EDIT_SET;

/**
 * @brief Vyprázdní množinu.
 * @param[out] s Množina; nesmí být NULL.
 */
void mz1500_pcg_edit_set_clear(st_PCG_EDIT_SET *s);

/**
 * @brief Přidá kód do množiny.
 * @param s    Množina; nesmí být NULL.
 * @param code Kód 0 až 3FFh; vyšší hodnota se ignoruje (množina se nezmění).
 */
void mz1500_pcg_edit_set_add(st_PCG_EDIT_SET *s, unsigned code);

/**
 * @brief Je kód v množině?
 * @param s    Množina; nesmí být NULL.
 * @param code Kód; hodnota nad 3FFh dá false.
 * @return true = kód je v množině.
 */
bool mz1500_pcg_edit_set_has(const st_PCG_EDIT_SET *s, unsigned code);

/**
 * @brief Počet kódů v množině.
 * @param s Množina; nesmí být NULL.
 * @return 0 až 1024.
 */
unsigned mz1500_pcg_edit_set_count(const st_PCG_EDIT_SET *s);

/**
 * @brief Sjednocení: přidá do @p dst všechny kódy z @p src.
 * @param dst Cílová množina; nesmí být NULL.
 * @param src Přidávaná množina; nesmí být NULL (smí být totožná s @p dst).
 */
void mz1500_pcg_edit_set_union(st_PCG_EDIT_SET *dst, const st_PCG_EDIT_SET *src);

/** @brief Úsek po sobě jdoucích kódů: `first` až `first + count - 1`. */
typedef struct st_PCG_EDIT_RUN {
    uint16_t first; /**< první kód úseku */
    uint16_t count; /**< počet kódů úseku, aspoň 1 */
} st_PCG_EDIT_RUN;

/**
 * @brief Rozloží množinu na úseky po sobě jdoucích kódů (vzestupně).
 *
 * Množina 1024 kódů má nejvýš 512 úseků (každý druhý kód), pole @ref PCG_EDIT_RUNS_MAX tedy
 * stačí vždy.
 *
 * @param s Množina; nesmí být NULL.
 * @param[out] runs Úseky; nesmí být NULL. Zapíše se jen prvních n položek.
 * @return Počet úseků n (0 pro prázdnou množinu).
 */
unsigned mz1500_pcg_edit_set_runs(const st_PCG_EDIT_SET *s, st_PCG_EDIT_RUN runs[PCG_EDIT_RUNS_MAX]);

/**
 * @brief Přečte 24 bajtů znaku z rovin (8 B modrá, 8 B červená, 8 B zelená).
 * @param plane Tři roviny; nesmí být NULL.
 * @param code  Kód; vyšší bity se odříznou maskou 3FFh.
 * @param[out] out 24 bajtů; nesmí být NULL.
 */
void mz1500_pcg_edit_char_get(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code,
                              uint8_t out[PCG_EDIT_CHAR_BYTES]);

/**
 * @brief Zapíše 24 bajtů znaku do rovin (pořadí jako mz1500_pcg_edit_char_get()).
 * @param plane Tři roviny; nesmí být NULL.
 * @param code  Kód; vyšší bity se odříznou maskou 3FFh.
 * @param in    24 bajtů; nesmí být NULL a nesmí ležet v @p plane.
 * @param changed Množina změněných kódů, smí být NULL; kód se přidá, jen když se bajty liší.
 */
void mz1500_pcg_edit_char_set(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code,
                              const uint8_t in[PCG_EDIT_CHAR_BYTES], st_PCG_EDIT_SET *changed);

/**
 * @brief Plátno: obdélník pozic archu, se kterým se kreslí jako s jednou plochou.
 *
 * Invarianty platného plátna (po mz1500_pcg_edit_canvas_from_sheet()): `w` a `h` 1 až
 * @ref PCG_EDIT_CANVAS_MAX; `code[y][x]` uvnitř w x h je kód 0 až 3FFh nebo -1 (prázdné místo
 * archu), mimo w x h vždy -1; kódy uvnitř jsou navzájem různé. Plocha má (w * 8) x (h * 8) bodů,
 * bod (x, y) leží ve znaku `code[y / 8][x / 8]`, v jeho bitu `0x80 >> (x & 7)` řádku `y & 7`.
 */
typedef struct st_PCG_EDIT_CANVAS {
    unsigned w, h;                                             /**< rozměr ve znacích, 1 až 8 */
    int16_t  code[PCG_EDIT_CANVAS_MAX][PCG_EDIT_CANVAS_MAX];   /**< [y][x]: kód nebo -1 (prázdné místo archu); mimo w x h -1 */
} st_PCG_EDIT_CANVAS;

/**
 * @brief Sestaví plátno z obdélníku pozic archu.
 * @param[out] cv Plátno; nesmí být NULL. Při neúspěchu se nemění.
 * @param a    Sestavené rozvržení archu; nesmí být NULL.
 * @param col0 Levý sloupec obdélníku.
 * @param row0 Horní řádek obdélníku.
 * @param w    Šířka ve znacích, 1 až @ref PCG_EDIT_CANVAS_MAX.
 * @param h    Výška ve znacích, 1 až @ref PCG_EDIT_CANVAS_MAX.
 * @return true = sestaveno; false = rozměr mimo 1 až 8, obdélník přes okraj archu nebo
 *         prázdné sestavení archu.
 */
bool mz1500_pcg_edit_canvas_from_sheet(st_PCG_EDIT_CANVAS *cv, const st_PCG_VIEW_ARRANGE *a,
                                       unsigned col0, unsigned row0, unsigned w, unsigned h);

/**
 * @brief Počet pozic plátna, které nesou kód (ne prázdné místo).
 * @param cv Plátno; nesmí být NULL.
 * @return 0 až w * h.
 */
unsigned mz1500_pcg_edit_canvas_chars(const st_PCG_EDIT_CANVAS *cv);

/**
 * @brief Index bodu plátna.
 * @param plane Tři roviny; nesmí být NULL.
 * @param cv    Plátno; nesmí být NULL.
 * @param x     Sloupec bodu 0 až w * 8 - 1.
 * @param y     Řádek bodu 0 až h * 8 - 1.
 * @return Index 0 až 7, nebo @ref PCG_EDIT_NONE pro bod mimo plochu nebo v prázdném místě.
 */
uint8_t mz1500_pcg_edit_get(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                            int x, int y);

/**
 * @brief Nastaví index bodu plátna.
 *
 * V bodě (bit `0x80 >> (x & 7)` bajtu řádku `y & 7` znaku) nastaví bity tří rovin podle
 * indexu: bit 0 indexu modrá, bit 1 červená, bit 2 zelená.
 *
 * @param plane Tři roviny; nesmí být NULL.
 * @param cv    Plátno; nesmí být NULL.
 * @param x     Sloupec bodu.
 * @param y     Řádek bodu.
 * @param index Index barvy; maskuje se `& 7`.
 * @param changed Množina změněných kódů, smí být NULL.
 * @return false = bod mimo plochu nebo v prázdném místě (nic se nezmění); jinak true (i když
 *         bod už index měl).
 */
bool mz1500_pcg_edit_put(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv, int x, int y,
                         unsigned index, st_PCG_EDIT_SET *changed);

/**
 * @brief Čára Bresenhamovým algoritmem včetně obou krajních bodů.
 *
 * Body mimo plochu a v prázdných místech se přeskočí.
 *
 * @param plane Tři roviny; nesmí být NULL.
 * @param cv    Plátno; nesmí být NULL.
 * @param x0    Sloupec prvního bodu.
 * @param y0    Řádek prvního bodu.
 * @param x1    Sloupec posledního bodu.
 * @param y1    Řádek posledního bodu.
 * @param index Index barvy (`& 7`).
 * @param changed Množina změněných kódů, smí být NULL.
 */
void mz1500_pcg_edit_line(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                          int x0, int y0, int x1, int y1, unsigned index, st_PCG_EDIT_SET *changed);

/**
 * @brief Obdélník mezi dvěma rohy (v libovolném pořadí): obvod, nebo plocha.
 *
 * Body mimo plochu a v prázdných místech se přeskočí.
 *
 * @param plane Tři roviny; nesmí být NULL.
 * @param cv    Plátno; nesmí být NULL.
 * @param x0    Sloupec jednoho rohu.
 * @param y0    Řádek jednoho rohu.
 * @param x1    Sloupec protějšího rohu.
 * @param y1    Řádek protějšího rohu.
 * @param index Index barvy (`& 7`).
 * @param filled true = celá plocha, false = jen obvod.
 * @param changed Množina změněných kódů, smí být NULL.
 */
void mz1500_pcg_edit_rect(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                          int x0, int y0, int x1, int y1, unsigned index, bool filled, st_PCG_EDIT_SET *changed);

/**
 * @brief Výplň souvislé oblasti (4-sousedství).
 *
 * Obarví startovní bod a všechny body plátna se stejným indexem, které jsou s ním spojené přes
 * sousedy vlevo, vpravo, nahoře a dole. Přes prázdná místa archu výplň nepřechází.
 *
 * @param plane Tři roviny; nesmí být NULL.
 * @param cv    Plátno; nesmí být NULL.
 * @param x     Sloupec startovního bodu.
 * @param y     Řádek startovního bodu.
 * @param index Index barvy (`& 7`).
 * @param changed Množina změněných kódů, smí být NULL.
 * @return Počet obarvených bodů; 0 (nic se nezmění), když start leží mimo plochu, v prázdném
 *         místě, nebo už má cílový index.
 */
unsigned mz1500_pcg_edit_fill(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                              int x, int y, unsigned index, st_PCG_EDIT_SET *changed);

/** @brief Transformace celé plochy plátna (W = w * 8, H = h * 8 bodů). */
typedef enum en_PCG_EDIT_XFORM {
    PCG_EDIT_FLIP_H = 0,  /**< zrcadlo vodorovně: (x, y) <- (W - 1 - x, y) */
    PCG_EDIT_FLIP_V,      /**< zrcadlo svisle: (x, y) <- (x, H - 1 - y) */
    PCG_EDIT_ROTATE_CW,   /**< otočení o 90 stupňů po směru hodin, jen w == h: (x, y) <- (y, W - 1 - x) */
    PCG_EDIT_SHIFT_LEFT,  /**< posun o bod doleva, levý sloupec vstoupí vpravo */
    PCG_EDIT_SHIFT_RIGHT, /**< posun o bod doprava, pravý sloupec vstoupí vlevo */
    PCG_EDIT_SHIFT_UP,    /**< posun o bod nahoru, horní řádek vstoupí dole */
    PCG_EDIT_SHIFT_DOWN   /**< posun o bod dolů, dolní řádek vstoupí nahoře */
} en_PCG_EDIT_XFORM;

/**
 * @brief Transformace celé plochy plátna.
 *
 * Celá plocha se nejdřív přečte do pomocného bufferu, pak se zapíše. Zdrojový bod v prázdném
 * místě dává index 0; cílový bod v prázdném místě se zahodí. Zápis (x, y) <- (sx, sy) znamená:
 * bod (x, y) dostane index, který měl bod (sx, sy) před operací.
 *
 * @param plane Tři roviny; nesmí být NULL.
 * @param cv    Plátno; nesmí být NULL.
 * @param op    Transformace.
 * @param changed Množina změněných kódů, smí být NULL.
 * @return false (nic se nezmění) u @ref PCG_EDIT_ROTATE_CW při w != h a u neplatné hodnoty
 *         @p op; jinak true.
 */
bool mz1500_pcg_edit_transform(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                               en_PCG_EDIT_XFORM op, st_PCG_EDIT_SET *changed);

/**
 * @brief Vymaže znaky ze seznamu (všech 24 bajtů na 0).
 * @param plane Tři roviny; nesmí být NULL.
 * @param codes Kódy; smí být NULL jen při n == 0. Kód nad 3FFh se ignoruje.
 * @param n     Počet kódů.
 * @param changed Množina změněných kódů, smí být NULL.
 */
void mz1500_pcg_edit_clear(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const uint16_t *codes, unsigned n,
                           st_PCG_EDIT_SET *changed);

/**
 * @brief Invertuje vybrané roviny znaků ze seznamu (bajty `^= 0xFF`).
 *
 * Kód, který je v seznamu víckrát, se invertuje víckrát (sudý počet = beze změny); okno předává
 * seznam bez opakování.
 *
 * @param plane Tři roviny; nesmí být NULL.
 * @param codes Kódy; smí být NULL jen při n == 0. Kód nad 3FFh se ignoruje.
 * @param n     Počet kódů.
 * @param plane_mask Roviny: bit 0 modrá, bit 1 červená, bit 2 zelená; ostatní bity se
 *                   ignorují. Maska 0 nic nezmění.
 * @param changed Množina změněných kódů, smí být NULL.
 */
void mz1500_pcg_edit_invert(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const uint16_t *codes, unsigned n,
                            unsigned plane_mask, st_PCG_EDIT_SET *changed);

/**
 * @brief Prohodí 24 bajtů dvou znaků.
 * @param plane Tři roviny; nesmí být NULL.
 * @param a     Kód prvního znaku.
 * @param b     Kód druhého znaku.
 * @param changed Množina změněných kódů, smí být NULL (stejné znaky se do ní nepřidají).
 * @return false (nic se nezmění), když `a == b` nebo je některý kód nad 3FFh; jinak true.
 */
bool mz1500_pcg_edit_swap(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned a, unsigned b, st_PCG_EDIT_SET *changed);

/**
 * @brief Schránka okna: obdélník znaků archu s jejich bajty.
 *
 * Invarianty platné schránky (`valid`): `w`, `h` aspoň 1 a `w * h <= PCG_EDIT_CLIP_MAX`;
 * pozice (x, y) obdélníku má index `y * w + x`; `has[i]` 1 = pozice nesla znak a `data[i]` jsou
 * jeho bajty, 0 = prázdné místo archu (`data[i]` bez významu). Struktura má asi 26 KB:
 * volající ji drží staticky nebo na haldě, ne na zásobníku.
 */
typedef struct st_PCG_EDIT_CLIP {
    bool     valid;                                         /**< schránka nese obsah */
    unsigned w, h;                                          /**< tvar v pozicích archu, w * h <= PCG_EDIT_CLIP_MAX */
    uint8_t  has[PCG_EDIT_CLIP_MAX];                        /**< pozice y * w + x nese znak (ne prázdné místo) */
    uint8_t  data[PCG_EDIT_CLIP_MAX][PCG_EDIT_CHAR_BYTES];  /**< bajty znaku pozice (pořadí jako mz1500_pcg_edit_char_get()) */
} st_PCG_EDIT_CLIP;

/**
 * @brief Zkopíruje obdélník pozic archu do schránky.
 * @param[out] clip Schránka; nesmí být NULL. Při neúspěchu se nemění.
 * @param plane Tři roviny; nesmí být NULL.
 * @param a     Sestavené rozvržení archu; nesmí být NULL.
 * @param col0  Levý sloupec obdélníku.
 * @param row0  Horní řádek obdélníku.
 * @param w     Šířka v pozicích, aspoň 1.
 * @param h     Výška v pozicích, aspoň 1.
 * @return false, když obdélník neleží celý v archu, má nulový rozměr nebo víc než
 *         @ref PCG_EDIT_CLIP_MAX pozic; jinak true a `clip->valid`.
 */
bool mz1500_pcg_edit_clip_copy(st_PCG_EDIT_CLIP *clip, const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                               const st_PCG_VIEW_ARRANGE *a, unsigned col0, unsigned row0, unsigned w, unsigned h);

/**
 * @brief Vloží tvar schránky do archu od pozice (col0, row0).
 *
 * Kopíruje jen pozice, kde schránka nese znak (`has` 1) a cílová pozice archu nese kód;
 * ostatní cílové pozice se nemění.
 *
 * @param clip  Schránka; nesmí být NULL.
 * @param plane Tři roviny; nesmí být NULL.
 * @param a     Sestavené rozvržení archu; nesmí být NULL.
 * @param col0  Levý sloupec cíle.
 * @param row0  Horní řádek cíle.
 * @param changed Množina změněných kódů, smí být NULL.
 * @return false (nic se nezmění), když schránka není platná nebo tvar přesahuje arch; jinak true.
 */
bool mz1500_pcg_edit_clip_paste(const st_PCG_EDIT_CLIP *clip, uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                                const st_PCG_VIEW_ARRANGE *a, unsigned col0, unsigned row0, st_PCG_EDIT_SET *changed);

#ifdef __cplusplus
}
#endif

#endif /* MZ1500_PCG_EDIT_H */
