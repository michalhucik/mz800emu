/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_query.h
 * @brief Převody pro nástroje MCP znakového generátoru: jména voleb (text <-> hodnota), znak jako hex
 *        a jako body, (sada, kód) -> index znaku zdroje, řádky archu a obrazovky jako text.
 *
 * Čisté jádro bez závislosti na emulátoru (jen `<stdbool.h>`, `<stddef.h>`, `<stdint.h>`,
 * cg_glyph.h a cg_screen.h): nečte globály jádra, nealokuje a nemá podmínky na `MZARCH`. Převodní
 * tabulky textů voleb jsou jen tady; čtení parametrů (dispatch) i plnění odpovědí (vrstva okna)
 * je používají, takže text a hodnota se nemohou rozejít.
 *
 * **Pořadí bitů.** Body znaku jako text (`dots`) jsou vždy zleva doprava, první znak řetězce =
 * levý bod, nezávisle na tom, jak jsou bajty uložené. Bajty jako hex nesou pořadí bitů výslovně
 * (parametr @ref en_CG_BITORDER): `bit0_left` = levý bod v bitu 0 (formát CG-ROM, CG-RAM
 * a PCG-700 v emulátoru), `bit7_left` = levý bod v bitu 7.
 *
 * @par Vlákna
 * Funkce nemají stav ani synchronizaci; tabulky jsou konstantní. Smí je volat kterékoli vlákno.
 */

#ifndef CG_QUERY_H
#define CG_QUERY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cg_glyph.h"
#include "cg_screen.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tabulky jmen voleb; hodnota volby = pořadí jména v tabulce.
 *
 * Pořadí jmen je pořadí hodnot těla okna a hodnot ukládaných do INI; nesmí se měnit.
 */
typedef enum en_CG_QUERY_TABLE {
    CG_QT_SOURCE = 0,    /**< zdroj znaků: "cgram", "cgrom", "pcg700_ram", "pcg700_effective", "region" (pořadí en_CG_SOURCE okna) */
    CG_QT_BITORDER,      /**< pořadí bitů: "bit0_left", "bit7_left" (en_CG_BITORDER) */
    CG_QT_SETS_PLACE,    /**< umístění sad: "stacked", "side" (en_CG_SETS_PLACE) */
    CG_QT_VIEW,          /**< pohled okna: "sheet", "canvas", "screen" (0, 1, 2) */
    CG_QT_ZOOM,          /**< zvětšení archu a mapy: "fit", "1" až "8", "fit_width" (hodnoty 0, 1 až 8, 9) */
    CG_QT_CANVAS_ZOOM,   /**< zvětšení plátna: "fit", "4", "8", "12", "16", "24", "32", "48" (hodnoty 0 až 7) */
    CG_QT_TOOL,          /**< nástroj plátna: "pencil", "eraser", "line", "rect", "fill" (en_CG_CNV_TOOL okna) */
    CG_QT_SCOPE,         /**< rozsah Restore from CG-ROM: "character", "selection", "set", "everything" (0 až 3) */
    CG_QT_DIR,           /**< směr posunu bodů: "left", "right", "up", "down" (0 až 3) */
    CG_QT_MACHINE,       /**< stroj: "mz800", "mz700", "mz1500" (en_CG_MACHINE okna) */
    CG_QT_ASCII,         /**< tabulka ASCII: "eu", "jp" (0, 1) */
    CG_QT_EDIT_BLOCKED,  /**< proč nejde editovat: "", "no_data", "read_only", "frozen" (0 = jde, dál důvody okna 1 až 3) */
    CG_QT_FILTER,        /**< výběr znaků čtení: "all", "nonblank", "used", "differs" (0 až 3) */
    CG_QT_ACTION,        /**< akce okna: "flip_h" až "save_characters" (pořadí en_MCP_CG_WIN_ACT v mcp_cg.h) */
    CG_QT_EXPORT_WHAT,   /**< rozsah exportu PNG: "sheet", "selection" (0, 1) */
    CG_QT_FILE_FORMAT,   /**< formát Save characters: "binary", "png" (en_MCP_CG_FILE_FORMAT v mcp_cg.h) */
    CG_QT_READ_AS,       /**< Load characters, Read as: "raw" (celý soubor), "mzf_body" (tělo MZF) (0, 1) */
    CG_QT_TAKE,          /**< Load characters, Take: "file_order" (v pořadí souboru), "by_code" (podle display kódu) (0, 1) */
    CG_QT_COUNT         /**< počet tabulek (není tabulka) */
} en_CG_QUERY_TABLE;

/**
 * @brief Tabulka jmen voleb.
 * @param t Tabulka.
 * @return Pole jmen ukončené NULL (statické); NULL pro @p t mimo výčet.
 */
const char *const *cg_query_table(en_CG_QUERY_TABLE t);

/**
 * @brief Počet jmen v tabulce.
 * @param t Tabulka.
 * @return Počet (bez ukončovacího NULL); 0 pro @p t mimo výčet.
 */
unsigned cg_query_count(en_CG_QUERY_TABLE t);

/**
 * @brief Text -> hodnota volby.
 * @param t        Tabulka.
 * @param s        Text (porovnává se přesně, včetně velikosti písmen); NULL = neznámý.
 * @param[out] out Hodnota (pořadí v tabulce); při neúspěchu beze změny. Nesmí být NULL.
 * @return false = neznámý text nebo tabulka.
 */
bool cg_query_from_str(en_CG_QUERY_TABLE t, const char *s, int *out);

/**
 * @brief Hodnota volby -> text.
 * @param t Tabulka.
 * @param v Hodnota.
 * @return Text (statický); NULL pro hodnotu nebo tabulku mimo rozsah.
 */
const char *cg_query_to_str(en_CG_QUERY_TABLE t, int v);

/** @brief Jméno zdroje -> en_CG_SOURCE okna (jen pět jmen zdrojů; "auto" řeší volající). @copydetails cg_query_from_str */
bool cg_query_source_from_str(const char *s, int *out);
/** @brief en_CG_SOURCE okna -> jméno zdroje; NULL mimo rozsah. */
const char *cg_query_source_to_str(int source);
/** @brief Jméno pořadí bitů -> en_CG_BITORDER; false = neznámý text (out beze změny). */
bool cg_query_bitorder_from_str(const char *s, en_CG_BITORDER *out);
/** @brief en_CG_BITORDER -> "bit0_left" / "bit7_left"; NULL mimo rozsah. */
const char *cg_query_bitorder_to_str(en_CG_BITORDER o);

/**
 * @brief Osm bajtů znaku jako 16 hex číslic (velká písmena) v pořadí bitů @p want.
 * @param ch     Bajty znaku v pořadí bitů @p stored; nesmí být NULL.
 * @param stored Pořadí bitů uložených bajtů.
 * @param want   Pořadí bitů výstupu (při jiném než @p stored se bity každého bajtu obrátí).
 * @param[out] out 16 číslic a nula; nesmí být NULL.
 */
void cg_query_char_hex(const uint8_t ch[CG_CHAR_BYTES], en_CG_BITORDER stored, en_CG_BITORDER want, char out[17]);

/**
 * @brief Body znaku jako 8 řádků po 8 znacích '0' / '1', první znak řádku = levý bod.
 * @param ch     Bajty znaku; nesmí být NULL.
 * @param stored Pořadí bitů bajtů.
 * @param[out] out 8 řetězců po 8 znacích s nulou; nesmí být NULL.
 */
void cg_query_char_dots(const uint8_t ch[CG_CHAR_BYTES], en_CG_BITORDER stored, char out[8][9]);

/**
 * @brief 16 hex číslic (velká i malá písmena) -> 8 bajtů znaku.
 * @param hex   Text; nesmí být NULL.
 * @param given Pořadí bitů, ve kterém je text zapsaný.
 * @param store Pořadí bitů výstupu.
 * @param[out] out Bajty; při neúspěchu beze změny. Nesmí být NULL.
 * @return false = text nemá právě 16 hex číslic.
 */
bool cg_query_char_from_hex(const char *hex, en_CG_BITORDER given, en_CG_BITORDER store, uint8_t out[CG_CHAR_BYTES]);

/**
 * @brief 8 řádků bodů ('0' / '1', levý bod první) -> 8 bajtů znaku.
 * @param rows  8 řetězců; nesmí být NULL, položky také ne.
 * @param store Pořadí bitů výstupu.
 * @param[out] out Bajty; při neúspěchu beze změny. Nesmí být NULL.
 * @return false = některý řádek nemá právě 8 znaků '0' / '1'.
 */
bool cg_query_char_from_dots(const char *const rows[8], en_CG_BITORDER store, uint8_t out[CG_CHAR_BYTES]);

/**
 * @brief Znak zdroje určený sadou a kódem -> index znaku zdroje.
 *
 * Zdroj se dvěma sadami: znak (sada, kód) je glyf `(sada - 1) * 256 + kód` a index dává
 * cg_screen_glyph_to_index() (jediné místo převodu). Zdroj s jednou sadou (surový region): sada
 * musí být 1 a kód je pořadí znaku `first_code` až `first_code + per_set - 1` (až 511).
 *
 * @param set        Sada 1 nebo 2.
 * @param code       Kód znaku.
 * @param sets       Počet sad zdroje (1 nebo 2).
 * @param per_set    Znaků v sadě.
 * @param first_code Kód prvního znaku sady.
 * @return Index; -1 = zdroj znak nemá (sada mimo zdroj, kód pod `first_code` nebo za koncem sady).
 */
int cg_query_char_index(unsigned set, unsigned code, unsigned sets, unsigned per_set, unsigned first_code);

/**
 * @brief Řádek archu jako text kódů pozic, oddělených mezerou.
 *
 * Dvě sady: pozice `"<sada>:<kód hex 2 číslice>"` (např. `"1:41"`), prázdné místo `"----"`. Jedna
 * sada: `"<kód hex 3 číslice>"` (např. `"041"`), prázdné místo `"---"`. Kód = `first_code` +
 * pořadí znaku v sadě.
 *
 * @param pos_char   Index znaku každé pozice archu po řádcích (`cols` na řádek), -1 = prázdné místo; nesmí být NULL.
 * @param cols       Sloupců archu.
 * @param row        Řádek.
 * @param sets       Sad zdroje (1 nebo 2).
 * @param per_set    Znaků v sadě (aspoň 1).
 * @param first_code Kód prvního znaku sady.
 * @param[out] buf   Výstup; smí být NULL při @p size 0. Text se při malém bufferu ořízne a ukončí nulou.
 * @param size       Velikost @p buf.
 * @return Délka celého textu bez nuly (jako snprintf()).
 */
size_t cg_query_code_row(const int16_t *pos_char, unsigned cols, unsigned row, unsigned sets, unsigned per_set, unsigned first_code, char *buf,
                         size_t size);

/** @brief Druh řádku obrazovky pro cg_query_screen_row(). */
typedef enum en_CG_QUERY_GRID {
    CG_QUERY_GRID_CODE = 0, /**< kódy znaků buněk, 2 hex číslice, oddělené mezerou */
    CG_QUERY_GRID_ATTR,     /**< atributy buněk, 2 hex číslice, oddělené mezerou */
    CG_QUERY_GRID_ASCII     /**< jeden znak na buňku: ASCII display kódu 20h až 7Eh, jinak '.' (sada buňky se nebere v úvahu) */
} en_CG_QUERY_GRID;

/**
 * @brief Úsek řádku textu obrazovky jako text.
 * @param s     Zdroj mapy (čtou se `chr`, `attr`, `row_off`); nesmí být NULL.
 * @param ascii ASCII každého display kódu, -1 = bez ekvivalentu; jen pro @ref CG_QUERY_GRID_ASCII (jinak smí být NULL).
 * @param kind  Druh řádku.
 * @param row   Řádek 0 až 24.
 * @param col   První sloupec.
 * @param cols  Počet sloupců (`col + cols <= 40`).
 * @param[out] buf Výstup; smí být NULL při @p size 0. Při malém bufferu se text ořízne a ukončí nulou.
 * @param size  Velikost @p buf.
 * @return Délka celého textu bez nuly; 0 pro úsek mimo 40 x 25.
 */
size_t cg_query_screen_row(const st_CG_SCREEN_SRC *s, const int16_t ascii[256], en_CG_QUERY_GRID kind, unsigned row, unsigned col, unsigned cols,
                           char *buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* CG_QUERY_H */
