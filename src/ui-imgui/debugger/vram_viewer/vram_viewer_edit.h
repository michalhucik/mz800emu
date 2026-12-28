/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_edit.h
 * @brief Kreslení do obrázku otevřeného v okně VRAM Viewer (vnitřní rozhraní těla).
 *
 * Kreslí se jen do otevřeného obrázku (vram_viewer_doc.h), v pohledu Screen a v grafickém režimu. Stroj se
 * nemění. Zapisuje se do rovin zapnutých na liště okna (Planes). Tah, tvar, výplň i vložení je jeden krok undo.
 *
 * Klávesy: P bod, M výběr, B tužka, E guma, G výplň, U obdélník, L čára, I kapátko, X prohození barev,
 * 0 až 9 barva A (se Shift barva B), Ctrl+Z, Ctrl+Y (Ctrl+Shift+Z), Ctrl+C, Ctrl+V, Delete.
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#ifndef VRAM_VIEWER_EDIT_H
#define VRAM_VIEWER_EDIT_H

#include "libs/imgui/imgui.h"

#include "emulator/debugger/vram_view/vram_view.h"

/** @brief Nástroje v pořadí na liště. */
typedef enum en_VV_TOOL {
    VV_TOOL_POINT = 0, /**< výběr bodu pro kartu Pixel a nabídka bodu (jako bez kreslení) */
    VV_TOOL_SELECT,    /**< výběr obdélníku */
    VV_TOOL_PENCIL,    /**< tužka */
    VV_TOOL_ERASER,    /**< guma: kód 0 */
    VV_TOOL_FILL,      /**< výplň souvislé plochy téhož kódu */
    VV_TOOL_RECT,      /**< obdélník, se Shift vyplněný */
    VV_TOOL_LINE,      /**< čára */
    VV_TOOL_PICK,      /**< kapátko */
    VV_TOOL_COUNT      /**< počet nástrojů */
} en_VV_TOOL;

/** @brief Poloha obrazu na obrazovce pro převod myši a kreslení výběru. */
typedef struct st_VV_EDIT_MAP {
    ImVec2 o; /**< levý horní roh obrazu */
    float dx; /**< px obrazovky na bod dat vodorovně */
    float dy; /**< px obrazovky na bod dat svisle */
} st_VV_EDIT_MAP;

/** @brief Je zapnuté kreslení (otevřený obrázek, pohled Screen, grafický režim)? */
bool vv_edit_active(const st_VRAM_VIEW_OPTS *o);

/** @brief Bere si vybraný nástroj myš obrazu (jiný než Point)? */
bool vv_edit_takes_mouse(const st_VRAM_VIEW_OPTS *o);

/**
 * @brief Řada kreslicích nástrojů: nástroje, barvy A a B, způsob zápisu, schránka, vyplnění, undo.
 * @param snap Snímek obrázku. @param o Volby pohledu. @pre vv_edit_active().
 */
void vv_edit_toolbar(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o);

/** @brief Přepne režim obrázku krokem undo (vv_doc_set_mode()); při jiné šířce obrazu zruší výběr. */
void vv_edit_set_mode(int dmd);

/**
 * @brief Klávesy otevřeného obrázku; volat před kreslením obrazu. Při otevřeném dotazu, psaní nebo tahu nic.
 *
 * Undo a redo platí v každém pohledu a režimu obrázku, ostatní klávesy jen při vv_edit_active().
 *
 * @pre vv_doc_open().
 */
void vv_edit_keys(const st_VRAM_VIEW_OPTS *o);

/**
 * @brief Myš nad obrazem: začátek, průběh a konec tahu, tvaru nebo výběru.
 * @param o       Volby pohledu.
 * @param m       Poloha obrazu.
 * @param hovered Myš je nad obrazem.
 * @pre Hned za prvkem obrazu, který přijímá levé i pravé tlačítko; vv_edit_takes_mouse().
 */
void vv_edit_mouse(const st_VRAM_VIEW_OPTS *o, const st_VV_EDIT_MAP *m, bool hovered);

/** @brief Nakreslí obdélník výběru. */
void vv_edit_draw(ImDrawList *dl, const st_VV_EDIT_MAP *m);

/** @brief Ukončí rozdělaný tah, na který už myš nedosáhne (zavřené okno, jiný pohled). */
void vv_edit_finish(void);

/** @brief Jiný obrázek nebo režim: zruší výběr a rozdělaný tah. Barvy, nástroj a schránka zůstanou. */
void vv_edit_reset(void);

/** @brief Nápověda stavového řádku: co udělá myš s vybraným nástrojem (přeložený text). */
const char *vv_edit_hint(void);

/** @brief Vybere nástroj. */
void vv_edit_set_tool(int tool);

#ifdef MZTEST_HEADLESS
/** @brief [test] Výchozí stav včetně barev, nástroje a schránky. */
void vv_edit_test_reset(void);
#endif

#endif /* VRAM_VIEWER_EDIT_H */
