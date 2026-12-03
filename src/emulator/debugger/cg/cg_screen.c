/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_screen.c
 * @brief Mapa textu obrazovky 40 x 25 (viz cg_screen.h).
 */

#include <string.h>

#include "cg_screen.h"

/** @brief Maska offsetu ve VRAM znaků a atributů (přetečení na 1024). */
#define CG_SCREEN_VRAM_MASK (CG_SCREEN_VRAM - 1u)

unsigned cg_screen_cell_offset(const st_CG_SCREEN_SRC *s, unsigned col, unsigned row)
{
    if (col >= CG_SCREEN_COLS || row >= CG_SCREEN_ROWS) return CG_SCREEN_NO_OFFSET;
    const unsigned first = (s->row_off != NULL) ? s->row_off[row] : row * CG_SCREEN_COLS;
    return (first + col) & CG_SCREEN_VRAM_MASK;
}

bool cg_screen_rows_regular(const uint16_t *row_off)
{
    if (row_off == NULL) return true;
    for (unsigned r = 0; r < CG_SCREEN_ROWS; r++) {
        if (row_off[r] != r * CG_SCREEN_COLS) return false;
    }
    return true;
}

bool cg_screen_cell(const st_CG_SCREEN_SRC *s, unsigned col, unsigned row, st_CG_SCREEN_CELL *out)
{
    const unsigned off = cg_screen_cell_offset(s, col, row);
    if (off == CG_SCREEN_NO_OFFSET) return false;
    const uint8_t a = s->attr[off];
    out->col = col;
    out->row = row;
    out->cell = row * CG_SCREEN_COLS + col;
    out->vram_off = off;
    out->code = s->chr[off];
    out->attr = a;
    out->set = (a >> 7) & 1u;
    out->fg = (a >> 4) & 7u;
    out->bg = a & 7u;
    out->glyph = out->set * 256u + out->code;
    return true;
}

unsigned cg_screen_color(const st_CG_SCREEN_SRC *s, unsigned color)
{
    color &= 7u;
    return (s->palette != NULL) ? (s->palette[color] & 7u) : color;
}

void cg_screen_render(const st_CG_SCREEN_SRC *s, uint8_t out[CG_SCREEN_H][CG_SCREEN_W])
{
    for (unsigned row = 0; row < CG_SCREEN_ROWS; row++) {
        for (unsigned col = 0; col < CG_SCREEN_COLS; col++) {
            const unsigned off = cg_screen_cell_offset(s, col, row);
            const unsigned k = s->chr[off], a = s->attr[off];
            const uint8_t fg = (uint8_t)cg_screen_color(s, a >> 4), bg = (uint8_t)cg_screen_color(s, a);
            const uint8_t *g = &s->gen[((a & 0x80u) << 4) | (k * CG_CHAR_BYTES)];
            for (unsigned y = 0; y < CG_CHAR_BYTES; y++) {
                const unsigned b = g[y];
                uint8_t *dst = &out[row * CG_CHAR_BYTES + y][col * 8u];
                for (unsigned x = 0; x < 8u; x++) dst[x] = ((b >> x) & 1u) ? fg : bg;
            }
        }
    }
}

void cg_screen_to_rgba(const uint8_t colors[CG_SCREEN_H][CG_SCREEN_W], const uint32_t color_rgb[16], uint8_t *dst, size_t stride)
{
    for (unsigned y = 0; y < CG_SCREEN_H; y++) {
        uint8_t *p = dst + (size_t)y * stride;
        for (unsigned x = 0; x < CG_SCREEN_W; x++) {
            const uint32_t rgb = color_rgb[cg_glyph_color_to_igrb(colors[y][x])];
            p[0] = (uint8_t)((rgb >> 16) & 0xFFu);
            p[1] = (uint8_t)((rgb >> 8) & 0xFFu);
            p[2] = (uint8_t)(rgb & 0xFFu);
            p[3] = 0xFFu;
            p += 4;
        }
    }
}

bool cg_screen_compose(const st_CG_SCREEN_SRC *s, const uint32_t color_rgb[16], unsigned col, unsigned row, unsigned cols, unsigned rows,
                       unsigned scale, uint8_t *work_colors, uint8_t *dst, size_t dst_size, unsigned *w_px, unsigned *h_px)
{
    if (cols == 0 || rows == 0 || col >= CG_SCREEN_COLS || row >= CG_SCREEN_ROWS) return false;
    if (cols > CG_SCREEN_COLS - col || rows > CG_SCREEN_ROWS - row) return false;
    if (scale < 1u || scale > CG_SCREEN_COMPOSE_SCALE_MAX) return false;
    const unsigned w = cols * 8u * scale, h = rows * 8u * scale;
    if (dst_size < (size_t)w * h * 4u) return false;
    uint8_t(*colors)[CG_SCREEN_W] = (uint8_t(*)[CG_SCREEN_W])work_colors;
    cg_screen_render(s, colors);
    for (unsigned y = 0; y < h; y++) {
        const uint8_t *src = colors[row * 8u + y / scale] + col * 8u;
        uint8_t *p = dst + (size_t)y * w * 4u;
        for (unsigned x = 0; x < w; x++, p += 4) cg_glyph_color_rgba(color_rgb, src[x / scale], p);
    }
    *w_px = w;
    *h_px = h;
    return true;
}

void cg_screen_usage(const st_CG_SCREEN_SRC *s, uint16_t use[CG_SCREEN_GLYPHS])
{
    memset(use, 0, CG_SCREEN_GLYPHS * sizeof(use[0]));
    for (unsigned row = 0; row < CG_SCREEN_ROWS; row++) {
        for (unsigned col = 0; col < CG_SCREEN_COLS; col++) {
            const unsigned off = cg_screen_cell_offset(s, col, row);
            use[((s->attr[off] & 0x80u) << 1) | s->chr[off]]++;
        }
    }
}

int cg_screen_glyph_to_index(unsigned glyph, unsigned sets, unsigned per_set, unsigned first_code)
{
    if (glyph >= CG_SCREEN_GLYPHS || (sets != 1u && sets != 2u) || per_set == 0u) return -1;
    const unsigned set = glyph >> 8, code = glyph & 0xFFu;
    if (set >= sets || code < first_code || code - first_code >= per_set) return -1;
    return (int)(set * per_set + (code - first_code));
}

int cg_screen_index_to_glyph(unsigned index, unsigned sets, unsigned per_set, unsigned first_code)
{
    if ((sets != 1u && sets != 2u) || per_set == 0u || index >= sets * per_set) return -1;
    const unsigned set = index / per_set, code = first_code + index % per_set;
    if (code > 0xFFu) return -1;
    return (int)(set * 256u + code);
}
