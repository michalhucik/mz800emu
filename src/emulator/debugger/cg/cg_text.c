/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_text.c
 * @brief Úpravy textu obrazovky 40 x 25 (viz cg_text.h).
 */

#include <stdlib.h>
#include <string.h>

#include "cg_text.h"

void cg_text_line(bool mask[CG_SCREEN_CELLS], unsigned c0, unsigned r0, unsigned c1, unsigned r1)
{
    int x = (int)c0, y = (int)r0;
    const int x1 = (int)c1, y1 = (int)r1;
    const int dx = abs(x1 - x), dy = -abs(y1 - y);
    const int sx = x < x1 ? 1 : -1, sy = y < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        mask[y * (int)CG_SCREEN_COLS + x] = true;
        if (x == x1 && y == y1) return;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y += sy;
        }
    }
}

void cg_text_rect(bool mask[CG_SCREEN_CELLS], unsigned c0, unsigned r0, unsigned c1, unsigned r1, bool filled)
{
    const unsigned l = c0 < c1 ? c0 : c1, r = c0 < c1 ? c1 : c0;
    const unsigned t = r0 < r1 ? r0 : r1, b = r0 < r1 ? r1 : r0;
    for (unsigned y = t; y <= b; y++)
        for (unsigned x = l; x <= r; x++)
            if (filled || y == t || y == b || x == l || x == r) mask[y * CG_SCREEN_COLS + x] = true;
}

void cg_text_fill(bool mask[CG_SCREEN_CELLS], const st_CG_SCREEN_SRC *s, unsigned col, unsigned row)
{
    st_CG_SCREEN_CELL want, ci;
    if (!cg_screen_cell(s, col, row, &want)) return;
    uint16_t stack[CG_SCREEN_CELLS]; /* každá buňka se na zásobník dostane nejvýš jednou */
    bool seen[CG_SCREEN_CELLS];
    memset(seen, 0, sizeof(seen));
    unsigned n = 0;
    stack[n++] = (uint16_t)want.cell;
    seen[want.cell] = true;
    while (n > 0) {
        const int i = stack[--n];
        mask[i] = true;
        const int x = i % (int)CG_SCREEN_COLS, y = i / (int)CG_SCREEN_COLS;
        const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
        for (int k = 0; k < 4; k++) {
            if (nb[k][0] < 0 || nb[k][1] < 0) continue;
            if (!cg_screen_cell(s, (unsigned)nb[k][0], (unsigned)nb[k][1], &ci)) continue;
            if (seen[ci.cell] || ci.code != want.code || ci.attr != want.attr) continue;
            seen[ci.cell] = true;
            stack[n++] = (uint16_t)ci.cell;
        }
    }
}

unsigned cg_text_paint(st_CG_TEXT_EDIT *e, const st_CG_SCREEN_SRC *s, const bool mask[CG_SCREEN_CELLS], const st_CG_TEXT_BRUSH *b)
{
    unsigned changed = 0;
    for (unsigned i = 0; i < CG_SCREEN_CELLS; i++) {
        st_CG_SCREEN_CELL ci;
        if (!mask[i] || !cg_screen_cell(s, i % CG_SCREEN_COLS, i / CG_SCREEN_COLS, &ci)) continue;
        uint8_t chr = ci.code, attr = ci.attr;
        if (b->chr) {
            chr = (uint8_t)b->glyph;
            attr = (uint8_t)((attr & 0x7Fu) | (b->glyph & 0x100u ? 0x80u : 0u));
        }
        if (b->color) attr = (uint8_t)((attr & 0x88u) | (b->fg & 7u) << 4 | (b->bg & 7u));
        if (chr == ci.code && attr == ci.attr) continue;
        changed++;
        unsigned k = 0;
        while (k < e->n && e->c[k].off != ci.vram_off) k++;
        if (k == e->n) {
            e->c[k].off = (uint16_t)ci.vram_off;
            e->c[k].chr0 = ci.code;
            e->c[k].attr0 = ci.attr;
            e->n++;
        }
        e->c[k].chr1 = chr;
        e->c[k].attr1 = attr;
    }
    return changed;
}

void cg_text_reverse(st_CG_TEXT_EDIT *e)
{
    for (unsigned i = 0; i < e->n; i++) {
        st_CG_TEXT_CHANGE *c = &e->c[i];
        const uint8_t chr = c->chr0, attr = c->attr0;
        c->chr0 = c->chr1;
        c->attr0 = c->attr1;
        c->chr1 = chr;
        c->attr1 = attr;
    }
}
