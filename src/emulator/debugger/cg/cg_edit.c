/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_edit.c
 * @brief Editace znaků znakového generátoru pro okno Character Generator (viz cg_edit.h).
 *
 * Množina změněných znaků se plní jen při skutečné změně bajtů: zápis bodu porovná bajt řádku
 * před a po, operace po znacích porovnají 8 bajtů znaku.
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra (je v jádře všech binárek
 * i v testech typu STANDALONE).
 *
 * @par Vlákna
 * Bez stavu, reentrantní. Pomocné buffery (výplň 8 KB, transformace 4 KB) leží na zásobníku.
 */

#include <string.h>

#include "emulator/debugger/cg/cg_edit.h"

/** @brief Největší rozměr plochy plátna v bodech (šířka i výška). */
#define CG_EDIT_DOTS_MAX (CG_EDIT_CANVAS_MAX * 8u)

/* ================================================================
 * Množina
 * ================================================================ */

void cg_charset_clear(st_CG_CHARSET *s)
{
    memset(s->bits, 0, sizeof(s->bits));
}

void cg_charset_add(st_CG_CHARSET *s, unsigned ch)
{
    if (ch >= CG_CHARS_MAX) return;
    s->bits[ch >> 3] |= (uint8_t)(1u << (ch & 7u));
}

bool cg_charset_has(const st_CG_CHARSET *s, unsigned ch)
{
    if (ch >= CG_CHARS_MAX) return false;
    return (s->bits[ch >> 3] & (1u << (ch & 7u))) != 0;
}

unsigned cg_charset_count(const st_CG_CHARSET *s)
{
    unsigned n = 0;
    for (unsigned i = 0; i < sizeof(s->bits); i++) {
        for (unsigned b = s->bits[i]; b != 0; b &= b - 1u) n++;
    }
    return n;
}

void cg_charset_union(st_CG_CHARSET *dst, const st_CG_CHARSET *src)
{
    for (unsigned i = 0; i < sizeof(dst->bits); i++) dst->bits[i] |= src->bits[i];
}

unsigned cg_charset_runs(const st_CG_CHARSET *s, st_CG_RUN runs[CG_EDIT_RUNS_MAX])
{
    unsigned n = 0;
    unsigned c = 0;
    while (c < CG_CHARS_MAX) {
        if (!cg_charset_has(s, c)) {
            c++;
            continue;
        }
        const unsigned first = c;
        while (c < CG_CHARS_MAX && cg_charset_has(s, c)) c++;
        /* úseky odděluje aspoň jeden chybějící znak, víc než CG_EDIT_RUNS_MAX jich být nemůže */
        runs[n].first = (uint16_t)first;
        runs[n].count = (uint16_t)(c - first);
        n++;
    }
    return n;
}

/* ================================================================
 * Bajty znaku
 * ================================================================ */

/**
 * @brief Zapíše 8 bajtů znaku; do množiny ho přidá jen při skutečné změně.
 * @param d       Sada.
 * @param ch      Index znaku (< `d->chars`).
 * @param in      Nové bajty.
 * @param changed Změněné znaky; smí být NULL.
 */
static void cg_edit_char_set(st_CG_DATA *d, unsigned ch, const uint8_t in[CG_CHAR_BYTES], st_CG_CHARSET *changed)
{
    uint8_t *p = &d->data[ch * CG_CHAR_BYTES];
    if (memcmp(p, in, CG_CHAR_BYTES) == 0) return;
    memcpy(p, in, CG_CHAR_BYTES);
    if (changed) cg_charset_add(changed, ch);
}

/**
 * @brief Bajty znaku převedené z pořadí bitů @p from do pořadí @p to.
 * @param in   Bajty ve zdrojovém pořadí.
 * @param from Pořadí zdroje.
 * @param to   Pořadí cíle.
 * @param[out] out Bajty v cílovém pořadí.
 */
static void cg_edit_convert(const uint8_t in[CG_CHAR_BYTES], en_CG_BITORDER from, en_CG_BITORDER to, uint8_t out[CG_CHAR_BYTES])
{
    for (unsigned y = 0; y < CG_CHAR_BYTES; y++) out[y] = (from == to) ? in[y] : cg_glyph_reverse(in[y]);
}

/* ================================================================
 * Plátno
 * ================================================================ */

bool cg_canvas_from_sheet(st_CG_CANVAS *cv, const st_CG_SHEET *s, unsigned col0, unsigned row0, unsigned w, unsigned h)
{
    if (!cg_sheet_valid(s)) return false;
    if (w < 1u || w > CG_EDIT_CANVAS_MAX || h < 1u || h > CG_EDIT_CANVAS_MAX) return false;
    const unsigned cols = cg_sheet_cols(s), rows = cg_sheet_rows(s);
    if (col0 >= cols || row0 >= rows || w > cols - col0 || h > rows - row0) return false;
    cv->w = w;
    cv->h = h;
    for (unsigned y = 0; y < CG_EDIT_CANVAS_MAX; y++) {
        for (unsigned x = 0; x < CG_EDIT_CANVAS_MAX; x++) {
            cv->ch[y][x] = (x < w && y < h) ? (int16_t)cg_sheet_char_at(s, col0 + x, row0 + y) : (int16_t)-1;
        }
    }
    return true;
}

unsigned cg_canvas_chars(const st_CG_CANVAS *cv)
{
    unsigned n = 0;
    for (unsigned y = 0; y < cv->h && y < CG_EDIT_CANVAS_MAX; y++) {
        for (unsigned x = 0; x < cv->w && x < CG_EDIT_CANVAS_MAX; x++) {
            if (cv->ch[y][x] >= 0) n++;
        }
    }
    return n;
}

/**
 * @brief Index znaku pod bodem plátna.
 * @param cv    Plátno.
 * @param chars Počet znaků sady.
 * @param x     Sloupec bodu.
 * @param y     Řádek bodu.
 * @return Index znaku; -1 = bod mimo plochu, v prázdném místě nebo znak mimo sadu.
 */
static int cg_edit_char_at(const st_CG_CANVAS *cv, unsigned chars, int x, int y)
{
    if (x < 0 || y < 0) return -1;
    if (cv->w > CG_EDIT_CANVAS_MAX || cv->h > CG_EDIT_CANVAS_MAX) return -1;
    if ((unsigned)x >= cv->w * 8u || (unsigned)y >= cv->h * 8u) return -1;
    const int ch = cv->ch[(unsigned)y / 8u][(unsigned)x / 8u];
    if (ch < 0 || (unsigned)ch >= chars) return -1;
    return ch;
}

/**
 * @brief Maska bitu sloupce bodu podle pořadí bitů.
 * @param order Pořadí bitů.
 * @param x     Sloupec bodu (použijí se dolní 3 bity).
 * @return Maska.
 */
static uint8_t cg_edit_mask(en_CG_BITORDER order, unsigned x)
{
    return (order == CG_BIT7_LEFT) ? (uint8_t)(0x80u >> (x & 7u)) : (uint8_t)(1u << (x & 7u));
}

int cg_edit_get(const st_CG_FONT *f, const st_CG_CANVAS *cv, int x, int y)
{
    const int ch = cg_edit_char_at(cv, f->chars, x, y);
    if (ch < 0) return -1;
    const uint8_t b = f->data[(unsigned)ch * CG_CHAR_BYTES + ((unsigned)y & 7u)];
    return (b & cg_edit_mask(f->order, (unsigned)x)) ? 1 : 0;
}

bool cg_edit_put(st_CG_DATA *d, const st_CG_CANVAS *cv, int x, int y, bool on, st_CG_CHARSET *changed)
{
    const int ch = cg_edit_char_at(cv, d->chars, x, y);
    if (ch < 0) return false;
    uint8_t *p = &d->data[(unsigned)ch * CG_CHAR_BYTES + ((unsigned)y & 7u)];
    const uint8_t m = cg_edit_mask(d->order, (unsigned)x);
    const uint8_t v = on ? (uint8_t)(*p | m) : (uint8_t)(*p & (uint8_t)~m);
    if (v != *p) {
        *p = v;
        if (changed) cg_charset_add(changed, (unsigned)ch);
    }
    return true;
}

void cg_edit_line(st_CG_DATA *d, const st_CG_CANVAS *cv, int x0, int y0, int x1, int y1, bool on, st_CG_CHARSET *changed)
{
    /* Bresenham pro všechny oktanty (celočíselná chyba e = dx + dy, dy záporné) */
    const int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    const int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    int x = x0, y = y0;
    for (;;) {
        (void)cg_edit_put(d, cv, x, y, on, changed);
        if (x == x1 && y == y1) break;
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

void cg_edit_rect(st_CG_DATA *d, const st_CG_CANVAS *cv, int x0, int y0, int x1, int y1, bool on, bool filled, st_CG_CHARSET *changed)
{
    const int xa = (x0 < x1) ? x0 : x1, xb = (x0 < x1) ? x1 : x0;
    const int ya = (y0 < y1) ? y0 : y1, yb = (y0 < y1) ? y1 : y0;
    /* omezení na největší plochu (body mimo by put stejně přeskočil, jen zbytečně dlouho) */
    const int lim = (int)CG_EDIT_DOTS_MAX - 1;
    const int cxa = (xa < 0) ? 0 : xa, cxb = (xb > lim) ? lim : xb;
    const int cya = (ya < 0) ? 0 : ya, cyb = (yb > lim) ? lim : yb;
    for (int y = cya; y <= cyb; y++) {
        for (int x = cxa; x <= cxb; x++) {
            const bool edge = (x == xa || x == xb || y == ya || y == yb);
            if (filled || edge) (void)cg_edit_put(d, cv, x, y, on, changed);
        }
    }
}

unsigned cg_edit_fill(st_CG_DATA *d, const st_CG_CANVAS *cv, int x, int y, bool on, st_CG_CHARSET *changed)
{
    const st_CG_FONT f = {d->data, d->chars, d->order};
    const int from = cg_edit_get(&f, cv, x, y);
    const int target = on ? 1 : 0;
    if (from < 0 || from == target) return 0;

    /* Bod se změní hned při vložení do zásobníku, takže každý bod vstoupí nejvýš jednou
     * (zásobník nejvýš 64 x 64 bodů). */
    uint16_t stack[CG_EDIT_DOTS_MAX * CG_EDIT_DOTS_MAX];
    unsigned sp = 0, count = 0;
    (void)cg_edit_put(d, cv, x, y, on, changed);
    stack[sp++] = (uint16_t)(((unsigned)y << 8) | (unsigned)x);
    count++;
    static const int ndx[4] = {-1, 1, 0, 0};
    static const int ndy[4] = {0, 0, -1, 1};
    while (sp > 0) {
        const uint16_t v = stack[--sp];
        const int px = v & 0xFF, py = v >> 8;
        for (unsigned i = 0; i < 4; i++) {
            const int nx = px + ndx[i], ny = py + ndy[i];
            if (cg_edit_get(&f, cv, nx, ny) != from) continue;
            (void)cg_edit_put(d, cv, nx, ny, on, changed);
            stack[sp++] = (uint16_t)(((unsigned)ny << 8) | (unsigned)nx);
            count++;
        }
    }
    return count;
}

bool cg_edit_transform(st_CG_DATA *d, const st_CG_CANVAS *cv, en_CG_XFORM op, st_CG_CHARSET *changed)
{
    if (cv->w < 1u || cv->w > CG_EDIT_CANVAS_MAX || cv->h < 1u || cv->h > CG_EDIT_CANVAS_MAX) return false;
    if ((int)op < (int)CG_XFORM_FLIP_H || (int)op > (int)CG_XFORM_SHIFT_DOWN) return false;
    if (op == CG_XFORM_ROTATE_CW && cv->w != cv->h) return false;

    const st_CG_FONT f = {d->data, d->chars, d->order};
    const int W = (int)cv->w * 8, H = (int)cv->h * 8;
    uint8_t src[CG_EDIT_DOTS_MAX][CG_EDIT_DOTS_MAX];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            src[y][x] = (cg_edit_get(&f, cv, x, y) == 1) ? 1u : 0u; /* prázdné místo dává pozadí */
        }
    }
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int sx = x, sy = y;
            switch (op) {
                case CG_XFORM_FLIP_H:      sx = W - 1 - x; break;
                case CG_XFORM_FLIP_V:      sy = H - 1 - y; break;
                case CG_XFORM_ROTATE_CW:   sx = y; sy = W - 1 - x; break;
                case CG_XFORM_SHIFT_LEFT:  sx = (x + 1) % W; break;
                case CG_XFORM_SHIFT_RIGHT: sx = (x + W - 1) % W; break;
                case CG_XFORM_SHIFT_UP:    sy = (y + 1) % H; break;
                case CG_XFORM_SHIFT_DOWN:  sy = (y + H - 1) % H; break;
                default: break;
            }
            /* cíl v prázdném místě put přeskočí (bod se zahodí) */
            (void)cg_edit_put(d, cv, x, y, src[sy][sx] != 0, changed);
        }
    }
    return true;
}

/* ================================================================
 * Operace po znacích
 * ================================================================ */

void cg_edit_clear(st_CG_DATA *d, const uint16_t *chars, unsigned n, st_CG_CHARSET *changed)
{
    static const uint8_t zero[CG_CHAR_BYTES] = {0};
    for (unsigned i = 0; i < n; i++) {
        if (chars[i] >= d->chars) continue;
        cg_edit_char_set(d, chars[i], zero, changed);
    }
}

void cg_edit_invert(st_CG_DATA *d, const uint16_t *chars, unsigned n, st_CG_CHARSET *changed)
{
    for (unsigned i = 0; i < n; i++) {
        if (chars[i] >= d->chars) continue;
        uint8_t *p = &d->data[(unsigned)chars[i] * CG_CHAR_BYTES];
        for (unsigned y = 0; y < CG_CHAR_BYTES; y++) p[y] ^= 0xFFu;
        /* inverze mění vždy všech 8 bajtů */
        if (changed) cg_charset_add(changed, chars[i]);
    }
}

bool cg_edit_swap(st_CG_DATA *d, unsigned a, unsigned b, st_CG_CHARSET *changed)
{
    if (a == b || a >= d->chars || b >= d->chars) return false;
    uint8_t ba[CG_CHAR_BYTES], bb[CG_CHAR_BYTES];
    memcpy(ba, &d->data[a * CG_CHAR_BYTES], CG_CHAR_BYTES);
    memcpy(bb, &d->data[b * CG_CHAR_BYTES], CG_CHAR_BYTES);
    cg_edit_char_set(d, a, bb, changed);
    cg_edit_char_set(d, b, ba, changed);
    return true;
}

unsigned cg_edit_copy_from(st_CG_DATA *d, const uint16_t *chars, unsigned n, const uint8_t *ref, size_t ref_size, en_CG_BITORDER ref_order,
                           const uint16_t *ref_of, st_CG_CHARSET *changed)
{
    unsigned count = 0;
    for (unsigned i = 0; i < n; i++) {
        const unsigned c = chars[i];
        if (c >= d->chars) continue;
        const size_t off = ref_of ? (size_t)ref_of[c] : (size_t)c * CG_CHAR_BYTES;
        if (off + CG_CHAR_BYTES > ref_size) continue;
        uint8_t b[CG_CHAR_BYTES];
        cg_edit_convert(&ref[off], ref_order, d->order, b);
        if (memcmp(&d->data[c * CG_CHAR_BYTES], b, CG_CHAR_BYTES) == 0) continue;
        cg_edit_char_set(d, c, b, changed);
        count++;
    }
    return count;
}

/* ================================================================
 * Schránka
 * ================================================================ */

bool cg_clip_copy(st_CG_CLIP *clip, const st_CG_FONT *f, const st_CG_SHEET *s, unsigned col0, unsigned row0, unsigned w, unsigned h)
{
    if (!cg_sheet_valid(s) || w == 0 || h == 0) return false;
    const unsigned cols = cg_sheet_cols(s), rows = cg_sheet_rows(s);
    if (col0 >= cols || row0 >= rows || w > cols - col0 || h > rows - row0) return false;
    if ((size_t)w * h > CG_EDIT_CLIP_MAX) return false;

    clip->w = w;
    clip->h = h;
    for (unsigned y = 0; y < h; y++) {
        for (unsigned x = 0; x < w; x++) {
            const unsigned i = y * w + x;
            const int ch = cg_sheet_char_at(s, col0 + x, row0 + y);
            if (ch >= 0 && (unsigned)ch < f->chars) {
                clip->has[i] = 1u;
                cg_edit_convert(&f->data[(unsigned)ch * CG_CHAR_BYTES], f->order, CG_BIT0_LEFT, clip->data[i]);
            } else {
                clip->has[i] = 0u;
                memset(clip->data[i], 0, CG_CHAR_BYTES);
            }
        }
    }
    clip->valid = true;
    return true;
}

bool cg_clip_paste(const st_CG_CLIP *clip, st_CG_DATA *d, const st_CG_SHEET *s, unsigned col0, unsigned row0, st_CG_CHARSET *changed)
{
    if (!clip->valid || clip->w == 0 || clip->h == 0 || (size_t)clip->w * clip->h > CG_EDIT_CLIP_MAX) return false;
    if (!cg_sheet_valid(s)) return false;
    const unsigned cols = cg_sheet_cols(s), rows = cg_sheet_rows(s);
    if (col0 >= cols || row0 >= rows || clip->w > cols - col0 || clip->h > rows - row0) return false;

    for (unsigned y = 0; y < clip->h; y++) {
        for (unsigned x = 0; x < clip->w; x++) {
            const unsigned i = y * clip->w + x;
            if (!clip->has[i]) continue;
            const int ch = cg_sheet_char_at(s, col0 + x, row0 + y);
            if (ch < 0 || (unsigned)ch >= d->chars) continue;
            uint8_t b[CG_CHAR_BYTES];
            cg_edit_convert(clip->data[i], CG_BIT0_LEFT, d->order, b);
            cg_edit_char_set(d, (unsigned)ch, b, changed);
        }
    }
    return true;
}
