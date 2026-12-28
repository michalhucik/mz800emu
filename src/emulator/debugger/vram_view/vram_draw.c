/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_draw.c
 * @brief Kreslení do obrázku VRAM (viz vram_draw.h).
 */

#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "vram_draw.h"

int vram_draw_width(int dmd)
{
    return (dmd & 0x04) ? 640 : 320;
}

/** @brief Stav knihovny vram_sim nad rovinami obrázku, bez scrollu. */
static void draw_state(const st_VRAM_PIC *p, st_VRAM_SIM_STATE *s)
{
    memset(s, 0, sizeof(*s));
    s->dmd = p->dmd;
    s->has_exvram = 1;
    for (int i = 0; i < 4; i++) s->plane_data[i] = p->plane[i];
}

int vram_draw_code(const st_VRAM_PIC *p, int x, int y)
{
    st_VRAM_SIM_STATE s;
    draw_state(p, &s);
    return vram_sim_get_pixel_palette_index(&s, x, y);
}

/** @brief Vyznačí bod, když leží v ploše. */
static inline void draw_mark(uint8_t *mask, int w, int x, int y)
{
    if (x >= 0 && x < w && y >= 0 && y < VRAM_SIM_CANVAS_H) mask[y * w + x] = 1;
}

void vram_draw_mask_line(uint8_t *mask, int w, int x0, int y0, int x1, int y1)
{
    const int dx = abs(x1 - x0), dy = -abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        draw_mark(mask, w, x0, y0);
        if (x0 == x1 && y0 == y1) return;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void vram_draw_mask_rect(uint8_t *mask, int w, int x0, int y0, int x1, int y1, bool filled)
{
    const int l = x0 < x1 ? x0 : x1, r = x0 < x1 ? x1 : x0;
    const int t = y0 < y1 ? y0 : y1, b = y0 < y1 ? y1 : y0;
    for (int y = t < 0 ? 0 : t; y <= b && y < VRAM_SIM_CANVAS_H; y++)
        for (int x = l < 0 ? 0 : l; x <= r && x < w; x++)
            if (filled || y == t || y == b || x == l || x == r) mask[y * w + x] = 1;
}

void vram_draw_mask_fill(uint8_t *mask, const st_VRAM_PIC *p, int x, int y)
{
    const int w = vram_draw_width(p->dmd);
    if ((p->dmd & 0x08) || x < 0 || x >= w || y < 0 || y >= VRAM_SIM_CANVAS_H) return;
    const size_t count = (size_t)w * VRAM_SIM_CANVAS_H;
    uint8_t *codes = g_new(uint8_t, count);
    uint8_t *seen = g_new0(uint8_t, count);
    int *stack = g_new(int, count); /* každý bod se na zásobník dostane nejvýš jednou */
    st_VRAM_SIM_STATE s;
    draw_state(p, &s);
    (void)vram_sim_render_codes(&s, VRAM_SIM_PLANE_MASK_ALL, codes, (size_t)w);
    const uint8_t want = codes[y * w + x];
    size_t n = 0;
    stack[n++] = y * w + x;
    seen[y * w + x] = 1;
    while (n > 0) {
        const int i = stack[--n];
        mask[i] = 1;
        const int cx = i % w, cy = i / w;
        const int next[4] = {cx > 0 ? i - 1 : -1, cx < w - 1 ? i + 1 : -1, cy > 0 ? i - w : -1, cy < VRAM_SIM_CANVAS_H - 1 ? i + w : -1};
        for (int k = 0; k < 4; k++) {
            if (next[k] < 0 || seen[next[k]] || codes[next[k]] != want) continue;
            seen[next[k]] = 1;
            stack[n++] = next[k];
        }
    }
    g_free(stack);
    g_free(seen);
    g_free(codes);
}

/** @brief Zapíše bod štětcem s kódem @p code. */
static void draw_dot(st_VRAM_PIC *p, const st_VRAM_SIM_STATE *s, int x, int y, uint8_t code, const st_VRAM_DRAW_BRUSH *b)
{
    st_VRAM_PIXEL_LOC loc[VRAM_SIM_MAX_PIXEL_LOCATIONS];
    const int n = vram_sim_locate_pixel(s, x, y, loc);
    for (int i = 0; i < n; i++) {
        if (!(b->plane_mask >> loc[i].plane_index & 1u)) continue;
        uint8_t *v = &p->plane[loc[i].plane_index][loc[i].byte_offset];
        const uint8_t bit = (uint8_t)(1u << loc[i].bit_in_byte);
        const bool on = (code >> i & 1u) != 0;
        switch (b->op) {
            case VRAM_DRAW_EXOR:
                if (on) *v ^= bit;
                break;
            case VRAM_DRAW_OR:
                if (on) *v |= bit;
                break;
            case VRAM_DRAW_RESET:
                if (on) *v &= (uint8_t)~bit;
                break;
            default:
                *v = on ? (uint8_t)(*v | bit) : (uint8_t)(*v & ~bit);
                break;
        }
    }
}

void vram_draw_apply(st_VRAM_PIC *p, const uint8_t *mask, const st_VRAM_DRAW_BRUSH *b)
{
    if (p->dmd & 0x08) return;
    st_VRAM_SIM_STATE s;
    draw_state(p, &s);
    const int w = vram_draw_width(p->dmd);
    for (int y = 0; y < VRAM_SIM_CANVAS_H; y++)
        for (int x = 0; x < w; x++)
            if (mask[y * w + x]) draw_dot(p, &s, x, y, b->code, b);
}

void vram_draw_copy(const st_VRAM_PIC *p, int x0, int y0, int x1, int y1, st_VRAM_DRAW_CLIP *c)
{
    const int w = vram_draw_width(p->dmd);
    int l = x0 < x1 ? x0 : x1, r = x0 < x1 ? x1 : x0;
    int t = y0 < y1 ? y0 : y1, b = y0 < y1 ? y1 : y0;
    if (l < 0) l = 0;
    if (t < 0) t = 0;
    if (r > w - 1) r = w - 1;
    if (b > VRAM_SIM_CANVAS_H - 1) b = VRAM_SIM_CANVAS_H - 1;
    c->w = c->h = 0;
    if ((p->dmd & 0x08) || l > r || t > b) return;
    c->w = r - l + 1;
    c->h = b - t + 1;
    st_VRAM_SIM_STATE s;
    draw_state(p, &s);
    for (int y = 0; y < c->h; y++)
        for (int x = 0; x < c->w; x++) c->codes[y * c->w + x] = (uint8_t)vram_sim_get_pixel_palette_index(&s, l + x, t + y);
}

void vram_draw_paste(st_VRAM_PIC *p, const st_VRAM_DRAW_CLIP *c, int x, int y, const st_VRAM_DRAW_BRUSH *b)
{
    if (p->dmd & 0x08) return;
    st_VRAM_SIM_STATE s;
    draw_state(p, &s);
    const int w = vram_draw_width(p->dmd);
    for (int cy = 0; cy < c->h; cy++)
        for (int cx = 0; cx < c->w; cx++)
            if (x + cx >= 0 && x + cx < w && y + cy >= 0 && y + cy < VRAM_SIM_CANVAS_H) draw_dot(p, &s, x + cx, y + cy, c->codes[cy * c->w + cx], b);
}
