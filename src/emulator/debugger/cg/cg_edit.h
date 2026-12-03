/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_edit.h
 * @brief Editace znaků znakového generátoru pro okno Character Generator: množina znaků, plátno, kreslení, transformace, schránka, kopie z předlohy.
 *
 * Čisté jádro bez závislosti na emulátoru (jako cg_glyph.h): nečte globály jádra, nealokuje,
 * nemá podmínky na `MZARCH` a nepoužívá lokalizaci. Operace pracují nad zapisovatelnou sadou
 * (@ref st_CG_DATA), kterou dává volající (pracovní kopie okna), a do množiny `changed` přidávají
 * jen znaky, jejichž 8 bajtů se operací skutečně změnilo (malý zápis do stroje, malý krok undo).
 * Všechny parametry `changed` smí být NULL.
 *
 * Plátno (@ref st_CG_CANVAS) je obdélník pozic archu (nejvýš 8 x 8 znaků) jako jedna plocha
 * `w * 8` x `h * 8` bodů. Bod (x, y) plátna leží ve znaku `cv->ch[y / 8][x / 8]`, v řádku
 * `y & 7` a v bitu podle pořadí bitů sady: @ref CG_BIT0_LEFT maska `1 << (x & 7)`,
 * @ref CG_BIT7_LEFT maska `0x80 >> (x & 7)`. Body v prázdném místě archu (index -1) a mimo
 * plochu se při zápisu přeskočí a při čtení dávají -1.
 *
 * Schránka (@ref st_CG_CLIP) nese obraz znaků, ne bajty zdroje: bajty má uložené s levým bodem
 * v bitu 0 bez ohledu na pořadí bitů zdroje, takže znak zkopírovaný ze zdroje s levým bodem
 * v bitu 7 vypadá po vložení do zdroje s levým bodem v bitu 0 stejně.
 *
 * @par Vlákna
 * Funkce nemají stav ani synchronizaci; jsou reentrantní a smí je volat kterékoli vlákno nad
 * daty, která mu patří. Pomocné buffery (výplň, transformace) leží na zásobníku (nejvýš 8 KB
 * a 4 KB).
 */

#ifndef CG_EDIT_H
#define CG_EDIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "emulator/debugger/cg/cg_glyph.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Největší strana plátna ve znacích (plátno nejvýš 8 x 8 znaků, 64 x 64 bodů). */
#define CG_EDIT_CANVAS_MAX 8u
/** @brief Nejvíc pozic archu ve schránce okna (`w * h`). */
#define CG_EDIT_CLIP_MAX CG_CHARS_MAX
/** @brief Nejvíc úseků po sobě jdoucích znaků v množině (každý druhý znak z @ref CG_CHARS_MAX). */
#define CG_EDIT_RUNS_MAX (CG_CHARS_MAX / 2u)

/**
 * @brief Zapisovatelná sada znaků; data nevlastní.
 *
 * Invarianty jako @ref st_CG_FONT: `data != NULL`, `1 <= chars <= CG_CHARS_MAX`, `data` má
 * aspoň `chars * 8` bajtů (znak c, řádek y = `data[c * 8 + y]`). Vlastník dat je volající.
 */
typedef struct st_CG_DATA {
    uint8_t *data;        /**< `chars * 8` bajtů */
    unsigned chars;       /**< počet znaků */
    en_CG_BITORDER order; /**< pořadí bitů v bajtu řádku */
} st_CG_DATA;

/**
 * @brief Množina indexů znaků 0 až @ref CG_CHARS_MAX - 1.
 *
 * Znak c je v množině, když `bits[c >> 3] & (1 << (c & 7))`. Nulová struktura je prázdná množina.
 */
typedef struct st_CG_CHARSET {
    uint8_t bits[CG_CHARS_MAX / 8u]; /**< bitová mapa znaků */
} st_CG_CHARSET;

/**
 * @brief Vyprázdní množinu.
 * @param s Množina; nesmí být NULL.
 */
void cg_charset_clear(st_CG_CHARSET *s);

/**
 * @brief Přidá znak do množiny.
 * @param s  Množina; nesmí být NULL.
 * @param ch Index znaku; `ch >= CG_CHARS_MAX` se ignoruje.
 */
void cg_charset_add(st_CG_CHARSET *s, unsigned ch);

/**
 * @brief Je znak v množině?
 * @param s  Množina; nesmí být NULL.
 * @param ch Index znaku.
 * @return true = je; false i pro `ch >= CG_CHARS_MAX`.
 */
bool cg_charset_has(const st_CG_CHARSET *s, unsigned ch);

/**
 * @brief Počet znaků v množině.
 * @param s Množina; nesmí být NULL.
 * @return 0 až @ref CG_CHARS_MAX.
 */
unsigned cg_charset_count(const st_CG_CHARSET *s);

/**
 * @brief Sjednocení: `dst |= src`.
 * @param dst Cílová množina; nesmí být NULL.
 * @param src Přidávaná množina; nesmí být NULL.
 */
void cg_charset_union(st_CG_CHARSET *dst, const st_CG_CHARSET *src);

/** @brief Úsek po sobě jdoucích znaků množiny. */
typedef struct st_CG_RUN {
    uint16_t first; /**< první znak úseku */
    uint16_t count; /**< počet znaků úseku (aspoň 1) */
} st_CG_RUN;

/**
 * @brief Rozloží množinu na úseky po sobě jdoucích znaků (vzestupně).
 *
 * Úseky odděluje aspoň jeden chybějící znak, takže jich je nejvýš @ref CG_EDIT_RUNS_MAX.
 *
 * @param s    Množina; nesmí být NULL.
 * @param[out] runs Úseky; nesmí být NULL, místo pro @ref CG_EDIT_RUNS_MAX položek.
 * @return Počet úseků (prázdná množina 0).
 */
unsigned cg_charset_runs(const st_CG_CHARSET *s, st_CG_RUN runs[CG_EDIT_RUNS_MAX]);

/**
 * @brief Plátno: obdélník pozic archu jako jedna plocha bodů.
 *
 * Invarianty platného plátna: `1 <= w, h <= CG_EDIT_CANVAS_MAX`; `ch[y][x]` je pro `x < w`,
 * `y < h` index znaku na pozici archu, nebo -1 (prázdné místo archu); mimo `w x h` je -1.
 */
typedef struct st_CG_CANVAS {
    unsigned w;                                        /**< šířka ve znacích */
    unsigned h;                                        /**< výška ve znacích */
    int16_t ch[CG_EDIT_CANVAS_MAX][CG_EDIT_CANVAS_MAX]; /**< [y][x]: index znaku nebo -1 */
} st_CG_CANVAS;

/**
 * @brief Plátno z obdélníku pozic archu.
 * @param[out] cv Plátno; nesmí být NULL. Při false se nemění.
 * @param s    Rozvržení archu; nesmí být NULL.
 * @param col0 Levý sloupec obdélníku.
 * @param row0 Horní řádek obdélníku.
 * @param w    Šířka ve znacích (1 až @ref CG_EDIT_CANVAS_MAX).
 * @param h    Výška ve znacích (1 až @ref CG_EDIT_CANVAS_MAX).
 * @return false = neplatné rozvržení, prázdný obdélník, obdélník přes okraj archu nebo větší než 8 x 8.
 */
bool cg_canvas_from_sheet(st_CG_CANVAS *cv, const st_CG_SHEET *s, unsigned col0, unsigned row0, unsigned w, unsigned h);

/**
 * @brief Počet pozic plátna se znakem (bez prázdných míst).
 * @param cv Plátno; nesmí být NULL.
 * @return 0 až 64.
 */
unsigned cg_canvas_chars(const st_CG_CANVAS *cv);

/**
 * @brief Bod plátna.
 * @param f  Sada (čte se z ní); nesmí být NULL.
 * @param cv Plátno; nesmí být NULL.
 * @param x  Sloupec bodu 0 až `w * 8 - 1`.
 * @param y  Řádek bodu 0 až `h * 8 - 1`.
 * @return 1 bod svítí, 0 nesvítí; -1 = bod mimo plochu, v prázdném místě nebo ve znaku mimo sadu.
 */
int cg_edit_get(const st_CG_FONT *f, const st_CG_CANVAS *cv, int x, int y);

/**
 * @brief Nastaví nebo vynuluje bod plátna.
 * @param d       Sada; nesmí být NULL.
 * @param cv      Plátno; nesmí být NULL.
 * @param x       Sloupec bodu.
 * @param y       Řádek bodu.
 * @param on      true = bod svítí, false = pozadí.
 * @param changed Znak se přidá, když se jeho bajt změnil; smí být NULL.
 * @return false = bod mimo plochu, v prázdném místě nebo ve znaku mimo sadu (nic se nezmění).
 */
bool cg_edit_put(st_CG_DATA *d, const st_CG_CANVAS *cv, int x, int y, bool on, st_CG_CHARSET *changed);

/**
 * @brief Čára Bresenhamovým algoritmem včetně obou krajních bodů.
 *
 * Body mimo plochu nebo v prázdných místech se přeskočí.
 *
 * @param d       Sada; nesmí být NULL.
 * @param cv      Plátno; nesmí být NULL.
 * @param x0      Sloupec začátku.
 * @param y0      Řádek začátku.
 * @param x1      Sloupec konce.
 * @param y1      Řádek konce.
 * @param on      Hodnota bodů.
 * @param changed Změněné znaky; smí být NULL.
 */
void cg_edit_line(st_CG_DATA *d, const st_CG_CANVAS *cv, int x0, int y0, int x1, int y1, bool on, st_CG_CHARSET *changed);

/**
 * @brief Obdélník mezi dvěma rohy (v libovolném pořadí): obvod, při @p filled celá plocha.
 *
 * Body mimo plochu nebo v prázdných místech se přeskočí.
 *
 * @param d       Sada; nesmí být NULL.
 * @param cv      Plátno; nesmí být NULL.
 * @param x0      Sloupec prvního rohu.
 * @param y0      Řádek prvního rohu.
 * @param x1      Sloupec protějšího rohu.
 * @param y1      Řádek protějšího rohu.
 * @param on      Hodnota bodů.
 * @param filled  true = plný obdélník.
 * @param changed Změněné znaky; smí být NULL.
 */
void cg_edit_rect(st_CG_DATA *d, const st_CG_CANVAS *cv, int x0, int y0, int x1, int y1, bool on, bool filled, st_CG_CHARSET *changed);

/**
 * @brief Výplň oblasti ve 4-sousedství.
 *
 * Mění body plátna se stejnou hodnotou jako startovní bod, které s ním souvisí přes sousedy
 * vlevo, vpravo, nahoře a dole; přes prázdná místa a okraj plochy nepřechází.
 *
 * @param d       Sada; nesmí být NULL.
 * @param cv      Plátno; nesmí být NULL.
 * @param x       Sloupec startovního bodu.
 * @param y       Řádek startovního bodu.
 * @param on      Cílová hodnota.
 * @param changed Změněné znaky; smí být NULL.
 * @return Počet změněných bodů; 0 = start mimo plochu, v prázdném místě nebo už s cílovou hodnotou.
 */
unsigned cg_edit_fill(st_CG_DATA *d, const st_CG_CANVAS *cv, int x, int y, bool on, st_CG_CHARSET *changed);

/** @brief Geometrická úprava celé plochy plátna (cg_edit_transform()). */
typedef enum en_CG_XFORM {
    CG_XFORM_FLIP_H = 0, /**< zrcadlo vodorovně: (x, y) <- (W - 1 - x, y) */
    CG_XFORM_FLIP_V,     /**< zrcadlo svisle: (x, y) <- (x, H - 1 - y) */
    CG_XFORM_ROTATE_CW,  /**< otočení o 90 stupňů ve směru hodin: (x, y) <- (y, W - 1 - x); jen čtvercové plátno */
    CG_XFORM_SHIFT_LEFT, /**< posun o bod doleva; bod, který vypadne, vstoupí zprava */
    CG_XFORM_SHIFT_RIGHT, /**< posun o bod doprava s rotací */
    CG_XFORM_SHIFT_UP,   /**< posun o bod nahoru s rotací */
    CG_XFORM_SHIFT_DOWN  /**< posun o bod dolů s rotací */
} en_CG_XFORM;

/**
 * @brief Geometrická úprava celé plochy plátna `W = w * 8` x `H = h * 8` bodů.
 *
 * Celá plocha se nejdřív přečte do pomocného bufferu 64 x 64 bodů, pak se zapíše. Zdroj
 * v prázdném místě dává 0 (pozadí), cíl v prázdném místě se zahodí.
 *
 * @param d       Sada; nesmí být NULL.
 * @param cv      Plátno; nesmí být NULL.
 * @param op      Úprava.
 * @param changed Změněné znaky; smí být NULL.
 * @return false (nic se nezmění) = neplatné plátno, neplatná úprava nebo @ref CG_XFORM_ROTATE_CW při `w != h`.
 */
bool cg_edit_transform(st_CG_DATA *d, const st_CG_CANVAS *cv, en_CG_XFORM op, st_CG_CHARSET *changed);

/**
 * @brief Vymaže znaky (všech 8 bajtů 0).
 * @param d       Sada; nesmí být NULL.
 * @param chars   Indexy znaků (indexy mimo sadu se přeskočí); smí být NULL při `n == 0`.
 * @param n       Počet indexů.
 * @param changed Znaky, které nebyly prázdné; smí být NULL.
 */
void cg_edit_clear(st_CG_DATA *d, const uint16_t *chars, unsigned n, st_CG_CHARSET *changed);

/**
 * @brief Inverze znaků (všech 8 bajtů `^= 0FFh`).
 * @param d       Sada; nesmí být NULL.
 * @param chars   Indexy znaků (indexy mimo sadu se přeskočí); smí být NULL při `n == 0`.
 * @param n       Počet indexů.
 * @param changed Invertované znaky (inverze mění vždy); smí být NULL.
 */
void cg_edit_invert(st_CG_DATA *d, const uint16_t *chars, unsigned n, st_CG_CHARSET *changed);

/**
 * @brief Prohodí 8 bajtů dvou znaků.
 * @param d       Sada; nesmí být NULL.
 * @param a       Index prvního znaku.
 * @param b       Index druhého znaku.
 * @param changed Znaky, jejichž bajty se změnily (shodné znaky se nepřidají); smí být NULL.
 * @return false (nic se nezmění) = `a == b` nebo index mimo sadu.
 */
bool cg_edit_swap(st_CG_DATA *d, unsigned a, unsigned b, st_CG_CHARSET *changed);

/**
 * @brief Zkopíruje znaky z předlohy (např. CG-ROM) do sady.
 *
 * Protějšek znaku c leží v @p ref na offsetu `ref_of[c]` (při `ref_of == NULL` na `c * 8`);
 * znak, jehož protějšek přesahuje @p ref_size, nebo index mimo sadu se přeskočí. Když se pořadí
 * bitů předlohy a sady liší, bajty se bitově obrátí (cg_glyph_reverse()).
 *
 * @param d         Sada; nesmí být NULL.
 * @param chars     Indexy znaků; smí být NULL při `n == 0`.
 * @param n         Počet indexů.
 * @param ref       Předloha; nesmí být NULL.
 * @param ref_size  Velikost předlohy v bajtech.
 * @param ref_order Pořadí bitů předlohy.
 * @param ref_of    Offsety protějšků (indexované indexem znaku, aspoň `d->chars` položek); smí být NULL.
 * @param changed   Změněné znaky; smí být NULL.
 * @return Počet znaků, jejichž bajty se změnily (shodný znak se nepočítá).
 */
unsigned cg_edit_copy_from(st_CG_DATA *d, const uint16_t *chars, unsigned n, const uint8_t *ref, size_t ref_size, en_CG_BITORDER ref_order,
                           const uint16_t *ref_of, st_CG_CHARSET *changed);

/**
 * @brief Schránka okna: obdélník pozic archu se znaky.
 *
 * Invarianty při `valid`: `w >= 1`, `h >= 1`, `w * h <= CG_EDIT_CLIP_MAX`; pozice (x, y) je
 * položka `y * w + x`; `has` 1 = pozice nese znak, jehož bajty (levý bod v bitu 0) jsou v `data`.
 */
typedef struct st_CG_CLIP {
    bool valid;                                     /**< schránka nese obsah */
    unsigned w;                                     /**< šířka tvaru v pozicích archu */
    unsigned h;                                     /**< výška tvaru v pozicích archu */
    uint8_t has[CG_EDIT_CLIP_MAX];                  /**< pozice nese znak (1), nebo je prázdné místo (0) */
    uint8_t data[CG_EDIT_CLIP_MAX][CG_CHAR_BYTES];  /**< bajty znaků, levý bod v bitu 0 */
} st_CG_CLIP;

/**
 * @brief Zkopíruje obdélník pozic archu do schránky.
 *
 * Znaky ze sady s levým bodem v bitu 7 se uloží bitově obrácené (schránka nese obraz). Pozice
 * bez znaku (prázdné místo archu, index mimo sadu) má `has` 0.
 *
 * @param[out] clip Schránka; nesmí být NULL. Při false se nemění.
 * @param f    Sada, ze které se kopíruje; nesmí být NULL.
 * @param s    Rozvržení archu; nesmí být NULL.
 * @param col0 Levý sloupec.
 * @param row0 Horní řádek.
 * @param w    Šířka v pozicích.
 * @param h    Výška v pozicích.
 * @return false = neplatné rozvržení, prázdný obdélník, obdélník přes okraj archu nebo víc než @ref CG_EDIT_CLIP_MAX pozic.
 */
bool cg_clip_copy(st_CG_CLIP *clip, const st_CG_FONT *f, const st_CG_SHEET *s, unsigned col0, unsigned row0, unsigned w, unsigned h);

/**
 * @brief Vloží tvar schránky od pozice (col0, row0).
 *
 * Kopíruje jen pozice, kde schránka nese znak a cílová pozice archu nese znak sady; do sady
 * s levým bodem v bitu 7 se bajty bitově obrátí.
 *
 * @param clip    Schránka; nesmí být NULL.
 * @param d       Cílová sada; nesmí být NULL.
 * @param s       Rozvržení archu cílové sady; nesmí být NULL.
 * @param col0    Levý sloupec vložení.
 * @param row0    Horní řádek vložení.
 * @param changed Změněné znaky; smí být NULL.
 * @return false (nic se nezmění) = schránka prázdná, neplatné rozvržení nebo tvar přesahuje arch.
 */
bool cg_clip_paste(const st_CG_CLIP *clip, st_CG_DATA *d, const st_CG_SHEET *s, unsigned col0, unsigned row0, st_CG_CHARSET *changed);

#ifdef __cplusplus
}
#endif

#endif /* CG_EDIT_H */
