/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_view.h
 * @brief Tělo okna VRAM Viewer: obraz kreslí jen ze snímku stavu; barevné registry stroje čte a zapisuje
 *        přes vram_viewer_window.h (pruh palety); soubory a načtení rovin má vram_viewer_files.h.
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#ifndef VRAM_VIEWER_VIEW_H
#define VRAM_VIEWER_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "emulator/debugger/vram_view/vram_view.h"
#ifdef MZTEST_HEADLESS
#include "libs/imgui/imgui.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Volba zvětšení "podle okna" (celé; když se obraz nevejde ani 1:1, 0,5 nebo méně). */
#define VRAM_VIEWER_ZOOM_FIT 0
/** @brief Největší pevné zvětšení. */
#define VRAM_VIEWER_ZOOM_MAX 8

/** @brief Mřížka nad obrazem. */
typedef enum en_VRAM_VIEWER_GRID {
    VRAM_VIEWER_GRID_OFF = 0, /**< bez mřížky */
    VRAM_VIEWER_GRID_CELLS,   /**< buňky 8 x 8 bodů (svislé čáry = hranice bajtů) */
    VRAM_VIEWER_GRID_PIXELS   /**< každý bod (od 4 bodů obrazovky na bod) a buňky */
} en_VRAM_VIEWER_GRID;

/** @brief Volby okna; hodnoty mimo rozsah tělo při kreslení opraví. */
typedef struct st_VRAM_VIEWER_OPTS {
    st_VRAM_VIEW_OPTS view; /**< pohled a přepsání hodnot stroje */
    int border;             /**< border čekající na zápis do stroje 0..15, -1 = podle stroje (neukládá se) */
    int zoom;               /**< @ref VRAM_VIEWER_ZOOM_FIT, nebo 1 až @ref VRAM_VIEWER_ZOOM_MAX */
    int grid;               /**< en_VRAM_VIEWER_GRID */
} st_VRAM_VIEWER_OPTS;

/**
 * @brief Nakreslí okno ze snímku.
 * @param snap   Snímek; nesmí být NULL. Platí jen po dobu volání.
 * @param p_open Příznak otevření; nesmí být NULL.
 */
void vram_viewer_view_render(const st_VRAM_VIEW_SNAP *snap, bool *p_open);

/** @brief Volby okna (vlastní je tělo; adresa platí po celý běh). */
st_VRAM_VIEWER_OPTS *vram_viewer_view_opts(void);

/** @brief Je pohled zmrazený? Zavření okna zmrazení ruší. */
bool vram_viewer_view_frozen(void);

/** @brief Uvolní texturu, zruší zmrazení, výběr bodu a přepsání hodnot stroje (zavření okna). */
void vram_viewer_view_release(void);

#ifdef MZTEST_HEADLESS
/** @brief Stav posledního kreslení pro testy. */
typedef struct st_VRAM_VIEWER_TEST {
    int notice;               /**< pruh: 0 žádný, 1 bez rozšíření VRAM, 2 režim bez rámců, 3 DMD 0Ch až 0Fh,
                               *   4 stroj v režimu MZ-700, 5 DMD 07h přepíše sousední položku, 6 jediná barva, 7 otevřený obrázek (ne při kreslení) */
    float zoom;               /**< skutečné zvětšení (celé, 0,5 nebo menší), 0 = obraz se nekreslil */
    ImVec4 tile_rect[VRAM_VIEW_TILES_MAX]; /**< obdélníky dlaždic na obrazovce (x, y, x konce, y konce) */
    bool sel_visible;         /**< obrys vybraného bodu je celý ve výřezu */
    st_VRAM_VIEW_LAYOUT layout; /**< rozvržení obrazu */
    bool have_pixel;          /**< karta PIXEL má bod */
    st_VRAM_VIEW_PIXEL pixel; /**< bod karty PIXEL */
    int img_x, img_y;         /**< bod karty PIXEL v souřadnicích obrazu */
    unsigned renders;         /**< počet složení obrazu od resetu */
    char status_msg[256];     /**< zpráva vlevo ve stavovém řádku, prázdná = žádná */
    int strip_rows;           /**< řady pruhu palety, 0 = pruh se nekreslil */
    unsigned pal_diff;        /**< rozdíly palety proti stroji (vram_view_palette_diff()) */
    char status_mid[96];      /**< prostřední text stavového řádku */
    ImVec2 beam;              /**< značka paprsku na obrazovce, -1 = nekreslí se */
} st_VRAM_VIEWER_TEST;

/** @brief Stav posledního kreslení. */
const st_VRAM_VIEWER_TEST *vram_viewer_view_test_state(void);
/** @brief Barvy IGRB obrazu z posledního složení (`layout.w * layout.h` bajtů). */
const uint8_t *vram_viewer_view_test_image(void);
/** @brief Vrátí tělo do výchozího stavu. */
void vram_viewer_view_test_reset(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* VRAM_VIEWER_VIEW_H */
