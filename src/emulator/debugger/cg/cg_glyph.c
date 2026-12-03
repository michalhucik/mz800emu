/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_glyph.c
 * @brief Znaky znakového generátoru pro okno Character Generator: body, obraz, rozvržení, příznaky, rozdíl, export (viz cg_glyph.h).
 *
 * Čistý modul bez stavu, alokací a závislosti na emulátoru.
 *
 * @par Vlákna
 * Reentrantní; bez synchronizace.
 */

#include "emulator/debugger/cg/cg_glyph.h"

#include <string.h>

/**
 * @brief Mapa barvy stroje 0 až 7 na index tabulky barev displeje.
 *
 * Opis `c_MZ700_COLORMAP` z vykreslovače textu (`mz800_framebuffer.c`, `mz700_framebuffer.c`),
 * kde je pole statické.
 */
static const uint8_t c_CG_COLORMAP[8] = {0, 9, 10, 11, 12, 13, 14, 15};

uint8_t cg_glyph_reverse(uint8_t b)
{
    uint8_t r = 0;
    for (unsigned i = 0; i < 8; i++) {
        r = (uint8_t)((r << 1) | (b & 1u));
        b >>= 1;
    }
    return r;
}

bool cg_glyph_dot(const st_CG_FONT *f, unsigned ch, unsigned x, unsigned y)
{
    if (!f || !f->data || ch >= f->chars || x > 7u || y > 7u) return false;
    const uint8_t b = f->data[ch * CG_CHAR_BYTES + y];
    /* vykreslovač posouvá masku řádku doprava a první bod bere z bitu 0 */
    const unsigned bit = (f->order == CG_BIT7_LEFT) ? (7u - x) : x;
    return ((b >> bit) & 1u) != 0;
}

void cg_glyph_render_char(const st_CG_FONT *f, unsigned ch, const uint8_t ink[4], const uint8_t paper[4], uint8_t *dst, size_t stride)
{
    for (unsigned y = 0; y < 8u; y++) {
        uint8_t *row = dst + (size_t)y * stride;
        for (unsigned x = 0; x < 8u; x++) memcpy(row + x * 4u, cg_glyph_dot(f, ch, x, y) ? ink : paper, 4);
    }
}

uint8_t cg_glyph_color_to_igrb(unsigned color)
{
    return c_CG_COLORMAP[color & 7u];
}

void cg_glyph_color_rgba(const uint32_t color_rgb[16], unsigned color, uint8_t out[4])
{
    const uint32_t rgb = color_rgb[cg_glyph_color_to_igrb(color)];
    out[0] = (uint8_t)((rgb >> 16) & 0xFFu);
    out[1] = (uint8_t)((rgb >> 8) & 0xFFu);
    out[2] = (uint8_t)(rgb & 0xFFu);
    out[3] = 0xFF;
}

/* ================================================================
 * Rozvržení archu
 * ================================================================ */

bool cg_sheet_valid(const st_CG_SHEET *s)
{
    if (!s) return false;
    if (s->sets < 1u || s->sets > 2u) return false;
    if (s->per_set < 1u || s->sets * s->per_set > CG_CHARS_MAX) return false;
    if (s->width < CG_SHEET_WIDTH_MIN || s->width > CG_SHEET_WIDTH_MAX) return false;
    if (s->place != CG_SETS_STACKED && s->place != CG_SETS_SIDE) return false;
    return true;
}

/**
 * @brief Počet řádků jedné sady (ceil(per_set / width)).
 * @param s Platné rozvržení.
 * @return Řádky sady.
 */
static unsigned cg_sheet_set_rows(const st_CG_SHEET *s)
{
    return (s->per_set + s->width - 1u) / s->width;
}

unsigned cg_sheet_cols(const st_CG_SHEET *s)
{
    if (!cg_sheet_valid(s)) return 0;
    return (s->place == CG_SETS_SIDE) ? s->sets * s->width : s->width;
}

unsigned cg_sheet_rows(const st_CG_SHEET *s)
{
    if (!cg_sheet_valid(s)) return 0;
    const unsigned r = cg_sheet_set_rows(s);
    return (s->place == CG_SETS_SIDE) ? r : s->sets * r;
}

int cg_sheet_char_at(const st_CG_SHEET *s, unsigned col, unsigned row)
{
    if (!cg_sheet_valid(s)) return -1;
    unsigned set, c, r;
    if (s->place == CG_SETS_SIDE) {
        set = col / s->width;
        c = col % s->width;
        r = row;
        if (r >= cg_sheet_set_rows(s)) return -1;
    } else {
        const unsigned sr = cg_sheet_set_rows(s);
        if (col >= s->width) return -1;
        set = row / sr;
        c = col;
        r = row % sr;
    }
    if (set >= s->sets) return -1;
    const unsigned i = r * s->width + c;
    if (i >= s->per_set) return -1;
    return (int)(set * s->per_set + i);
}

bool cg_sheet_pos_of(const st_CG_SHEET *s, unsigned ch, unsigned *col, unsigned *row)
{
    if (!cg_sheet_valid(s) || ch >= s->sets * s->per_set) return false;
    const unsigned set = ch / s->per_set;
    const unsigned i = ch % s->per_set;
    if (s->place == CG_SETS_SIDE) {
        *col = set * s->width + i % s->width;
        *row = i / s->width;
    } else {
        *col = i % s->width;
        *row = set * cg_sheet_set_rows(s) + i / s->width;
    }
    return true;
}

void cg_sheet_render(const st_CG_FONT *f, const st_CG_SHEET *s, const uint8_t ink[4], const uint8_t paper[4], const uint8_t empty[4], uint8_t *dst,
                     size_t stride)
{
    const unsigned cols = cg_sheet_cols(s), rows = cg_sheet_rows(s);
    for (unsigned r = 0; r < rows; r++) {
        for (unsigned c = 0; c < cols; c++) {
            uint8_t *cell = dst + (size_t)r * 8u * stride + (size_t)c * 32u;
            const int ch = cg_sheet_char_at(s, c, r);
            if (ch >= 0 && (unsigned)ch < f->chars) {
                cg_glyph_render_char(f, (unsigned)ch, ink, paper, cell, stride);
            } else {
                for (unsigned y = 0; y < 8u; y++)
                    for (unsigned x = 0; x < 8u; x++) memcpy(cell + (size_t)y * stride + x * 4u, empty, 4);
            }
        }
    }
}

/* ================================================================
 * Příznaky a rozdíl
 * ================================================================ */

void cg_glyph_scan(const st_CG_FONT *f, const uint8_t *ref, size_t ref_size, const uint16_t *ref_of, const uint8_t *prev, uint8_t *flags)
{
    static const uint8_t k_zero[CG_CHAR_BYTES] = {0};
    for (unsigned c = 0; c < f->chars; c++) {
        const uint8_t *d = f->data + (size_t)c * CG_CHAR_BYTES;
        uint8_t fl = 0;
        if (memcmp(d, k_zero, CG_CHAR_BYTES) == 0) fl |= CG_F_BLANK;
        if (ref) {
            const size_t off = ref_of ? (size_t)ref_of[c] : (size_t)c * CG_CHAR_BYTES;
            if (off + CG_CHAR_BYTES <= ref_size && memcmp(d, ref + off, CG_CHAR_BYTES) != 0) fl |= CG_F_DIFFERS;
        }
        if (prev && memcmp(d, prev + (size_t)c * CG_CHAR_BYTES, CG_CHAR_BYTES) != 0) fl |= CG_F_CHANGED;
        flags[c] = fl;
    }
}

unsigned cg_glyph_diff(const uint8_t *a, const uint8_t *b, unsigned chars, uint8_t *bits)
{
    if (bits) memset(bits, 0, (chars + 7u) / 8u);
    unsigned n = 0;
    for (unsigned c = 0; c < chars; c++) {
        if (memcmp(a + (size_t)c * CG_CHAR_BYTES, b + (size_t)c * CG_CHAR_BYTES, CG_CHAR_BYTES) != 0) {
            n++;
            if (bits) bits[c / 8u] |= (uint8_t)(1u << (c & 7u));
        }
    }
    return n;
}

unsigned cg_glyph_diff_dots(const uint8_t a[CG_CHAR_BYTES], const uint8_t b[CG_CHAR_BYTES])
{
    unsigned n = 0;
    for (unsigned y = 0; y < CG_CHAR_BYTES; y++) {
        uint8_t x = (uint8_t)(a[y] ^ b[y]);
        while (x) {
            n += x & 1u;
            x >>= 1;
        }
    }
    return n;
}

/* ================================================================
 * Export obrazu
 * ================================================================ */

bool cg_export_size(const st_CG_SHEET *s, unsigned col0, unsigned row0, unsigned w, unsigned h, unsigned scale, bool grid, unsigned *w_px,
                    unsigned *h_px)
{
    if (!cg_sheet_valid(s) || scale < 1u || scale > CG_EXPORT_SCALE_MAX || w < 1u || h < 1u) return false;
    const unsigned cols = cg_sheet_cols(s), rows = cg_sheet_rows(s);
    if (col0 >= cols || row0 >= rows || w > cols - col0 || h > rows - row0) return false;
    *w_px = w * 8u * scale + (grid ? w - 1u : 0u);
    *h_px = h * 8u * scale + (grid ? h - 1u : 0u);
    return true;
}

bool cg_export_compose(const st_CG_FONT *f, const st_CG_SHEET *s, unsigned col0, unsigned row0, unsigned w, unsigned h, const uint8_t ink[4],
                       const uint8_t paper[4], unsigned scale, bool grid, uint8_t *dst, size_t dst_size)
{
    unsigned wp = 0, hp = 0;
    if (!cg_export_size(s, col0, row0, w, h, scale, grid, &wp, &hp)) return false;
    if ((size_t)wp * hp * 4u > dst_size) return false;
    const uint8_t gcol[4] = {(uint8_t)((CG_EXPORT_GRID_RGB >> 16) & 0xFFu), (uint8_t)((CG_EXPORT_GRID_RGB >> 8) & 0xFFu),
                             (uint8_t)(CG_EXPORT_GRID_RGB & 0xFFu), 0xFF};
    const uint8_t on[4] = {ink[0], ink[1], ink[2], 0xFF};
    const uint8_t off[4] = {paper[0], paper[1], paper[2], 0xFF};
    /* podklad: mřížka (mezi znaky zůstane jen ona) */
    for (size_t i = 0; i < (size_t)wp * hp; i++) memcpy(dst + i * 4u, gcol, 4);
    const unsigned step = 8u * scale + (grid ? 1u : 0u);
    for (unsigned r = 0; r < h; r++) {
        for (unsigned c = 0; c < w; c++) {
            const int ch = cg_sheet_char_at(s, col0 + c, row0 + r);
            const bool real = ch >= 0 && (unsigned)ch < f->chars;
            for (unsigned y = 0; y < 8u * scale; y++) {
                uint8_t *row = dst + ((size_t)(r * step + y) * wp + (size_t)c * step) * 4u;
                for (unsigned x = 0; x < 8u * scale; x++) {
                    const bool dot = real && cg_glyph_dot(f, (unsigned)ch, x / scale, y / scale);
                    memcpy(row + (size_t)x * 4u, dot ? on : off, 4);
                }
            }
        }
    }
    return true;
}
