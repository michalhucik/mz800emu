/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_view.h
 * @brief Pohledy na VRAM MZ-800 ze snímku stavu: skládání obrazu a údaje o bodu (okno VRAM Viewer).
 *
 * Čistý modul bez UI a bez globálního stavu emulátoru. Vstupem je snímek
 * (@ref st_VRAM_VIEW_SNAP: čtyři roviny a registry GDG) a volby pohledu
 * (@ref st_VRAM_VIEW_OPTS), které mohou hodnoty stroje přepsat (režim, scroll).
 * Výstupem je obraz v kódech barev IGRB složený z dlaždic a údaje o bodu.
 *
 * Grafické režimy (DMD 00h až 07h) kreslí knihovna `vram_sim` (shodu
 * s emulátorem hlídá její test), text režimu MZ-700 (DMD 08h až 0Fh) modul
 * `cg_screen`. Obraz je ustálený stav jednoho okamžiku: změny registrů
 * uprostřed snímku neukáže.
 *
 * @par Vlákna
 * Funkce nemají stav; smí je volat kterékoli vlákno nad daty, která mu patří.
 */

#ifndef VRAM_VIEW_H
#define VRAM_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "libs/vram_sim/vram_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Mezera mezi dlaždicemi v bodech obrazu. */
#define VRAM_VIEW_GAP 8
/** @brief Největší počet dlaždic obrazu (pohled Planes). */
#define VRAM_VIEW_TILES_MAX 4
/** @brief Nejmenší šířka pohledu Raw v bajtech. */
#define VRAM_VIEW_RAW_WIDTH_MIN 8
/** @brief Největší šířka pohledu Raw v bajtech. */
#define VRAM_VIEW_RAW_WIDTH_MAX 128
/** @brief Kapacita obrazu v bodech; stačí pro každý pohled (největší je Planes, 648 x 408). */
#define VRAM_VIEW_PIXELS_MAX (648 * 408)
/** @brief Hodnota bodu obrazu, na kterém žádná data nejsou (mezera, konec posledního řádku Raw). */
#define VRAM_VIEW_NO_DATA 16
/** @brief Hodnota @ref st_VRAM_VIEW_OPTS::dmd "dmd": režim podle stroje. */
#define VRAM_VIEW_DMD_MACHINE (-1)

/** @brief Druh pohledu. */
typedef enum en_VRAM_VIEW_KIND {
    VRAM_VIEW_SCREEN = 0, /**< obrazovka ve zvoleném režimu */
    VRAM_VIEW_FRAMES,     /**< rámce A a B téhož režimu pod sebou; režim bez rámců = jako Screen */
    VRAM_VIEW_PLANES,     /**< čtyři roviny 2 x 2, každá jednobarevně 320 x 200, bez scrollu */
    VRAM_VIEW_RAW,        /**< celá rovina (8192 bajtů) se zvolenou šířkou řádku, bez scrollu */
    VRAM_VIEW_KIND_COUNT  /**< počet pohledů */
} en_VRAM_VIEW_KIND;

/** @brief Který HW scroll pohled použije. */
typedef enum en_VRAM_VIEW_SCROLL {
    VRAM_VIEW_SCROLL_MACHINE = 0, /**< registry stroje */
    VRAM_VIEW_SCROLL_OFF          /**< bez posunu (bajty tak, jak leží v rovině) */
} en_VRAM_VIEW_SCROLL;

/** @brief Paleta pohledu Screen a Frames v grafickém režimu. */
typedef enum en_VRAM_VIEW_PALETTE {
    VRAM_VIEW_PAL_MACHINE = 0, /**< registry stroje */
    VRAM_VIEW_PAL_CUSTOM,      /**< vlastní hodnoty (st_VRAM_VIEW_OPTS::custom_plt a custom_palgrp) */
    VRAM_VIEW_PAL_IDENTITY,    /**< barva IGRB = kód bodu */
    VRAM_VIEW_PAL_BASIC,       /**< výchozí paleta BASICu 1Z-016 podle počtu barev režimu */
    VRAM_VIEW_PAL_GRAY,        /**< stupně šedi podle kódu; obraz nese kódy, šedi dává vram_view_colors() */
    VRAM_VIEW_PAL_COUNT        /**< počet palet */
} en_VRAM_VIEW_PALETTE;

/**
 * @brief Snímek stavu stroje.
 *
 * Invarianty: `valid == false` znamená, že ostatní členy nemají význam. Roviny III a IV
 * nesou bez rozšíření VRAM (`has_exvram == 0`) samé 0FFh, stejně jako je čte GDG.
 */
typedef struct st_VRAM_VIEW_SNAP {
    bool valid;                                /**< snímek je naplněný */
    uint8_t plane[4][VRAM_SIM_PLANE_SIZE];     /**< roviny I až IV */
    uint8_t has_exvram;                        /**< 1 = rozšíření VRAM (roviny III a IV) je osazené */
    uint8_t dmd;                               /**< registr DMD 0..15 */
    st_VRAM_SIM_PALETTE palette;               /**< PLT0 až PLT3 a PALGRP */
    uint8_t border;                            /**< barva borderu IGRB */
    uint16_t scroll_sof;                       /**< posun scrollu v bajtech roviny */
    uint16_t scroll_sw;                        /**< šířka okna scrollu v bajtech roviny */
    uint16_t scroll_ssa;                       /**< začátek okna scrollu v bajtech roviny */
    uint16_t scroll_sea;                       /**< konec okna scrollu v bajtech roviny */
    uint8_t scroll_enabled;                    /**< 1 = scroll stroje posouvá */
    uint8_t wf_plane;                          /**< WF: maska rovin zápisu */
    uint8_t wf_mode;                           /**< WF: režim zápisu (en_VRAM_SIM_WF_MODE) */
    uint8_t rf_plane;                          /**< RF: maska rovin čtení */
    uint8_t rf_search;                         /**< RF: 1 = čtení porovnává barvu */
    uint8_t wfrf_vbank;                        /**< rámec přístupu CPU: 0 = A, 1 = B */
    uint16_t text_row_off[25];                 /**< offset první buňky řádků textu režimu MZ-700 (0 až 3FFh) */
    uint32_t color_rgb[16];                    /**< barvy displeje 0xRRGGBB podle IGRB */
    uint8_t beam_known;                        /**< 1 = `beam_x` a `beam_y` platí; plní jen okno a jen při pauze emulace */
    int beam_x;                                /**< sloupec paprsku od levého okraje obrazu v bodech režimu 640; mimo 0 až 639 border nebo zatemnění */
    int beam_y;                                /**< řádek paprsku od horního okraje obrazu; mimo 0 až 199 border nebo zatemnění */
} st_VRAM_VIEW_SNAP;

/**
 * @brief Volby pohledu.
 *
 * Typ `int` kvůli přímému napojení na INI a prvky UI. Hodnoty mimo rozsah opraví vram_view_opts_sanitize().
 */
typedef struct st_VRAM_VIEW_OPTS {
    int kind;       /**< en_VRAM_VIEW_KIND */
    int dmd;        /**< @ref VRAM_VIEW_DMD_MACHINE, nebo režim 0..15 místo režimu stroje */
    int scroll;     /**< en_VRAM_VIEW_SCROLL (Screen a Frames) */
    int plane_mask; /**< bity 0..3 = kreslené roviny I..IV (Screen a Frames v grafickém režimu) */
    int palette;    /**< en_VRAM_VIEW_PALETTE (Screen a Frames v grafickém režimu) */
    int custom_plt[4]; /**< vlastní paleta: barvy PLT0 až PLT3 (0..15) */
    int custom_palgrp; /**< vlastní paleta: PALGRP (0..3) */
    int raw_plane;  /**< rovina pohledu Raw 0..3 */
    int raw_width;  /**< šířka řádku pohledu Raw v bajtech */
} st_VRAM_VIEW_OPTS;

/**
 * @brief Dlaždice obrazu.
 *
 * Bod dat (x, y) zabírá v obraze `x_scale` bodů vodorovně od `x0 + x * x_scale` na řádku `y0 + y`.
 */
typedef struct st_VRAM_VIEW_TILE {
    int x0, y0;  /**< levý horní roh v obraze */
    int w, h;    /**< rozměr v bodech dat */
    int x_scale; /**< bodů obrazu na bod dat (2 u režimů 320x200 pohledů Screen a Frames) */
    int dmd;     /**< režim dlaždice 0..15; -1 = dlaždice ukazuje rovinu `plane` */
    int plane;   /**< rovina 0..3; -1 = dlaždice ukazuje režim `dmd` */
} st_VRAM_VIEW_TILE;

/**
 * @brief Rozvržení obrazu.
 *
 * Invariant: `w * h <= VRAM_VIEW_PIXELS_MAX`; dlaždice se nepřekrývají a leží v obraze.
 */
typedef struct st_VRAM_VIEW_LAYOUT {
    int w, h;                                   /**< rozměr obrazu v bodech */
    int y_aspect;                               /**< výška bodu obrazu v násobcích šířky (2 u Screen a Frames) */
    int tiles;                                  /**< počet dlaždic */
    st_VRAM_VIEW_TILE tile[VRAM_VIEW_TILES_MAX]; /**< dlaždice */
} st_VRAM_VIEW_LAYOUT;

/** @brief Bajt, ze kterého bod čerpá. */
typedef struct st_VRAM_VIEW_BYTE {
    int plane;       /**< rovina 0..3 */
    uint16_t offset; /**< offset v rovině */
    uint8_t bit;     /**< bit bodu v bajtu, 0 = nejlevější */
    uint8_t value;   /**< hodnota bajtu */
    int cpu_addr;    /**< adresa CPU bajtu v režimu dlaždice při současném WF/RF rámci, -1 = neurčuje se */
} st_VRAM_VIEW_BYTE;

/**
 * @brief Údaje o bodu obrazu.
 *
 * Invariant: `cell_col >= 0` právě u bodu textu režimu MZ-700; pak `code == -1`, `n == 2`
 * a `byte[0]` je kód znaku, `byte[1]` atribut (`bit` nemá význam).
 */
typedef struct st_VRAM_VIEW_PIXEL {
    int tile;                                      /**< index dlaždice */
    int x, y;                                      /**< bod v souřadnicích dlaždice (body dat) */
    int code;                                      /**< kód bodu (bity rovin; u roviny 0 nebo 1), -1 u textu */
    int palette_entry;                             /**< položka palety 0..3, -1 = barva není z palety */
    int igrb;                                      /**< barva bodu 0..15 */
    int cell_col, cell_row;                        /**< buňka textu, jinak -1 */
    int n;                                         /**< počet bajtů */
    st_VRAM_VIEW_BYTE byte[VRAM_SIM_MAX_PIXEL_LOCATIONS]; /**< bajty bodu v pořadí bitů kódu */
} st_VRAM_VIEW_PIXEL;

/**
 * @brief Výchozí volby: Screen podle stroje, všechny roviny, Raw roviny I po 40 bajtech.
 * @param[out] o Volby; nesmí být NULL.
 */
void vram_view_opts_default(st_VRAM_VIEW_OPTS *o);

/**
 * @brief Opraví volby mimo rozsah (hodnota mimo rozsah -> výchozí, šířka Raw na nejbližší mez).
 * @param o Volby; nesmí být NULL.
 */
void vram_view_opts_sanitize(st_VRAM_VIEW_OPTS *o);

/**
 * @brief Řídí se pohled celý strojem (režim, scroll, paleta i všechny roviny)?
 * @param o Volby; nesmí být NULL.
 * @return true = nic z obrazu stroje není přepsané.
 */
bool vram_view_follows_machine(const st_VRAM_VIEW_OPTS *o);

/**
 * @brief Zruší přepsání režimu, scrollu, palety a rovin; hodnoty vlastní palety zůstanou.
 * @param o Volby; nesmí být NULL.
 * @post vram_view_follows_machine() vrací true.
 */
void vram_view_follow_machine(st_VRAM_VIEW_OPTS *o);

/** @brief Režim pohledu: přepsaný z voleb, jinak režim stroje (0..15). */
int vram_view_dmd(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o);

/** @brief Kolik kódů barev má grafický režim: 2, 4 nebo 16. */
int vram_view_mode_codes(int dmd);

/**
 * @brief Paleta, kterou pohled v grafickém režimu použije.
 *
 * V režimu se 16 barvami mají Identity, BASIC a šedá PALGRP stroje a v položkách čísla kódů jeho
 * skupiny. Obraz těchto tří palet se 16 barvami jde mimo položky přímo podle kódu: v DMD 03h vede
 * celá skupina PALGRP přes jedinou položku a syrový kód by z palety nevyšel.
 *
 * @param s   Platný snímek; nesmí být NULL.
 * @param o   Opravené volby; nesmí být NULL.
 * @param dmd Grafický režim 0..7.
 * @param[out] pal Paleta; nesmí být NULL.
 */
void vram_view_palette(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, int dmd, st_VRAM_SIM_PALETTE *pal);

/** @brief Bit PALGRP v masce z vram_view_palette_diff() (bity 0 až 3 jsou PLT0 až PLT3). */
#define VRAM_VIEW_DIFF_PALGRP 0x10u

/**
 * @brief Položky PLT0 až PLT3, přes které jde aspoň jeden kód grafického režimu.
 * @param dmd    Grafický režim 0..7.
 * @param palgrp PALGRP 0..3.
 * @return Bity 0 až 3. DMD 04h a 05h: PLT0 a PLT1; 07h: PLT0 a PLT3; 03h: jediná položka podle PALGRP.
 */
unsigned vram_view_palette_used(int dmd, int palgrp);

/**
 * @brief Které registry stroje by zápis palety pohledu změnil.
 *
 * Porovnávají se jen položky, které režim pohledu používá, a PALGRP jen v režimu se 16 barvami.
 *
 * @param pal      Paleta pohledu; nesmí být NULL.
 * @param dmd      Grafický režim pohledu 0..7.
 * @param live     Paleta stroje; nesmí být NULL.
 * @param live_dmd Režim stroje 0..15.
 * @return Bity 0 až 3 = PLT0 až PLT3, @ref VRAM_VIEW_DIFF_PALGRP. V režimu stroje MZ-700 vždy 0
 *         (návrat z tohoto režimu registry přepíše, zápis by nevydržel).
 */
unsigned vram_view_palette_diff(const st_VRAM_SIM_PALETTE *pal, int dmd, const st_VRAM_SIM_PALETTE *live, int live_dmd);

/**
 * @brief Barvy 0xRRGGBB pro hodnoty 0..15 obrazu z vram_view_render().
 *
 * Barvy displeje ze snímku; jen u palety VRAM_VIEW_PAL_GRAY v pohledu Screen nebo Frames
 * v grafickém režimu stupně šedi od černé (kód 0) po bílou (nejvyšší kód režimu).
 *
 * @param s Platný snímek; nesmí být NULL.
 * @param o Opravené volby; nesmí být NULL.
 * @param[out] rgb 16 barev; nesmí být NULL.
 */
void vram_view_colors(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, uint32_t rgb[16]);

/**
 * @brief Má režim dva rámce A a B?
 * @param dmd Režim 0..15.
 * @return true pro 00h, 01h, 04h a 05h.
 */
bool vram_view_mode_has_frames(int dmd);

/**
 * @brief Roviny, které zvolený pohled opravdu čte (maska bitů 0..3).
 *
 * Text režimu MZ-700 čte rovinu I. U Screen a Frames po masce `plane_mask`.
 */
unsigned vram_view_planes_used(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o);

/**
 * @brief Spočítá rozvržení obrazu.
 * @param s Snímek (čte se jen `dmd`); nesmí být NULL.
 * @param o Opravené volby; nesmí být NULL.
 * @param[out] l Rozvržení; nesmí být NULL.
 */
void vram_view_layout(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, st_VRAM_VIEW_LAYOUT *l);

/**
 * @brief Vykreslí obraz v kódech barev IGRB (0..15, @ref VRAM_VIEW_NO_DATA = bez dat).
 *
 * Roviny v pohledech Planes a Raw jsou bílou (15) na černé (0).
 *
 * @param s   Platný snímek; nesmí být NULL.
 * @param o   Opravené volby; nesmí být NULL.
 * @param l   Rozvržení z vram_view_layout() pro tytéž @p s a @p o.
 * @param out Aspoň `l->w * l->h` bajtů, řádky těsně za sebou.
 */
void vram_view_render(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, uint8_t *out);

/**
 * @brief Převede obraz z vram_view_render() na body RGBA pro soubor PNG.
 *
 * Bod obrazu zabere `scale` x `scale * l->y_aspect` bodů výstupu. Body bez dat jsou průhledné (samé nuly).
 *
 * @param l     Rozvržení obrazu; nesmí být NULL.
 * @param img   Obraz `l->w * l->h` bajtů z vram_view_render().
 * @param rgb   Barvy 0xRRGGBB z vram_view_colors().
 * @param scale Zvětšení, aspoň 1.
 * @param[out] out Aspoň `l->w * scale * l->h * l->y_aspect * scale * 4` bajtů v pořadí R, G, B, A, řádky těsně za sebou.
 */
void vram_view_rgba(const st_VRAM_VIEW_LAYOUT *l, const uint8_t *img, const uint32_t rgb[16], int scale, uint8_t *out);

/**
 * @brief Údaje o bodu obrazu.
 * @param s Platný snímek; nesmí být NULL.
 * @param o Opravené volby; nesmí být NULL.
 * @param l Rozvržení pro tytéž @p s a @p o.
 * @param x,y Bod obrazu (ne dlaždice).
 * @param[out] px Údaje; při neúspěchu beze změny. Nesmí být NULL.
 * @return true = na bodu leží data; false = mezera, mimo obraz nebo za koncem roviny.
 */
bool vram_view_pixel(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, int x, int y,
                     st_VRAM_VIEW_PIXEL *px);

#ifdef __cplusplus
}
#endif

#endif /* VRAM_VIEW_H */
