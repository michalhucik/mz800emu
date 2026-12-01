/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_sprite.c
 * @brief Sprity PCG MZ-1500 pro okno PCG Editor (viz mz1500_pcg_sprite.h).
 *
 * Sprite drží jen kódy znaků; obraz a export skládá z rovin, které dodá volající, stejnými
 * pravidly jako arch (mz1500_pcg_view_render_char(), barvy z mz1500_pcg_view_colors()).
 * Textový export se skládá do bufferu volajícího s délkou jako snprintf (zkrácení se pozná
 * z návratové hodnoty).
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra: testy se překládají
 * s `MZARCH=800` a modul si přikládají výčtem zdrojů.
 *
 * @par Vlákna
 * Bez stavu, reentrantní.
 */

#include <stdio.h>
#include <string.h>

#include "mz1500_pcg_sprite.h"

/** @brief Počet sloupců obrazovky pro sejmutí. */
#define PCG_SPRITE_SCR_COLS 40u
/** @brief Počet řádků obrazovky pro sejmutí. */
#define PCG_SPRITE_SCR_ROWS 25u
/** @brief Největší délka návěští ASM (bez nuly). */
#define PCG_ASM_LABEL_LEN 31u
/** @brief Sloupec (od 0), na kterém začíná komentář řádku návěští mapy. */
#define PCG_ASM_COMMENT_COL 32u


/** @brief Vyprázdní všechny buňky spritu (i mimo w x h). */
static void pcg_sprite_clear(st_PCG_SPRITE *s)
{
    for (unsigned y = 0; y < PCG_SPRITE_H_MAX; y++)
        for (unsigned x = 0; x < PCG_SPRITE_W_MAX; x++) s->cell[y][x] = PCG_SPRITE_EMPTY;
}

/** @brief Je rozměr spritu v mezích? */
static bool pcg_sprite_size_ok(unsigned w, unsigned h)
{
    return w >= 1u && w <= PCG_SPRITE_W_MAX && h >= 1u && h <= PCG_SPRITE_H_MAX;
}


bool mz1500_pcg_sprite_name_valid(const char *name)
{
    if (!name) return false;
    const size_t len = strlen(name);
    if (len < 1u || len > PCG_SPRITE_NAME_MAX - 1u) return false;
    const unsigned char *p = (const unsigned char *)name;
    for (size_t i = 0; i < len;) {
        const unsigned char c = p[i];
        if (c < 0x20u || c == 0x7Fu) return false;
        size_t extra;
        /* povolený rozsah druhého bajtu (RFC 3629, oddíl 4); ostatní pokračovací bajty 80h až 0BFh */
        unsigned char lo = 0x80u, hi = 0xBFu;
        if (c < 0x80u) extra = 0;
        else if (c >= 0xC2u && c <= 0xDFu) extra = 1;
        else if (c >= 0xE0u && c <= 0xEFu) extra = 2;
        else if (c >= 0xF0u && c <= 0xF4u) extra = 3;
        else return false; /* pokračovací bajt bez vedoucího, C0h, C1h (přeplněný tvar) nebo F5h až FFh */
        if (c == 0xC2u) lo = 0xA0u;      /* C2 80..9F = řídicí znaky C1 (U+0080 až U+009F) */
        else if (c == 0xE0u) lo = 0xA0u; /* E0 80..9F = přeplněný tvar */
        else if (c == 0xEDu) hi = 0x9Fu; /* ED A0..BF = surrogáty U+D800 až U+DFFF */
        else if (c == 0xF0u) lo = 0x90u; /* F0 80..8F = přeplněný tvar */
        else if (c == 0xF4u) hi = 0x8Fu; /* F4 90..BF = nad U+10FFFF */
        if (extra > 0u && i + extra >= len) return false; /* useknutý znak na konci */
        if (extra > 0u && (p[i + 1] < lo || p[i + 1] > hi)) return false;
        for (size_t k = 2; k <= extra; k++) {
            if ((p[i + k] & 0xC0u) != 0x80u) return false;
        }
        i += 1u + extra;
    }
    return true;
}


bool mz1500_pcg_sprite_init(st_PCG_SPRITE *s, const char *name, unsigned w, unsigned h)
{
    if (!pcg_sprite_size_ok(w, h) || !mz1500_pcg_sprite_name_valid(name)) return false;
    memset(s->name, 0, sizeof(s->name));
    memcpy(s->name, name, strlen(name));
    s->w = w;
    s->h = h;
    pcg_sprite_clear(s);
    return true;
}


bool mz1500_pcg_sprite_resize(st_PCG_SPRITE *s, unsigned w, unsigned h)
{
    if (!pcg_sprite_size_ok(w, h)) return false;
    for (unsigned y = 0; y < PCG_SPRITE_H_MAX; y++) {
        for (unsigned x = 0; x < PCG_SPRITE_W_MAX; x++) {
            /* buňka mimo nový rozměr se vymaže; přidané buňky už prázdné jsou (invariant) */
            if (x >= w || y >= h) s->cell[y][x] = PCG_SPRITE_EMPTY;
        }
    }
    s->w = w;
    s->h = h;
    return true;
}


bool mz1500_pcg_sprite_grab_screen(st_PCG_SPRITE *s, const uint8_t vram_code[1024], const uint8_t vram_hi[1024],
                                   unsigned col0, unsigned row0, unsigned w, unsigned h)
{
    if (!pcg_sprite_size_ok(w, h)) return false;
    if (col0 >= PCG_SPRITE_SCR_COLS || row0 >= PCG_SPRITE_SCR_ROWS) return false;
    if (col0 + w > PCG_SPRITE_SCR_COLS || row0 + h > PCG_SPRITE_SCR_ROWS) return false;
    pcg_sprite_clear(s);
    s->w = w;
    s->h = h;
    for (unsigned y = 0; y < h; y++) {
        for (unsigned x = 0; x < w; x++) {
            const unsigned i = (row0 + y) * PCG_SPRITE_SCR_COLS + col0 + x;
            if (vram_hi[i] & 0x08u) s->cell[y][x] = (int16_t)((((unsigned)vram_hi[i] & 0xC0u) << 2) | vram_code[i]);
        }
    }
    return true;
}


bool mz1500_pcg_sprite_from_sheet(st_PCG_SPRITE *s, const st_PCG_VIEW_ARRANGE *a,
                                  unsigned col0, unsigned row0, unsigned w, unsigned h)
{
    if (!pcg_sprite_size_ok(w, h)) return false;
    const unsigned rows = mz1500_pcg_view_layout_rows(a);
    if (rows == 0u) return false;
    if (col0 >= a->width || row0 >= rows || col0 + w > a->width || row0 + h > rows) return false;
    pcg_sprite_clear(s);
    s->w = w;
    s->h = h;
    for (unsigned y = 0; y < h; y++) {
        for (unsigned x = 0; x < w; x++) {
            const int code = mz1500_pcg_view_layout_code_at(a, col0 + x, row0 + y);
            s->cell[y][x] = (int16_t)(code >= 0 ? code : PCG_SPRITE_EMPTY);
        }
    }
    return true;
}


bool mz1500_pcg_sprite_set_cell(st_PCG_SPRITE *s, unsigned x, unsigned y, int code)
{
    if (x >= s->w || y >= s->h || x >= PCG_SPRITE_W_MAX || y >= PCG_SPRITE_H_MAX) return false;
    if (code < PCG_SPRITE_EMPTY || code >= MZ1500_PCG_CHARS) return false;
    s->cell[y][x] = (int16_t)code;
    return true;
}


unsigned mz1500_pcg_sprite_chars(const st_PCG_SPRITE *s, uint16_t out[PCG_SPRITE_W_MAX * PCG_SPRITE_H_MAX])
{
    bool seen[MZ1500_PCG_CHARS];
    memset(seen, 0, sizeof(seen));
    unsigned n = 0;
    for (unsigned y = 0; y < s->h && y < PCG_SPRITE_H_MAX; y++) {
        for (unsigned x = 0; x < s->w && x < PCG_SPRITE_W_MAX; x++) {
            const int code = s->cell[y][x];
            if (code < 0 || code >= MZ1500_PCG_CHARS || seen[code]) continue;
            seen[code] = true;
            out[n++] = (uint16_t)code;
        }
    }
    return n;
}


void mz1500_pcg_sprite_render(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_SPRITE *s,
                              en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4], uint8_t *dst, size_t stride)
{
    for (unsigned y = 0; y < s->h && y < PCG_SPRITE_H_MAX; y++) {
        for (unsigned x = 0; x < s->w && x < PCG_SPRITE_W_MAX; x++) {
            uint8_t *d = dst + (size_t)y * 8u * stride + (size_t)x * 8u * 4u;
            const int code = s->cell[y][x];
            if (code >= 0) {
                mz1500_pcg_view_render_char(plane, (unsigned)code, planes, colors, d, stride);
            } else {
                for (unsigned py = 0; py < 8u; py++) memset(d + (size_t)py * stride, 0, 8u * 4u);
            }
        }
    }
}


void mz1500_pcg_sprite_export_size(const st_PCG_SPRITE *s, unsigned scale, bool grid, unsigned *w, unsigned *h)
{
    mz1500_pcg_view_export_size(s->w, s->h, scale, grid, w, h);
}


bool mz1500_pcg_sprite_export_compose(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_SPRITE *s,
                                      en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4],
                                      unsigned scale, bool grid, bool transparent, uint8_t *dst)
{
    if (!pcg_sprite_size_ok(s->w, s->h)) return false;
    if (scale < 1u || scale > PCG_VIEW_EXPORT_SCALE_MAX) return false;

    unsigned w, h;
    mz1500_pcg_sprite_export_size(s, scale, grid, &w, &h);
    const size_t stride = (size_t)w * 4u;
    const unsigned step = 8u * scale + (grid ? 1u : 0u); /* vzdálenost začátků sousedních buněk */
    const uint8_t bg[4] = {0, 0, 0, (uint8_t)(transparent ? 0 : 0xFF)};
    const uint8_t gc[4] = {(uint8_t)((PCG_VIEW_EXPORT_GRID_RGB >> 16) & 0xFFu), (uint8_t)((PCG_VIEW_EXPORT_GRID_RGB >> 8) & 0xFFu),
                           (uint8_t)(PCG_VIEW_EXPORT_GRID_RGB & 0xFFu), 0xFF};

    /* podklad celé plochy barvou mřížky (zůstane jen v mezerách mezi buňkami) */
    for (unsigned y = 0; y < h; y++) {
        uint8_t *row = dst + (size_t)y * stride;
        for (unsigned x = 0; x < w; x++) memcpy(row + (size_t)x * 4u, gc, 4);
    }

    uint8_t ch[8 * 8 * 4];
    for (unsigned r = 0; r < s->h; r++) {
        for (unsigned c = 0; c < s->w; c++) {
            const int code = s->cell[r][c];
            if (code >= 0) {
                mz1500_pcg_view_render_char(plane, (unsigned)code, planes, colors, ch, 8u * 4u);
            } else {
                memset(ch, 0, sizeof(ch));
            }
            for (unsigned py = 0; py < 8u * scale; py++) {
                uint8_t *out = dst + (size_t)(r * step + py) * stride + (size_t)(c * step) * 4u;
                const uint8_t *src_row = &ch[(py / scale) * 8u * 4u];
                for (unsigned px = 0; px < 8u * scale; px++) {
                    const uint8_t *sp = &src_row[(px / scale) * 4u];
                    memcpy(out + (size_t)px * 4u, (sp[3] == 0) ? bg : sp, 4);
                }
            }
        }
    }
    return true;
}


void mz1500_pcg_asm_label(const char *name, char *out, size_t size)
{
    if (size == 0u) return;
    char tmp[PCG_ASM_LABEL_LEN + 8u];
    size_t n = 0;
    const unsigned char *p = (const unsigned char *)(name ? name : "");
    const bool letter_first = (p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z');
    if (!letter_first) {
        memcpy(tmp, "pcg_", 4);
        n = 4;
    }
    for (; *p && n < PCG_ASM_LABEL_LEN; p++) {
        const unsigned char c = *p;
        if ((c & 0xC0u) == 0x80u) continue; /* pokračovací bajt UTF-8: znak už má svůj `_` */
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        tmp[n++] = ok ? (char)c : '_';
    }
    if (n > size - 1u) n = size - 1u;
    memcpy(out, tmp, n);
    out[n] = 0;
}


/**
 * @brief Výstup textového exportu: zapisuje, dokud je místo, a počítá celou délku.
 *
 * Invarianty: `len` je délka celého textu dosud (i za koncem bufferu); při `size > 0` je
 * `buf` vždy ukončený nulou na pozici min(len, size - 1).
 */
typedef struct st_PCG_TEXT_OUT {
    char *buf;    /**< výstup; NULL při size == 0 */
    size_t size;  /**< velikost výstupu */
    size_t len;   /**< délka celého textu */
} st_PCG_TEXT_OUT;

/** @brief Připojí text (zkrátí, když se nevejde). */
static void pcg_out_str(st_PCG_TEXT_OUT *o, const char *s)
{
    const size_t n = strlen(s);
    if (o->size > 0u && o->len < o->size - 1u) {
        size_t room = o->size - 1u - o->len;
        const size_t k = n < room ? n : room;
        memcpy(o->buf + o->len, s, k);
        o->buf[o->len + k] = 0;
    }
    o->len += n;
}

/** @brief Bajt pro DB: dvě číslice + `h`, u A0h až FFh s nulou navíc. */
static void pcg_fmt_byte(char *t, size_t size, uint8_t b)
{
    snprintf(t, size, b >= 0xA0u ? "0%02Xh" : "%02Xh", (unsigned)b);
}

/** @brief Slovo pro DW: čtyři číslice + `h`, u A000h až FFFFh s nulou navíc. */
static void pcg_fmt_word(char *t, size_t size, unsigned w)
{
    snprintf(t, size, w >= 0xA000u ? "0%04Xh" : "%04Xh", w & 0xFFFFu);
}

/**
 * @brief Řádek DB s osmi bajty roviny znaku a komentářem.
 * @param o       Výstup.
 * @param plane   Roviny.
 * @param p       Rovina 0 až 2.
 * @param code    Kód znaku.
 * @param comment Text komentáře za `; `.
 */
static void pcg_out_db(st_PCG_TEXT_OUT *o, const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned p, unsigned code, const char *comment)
{
    pcg_out_str(o, "        DB      ");
    for (unsigned y = 0; y < 8u; y++) {
        char t[8];
        pcg_fmt_byte(t, sizeof(t), plane[p][code * 8u + y]);
        if (y) pcg_out_str(o, ",");
        pcg_out_str(o, t);
    }
    pcg_out_str(o, " ; ");
    pcg_out_str(o, comment);
    pcg_out_str(o, "\n");
}

size_t mz1500_pcg_export_text(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const uint16_t *codes, unsigned n,
                              const st_PCG_SPRITE *map, const char *label, en_PCG_TEXT_FORMAT fmt,
                              char *buf, size_t size)
{
    st_PCG_TEXT_OUT o = {buf, buf ? size : 0u, 0u};
    if (o.size > 0u) o.buf[0] = 0;
    static const char *const k_plane_name[3] = {"blue", "red", "green"};

    if (fmt == PCG_TEXT_HEX24) {
        for (unsigned i = 0; i < n; i++) {
            const unsigned code = codes[i] & 0x3FFu;
            char t[8];
            snprintf(t, sizeof(t), "%03X: ", code);
            pcg_out_str(&o, t);
            for (unsigned p = 0; p < 3u; p++) {
                for (unsigned y = 0; y < 8u; y++) {
                    snprintf(t, sizeof(t), "%02X", (unsigned)plane[p][code * 8u + y]);
                    pcg_out_str(&o, t);
                }
            }
            pcg_out_str(&o, "\n");
        }
        return o.len;
    }

    char lab[PCG_ASM_LABEL_LEN + 1u];
    mz1500_pcg_asm_label(label, lab, sizeof(lab));
    char line[160];

    /* hlavička */
    pcg_out_str(&o, "; PCG characters for Sharp MZ-1500, exported by PCG Editor\n");
    snprintf(line, sizeof(line), "; %u %s, 24 bytes each: plane 1 (blue), plane 2 (red), plane 3 (green),\n", n,
             n == 1u ? "character" : "characters");
    pcg_out_str(&o, line);
    pcg_out_str(&o, "; 8 bytes per plane from the top row, bit 7 = left dot\n");

    /* mapa buněk spritu */
    if (map) {
        pcg_out_str(&o, "\n");
        snprintf(line, sizeof(line), "%s_map:", lab);
        size_t ll = strlen(line);
        do {
            line[ll++] = ' ';
        } while (ll < PCG_ASM_COMMENT_COL);
        line[ll] = 0;
        pcg_out_str(&o, line);
        snprintf(line, sizeof(line), "; %u x %u cells, row by row, 0FFFFh = empty cell\n", map->w, map->h);
        pcg_out_str(&o, line);
        for (unsigned y = 0; y < map->h && y < PCG_SPRITE_H_MAX; y++) {
            pcg_out_str(&o, "        DW      ");
            for (unsigned x = 0; x < map->w && x < PCG_SPRITE_W_MAX; x++) {
                const int code = map->cell[y][x];
                char t[8];
                pcg_fmt_word(t, sizeof(t), code >= 0 ? (unsigned)code : 0xFFFFu);
                if (x) pcg_out_str(&o, ",");
                pcg_out_str(&o, t);
            }
            pcg_out_str(&o, "\n");
        }
    }

    pcg_out_str(&o, "\n");
    if (fmt == PCG_TEXT_ASM_BY_PLANE) {
        for (unsigned p = 0; p < 3u; p++) {
            snprintf(line, sizeof(line), "%s_%s:\n", lab, k_plane_name[p]);
            pcg_out_str(&o, line);
            for (unsigned i = 0; i < n; i++) {
                const unsigned code = codes[i] & 0x3FFu;
                char c[8];
                snprintf(c, sizeof(c), "%03Xh", code);
                pcg_out_db(&o, plane, p, code, c);
            }
        }
    } else {
        snprintf(line, sizeof(line), "%s_chars:\n", lab);
        pcg_out_str(&o, line);
        for (unsigned i = 0; i < n; i++) {
            const unsigned code = codes[i] & 0x3FFu;
            snprintf(line, sizeof(line), "; %03Xh\n", code);
            pcg_out_str(&o, line);
            for (unsigned p = 0; p < 3u; p++) pcg_out_db(&o, plane, p, code, k_plane_name[p]);
        }
    }
    return o.len;
}
