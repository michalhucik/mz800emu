/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_view.h
 * @brief Dekódování PCG MZ-1500 pro prohlížeč: roviny a paleta -> RGBA, rozvržení archu, příznaky znaků.
 *
 * Čisté jádro bez závislosti na emulátoru: jen `<stdint.h>`, `<stdbool.h>`, `<stddef.h>`.
 * Nečte globály jádra (roviny, VRAM a paletu dostává od volajícího), nealokuje
 * (buffery dává volající) a nemá podmínky na `MZARCH`, takže se dá testovat jako
 * STANDALONE i v testech přeložených pro MZ-800.
 *
 * Pravidla skládání bodu jsou opsaná z vykreslovače `mz1500_framebuffer.c`
 * (hlavička souboru, změřeno na stroji 2026-11-30):
 *  - index bodu = bit roviny 1 + 2 * bit roviny 2 + 4 * bit roviny 3 (rovina 1 modrá,
 *    2 červená, 3 zelená); levý bod znaku je bit 7 bajtu vzoru;
 *  - řádek y znaku `kód` leží v každé rovině na offsetu `kód * 8 + y`;
 *  - kód znaku v buňce obrazovky = `((PCGHI & 0xC0) << 2) | PCGLO`, PCG v buňce povoleno
 *    bitem 3 bajtu PCGHI;
 *  - barva indexu i = tabulka_displeje[mapa[paleta[i] & 7]], mapa = {0, 9, 10, ..., 15};
 *  - index 0 je vždy průhledný (na obrazovce je pod ním text).
 *
 * Rozvržení archu: šířka a nejvýš 16 úseků kódů, každý s vlastním pravidlem bloku
 * (st_PCG_VIEW_LAYOUT); pro dotazy se sestaví do tabulek pozice <-> kód
 * (mz1500_pcg_view_arrange_build(), st_PCG_VIEW_ARRANGE). Pravidlo bloku úseku lze navrhnout
 * z obsahu obrazovky (mz1500_pcg_view_suggest_rule()) a návrh použít na úsek
 * (mz1500_pcg_view_layout_apply_suggest(); totéž dělá tlačítko návrhu okna i nástroj MCP).
 *
 * Formát barev: pole bajtů R, G, B, A v paměti (vhodné pro `glTexImage2D(GL_RGBA,
 * GL_UNSIGNED_BYTE)` i pro `png_encode_rgba()` beze změny).
 *
 * @par Vlákna
 * Funkce nemají stav ani synchronizaci; jsou reentrantní a smí je volat kterékoli
 * vlákno nad daty, která mu patří.
 */

#ifndef MZ1500_PCG_VIEW_H
#define MZ1500_PCG_VIEW_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Počet znaků PCG MZ-1500 (kód 0 až 1023, 10 bitů). */
#define MZ1500_PCG_CHARS      1024

/** @brief Velikost jedné roviny PCG v bajtech (1024 znaků po 8 řádcích). */
#define MZ1500_PCG_PLANE_SIZE 8192

/** @brief Počet buněk obrazovky 40 x 25, které vykreslovač čte (zbytek 1024 B VRAM se nezobrazuje). */
#define MZ1500_PCG_SCREEN_CELLS 1000

/**
 * @brief Index barvy 0 až 7 jednoho bodu znaku.
 *
 * Index = bit roviny 1 + 2 * bit roviny 2 + 4 * bit roviny 3; levý bod (x = 0) je bit 7.
 *
 * @param plane Tři roviny po @ref MZ1500_PCG_PLANE_SIZE bajtech (modrá, červená, zelená);
 *              nesmí být NULL.
 * @param code  Kód znaku 0 až 1023; vyšší bity se odříznou maskou 3FFh.
 * @param x     Sloupec bodu 0 až 7 (0 = levý); vyšší bity se odříznou maskou 7.
 * @param y     Řádek bodu 0 až 7; vyšší bity se odříznou maskou 7.
 * @return Index barvy 0 až 7. Chybový stav nemá.
 */
uint8_t mz1500_pcg_view_pixel_index(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                                    unsigned code, unsigned x, unsigned y);

/** @brief Co arch ukazuje: složenou barvu, nebo jednu rovinu. */
typedef enum en_PCG_VIEW_PLANES {
    PCG_VIEW_COLOR = 0, /**< index ze všech tří rovin, barva přes paletu */
    PCG_VIEW_BLUE,      /**< jen rovina 1: bod svítí barvou 1 (modrá), jinak průhledný */
    PCG_VIEW_RED,       /**< jen rovina 2: bod svítí barvou 2 (červená), jinak průhledný */
    PCG_VIEW_GREEN      /**< jen rovina 3: bod svítí barvou 4 (zelená), jinak průhledný */
} en_PCG_VIEW_PLANES;

/** @brief Kterou paletou se barví indexy 1 až 7 v pohledu @ref PCG_VIEW_COLOR. */
typedef enum en_PCG_VIEW_PALETTE {
    PCG_VIEW_PAL_MACHINE = 0, /**< paleta stroje (port 0F1h): index i barvou paleta[i] */
    PCG_VIEW_PAL_IDENTITY     /**< identita: index i barvou i (nezávisle na paletě stroje) */
} en_PCG_VIEW_PALETTE;

/**
 * @brief Barva stroje 0 až 7 -> položka tabulky barev displeje (hodnota IGRB).
 *
 * Barva stroje: bit 0 modrá, bit 1 červená, bit 2 zelená. Mapa {0, 9, 10, 11, 12, 13,
 * 14, 15} je kopie `c_MZ700_COLORMAP` z `mz1500_framebuffer.c`; je to jediná kopie
 * mapy ve vrstvě UI. Shodu s vykreslovačem hlídají testy `pcg1500_view`
 * a `mcp_mz1500_pcg_colors` (pevné literály RGB v obou).
 *
 * @param color Barva stroje; vyšší bity se odříznou maskou 7.
 * @return Index 0 až 15 do tabulky barev displeje (`display_get_default_color_schema()`).
 */
uint8_t mz1500_pcg_view_color_to_igrb(unsigned color);

/**
 * @brief Osm barev RGBA pro indexy 0 až 7 při dané volbě pohledu a palety.
 *
 * - Index 0 má vždy {0, 0, 0, 0} (průhledný) při obou volbách palety.
 * - Pohled @ref PCG_VIEW_COLOR: index i (1 až 7) = `color_rgb[mapa[paleta[i] & 7]]` při
 *   @ref PCG_VIEW_PAL_MACHINE, `color_rgb[mapa[i]]` při @ref PCG_VIEW_PAL_IDENTITY; alfa 255.
 *   Index, jehož položka palety je barva 0, je neprůhledná černá (alfa 255), ne průhledný.
 * - Pohledy na jednu rovinu: paleta se neuplatní, index i (1 až 7) = `color_rgb[mapa[i]]`;
 *   vykreslovač archu v nich používá jen indexy 1, 2 a 4.
 *
 * @param palette   Paleta stroje, 8 položek (barvy 0 až 7, vyšší bity se odříznou);
 *                  nesmí být NULL ani při volbě identity.
 * @param color_rgb Tabulka barev displeje, 16 položek ve formátu 0x00RRGGBB; nesmí být NULL.
 * @param planes    Pohled.
 * @param pal_mode  Volba palety (v pohledech na jednu rovinu bez vlivu).
 * @param[out] out_rgba Osm barev, bajty R, G, B, A.
 * @post Všech 8 položek `out_rgba` je zapsaných.
 */
void mz1500_pcg_view_colors(const uint8_t palette[8], const uint32_t color_rgb[16],
                            en_PCG_VIEW_PLANES planes, en_PCG_VIEW_PALETTE pal_mode,
                            uint8_t out_rgba[8][4]);

/**
 * @brief Vykreslí jeden znak do bufferu 8 x 8 bodů RGBA.
 *
 * V pohledu @ref PCG_VIEW_COLOR dostane bod barvu `colors[pixel_index]`; v pohledu na
 * rovinu r (0 až 2) barvu `colors[1 << r]`, když bod roviny svítí, jinak `colors[0]`.
 *
 * @param plane  Tři roviny; nesmí být NULL.
 * @param code   Kód znaku 0 až 1023 (maska 3FFh).
 * @param planes Pohled.
 * @param colors Barvy indexů z mz1500_pcg_view_colors(); nesmí být NULL.
 * @param[out] dst Levý horní bod znaku v cílovém bufferu; volající zaručí 8 řádků po
 *                 aspoň 32 bajtech. Nesmí být NULL.
 * @param stride Délka řádku cílového bufferu v bajtech.
 */
void mz1500_pcg_view_render_char(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code,
                                 en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4],
                                 uint8_t *dst, size_t stride);

/**
 * @brief Předvolba pravidla bloku úseku archu.
 *
 * Předvolby jsou jen zkratky obecného pravidla (rozměr bloku gw x gh, přírůstek kódu
 * o buňku doprava `step_x` a dolů `step_y`, viz @ref st_PCG_VIEW_SECTION). Číselné
 * hodnoty jsou stálé: ukládají se do INI (prvek `layout_group`).
 */
typedef enum en_PCG_VIEW_GROUP {
    PCG_VIEW_GROUP_NONE = 0,  /**< 1 x 1, kroky 1, 1: znaky po řádcích archu */
    PCG_VIEW_GROUP_2X2_ROWS,  /**< 2 x 2, kroky 1, 2: blok z kódů n, n+1 / n+2, n+3 */
    PCG_VIEW_GROUP_2X2_COLS,  /**< 2 x 2, kroky 2, 1: blok z kódů n, n+2 / n+1, n+3 */
    PCG_VIEW_GROUP_CUSTOM     /**< vlastní pravidlo: platí pole gw, gh, step_x, step_y úseku */
} en_PCG_VIEW_GROUP;

/** @brief Nejmenší šířka archu ve znacích (šířka 1 by dala arch vyšší než @ref PCG_VIEW_SHEET_MAX_PX). */
#define PCG_VIEW_WIDTH_MIN 2
/** @brief Největší šířka archu ve znacích. */
#define PCG_VIEW_WIDTH_MAX 128

/** @brief Největší počet úseků archu. */
#define PCG_VIEW_MAX_SECTIONS 16
/**
 * @brief Největší šířka bloku (gw) ve znacích.
 *
 * Pojme celý řádek obrazovky (40 buněk) i bitmapu po sloupcích z návrhu pravidla
 * (mz1500_pcg_view_suggest_rule()). Blok musí být navíc nejvýš tak široký jako arch.
 */
#define PCG_VIEW_BLOCK_W_MAX 64
/** @brief Největší výška bloku (gh) ve znacích; pojme celou výšku obrazovky (25 řádků). */
#define PCG_VIEW_BLOCK_H_MAX 32
/** @brief Největší přírůstek kódu v bloku (step_x i step_y); nejmenší je 1. */
#define PCG_VIEW_STEP_MAX 1023

/**
 * @brief Největší rozměr archu v bodech (šířka i výška) pro všechna platná rozvržení.
 *
 * Arch se v okně kreslí jako jedna textura; 4096 bodů je mez, kterou volíme jako bezpečnou
 * pro rozměr textury OpenGL (skutečný GL_MAX_TEXTURE_SIZE se nezjišťuje). Šířka je nejvýš
 * 128 znaků = 1024 bodů; výšku hlídá mz1500_pcg_view_arrange_build() mezí
 * @ref PCG_VIEW_SHEET_MAX_ROWS.
 */
#define PCG_VIEW_SHEET_MAX_PX 4096

/** @brief Největší počet řádků archu (4096 / 8 = 512); vyšší rozvržení je neplatné. */
#define PCG_VIEW_SHEET_MAX_ROWS (PCG_VIEW_SHEET_MAX_PX / 8)

/** @brief Největší počet pozic archu (128 x 512 = 65536); dimenze tabulky st_PCG_VIEW_ARRANGE::code_at. */
#define PCG_VIEW_ARRANGE_MAX_CELLS (PCG_VIEW_WIDTH_MAX * PCG_VIEW_SHEET_MAX_ROWS)

/**
 * @brief Úsek archu: souvislý rozsah kódů s vlastním pravidlem bloku.
 *
 * Úsek i začíná kódem `from` a končí kódem před `from` úseku i + 1 (poslední úsek kódem
 * 3FFh). Buňka bloku (dx, dy) se základním kódem b nese kód `b + dx * step_x + dy * step_y`.
 *
 * Invarianty platného úseku: `group` je hodnota @ref en_PCG_VIEW_GROUP; u
 * @ref PCG_VIEW_GROUP_CUSTOM jsou `gw` 1 až @ref PCG_VIEW_BLOCK_W_MAX, `gh` 1 až
 * @ref PCG_VIEW_BLOCK_H_MAX a `step_x`,
 * `step_y` 1 až @ref PCG_VIEW_STEP_MAX. U předvolby se pole `gw` až `step_y` nečtou
 * (platí hodnoty předvolby, mz1500_pcg_view_section_rule()); funkce modulu je u předvoleb
 * vyplňují hodnotami předvolby.
 */
typedef struct st_PCG_VIEW_SECTION {
    unsigned from;            /**< první kód úseku 0 až 3FFh */
    en_PCG_VIEW_GROUP group;  /**< předvolba; u CUSTOM platí gw, gh, step_x, step_y */
    unsigned gw, gh;          /**< rozměr bloku ve znacích (šířka, výška) */
    unsigned step_x, step_y;  /**< přírůstek kódu o buňku doprava / dolů v bloku */
} st_PCG_VIEW_SECTION;

/**
 * @brief Rozvržení archu: šířka a úseky kódů s pravidly bloku.
 *
 * Invarianty platného rozvržení (statické, mz1500_pcg_view_layout_valid()): `width`
 * @ref PCG_VIEW_WIDTH_MIN až @ref PCG_VIEW_WIDTH_MAX; `nsections` 1 až
 * @ref PCG_VIEW_MAX_SECTIONS; `sec[0].from == 0`, `from` ostře rostou a jsou všechny
 * < 400h (úseky tvoří rozklad 000h až 3FFh bez mezer a překryvů); každý úsek je platný
 * a jeho blok není širší než arch (`gw <= width`). Mez výšky archu (nejvýš 512 řádků) se
 * pozná až sestavením (mz1500_pcg_view_arrange_build()). Položky `sec` od `nsections`
 * dál se nečtou.
 */
typedef struct st_PCG_VIEW_LAYOUT {
    unsigned width;                                  /**< šířka archu ve znacích: 16, 32, 40, vlastní 2 až 128 */
    unsigned nsections;                              /**< počet platných položek `sec` */
    st_PCG_VIEW_SECTION sec[PCG_VIEW_MAX_SECTIONS];  /**< úseky podle vzestupného `from` */
} st_PCG_VIEW_LAYOUT;

/**
 * @brief Sestavené rozvržení: tabulky pozice -> kód a kód -> pozice.
 *
 * Sestavuje ho mz1500_pcg_view_arrange_build() algoritmem popsaným u ní. Struktura je
 * velká (asi 130 KB): volající ji drží staticky nebo na haldě, **ne na zásobníku**.
 *
 * Invarianty sestaveného rozvržení (po úspěšném sestavení):
 *  - `width` 2 až 128, `rows` 1 až @ref PCG_VIEW_SHEET_MAX_ROWS;
 *  - bijekce: každý kód 0 až 3FFh má právě jednu pozici, `code_at[pos_of[k]] == k`,
 *    právě 1024 pozic z `width * rows` nese kód, ostatní mají -1;
 *  - položky `code_at` od `width * rows` dál nemají význam.
 * Prázdné sestavení (`width == 0`, `rows == 0`) nemá žádnou pozici: dotazy vracejí -1 / false.
 */
typedef struct st_PCG_VIEW_ARRANGE {
    unsigned width;                                   /**< šířka archu ve znacích */
    unsigned rows;                                    /**< výška archu ve znacích */
    int16_t  code_at[PCG_VIEW_ARRANGE_MAX_CELLS];     /**< row * width + col -> kód, -1 = prázdné místo */
    uint16_t pos_of[MZ1500_PCG_CHARS];                /**< kód -> row * width + col */
    uint16_t sec_first_row[PCG_VIEW_MAX_SECTIONS];    /**< první řádek archu úseku i (pro hlavičky a čáry hranic) */
    unsigned nsections;                               /**< počet úseků rozvržení, ze kterého se sestavilo */
} st_PCG_VIEW_ARRANGE;

/**
 * @brief Parametry bloku úseku podle předvolby (u CUSTOM pole úseku).
 *
 * Předvolby: NONE = 1 x 1, kroky 1, 1; 2X2_ROWS = 2 x 2, kroky 1, 2; 2X2_COLS = 2 x 2,
 * kroky 2, 1. Neznámá hodnota `group` dá 1 x 1, kroky 1, 1.
 *
 * @param s Úsek; nesmí být NULL.
 * @param[out] gw     Šířka bloku; nesmí být NULL.
 * @param[out] gh     Výška bloku; nesmí být NULL.
 * @param[out] step_x Přírůstek kódu o buňku doprava; nesmí být NULL.
 * @param[out] step_y Přírůstek kódu o buňku dolů; nesmí být NULL.
 */
void mz1500_pcg_view_section_rule(const st_PCG_VIEW_SECTION *s, unsigned *gw, unsigned *gh,
                                  unsigned *step_x, unsigned *step_y);

/**
 * @brief Splňuje rozvržení statické podmínky platnosti (viz @ref st_PCG_VIEW_LAYOUT)?
 *
 * Mez výšky archu (512 řádků) nekontroluje; tu pozná až mz1500_pcg_view_arrange_build().
 *
 * @param l Rozvržení; NULL = neplatné.
 * @return true = platné.
 */
bool mz1500_pcg_view_layout_valid(const st_PCG_VIEW_LAYOUT *l);

/**
 * @brief Sestaví rozvržení do tabulek pozice <-> kód.
 *
 * Algoritmus (pro každý úsek zvlášť, v pořadí úseků):
 *  1. Úsek začíná na novém řádku archu, pod poslední řadou bloků předchozího úseku.
 *     Bloky se kladou zleva doprava, `bpr = width div gw` bloků na řadu (zbylé sloupce
 *     vpravo zůstanou prázdné); řada bloků je vysoká `gh` řádků.
 *  2. Kódy úseku se procházejí vzestupně. Kód, který ještě nemá pozici, je základ b nového
 *     bloku: blok dostane další volné místo v řadě bloků (nebo začne novou řadu). Do buňky
 *     (dx, dy) bloku (po řádcích bloku, dy vnější) přijde kód `b + dx * step_x + dy * step_y`,
 *     jen když leží v tomto úseku a ještě nemá pozici; jinak buňka zůstane prázdná.
 *  3. Každý kód úseku tak má právě jednu pozici (dřív či později se stane základem, pokud
 *     nebyl umístěn dřív) a žádná pozice nemá dva kódy.
 * Výška archu je součet výšek řad bloků všech úseků; **každá řada bloků má vždy celých `gh`
 * řádků**, i když spodní řádky jejích bloků zůstanou prázdné (kód by přetekl za úsek). Další
 * úsek tedy začíná pod celou poslední řadou bloků, ne pod posledním obsazeným řádkem
 * (např. šířka 2 a blok 2 x 8 s kroky 1, 512 dá 256 řad po 8 řádcích = 2048 řádků, tedy
 * neplatné rozvržení). Předvolby NONE, 2X2_ROWS a 2X2_COLS s jediným úsekem dají totéž
 * rozvržení jako pevné vzorce dřívější verze okna (pozice n = (n mod W, n div W), resp. blok
 * b = kód div 4 na pozici bloku (b mod (W / 2), b div (W / 2))).
 *
 * Doba běhu: vždy se vyplní celá tabulka `code_at` (@ref PCG_VIEW_ARRANGE_MAX_CELLS = 65536
 * položek) a pak se kladou bloky. Buňky bloku se procházejí jen pro základy; každý základ
 * zabere nové místo bloku a jeho buňka (0, 0) se obsadí vždy jako první, takže sestavení skončí
 * hned u prvního bloku, který začíná od řádku 512. Celé se tedy procházejí jen bloky řad bloků,
 * které začínají nejvýš na řádku 511; řady bloků všech úseků jdou po sobě, takže pokrývají
 * nejvýš řádky 0 až 510 + gh. Procházených buněk bloků je nejvýš `width * (511 + gh) + 1`,
 * tj. nejvýš 128 * 543 + 1 = 69 505 i pro bloky 64 x 32. Volá se jen při změně rozvržení, ne
 * každý snímek.
 *
 * Meze typů: pozice < 128 * 512 = 65536 se vejde do `uint16_t` (`pos_of`), kód buňky bloku
 * nejvýš 1023 + 63 * 1023 + 31 * 1023 (< 2^17) do `unsigned`, kód v `code_at` je < 1024.
 *
 * @param l Rozvržení.
 * @param[out] out Výsledek; nesmí být NULL. Velká struktura, viz @ref st_PCG_VIEW_ARRANGE.
 * @return true = sestaveno, invarianty @ref st_PCG_VIEW_ARRANGE platí. false, když rozvržení
 *         nesplňuje mz1500_pcg_view_layout_valid() nebo by arch měl víc než
 *         @ref PCG_VIEW_SHEET_MAX_ROWS řádků; `out` je pak prázdné sestavení
 *         (`width == rows == 0`).
 * @par Vlákna
 * Bez globálního stavu; volající zajistí, že `out` nikdo jiný současně nečte.
 */
bool mz1500_pcg_view_arrange_build(const st_PCG_VIEW_LAYOUT *l, st_PCG_VIEW_ARRANGE *out);

/**
 * @brief Rozvržení s jediným úsekem s předvolbou (výchozí stav okna a volby ze starého INI).
 *
 * @param[out] l   Rozvržení; nesmí být NULL. Přepíše se celé.
 * @param width    Šířka archu (platnost se nekontroluje).
 * @param group    Předvolba úseku; u @ref PCG_VIEW_GROUP_CUSTOM nebo neznámé hodnoty se
 *                 použije @ref PCG_VIEW_GROUP_NONE.
 * @post `l->nsections == 1`, `l->sec[0].from == 0`, pole pravidla vyplněná hodnotami předvolby.
 */
void mz1500_pcg_view_layout_simple(st_PCG_VIEW_LAYOUT *l, unsigned width, en_PCG_VIEW_GROUP group);

/**
 * @brief Index úseku, do kterého patří kód (poslední úsek s `from <= code`).
 * @param l    Rozvržení s aspoň jedním úsekem; nesmí být NULL.
 * @param code Kód znaku.
 * @return Index 0 až nsections - 1 (u rozvržení bez úseků 0).
 */
unsigned mz1500_pcg_view_layout_section_of(const st_PCG_VIEW_LAYOUT *l, unsigned code);

/**
 * @brief Délka bufferu, do kterého se vejde textový zápis úseků každého platného rozvržení.
 *
 * 16 úseků po nejvýš 21 znacích (`;3FF:c64,32,1023,1023`) a nula = 337 < 352. Platí jen pro
 * úseky v mezích @ref PCG_VIEW_BLOCK_W_MAX, @ref PCG_VIEW_BLOCK_H_MAX a @ref PCG_VIEW_STEP_MAX;
 * úsek mimo meze (neplatné rozvržení) může dát delší text a mz1500_pcg_view_layout_to_text()
 * pak vrátí false.
 */
#define PCG_VIEW_LAYOUT_TEXT_MAX 352

/**
 * @brief Textový zápis úseků rozvržení pro INI (prvek `layout_sections`).
 *
 * Formát: úseky oddělené `;`, každý `FFF:pravidlo`, kde FFF je `from` třemi hex číslicemi
 * (velká písmena) a pravidlo je `1x1`, `2x2r`, `2x2c` (předvolby NONE, 2X2_ROWS, 2X2_COLS)
 * nebo `c<W>,<H>,<sx>,<sy>` (CUSTOM, desítková čísla). Příklad:
 * `000:1x1;100:2x2c;200:c2,2,16,1`. Šířka archu v zápisu není (ukládá se zvlášť).
 *
 * @param l    Rozvržení; nesmí být NULL. Zapíše se prvních `nsections` úseků (nejvýš 16).
 * @param[out] buf Výstup ukončený nulou; nesmí být NULL.
 * @param size Velikost výstupu; @ref PCG_VIEW_LAYOUT_TEXT_MAX stačí pro každé rozvržení
 *             s úseky v mezích (platné); pro úseky mimo meze nemusí.
 * @return true = zapsáno celé; false = buffer je malý (obsah `buf` pak nemá význam).
 */
bool mz1500_pcg_view_layout_to_text(const st_PCG_VIEW_LAYOUT *l, char *buf, size_t size);

/**
 * @brief Přečte úseky rozvržení z textového zápisu (formát mz1500_pcg_view_layout_to_text()).
 *
 * Hex číslice `from` mohou být malá i velká písmena a je jich 1 až 3; tokeny pravidel jsou
 * malými písmeny; mezery ani prázdné úseky (`;;`, `;` na konci) se nepřipouštějí. Text musí
 * dát statické podmínky platnosti úseků (první `from` 0, ostře rostoucí, < 400h, nejvýš 16
 * úseků, CUSTOM s gw 1 až 64, gh 1 až 32 a kroky 1 až 1023); podmínku `gw <= width` nekontroluje
 * (šířka v zápisu není).
 *
 * @param[in,out] l Cíl; nesmí být NULL. Při úspěchu se přepíší `nsections` a `sec`
 *                  (u předvoleb s vyplněným pravidlem), `width` se nemění; při neúspěchu
 *                  se nezmění nic.
 * @param text Zápis; NULL nebo prázdný = chyba.
 * @return true = přečteno; false = chybný nebo neplatný zápis.
 */
bool mz1500_pcg_view_layout_from_text(st_PCG_VIEW_LAYOUT *l, const char *text);

/**
 * @brief Návrh pravidla bloku úseku z obsahu obrazovky (mz1500_pcg_view_suggest_rule()).
 *
 * Invarianty po úspěšném návrhu: `gw` 1 až @ref PCG_VIEW_BLOCK_W_MAX, `gh` 1 až
 * @ref PCG_VIEW_BLOCK_H_MAX, `step_x`, `step_y` 1 až 1023; `samples_x + samples_y` je aspoň 1.
 * Směr bez dvojice sousedů má krok 1, rozměr 1 a `samples` 0.
 */
typedef struct st_PCG_VIEW_SUGGEST {
    unsigned gw, gh;          /**< navržený rozměr bloku (šířka, výška) */
    unsigned step_x, step_y;  /**< navržený přírůstek kódu o buňku doprava / dolů */
    unsigned samples_x;       /**< počet vodorovných dvojic sousedů s rozdílem kódu rovným `step_x` (ty krok určily) */
    unsigned samples_y;       /**< počet svislých dvojic sousedů s rozdílem kódu rovným `step_y` */
    unsigned code_min;        /**< nejmenší kód buňky v běhu délky aspoň gw (vodorovně) nebo gh (svisle), viz bod 6 u mz1500_pcg_view_suggest_rule() */
    unsigned code_max;        /**< největší takový kód; `code_min <= code_max`, oba v from až to - 1 */
} st_PCG_VIEW_SUGGEST;

/**
 * @brief Navrhne pravidlo bloku pro kódy @p from až @p to - 1 podle obsahu obrazovky.
 *
 * U objektu složeného ze znaků PCG se kód buňky vpravo obvykle liší o krok doprava a kód
 * buňky dole o krok dolů. Funkce to z obrazovky odečte:
 *  1. Buňka se počítá, když je mezi prvními 1000 (obrazovka 40 x 25, buňka i = y * 40 + x),
 *     má povolené PCG (bit 3 `vram_hi`), kód `((vram_hi & 0xC0) << 2) | vram_code` leží
 *     v @p from až @p to - 1 a tento kód je mezi takovými buňkami na obrazovce **právě jednou**.
 *     Opakované dlaždice pozadí tím vypadnou (i dvě střídající se, jejichž rozdíl by jinak
 *     převážil); objekty a bitmapy mají kódy jedinečné. Dva stejné objekty na obrazovce se tím
 *     také nepočítají.
 *  2. Vodorovní sousedé (x, y) a (x + 1, y) v témže řádku, obě buňky počítané:
 *     `d = kód(x + 1) - kód(x)`. Započítají se jen `d > 0` (záporný rozdíl je hranice objektů).
 *     `step_x` = nejčastější d, při shodě četností menší d. Totéž svisle ((x, y) a (x, y + 1))
 *     pro `step_y`.
 *  3. Směr bez započítané dvojice: krok 1 a rozměr 1. Když není dvojice v žádném směru nebo je
 *     započítaných dvojic dohromady méně než 4, návrh se nepovede.
 *  4. `gw`: v každém řádku obrazovky se hledají běhy buněk s krokem `step_x`. Běh začíná
 *     počítanou buňkou s kódem k, před kterou není ani soused s kódem k - step_x, ani buňka
 *     o dvě zpět s kódem k - 2 * step_x. Pokračuje sousedem s kódem k + step_x, jinak smí
 *     **přeskočit jednu buňku**, když buňka o dvě dál má kód k + 2 * step_x (např. nápis přes
 *     bitmapu); přeskočená buňka se do délky počítá. Délka běhu je počet buněk (aspoň 2).
 *     `gw` = nejčastější délka, při shodě menší, oříznutá na @ref PCG_VIEW_BLOCK_W_MAX. Totéž ve
 *     sloupcích pro `gh` (mez @ref PCG_VIEW_BLOCK_H_MAX). Směr bez běhu má rozměr 1.
 *  5. Výsledek je jen návrh: neověřuje, že s ním rozvržení projde (`gw <= width`, nejvýš 512
 *     řádků archu); to řeší volající.
 *  6. Rozsah struktury `code_min` až `code_max`: nejmenší a největší kód mezi buňkami, které
 *     leží ve vodorovném běhu (bod 4, včetně přeskoku buňky) délky aspoň `gw` při `gw >= 2`,
 *     nebo ve svislém běhu délky aspoň `gh` při `gh >= 2`. Do rozsahu tak patří i krajní buňka
 *     za přeskočenou buňkou a nepatří osamělá dvojice s vítězným krokem mimo strukturu (je-li
 *     blok v daném směru větší než 2). Přeskočená buňka sama do rozsahu nepatří. Volající podle
 *     rozsahu může úsek rozdělit, aby návrh platil jen pro strukturu.
 *
 * @param vram_code Dolních 8 bitů kódu PCG pro 1024 buněk (VRAM 0D400h); nesmí být NULL.
 * @param vram_hi   Bajty PCGHI pro 1024 buněk (VRAM 0DC00h): bity 7, 6 = bity 9, 8 kódu,
 *                  bit 3 = PCG povoleno; nesmí být NULL.
 * @param from      První kód úseku.
 * @param to        Kód za koncem úseku (hodnota nad 400h se chová jako 400h).
 * @param[out] out  Návrh; nesmí být NULL. Při neúspěchu se vynuluje.
 * @return true = návrh platí; false = na obrazovce není z čeho se učit (prázdný úsek
 *         `from >= to`, žádná nebo méně než 4 započítané dvojice).
 * @par Vlákna
 * Bez stavu, reentrantní; pracuje nad kopií VRAM, kterou dodá volající.
 */
bool mz1500_pcg_view_suggest_rule(const uint8_t vram_code[1024], const uint8_t vram_hi[1024], unsigned from, unsigned to,
                                  st_PCG_VIEW_SUGGEST *out);

/**
 * @brief Zajistí hranici úseku na kódu @p code.
 *
 * Úsek, do kterého @p code padne, se rozdělí: nový úsek od @p code (vložený za něj) dostane
 * jeho pravidlo (předvolbu i pole gw, gh, step_x, step_y). Šířka archu se nemění.
 *
 * @param[in,out] l Rozvržení s aspoň jedním úsekem a úseky podle vzestupného `from`; nesmí
 *                  být NULL. Při neúspěchu se nemění.
 * @param code Kód hranice 0 až 400h.
 * @return true = hranice existuje (i když už existovala, nebo je @p code 0 či 400h - začátek
 *         a konec rozsahu kódů, beze změny); false = @p code nad 400h, nebo by vznikl 17. úsek
 *         (už @ref PCG_VIEW_MAX_SECTIONS úseků).
 */
bool mz1500_pcg_view_layout_split_at(st_PCG_VIEW_LAYOUT *l, unsigned code);

/**
 * @brief Použije návrh pravidla (mz1500_pcg_view_suggest_rule()) na úsek @p i.
 *
 * Pravidlo tlačítka návrhu v tabulce Sections okna PCG Editor:
 *  1. Struktura (kódy `code_min` až `code_max` návrhu) dostane vlastní úsek: když `code_min` je
 *     za začátkem úseku, vloží se úsek od `code_min` (část před strukturou si nechá původní
 *     pravidlo); když `code_max + 1` je před koncem úseku, vloží se úsek od `code_max + 1`
 *     s původním pravidlem.
 *  2. Kdyby počet úseků přesáhl @ref PCG_VIEW_MAX_SECTIONS (počítá se potřeba obou vložení
 *     najednou), úsek se nerozdělí vůbec, návrh platí pro celý úsek a `*no_room` je true.
 *  3. Úsek se strukturou dostane předvolbu, když se s ní návrh shoduje ve všech čtyřech
 *     hodnotách (1 x 1, 2 x 2 rows, 2 x 2 columns), jinak @ref PCG_VIEW_GROUP_CUSTOM s hodnotami
 *     návrhu; pole gw, gh, step_x, step_y úseku se vyplní vždy.
 * Rozsah struktury se pro body 1 a 2 omezí na úsek @p i (průnik `code_min` až `code_max`
 * s úsekem), takže vložené úseky vždy leží uvnitř úseku @p i a pořadí úseků zůstane vzestupné
 * i pro návrh spočítaný nad jiným rozsahem kódů; struktura úplně mimo úsek nerozdělí nic
 * a pravidlo platí pro celý úsek (`*no_room` false). Návrh spočítaný nad úsekem @p i (tlačítko
 * okna) leží v úseku vždy, omezení ho nemění.
 * Šířku archu funkce nemění (blok širší než arch řeší volající, viz
 * mz1500_pcg_view_width_for_block()).
 *
 * @param[in,out] l Rozvržení; nesmí být NULL.
 * @param i  Index úseku, pro který se návrh počítal (`from` až `from` dalšího úseku - 1).
 * @param sg Návrh pro tento úsek; nesmí být NULL.
 * @param[out] no_room true = úsek se nerozdělil pro nedostatek míst; smí být NULL.
 * @return Index úseku s pravidlem návrhu (@p i, nebo @p i + 1 po vložení úseku před strukturu).
 * @pre `i < l->nsections`. Při `i >= l->nsections` funkce nic nezmění, `*no_room` nastaví na
 *      false a vrátí @p i.
 */
unsigned mz1500_pcg_view_layout_apply_suggest(st_PCG_VIEW_LAYOUT *l, unsigned i, const st_PCG_VIEW_SUGGEST *sg,
                                              bool *no_room);

/**
 * @brief Šířka archu, která pojme blok šířky @p gw.
 *
 * @param width Současná šířka archu.
 * @param gw    Šířka bloku ve znacích.
 * @return @p width, když `gw <= width`; jinak nejmenší z 16, 32, 40, která blok pojme; jinak @p gw.
 */
unsigned mz1500_pcg_view_width_for_block(unsigned width, unsigned gw);

/**
 * @brief Výška sestaveného archu ve znacích.
 * @param a Sestavené rozvržení; NULL = 0.
 * @return Počet řádků; 0 u prázdného sestavení.
 */
unsigned mz1500_pcg_view_layout_rows(const st_PCG_VIEW_ARRANGE *a);

/**
 * @brief Pozice v archu -> kód znaku.
 * @param a   Sestavené rozvržení; NULL = prázdné.
 * @param col Sloupec pozice 0 až width - 1.
 * @param row Řádek pozice 0 až rows - 1.
 * @return Kód 0 až 1023, nebo -1 pro prázdné místo, pozici mimo arch a prázdné sestavení.
 */
int mz1500_pcg_view_layout_code_at(const st_PCG_VIEW_ARRANGE *a, unsigned col, unsigned row);

/**
 * @brief Kód znaku -> pozice v archu (inverze mz1500_pcg_view_layout_code_at()).
 * @param a    Sestavené rozvržení; NULL = prázdné.
 * @param code Kód znaku.
 * @param[out] col Sloupec; při neúspěchu se nemění. Nesmí být NULL.
 * @param[out] row Řádek; při neúspěchu se nemění. Nesmí být NULL.
 * @return false, když kód je mimo 0 až 1023 nebo sestavení je prázdné.
 */
bool mz1500_pcg_view_layout_pos_of(const st_PCG_VIEW_ARRANGE *a, unsigned code, unsigned *col, unsigned *row);

/**
 * @brief Vykreslí celý arch do bufferu RGBA.
 *
 * Rozměr obrazu je (width * 8) x (rows * 8) bodů. Prázdná místa (pozice bez znaku) mají
 * barvu {0, 0, 0, 0}, stejně jako průhledné body znaků; v okně je odliší podklad.
 * U prázdného sestavení se nezapíše nic.
 *
 * @param plane  Tři roviny; nesmí být NULL.
 * @param a      Sestavené rozvržení.
 * @param planes Pohled.
 * @param colors Barvy indexů z mz1500_pcg_view_colors(); nesmí být NULL.
 * @param[out] dst Buffer aspoň stride * rows * 8 bajtů; nesmí být NULL.
 * @param stride Délka řádku v bajtech, aspoň width * 8 * 4.
 */
void mz1500_pcg_view_render_sheet(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                                  const st_PCG_VIEW_ARRANGE *a, en_PCG_VIEW_PLANES planes,
                                  const uint8_t colors[8][4], uint8_t *dst, size_t stride);

/** @brief Barva čáry mřížky v exportu (0x00RRGGBB, hodnota tokenu UI_COL_BORDER). */
#define PCG_VIEW_EXPORT_GRID_RGB 0x363A3Fu
/** @brief Největší zvětšení exportu (body obrázku na bod znaku). */
#define PCG_VIEW_EXPORT_SCALE_MAX 8

/**
 * @brief Rozměr obrázku exportu obdélníku pozic archu.
 *
 * Bez mřížky: šířka = cols * 8 * scale, výška = rows * 8 * scale.
 * S mřížkou přibude mezi sousedními znaky čára 1 bod (ne po obvodu):
 * šířka = cols * 8 * scale + (cols - 1), výška = rows * 8 * scale + (rows - 1).
 *
 * @param cols  Počet sloupců pozic (aspoň 1).
 * @param rows  Počet řádků pozic (aspoň 1).
 * @param scale Zvětšení 1 až @ref PCG_VIEW_EXPORT_SCALE_MAX.
 * @param grid  Mřížka mezi znaky.
 * @param[out] w Šířka v bodech; nesmí být NULL.
 * @param[out] h Výška v bodech; nesmí být NULL.
 */
void mz1500_pcg_view_export_size(unsigned cols, unsigned rows, unsigned scale, bool grid, unsigned *w, unsigned *h);

/**
 * @brief Složí obrázek RGBA pro export obdélníku pozic archu (stejné rozvržení, pohled a barvy jako v okně).
 *
 * Bod znaku je čtverec scale x scale. Průhledné body (index 0) a prázdná místa archu mají
 * při `transparent == false` barvu {0, 0, 0, 255} (černá), při `transparent == true`
 * {0, 0, 0, 0}. Čára mřížky má barvu @ref PCG_VIEW_EXPORT_GRID_RGB a alfu 255.
 * Zvýraznění a výběr okna se do obrázku nekreslí.
 *
 * @param plane  Tři roviny; nesmí být NULL.
 * @param a      Sestavené rozvržení archu.
 * @param col0   Levý sloupec obdélníku.
 * @param row0   Horní řádek obdélníku.
 * @param cols   Počet sloupců (aspoň 1).
 * @param rows   Počet řádků (aspoň 1).
 * @param planes Pohled.
 * @param colors Barvy indexů z mz1500_pcg_view_colors(); nesmí být NULL.
 * @param scale  Zvětšení 1 až @ref PCG_VIEW_EXPORT_SCALE_MAX.
 * @param grid   Mřížka mezi znaky.
 * @param transparent Zachovat průhlednost (alfa 0) průhledných bodů a prázdných míst.
 * @param[out] dst Buffer těsných řádků, 4 bajty na bod, rozměr podle mz1500_pcg_view_export_size().
 * @return false (nic se nezapíše), když sestavení je prázdné, obdélník přesahuje arch nebo
 *         `scale` je mimo rozsah; jinak true.
 */
bool mz1500_pcg_view_export_compose(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_VIEW_ARRANGE *a,
                                    unsigned col0, unsigned row0, unsigned cols, unsigned rows,
                                    en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4],
                                    unsigned scale, bool grid, bool transparent, uint8_t *dst);

/** @brief Příznak: znak má aspoň jeden nenulový bajt v některé rovině. */
#define PCG_VIEW_F_DEFINED 0x01
/** @brief Příznak: na obrazovce je aspoň jedna buňka (z prvních 1000) s povoleným PCG a tímto kódem. */
#define PCG_VIEW_F_USED    0x02
/** @brief Příznak: znak se liší od předchozí kopie rovin. */
#define PCG_VIEW_F_CHANGED 0x04

/**
 * @brief Spočítá příznaky a počty použití všech 1024 znaků.
 *
 * Počítá se jen prvních @ref MZ1500_PCG_SCREEN_CELLS buněk VRAM (40 x 25), stejně jako
 * vykreslovač; buňka se započítá jen s bitem 3 v `vram_hi`.
 *
 * @param plane     Tři roviny; nesmí být NULL.
 * @param prev      Předchozí kopie rovin pro @ref PCG_VIEW_F_CHANGED; smí být NULL (pak se
 *                  příznak nenastaví nikde).
 * @param vram_code Dolních 8 bitů kódu PCG pro 1024 buněk (VRAM 0D400h); nesmí být NULL.
 * @param vram_hi   Bajty PCGHI pro 1024 buněk (VRAM 0DC00h): bity 7, 6 = bity 9, 8 kódu,
 *                  bit 3 = PCG povoleno; nesmí být NULL.
 * @param[out] flags     Příznaky PCG_VIEW_F_* pro každý kód; celé pole se přepíše.
 * @param[out] use_count Počet buněk obrazovky s daným kódem; celé pole se přepíše.
 */
void mz1500_pcg_view_scan(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                          const uint8_t prev[3][MZ1500_PCG_PLANE_SIZE],
                          const uint8_t vram_code[1024], const uint8_t vram_hi[1024],
                          uint8_t flags[MZ1500_PCG_CHARS], uint16_t use_count[MZ1500_PCG_CHARS]);

#ifdef __cplusplus
}
#endif

#endif /* MZ1500_PCG_VIEW_H */
