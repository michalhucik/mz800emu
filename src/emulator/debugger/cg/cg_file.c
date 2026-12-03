/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_file.c
 * @brief Soubory sady znaků pro okno Character Generator (viz cg_file.h).
 *
 * Kontroly mezí počítají v `size_t` odečítáním (žádné `offset + count * 8`, které by mohlo
 * přetéct); načtení nejdřív celé zkontroluje a teprve pak zapisuje, takže cíl při chybě
 * zůstane beze změny.
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra (je v jádře všech binárek
 * i v testech typu STANDALONE).
 *
 * @par Vlákna
 * Bez stavu, reentrantní.
 */

#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "emulator/debugger/cg/cg_file.h"

/** @brief Znaků v jedné sadě celého znakového generátoru (načtení podle kódu). */
#define CG_FILE_SET_CODES 256u

/* ================================================================
 * Binární data
 * ================================================================ */

unsigned cg_file_bin_avail(size_t len, size_t offset)
{
    if (offset >= len) return 0;
    const size_t n = (len - offset) / CG_CHAR_BYTES;
    return n > UINT_MAX ? UINT_MAX : (unsigned)n;
}

/**
 * @brief Platnost rozvržení cíle: 1 nebo 2 sady, 1 až CG_CHARS_MAX znaků celkem.
 * @param t Rozvržení.
 * @return true = rozvržení platí.
 */
static bool cg_file_layout_ok(const st_CG_FILE_LAYOUT *t)
{
    return (t->sets == 1u || t->sets == 2u) && t->per_set >= 1u && t->per_set <= CG_CHARS_MAX / t->sets;
}

en_CG_FILE_ERR cg_file_bin_check(size_t len, const st_CG_FILE_BIN *o, const st_CG_FILE_LAYOUT *t, unsigned *n)
{
    if (n) *n = 0;
    if (len == 0 || (o->map == CG_FILE_MAP_LINEAR && o->count == 0)) return CG_FILE_ERR_EMPTY;
    const unsigned avail = cg_file_bin_avail(len, o->offset);
    if (avail == 0) return CG_FILE_ERR_OFFSET;
    if (!cg_file_layout_ok(t)) return CG_FILE_ERR_RANGE;
    const unsigned chars = t->sets * t->per_set;
    if (o->map == CG_FILE_MAP_BY_CODE) {
        if (avail < t->sets * CG_FILE_SET_CODES || t->first_code > CG_FILE_SET_CODES || t->per_set > CG_FILE_SET_CODES - t->first_code)
            return CG_FILE_ERR_MAP;
        if (n) *n = chars;
        return CG_FILE_OK;
    }
    if (o->count > avail) return CG_FILE_ERR_COUNT;
    if (o->to >= chars || o->count > chars - o->to) return CG_FILE_ERR_RANGE;
    if (n) *n = o->count;
    return CG_FILE_OK;
}

/**
 * @brief Zapíše jeden znak (8 bajtů) do cíle, případně s obrácením bitů, a ohlásí změnu.
 * @param src     8 bajtů znaku v datech.
 * @param reverse Obrátit pořadí bitů každého bajtu.
 * @param d       Cílová sada.
 * @param ch      Index cílového znaku (< d->chars).
 * @param changed Množina změněných znaků; smí být NULL.
 */
static void cg_file_put_char(const uint8_t *src, bool reverse, st_CG_DATA *d, unsigned ch, st_CG_CHARSET *changed)
{
    uint8_t b[CG_CHAR_BYTES];
    for (unsigned y = 0; y < CG_CHAR_BYTES; y++) b[y] = reverse ? cg_glyph_reverse(src[y]) : src[y];
    uint8_t *dst = d->data + (size_t)ch * CG_CHAR_BYTES;
    if (memcmp(dst, b, CG_CHAR_BYTES) == 0) return;
    memcpy(dst, b, CG_CHAR_BYTES);
    if (changed) cg_charset_add(changed, ch);
}

en_CG_FILE_ERR cg_file_bin_load(const uint8_t *data, size_t len, const st_CG_FILE_BIN *o, const st_CG_FILE_LAYOUT *t, st_CG_DATA *d,
                                st_CG_CHARSET *changed, unsigned *n)
{
    unsigned cnt = 0;
    en_CG_FILE_ERR e = cg_file_bin_check(len, o, t, &cnt);
    if (e == CG_FILE_OK && d->chars != t->sets * t->per_set) e = CG_FILE_ERR_RANGE;
    if (e != CG_FILE_OK) {
        if (n) *n = 0;
        return e;
    }
    const bool reverse = o->order != d->order;
    const uint8_t *base = data + o->offset;
    if (o->map == CG_FILE_MAP_BY_CODE) {
        for (unsigned s = 0; s < t->sets; s++) {
            for (unsigned i = 0; i < t->per_set; i++) {
                const size_t src_ch = (size_t)s * CG_FILE_SET_CODES + t->first_code + i;
                cg_file_put_char(base + src_ch * CG_CHAR_BYTES, reverse, d, s * t->per_set + i, changed);
            }
        }
    } else {
        for (unsigned i = 0; i < o->count; i++) cg_file_put_char(base + (size_t)i * CG_CHAR_BYTES, reverse, d, o->to + i, changed);
    }
    if (n) *n = cnt;
    return CG_FILE_OK;
}

bool cg_file_bin_save(const st_CG_FONT *f, unsigned from, unsigned count, en_CG_BITORDER order, uint8_t *out, size_t out_size)
{
    if (count == 0 || from >= f->chars || count > f->chars - from) return false;
    const size_t bytes = (size_t)count * CG_CHAR_BYTES;
    if (out_size < bytes) return false;
    const uint8_t *src = f->data + (size_t)from * CG_CHAR_BYTES;
    const bool reverse = order != f->order;
    for (size_t i = 0; i < bytes; i++) out[i] = reverse ? cg_glyph_reverse(src[i]) : src[i];
    return true;
}

/* ================================================================
 * MZF
 * ================================================================ */

/**
 * @brief Slovo little-endian z dat.
 * @param p Ukazatel na nižší bajt.
 * @return Slovo.
 */
static uint16_t cg_file_le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((unsigned)p[1] << 8));
}

en_CG_FILE_ERR cg_file_mzf_parse(const uint8_t *data, size_t len, st_CG_FILE_MZF *out)
{
    if (!data || len < CG_FILE_MZF_HEADER) return CG_FILE_ERR_MZF_HEADER;
    const uint16_t fsize = cg_file_le16(data + 0x12);
    if (fsize == 0 || (size_t)fsize > len - CG_FILE_MZF_HEADER) return CG_FILE_ERR_MZF_SIZE;
    out->ftype = data[0];
    out->fsize = fsize;
    out->fstrt = cg_file_le16(data + 0x14);
    out->fexec = cg_file_le16(data + 0x16);
    return CG_FILE_OK;
}

bool cg_file_mzf_addr_offset(const st_CG_FILE_MZF *m, uint32_t addr, size_t *body_offset)
{
    if (addr < m->fstrt || addr - m->fstrt >= m->fsize) return false;
    *body_offset = (size_t)(addr - m->fstrt);
    return true;
}

/* ================================================================
 * Arch PNG
 * ================================================================ */

bool cg_file_png_size(unsigned chars, unsigned *w, unsigned *h)
{
    if (chars == 0 || chars > CG_CHARS_MAX) return false;
    *w = CG_FILE_PNG_W;
    *h = (chars + CG_FILE_SHEET_COLS - 1u) / CG_FILE_SHEET_COLS * 8u;
    return true;
}

bool cg_file_png_size_ok(unsigned w, unsigned h)
{
    return w == CG_FILE_PNG_W && h >= 8u && h <= CG_FILE_PNG_H_MAX && h % 8u == 0;
}

bool cg_file_png_compose(const st_CG_FONT *f, uint8_t *rgba, size_t size)
{
    unsigned w = 0, h = 0;
    if (!f || !f->data || !cg_file_png_size(f->chars, &w, &h)) return false;
    if (size < (size_t)w * h * 4u) return false;
    for (unsigned y = 0; y < h; y++) {
        for (unsigned x = 0; x < w; x++) {
            const unsigned ch = (y / 8u) * CG_FILE_SHEET_COLS + x / 8u;
            const bool on = ch < f->chars && cg_glyph_dot(f, ch, x & 7u, y & 7u);
            uint8_t *p = rgba + ((size_t)y * w + x) * 4u;
            p[0] = p[1] = p[2] = on ? 0xFFu : 0x00u;
            p[3] = 0xFFu;
        }
    }
    return true;
}

en_CG_FILE_ERR cg_file_png_load(const uint8_t *rgba, unsigned w, unsigned h, size_t stride, unsigned to, st_CG_DATA *d, st_CG_CHARSET *changed,
                                unsigned *n, st_CG_FILE_PNG_INFO *info)
{
    if (n) *n = 0;
    if (!cg_file_png_size_ok(w, h) || stride < (size_t)w * 4u) return CG_FILE_ERR_PNG_SIZE;
    const unsigned cnt = h / 8u * CG_FILE_SHEET_COLS;
    if (to >= d->chars || cnt > d->chars - to) return CG_FILE_ERR_RANGE;
    /* první průchod: jen ověření barev a alfy */
    for (unsigned y = 0; y < h; y++) {
        for (unsigned x = 0; x < w; x++) {
            const uint8_t *p = rgba + (size_t)y * stride + (size_t)x * 4u;
            en_CG_FILE_ERR e = CG_FILE_OK;
            if (p[3] == 0) continue;
            if (p[3] != 0xFFu) e = CG_FILE_ERR_PNG_ALPHA;
            else if (!((p[0] == 0 && p[1] == 0 && p[2] == 0) || (p[0] == 0xFFu && p[1] == 0xFFu && p[2] == 0xFFu))) e = CG_FILE_ERR_PNG_COLOR;
            if (e != CG_FILE_OK) {
                if (info) {
                    info->x = x;
                    info->y = y;
                    info->r = p[0];
                    info->g = p[1];
                    info->b = p[2];
                    info->a = p[3];
                }
                return e;
            }
        }
    }
    /* druhý průchod: zápis po znacích */
    for (unsigned c = 0; c < cnt; c++) {
        const unsigned x0 = (c % CG_FILE_SHEET_COLS) * 8u, y0 = (c / CG_FILE_SHEET_COLS) * 8u;
        uint8_t b[CG_CHAR_BYTES];
        for (unsigned y = 0; y < CG_CHAR_BYTES; y++) {
            uint8_t v = 0;
            for (unsigned x = 0; x < 8u; x++) {
                const uint8_t *p = rgba + (size_t)(y0 + y) * stride + (size_t)(x0 + x) * 4u;
                if (p[3] == 0xFFu && p[0] == 0xFFu) v |= (uint8_t)(d->order == CG_BIT7_LEFT ? (0x80u >> x) : (1u << x));
            }
            b[y] = v;
        }
        uint8_t *dst = d->data + (size_t)(to + c) * CG_CHAR_BYTES;
        if (memcmp(dst, b, CG_CHAR_BYTES) != 0) {
            memcpy(dst, b, CG_CHAR_BYTES);
            if (changed) cg_charset_add(changed, to + c);
        }
    }
    if (n) *n = cnt;
    return CG_FILE_OK;
}

/* ================================================================
 * Text ASM a hex
 * ================================================================ */

/** @brief Nejvíc znaků návěští ASM. */
#define CG_FILE_LABEL_MAX 31u

void cg_file_asm_label(const char *name, char *out, size_t size)
{
    char tmp[CG_FILE_LABEL_MAX + 4u];
    size_t len = 0;
    const unsigned char *p = (const unsigned char *)(name ? name : "");
    const bool letter = (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z');
    if (!letter) {
        memcpy(tmp, "cg_", 3);
        len = 3;
    }
    while (*p && len < CG_FILE_LABEL_MAX) {
        const unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') {
            tmp[len++] = (char)c;
            p++;
        } else if (c >= 0x80u) {
            /* vícebajtový znak UTF-8 = jedno '_' (přeskočí pokračovací bajty 10xxxxxx) */
            tmp[len++] = '_';
            p++;
            while ((*p & 0xC0u) == 0x80u) p++;
        } else {
            tmp[len++] = '_';
            p++;
        }
    }
    if (size == 0) return;
    if (len > size - 1u) len = size - 1u;
    memcpy(out, tmp, len);
    out[len] = '\0';
}

/** @brief Výstup textu s ořezáním: počítá celou délku, do bufferu píše jen co se vejde. */
typedef struct st_CG_FILE_OUT {
    char *buf;    /**< buffer; NULL při size 0 */
    size_t size;  /**< velikost bufferu */
    size_t len;   /**< délka celého textu dosud */
} st_CG_FILE_OUT;

/**
 * @brief Připojí text k výstupu (formát jako snprintf).
 * @param o   Výstup.
 * @param fmt Formát a argumenty.
 */
static void cg_file_out(st_CG_FILE_OUT *o, const char *fmt, ...)
{
    char tmp[128];
    va_list ap;
    va_start(ap, fmt);
    const int r = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (r <= 0) return;
    const size_t n = (size_t)r < sizeof(tmp) ? (size_t)r : sizeof(tmp) - 1u;
    if (o->size > 0 && o->len < o->size - 1u) {
        const size_t room = o->size - 1u - o->len;
        memcpy(o->buf + o->len, tmp, n < room ? n : room);
    }
    o->len += n;
}

/**
 * @brief Popis znaku: u dvou sad "S:CC", u jedné sady tři hex číslice indexu.
 * @param l    Tvar zdroje.
 * @param ch   Index znaku.
 * @param buf  Výstup (aspoň 8 bajtů).
 * @param size Velikost výstupu.
 */
static void cg_file_char_desc(const st_CG_FILE_LAYOUT *l, unsigned ch, char *buf, size_t size)
{
    if (l->sets == 2u && l->per_set > 0)
        snprintf(buf, size, "%u:%02X", ch / l->per_set + 1u, (l->first_code + ch % l->per_set) & 0xFFu);
    else
        snprintf(buf, size, "%03X", ch);
}

size_t cg_file_export_text(const st_CG_FONT *f, const uint16_t *chars, unsigned n, const st_CG_TEXT_OPTS *o, char *buf, size_t size)
{
    st_CG_FILE_OUT out = {buf, size, 0};
    if (size > 0) buf[0] = '\0';
    unsigned valid = 0;
    for (unsigned i = 0; i < n; i++)
        if (chars[i] < f->chars) valid++;
    const bool reverse = o->order != f->order;
    if (o->fmt == CG_TEXT_ASM) {
        char label[CG_FILE_LABEL_MAX + 1u];
        cg_file_asm_label(o->label ? o->label : "cg_chars", label, sizeof(label));
        cg_file_out(&out, "; Sharp MZ character data, exported by Character Generator\n");
        cg_file_out(&out, "; %u character%s, 8 bytes each from the top row, bit %u = left dot\n", valid, valid == 1u ? "" : "s",
                    o->order == CG_BIT7_LEFT ? 7u : 0u);
        cg_file_out(&out, "%s:\n", label);
    }
    for (unsigned i = 0; i < n; i++) {
        const unsigned ch = chars[i];
        if (ch >= f->chars) continue;
        char desc[16];
        cg_file_char_desc(&o->layout, ch, desc, sizeof(desc));
        const uint8_t *src = f->data + (size_t)ch * CG_CHAR_BYTES;
        if (o->fmt == CG_TEXT_ASM) cg_file_out(&out, "        DB ");
        else cg_file_out(&out, "%s:", desc);
        for (unsigned y = 0; y < CG_CHAR_BYTES; y++) {
            const uint8_t b = reverse ? cg_glyph_reverse(src[y]) : src[y];
            if (o->fmt == CG_TEXT_ASM) cg_file_out(&out, b >= 0xA0u ? "%s0%02Xh" : "%s%02Xh", y ? "," : "", b);
            else cg_file_out(&out, " %02X", b);
        }
        if (o->fmt == CG_TEXT_ASM) cg_file_out(&out, "  ; %s\n", desc);
        else cg_file_out(&out, "\n");
    }
    if (size > 0) buf[out.len < size - 1u ? out.len : size - 1u] = '\0';
    return out.len;
}
