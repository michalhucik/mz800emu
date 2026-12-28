/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_doc.cpp
 * @brief Obrázek otevřený v okně VRAM Viewer (viz vram_viewer_doc.h).
 */

#include "mzarch/mzarch_config.h"

#if (MZARCH == 800) && (defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS))

#include <stdio.h>
#include <string.h>

#include <glib.h>

extern "C" {
#include "emulator/display.h"
}

#include "i18n.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_doc.h"

/** @brief Stav obrázku, ke kterému se vrací undo. */
typedef struct st_VV_DOC_STATE {
    st_VRAM_PIC pic;   /**< obrázek */
    bool png;          /**< obrázek je převod zdroje */
    bool best_palette; /**< převod s výběrem palety */
    bool exact;        /**< převod beze změny barev */
    unsigned rev;      /**< číslo stavu */
    const char *label; /**< popis změny mezi tímto a sousedním stavem (N_()) */
} st_VV_DOC_STATE;

/**
 * @brief Otevřený obrázek (jediný).
 *
 * Invarianty: `info.png` jen s `rgba != NULL`; `info.dirty` = `rev != saved_rev`; `snap` odpovídá obrázku `pic`; `info.name` ukazuje na `name`.
 */
typedef struct st_VV_DOC {
    bool open;              /**< obrázek je otevřený */
    st_VRAM_PIC pic;        /**< obrázek */
    st_VRAM_VIEW_SNAP snap; /**< snímek pro kreslení */
    st_VV_DOC_INFO info;    /**< údaje */
    char name[256];         /**< jméno souboru */
    uint8_t *rgba;          /**< body zdroje PNG; zůstávají i po kreslení, undo se k převodu může vrátit */
    unsigned rev;           /**< číslo současného stavu */
    unsigned last_rev;      /**< poslední přidělené číslo */
    unsigned saved_rev;     /**< stav, který je v souboru */
    bool editing;           /**< rozdělaná úprava rovin; stav před ní je v `s_before` */
    GPtrArray *undo;        /**< stavy st_VV_DOC_STATE od nejstaršího */
    GPtrArray *redo;        /**< vrácené stavy, poslední je nejbližší */
} st_VV_DOC;

/** @brief Otevřený obrázek. */
static st_VV_DOC s_doc;

/** @brief Stav před rozdělanou změnou. */
static st_VV_DOC_STATE s_before;

/** @brief Zapíše současný stav do @p out. */
static void doc_state(st_VV_DOC_STATE *out)
{
    out->pic = s_doc.pic;
    out->png = s_doc.info.png;
    out->best_palette = s_doc.info.best_palette;
    out->exact = s_doc.info.exact;
    out->rev = s_doc.rev;
    out->label = NULL;
}

/** @brief Obnoví snímek z obrázku. */
static void doc_refresh(void)
{
    st_VRAM_VIEW_SNAP *s = &s_doc.snap;
    memset(s, 0, sizeof(*s));
    s->valid = true;
    s->has_exvram = 1;
    memcpy(s->plane, s_doc.pic.plane, sizeof(s->plane));
    s->dmd = s_doc.pic.dmd;
    s->palette = s_doc.pic.palette;
    s->border = s_doc.pic.border;
    for (int i = 0; i < 25; i++) s->text_row_off[i] = (uint16_t)(i * 40);
    s_doc.info.name = s_doc.name;
    s_doc.info.plane_mask = s_doc.pic.plane_mask;
    s_doc.info.dirty = s_doc.rev != s_doc.saved_rev;
}

/** @brief Uloží na zásobník kopii stavu @p st s popisem. */
static void doc_push(GPtrArray **stack, const st_VV_DOC_STATE *st, const char *label)
{
    if (!*stack) *stack = g_ptr_array_new_with_free_func(g_free);
    if ((*stack)->len >= VV_DOC_UNDO_MAX) g_ptr_array_remove_index(*stack, 0);
    st_VV_DOC_STATE *copy = g_new(st_VV_DOC_STATE, 1);
    *copy = *st;
    copy->label = label;
    g_ptr_array_add(*stack, copy);
}

/** @brief Uzavře změnu: stav `s_before` jde do undo, redo se zahodí. */
static void doc_changed(const char *label)
{
    doc_push(&s_doc.undo, &s_before, label);
    if (s_doc.redo) g_ptr_array_set_size(s_doc.redo, 0);
    s_doc.rev = ++s_doc.last_rev;
    doc_refresh();
}

/** @brief Převede zdroj PNG; false = rozměr nebo režim nejde. */
static bool doc_convert(int dmd, bool best, const st_VRAM_SIM_PALETTE *pal, int border)
{
    st_VRAM_PIC_CONVERT c;
    memset(&c, 0, sizeof(c));
    c.dmd = dmd;
    c.best_palette = best;
    c.palette = *pal;
    c.border = (uint8_t)border;
    memcpy(c.rgb, g_display_predef_colors, sizeof(c.rgb)); /* vždy schéma Normal, stejně jako ukládání PNG */
    return vram_pic_from_rgba(s_doc.rgba, s_doc.info.src_w, s_doc.info.src_h, &c, &s_doc.pic, &s_doc.info.exact);
}

bool vv_doc_open(void)
{
    return s_doc.open;
}

const st_VV_DOC_INFO *vv_doc_info(void)
{
    return &s_doc.info;
}

const st_VRAM_VIEW_SNAP *vv_doc_snap(const st_VRAM_VIEW_SNAP *live)
{
    if (!s_doc.open) return live;
    const uint32_t *table = display_get_default_color_schema();
    if (table) memcpy(s_doc.snap.color_rgb, table, sizeof(s_doc.snap.color_rgb));
    return &s_doc.snap;
}

void vv_doc_get(st_VRAM_PIC *out)
{
    if (s_doc.open) *out = s_doc.pic;
}

void vv_doc_set(const st_VRAM_PIC *p, const char *name)
{
    vv_doc_close();
    s_doc.pic = *p;
    for (int i = 0; i < 4; i++)
        if (!(p->plane_mask >> i & 1u)) memset(s_doc.pic.plane[i], 0, sizeof(s_doc.pic.plane[i]));
    snprintf(s_doc.name, sizeof(s_doc.name), "%s", name);
    s_doc.open = true;
    doc_refresh();
}

bool vv_doc_set_png(uint8_t *rgba, int w, int h, const char *name, int dmd, const st_VRAM_SIM_PALETTE *base, int border)
{
    if (!rgba || w < 1 || h < 1 || w > VRAM_PIC_SRC_MAX || h > VRAM_PIC_SRC_MAX) {
        g_free(rgba);
        return false;
    }
    vv_doc_close();
    s_doc.rgba = rgba;
    s_doc.info.png = true;
    s_doc.info.best_palette = true;
    s_doc.info.src_w = w;
    s_doc.info.src_h = h;
    snprintf(s_doc.name, sizeof(s_doc.name), "%s", name);
    if (dmd < 0 || dmd > 6 || dmd == 3) dmd = 2;
    s_doc.open = doc_convert(dmd, true, base, border);
    if (!s_doc.open) {
        vv_doc_close();
        return false;
    }
    doc_refresh();
    return true;
}

void vv_doc_set_mode(int dmd)
{
    if (!s_doc.open || s_doc.editing || dmd == s_doc.pic.dmd) return;
    doc_state(&s_before);
    if (s_doc.info.png) {
        if (!doc_convert(dmd, s_doc.info.best_palette, &s_doc.pic.palette, s_doc.pic.border)) return;
    } else {
        s_doc.pic.dmd = (uint8_t)(dmd & 0x0F);
        s_doc.pic.plane_mask |= (uint8_t)vram_pic_mode_planes(dmd); /* chybějící roviny jsou nulové */
    }
    doc_changed(N_("Display mode"));
}

void vv_doc_set_best_palette(bool best)
{
    if (!s_doc.open || s_doc.editing || !s_doc.info.png || best == s_doc.info.best_palette) return;
    doc_state(&s_before);
    s_doc.info.best_palette = best;
    (void)doc_convert(s_doc.pic.dmd, best, &s_doc.pic.palette, s_doc.pic.border);
    doc_changed(N_("Colors"));
}

void vv_doc_set_palette(const st_VRAM_SIM_PALETTE *pal)
{
    if (!s_doc.open || s_doc.editing || memcmp(pal, &s_doc.pic.palette, sizeof(*pal)) == 0) return;
    doc_state(&s_before);
    if (s_doc.info.png && !s_doc.info.best_palette) {
        const st_VRAM_SIM_PALETTE want = *pal;
        (void)doc_convert(s_doc.pic.dmd, false, &want, s_doc.pic.border);
    } else {
        s_doc.pic.palette = *pal;
    }
    doc_changed(N_("Palette"));
}

void vv_doc_set_border(int igrb)
{
    if (!s_doc.open || s_doc.editing || (igrb & 0x0F) == s_doc.pic.border) return;
    doc_state(&s_before);
    s_doc.pic.border = (uint8_t)(igrb & 0x0F);
    doc_changed(N_("Border"));
}

int vv_doc_dmd(void)
{
    return s_doc.open ? s_doc.pic.dmd : 0;
}

void vv_doc_edit_begin(void)
{
    vv_doc_edit_cancel();
    if (!s_doc.open) return;
    doc_state(&s_before);
    s_doc.editing = true;
}

st_VRAM_PIC *vv_doc_edit_base(void)
{
    if (s_doc.editing) s_doc.pic = s_before.pic;
    return &s_doc.pic;
}

void vv_doc_edit_show(void)
{
    doc_refresh();
}

void vv_doc_edit_end(const char *label)
{
    if (!s_doc.editing) return;
    s_doc.editing = false;
    if (memcmp(s_doc.pic.plane, s_before.pic.plane, sizeof(s_doc.pic.plane)) == 0) {
        doc_refresh();
        return;
    }
    s_doc.info.png = false; /* nový převod zdroje by kresbu ztratil */
    doc_changed(label);
}

void vv_doc_edit_cancel(void)
{
    if (!s_doc.editing) return;
    s_doc.editing = false;
    s_doc.pic = s_before.pic;
    doc_refresh();
}

bool vv_doc_undo(bool redo)
{
    GPtrArray *from = redo ? s_doc.redo : s_doc.undo;
    if (!s_doc.open || s_doc.editing || !from || from->len == 0) return false;
    st_VV_DOC_STATE *st = (st_VV_DOC_STATE *)g_ptr_array_steal_index(from, from->len - 1);
    st_VV_DOC_STATE *now = g_new(st_VV_DOC_STATE, 1);
    doc_state(now);
    doc_push(redo ? &s_doc.undo : &s_doc.redo, now, st->label);
    g_free(now);
    s_doc.pic = st->pic;
    s_doc.info.png = st->png;
    s_doc.info.best_palette = st->best_palette;
    s_doc.info.exact = st->exact;
    s_doc.rev = st->rev;
    g_free(st);
    doc_refresh();
    return true;
}

const char *vv_doc_undo_label(bool redo)
{
    const GPtrArray *s = redo ? s_doc.redo : s_doc.undo;
    return s && s->len ? ((const st_VV_DOC_STATE *)g_ptr_array_index(s, s->len - 1))->label : NULL;
}

void vv_doc_saved(const char *name)
{
    if (!s_doc.open) return;
    snprintf(s_doc.name, sizeof(s_doc.name), "%s", name);
    s_doc.saved_rev = s_doc.rev;
    s_doc.info.dirty = false;
}

void vv_doc_close(void)
{
    g_free(s_doc.rgba);
    if (s_doc.undo) g_ptr_array_free(s_doc.undo, TRUE);
    if (s_doc.redo) g_ptr_array_free(s_doc.redo, TRUE);
    memset(&s_doc, 0, sizeof(s_doc));
}

#endif /* MZ-800 s debuggerem nebo testy */
