/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_query.h
 * @brief Dotazy nad kopií stavu PCG MZ-1500 pro nástroje MCP: volby, rozvržení a obrázek archu
 *        s rozsahem kódů, texty řádků mapy obrazovky, znak jako text a zpět, obraz mapy.
 *
 * Čisté jádro bez závislosti na emulátoru (jen `<stdint.h>`, `<stdbool.h>`, `<stddef.h>`
 * a moduly mz1500_pcg_view.h a mz1500_pcg_screen.h): nečte globály jádra, nealokuje a nemá
 * podmínky na `MZARCH`, takže se dá testovat jako STANDALONE i v testech přeložených pro
 * MZ-800. Stav stroje dodá volající jako kopii (@ref st_MZ1500_PCG_STATE); dispatch MCP ji
 * získá frontou příkazů a modul volá jen v pracovním vlákně MCP.
 *
 * Pravidla bodu a mapy jsou tatáž jako v okně PCG Editor (mz1500_pcg_view.h,
 * mz1500_pcg_screen.h): index bodu = bit roviny 1 + 2 * bit roviny 2 + 4 * bit roviny 3
 * (modrá, červená, zelená), levý bod znaku je bit 7, řádek y znaku `kód` leží v rovině na
 * offsetu `kód * 8 + y`.
 *
 * Texty kódů: kód znaku PCG třemi hex číslicemi velkými písmeny (`04C`), prázdné místo
 * nebo buňka bez PCG `---`; kód znaku textu a atribut dvěma hex číslicemi.
 *
 * @par Vlákna
 * Funkce nemají globální stav ani synchronizaci; jsou reentrantní a smí je volat kterékoli
 * vlákno nad daty, která mu patří. mz1500_pcg_query_screen_rgba() dostává pracovní paměť
 * (@ref st_MZ1500_PCG_QUERY_SCREEN_WORK) od volajícího (modul nic nealokuje).
 */

#ifndef MZ1500_PCG_QUERY_H
#define MZ1500_PCG_QUERY_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "mz1500_pcg_view.h"
#include "mz1500_pcg_screen.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Velikost kopie VRAM 0D000h až 0DFFFh v bajtech.
 *
 * Pořadí jako ve VRAM: 000h kód znaku textu, 400h dolních 8 bitů kódu PCG, 800h atribut,
 * 0C00h PCGHI (bity 7, 6 = bity 9, 8 kódu PCG, bit 3 = PCG v buňce povoleno).
 */
#define MZ1500_PCG_QUERY_VRAM_SIZE    4096u

/** @brief Počet bajtů jednoho znaku ve třech rovinách: 8 B modrá, 8 B červená, 8 B zelená (od horního řádku). */
#define MZ1500_PCG_QUERY_CHAR_BYTES   24u

/**
 * @brief Největší počet bodů obrázku, který nástroje MCP vrátí (8 388 608 = 8 Mi bodů).
 *
 * Mez volí volající (dispatch) před alokací obrázku; modul ji sám nekontroluje.
 */
#define MZ1500_PCG_QUERY_IMAGE_MAX_PX (8u * 1024u * 1024u)

/**
 * @brief Délka bufferu, do kterého se vejde řádek mapy obrazovky z mz1500_pcg_query_screen_row().
 *
 * 40 tokenů po nejvýš 3 znacích, 39 mezer a nula = 160.
 */
#define MZ1500_PCG_QUERY_ROW_TEXT_MAX 160u

/**
 * @brief Kopie stavu stroje pro dotazy (roviny PCG, VRAM, CG-ROM, paleta, port 0F0h, barvy displeje).
 *
 * Struktura je velká (asi 33 KB): volající ji drží na haldě nebo staticky, ne na zásobníku.
 * Vlastní ji volající; funkce modulu ji jen čtou.
 *
 * Invarianty: obsah je kopie z jednoho okamžiku podle toho, jak ho volající získal; modul nic
 * dalšího nepředpokládá. Položky `palette` a `dmd` mají význam jen v dolních bitech (barva 0 až 7,
 * bity 0 a 1 portu), vyšší bity modul odřízne.
 */
typedef struct st_MZ1500_PCG_STATE {
    uint8_t  plane[3][MZ1500_PCG_PLANE_SIZE];  /**< roviny PCG: 0 modrá, 1 červená, 2 zelená */
    uint8_t  vram[MZ1500_PCG_QUERY_VRAM_SIZE]; /**< VRAM 0D000h až 0DFFFh (pořadí viz @ref MZ1500_PCG_QUERY_VRAM_SIZE) */
    uint8_t  cgrom[MZ1500_CGROM_SIZE];         /**< CG-ROM, sada 2 od 800h */
    uint8_t  palette[8];                        /**< paleta 0F1h: položka i -> barva stroje 0 až 7 */
    uint8_t  dmd;                               /**< port 0F0h: bit 0 vrstva PCG, bit 1 priorita PCG nad textem */
    uint32_t color_rgb[16];                     /**< tabulka barev displeje, 16 položek 0x00RRGGBB */
} st_MZ1500_PCG_STATE;

/**
 * @brief Naplní zdroj mapy obrazovky ukazateli do kopie stavu.
 *
 * `vram_text` = `vram`, `vram_code` = `vram + 400h`, `vram_attr` = `vram + 800h`,
 * `vram_hi` = `vram + 0C00h`; roviny, CG-ROM, paleta a port 0F0h ze stavu.
 *
 * @param st  Stav; nesmí být NULL. Ukazatele ve zdroji platí, dokud žije @p st.
 * @param[out] out Zdroj mapy; nesmí být NULL. Přepíše se celý.
 */
void mz1500_pcg_query_screen_src(const st_MZ1500_PCG_STATE *st, st_PCG_SCREEN_SRC *out);

/**
 * @brief Volba pohledu archu z textu: `color`, `blue`, `red`, `green`.
 *
 * Jen přesně tyto texty malými písmeny.
 *
 * @param s Text; NULL = neznámý.
 * @param[out] out Pohled; nesmí být NULL. Při neúspěchu se nemění.
 * @return true = rozpoznáno; false = neznámý text nebo NULL.
 */
bool mz1500_pcg_query_view_from_str(const char *s, en_PCG_VIEW_PLANES *out);

/**
 * @brief Volba palety z textu: `machine` (paleta 0F1h), `identity` (index i barvou i).
 *
 * Jen přesně tyto texty malými písmeny.
 *
 * @param s Text; NULL = neznámý.
 * @param[out] out Volba; nesmí být NULL. Při neúspěchu se nemění.
 * @return true = rozpoznáno; false = neznámý text nebo NULL.
 */
bool mz1500_pcg_query_palette_from_str(const char *s, en_PCG_VIEW_PALETTE *out);

/**
 * @brief Vrstvy mapy obrazovky z textu: `all`, `pcg`, `text`.
 *
 * Jen přesně tyto texty malými písmeny.
 *
 * @param s Text; NULL = neznámý.
 * @param[out] out Vrstvy; nesmí být NULL. Při neúspěchu se nemění.
 * @return true = rozpoznáno; false = neznámý text nebo NULL.
 */
bool mz1500_pcg_query_layers_from_str(const char *s, en_PCG_SCREEN_LAYERS *out);

/**
 * @brief Rozvržení archu ze šířky a textového zápisu úseků (formát INI okna PCG Editor).
 *
 * Text čte mz1500_pcg_view_layout_from_text() (např. `000:1x1;100:2x2c;200:c2,2,16,1`), šířku
 * doplní a celek ověří mz1500_pcg_view_layout_valid() (šířka 2 až 128, blok nejvýš tak široký
 * jako arch). Výšku archu (nejvýš 512 řádků) nekontroluje; tu pozná až
 * mz1500_pcg_view_arrange_build().
 *
 * @param width    Šířka archu ve znacích.
 * @param sections Text úseků; NULL nebo prázdný = neplatné.
 * @param[out] out Rozvržení; nesmí být NULL. Při neúspěchu se nemění.
 * @return true = platné rozvržení zapsané do @p out; false = neplatný text nebo šířka.
 */
bool mz1500_pcg_query_layout(unsigned width, const char *sections, st_PCG_VIEW_LAYOUT *out);

/**
 * @brief Pravidlo bloku úseku jako token zápisu úseků: `1x1`, `2x2r`, `2x2c`, `c<W>,<H>,<sx>,<sy>`.
 *
 * Předvolby dají svůj token, @ref PCG_VIEW_GROUP_CUSTOM token `c` s desítkovými poli `gw`, `gh`,
 * `step_x`, `step_y` úseku (stejně jako mz1500_pcg_view_layout_to_text(), bez kódu `from`).
 * Neznámá hodnota `group` dá `1x1` (jako mz1500_pcg_view_section_rule()).
 *
 * @param s    Úsek; nesmí být NULL.
 * @param[out] out Text ukončený nulou; nesmí být NULL.
 * @param size Velikost @p out; 24 B stačí pro každý úsek v mezích modulu rozvržení.
 * @return true = zapsáno celé; false = @p size je 0 nebo buffer je malý (obsah @p out pak nemá
 *         význam).
 */
bool mz1500_pcg_query_rule_text(const st_PCG_VIEW_SECTION *s, char *out, size_t size);

/**
 * @brief Připraví úsek, nad kterým se počítá návrh pravidla pro rozsah kódů `first` až `last`.
 *
 * Okno PCG Editor počítá návrh vždy nad jedním úsekem; nástroj MCP dostane rozsah kódů, který
 * může zasahovat do více úseků. Aby výsledek byl totéž, co by dalo okno, rozsah se ořízne na
 * úsek, do kterého padne `first`: použitý poslední kód je menší z `last` a posledního kódu
 * toho úseku. Pak se zajistí hranice úseků na `first` a na `použitý poslední kód + 1`
 * (mz1500_pcg_view_layout_split_at(); nové úseky dostanou pravidlo úseku, ze kterého vznikly).
 * Úsek začínající `first` je úsek návrhu: návrh se spočítá pro kódy `first` až použitý poslední
 * kód (mz1500_pcg_view_suggest_rule()) a použije na tento úsek
 * (mz1500_pcg_view_layout_apply_suggest()) - přesně jako tlačítko návrhu okna nad ním.
 *
 * @param[in,out] l Platné rozvržení (aspoň jeden úsek, nejvýš @ref PCG_VIEW_MAX_SECTIONS,
 *                  vzestupné `from`); nesmí být NULL. Při neúspěchu se nemění.
 * @param first     První kód rozsahu 0 až 3FFh.
 * @param last      Poslední kód rozsahu (včetně), `first <= last <= 3FFh`.
 * @param[out] last_used Použitý poslední kód (`last`, nebo poslední kód úseku s `first`, když je
 *                  menší); nesmí být NULL. Při neúspěchu se nemění.
 * @param[out] section Index úseku návrhu (začíná přesně kódem `first`); nesmí být NULL. Při
 *                  neúspěchu se nemění.
 * @return true = připraveno; false = `first > last`, `last > 3FFh`, rozvržení bez úseků nebo
 *         s více než @ref PCG_VIEW_MAX_SECTIONS úseky, nebo by hranice daly víc než
 *         @ref PCG_VIEW_MAX_SECTIONS úseků.
 */
bool mz1500_pcg_query_suggest_section(st_PCG_VIEW_LAYOUT *l, unsigned first, unsigned last, unsigned *last_used,
                                      unsigned *section);

/**
 * @brief Obdélník pozic archu (nebo buněk obrazovky).
 *
 * Invarianty platného obdélníku: `cols >= 1`, `rows >= 1` a obdélník leží v archu (resp.
 * v obrazovce 40 x 25), jak to kontroluje funkce, která ho dostane.
 */
typedef struct st_MZ1500_PCG_QUERY_RECT {
    unsigned col;   /**< levý sloupec */
    unsigned row;   /**< horní řádek */
    unsigned cols;  /**< počet sloupců */
    unsigned rows;  /**< počet řádků */
} st_MZ1500_PCG_QUERY_RECT;

/**
 * @brief Nejmenší obdélník pozic archu, který obsahuje pozice všech kódů first až last (včetně).
 *
 * Obdélník může obsahovat i pozice jiných kódů a prázdná místa (např. rozsah, který v bloku
 * 2 x 2 nezačíná na jeho začátku).
 *
 * @param a     Sestavené rozvržení; NULL nebo prázdné sestavení = neúspěch.
 * @param first První kód rozsahu.
 * @param last  Poslední kód rozsahu (včetně), nejvýš 3FFh.
 * @param[out] out Obdélník; nesmí být NULL. Při neúspěchu se nemění.
 * @return true = zapsáno; false = prázdné sestavení, `first > last` nebo `last > 3FFh`.
 */
bool mz1500_pcg_query_sheet_rect(const st_PCG_VIEW_ARRANGE *a, unsigned first, unsigned last,
                                 st_MZ1500_PCG_QUERY_RECT *out);

/**
 * @brief Obrázek RGBA obdélníku archu jako mz1500_pcg_view_export_compose(), jen se znaky z rozsahu kódů.
 *
 * Nejdřív mz1500_pcg_view_export_compose() nad obdélníkem @p r (rozměr obrázku podle
 * mz1500_pcg_view_export_size(), těsné řádky, 4 B na bod); pak se plocha znaku každé pozice
 * s kódem mimo @p first až @p last vyplní jako prázdné místo: {0, 0, 0, 0} při @p transparent,
 * jinak {0, 0, 0, 255}. Čáry mřížky mezi pozicemi zůstanou (barva @ref PCG_VIEW_EXPORT_GRID_RGB).
 *
 * @param plane  Tři roviny; nesmí být NULL.
 * @param a      Sestavené rozvržení; nesmí být NULL.
 * @param r      Obdélník pozic archu; nesmí být NULL.
 * @param first  První kód, který se kreslí.
 * @param last   Poslední kód, který se kreslí (včetně).
 * @param planes Pohled.
 * @param colors Barvy indexů z mz1500_pcg_view_colors(); nesmí být NULL.
 * @param scale  Zvětšení 1 až @ref PCG_VIEW_EXPORT_SCALE_MAX.
 * @param grid   Mřížka mezi znaky (čára 1 bod).
 * @param transparent Průhledné body a prázdná místa s alfou 0 (jinak neprůhledná černá).
 * @param[out] dst Buffer obrázku podle mz1500_pcg_view_export_size(); nesmí být NULL.
 * @return false (nic se nezapíše) ve stejných případech jako mz1500_pcg_view_export_compose()
 *         (prázdné sestavení, obdélník přes arch nebo prázdný, `scale` mimo rozsah); jinak true.
 */
bool mz1500_pcg_query_sheet_compose(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_VIEW_ARRANGE *a,
                                    const st_MZ1500_PCG_QUERY_RECT *r, unsigned first, unsigned last,
                                    en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4],
                                    unsigned scale, bool grid, bool transparent, uint8_t *dst);

/**
 * @brief Řádek kódů obdélníku archu jako text.
 *
 * Pro každou pozici řádku `r->row + row_in_rect` (sloupce `r->col` až `r->col + r->cols - 1`)
 * token `%03X` (kód v @p first až @p last) nebo `---` (prázdné místo nebo kód mimo rozsah);
 * tokeny oddělené jednou mezerou, bez mezery na konci.
 *
 * @param a     Sestavené rozvržení; nesmí být NULL.
 * @param r     Obdélník; nesmí být NULL.
 * @param row_in_rect Řádek v obdélníku (0 až `r->rows - 1`); jiný dá prázdný text.
 * @param first První kód rozsahu.
 * @param last  Poslední kód rozsahu (včetně).
 * @param[out] out Text; smí být NULL jen při @p size 0. Při @p size > 0 se vždy ukončí nulou
 *                 (při malém bufferu zkrácený).
 * @param size  Velikost @p out.
 * @return Délka celého textu bez nuly (jako snprintf, i když se zkrátil); 0 pro řádek mimo
 *         obdélník nebo prázdný obdélník.
 */
size_t mz1500_pcg_query_code_row(const st_PCG_VIEW_ARRANGE *a, const st_MZ1500_PCG_QUERY_RECT *r,
                                 unsigned row_in_rect, unsigned first, unsigned last, char *out, size_t size);

/**
 * @brief Znak jako text: 16 hex číslic velkými písmeny na rovinu (8 bajtů od horního řádku).
 *
 * @param plane Tři roviny; nesmí být NULL.
 * @param code  Kód znaku; vyšší bity se odříznou maskou 3FFh.
 * @param[out] blue  Rovina 1 (modrá), 16 číslic a nula; nesmí být NULL.
 * @param[out] red   Rovina 2 (červená); nesmí být NULL.
 * @param[out] green Rovina 3 (zelená); nesmí být NULL.
 */
void mz1500_pcg_query_char_hex(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code,
                               char blue[17], char red[17], char green[17]);

/**
 * @brief Znak jako 8 řádků po 8 číslicích `0` až `7` (index bodu, první znak řádku = levý bod).
 *
 * @param plane Tři roviny; nesmí být NULL.
 * @param code  Kód znaku; vyšší bity se odříznou maskou 3FFh.
 * @param[out] rows Řádky od horního, každý 8 číslic a nula; nesmí být NULL.
 */
void mz1500_pcg_query_char_pixels(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code, char rows[8][9]);

/**
 * @brief Obrácený převod mz1500_pcg_query_char_pixels(): 8 řádků číslic -> 24 bajtů znaku.
 *
 * Výstup v pořadí @ref MZ1500_PCG_QUERY_CHAR_BYTES (8 B modrá, 8 B červená, 8 B zelená, každá
 * od horního řádku; bit 7 bajtu = levý bod; index bodu i dá bit 0 do modré, bit 1 do červené,
 * bit 2 do zelené).
 *
 * @param rows Osm řádků; NULL nebo kterýkoli řádek NULL = chyba. Každý řádek přesně 8 znaků
 *             `0` až `7`.
 * @param[out] out 24 bajtů; nesmí být NULL. Při chybě se nemění.
 * @return true = převedeno; false = NULL, řádek jiné délky nebo jiný znak.
 */
bool mz1500_pcg_query_char_from_pixels(const char *const rows[8], uint8_t out[MZ1500_PCG_QUERY_CHAR_BYTES]);

/**
 * @brief Obrácený převod mz1500_pcg_query_char_hex(): tři roviny hex -> 24 bajtů znaku.
 *
 * Každá rovina přesně 16 hex číslic (`0`-`9`, `A`-`F`, `a`-`f`), 8 bajtů od horního řádku;
 * výstup v pořadí @ref MZ1500_PCG_QUERY_CHAR_BYTES.
 *
 * @param blue  Rovina 1 (modrá); NULL = chyba.
 * @param red   Rovina 2 (červená); NULL = chyba.
 * @param green Rovina 3 (zelená); NULL = chyba.
 * @param[out] out 24 bajtů; nesmí být NULL. Při chybě se nemění.
 * @return true = převedeno; false = NULL, jiná délka nebo jiný znak.
 */
bool mz1500_pcg_query_char_from_hex(const char *blue, const char *red, const char *green,
                                    uint8_t out[MZ1500_PCG_QUERY_CHAR_BYTES]);

/** @brief Co ukazuje řádek mapy obrazovky z mz1500_pcg_query_screen_row(). */
typedef enum en_MZ1500_PCG_QUERY_GRID {
    MZ1500_PCG_QUERY_GRID_PCG = 0,  /**< `%03X` kód PCG buňky s bitem 3 bajtu na 0DC00h, jinak `---` */
    MZ1500_PCG_QUERY_GRID_TEXT,     /**< `%02X` kód znaku CG-ROM (0D000h + buňka) */
    MZ1500_PCG_QUERY_GRID_ATTR      /**< `%02X` atribut (0D800h + buňka) */
} en_MZ1500_PCG_QUERY_GRID;

/**
 * @brief Řádek mapy obrazovky jako text.
 *
 * Buňky řádku @p row, sloupce @p col0 až `col0 + cols - 1`; tokeny podle @p kind oddělené jednou
 * mezerou, bez mezery na konci.
 *
 * @param src  Zdroj mapy; nesmí být NULL (čtou se jen pole VRAM).
 * @param kind Co řádek ukazuje.
 * @param row  Řádek obrazovky 0 až 24.
 * @param col0 První sloupec.
 * @param cols Počet sloupců (aspoň 1, `col0 + cols <= 40`).
 * @param[out] out Text; smí být NULL jen při @p size 0. Při @p size > 0 se vždy ukončí nulou
 *                 (při malém bufferu zkrácený); @ref MZ1500_PCG_QUERY_ROW_TEXT_MAX stačí vždy.
 * @param size Velikost @p out.
 * @return Délka celého textu bez nuly (jako snprintf); 0 a prázdný text, když řádek nebo
 *         sloupce leží mimo obrazovku, `cols` je 0 nebo @p kind je neznámá hodnota.
 */
size_t mz1500_pcg_query_screen_row(const st_PCG_SCREEN_SRC *src, en_MZ1500_PCG_QUERY_GRID kind, unsigned row,
                                   unsigned col0, unsigned cols, char *out, size_t size);

/**
 * @brief Kód PCG každé z prvních 1000 buněk obrazovky, nebo -1, když buňka nemá PCG povolené.
 *
 * Kód a povolení buňky dává mz1500_pcg_screen_cell() (jediné místo, kde se kód skládá z bajtů
 * na 0D400h a 0DC00h; totéž používá mz1500_pcg_query_screen_row()); buňka bez bitu 3 bajtu na
 * 0DC00h dá -1.
 *
 * @param src Zdroj mapy; nesmí být NULL (čtou se jen pole VRAM).
 * @param[out] code Kód 0 až 3FFh, nebo -1, pro buňky 0 až 999; nesmí být NULL. Přepíše se celé.
 */
void mz1500_pcg_query_cell_codes(const st_PCG_SCREEN_SRC *src, int code[MZ1500_PCG_SCREEN_CELLS]);

/**
 * @brief Pracovní paměť obrazu mapy (asi 313 KB): mapa barev stroje a RGBA celé obrazovky.
 *
 * Vlastní ji volající (na haldě nebo staticky, ne na zásobníku); mz1500_pcg_query_screen_rgba()
 * ji jen přepíše a smí se po návratu uvolnit nebo použít znovu. Obsah před voláním nemá význam.
 */
typedef struct st_MZ1500_PCG_QUERY_SCREEN_WORK {
    uint8_t map[MZ1500_SCREEN_H][MZ1500_SCREEN_W];       /**< mapa barev stroje (mz1500_pcg_screen_render()) */
    uint8_t rgba[MZ1500_SCREEN_H * MZ1500_SCREEN_W * 4u]; /**< celá mapa jako RGBA (mz1500_pcg_screen_to_rgba()), těsné řádky */
} st_MZ1500_PCG_QUERY_SCREEN_WORK;

/**
 * @brief Obraz mapy obrazovky RGBA pro obdélník buněk.
 *
 * Mapu celé obrazovky složí mz1500_pcg_screen_render() (vrstvy a paleta jako v okně PCG
 * Editor) do `work->map` a mz1500_pcg_screen_to_rgba() ji převede na RGBA do `work->rgba`
 * (jediný převod barev stroje na RGBA, týž jako u okna); pracovní paměť dodá volající (modul
 * nealokuje a funkce zůstává reentrantní, pokud vlákna nesdílejí @p work ani @p dst).
 * Do @p dst se zapíší jen buňky obdélníku @p r, každý bod mapy jako čtverec @p scale x @p scale.
 * Barva stroje c dá `color_rgb[mz1500_pcg_view_color_to_igrb(c)]` s alfou 255;
 * @ref PCG_SCREEN_TRANSPARENT (jen vrstva PCG; mz1500_pcg_screen_to_rgba() mu dá alfu 0) dá
 * {0, 0, 0, 0} při @p transparent, jinak {0, 0, 0, 255}.
 *
 * Rozměr obrázku: (`cols` * 8 * scale) x (`rows` * 8 * scale) bodů, těsné řádky, 4 B na bod.
 *
 * @param src       Zdroj mapy; nesmí být NULL, ukazatele uvnitř také ne.
 * @param layers    Vrstvy.
 * @param pal_mode  Volba palety.
 * @param color_rgb Tabulka barev displeje, 16 položek 0x00RRGGBB; nesmí být NULL.
 * @param r         Obdélník v buňkách obrazovky; nesmí být NULL.
 * @param scale     Zvětšení 1 až 8.
 * @param transparent Průhledné body vrstvy PCG s alfou 0 (jinak neprůhledná černá).
 * @param[out] work Pracovní paměť; nesmí být NULL. Po úspěchu nese mapu barev stroje celé
 *                  obrazovky (`map`) a její RGBA (`rgba`).
 * @param[out] dst  Buffer obrázku; nesmí být NULL.
 * @return true = zapsáno; false (nezapíše se nic do @p dst ani do @p work), když obdélník je
 *         prázdný nebo přesahuje 40 x 25, nebo @p scale je mimo 1 až 8.
 */
bool mz1500_pcg_query_screen_rgba(const st_PCG_SCREEN_SRC *src, en_PCG_SCREEN_LAYERS layers,
                                  en_PCG_VIEW_PALETTE pal_mode, const uint32_t color_rgb[16],
                                  const st_MZ1500_PCG_QUERY_RECT *r, unsigned scale, bool transparent,
                                  st_MZ1500_PCG_QUERY_SCREEN_WORK *work, uint8_t *dst);

#ifdef __cplusplus
}
#endif

#endif /* MZ1500_PCG_QUERY_H */
