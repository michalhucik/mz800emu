/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_edit.c
 * @brief Editace znaků PCG MZ-1500 pro okno PCG Editor (viz mz1500_pcg_edit.h).
 *
 * Množina změněných kódů se plní jen při skutečné změně bajtů: zápis jednoho bodu porovná
 * bajty tří rovin před a po, operace po znacích porovnají 24 bajtů znaku.
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra: testy se překládají
 * s `MZARCH=800` a modul si přikládají výčtem zdrojů.
 *
 * @par Vlákna
 * Bez stavu, reentrantní. Pomocné buffery (výplň, transformace) leží na zásobníku
 * (nejvýš 8 KB + 4 KB).
 */

#include <string.h>

#include "mz1500_pcg_edit.h"

/** @brief Maska kódu znaku (10 bitů). */
#define PCG_EDIT_CODE_MASK 0x3FFu
/** @brief Největší rozměr plochy plátna v bodech (šířka i výška). */
#define PCG_EDIT_DOTS_MAX  (PCG_EDIT_CANVAS_MAX * 8)


/* ===== Množina ===== */

void mz1500_pcg_edit_set_clear(st_PCG_EDIT_SET *s)
{
    memset(s->bits, 0, sizeof(s->bits));
}


void mz1500_pcg_edit_set_add(st_PCG_EDIT_SET *s, unsigned code)
{
    if (code >= MZ1500_PCG_CHARS) return;
    s->bits[code >> 3] |= (uint8_t)(1u << (code & 7u));
}


bool mz1500_pcg_edit_set_has(const st_PCG_EDIT_SET *s, unsigned code)
{
    if (code >= MZ1500_PCG_CHARS) return false;
    return (s->bits[code >> 3] & (1u << (code & 7u))) != 0;
}


unsigned mz1500_pcg_edit_set_count(const st_PCG_EDIT_SET *s)
{
    unsigned n = 0;
    for (unsigned i = 0; i < sizeof(s->bits); i++) {
        for (uint8_t b = s->bits[i]; b != 0; b &= (uint8_t)(b - 1u)) n++;
    }
    return n;
}


void mz1500_pcg_edit_set_union(st_PCG_EDIT_SET *dst, const st_PCG_EDIT_SET *src)
{
    for (unsigned i = 0; i < sizeof(dst->bits); i++) dst->bits[i] |= src->bits[i];
}


unsigned mz1500_pcg_edit_set_runs(const st_PCG_EDIT_SET *s, st_PCG_EDIT_RUN runs[PCG_EDIT_RUNS_MAX])
{
    unsigned n = 0;
    unsigned c = 0;
    while (c < MZ1500_PCG_CHARS) {
        if (!mz1500_pcg_edit_set_has(s, c)) {
            c++;
            continue;
        }
        const unsigned first = c;
        while (c < MZ1500_PCG_CHARS && mz1500_pcg_edit_set_has(s, c)) c++;
        /* úseky odděluje aspoň jeden chybějící kód, víc než 512 jich tedy být nemůže */
        runs[n].first = (uint16_t)first;
        runs[n].count = (uint16_t)(c - first);
        n++;
    }
    return n;
}


/* ===== Bajty znaku ===== */

void mz1500_pcg_edit_char_get(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code,
                              uint8_t out[PCG_EDIT_CHAR_BYTES])
{
    const unsigned off = (code & PCG_EDIT_CODE_MASK) * 8u;
    for (unsigned p = 0; p < 3; p++) memcpy(&out[p * 8u], &plane[p][off], 8);
}


void mz1500_pcg_edit_char_set(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code,
                              const uint8_t in[PCG_EDIT_CHAR_BYTES], st_PCG_EDIT_SET *changed)
{
    const unsigned c = code & PCG_EDIT_CODE_MASK;
    const unsigned off = c * 8u;
    bool diff = false;
    for (unsigned p = 0; p < 3; p++) {
        if (memcmp(&plane[p][off], &in[p * 8u], 8) != 0) {
            memcpy(&plane[p][off], &in[p * 8u], 8);
            diff = true;
        }
    }
    if (diff && changed) mz1500_pcg_edit_set_add(changed, c);
}


/* ===== Plátno ===== */

bool mz1500_pcg_edit_canvas_from_sheet(st_PCG_EDIT_CANVAS *cv, const st_PCG_VIEW_ARRANGE *a,
                                       unsigned col0, unsigned row0, unsigned w, unsigned h)
{
    if (w < 1 || w > PCG_EDIT_CANVAS_MAX || h < 1 || h > PCG_EDIT_CANVAS_MAX) return false;
    if (a->width == 0 || a->rows == 0) return false;
    if (col0 >= a->width || row0 >= a->rows) return false;
    if (w > a->width - col0 || h > a->rows - row0) return false;

    cv->w = w;
    cv->h = h;
    for (unsigned y = 0; y < PCG_EDIT_CANVAS_MAX; y++) {
        for (unsigned x = 0; x < PCG_EDIT_CANVAS_MAX; x++) {
            cv->code[y][x] = (x < w && y < h)
                ? (int16_t)mz1500_pcg_view_layout_code_at(a, col0 + x, row0 + y)
                : (int16_t)-1;
        }
    }
    return true;
}


unsigned mz1500_pcg_edit_canvas_chars(const st_PCG_EDIT_CANVAS *cv)
{
    unsigned n = 0;
    for (unsigned y = 0; y < cv->h && y < PCG_EDIT_CANVAS_MAX; y++) {
        for (unsigned x = 0; x < cv->w && x < PCG_EDIT_CANVAS_MAX; x++) {
            if (cv->code[y][x] >= 0) n++;
        }
    }
    return n;
}


/**
 * @brief Kód znaku pod bodem plátna.
 * @param cv Plátno.
 * @param x  Sloupec bodu.
 * @param y  Řádek bodu.
 * @return Kód 0 až 3FFh, nebo -1 pro bod mimo plochu a v prázdném místě.
 */
static int pcg_edit_code_at(const st_PCG_EDIT_CANVAS *cv, int x, int y)
{
    if (x < 0 || y < 0) return -1;
    if ((unsigned)x >= cv->w * 8u || (unsigned)y >= cv->h * 8u) return -1;
    if (cv->w > PCG_EDIT_CANVAS_MAX || cv->h > PCG_EDIT_CANVAS_MAX) return -1;
    return cv->code[(unsigned)y / 8u][(unsigned)x / 8u];
}


uint8_t mz1500_pcg_edit_get(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                            int x, int y)
{
    const int code = pcg_edit_code_at(cv, x, y);
    if (code < 0) return PCG_EDIT_NONE;
    return mz1500_pcg_view_pixel_index(plane, (unsigned)code, (unsigned)x & 7u, (unsigned)y & 7u);
}


bool mz1500_pcg_edit_put(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv, int x, int y,
                         unsigned index, st_PCG_EDIT_SET *changed)
{
    const int code = pcg_edit_code_at(cv, x, y);
    if (code < 0) return false;
    const unsigned off = (unsigned)code * 8u + ((unsigned)y & 7u);
    const uint8_t bit = (uint8_t)(0x80u >> ((unsigned)x & 7u));
    bool diff = false;
    for (unsigned p = 0; p < 3; p++) {
        const uint8_t old = plane[p][off];
        const uint8_t val = (index & (1u << p)) ? (uint8_t)(old | bit) : (uint8_t)(old & (uint8_t)~bit);
        if (val != old) {
            plane[p][off] = val;
            diff = true;
        }
    }
    if (diff && changed) mz1500_pcg_edit_set_add(changed, (unsigned)code);
    return true;
}


void mz1500_pcg_edit_line(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                          int x0, int y0, int x1, int y1, unsigned index, st_PCG_EDIT_SET *changed)
{
    /* Bresenham pro všechny oktanty (celočíselná chyba e = dx + dy, dy záporné) */
    const int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    const int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    int x = x0, y = y0;
    for (;;) {
        (void)mz1500_pcg_edit_put(plane, cv, x, y, index, changed);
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


void mz1500_pcg_edit_rect(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                          int x0, int y0, int x1, int y1, unsigned index, bool filled, st_PCG_EDIT_SET *changed)
{
    const int xa = (x0 < x1) ? x0 : x1, xb = (x0 < x1) ? x1 : x0;
    const int ya = (y0 < y1) ? y0 : y1, yb = (y0 < y1) ? y1 : y0;
    /* omezení na plochu plátna (body mimo by put stejně přeskočil, jen zbytečně dlouho) */
    const int cxa = (xa < 0) ? 0 : xa, cxb = (xb > PCG_EDIT_DOTS_MAX - 1) ? PCG_EDIT_DOTS_MAX - 1 : xb;
    const int cya = (ya < 0) ? 0 : ya, cyb = (yb > PCG_EDIT_DOTS_MAX - 1) ? PCG_EDIT_DOTS_MAX - 1 : yb;
    for (int y = cya; y <= cyb; y++) {
        for (int x = cxa; x <= cxb; x++) {
            const bool edge = (x == xa || x == xb || y == ya || y == yb);
            if (filled || edge) (void)mz1500_pcg_edit_put(plane, cv, x, y, index, changed);
        }
    }
}


unsigned mz1500_pcg_edit_fill(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                              int x, int y, unsigned index, st_PCG_EDIT_SET *changed)
{
    const unsigned target = index & 7u;
    const uint8_t from = mz1500_pcg_edit_get(plane, cv, x, y);
    if (from == PCG_EDIT_NONE || from == target) return 0;

    /* Bod se obarví hned při vložení do zásobníku, takže každý bod vstoupí nejvýš jednou
     * (zásobník nejvýš 64 x 64 bodů). */
    uint16_t stack[PCG_EDIT_DOTS_MAX * PCG_EDIT_DOTS_MAX];
    unsigned sp = 0, count = 0;
    (void)mz1500_pcg_edit_put(plane, cv, x, y, target, changed);
    stack[sp++] = (uint16_t)(((unsigned)y << 8) | (unsigned)x);
    count++;
    while (sp > 0) {
        const uint16_t v = stack[--sp];
        const int px = v & 0xFF, py = v >> 8;
        static const int ndx[4] = {-1, 1, 0, 0};
        static const int ndy[4] = {0, 0, -1, 1};
        for (unsigned i = 0; i < 4; i++) {
            const int nx = px + ndx[i], ny = py + ndy[i];
            if (mz1500_pcg_edit_get(plane, cv, nx, ny) != from) continue;
            (void)mz1500_pcg_edit_put(plane, cv, nx, ny, target, changed);
            stack[sp++] = (uint16_t)(((unsigned)ny << 8) | (unsigned)nx);
            count++;
        }
    }
    return count;
}


bool mz1500_pcg_edit_transform(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_CANVAS *cv,
                               en_PCG_EDIT_XFORM op, st_PCG_EDIT_SET *changed)
{
    if (cv->w < 1 || cv->w > PCG_EDIT_CANVAS_MAX || cv->h < 1 || cv->h > PCG_EDIT_CANVAS_MAX) return false;
    if (op == PCG_EDIT_ROTATE_CW && cv->w != cv->h) return false;
    if ((int)op < (int)PCG_EDIT_FLIP_H || (int)op > (int)PCG_EDIT_SHIFT_DOWN) return false;

    const int W = (int)cv->w * 8, H = (int)cv->h * 8;
    uint8_t src[PCG_EDIT_DOTS_MAX][PCG_EDIT_DOTS_MAX];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            const uint8_t v = mz1500_pcg_edit_get(plane, cv, x, y);
            src[y][x] = (v == PCG_EDIT_NONE) ? 0u : v;   /* prázdné místo dává index 0 */
        }
    }
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int sx = x, sy = y;
            switch (op) {
                case PCG_EDIT_FLIP_H:      sx = W - 1 - x; break;
                case PCG_EDIT_FLIP_V:      sy = H - 1 - y; break;
                case PCG_EDIT_ROTATE_CW:   sx = y; sy = W - 1 - x; break;
                case PCG_EDIT_SHIFT_LEFT:  sx = (x + 1) % W; break;
                case PCG_EDIT_SHIFT_RIGHT: sx = (x + W - 1) % W; break;
                case PCG_EDIT_SHIFT_UP:    sy = (y + 1) % H; break;
                case PCG_EDIT_SHIFT_DOWN:  sy = (y + H - 1) % H; break;
                default: break;
            }
            /* cíl v prázdném místě put přeskočí (bod se zahodí) */
            (void)mz1500_pcg_edit_put(plane, cv, x, y, src[sy][sx], changed);
        }
    }
    return true;
}


/* ===== Operace po znacích ===== */

void mz1500_pcg_edit_clear(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const uint16_t *codes, unsigned n,
                           st_PCG_EDIT_SET *changed)
{
    static const uint8_t zero[PCG_EDIT_CHAR_BYTES] = {0};
    for (unsigned i = 0; i < n; i++) {
        if (codes[i] >= MZ1500_PCG_CHARS) continue;
        mz1500_pcg_edit_char_set(plane, codes[i], zero, changed);
    }
}


void mz1500_pcg_edit_invert(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const uint16_t *codes, unsigned n,
                            unsigned plane_mask, st_PCG_EDIT_SET *changed)
{
    if ((plane_mask & 7u) == 0) return;
    for (unsigned i = 0; i < n; i++) {
        if (codes[i] >= MZ1500_PCG_CHARS) continue;
        const unsigned off = (unsigned)codes[i] * 8u;
        for (unsigned p = 0; p < 3; p++) {
            if (!(plane_mask & (1u << p))) continue;
            for (unsigned r = 0; r < 8; r++) plane[p][off + r] ^= 0xFFu;
        }
        /* inverze vybrané roviny mění vždy aspoň jeden bajt */
        if (changed) mz1500_pcg_edit_set_add(changed, codes[i]);
    }
}


bool mz1500_pcg_edit_swap(uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned a, unsigned b, st_PCG_EDIT_SET *changed)
{
    if (a == b || a >= MZ1500_PCG_CHARS || b >= MZ1500_PCG_CHARS) return false;
    uint8_t ba[PCG_EDIT_CHAR_BYTES], bb[PCG_EDIT_CHAR_BYTES];
    mz1500_pcg_edit_char_get(plane, a, ba);
    mz1500_pcg_edit_char_get(plane, b, bb);
    mz1500_pcg_edit_char_set(plane, a, bb, changed);
    mz1500_pcg_edit_char_set(plane, b, ba, changed);
    return true;
}


/* ===== Schránka ===== */

bool mz1500_pcg_edit_clip_copy(st_PCG_EDIT_CLIP *clip, const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                               const st_PCG_VIEW_ARRANGE *a, unsigned col0, unsigned row0, unsigned w, unsigned h)
{
    if (w == 0 || h == 0 || a->width == 0 || a->rows == 0) return false;
    if (col0 >= a->width || row0 >= a->rows) return false;
    if (w > a->width - col0 || h > a->rows - row0) return false;
    if ((size_t)w * h > PCG_EDIT_CLIP_MAX) return false;

    clip->w = w;
    clip->h = h;
    for (unsigned y = 0; y < h; y++) {
        for (unsigned x = 0; x < w; x++) {
            const unsigned i = y * w + x;
            const int code = mz1500_pcg_view_layout_code_at(a, col0 + x, row0 + y);
            clip->has[i] = (code >= 0) ? 1u : 0u;
            if (code >= 0) mz1500_pcg_edit_char_get(plane, (unsigned)code, clip->data[i]);
            else memset(clip->data[i], 0, PCG_EDIT_CHAR_BYTES);
        }
    }
    clip->valid = true;
    return true;
}


bool mz1500_pcg_edit_clip_paste(const st_PCG_EDIT_CLIP *clip, uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                                const st_PCG_VIEW_ARRANGE *a, unsigned col0, unsigned row0, st_PCG_EDIT_SET *changed)
{
    if (!clip->valid || clip->w == 0 || clip->h == 0 || (size_t)clip->w * clip->h > PCG_EDIT_CLIP_MAX) return false;
    if (a->width == 0 || a->rows == 0) return false;
    if (col0 >= a->width || row0 >= a->rows) return false;
    if (clip->w > a->width - col0 || clip->h > a->rows - row0) return false;

    for (unsigned y = 0; y < clip->h; y++) {
        for (unsigned x = 0; x < clip->w; x++) {
            const unsigned i = y * clip->w + x;
            if (!clip->has[i]) continue;
            const int code = mz1500_pcg_view_layout_code_at(a, col0 + x, row0 + y);
            if (code < 0) continue;
            mz1500_pcg_edit_char_set(plane, (unsigned)code, clip->data[i], changed);
        }
    }
    return true;
}
