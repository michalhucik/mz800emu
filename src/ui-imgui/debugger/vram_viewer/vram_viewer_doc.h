/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_doc.h
 * @brief Obrázek otevřený v okně VRAM Viewer místo VRAM stroje (vnitřní rozhraní těla).
 *
 * Obrázek vznikne ze souboru .mzvram nebo převodem PNG. Dokud je otevřený, kreslí okno jeho snímek;
 * stroj se změní až zápisem na tlačítko Write to machine. Zavření okna obrázek nezahodí.
 *
 * Každá změna (režim, paleta, border, převod, kreslení) je jeden krok undo s celým obrázkem, nejvýš
 * @ref VV_DOC_UNDO_MAX kroků. Kreslení do obrázku z PNG ukončí nový převod zdroje; undo ho vrátí.
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#ifndef VRAM_VIEWER_DOC_H
#define VRAM_VIEWER_DOC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "emulator/debugger/vram_view/vram_pic.h"
#include "emulator/debugger/vram_view/vram_view.h"

/** @brief Nejvíc kroků undo; krok má přes 32 KB, dohromady tedy asi 8 MB. */
#define VV_DOC_UNDO_MAX 256

/** @brief Údaje o otevřeném obrázku. */
typedef struct st_VV_DOC_INFO {
    const char *name;   /**< jméno souboru bez cesty */
    bool dirty;         /**< změna od otevření nebo uložení */
    bool png;           /**< obrázek je převedený z PNG a zdroj je k dispozici pro nový převod */
    bool best_palette;  /**< převod vybírá paletu podle obrázku */
    bool exact;         /**< převod nezměnil žádnou barvu (jen `png`) */
    int src_w, src_h;   /**< rozměr zdroje (jen `png`) */
    unsigned plane_mask; /**< roviny, které obrázek nese */
} st_VV_DOC_INFO;

/** @brief Je otevřený obrázek? */
bool vv_doc_open(void);

/** @brief Údaje o otevřeném obrázku; ukazatel platí do další změny. Bez obrázku jsou samé nuly. */
const st_VV_DOC_INFO *vv_doc_info(void);

/**
 * @brief Snímek, který má okno kreslit: obrázek v barvách displeje z @p live, bez obrázku přímo @p live.
 * @param live Snímek stroje; nesmí být NULL.
 */
const st_VRAM_VIEW_SNAP *vv_doc_snap(const st_VRAM_VIEW_SNAP *live);

/** @brief Zkopíruje otevřený obrázek; bez obrázku nic. */
void vv_doc_get(st_VRAM_PIC *out);

/**
 * @brief Otevře obrázek ze souboru .mzvram.
 * @param p Obrázek. @param name Jméno souboru bez cesty (UTF-8).
 */
void vv_doc_set(const st_VRAM_PIC *p, const char *name);

/**
 * @brief Otevře obrázek převodem bodů PNG, s výběrem palety podle obrázku.
 * @param rgba Body R, G, B, A; vlastnictví přechází na dokument (g_free()), i při neúspěchu.
 * @param w Šířka. @param h Výška. @param name Jméno souboru bez cesty.
 * @param dmd Cílový režim 0..6 bez 3; jiný = 2.
 * @param base Paleta stroje: položky, které režim nepoužívá.
 * @param border Border stroje.
 * @return false = rozměr nejde převést (otevřený obrázek zůstane).
 */
bool vv_doc_set_png(uint8_t *rgba, int w, int h, const char *name, int dmd, const st_VRAM_SIM_PALETTE *base, int border);

/** @brief Změní režim obrázku: u PNG nový převod, jinak se tytéž roviny vyloží v jiném režimu. */
void vv_doc_set_mode(int dmd);

/** @brief Zapne nebo vypne výběr palety podle obrázku a převede PNG znovu. */
void vv_doc_set_best_palette(bool best);

/** @brief Změní paletu obrázku; u PNG s pevnou paletou převede zdroj znovu (nejbližší barvy). */
void vv_doc_set_palette(const st_VRAM_SIM_PALETTE *pal);

/** @brief Změní border obrázku. */
void vv_doc_set_border(int igrb);

/** @brief Režim DMD otevřeného obrázku; bez obrázku 0. */
int vv_doc_dmd(void);

/**
 * @brief Začne úpravu rovin; do vv_doc_edit_end() nebo vv_doc_edit_cancel() se jiné změny neprovedou.
 * @pre Otevřený obrázek bez rozdělané úpravy (jinak se ta předchozí zahodí).
 */
void vv_doc_edit_begin(void);

/** @brief Vrátí obrázek do stavu před úpravou a dá ho k zápisu. @pre Po vv_doc_edit_begin(). */
st_VRAM_PIC *vv_doc_edit_base(void);

/** @brief Ukáže rozdělanou úpravu v okně. */
void vv_doc_edit_show(void);

/**
 * @brief Dokončí úpravu jedním krokem undo; beze změny bajtů krok nevznikne.
 * @param label Popis kroku (N_(), trvalý řetězec).
 */
void vv_doc_edit_end(const char *label);

/** @brief Zahodí rozdělanou úpravu; bez ní nic. */
void vv_doc_edit_cancel(void);

/** @brief Vrátí poslední změnu, nebo ji s @p redo zopakuje. @return false = není co. */
bool vv_doc_undo(bool redo);

/** @brief Popis kroku, který undo (redo) provede, k překladu; NULL = není co. */
const char *vv_doc_undo_label(bool redo);

/** @brief Obrázek je uložený pod jménem @p name: zruší příznak změny. */
void vv_doc_saved(const char *name);

/** @brief Zavře obrázek bez dotazu (okno zase ukazuje stroj). */
void vv_doc_close(void);

#endif /* VRAM_VIEWER_DOC_H */
