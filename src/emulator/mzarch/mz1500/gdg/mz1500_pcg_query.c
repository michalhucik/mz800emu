/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_query.c
 * @brief Dotazy nad kopií stavu PCG MZ-1500 pro nástroje MCP (viz mz1500_pcg_query.h).
 *
 * Modul skládá funkce modulů okna PCG Editor (mz1500_pcg_view.c, mz1500_pcg_screen.c), aby
 * nástroje MCP dávaly totéž co okno: arch a mapa se skládají týmž kódem, modul přidává jen
 * výběr rozsahu kódů, texty a převody.
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra: testy se překládají
 * s `MZARCH=800` a modul si přikládají výčtem zdrojů.
 *
 * @par Vlákna
 * Bez globálního stavu, reentrantní.
 */

#include <stdio.h>
#include <string.h>

#include "mz1500_pcg_query.h"

/** @brief Offset dolních 8 bitů kódu PCG ve VRAM (0D400h). */
#define PQ_VRAM_CODE 0x400u
/** @brief Offset atributů ve VRAM (0D800h). */
#define PQ_VRAM_ATTR 0x800u
/** @brief Offset PCGHI ve VRAM (0DC00h). */
#define PQ_VRAM_HI   0xC00u

/** @brief Největší zvětšení obrazu mapy (stejná mez jako u exportu archu). */
#define PQ_SCREEN_SCALE_MAX 8u


void mz1500_pcg_query_screen_src(const st_MZ1500_PCG_STATE *st, st_PCG_SCREEN_SRC *out)
{
    memset(out, 0, sizeof(*out));
    out->plane = (const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])st->plane;
    out->vram_text = st->vram;
    out->vram_code = st->vram + PQ_VRAM_CODE;
    out->vram_attr = st->vram + PQ_VRAM_ATTR;
    out->vram_hi = st->vram + PQ_VRAM_HI;
    out->cgrom = st->cgrom;
    out->palette = st->palette;
    out->dmd = st->dmd;
}


/**
 * @brief Najde text v tabulce přesných jmen.
 * @param s     Text; NULL = nenalezeno.
 * @param names Jména; index jména = hodnota výsledku.
 * @param n     Počet jmen.
 * @return Index 0 až n - 1, nebo -1.
 */
static int pq_find(const char *s, const char *const *names, int n)
{
    if (!s) return -1;
    for (int i = 0; i < n; i++) {
        if (strcmp(s, names[i]) == 0) return i;
    }
    return -1;
}


bool mz1500_pcg_query_view_from_str(const char *s, en_PCG_VIEW_PLANES *out)
{
    static const char *const names[4] = {"color", "blue", "red", "green"};
    static const en_PCG_VIEW_PLANES vals[4] = {PCG_VIEW_COLOR, PCG_VIEW_BLUE, PCG_VIEW_RED, PCG_VIEW_GREEN};
    const int i = pq_find(s, names, 4);
    if (i < 0) return false;
    *out = vals[i];
    return true;
}


bool mz1500_pcg_query_palette_from_str(const char *s, en_PCG_VIEW_PALETTE *out)
{
    static const char *const names[2] = {"machine", "identity"};
    static const en_PCG_VIEW_PALETTE vals[2] = {PCG_VIEW_PAL_MACHINE, PCG_VIEW_PAL_IDENTITY};
    const int i = pq_find(s, names, 2);
    if (i < 0) return false;
    *out = vals[i];
    return true;
}


bool mz1500_pcg_query_layers_from_str(const char *s, en_PCG_SCREEN_LAYERS *out)
{
    static const char *const names[3] = {"all", "pcg", "text"};
    static const en_PCG_SCREEN_LAYERS vals[3] = {PCG_SCREEN_LAYERS_ALL, PCG_SCREEN_LAYERS_PCG, PCG_SCREEN_LAYERS_TEXT};
    const int i = pq_find(s, names, 3);
    if (i < 0) return false;
    *out = vals[i];
    return true;
}


bool mz1500_pcg_query_layout(unsigned width, const char *sections, st_PCG_VIEW_LAYOUT *out)
{
    st_PCG_VIEW_LAYOUT l;
    memset(&l, 0, sizeof(l));
    if (!mz1500_pcg_view_layout_from_text(&l, sections)) return false;
    l.width = width;
    if (!mz1500_pcg_view_layout_valid(&l)) return false;
    *out = l;
    return true;
}


bool mz1500_pcg_query_rule_text(const st_PCG_VIEW_SECTION *s, char *out, size_t size)
{
    if (size == 0) return false;
    int n;
    switch (s->group) {
        case PCG_VIEW_GROUP_2X2_ROWS:
            n = snprintf(out, size, "2x2r");
            break;
        case PCG_VIEW_GROUP_2X2_COLS:
            n = snprintf(out, size, "2x2c");
            break;
        case PCG_VIEW_GROUP_CUSTOM:
            n = snprintf(out, size, "c%u,%u,%u,%u", s->gw, s->gh, s->step_x, s->step_y);
            break;
        case PCG_VIEW_GROUP_NONE:
        default:
            n = snprintf(out, size, "1x1");
            break;
    }
    return n >= 0 && (size_t)n < size;
}


bool mz1500_pcg_query_suggest_section(st_PCG_VIEW_LAYOUT *l, unsigned first, unsigned last, unsigned *last_used,
                                      unsigned *section)
{
    if (first > last || last >= MZ1500_PCG_CHARS) return false;
    if (l->nsections == 0 || l->nsections > PCG_VIEW_MAX_SECTIONS) return false;

    /* rozsah jen v úseku, do kterého padne first (okno počítá návrh vždy nad jedním úsekem) */
    const unsigned i = mz1500_pcg_view_layout_section_of(l, first);
    const unsigned end = (i + 1u < l->nsections) ? l->sec[i + 1u].from : (unsigned)MZ1500_PCG_CHARS;
    const unsigned used = (last < end) ? last : end - 1u;

    /* hranice na kopii: při neúspěchu zůstane rozvržení volajícího beze změny */
    st_PCG_VIEW_LAYOUT t = *l;
    if (!mz1500_pcg_view_layout_split_at(&t, first) || !mz1500_pcg_view_layout_split_at(&t, used + 1u)) return false;
    *l = t;
    *last_used = used;
    *section = mz1500_pcg_view_layout_section_of(&t, first);
    return true;
}


bool mz1500_pcg_query_sheet_rect(const st_PCG_VIEW_ARRANGE *a, unsigned first, unsigned last,
                                 st_MZ1500_PCG_QUERY_RECT *out)
{
    if (!a || a->rows == 0 || a->width == 0) return false;
    if (first > last || last >= MZ1500_PCG_CHARS) return false;
    unsigned c0 = ~0u, r0 = ~0u, c1 = 0, r1 = 0;
    for (unsigned k = first; k <= last; k++) {
        unsigned c, r;
        if (!mz1500_pcg_view_layout_pos_of(a, k, &c, &r)) return false;
        if (c < c0) c0 = c;
        if (c > c1) c1 = c;
        if (r < r0) r0 = r;
        if (r > r1) r1 = r;
    }
    out->col = c0;
    out->row = r0;
    out->cols = c1 - c0 + 1u;
    out->rows = r1 - r0 + 1u;
    return true;
}


bool mz1500_pcg_query_sheet_compose(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_VIEW_ARRANGE *a,
                                    const st_MZ1500_PCG_QUERY_RECT *r, unsigned first, unsigned last,
                                    en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4],
                                    unsigned scale, bool grid, bool transparent, uint8_t *dst)
{
    if (!mz1500_pcg_view_export_compose(plane, a, r->col, r->row, r->cols, r->rows, planes, colors, scale, grid,
                                        transparent, dst)) {
        return false;
    }
    unsigned w, h;
    mz1500_pcg_view_export_size(r->cols, r->rows, scale, grid, &w, &h);
    const size_t stride = (size_t)w * 4u;
    const unsigned step = 8u * scale + (grid ? 1u : 0u); /* vzdálenost začátků sousedních znaků */
    const uint8_t bg[4] = {0, 0, 0, (uint8_t)(transparent ? 0 : 0xFF)};

    /* pozice s kódem mimo rozsah: plocha znaku jako prázdné místo (čáry mřížky zůstanou) */
    for (unsigned rr = 0; rr < r->rows; rr++) {
        for (unsigned cc = 0; cc < r->cols; cc++) {
            const int code = mz1500_pcg_view_layout_code_at(a, r->col + cc, r->row + rr);
            if (code < 0 || (unsigned)code < first || (unsigned)code > last) {
                for (unsigned py = 0; py < 8u * scale; py++) {
                    uint8_t *o = dst + (size_t)(rr * step + py) * stride + (size_t)(cc * step) * 4u;
                    for (unsigned px = 0; px < 8u * scale; px++) memcpy(o + (size_t)px * 4u, bg, 4);
                }
            }
        }
    }
    return true;
}


/**
 * @brief Připojí text k výstupu se zkrácením jako snprintf.
 *
 * Délka @p len roste o celý text vždy; znaky se zapíší jen do `size - 1`. Výstup se tu
 * neukončuje nulou (to udělá pq_end()).
 *
 * @param out  Výstup; smí být NULL jen při @p size 0.
 * @param size Velikost výstupu.
 * @param[in,out] len Délka celého textu dosud.
 * @param s    Připojovaný text.
 */
static void pq_put(char *out, size_t size, size_t *len, const char *s)
{
    for (; *s; s++, (*len)++) {
        if (size && *len < size - 1u) out[*len] = *s;
    }
}

/**
 * @brief Ukončí výstup nulou na konci zapsané části.
 * @param out  Výstup; smí být NULL jen při @p size 0.
 * @param size Velikost výstupu.
 * @param len  Délka celého textu.
 * @return @p len.
 */
static size_t pq_end(char *out, size_t size, size_t len)
{
    if (size) out[len < size ? len : size - 1u] = 0;
    return len;
}


size_t mz1500_pcg_query_code_row(const st_PCG_VIEW_ARRANGE *a, const st_MZ1500_PCG_QUERY_RECT *r,
                                 unsigned row_in_rect, unsigned first, unsigned last, char *out, size_t size)
{
    size_t len = 0;
    if (row_in_rect >= r->rows || r->cols == 0) return pq_end(out, size, 0);
    for (unsigned c = 0; c < r->cols; c++) {
        const int code = mz1500_pcg_view_layout_code_at(a, r->col + c, r->row + row_in_rect);
        char tok[12];
        if (code < 0 || (unsigned)code < first || (unsigned)code > last) {
            memcpy(tok, "---", 4);
        } else {
            snprintf(tok, sizeof(tok), "%03X", (unsigned)code);
        }
        if (c) pq_put(out, size, &len, " ");
        pq_put(out, size, &len, tok);
    }
    return pq_end(out, size, len);
}


void mz1500_pcg_query_char_hex(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code,
                               char blue[17], char red[17], char green[17])
{
    static const char hex[] = "0123456789ABCDEF";
    char *const dst[3] = {blue, red, green};
    const size_t base = (size_t)(code & 0x3FFu) * 8u;
    for (unsigned p = 0; p < 3; p++) {
        for (unsigned y = 0; y < 8; y++) {
            const uint8_t b = plane[p][base + y];
            dst[p][y * 2u] = hex[b >> 4];
            dst[p][y * 2u + 1u] = hex[b & 0x0Fu];
        }
        dst[p][16] = 0;
    }
}


void mz1500_pcg_query_char_pixels(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code, char rows[8][9])
{
    for (unsigned y = 0; y < 8; y++) {
        for (unsigned x = 0; x < 8; x++) {
            rows[y][x] = (char)('0' + mz1500_pcg_view_pixel_index(plane, code, x, y));
        }
        rows[y][8] = 0;
    }
}


bool mz1500_pcg_query_char_from_pixels(const char *const rows[8], uint8_t out[MZ1500_PCG_QUERY_CHAR_BYTES])
{
    if (!rows) return false;
    uint8_t b[MZ1500_PCG_QUERY_CHAR_BYTES];
    memset(b, 0, sizeof(b));
    for (unsigned y = 0; y < 8; y++) {
        const char *s = rows[y];
        if (!s) return false;
        for (unsigned x = 0; x < 8; x++) {
            if (s[x] < '0' || s[x] > '7') return false; /* zahrnuje i konec textu před 8 znaky */
            const unsigned idx = (unsigned)(s[x] - '0');
            const uint8_t bit = (uint8_t)(0x80u >> x); /* bit 7 = levý bod */
            for (unsigned p = 0; p < 3; p++) {
                if ((idx >> p) & 1u) b[p * 8u + y] |= bit;
            }
        }
        if (s[8] != 0) return false;
    }
    memcpy(out, b, sizeof(b));
    return true;
}


/**
 * @brief Hodnota hex číslice.
 * @param ch Znak.
 * @return 0 až 15, nebo -1 pro jiný znak.
 */
static int pq_hex_digit(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}


bool mz1500_pcg_query_char_from_hex(const char *blue, const char *red, const char *green,
                                    uint8_t out[MZ1500_PCG_QUERY_CHAR_BYTES])
{
    const char *const src[3] = {blue, red, green};
    uint8_t b[MZ1500_PCG_QUERY_CHAR_BYTES];
    for (unsigned p = 0; p < 3; p++) {
        const char *s = src[p];
        if (!s) return false;
        for (unsigned i = 0; i < 8; i++) {
            const int hi = pq_hex_digit(s[i * 2u]);
            if (hi < 0) return false;
            const int lo = pq_hex_digit(s[i * 2u + 1u]);
            if (lo < 0) return false;
            b[p * 8u + i] = (uint8_t)(hi << 4 | lo);
        }
        if (s[16] != 0) return false;
    }
    memcpy(out, b, sizeof(b));
    return true;
}


size_t mz1500_pcg_query_screen_row(const st_PCG_SCREEN_SRC *src, en_MZ1500_PCG_QUERY_GRID kind, unsigned row,
                                   unsigned col0, unsigned cols, char *out, size_t size)
{
    size_t len = 0;
    if (row >= MZ1500_SCREEN_ROWS || cols == 0 || col0 >= MZ1500_SCREEN_COLS || cols > MZ1500_SCREEN_COLS - col0) {
        return pq_end(out, size, 0);
    }
    if (kind != MZ1500_PCG_QUERY_GRID_PCG && kind != MZ1500_PCG_QUERY_GRID_TEXT && kind != MZ1500_PCG_QUERY_GRID_ATTR) {
        return pq_end(out, size, 0);
    }
    for (unsigned c = 0; c < cols; c++) {
        const unsigned cell = row * MZ1500_SCREEN_COLS + col0 + c;
        char tok[8];
        switch (kind) {
            case MZ1500_PCG_QUERY_GRID_TEXT:
                snprintf(tok, sizeof(tok), "%02X", src->vram_text[cell]);
                break;
            case MZ1500_PCG_QUERY_GRID_ATTR:
                snprintf(tok, sizeof(tok), "%02X", src->vram_attr[cell]);
                break;
            case MZ1500_PCG_QUERY_GRID_PCG:
            default: {
                /* kód a povolení buňky jen z mz1500_pcg_screen_cell() */
                st_PCG_SCREEN_CELL ce;
                if (mz1500_pcg_screen_cell(src, cell, &ce) && ce.pcg_enabled) {
                    snprintf(tok, sizeof(tok), "%03X", ce.pcg_code);
                } else {
                    memcpy(tok, "---", 4);
                }
                break;
            }
        }
        if (c) pq_put(out, size, &len, " ");
        pq_put(out, size, &len, tok);
    }
    return pq_end(out, size, len);
}


void mz1500_pcg_query_cell_codes(const st_PCG_SCREEN_SRC *src, int code[MZ1500_PCG_SCREEN_CELLS])
{
    for (unsigned i = 0; i < MZ1500_PCG_SCREEN_CELLS; i++) {
        st_PCG_SCREEN_CELL ce;
        code[i] = (mz1500_pcg_screen_cell(src, i, &ce) && ce.pcg_enabled) ? (int)ce.pcg_code : -1;
    }
}


bool mz1500_pcg_query_screen_rgba(const st_PCG_SCREEN_SRC *src, en_PCG_SCREEN_LAYERS layers,
                                  en_PCG_VIEW_PALETTE pal_mode, const uint32_t color_rgb[16],
                                  const st_MZ1500_PCG_QUERY_RECT *r, unsigned scale, bool transparent,
                                  st_MZ1500_PCG_QUERY_SCREEN_WORK *work, uint8_t *dst)
{
    if (scale < 1u || scale > PQ_SCREEN_SCALE_MAX) return false;
    if (r->cols == 0 || r->rows == 0) return false;
    if (r->col >= MZ1500_SCREEN_COLS || r->cols > MZ1500_SCREEN_COLS - r->col) return false;
    if (r->row >= MZ1500_SCREEN_ROWS || r->rows > MZ1500_SCREEN_ROWS - r->row) return false;

    /* mapa celé obrazovky a její RGBA do pracovní paměti volajícího (modul nealokuje); barvy
     * převádí jen mz1500_pcg_screen_to_rgba(), bod bez barvy (PCG_SCREEN_TRANSPARENT) má alfu 0 */
    mz1500_pcg_screen_render(src, layers, pal_mode, work->map);
    mz1500_pcg_screen_to_rgba((const uint8_t(*)[MZ1500_SCREEN_W])work->map, color_rgb, work->rgba,
                              (size_t)MZ1500_SCREEN_W * 4u);
    const uint8_t none[4] = {0, 0, 0, (uint8_t)(transparent ? 0 : 0xFF)};

    const unsigned x0 = r->col * 8u, y0 = r->row * 8u;
    const unsigned mw = r->cols * 8u, mh = r->rows * 8u;   /* rozměr výřezu v bodech mapy */
    const size_t stride = (size_t)mw * scale * 4u;
    for (unsigned y = 0; y < mh * scale; y++) {
        const uint8_t *mrow = &work->rgba[(size_t)(y0 + y / scale) * MZ1500_SCREEN_W * 4u];
        uint8_t *o = dst + (size_t)y * stride;
        for (unsigned x = 0; x < mw * scale; x++) {
            const uint8_t *p = &mrow[(size_t)(x0 + x / scale) * 4u];
            memcpy(o + (size_t)x * 4u, (p[3] != 0) ? p : none, 4);
        }
    }
    return true;
}
