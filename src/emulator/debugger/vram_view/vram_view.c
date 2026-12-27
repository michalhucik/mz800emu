/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_view.c
 * @brief Pohledy na VRAM MZ-800 ze snímku stavu (viz vram_view.h).
 */

#include "vram_view.h"

#include <string.h>

#include "../cg/cg_screen.h"

/** @brief Offset kódů znaků režimu MZ-700 v rovině I. */
#define VV_TEXT_CHR 0x1000u
/** @brief Offset atributů režimu MZ-700 v rovině I. */
#define VV_TEXT_ATTR 0x1800u
/** @brief Barva svítícího bodu roviny (bílá). */
#define VV_PLANE_ON 15

void vram_view_opts_default(st_VRAM_VIEW_OPTS *o)
{
    o->kind = VRAM_VIEW_SCREEN;
    o->raw_plane = 0;
    o->raw_width = 40;
    static const int basic[4] = { 0, 1, 2, 15 }; /* výchozí paleta BASICu 1Z-016 */
    memcpy(o->custom_plt, basic, sizeof(o->custom_plt));
    o->custom_palgrp = 0;
    vram_view_follow_machine(o);
}

void vram_view_opts_sanitize(st_VRAM_VIEW_OPTS *o)
{
    if (o->kind < 0 || o->kind >= VRAM_VIEW_KIND_COUNT) o->kind = VRAM_VIEW_SCREEN;
    if (o->dmd < VRAM_VIEW_DMD_MACHINE || o->dmd > 15) o->dmd = VRAM_VIEW_DMD_MACHINE;
    if (o->scroll != VRAM_VIEW_SCROLL_OFF) o->scroll = VRAM_VIEW_SCROLL_MACHINE;
    o->plane_mask &= VRAM_SIM_PLANE_MASK_ALL;
    if (o->palette < 0 || o->palette >= VRAM_VIEW_PAL_COUNT) o->palette = VRAM_VIEW_PAL_MACHINE;
    for (int i = 0; i < 4; i++) o->custom_plt[i] &= 0x0F;
    o->custom_palgrp &= 0x03;
    if (o->raw_plane < 0 || o->raw_plane > 3) o->raw_plane = 0;
    if (o->raw_width < VRAM_VIEW_RAW_WIDTH_MIN) o->raw_width = VRAM_VIEW_RAW_WIDTH_MIN;
    if (o->raw_width > VRAM_VIEW_RAW_WIDTH_MAX) o->raw_width = VRAM_VIEW_RAW_WIDTH_MAX;
}

bool vram_view_follows_machine(const st_VRAM_VIEW_OPTS *o)
{
    return o->dmd == VRAM_VIEW_DMD_MACHINE && o->scroll == VRAM_VIEW_SCROLL_MACHINE && o->palette == VRAM_VIEW_PAL_MACHINE
           && (o->plane_mask & VRAM_SIM_PLANE_MASK_ALL) == VRAM_SIM_PLANE_MASK_ALL;
}

void vram_view_follow_machine(st_VRAM_VIEW_OPTS *o)
{
    o->dmd = VRAM_VIEW_DMD_MACHINE;
    o->scroll = VRAM_VIEW_SCROLL_MACHINE;
    o->palette = VRAM_VIEW_PAL_MACHINE;
    o->plane_mask = VRAM_SIM_PLANE_MASK_ALL;
}

int vram_view_dmd(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o)
{
    return (o->dmd == VRAM_VIEW_DMD_MACHINE ? s->dmd : o->dmd) & 0x0F;
}

bool vram_view_mode_has_frames(int dmd)
{
    return (dmd & 0x0A) == 0;
}

int vram_view_mode_codes(int dmd)
{
    if (dmd == 2 || dmd == 3) return 16;
    return (dmd == 4 || dmd == 5 || dmd == 7) ? 2 : 4;
}

void vram_view_palette(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, int dmd, st_VRAM_SIM_PALETTE *pal)
{
    *pal = s->palette;
    if (o->palette == VRAM_VIEW_PAL_MACHINE) return;
    if (o->palette == VRAM_VIEW_PAL_CUSTOM) {
        for (int i = 0; i < 4; i++) pal->plt[i] = (uint8_t)o->custom_plt[i];
        pal->palgrp = (uint8_t)o->custom_palgrp;
        return;
    }
    const int codes = vram_view_mode_codes(dmd);
    const int first = codes == 16 ? (pal->palgrp & 3) * 4 : 0;
    for (int i = 0; i < 4; i++) pal->plt[i] = (uint8_t)(first + i);
    if (o->palette == VRAM_VIEW_PAL_BASIC && codes < 16) {
        pal->plt[3] = 15;
        /* dvoubarevný režim: BASIC má jen kódy 0 a 1 = černá a bílá */
        if (codes == 2) pal->plt[1] = pal->plt[2] = 15;
    }
}

unsigned vram_view_palette_used(int dmd, int palgrp)
{
    const int codes = dmd == 7 ? 4 : vram_view_mode_codes(dmd);
    unsigned used = 0;
    for (int c = 0; c < codes; c++) {
        if (dmd == 7 && (c == 1 || c == 2)) continue; /* rovina je v obou bitech kódu */
        const int e = vram_sim_code_palette_entry((uint8_t)dmd, (uint8_t)palgrp, (uint8_t)c);
        if (e >= 0) used |= 1u << e;
    }
    return used;
}

unsigned vram_view_palette_diff(const st_VRAM_SIM_PALETTE *pal, int dmd, const st_VRAM_SIM_PALETTE *live, int live_dmd)
{
    if (live_dmd & 0x08) return 0;
    const unsigned used = vram_view_palette_used(dmd, pal->palgrp);
    unsigned diff = 0;
    for (int i = 0; i < 4; i++)
        if ((used >> i & 1u) && pal->plt[i] != live->plt[i]) diff |= 1u << i;
    if (vram_view_mode_codes(dmd) == 16 && pal->palgrp != live->palgrp) diff |= VRAM_VIEW_DIFF_PALGRP;
    return diff;
}

/** @brief Barvy obrazu 0..15 pro kódy bodu v grafickém režimu @p dmd; @p pal je paleta pohledu. */
static void vv_lut(const st_VRAM_VIEW_OPTS *o, int dmd, const st_VRAM_SIM_PALETTE *pal, uint8_t lut[VRAM_SIM_CODE_COUNT])
{
    const bool direct = o->palette == VRAM_VIEW_PAL_IDENTITY || o->palette == VRAM_VIEW_PAL_GRAY
                        || (o->palette == VRAM_VIEW_PAL_BASIC && vram_view_mode_codes(dmd) == 16);
    if (direct) {
        for (int i = 0; i < VRAM_SIM_CODE_COUNT; i++) lut[i] = (uint8_t)i;
    } else {
        vram_sim_code_colors((uint8_t)dmd, pal, lut);
    }
}

void vram_view_colors(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, uint32_t rgb[16])
{
    memcpy(rgb, s->color_rgb, sizeof(s->color_rgb));
    const int dmd = vram_view_dmd(s, o);
    if (o->palette != VRAM_VIEW_PAL_GRAY || (dmd & 0x08) || (o->kind != VRAM_VIEW_SCREEN && o->kind != VRAM_VIEW_FRAMES)) return;
    /* DMD 07h má jen kódy 0 a 3 */
    const uint32_t top = dmd == 7 ? 3u : (uint32_t)vram_view_mode_codes(dmd) - 1u;
    for (uint32_t i = 0; i < 16; i++) rgb[i] = 0x010101u * (i < top ? i * 255u / top : 255u);
}

/**
 * @brief Stav knihovny vram_sim pro režim dlaždice nad rovinami snímku.
 * @param s   Snímek; musí přežít použití stavu (roviny se nekopírují).
 * @param o   Volby (scroll).
 * @param dmd Režim.
 * @param[out] st Stav; roviny jen pro čtení (`plane_data_writable` jsou NULL).
 */
static void vv_state(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, int dmd, st_VRAM_SIM_STATE *st)
{
    memset(st, 0, sizeof(*st));
    st->dmd = (uint8_t)dmd;
    st->wfrf_vbank = s->wfrf_vbank;
    st->hwscroll_sof = s->scroll_sof;
    st->hwscroll_sw = s->scroll_sw;
    st->hwscroll_ssa = s->scroll_ssa;
    st->hwscroll_sea = s->scroll_sea;
    st->hwscroll_enabled = (uint8_t)(o->scroll == VRAM_VIEW_SCROLL_MACHINE ? s->scroll_enabled : 0);
    st->has_exvram = s->has_exvram;
    for (int i = 0; i < 4; i++) st->plane_data[i] = s->plane[i];
}

/** @brief Zdroj textu režimu MZ-700 v rovině I (generátor je CG-RAM na začátku roviny). */
static void vv_text_src(const st_VRAM_VIEW_SNAP *s, st_CG_SCREEN_SRC *src)
{
    memset(src, 0, sizeof(*src));
    src->chr = &s->plane[0][VV_TEXT_CHR];
    src->attr = &s->plane[0][VV_TEXT_ATTR];
    src->gen = &s->plane[0][0];
    src->row_off = s->text_row_off;
}

unsigned vram_view_planes_used(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o)
{
    if (o->kind == VRAM_VIEW_PLANES) return VRAM_SIM_PLANE_MASK_ALL;
    if (o->kind == VRAM_VIEW_RAW) return 1u << o->raw_plane;
    const int dmd = vram_view_dmd(s, o);
    if (dmd & 0x08) return 1u;
    if (o->kind == VRAM_VIEW_FRAMES && vram_view_mode_has_frames(dmd)) return (unsigned)o->plane_mask;
    st_VRAM_SIM_STATE st;
    vv_state(s, o, dmd, &st);
    return vram_sim_display_planes(&st) & (unsigned)o->plane_mask;
}

/** @brief Přidá dlaždici režimu @p dmd na řádek @p y0 (šířka 640 bodů obrazu). */
static void vv_add_mode_tile(st_VRAM_VIEW_LAYOUT *l, int dmd, int y0)
{
    const int hires = (dmd & 0x0C) == 0x04;
    const st_VRAM_VIEW_TILE t = { 0, y0, hires ? 640 : 320, 200, hires ? 1 : 2, dmd, -1 };
    l->tile[l->tiles++] = t;
    l->w = 640;
    l->h = y0 + 200;
}

void vram_view_layout(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, st_VRAM_VIEW_LAYOUT *l)
{
    memset(l, 0, sizeof(*l));
    const int dmd = vram_view_dmd(s, o);
    switch (o->kind) {
        case VRAM_VIEW_PLANES:
            for (int i = 0; i < 4; i++) {
                const st_VRAM_VIEW_TILE t = { (i & 1) * (320 + VRAM_VIEW_GAP), (i >> 1) * (200 + VRAM_VIEW_GAP), 320, 200, 1, -1, i };
                l->tile[l->tiles++] = t;
            }
            l->w = 2 * 320 + VRAM_VIEW_GAP;
            l->h = 2 * 200 + VRAM_VIEW_GAP;
            l->y_aspect = 1;
            break;
        case VRAM_VIEW_RAW: {
            const int rows = (VRAM_SIM_PLANE_SIZE + o->raw_width - 1) / o->raw_width;
            const st_VRAM_VIEW_TILE t = { 0, 0, o->raw_width * 8, rows, 1, -1, o->raw_plane };
            l->tile[l->tiles++] = t;
            l->w = t.w;
            l->h = t.h;
            l->y_aspect = 1;
            break;
        }
        case VRAM_VIEW_FRAMES:
            if (vram_view_mode_has_frames(dmd)) {
                vv_add_mode_tile(l, dmd & ~1, 0);
                vv_add_mode_tile(l, dmd | 1, 200 + VRAM_VIEW_GAP / 2);
                l->y_aspect = 2;
                break;
            }
            /* fallthrough */
        default:
            vv_add_mode_tile(l, dmd, 0);
            l->y_aspect = 2;
            break;
    }
}

/** @brief Offset bajtu bodu dlaždice roviny; -1 za koncem roviny. */
static int vv_plane_offset(const st_VRAM_VIEW_TILE *t, int x, int y)
{
    const int off = y * (t->w / 8) + x / 8;
    return off < VRAM_SIM_PLANE_SIZE ? off : -1;
}

void vram_view_render(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, uint8_t *out)
{
    memset(out, VRAM_VIEW_NO_DATA, (size_t)l->w * (size_t)l->h);
    for (int i = 0; i < l->tiles; i++) {
        const st_VRAM_VIEW_TILE *t = &l->tile[i];
        uint8_t *dst = out + (size_t)t->y0 * (size_t)l->w + t->x0;
        if (t->plane >= 0) {
            for (int y = 0; y < t->h; y++) {
                uint8_t *p = dst + (size_t)y * (size_t)l->w;
                for (int x = 0; x < t->w; x += 8) {
                    const int off = vv_plane_offset(t, x, y);
                    if (off < 0) break;
                    const unsigned b = s->plane[t->plane][off];
                    for (int k = 0; k < 8; k++) p[x + k] = (uint8_t)(((b >> k) & 1u) ? VV_PLANE_ON : 0);
                }
            }
            continue;
        }
        if (t->dmd & 0x08) {
            uint8_t colors[CG_SCREEN_H][CG_SCREEN_W];
            st_CG_SCREEN_SRC src;
            vv_text_src(s, &src);
            cg_screen_render(&src, colors);
            for (int y = 0; y < t->h; y++) {
                uint8_t *p = dst + (size_t)y * (size_t)l->w;
                for (int x = 0; x < t->w; x++) p[2 * x] = p[2 * x + 1] = (uint8_t)cg_glyph_color_to_igrb(colors[y][x]);
            }
            continue;
        }
        st_VRAM_SIM_STATE st;
        uint8_t lut[VRAM_SIM_CODE_COUNT];
        vv_state(s, o, t->dmd, &st);
        st_VRAM_SIM_PALETTE pal;
        vram_view_palette(s, o, t->dmd, &pal);
        vv_lut(o, t->dmd, &pal, lut);
        (void)vram_sim_render_codes(&st, (uint8_t)o->plane_mask, dst, (size_t)l->w);
        for (int y = 0; y < t->h; y++) {
            uint8_t *p = dst + (size_t)y * (size_t)l->w;
            /* odzadu: rozšíření bodů 320x200 na dvojnásobek na místě */
            for (int x = t->w - 1; x >= 0; x--) {
                const uint8_t c = lut[p[x]];
                for (int k = 0; k < t->x_scale; k++) p[x * t->x_scale + k] = c;
            }
        }
    }
}

/**
 * @brief Adresa CPU, na které je bajt roviny přístupný v režimu stavu @p st.
 *
 * Buňka CPU se hledá obrácením posunu scrollu, který GDG použije i na přístup CPU
 * (vram_sim_cpu_hwscroll_applies()). V režimech 640x200 leží roviny I a III na sudých
 * a II a IV na lichých adresách.
 *
 * Vede-li na bajt víc buněk, vrátí se nejnižší.
 *
 * @return Adresa od 8000h, nebo -1 (na bajt žádná adresa nevede).
 */
static int vv_cpu_addr(const st_VRAM_SIM_STATE *st, int plane, uint16_t offset)
{
    int cell = -1;
    if (!st->hwscroll_enabled || !vram_sim_cpu_hwscroll_applies(st)) {
        cell = offset;
    } else {
        /* vram_sim_hwscroll_shift() adresu nechá, přičte SOF, nebo přičte SOF a odečte SW: jiné vzory bajt nemá */
        const int from[3] = { offset, offset - st->hwscroll_sof, offset - st->hwscroll_sof + st->hwscroll_sw };
        for (int i = 0; i < 3; i++) {
            const int c = from[i] & (VRAM_SIM_PLANE_SIZE - 1);
            if ((vram_sim_hwscroll_shift(st, (uint16_t)c) & (VRAM_SIM_PLANE_SIZE - 1)) == offset && (cell < 0 || c < cell)) cell = c;
        }
    }
    if (cell < 0) return -1;
    return (st->dmd & 0x04) ? 0x8000 + cell * 2 + (plane & 1) : 0x8000 + cell;
}

bool vram_view_pixel(const st_VRAM_VIEW_SNAP *s, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, int x, int y,
                     st_VRAM_VIEW_PIXEL *px)
{
    for (int i = 0; i < l->tiles; i++) {
        const st_VRAM_VIEW_TILE *t = &l->tile[i];
        if (x < t->x0 || y < t->y0 || x >= t->x0 + t->w * t->x_scale || y >= t->y0 + t->h) continue;

        st_VRAM_VIEW_PIXEL r;
        memset(&r, 0, sizeof(r));
        r.tile = i;
        r.x = (x - t->x0) / t->x_scale;
        r.y = y - t->y0;
        r.palette_entry = -1;
        r.cell_col = r.cell_row = -1;

        if (t->plane >= 0) {
            const int off = vv_plane_offset(t, r.x, r.y);
            if (off < 0) return false;
            st_VRAM_VIEW_BYTE *b = &r.byte[0];
            b->plane = t->plane;
            b->offset = (uint16_t)off;
            b->bit = (uint8_t)(r.x & 7);
            b->value = s->plane[t->plane][off];
            b->cpu_addr = -1;
            r.n = 1;
            r.code = (b->value >> b->bit) & 1;
            r.igrb = r.code ? VV_PLANE_ON : 0;
        } else if (t->dmd & 0x08) {
            st_CG_SCREEN_SRC src;
            st_CG_SCREEN_CELL c;
            vv_text_src(s, &src);
            if (!cg_screen_cell(&src, (unsigned)r.x / 8u, (unsigned)r.y / 8u, &c)) return false;
            r.code = -1;
            r.cell_col = (int)c.col;
            r.cell_row = (int)c.row;
            r.n = 2;
            r.byte[0].offset = (uint16_t)(VV_TEXT_CHR + c.vram_off);
            r.byte[0].value = c.code;
            r.byte[0].cpu_addr = (int)(0xD000u + c.vram_off);
            r.byte[1].offset = (uint16_t)(VV_TEXT_ATTR + c.vram_off);
            r.byte[1].value = c.attr;
            r.byte[1].cpu_addr = (int)(0xD800u + c.vram_off);
            const unsigned dots = src.gen[(c.set << 11) | ((unsigned)c.code * 8u + ((unsigned)r.y & 7u))];
            r.igrb = (int)cg_glyph_color_to_igrb(((dots >> (r.x & 7)) & 1u) ? c.fg : c.bg);
        } else {
            st_VRAM_SIM_STATE st;
            st_VRAM_PIXEL_LOC loc[VRAM_SIM_MAX_PIXEL_LOCATIONS];
            uint8_t lut[VRAM_SIM_CODE_COUNT];
            vv_state(s, o, t->dmd, &st);
            r.n = vram_sim_locate_pixel(&st, r.x, r.y, loc);
            for (int k = 0; k < r.n; k++) {
                st_VRAM_VIEW_BYTE *b = &r.byte[k];
                b->plane = loc[k].plane_index;
                b->offset = loc[k].byte_offset;
                b->bit = loc[k].bit_in_byte;
                b->value = s->plane[b->plane][b->offset];
                b->cpu_addr = vv_cpu_addr(&st, b->plane, b->offset);
                /* kód po masce rovin, aby seděl s kreslenou barvou; v DMD 07h je rovina v obou bitech */
                if ((o->plane_mask & (1 << b->plane)) && ((b->value >> b->bit) & 1)) r.code |= (t->dmd == 7) ? 3 : (1 << k);
            }
            st_VRAM_SIM_PALETTE pal;
            vram_view_palette(s, o, t->dmd, &pal);
            r.palette_entry = vram_sim_code_palette_entry((uint8_t)t->dmd, pal.palgrp, (uint8_t)r.code);
            vv_lut(o, t->dmd, &pal, lut);
            r.igrb = lut[r.code];
        }
        *px = r;
        return true;
    }
    return false;
}

void vram_view_rgba(const st_VRAM_VIEW_LAYOUT *l, const uint8_t *img, const uint32_t rgb[16], int scale, uint8_t *out)
{
    const int rows = l->y_aspect * scale;
    const size_t stride = (size_t)l->w * (size_t)scale * 4u;
    for (int y = 0; y < l->h; y++) {
        const uint8_t *row = img + (size_t)y * (size_t)l->w;
        uint8_t *p = out;
        for (int x = 0; x < l->w; x++) {
            const bool data = row[x] < VRAM_VIEW_NO_DATA;
            const uint32_t c = data ? rgb[row[x]] : 0u;
            for (int i = 0; i < scale; i++, p += 4) {
                p[0] = (uint8_t)(c >> 16);
                p[1] = (uint8_t)(c >> 8);
                p[2] = (uint8_t)c;
                p[3] = data ? 0xFF : 0;
            }
        }
        for (int i = 1; i < rows; i++) memcpy(out + (size_t)i * stride, out, stride);
        out += (size_t)rows * stride;
    }
}
