/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_query.c
 * @brief Převody pro nástroje MCP znakového generátoru (viz cg_query.h).
 */

#include <stdio.h>
#include <string.h>

#include "cg_query.h"

/** @brief Jména zdrojů v pořadí en_CG_SOURCE okna. */
static const char *const c_CGQ_SOURCE[] = {"cgram", "cgrom", "pcg700_ram", "pcg700_effective", "region", NULL};
/** @brief Jména pořadí bitů v pořadí en_CG_BITORDER. */
static const char *const c_CGQ_BITORDER[] = {"bit0_left", "bit7_left", NULL};
/** @brief Jména umístění sad v pořadí en_CG_SETS_PLACE. */
static const char *const c_CGQ_SETS_PLACE[] = {"stacked", "side", NULL};
/** @brief Jména pohledů okna (hodnoty 0 až 2). */
static const char *const c_CGQ_VIEW[] = {"sheet", "canvas", "screen", NULL};
/** @brief Jména zvětšení archu a mapy: 0 Fit, 1 až 8 pevné, 9 Fit width. */
static const char *const c_CGQ_ZOOM[] = {"fit", "1", "2", "3", "4", "5", "6", "7", "8", "fit_width", NULL};
/** @brief Jména zvětšení plátna: 0 Fit, 1 až 7 = logických px na bod. */
static const char *const c_CGQ_CANVAS_ZOOM[] = {"fit", "4", "8", "12", "16", "24", "32", "48", NULL};
/** @brief Jména nástrojů plátna v pořadí en_CG_CNV_TOOL okna. */
static const char *const c_CGQ_TOOL[] = {"pencil", "eraser", "line", "rect", "fill", NULL};
/** @brief Jména rozsahů Restore from CG-ROM (0 až 3). */
static const char *const c_CGQ_SCOPE[] = {"character", "selection", "set", "everything", NULL};
/** @brief Jména směrů posunu bodů (0 až 3). */
static const char *const c_CGQ_DIR[] = {"left", "right", "up", "down", NULL};
/** @brief Jména strojů v pořadí en_CG_MACHINE okna. */
static const char *const c_CGQ_MACHINE[] = {"mz800", "mz700", "mz1500", NULL};
/** @brief Jména tabulek ASCII (0 EU, 1 JP). */
static const char *const c_CGQ_ASCII[] = {"eu", "jp", NULL};
/** @brief Jména důvodů, proč nejde editovat (0 = jde). */
static const char *const c_CGQ_EDIT_BLOCKED[] = {"", "no_data", "read_only", "frozen", NULL};
/** @brief Jména výběrů znaků čtení (0 až 3). */
static const char *const c_CGQ_FILTER[] = {"all", "nonblank", "used", "differs", NULL};
/** @brief Jména akcí okna (pořadí en_MCP_CG_WIN_ACT v mcp_cg.h). */
static const char *const c_CGQ_ACTION[] = {"flip_h", "flip_v", "rotate", "shift", "invert", "clear", "swap", "undo", "redo",
                                           "restore_from_cgrom", "export", "revert_cgrom", "copy_to_cgram", "save_as_rom",
                                           "load_characters", "save_characters", NULL};
/** @brief Jména rozsahu exportu PNG (0 celý arch, 1 výběr). */
static const char *const c_CGQ_EXPORT_WHAT[] = {"sheet", "selection", NULL};
/** @brief Jména formátů Save characters (0 binární data, 1 arch PNG). */
static const char *const c_CGQ_FILE_FORMAT[] = {"binary", "png", NULL};
/** @brief Jména Read as v Load characters (0 celý soubor, 1 tělo MZF). */
static const char *const c_CGQ_READ_AS[] = {"raw", "mzf_body", NULL};
/** @brief Jména Take v Load characters (0 v pořadí souboru, 1 podle display kódu). */
static const char *const c_CGQ_TAKE[] = {"file_order", "by_code", NULL};

/** @brief Tabulky podle en_CG_QUERY_TABLE. */
static const char *const *const c_CGQ_TABLES[CG_QT_COUNT] = {
    c_CGQ_SOURCE, c_CGQ_BITORDER, c_CGQ_SETS_PLACE, c_CGQ_VIEW,    c_CGQ_ZOOM,         c_CGQ_CANVAS_ZOOM, c_CGQ_TOOL,
    c_CGQ_SCOPE,  c_CGQ_DIR,      c_CGQ_MACHINE,    c_CGQ_ASCII,   c_CGQ_EDIT_BLOCKED, c_CGQ_FILTER,      c_CGQ_ACTION,
    c_CGQ_EXPORT_WHAT, c_CGQ_FILE_FORMAT, c_CGQ_READ_AS, c_CGQ_TAKE,
};

const char *const *cg_query_table(en_CG_QUERY_TABLE t)
{
    if ((unsigned)t >= (unsigned)CG_QT_COUNT) return NULL;
    return c_CGQ_TABLES[t];
}

unsigned cg_query_count(en_CG_QUERY_TABLE t)
{
    const char *const *tab = cg_query_table(t);
    unsigned n = 0;
    if (tab == NULL) return 0;
    while (tab[n] != NULL) n++;
    return n;
}

bool cg_query_from_str(en_CG_QUERY_TABLE t, const char *s, int *out)
{
    const char *const *tab = cg_query_table(t);
    if (tab == NULL || s == NULL) return false;
    for (unsigned i = 0; tab[i] != NULL; i++) {
        if (strcmp(tab[i], s) == 0) {
            *out = (int)i;
            return true;
        }
    }
    return false;
}

const char *cg_query_to_str(en_CG_QUERY_TABLE t, int v)
{
    if (v < 0 || (unsigned)v >= cg_query_count(t)) return NULL;
    return c_CGQ_TABLES[t][v];
}

bool cg_query_source_from_str(const char *s, int *out)
{
    return cg_query_from_str(CG_QT_SOURCE, s, out);
}

const char *cg_query_source_to_str(int source)
{
    return cg_query_to_str(CG_QT_SOURCE, source);
}

bool cg_query_bitorder_from_str(const char *s, en_CG_BITORDER *out)
{
    int v = 0;
    if (!cg_query_from_str(CG_QT_BITORDER, s, &v)) return false;
    *out = (en_CG_BITORDER)v;
    return true;
}

const char *cg_query_bitorder_to_str(en_CG_BITORDER o)
{
    return cg_query_to_str(CG_QT_BITORDER, (int)o);
}

void cg_query_char_hex(const uint8_t ch[CG_CHAR_BYTES], en_CG_BITORDER stored, en_CG_BITORDER want, char out[17])
{
    static const char hexd[] = "0123456789ABCDEF";
    for (unsigned y = 0; y < CG_CHAR_BYTES; y++) {
        const uint8_t b = (stored == want) ? ch[y] : cg_glyph_reverse(ch[y]);
        out[y * 2u] = hexd[b >> 4];
        out[y * 2u + 1u] = hexd[b & 0x0Fu];
    }
    out[16] = 0;
}

void cg_query_char_dots(const uint8_t ch[CG_CHAR_BYTES], en_CG_BITORDER stored, char out[8][9])
{
    const st_CG_FONT f = {ch, 1u, stored};
    for (unsigned y = 0; y < CG_CHAR_BYTES; y++) {
        /* bod podle téhož pravidla jako obraz znaku v okně */
        for (unsigned x = 0; x < 8u; x++) out[y][x] = cg_glyph_dot(&f, 0, x, y) ? '1' : '0';
        out[y][8] = 0;
    }
}

/**
 * @brief Hodnota jedné hex číslice.
 * @param c Znak.
 * @return 0 až 15; -1 = není hex číslice.
 */
static int cgq_hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool cg_query_char_from_hex(const char *hex, en_CG_BITORDER given, en_CG_BITORDER store, uint8_t out[CG_CHAR_BYTES])
{
    uint8_t tmp[CG_CHAR_BYTES];
    if (strlen(hex) != 16u) return false;
    for (unsigned y = 0; y < CG_CHAR_BYTES; y++) {
        const int hi = cgq_hex_digit(hex[y * 2u]), lo = cgq_hex_digit(hex[y * 2u + 1u]);
        if (hi < 0 || lo < 0) return false;
        const uint8_t b = (uint8_t)((hi << 4) | lo);
        tmp[y] = (given == store) ? b : cg_glyph_reverse(b);
    }
    memcpy(out, tmp, CG_CHAR_BYTES);
    return true;
}

bool cg_query_char_from_dots(const char *const rows[8], en_CG_BITORDER store, uint8_t out[CG_CHAR_BYTES])
{
    uint8_t tmp[CG_CHAR_BYTES];
    for (unsigned y = 0; y < CG_CHAR_BYTES; y++) {
        const char *r = rows[y];
        if (strlen(r) != 8u) return false;
        uint8_t b = 0;
        for (unsigned x = 0; x < 8u; x++) {
            if (r[x] != '0' && r[x] != '1') return false;
            if (r[x] == '1') b |= (uint8_t)(1u << ((store == CG_BIT7_LEFT) ? (7u - x) : x));
        }
        tmp[y] = b;
    }
    memcpy(out, tmp, CG_CHAR_BYTES);
    return true;
}

int cg_query_char_index(unsigned set, unsigned code, unsigned sets, unsigned per_set, unsigned first_code)
{
    if (set < 1u || set > sets || per_set == 0) return -1;
    if (sets == 1u) {
        /* jedna sada: kód je pořadí znaku (až 511), glyf obrazovky ho nevyjádří */
        if (code < first_code || code - first_code >= per_set) return -1;
        return (int)(code - first_code);
    }
    if (code > 0xFFu) return -1;
    return cg_screen_glyph_to_index((set - 1u) * 256u + code, sets, per_set, first_code);
}

/**
 * @brief Připojí text k výstupu s ořezáním (jako snprintf() po částech).
 * @param buf  Výstup; smí být NULL při @p size 0.
 * @param size Velikost výstupu.
 * @param len  Dosavadní délka celého textu.
 * @param s    Přidávaný text.
 * @return Nová délka celého textu.
 */
static size_t cgq_append(char *buf, size_t size, size_t len, const char *s)
{
    const size_t n = strlen(s);
    if (size > 0 && len < size - 1u) {
        size_t room = size - 1u - len;
        size_t k = (n < room) ? n : room;
        memcpy(buf + len, s, k);
        buf[len + k] = 0;
    }
    return len + n;
}

size_t cg_query_code_row(const int16_t *pos_char, unsigned cols, unsigned row, unsigned sets, unsigned per_set, unsigned first_code, char *buf,
                         size_t size)
{
    size_t len = 0;
    if (size > 0) buf[0] = 0;
    for (unsigned c = 0; c < cols; c++) {
        char item[16];
        const int ch = pos_char[(size_t)row * cols + c];
        if (ch < 0 || per_set == 0) {
            snprintf(item, sizeof(item), "%s", (sets == 2u) ? "----" : "---");
        } else if (sets == 2u) {
            snprintf(item, sizeof(item), "%u:%02X", (unsigned)ch / per_set + 1u, first_code + (unsigned)ch % per_set);
        } else {
            snprintf(item, sizeof(item), "%03X", first_code + (unsigned)ch);
        }
        if (c > 0) len = cgq_append(buf, size, len, " ");
        len = cgq_append(buf, size, len, item);
    }
    return len;
}

size_t cg_query_screen_row(const st_CG_SCREEN_SRC *s, const int16_t ascii[256], en_CG_QUERY_GRID kind, unsigned row, unsigned col, unsigned cols,
                           char *buf, size_t size)
{
    size_t len = 0;
    if (size > 0) buf[0] = 0;
    if (row >= CG_SCREEN_ROWS || col >= CG_SCREEN_COLS || cols == 0 || cols > CG_SCREEN_COLS - col) return 0;
    for (unsigned c = 0; c < cols; c++) {
        char item[8];
        const unsigned off = cg_screen_cell_offset(s, col + c, row);
        if (kind == CG_QUERY_GRID_ASCII) {
            const int a = (ascii != NULL) ? ascii[s->chr[off]] : -1;
            item[0] = (a >= 0x20 && a <= 0x7E) ? (char)a : '.';
            item[1] = 0;
        } else {
            snprintf(item, sizeof(item), "%s%02X", (c > 0) ? " " : "", (kind == CG_QUERY_GRID_ATTR) ? s->attr[off] : s->chr[off]);
        }
        len = cgq_append(buf, size, len, item);
    }
    return len;
}
