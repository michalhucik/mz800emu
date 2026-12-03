/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_file.h
 * @brief Soubory sady znaků pro okno Character Generator: binární data, tělo MZF, arch PNG, text ASM a hex.
 *
 * Čisté jádro bez závislosti na emulátoru (jako cg_glyph.h a cg_edit.h): nečte globály jádra,
 * nealokuje (buffery dává volající), nečte ani nepíše soubory (dostává a vrací bajty), nemá
 * podmínky na `MZARCH` a nepoužívá lokalizaci - chyby vrací jako kódy @ref en_CG_FILE_ERR
 * a texty skládá UI.
 *
 * Binární data nemají hlavičku: znak má 8 bajtů shora dolů, znaky jdou za sebou. Soubor o sobě
 * neřekne pořadí bitů, proto ho volí volající (@ref en_CG_BITORDER); liší-li se pořadí bitů dat
 * a cílové sady, každý bajt se bitově obrátí (cg_glyph_reverse()).
 *
 * Hlavička MZF má 128 bajtů; modul z ní čte jen typ (bajt 0) a slova délky těla (12h),
 * adresy načtení (14h) a startovní adresy (16h), little-endian. Typ souboru ani jméno se
 * nekontrolují; tělo jsou bajty `data[128 .. 128 + fsize)`, data za tělem se nečtou.
 *
 * Arch PNG má pevný tvar, aby šel uložený obrázek vždy načíst zpět: 256 bodů na šířku
 * (32 znaků v řádku), jeden bod obrázku na bod znaku, bez mřížky; bod znaku bílý, pozadí černé.
 * Kódování a dekódování PNG dělá volající (modul pracuje s body RGBA).
 *
 * @par Vlákna
 * Funkce nemají stav ani synchronizaci; jsou reentrantní a smí je volat kterékoli vlákno nad
 * daty, která mu patří.
 */

#ifndef CG_FILE_H
#define CG_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "emulator/debugger/cg/cg_edit.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Délka hlavičky souboru MZF v bajtech. */
#define CG_FILE_MZF_HEADER 128u

/** @brief Výsledek kontroly nebo načtení souboru sady znaků. */
typedef enum en_CG_FILE_ERR {
    CG_FILE_OK = 0,         /**< bez chyby */
    CG_FILE_ERR_EMPTY,      /**< žádná data, nebo počet znaků 0 */
    CG_FILE_ERR_OFFSET,     /**< od offsetu není v datech ani jeden celý znak */
    CG_FILE_ERR_COUNT,      /**< offset + počet * 8 přesahuje data */
    CG_FILE_ERR_RANGE,      /**< cílový rozsah leží mimo sadu */
    CG_FILE_ERR_MAP,        /**< načtení podle kódu: data od offsetu nenesou celý generátor, nebo cíl nejde mapovat */
    CG_FILE_ERR_MZF_HEADER, /**< data kratší než hlavička MZF */
    CG_FILE_ERR_MZF_SIZE,   /**< délka těla v hlavičce je 0 nebo přesahuje data */
    CG_FILE_ERR_MZF_ADDR,   /**< adresa neleží v těle MZF */
    CG_FILE_ERR_PNG_SIZE,   /**< rozměr obrázku nebo délka řádku nevyhovuje archu */
    CG_FILE_ERR_PNG_ALPHA,  /**< bod s alfou jinou než 0 a 255 */
    CG_FILE_ERR_PNG_COLOR   /**< neprůhledný bod jiné barvy než černá a bílá */
} en_CG_FILE_ERR;

/** @brief Jak se znaky dat přiřadí znakům cíle. Hodnoty se mohou ukládat - neměnit. */
typedef enum en_CG_FILE_MAP {
    CG_FILE_MAP_LINEAR = 0, /**< znak i dat -> cílový znak `to + i` */
    CG_FILE_MAP_BY_CODE     /**< data = celý generátor (sady po 256 znacích); cílový znak sady s
                                 s pořadím i v sadě bere znak dat `s * 256 + first_code + i` */
} en_CG_FILE_MAP;

/**
 * @brief Tvar cíle nebo zdroje: počet sad, znaků v sadě a kód prvního znaku sady.
 *
 * Invariant (kontrolují funkce): `sets` 1 nebo 2, `1 <= sets * per_set <= CG_CHARS_MAX`.
 * Znak s pořadím i v sadě s má index `s * per_set + i` a display kód `first_code + i`.
 */
typedef struct st_CG_FILE_LAYOUT {
    unsigned sets;       /**< počet sad (1 nebo 2) */
    unsigned per_set;    /**< znaků v jedné sadě */
    unsigned first_code; /**< display kód prvního znaku sady (0, u RAM karty PCG-700 80h) */
} st_CG_FILE_LAYOUT;

/** @brief Volby načtení binárních dat. */
typedef struct st_CG_FILE_BIN {
    size_t offset;        /**< offset prvního znaku v datech */
    unsigned count;       /**< LINEAR: počet znaků (>= 1); BY_CODE se nepoužije */
    unsigned to;          /**< LINEAR: index prvního cílového znaku; BY_CODE se nepoužije */
    en_CG_FILE_MAP map;   /**< přiřazení znaků */
    en_CG_BITORDER order; /**< pořadí bitů v datech */
} st_CG_FILE_BIN;

/**
 * @brief Počet celých znaků v datech od offsetu.
 * @param len    Délka dat.
 * @param offset Offset prvního znaku.
 * @return `(len - offset) / 8`; 0 při `offset >= len`. Výsledek je oříznutý na UINT_MAX.
 */
unsigned cg_file_bin_avail(size_t len, size_t offset);

/**
 * @brief Zkontroluje volby načtení binárních dat bez zápisu.
 *
 * Pořadí kontrol: `len == 0` nebo (LINEAR a `count == 0`) = @ref CG_FILE_ERR_EMPTY; žádný celý
 * znak od offsetu = @ref CG_FILE_ERR_OFFSET; neplatné rozvržení cíle = @ref CG_FILE_ERR_RANGE;
 * LINEAR: `count` nad celé znaky od offsetu = @ref CG_FILE_ERR_COUNT, `to >= chars` nebo
 * `count > chars - to` = @ref CG_FILE_ERR_RANGE (chars = `sets * per_set`); BY_CODE: méně než
 * `sets * 256` znaků od offsetu nebo `first_code + per_set > 256` = @ref CG_FILE_ERR_MAP. Bajty
 * za posledním celým znakem se ignorují.
 *
 * @param len Délka dat.
 * @param o   Volby; nesmí být NULL.
 * @param t   Tvar cíle; nesmí být NULL.
 * @param[out] n Počet znaků, které by se načetly (`count` u LINEAR, `sets * per_set` u BY_CODE);
 *               smí být NULL; při chybě 0.
 * @return @ref CG_FILE_OK nebo kód chyby.
 */
en_CG_FILE_ERR cg_file_bin_check(size_t len, const st_CG_FILE_BIN *o, const st_CG_FILE_LAYOUT *t, unsigned *n);

/**
 * @brief Načte binární data do sady znaků.
 *
 * Nejdřív cg_file_bin_check(); při chybě se @p d ani @p changed nemění. Pak se znaky kopírují po
 * jednom; liší-li se `o->order` od `d->order`, každý bajt se bitově obrátí.
 *
 * @param data    Data; nesmí být NULL, když `len > 0`.
 * @param len     Délka dat.
 * @param o       Volby; nesmí být NULL.
 * @param t       Tvar cíle; `d->chars` musí být `t->sets * t->per_set` (jinak @ref CG_FILE_ERR_RANGE).
 * @param d       Cílová sada; nesmí být NULL.
 * @param changed Do množiny se přidají jen znaky, jejichž bajty se změnily; smí být NULL.
 * @param[out] n  Počet načtených znaků (jako u cg_file_bin_check()); smí být NULL.
 * @return @ref CG_FILE_OK nebo kód chyby.
 */
en_CG_FILE_ERR cg_file_bin_load(const uint8_t *data, size_t len, const st_CG_FILE_BIN *o, const st_CG_FILE_LAYOUT *t, st_CG_DATA *d,
                                st_CG_CHARSET *changed, unsigned *n);

/**
 * @brief Uloží souvislý rozsah znaků jako binární data.
 * @param f        Sada; nesmí být NULL.
 * @param from     Index prvního znaku.
 * @param count    Počet znaků.
 * @param order    Pořadí bitů výstupu; jiné než `f->order` = bajty obrácené.
 * @param out      Výstup (`count * 8` bajtů); nesmí být NULL.
 * @param out_size Velikost výstupu.
 * @return false = `count` 0, rozsah mimo sadu nebo `out_size < count * 8` (výstup se nemění).
 */
bool cg_file_bin_save(const st_CG_FONT *f, unsigned from, unsigned count, en_CG_BITORDER order, uint8_t *out, size_t out_size);

/** @brief Pole hlavičky MZF potřebná pro hledání znaků v těle. */
typedef struct st_CG_FILE_MZF {
    uint8_t ftype;  /**< typ souboru (bajt 0) */
    uint16_t fsize; /**< délka těla (slovo na 12h) */
    uint16_t fstrt; /**< adresa načtení (slovo na 14h) */
    uint16_t fexec; /**< startovní adresa (slovo na 16h) */
} st_CG_FILE_MZF;

/**
 * @brief Přečte hlavičku MZF z prvních 128 bajtů dat.
 * @param data Data souboru; smí být NULL jen při `len == 0`.
 * @param len  Délka dat.
 * @param[out] out Pole hlavičky; nesmí být NULL; při chybě se nemění.
 * @return @ref CG_FILE_ERR_MZF_HEADER při `len < 128`; @ref CG_FILE_ERR_MZF_SIZE při `fsize == 0`
 *         nebo `128 + fsize > len`; jinak @ref CG_FILE_OK.
 */
en_CG_FILE_ERR cg_file_mzf_parse(const uint8_t *data, size_t len, st_CG_FILE_MZF *out);

/**
 * @brief Převede adresu v paměti Z80 na offset v těle MZF (`addr - fstrt`).
 * @param m    Hlavička; nesmí být NULL.
 * @param addr Adresa.
 * @param[out] body_offset Offset; nesmí být NULL; při false se nemění.
 * @return false = adresa leží mimo tělo (`addr < fstrt` nebo `addr >= fstrt + fsize`).
 */
bool cg_file_mzf_addr_offset(const st_CG_FILE_MZF *m, uint32_t addr, size_t *body_offset);

/** @brief Znaků v jednom řádku archu PNG. */
#define CG_FILE_SHEET_COLS 32u
/** @brief Šířka archu PNG v bodech. */
#define CG_FILE_PNG_W (CG_FILE_SHEET_COLS * 8u)
/** @brief Největší výška archu PNG v bodech (512 znaků). */
#define CG_FILE_PNG_H_MAX (CG_CHARS_MAX / CG_FILE_SHEET_COLS * 8u)

/**
 * @brief Rozměr archu PNG pro daný počet znaků: 256 x ceil(chars / 32) * 8.
 * @param chars Počet znaků.
 * @param[out] w Šířka; nesmí být NULL.
 * @param[out] h Výška; nesmí být NULL.
 * @return false = `chars` 0 nebo nad @ref CG_CHARS_MAX (výstupy se nemění).
 */
bool cg_file_png_size(unsigned chars, unsigned *w, unsigned *h);

/**
 * @brief Složí arch PNG sady do bodů RGBA (R, G, B, A; řádek 256 * 4 bajtů).
 *
 * Znak s indexem c leží na sloupci `c mod 32` a řádku `c div 32`. Bod znaku je bílý, pozadí
 * a místa za posledním znakem černá, alfa všude 255.
 *
 * @param f    Sada; nesmí být NULL.
 * @param rgba Výstup; nesmí být NULL.
 * @param size Velikost výstupu; musí stačit na rozměr z cg_file_png_size().
 * @return false = neplatná sada nebo malý buffer (výstup se nemění).
 */
bool cg_file_png_compose(const st_CG_FONT *f, uint8_t *rgba, size_t size);

/**
 * @brief Vyhovuje rozměr obrázku načtení archu.
 * @param w Šířka.
 * @param h Výška.
 * @return true = `w == 256` a `h` 8 až @ref CG_FILE_PNG_H_MAX v násobcích 8.
 */
bool cg_file_png_size_ok(unsigned w, unsigned h);

/** @brief První vadný bod obrázku při načtení archu PNG. */
typedef struct st_CG_FILE_PNG_INFO {
    unsigned x;      /**< sloupec bodu */
    unsigned y;      /**< řádek bodu */
    uint8_t r, g, b; /**< barva bodu */
    uint8_t a;       /**< alfa bodu */
} st_CG_FILE_PNG_INFO;

/**
 * @brief Načte arch PNG (`h / 8 * 32` znaků) do cílových znaků `to`, `to + 1`, ...
 *
 * Bod s alfou 0 = pozadí; alfa 255 a barva 000000 = pozadí, FFFFFF = bod znaku; jiná alfa =
 * @ref CG_FILE_ERR_PNG_ALPHA; jiná neprůhledná barva = @ref CG_FILE_ERR_PNG_COLOR. Dva průchody:
 * nejdřív ověření celého obrázku, pak zápis v pořadí bitů `d->order`; při chybě se @p d ani
 * @p changed nemění.
 *
 * @param rgba    Body R, G, B, A; nesmí být NULL.
 * @param w       Šířka obrázku.
 * @param h       Výška obrázku.
 * @param stride  Délka řádku v bajtech; menší než `4 * w` = @ref CG_FILE_ERR_PNG_SIZE.
 * @param to      Index prvního cílového znaku; `to + n > d->chars` = @ref CG_FILE_ERR_RANGE.
 * @param d       Cílová sada; nesmí být NULL.
 * @param changed Do množiny se přidají jen znaky, jejichž bajty se změnily; smí být NULL.
 * @param[out] n  Počet načtených znaků; smí být NULL; při chybě 0.
 * @param[out] info První vadný bod při průchodu po řádcích (jen u chyb barvy a alfy); smí být NULL.
 * @return @ref CG_FILE_OK nebo kód chyby.
 */
en_CG_FILE_ERR cg_file_png_load(const uint8_t *rgba, unsigned w, unsigned h, size_t stride, unsigned to, st_CG_DATA *d, st_CG_CHARSET *changed,
                                unsigned *n, st_CG_FILE_PNG_INFO *info);

/** @brief Formát textového exportu znaků. */
typedef enum en_CG_TEXT_FORMAT {
    CG_TEXT_ASM = 0, /**< zdroj ASM: hlavička v komentáři, návěští, řádek `DB` na znak */
    CG_TEXT_HEX      /**< hex: řádek na znak, popis znaku a 8 bajtů po dvou hex číslicích */
} en_CG_TEXT_FORMAT;

/** @brief Volby textového exportu. */
typedef struct st_CG_TEXT_OPTS {
    en_CG_TEXT_FORMAT fmt;    /**< formát */
    en_CG_BITORDER order;     /**< pořadí bitů výstupu */
    st_CG_FILE_LAYOUT layout; /**< tvar zdroje pro popis znaku */
    const char *label;        /**< návěští ASM; upraví se cg_file_asm_label(); NULL = "cg_chars" */
} st_CG_TEXT_OPTS;

/**
 * @brief Platné návěští ASM ze jména.
 *
 * Znaky mimo A-Z, a-z, 0-9 a '_' se nahradí '_' (vícebajtový znak UTF-8 jedním '_'); prázdné
 * jméno nebo jméno nezačínající písmenem dostane předponu "cg_"; výsledek má nejvýš 31 znaků.
 * Funkce je idempotentní (platné návěští nezmění).
 *
 * @param name Jméno (UTF-8); NULL = prázdné.
 * @param out  Výstup; nesmí být NULL.
 * @param size Velikost výstupu (> 0; při menší než 32 se výsledek dál zkrátí).
 */
void cg_file_asm_label(const char *name, char *out, size_t size);

/**
 * @brief Složí text exportu n znaků ze seznamu indexů.
 *
 * ASM: dva řádky hlavičky v komentáři (počet znaků, pořadí bitů), řádek návěští s dvojtečkou,
 * pak na znak řádek `        DB b0,...,b7  ; popis`; bajt od 0A0h má úvodní nulu (`0FFh`).
 * Hex: na znak řádek `popis: b0 b1 ... b7`. Popis znaku: u dvou sad `S:CC` (sada 1 nebo 2,
 * display kód dvěma hex číslicemi), u jedné sady tři hex číslice indexu. Každý řádek končí LF.
 * Znak s indexem mimo sadu se přeskočí a nepočítá.
 *
 * @param f     Sada; nesmí být NULL.
 * @param chars Indexy znaků; smí být NULL při `n == 0`.
 * @param n     Počet indexů.
 * @param o     Volby; nesmí být NULL.
 * @param buf   Výstup; smí být NULL při `size == 0`.
 * @param size  Velikost výstupu; při menším bufferu se text zkrátí a ukončí nulou (`size > 0`).
 * @return Délka celého textu bez koncové nuly nezávisle na @p size (jako snprintf).
 */
size_t cg_file_export_text(const st_CG_FONT *f, const uint16_t *chars, unsigned n, const st_CG_TEXT_OPTS *o, char *buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* CG_FILE_H */
