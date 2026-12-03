/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_glyph.h
 * @brief Znaky znakového generátoru (CG-ROM, CG-RAM, PCG-700) pro okno Character Generator: body, obraz znaku a archu, rozvržení, příznaky, rozdíl, export.
 *
 * Čisté jádro bez závislosti na emulátoru: jen `<stdint.h>`, `<stdbool.h>`, `<stddef.h>`
 * (a `<string.h>` v implementaci). Nečte globály jádra (data znaků dostává od volajícího),
 * nealokuje (buffery dává volající), nemá podmínky na `MZARCH` a nepoužívá lokalizaci, takže se
 * překládá do všech binárek i do jádra testů a dá se testovat jako STANDALONE.
 *
 * Sada znaků (@ref st_CG_FONT) je souvislé pole po 8 bajtech na znak: bajt řádku y znaku c leží
 * na offsetu `c * 8 + y` (bajt 0 = horní řádek). Znakový generátor stroje má dvě sady po
 * 256 znacích, sada s začíná na offsetu `s * 800h`; modul s nimi pracuje jako s jednou sadou
 * 512 znaků a rozdělení na sady řeší jen rozvržení archu (@ref st_CG_SHEET).
 *
 * Pořadí bitů: v paměti emulátoru (CG-ROM, CG-RAM, RAM karty PCG-700) má levý bod znaku
 * bit 0 (@ref CG_BIT0_LEFT; opsáno z vykreslovače `mz800_framebuffer.c`, kde se maska řádku
 * posouvá doprava a první bod je bit 0). Fonty programů v RAM mohou mít levý bod v bitu 7
 * (@ref CG_BIT7_LEFT).
 *
 * Formát barev: pole bajtů R, G, B, A v paměti (vhodné pro `glTexImage2D(GL_RGBA,
 * GL_UNSIGNED_BYTE)` i pro `png_encode_rgba()` beze změny).
 *
 * @par Vlákna
 * Funkce nemají stav ani synchronizaci; jsou reentrantní a smí je volat kterékoli vlákno nad
 * daty, která mu patří.
 */

#ifndef CG_GLYPH_H
#define CG_GLYPH_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Počet bajtů (řádků) jednoho znaku; znak má 8 x 8 bodů. */
#define CG_CHAR_BYTES 8u

/** @brief Nejvíc znaků jedné sady dat (dvě sady znakového generátoru po 256 znacích). */
#define CG_CHARS_MAX 512u

/** @brief Pořadí bitů v bajtu řádku znaku. */
typedef enum en_CG_BITORDER {
    CG_BIT0_LEFT = 0, /**< levý bod znaku je bit 0 (CG-ROM, CG-RAM a PCG-700 v paměti emulátoru) */
    CG_BIT7_LEFT      /**< levý bod znaku je bit 7 (běžné u fontů programů v RAM) */
} en_CG_BITORDER;

/**
 * @brief Sada znaků; data nevlastní.
 *
 * Invarianty: `data != NULL`, `1 <= chars <= CG_CHARS_MAX`, `data` má aspoň `chars * 8` bajtů.
 * Vlastník dat je volající; musí platit po dobu volání funkce, která sadu dostala.
 */
typedef struct st_CG_FONT {
    const uint8_t *data;  /**< `chars * 8` bajtů; znak c, řádek y = `data[c * 8 + y]` */
    unsigned chars;       /**< počet znaků */
    en_CG_BITORDER order; /**< pořadí bitů v bajtu řádku */
} st_CG_FONT;

/**
 * @brief Bitově obrácený bajt (bit 0 <-> bit 7, bit 1 <-> bit 6, ...).
 * @param b Bajt.
 * @return Obrácený bajt.
 */
uint8_t cg_glyph_reverse(uint8_t b);

/**
 * @brief Bod (x, y) znaku.
 *
 * Při @ref CG_BIT0_LEFT platí `(data[ch * 8 + y] >> x) & 1`, při @ref CG_BIT7_LEFT
 * `(data[ch * 8 + y] >> (7 - x)) & 1`; x = 0 je levý bod, y = 0 horní řádek.
 *
 * @param f  Sada; NULL = false.
 * @param ch Index znaku v sadě.
 * @param x  Sloupec 0 až 7.
 * @param y  Řádek 0 až 7.
 * @return true = bod svítí; false i pro `ch >= f->chars`, `x > 7` nebo `y > 7`.
 */
bool cg_glyph_dot(const st_CG_FONT *f, unsigned ch, unsigned x, unsigned y);

/**
 * @brief Vykreslí znak do bufferu 8 x 8 bodů RGBA.
 *
 * Bod, který svítí, dostane barvu @p ink, ostatní @p paper (všechny čtyři složky se kopírují).
 * Znak mimo sadu (`ch >= f->chars`) je celý v barvě @p paper. Zapisuje jen 32 bajtů každého
 * z osmi řádků; bajty za řádkem (při `stride > 32`) nemění.
 *
 * @param f      Sada; nesmí být NULL.
 * @param ch     Index znaku.
 * @param ink    Barva bodu (R, G, B, A); nesmí být NULL.
 * @param paper  Barva pozadí (R, G, B, A); nesmí být NULL.
 * @param dst    Levý horní bod cíle; nesmí být NULL, aspoň `7 * stride + 32` bajtů.
 * @param stride Délka řádku cíle v bajtech; aspoň 32.
 */
void cg_glyph_render_char(const st_CG_FONT *f, unsigned ch, const uint8_t ink[4], const uint8_t paper[4], uint8_t *dst, size_t stride);

/**
 * @brief Barva stroje 0 až 7 -> index do tabulky barev displeje.
 *
 * Mapa `{0, 9, 10, 11, 12, 13, 14, 15}` (barva 0 černá, ostatní jasné barvy) je opsaná
 * z vykreslovače textu (`c_MZ700_COLORMAP` v `mz800_framebuffer.c` a `mz700_framebuffer.c`).
 * Bity barvy: bit 0 modrá, bit 1 červená, bit 2 zelená.
 *
 * @param color Barva; vyšší bity než 2 se odříznou.
 * @return Index 0 až 15 do tabulky barev displeje (`display_get_default_color_schema()`).
 */
uint8_t cg_glyph_color_to_igrb(unsigned color);

/**
 * @brief RGBA barvy stroje podle tabulky barev displeje.
 * @param color_rgb Tabulka 16 barev 0x00RRGGBB; nesmí být NULL.
 * @param color     Barva stroje 0 až 7 (vyšší bity se odříznou).
 * @param[out] out  R, G, B a alfa 255; nesmí být NULL.
 */
void cg_glyph_color_rgba(const uint32_t color_rgb[16], unsigned color, uint8_t out[4]);

/* ================================================================
 * Rozvržení archu
 * ================================================================ */

/** @brief Umístění sad v archu. */
typedef enum en_CG_SETS_PLACE {
    CG_SETS_STACKED = 0, /**< sady pod sebou: sada s začíná na řádku `s * ceil(per_set / width)` */
    CG_SETS_SIDE         /**< sady vedle sebe: sada s začíná ve sloupci `s * width` */
} en_CG_SETS_PLACE;

/** @brief Nejmenší šířka archu (znaků na řádek jedné sady). */
#define CG_SHEET_WIDTH_MIN 4u
/** @brief Největší šířka archu (znaků na řádek jedné sady). */
#define CG_SHEET_WIDTH_MAX 64u

/**
 * @brief Nejvíc pozic (sloupce * řádky) platného rozvržení.
 *
 * Každá sada zabírá `width * ceil(per_set / width) <= per_set + width - 1` pozic; při nejvýš dvou
 * sadách a `sets * per_set <= CG_CHARS_MAX` je součet nejvýš `CG_CHARS_MAX + 2 * (CG_SHEET_WIDTH_MAX - 1)`
 * = 638. Mez bufferu archu volajícího (pozic * 64 bodů * 4 bajty).
 */
#define CG_SHEET_MAX_CELLS (CG_CHARS_MAX + 2u * (CG_SHEET_WIDTH_MAX - 1u))

/**
 * @brief Nejvíc bodů archu v jedné ose (128 pozic po 8 bodech).
 *
 * Platné rozvržení má nejvýš 128 sloupců (SIDE: 2 sady * 64) a nejvýš 128 řádků
 * (512 znaků při šířce 4); obě meze ověřuje test přes všechna platná rozvržení.
 */
#define CG_SHEET_MAX_PX 1024u

/**
 * @brief Rozvržení archu: `sets` sad po `per_set` znacích; znak sady s s pořadím i má index `s * per_set + i`.
 *
 * Invarianty platného rozvržení (cg_sheet_valid()): `sets` 1 nebo 2; `1 <= per_set`;
 * `sets * per_set <= CG_CHARS_MAX`; `width` @ref CG_SHEET_WIDTH_MIN až @ref CG_SHEET_WIDTH_MAX;
 * `place` je hodnota @ref en_CG_SETS_PLACE. Rozvržení je bijekce mezi indexy znaků a neprázdnými
 * pozicemi; zbylé pozice (konec poslední řady sady) jsou prázdná místa.
 */
typedef struct st_CG_SHEET {
    unsigned sets;          /**< počet sad, 1 nebo 2 */
    unsigned per_set;       /**< znaků v sadě */
    unsigned width;         /**< znaků na řádek jedné sady */
    en_CG_SETS_PLACE place; /**< umístění sad */
} st_CG_SHEET;

/**
 * @brief Je rozvržení platné (invarianty @ref st_CG_SHEET)?
 * @param s Rozvržení; NULL = false.
 * @return true = platné.
 */
bool cg_sheet_valid(const st_CG_SHEET *s);

/**
 * @brief Počet sloupců archu (pozic na řádek).
 * @param s Rozvržení.
 * @return STACKED `width`, SIDE `sets * width`; neplatné rozvržení 0.
 */
unsigned cg_sheet_cols(const st_CG_SHEET *s);

/**
 * @brief Počet řádků archu.
 * @param s Rozvržení.
 * @return STACKED `sets * ceil(per_set / width)`, SIDE `ceil(per_set / width)`; neplatné rozvržení 0.
 */
unsigned cg_sheet_rows(const st_CG_SHEET *s);

/**
 * @brief Index znaku na pozici archu.
 * @param s   Rozvržení.
 * @param col Sloupec.
 * @param row Řádek.
 * @return Index znaku 0 až `sets * per_set - 1`; -1 = prázdné místo, pozice mimo arch nebo neplatné rozvržení.
 */
int cg_sheet_char_at(const st_CG_SHEET *s, unsigned col, unsigned row);

/**
 * @brief Pozice znaku v archu (inverze cg_sheet_char_at()).
 * @param s        Rozvržení.
 * @param ch       Index znaku.
 * @param[out] col Sloupec; nesmí být NULL.
 * @param[out] row Řádek; nesmí být NULL.
 * @return false = znak mimo rozvržení nebo neplatné rozvržení (výstupy se nemění).
 */
bool cg_sheet_pos_of(const st_CG_SHEET *s, unsigned ch, unsigned *col, unsigned *row);

/**
 * @brief Vykreslí celý arch do RGBA.
 *
 * Rozměr obrazu je `(cols * 8) x (rows * 8)` bodů. Znak, jehož index leží mimo sadu
 * (`>= f->chars`), se kreslí jako prázdné místo. Neplatné rozvržení = nic se nekreslí.
 *
 * @param f      Sada; nesmí být NULL.
 * @param s      Rozvržení.
 * @param ink    Barva bodu; nesmí být NULL.
 * @param paper  Barva pozadí znaku; nesmí být NULL.
 * @param empty  Barva prázdného místa; nesmí být NULL.
 * @param dst    Cíl; nesmí být NULL, aspoň `(rows * 8 - 1) * stride + cols * 32` bajtů.
 * @param stride Délka řádku cíle v bajtech; aspoň `cols * 32`.
 */
void cg_sheet_render(const st_CG_FONT *f, const st_CG_SHEET *s, const uint8_t ink[4], const uint8_t paper[4], const uint8_t empty[4], uint8_t *dst,
                     size_t stride);

/* ================================================================
 * Příznaky a rozdíl
 * ================================================================ */

/** @brief Příznak znaku: všech 8 bajtů je 0. */
#define CG_F_BLANK 0x01u
/** @brief Příznak znaku: liší se od protějšku v referenční sadě (např. CG-ROM). */
#define CG_F_DIFFERS 0x02u
/** @brief Příznak znaku: liší se od předchozí kopie (změna od minulého snímku). */
#define CG_F_CHANGED 0x04u
/**
 * @brief Příznak znaku: je na obrazovce (aspoň jedna buňka textu má jeho kód a sadu).
 *
 * Nastavuje ho tělo okna podle použití znaků obrazovky (cg_screen_usage()); cg_glyph_scan() ho
 * nenastavuje a při přepočtu příznaků ho smaže.
 */
#define CG_F_USED 0x08u

/**
 * @brief Spočítá příznaky všech znaků sady.
 *
 * - @ref CG_F_BLANK: všech 8 bajtů znaku je 0.
 * - @ref CG_F_DIFFERS: jen při `ref != NULL`; protějšek znaku c leží v @p ref na offsetu
 *   `ref_of[c]` (při `ref_of == NULL` na `c * 8`); když protějšek přesahuje `ref_size`, příznak se
 *   nenastaví. Porovnávají se bajty, ne body (pořadí bitů se neuplatní).
 * - @ref CG_F_CHANGED: jen při `prev != NULL`; znak c se liší od `prev[c * 8 .. c * 8 + 7]`.
 *
 * @param f        Sada; nesmí být NULL.
 * @param ref      Referenční data; smí být NULL.
 * @param ref_size Velikost @p ref v bajtech.
 * @param ref_of   Offsety protějšků (`f->chars` položek); smí být NULL.
 * @param prev     Předchozí kopie sady (`f->chars * 8` bajtů); smí být NULL.
 * @param[out] flags Příznaky, `f->chars` položek; nesmí být NULL. Každá položka se přepíše.
 */
void cg_glyph_scan(const st_CG_FONT *f, const uint8_t *ref, size_t ref_size, const uint16_t *ref_of, const uint8_t *prev, uint8_t *flags);

/**
 * @brief Počet znaků, které se ve dvou sadách stejné délky liší.
 * @param a     Sada A (`chars * 8` bajtů); nesmí být NULL.
 * @param b     Sada B (`chars * 8` bajtů); nesmí být NULL.
 * @param chars Počet znaků.
 * @param[out] bits Bitová mapa lišících se znaků, `(chars + 7) / 8` bajtů (znak c = bit `c & 7` bajtu `c / 8`);
 *                  smí být NULL. Celá se přepíše.
 * @return Počet lišících se znaků.
 */
unsigned cg_glyph_diff(const uint8_t *a, const uint8_t *b, unsigned chars, uint8_t *bits);

/**
 * @brief Počet lišících se bodů dvou znaků.
 * @param a Znak A (8 bajtů); nesmí být NULL.
 * @param b Znak B (8 bajtů); nesmí být NULL.
 * @return 0 až 64.
 */
unsigned cg_glyph_diff_dots(const uint8_t a[CG_CHAR_BYTES], const uint8_t b[CG_CHAR_BYTES]);

/* ================================================================
 * Export obrazu
 * ================================================================ */

/** @brief Největší zvětšení exportu (bodů obrázku na bod znaku). */
#define CG_EXPORT_SCALE_MAX 8u
/** @brief Barva čar mřížky exportu (0xRRGGBB). */
#define CG_EXPORT_GRID_RGB 0x363A3Fu

/**
 * @brief Rozměr obrázku exportu obdélníku pozic archu.
 *
 * Bez mřížky `w_px = w * 8 * scale`, `h_px = h * 8 * scale`; s mřížkou je mezi sousedními
 * znaky čára 1 bod: `w_px = w * 8 * scale + (w - 1)`, obdobně výška.
 *
 * @param s      Rozvržení.
 * @param col0   Levý sloupec obdélníku.
 * @param row0   Horní řádek obdélníku.
 * @param w      Šířka obdélníku v pozicích (aspoň 1).
 * @param h      Výška obdélníku v pozicích (aspoň 1).
 * @param scale  Zvětšení 1 až @ref CG_EXPORT_SCALE_MAX.
 * @param grid   Mřížka mezi znaky.
 * @param[out] w_px Šířka obrázku v bodech; nesmí být NULL.
 * @param[out] h_px Výška obrázku v bodech; nesmí být NULL.
 * @return false = neplatné rozvržení, zvětšení mimo rozsah, prázdný obdélník nebo obdélník přes okraj archu (výstupy se nemění).
 */
bool cg_export_size(const st_CG_SHEET *s, unsigned col0, unsigned row0, unsigned w, unsigned h, unsigned scale, bool grid, unsigned *w_px,
                    unsigned *h_px);

/**
 * @brief Složí obrázek exportu obdélníku pozic archu do RGBA.
 *
 * Rozměr podle cg_export_size(). Body znaků v barvě @p ink, ostatní body znaků i prázdná místa
 * v barvě @p paper, čáry mřížky @ref CG_EXPORT_GRID_RGB; alfa je všude 255 (alfa @p ink
 * a @p paper se nepoužije).
 *
 * @param f        Sada; nesmí být NULL.
 * @param s        Rozvržení.
 * @param col0     Levý sloupec obdélníku.
 * @param row0     Horní řádek obdélníku.
 * @param w        Šířka obdélníku v pozicích.
 * @param h        Výška obdélníku v pozicích.
 * @param ink      Barva bodu; nesmí být NULL.
 * @param paper    Barva pozadí; nesmí být NULL.
 * @param scale    Zvětšení 1 až @ref CG_EXPORT_SCALE_MAX.
 * @param grid     Mřížka mezi znaky.
 * @param dst      Cíl `w_px * h_px * 4` bajtů po řádcích bez mezer; nesmí být NULL.
 * @param dst_size Velikost cíle v bajtech.
 * @return false = neplatné vstupy (jako cg_export_size()) nebo malý cíl; cíl se pak nemění.
 */
bool cg_export_compose(const st_CG_FONT *f, const st_CG_SHEET *s, unsigned col0, unsigned row0, unsigned w, unsigned h, const uint8_t ink[4],
                       const uint8_t paper[4], unsigned scale, bool grid, uint8_t *dst, size_t dst_size);

#ifdef __cplusplus
}
#endif

#endif /* CG_GLYPH_H */
