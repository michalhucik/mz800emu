/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_pcg1500_view.c
 * @brief Testy čistého modulu dekódování PCG MZ-1500 pro prohlížeč (mz1500_pcg_view.c).
 *
 * Pokrytí:
 *  - index bodu: levý bod = bit 7, váhy rovin 1, 2, 4, adresa řádku kód * 8 + y;
 *  - barvy: mapa barva -> IGRB, paleta stroje a identita, průhledný index 0, index
 *    s položkou palety 0 = neprůhledná černá, pevné RGB standardního schématu;
 *  - vykreslení znaku a archu, pohledy na jednu rovinu;
 *  - rozvržení archu: předvolby pravidla bloku, shoda s pevnými vzorci dřívější verze okna, bijekce
 *    kód <-> pozice pro vlastní pravidla a úseky, úseky na novém řádku, neplatná rozvržení
 *    a mez 512 řádků, textový zápis pro INI, bloky až 64 x 32;
 *  - návrh pravidla bloku z obsahu obrazovky (kroky a rozměr bloku podle sousedních buněk);
 *  - hranice úseku, použití návrhu na úsek (stejné výsledky jako okno PCG Editor) a šířka archu
 *    pro blok;
 *  - příznaky a počty použití znaků (jen prvních 1000 buněk, horní bity kódu).
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH. Hodnoty jsou
 * spočítané ručně a zapsané jako literály.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_view.h"


/* ===== Fixture ===== */

/** @brief Testované roviny (modrá, červená, zelená). */
static uint8_t g_plane[3][MZ1500_PCG_PLANE_SIZE];

/** @brief Předchozí kopie rovin pro příznak CHANGED. */
static uint8_t g_prev[3][MZ1500_PCG_PLANE_SIZE];

/** @brief VRAM 0D400h (dolních 8 bitů kódu PCG). */
static uint8_t g_vcode[1024];

/** @brief VRAM 0DC00h (PCGHI). */
static uint8_t g_vhi[1024];

/** @brief Buffer archu 33 x 32 znaků (8 x 8 bodů po 4 bajtech na pozici); testy archu ho nepřesáhnou. */
static uint8_t g_sheet[33 * 32 * 8 * 8 * 4];

/** @brief Sestavené rozvržení (velká struktura, proto statická). */
static st_PCG_VIEW_ARRANGE g_arr;

/** @brief Druhé sestavené rozvržení pro testy, které dvě porovnávají. */
static st_PCG_VIEW_ARRANGE g_arr2;

/**
 * @brief Tabulka barev standardního schématu (Normal) jako literály.
 *
 * Opis `g_display_predef_colors` (display.c). Barvy 1 až 7 přes mapu {0, 9..15} musí
 * vyjít stejně jako pevné literály v `tests/mcp/test_mz1500_pcg_colors.py`
 * (`STD_RGB`): kdo změní barvy nebo mapu, musí změnit oba testy.
 */
static const uint32_t k_std_table[16] = {
    0x000000, 0x4040ac, 0xd03400, 0xb40c8c,
    0x406c00, 0x24ccff, 0xe8d430, 0xd0d0d0,
    0x848484, 0x008ce8, 0xff0000, 0xf054cc,
    0x54ff54, 0x80ffff, 0xffff28, 0xffffff
};

/**
 * @brief Očekávané RGB barev stroje 0 až 7 ve standardním schématu.
 *
 * Stejný seznam je v `tests/mcp/test_mz1500_pcg_colors.py` (`STD_RGB`), kde ho
 * e2e test porovnává se skutečným obrazem emulátoru. Kdo změní jeden, musí změnit oba.
 */
static const uint32_t k_std_rgb[8] = {
    0x000000, 0x008CE8, 0xFF0000, 0xF054CC, 0x54FF54, 0x80FFFF, 0xFFFF28, 0xFFFFFF
};

/** @brief Rozlišitelná tabulka: položka i = R 10h + i, G 20h + i, B 30h + i. */
static uint32_t g_dist_table[16];

void setUp(void)
{
    memset(g_plane, 0, sizeof(g_plane));
    memset(g_prev, 0, sizeof(g_prev));
    memset(g_vcode, 0, sizeof(g_vcode));
    memset(g_vhi, 0, sizeof(g_vhi));
    memset(g_sheet, 0xAA, sizeof(g_sheet));
    memset(&g_arr, 0x55, sizeof(g_arr));
    memset(&g_arr2, 0x55, sizeof(g_arr2));
    for (unsigned i = 0; i < 16; i++) {
        g_dist_table[i] = ((0x10u + i) << 16) | ((0x20u + i) << 8) | (0x30u + i);
    }
}

void tearDown(void)
{
}

/** @brief Ověří čtyři bajty RGBA. */
static void assert_rgba(const uint8_t *p, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    TEST_ASSERT_EQUAL_HEX8(r, p[0]);
    TEST_ASSERT_EQUAL_HEX8(g, p[1]);
    TEST_ASSERT_EQUAL_HEX8(b, p[2]);
    TEST_ASSERT_EQUAL_HEX8(a, p[3]);
}

/* ===== 1. pixel_index ===== */

static void test_pixel_index_left_is_bit7(void)
{
    g_plane[0][5 * 8 + 0] = 0x80;
    TEST_ASSERT_EQUAL_UINT8(1, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 5, 0, 0));
    TEST_ASSERT_EQUAL_UINT8(0, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 5, 1, 0));
    TEST_ASSERT_EQUAL_UINT8(0, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 5, 7, 0));
    g_plane[0][5 * 8 + 0] = 0x01;
    TEST_ASSERT_EQUAL_UINT8(1, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 5, 7, 0));
    TEST_ASSERT_EQUAL_UINT8(0, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 5, 0, 0));
}

static void test_pixel_index_plane_weights(void)
{
    g_plane[1][5 * 8 + 0] = 0x80;
    TEST_ASSERT_EQUAL_UINT8(2, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 5, 0, 0));
    TEST_ASSERT_EQUAL_UINT8(0, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 5, 1, 0));
    g_plane[1][5 * 8 + 0] = 0;
    g_plane[2][5 * 8 + 0] = 0x80;
    TEST_ASSERT_EQUAL_UINT8(4, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 5, 0, 0));
    g_plane[0][5 * 8 + 0] = 0x80;
    g_plane[1][5 * 8 + 0] = 0x80;
    TEST_ASSERT_EQUAL_UINT8(7, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 5, 0, 0));
}

static void test_pixel_index_last_offset(void)
{
    g_plane[2][8191] = 0x01;
    TEST_ASSERT_EQUAL_UINT8(4, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 0x3FF, 7, 7));
    TEST_ASSERT_EQUAL_UINT8(0, mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 0x3FF, 6, 7));
}

/* ===== 2. colors ===== */

static void test_color_to_igrb(void)
{
    static const uint8_t exp[8] = {0, 9, 10, 11, 12, 13, 14, 15};
    for (unsigned c = 0; c < 8; c++) {
        TEST_ASSERT_EQUAL_UINT8(exp[c], mz1500_pcg_view_color_to_igrb(c));
    }
    TEST_ASSERT_EQUAL_UINT8(9, mz1500_pcg_view_color_to_igrb(9));    /* 9 & 7 = 1 */
    TEST_ASSERT_EQUAL_UINT8(15, mz1500_pcg_view_color_to_igrb(0xFF)); /* 0FFh & 7 = 7 */
}

static void test_colors_identity_and_machine(void)
{
    uint8_t out[8][4];
    static const uint8_t pal_mix[8] = {0, 6, 2, 1, 7, 4, 3, 5};

    memset(out, 0x55, sizeof(out));
    mz1500_pcg_view_colors(pal_mix, g_dist_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_IDENTITY, out);
    assert_rgba(out[0], 0, 0, 0, 0);
    assert_rgba(out[1], 0x19, 0x29, 0x39, 0xFF);      /* položka 9 */
    assert_rgba(out[7], 0x1F, 0x2F, 0x3F, 0xFF);      /* položka 15 */

    memset(out, 0x55, sizeof(out));
    mz1500_pcg_view_colors(pal_mix, g_dist_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_MACHINE, out);
    assert_rgba(out[0], 0, 0, 0, 0);
    assert_rgba(out[1], 0x1E, 0x2E, 0x3E, 0xFF);  /* paleta[1] = 6 -> položka 14 */
    assert_rgba(out[3], 0x19, 0x29, 0x39, 0xFF);      /* paleta[3] = 1 -> položka 9 */
    for (unsigned i = 1; i < 8; i++) {
        TEST_ASSERT_EQUAL_HEX8(0xFF, out[i][3]);
    }
}

static void test_colors_palette_zero_is_black_not_transparent(void)
{
    uint8_t out[8][4];
    static const uint8_t pal[8] = {0, 0, 2, 3, 4, 5, 6, 7};
    mz1500_pcg_view_colors(pal, g_dist_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_MACHINE, out);
    assert_rgba(out[0], 0, 0, 0, 0);
    assert_rgba(out[1], 0x10, 0x20, 0x30, 0xFF);      /* barva 0 -> položka 0, alfa 255 */
}

static void test_colors_plane_view_ignores_palette(void)
{
    uint8_t out[8][4];
    static const uint8_t pal[8] = {3, 3, 3, 3, 3, 3, 3, 3};
    mz1500_pcg_view_colors(pal, g_dist_table, PCG_VIEW_RED, PCG_VIEW_PAL_MACHINE, out);
    assert_rgba(out[0], 0, 0, 0, 0);
    assert_rgba(out[2], 0x1A, 0x2A, 0x3A, 0xFF);      /* barva 2 -> položka 10 */
}

/** @brief Pevné RGB standardního schématu; tytéž literály má e2e test (STD_RGB). */
static void test_colors_standard_scheme_literals(void)
{
    uint8_t out[8][4];
    static const uint8_t pal_id[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    mz1500_pcg_view_colors(pal_id, k_std_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_IDENTITY, out);
    for (unsigned i = 1; i < 8; i++) {
        uint32_t rgb = ((uint32_t)out[i][0] << 16) | ((uint32_t)out[i][1] << 8) | out[i][2];
        TEST_ASSERT_EQUAL_HEX32(k_std_rgb[i], rgb);
    }
    /* barva 0 se projeví jen jako index, jehož položka palety je 0 */
    static const uint8_t pal_zero[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    mz1500_pcg_view_colors(pal_zero, k_std_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_MACHINE, out);
    uint32_t rgb0 = ((uint32_t)out[5][0] << 16) | ((uint32_t)out[5][1] << 8) | out[5][2];
    TEST_ASSERT_EQUAL_HEX32(k_std_rgb[0], rgb0);
    TEST_ASSERT_EQUAL_HEX8(0xFF, out[5][3]);
}

/* ===== pomocníci rozvržení ===== */

/** @brief Jeden úsek s předvolbou: sestaví ho do @p a a ověří úspěch. */
static void build_simple(st_PCG_VIEW_ARRANGE *a, unsigned width, en_PCG_VIEW_GROUP group)
{
    st_PCG_VIEW_LAYOUT l;
    mz1500_pcg_view_layout_simple(&l, width, group);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_arrange_build(&l, a), "-- simple layout builds");
}

/** @brief Nastaví úsek i rozvržení: from a pravidlo (u předvolby se pole pravidla nečtou). */
static void set_sec(st_PCG_VIEW_LAYOUT *l, unsigned i, unsigned from, en_PCG_VIEW_GROUP g, unsigned gw, unsigned gh, unsigned sx,
                    unsigned sy)
{
    l->sec[i].from = from;
    l->sec[i].group = g;
    l->sec[i].gw = gw;
    l->sec[i].gh = gh;
    l->sec[i].step_x = sx;
    l->sec[i].step_y = sy;
}

/** @brief Rozvržení s jedním úsekem CUSTOM. */
static void custom1(st_PCG_VIEW_LAYOUT *l, unsigned width, unsigned gw, unsigned gh, unsigned sx, unsigned sy)
{
    memset(l, 0, sizeof(*l));
    l->width = width;
    l->nsections = 1;
    set_sec(l, 0, 0, PCG_VIEW_GROUP_CUSTOM, gw, gh, sx, sy);
}

/* ===== 3. render_char, render_sheet ===== */

static void test_render_sheet_char33_at_8_8(void)
{
    uint8_t colors[8][4];
    static const uint8_t pal_id[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    const size_t stride = 32 * 8 * 4;

    build_simple(&g_arr, 32, PCG_VIEW_GROUP_NONE);
    g_plane[0][33 * 8 + 0] = 0x80;
    mz1500_pcg_view_colors(pal_id, g_dist_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_IDENTITY, colors);
    mz1500_pcg_view_render_sheet((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, &g_arr, PCG_VIEW_COLOR, colors, g_sheet, stride);
    assert_rgba(&g_sheet[8 * stride + 8 * 4], 0x19, 0x29, 0x39, 0xFF);
    assert_rgba(&g_sheet[8 * stride + 9 * 4], 0, 0, 0, 0);
    assert_rgba(&g_sheet[0], 0, 0, 0, 0);
    /* poslední bod archu 256 x 256 je zapsaný (znak 1023, průhledný) */
    assert_rgba(&g_sheet[255 * stride + 255 * 4], 0, 0, 0, 0);
}

static void test_render_char_plane_view(void)
{
    uint8_t colors[8][4];
    uint8_t buf[8 * 8 * 4];
    static const uint8_t pal_id[8] = {0, 1, 2, 3, 4, 5, 6, 7};

    g_plane[0][7 * 8 + 2] = 0xC0;  /* modrá: body 0, 1 */
    g_plane[1][7 * 8 + 2] = 0x80;  /* červená: bod 0 */
    mz1500_pcg_view_colors(pal_id, g_dist_table, PCG_VIEW_RED, PCG_VIEW_PAL_IDENTITY, colors);
    memset(buf, 0xAA, sizeof(buf));
    mz1500_pcg_view_render_char((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 7, PCG_VIEW_RED, colors, buf, 8 * 4);
    assert_rgba(&buf[2 * 32 + 0], 0x1A, 0x2A, 0x3A, 0xFF);  /* barva 2 */
    assert_rgba(&buf[2 * 32 + 4], 0, 0, 0, 0);              /* jen modrá -> v pohledu Red průhledný */

    mz1500_pcg_view_colors(pal_id, g_dist_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_IDENTITY, colors);
    mz1500_pcg_view_render_char((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 7, PCG_VIEW_COLOR, colors, buf, 8 * 4);
    assert_rgba(&buf[2 * 32 + 0], 0x1B, 0x2B, 0x3B, 0xFF);  /* index 3 -> položka 11 */
    assert_rgba(&buf[2 * 32 + 4], 0x19, 0x29, 0x39, 0xFF);  /* index 1 -> položka 9 */
}

/* ===== 4. layout ===== */

/** @brief Projde všech 1024 kódů a všechny pozice: inverze, jedinečnost, prázdná místa. */
static void check_layout(unsigned width, en_PCG_VIEW_GROUP group, unsigned exp_rows, unsigned exp_empty)
{
    static uint8_t seen[MZ1500_PCG_CHARS];
    build_simple(&g_arr, width, group);
    TEST_ASSERT_EQUAL_UINT(exp_rows, mz1500_pcg_view_layout_rows(&g_arr));

    for (unsigned code = 0; code < MZ1500_PCG_CHARS; code++) {
        unsigned c = 9999, r = 9999;
        TEST_ASSERT_TRUE(mz1500_pcg_view_layout_pos_of(&g_arr, code, &c, &r));
        TEST_ASSERT_LESS_THAN_UINT(width, c);
        TEST_ASSERT_LESS_THAN_UINT(exp_rows, r);
        TEST_ASSERT_EQUAL_INT((int)code, mz1500_pcg_view_layout_code_at(&g_arr, c, r));
    }
    memset(seen, 0, sizeof(seen));
    unsigned empty = 0;
    for (unsigned r = 0; r < exp_rows; r++) {
        for (unsigned c = 0; c < width; c++) {
            int code = mz1500_pcg_view_layout_code_at(&g_arr, c, r);
            if (code < 0) {
                empty++;
                continue;
            }
            TEST_ASSERT_EQUAL_UINT8(0, seen[code]);
            seen[code] = 1;
        }
    }
    TEST_ASSERT_EQUAL_UINT(exp_empty, empty);
    TEST_ASSERT_EQUAL_INT(-1, mz1500_pcg_view_layout_code_at(&g_arr, width, 0));
    TEST_ASSERT_EQUAL_INT(-1, mz1500_pcg_view_layout_code_at(&g_arr, 0, exp_rows));
    unsigned c = 0, r = 0;
    TEST_ASSERT_FALSE(mz1500_pcg_view_layout_pos_of(&g_arr, 1024, &c, &r));
}

static void test_layout_all(void)
{
    check_layout(32, PCG_VIEW_GROUP_NONE, 32, 0);
    check_layout(40, PCG_VIEW_GROUP_NONE, 26, 16);
    check_layout(16, PCG_VIEW_GROUP_NONE, 64, 0);
    check_layout(32, PCG_VIEW_GROUP_2X2_ROWS, 32, 0);
    check_layout(32, PCG_VIEW_GROUP_2X2_COLS, 32, 0);
}

static void test_layout_2x2_positions(void)
{
    build_simple(&g_arr, 32, PCG_VIEW_GROUP_2X2_ROWS);
    build_simple(&g_arr2, 32, PCG_VIEW_GROUP_2X2_COLS);
    TEST_ASSERT_EQUAL_INT(0, mz1500_pcg_view_layout_code_at(&g_arr, 0, 0));
    TEST_ASSERT_EQUAL_INT(1, mz1500_pcg_view_layout_code_at(&g_arr, 1, 0));
    TEST_ASSERT_EQUAL_INT(2, mz1500_pcg_view_layout_code_at(&g_arr, 0, 1));
    TEST_ASSERT_EQUAL_INT(3, mz1500_pcg_view_layout_code_at(&g_arr, 1, 1));
    TEST_ASSERT_EQUAL_INT(4, mz1500_pcg_view_layout_code_at(&g_arr, 2, 0));
    TEST_ASSERT_EQUAL_INT(64, mz1500_pcg_view_layout_code_at(&g_arr, 0, 2));  /* blok 16 = druhá řada bloků */
    TEST_ASSERT_EQUAL_INT(2, mz1500_pcg_view_layout_code_at(&g_arr2, 1, 0));
    TEST_ASSERT_EQUAL_INT(1, mz1500_pcg_view_layout_code_at(&g_arr2, 0, 1));
}

/* ===== 4a. pravidlo bloku a úseky ===== */

/** @brief Předvolby dají pravidla 1 x 1 (1, 1), 2 x 2 rows (1, 2), 2 x 2 columns (2, 1); CUSTOM pole úseku. */
static void test_section_rule(void)
{
    static const struct {
        en_PCG_VIEW_GROUP g;
        unsigned gw, gh, sx, sy;
    } exp[3] = {{PCG_VIEW_GROUP_NONE, 1, 1, 1, 1}, {PCG_VIEW_GROUP_2X2_ROWS, 2, 2, 1, 2}, {PCG_VIEW_GROUP_2X2_COLS, 2, 2, 2, 1}};
    for (unsigned i = 0; i < 3; i++) {
        st_PCG_VIEW_SECTION s = {0, exp[i].g, 7, 7, 99, 99}; /* pole pravidla se u předvolby nečtou */
        unsigned gw = 0, gh = 0, sx = 0, sy = 0;
        mz1500_pcg_view_section_rule(&s, &gw, &gh, &sx, &sy);
        TEST_ASSERT_EQUAL_UINT(exp[i].gw, gw);
        TEST_ASSERT_EQUAL_UINT(exp[i].gh, gh);
        TEST_ASSERT_EQUAL_UINT(exp[i].sx, sx);
        TEST_ASSERT_EQUAL_UINT(exp[i].sy, sy);
    }
    st_PCG_VIEW_SECTION c = {0, PCG_VIEW_GROUP_CUSTOM, 3, 1, 16, 5};
    unsigned gw = 0, gh = 0, sx = 0, sy = 0;
    mz1500_pcg_view_section_rule(&c, &gw, &gh, &sx, &sy);
    TEST_ASSERT_EQUAL_UINT(3, gw);
    TEST_ASSERT_EQUAL_UINT(1, gh);
    TEST_ASSERT_EQUAL_UINT(16, sx);
    TEST_ASSERT_EQUAL_UINT(5, sy);
}

/**
 * @brief Referenční výška archu podle pevného vzorce dřívější verze okna (opis mz1500_pcg_view_layout_rows() z `2210a6dc`).
 * @param width Šířka (u 2 x 2 sudá).
 * @param group NONE, 2X2_ROWS nebo 2X2_COLS.
 */
static unsigned ref_a_rows(unsigned width, en_PCG_VIEW_GROUP group)
{
    if (group == PCG_VIEW_GROUP_NONE) return (MZ1500_PCG_CHARS + width - 1u) / width;
    const unsigned blocks_per_row = width / 2u;
    const unsigned block_rows = (MZ1500_PCG_CHARS / 4u + blocks_per_row - 1u) / blocks_per_row;
    return block_rows * 2u;
}

/**
 * @brief Referenční kód na pozici podle pevného vzorce dřívější verze okna (opis mz1500_pcg_view_layout_code_at() z `2210a6dc`).
 * @param width Šířka (u 2 x 2 sudá).
 * @param group NONE, 2X2_ROWS nebo 2X2_COLS.
 * @param col   Sloupec.
 * @param row   Řádek.
 * @return Kód nebo -1.
 */
static int ref_a_code_at(unsigned width, en_PCG_VIEW_GROUP group, unsigned col, unsigned row)
{
    const unsigned rows = ref_a_rows(width, group);
    if (col >= width || row >= rows) return -1;
    if (group == PCG_VIEW_GROUP_NONE) {
        const unsigned n = row * width + col;
        return (n < MZ1500_PCG_CHARS) ? (int)n : -1;
    }
    const unsigned blocks_per_row = width / 2u;
    const unsigned b = (row / 2u) * blocks_per_row + (col / 2u);
    if (b >= MZ1500_PCG_CHARS / 4u) return -1;
    const unsigned dx = col % 2u;
    const unsigned dy = row % 2u;
    const unsigned k = (group == PCG_VIEW_GROUP_2X2_ROWS) ? (dx + 2u * dy) : (2u * dx + dy);
    return (int)(b * 4u + k);
}

/** @brief Regrese: předvolby s jedním úsekem dají přesně rozvržení pevných vzorců (šířky 2 až 128, u 2 x 2 sudé). */
static void test_regression_vs_step_a(void)
{
    static const en_PCG_VIEW_GROUP groups[3] = {PCG_VIEW_GROUP_NONE, PCG_VIEW_GROUP_2X2_ROWS, PCG_VIEW_GROUP_2X2_COLS};
    unsigned checked = 0;
    for (unsigned w = PCG_VIEW_WIDTH_MIN; w <= PCG_VIEW_WIDTH_MAX; w++) {
        for (unsigned g = 0; g < 3; g++) {
            if (groups[g] != PCG_VIEW_GROUP_NONE && (w % 2u) != 0) continue;
            char msg[64];
            snprintf(msg, sizeof(msg), "-- width %u, group %u", w, g);
            st_PCG_VIEW_LAYOUT l;
            mz1500_pcg_view_layout_simple(&l, w, groups[g]);
            TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_arrange_build(&l, &g_arr), msg);
            const unsigned rows = ref_a_rows(w, groups[g]);
            TEST_ASSERT_EQUAL_UINT_MESSAGE(rows, mz1500_pcg_view_layout_rows(&g_arr), msg);
            for (unsigned r = 0; r < rows; r++)
                for (unsigned c = 0; c < w; c++)
                    if (ref_a_code_at(w, groups[g], c, r) != mz1500_pcg_view_layout_code_at(&g_arr, c, r)) {
                        TEST_FAIL_MESSAGE(msg);
                    }
            checked++;
        }
    }
    TEST_ASSERT_EQUAL_UINT(127 + 64 + 64, checked);
}

/** @brief Ověří bijekci sestaveného rozvržení: každý kód má pozici, code_at[pos_of[k]] == k, neprázdných pozic je 1024. */
static void check_bijection(const st_PCG_VIEW_LAYOUT *l, const char *name)
{
    char msg[96];
    snprintf(msg, sizeof(msg), "-- %s", name);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_layout_valid(l), msg);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_arrange_build(l, &g_arr), msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(l->width, g_arr.width, msg);
    TEST_ASSERT_TRUE_MESSAGE(g_arr.rows >= 1 && g_arr.rows <= PCG_VIEW_SHEET_MAX_ROWS, msg);
    for (unsigned k = 0; k < MZ1500_PCG_CHARS; k++) {
        unsigned c = 9999, r = 9999;
        TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_layout_pos_of(&g_arr, k, &c, &r), msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE((int)k, mz1500_pcg_view_layout_code_at(&g_arr, c, r), msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE((int)k, g_arr.code_at[g_arr.pos_of[k]], msg);
    }
    unsigned nonempty = 0;
    for (unsigned r = 0; r < g_arr.rows; r++)
        for (unsigned c = 0; c < g_arr.width; c++)
            if (mz1500_pcg_view_layout_code_at(&g_arr, c, r) >= 0) nonempty++;
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1024, nonempty, msg);
}

/** @brief Tři úseky 000 1x1 / 100 2x2c / 200 c3,2,1,3 na šířce @p width. */
static void three_sections(st_PCG_VIEW_LAYOUT *l, unsigned width)
{
    memset(l, 0, sizeof(*l));
    l->width = width;
    l->nsections = 3;
    set_sec(l, 0, 0x000, PCG_VIEW_GROUP_NONE, 1, 1, 1, 1);
    set_sec(l, 1, 0x100, PCG_VIEW_GROUP_2X2_COLS, 2, 2, 2, 1);
    set_sec(l, 2, 0x200, PCG_VIEW_GROUP_CUSTOM, 3, 2, 1, 3);
}

/** @brief 16 úseků 1 x 1 po 40h. */
static void sixteen_sections(st_PCG_VIEW_LAYOUT *l, unsigned width)
{
    memset(l, 0, sizeof(*l));
    l->width = width;
    l->nsections = PCG_VIEW_MAX_SECTIONS;
    for (unsigned i = 0; i < PCG_VIEW_MAX_SECTIONS; i++) set_sec(l, i, i * 0x40u, PCG_VIEW_GROUP_NONE, 1, 1, 1, 1);
}

/** @brief Bijekce pro vlastní pravidla a úseky. */
static void test_bijection_set(void)
{
    st_PCG_VIEW_LAYOUT l;
    custom1(&l, 32, 2, 2, 16, 1);
    check_bijection(&l, "2x2 step 16,1");
    custom1(&l, 32, 3, 1, 1, 1);
    check_bijection(&l, "3x1 step 1,1");
    custom1(&l, 32, 2, 2, 3, 7);
    check_bijection(&l, "2x2 step 3,7");
    three_sections(&l, 32);
    check_bijection(&l, "three sections");
    sixteen_sections(&l, 32);
    check_bijection(&l, "16 sections");
    custom1(&l, 32, 8, 8, 1, 8);
    check_bijection(&l, "8x8 step 1,8");
    /* lichá šířka s blokem 2 x 2 je nově platná (vpravo zůstane prázdný sloupec) */
    l.width = 33;
    l.nsections = 1;
    set_sec(&l, 0, 0, PCG_VIEW_GROUP_2X2_ROWS, 2, 2, 1, 2);
    check_bijection(&l, "2x2 rows on width 33");
    TEST_ASSERT_EQUAL_INT(-1, mz1500_pcg_view_layout_code_at(&g_arr, 32, 0));
}

/**
 * @brief Blok 2 x 2 s krokem 16, 1 (n, n+16 / n+1, n+17) na šířce 32: bloky 1, 2, 8 a 9.
 *
 * První blok 00h, 10h / 01h, 11h, druhý 02h, 12h / 03h, 13h, ..., osmý 0Eh, 1Eh / 0Fh, 1Fh; devátý
 * začne základem 20h (kódy 10h až 1Fh už mají pozici).
 */
static void test_block_step16_positions(void)
{
    st_PCG_VIEW_LAYOUT l;
    custom1(&l, 32, 2, 2, 16, 1);
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));
    /* blok 1: 00h, 10h / 01h, 11h na sloupcích 0, 1 */
    TEST_ASSERT_EQUAL_INT(0x00, mz1500_pcg_view_layout_code_at(&g_arr, 0, 0));
    TEST_ASSERT_EQUAL_INT(0x10, mz1500_pcg_view_layout_code_at(&g_arr, 1, 0));
    TEST_ASSERT_EQUAL_INT(0x01, mz1500_pcg_view_layout_code_at(&g_arr, 0, 1));
    TEST_ASSERT_EQUAL_INT(0x11, mz1500_pcg_view_layout_code_at(&g_arr, 1, 1));
    /* blok 2: 02h, 12h / 03h, 13h na sloupcích 2, 3 */
    TEST_ASSERT_EQUAL_INT(0x02, mz1500_pcg_view_layout_code_at(&g_arr, 2, 0));
    TEST_ASSERT_EQUAL_INT(0x12, mz1500_pcg_view_layout_code_at(&g_arr, 3, 0));
    TEST_ASSERT_EQUAL_INT(0x03, mz1500_pcg_view_layout_code_at(&g_arr, 2, 1));
    TEST_ASSERT_EQUAL_INT(0x13, mz1500_pcg_view_layout_code_at(&g_arr, 3, 1));
    /* blok 8: 0Eh, 1Eh / 0Fh, 1Fh na sloupcích 14, 15 */
    TEST_ASSERT_EQUAL_INT(0x0E, mz1500_pcg_view_layout_code_at(&g_arr, 14, 0));
    TEST_ASSERT_EQUAL_INT(0x1E, mz1500_pcg_view_layout_code_at(&g_arr, 15, 0));
    TEST_ASSERT_EQUAL_INT(0x0F, mz1500_pcg_view_layout_code_at(&g_arr, 14, 1));
    TEST_ASSERT_EQUAL_INT(0x1F, mz1500_pcg_view_layout_code_at(&g_arr, 15, 1));
    /* blok 9 začíná základem 20h: 20h, 30h / 21h, 31h na sloupcích 16, 17 */
    TEST_ASSERT_EQUAL_INT(0x20, mz1500_pcg_view_layout_code_at(&g_arr, 16, 0));
    TEST_ASSERT_EQUAL_INT(0x30, mz1500_pcg_view_layout_code_at(&g_arr, 17, 0));
    TEST_ASSERT_EQUAL_INT(0x21, mz1500_pcg_view_layout_code_at(&g_arr, 16, 1));
    TEST_ASSERT_EQUAL_INT(0x31, mz1500_pcg_view_layout_code_at(&g_arr, 17, 1));
    unsigned c = 0, r = 0;
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_pos_of(&g_arr, 0x10, &c, &r));
    TEST_ASSERT_EQUAL_UINT(1, c);
    TEST_ASSERT_EQUAL_UINT(0, r);
    /* 1024 kódů = 256 bloků po 16 na řadu = 16 řad po 2 řádcích */
    TEST_ASSERT_EQUAL_UINT(32, mz1500_pcg_view_layout_rows(&g_arr));
}

/** @brief Každý úsek začíná na novém řádku pod předchozím úsekem. */
static void test_sections_start_new_row(void)
{
    st_PCG_VIEW_LAYOUT l;
    /* šířka 40: úsek 0 (256 znaků 1 x 1) zabere 7 řádků, poslední z nich jen zčásti */
    three_sections(&l, 40);
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));
    TEST_ASSERT_EQUAL_UINT(3, g_arr.nsections);
    TEST_ASSERT_EQUAL_UINT(0, g_arr.sec_first_row[0]);
    TEST_ASSERT_EQUAL_UINT(7, g_arr.sec_first_row[1]);
    unsigned c = 0, r = 0;
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_pos_of(&g_arr, 0x0FF, &c, &r));
    TEST_ASSERT_EQUAL_UINT(15, c); /* 255 = 6 * 40 + 15 */
    TEST_ASSERT_EQUAL_UINT(6, r);
    TEST_ASSERT_EQUAL_INT(-1, mz1500_pcg_view_layout_code_at(&g_arr, 16, 6)); /* zbytek řádku 6 prázdný */
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_pos_of(&g_arr, 0x100, &c, &r));
    TEST_ASSERT_EQUAL_UINT(0, c);
    TEST_ASSERT_EQUAL_UINT(7, r);
    /* úsek 1: 64 bloků 2 x 2, 20 na řadu -> 4 řady po 2 řádcích */
    TEST_ASSERT_EQUAL_UINT(15, g_arr.sec_first_row[2]);
    /* úsek 2: 512 kódů v blocích 3 x 2 po 6 kódech -> 86 bloků, 13 na řadu -> 7 řad po 2 řádcích */
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_pos_of(&g_arr, 0x200, &c, &r));
    TEST_ASSERT_EQUAL_UINT(0, c);
    TEST_ASSERT_EQUAL_UINT(15, r);
    TEST_ASSERT_EQUAL_UINT(15 + 14, mz1500_pcg_view_layout_rows(&g_arr));
    /* poslední řádek úseku i je nad prvním řádkem úseku i + 1 */
    for (unsigned k = 0; k < MZ1500_PCG_CHARS; k++) {
        TEST_ASSERT_TRUE(mz1500_pcg_view_layout_pos_of(&g_arr, k, &c, &r));
        const unsigned s = mz1500_pcg_view_layout_section_of(&l, k);
        TEST_ASSERT_TRUE(r >= g_arr.sec_first_row[s]);
        if (s + 1 < l.nsections) TEST_ASSERT_TRUE(r < g_arr.sec_first_row[s + 1]);
    }
    /* section_of */
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_view_layout_section_of(&l, 0x0FF));
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_view_layout_section_of(&l, 0x100));
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_view_layout_section_of(&l, 0x3FF));
}

/** @brief Neplatná rozvržení a mez 512 řádků. */
static void test_layout_invalid(void)
{
    st_PCG_VIEW_LAYOUT l;
    TEST_ASSERT_FALSE(mz1500_pcg_view_layout_valid(NULL));

    mz1500_pcg_view_layout_simple(&l, 32, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_valid(&l));
    l.nsections = 0;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- 0 sections");
    l.nsections = PCG_VIEW_MAX_SECTIONS + 1;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- 17 sections");

    /* šířka 0, 1, 129 */
    mz1500_pcg_view_layout_simple(&l, 0, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_FALSE(mz1500_pcg_view_layout_valid(&l));
    mz1500_pcg_view_layout_simple(&l, 1, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_FALSE(mz1500_pcg_view_layout_valid(&l));
    mz1500_pcg_view_layout_simple(&l, 129, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_FALSE(mz1500_pcg_view_layout_valid(&l));

    /* from neroste, první není 0, from = 400h */
    three_sections(&l, 32);
    l.sec[2].from = 0x100;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- from does not grow");
    three_sections(&l, 32);
    l.sec[0].from = 0x010;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- first from is not 0");
    three_sections(&l, 32);
    l.sec[2].from = 0x400;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- from = 400h");

    /* gw = 65, gh = 33, gw = 0, krok 0, krok 1024, gw > width, neznámá předvolba */
    custom1(&l, 128, 65, 1, 1, 1);
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- gw = 65");
    custom1(&l, 128, 2, 33, 1, 1);
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- gh = 33");
    custom1(&l, 32, 0, 1, 1, 1);
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- gw = 0");
    custom1(&l, 128, PCG_VIEW_BLOCK_W_MAX, PCG_VIEW_BLOCK_H_MAX, 1, 1);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- 64 x 32 is valid");
    custom1(&l, 40, 64, 1, 1, 1);
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- gw 64 > width 40");
    custom1(&l, 32, 2, 2, 0, 1);
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- step 0");
    custom1(&l, 32, 2, 2, 1, 1024);
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- step 1024");
    custom1(&l, 4, 5, 1, 1, 1);
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- gw > width");
    custom1(&l, 32, 1, 1, 1, 1);
    l.sec[0].group = (en_PCG_VIEW_GROUP)7;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- unknown group");
    TEST_ASSERT_FALSE(mz1500_pcg_view_arrange_build(&l, &g_arr));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_view_layout_rows(&g_arr));
    TEST_ASSERT_EQUAL_INT(-1, mz1500_pcg_view_layout_code_at(&g_arr, 0, 0));

    /* přes 512 řádků: šířka 2, blok 2 x 8 s krokem 1, 512 -> 256 bloků po jednom na řadu = 2048 řádků */
    custom1(&l, 2, 2, 8, 1, 512);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_valid(&l));
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_arrange_build(&l, &g_arr), "-- 2048 rows");
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_view_layout_rows(&g_arr));
    unsigned c = 0, r = 0;
    TEST_ASSERT_FALSE(mz1500_pcg_view_layout_pos_of(&g_arr, 0, &c, &r));

    /* hraniční případ: šířka 2, blok 1 x 8 s krokem 1, 1 = přesně 512 řádků */
    custom1(&l, 2, 1, 8, 1, 1);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_arrange_build(&l, &g_arr), "-- exactly 512 rows");
    TEST_ASSERT_EQUAL_UINT(512, mz1500_pcg_view_layout_rows(&g_arr));
    /* šířka 2 bez seskupení také 512, šířka 128 8 řádků */
    build_simple(&g_arr, 2, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_EQUAL_UINT(512, mz1500_pcg_view_layout_rows(&g_arr));
    build_simple(&g_arr, 128, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_EQUAL_UINT(8, mz1500_pcg_view_layout_rows(&g_arr));
}

/** @brief Porovná úseky dvou rozvržení (from, předvolba a výsledné pravidlo). */
static void assert_same_sections(const st_PCG_VIEW_LAYOUT *a, const st_PCG_VIEW_LAYOUT *b)
{
    TEST_ASSERT_EQUAL_UINT(a->nsections, b->nsections);
    for (unsigned i = 0; i < a->nsections; i++) {
        unsigned ra[4], rb[4];
        TEST_ASSERT_EQUAL_UINT(a->sec[i].from, b->sec[i].from);
        TEST_ASSERT_EQUAL_INT(a->sec[i].group, b->sec[i].group);
        mz1500_pcg_view_section_rule(&a->sec[i], &ra[0], &ra[1], &ra[2], &ra[3]);
        mz1500_pcg_view_section_rule(&b->sec[i], &rb[0], &rb[1], &rb[2], &rb[3]);
        TEST_ASSERT_EQUAL_UINT_ARRAY(ra, rb, 4);
    }
}

/** @brief Zápis do textu a čtení zpět dá totéž rozvržení (i totéž sestavení). */
static void check_text_roundtrip(const st_PCG_VIEW_LAYOUT *l)
{
    char text[PCG_VIEW_LAYOUT_TEXT_MAX];
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_to_text(l, text, sizeof(text)));
    st_PCG_VIEW_LAYOUT back;
    mz1500_pcg_view_layout_simple(&back, l->width, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_layout_from_text(&back, text), text);
    TEST_ASSERT_EQUAL_UINT(l->width, back.width);
    assert_same_sections(l, &back);
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(l, &g_arr));
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&back, &g_arr2));
    TEST_ASSERT_EQUAL_UINT(g_arr.rows, g_arr2.rows);
    TEST_ASSERT_EQUAL_HEX16_ARRAY(g_arr.pos_of, g_arr2.pos_of, MZ1500_PCG_CHARS);
}

/** @brief Textový zápis pro INI a chybné texty. */
static void test_layout_text(void)
{
    st_PCG_VIEW_LAYOUT l;
    char text[PCG_VIEW_LAYOUT_TEXT_MAX];

    /* tvar zápisu (formát v Doxygenu mz1500_pcg_view_layout_to_text()) */
    memset(&l, 0, sizeof(l));
    l.width = 32;
    l.nsections = 3;
    set_sec(&l, 0, 0x000, PCG_VIEW_GROUP_NONE, 1, 1, 1, 1);
    set_sec(&l, 1, 0x100, PCG_VIEW_GROUP_2X2_COLS, 2, 2, 2, 1);
    set_sec(&l, 2, 0x200, PCG_VIEW_GROUP_CUSTOM, 2, 2, 16, 1);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_to_text(&l, text, sizeof(text)));
    TEST_ASSERT_EQUAL_STRING("000:1x1;100:2x2c;200:c2,2,16,1", text);
    mz1500_pcg_view_layout_simple(&l, 32, PCG_VIEW_GROUP_2X2_ROWS);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_to_text(&l, text, sizeof(text)));
    TEST_ASSERT_EQUAL_STRING("000:2x2r", text);
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_to_text(&l, text, 8), "-- buffer too small");

    /* zápis a čtení zpět pro rozvržení z bodu 3 */
    custom1(&l, 32, 2, 2, 16, 1);
    check_text_roundtrip(&l);
    custom1(&l, 32, 3, 1, 1, 1);
    check_text_roundtrip(&l);
    custom1(&l, 32, 2, 2, 3, 7);
    check_text_roundtrip(&l);
    three_sections(&l, 32);
    check_text_roundtrip(&l);
    sixteen_sections(&l, 32);
    check_text_roundtrip(&l);
    custom1(&l, 32, 8, 8, 1, 8);
    check_text_roundtrip(&l);
    /* nejdelší zápis se vejde do PCG_VIEW_LAYOUT_TEXT_MAX */
    memset(&l, 0, sizeof(l));
    l.width = 128;
    l.nsections = PCG_VIEW_MAX_SECTIONS;
    for (unsigned i = 0; i < PCG_VIEW_MAX_SECTIONS; i++)
        set_sec(&l, i, i * 0x40u, PCG_VIEW_GROUP_CUSTOM, PCG_VIEW_BLOCK_W_MAX, PCG_VIEW_BLOCK_H_MAX, 1023, 1023);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_to_text(&l, text, sizeof(text)));
    TEST_ASSERT_EQUAL_UINT(20u + 15u * 21u, strlen(text)); /* "000:c64,32,1023,1023" a 15 x ";xxx:c64,32,1023,1023" */
    st_PCG_VIEW_LAYOUT back;
    mz1500_pcg_view_layout_simple(&back, 128, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_from_text(&back, text));
    assert_same_sections(&l, &back);

    /* malá písmena hex a 1 až 3 číslice from */
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_from_text(&back, "0:1x1;1a0:c3,1,1,1"));
    TEST_ASSERT_EQUAL_UINT(2, back.nsections);
    TEST_ASSERT_EQUAL_UINT(0x1A0, back.sec[1].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_CUSTOM, back.sec[1].group);

    /* největší blok 64 x 32 parser přijme */
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_from_text(&back, "000:c64,32,1,1"));
    TEST_ASSERT_EQUAL_UINT(64, back.sec[0].gw);
    TEST_ASSERT_EQUAL_UINT(32, back.sec[0].gh);

    /* chybné texty vrátí false a cíl nezmění */
    static const char *const bad[] = {"",
                                      "xyz",
                                      "000:9x9",
                                      "100:1x1",
                                      "000:1x1;",
                                      "000:1x1;;100:1x1",
                                      "000:1x1;100:2x2c;100:1x1",
                                      "000:1x1;400:1x1",
                                      "000:c65,1,1,1",
                                      "000:c1,33,1,1",
                                      "000:c0,1,1,1",
                                      "000:c2,2,0,1",
                                      "000:c2,2,1",
                                      "000:c2,2,1,1,1",
                                      "0000:1x1",
                                      "000 :1x1",
                                      "000:1x1;001:1x1;002:1x1;003:1x1;004:1x1;005:1x1;006:1x1;007:1x1;"
                                      "008:1x1;009:1x1;00A:1x1;00B:1x1;00C:1x1;00D:1x1;00E:1x1;00F:1x1;010:1x1"};
    three_sections(&l, 32);
    st_PCG_VIEW_LAYOUT copy = l;
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_from_text(&l, bad[i]), bad[i]);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&copy, &l, sizeof(l), bad[i]);
    }
    TEST_ASSERT_FALSE(mz1500_pcg_view_layout_from_text(&l, NULL));
    TEST_ASSERT_EQUAL_MEMORY(&copy, &l, sizeof(l));
}

/* ===== 4b. velké bloky a návrh pravidla z obrazovky ===== */

/**
 * @brief Blok 31 x 25 s krokem 27, 1 od 085h na šířce 40: pozice (x, y) bloku nese kód 085h + 27x + y, rozvržení je bijekce.
 *
 * Úsek 000h až 084h (1 x 1) zabere 4 řádky (133 kódů po 40), blok druhého úseku tedy začíná řádkem 4.
 */
static void test_big_block_bitmap_columns(void)
{
    st_PCG_VIEW_LAYOUT l;
    memset(&l, 0, sizeof(l));
    l.width = 40;
    l.nsections = 2;
    set_sec(&l, 0, 0x000, PCG_VIEW_GROUP_NONE, 1, 1, 1, 1);
    set_sec(&l, 1, 0x085, PCG_VIEW_GROUP_CUSTOM, 31, 25, 27, 1);
    check_bijection(&l, "31x25 step 27,1 from 085h");
    TEST_ASSERT_EQUAL_UINT(4, g_arr.sec_first_row[1]);
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) TEST_ASSERT_EQUAL_INT((int)(0x085u + 27u * x + y), mz1500_pcg_view_layout_code_at(&g_arr, x, 4u + y));
    /* sloupce 31 až 39 vedle bloku zůstanou prázdné (jeden blok na řadu) */
    TEST_ASSERT_EQUAL_INT(-1, mz1500_pcg_view_layout_code_at(&g_arr, 31, 4));
}

/**
 * @brief Blok 64 x 32 se sestaví bez přetečení: s krokem 1, 64 jeden blok pojme všech 1024 kódů (16 řádků
 *        obsazených, řada bloků 32 řádků); s kroky 1023, 1023 nese blok nejvýš dva kódy a arch přeteče 512 řádků.
 */
static void test_big_block_64x32(void)
{
    st_PCG_VIEW_LAYOUT l;
    custom1(&l, 64, PCG_VIEW_BLOCK_W_MAX, PCG_VIEW_BLOCK_H_MAX, 1, 64);
    check_bijection(&l, "64x32 step 1,64");
    TEST_ASSERT_EQUAL_UINT(32, mz1500_pcg_view_layout_rows(&g_arr));
    TEST_ASSERT_EQUAL_INT(0x3FF, mz1500_pcg_view_layout_code_at(&g_arr, 63, 15));
    TEST_ASSERT_EQUAL_INT(-1, mz1500_pcg_view_layout_code_at(&g_arr, 0, 16));

    custom1(&l, 128, PCG_VIEW_BLOCK_W_MAX, PCG_VIEW_BLOCK_H_MAX, 1023, 1023);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_valid(&l));
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_arrange_build(&l, &g_arr), "-- 64x32 step 1023,1023 needs more than 512 rows");
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_view_layout_rows(&g_arr));

    /* 64 x 32 s krokem 1, 1 na šířce 128: blok b, b+1, ... a dolů b+1: kódy se překrývají, bijekce platí */
    custom1(&l, 128, PCG_VIEW_BLOCK_W_MAX, PCG_VIEW_BLOCK_H_MAX, 1, 1);
    check_bijection(&l, "64x32 step 1,1");
}

/**
 * @brief Nastaví buňku obrazovky (x, y) s povoleným PCG a 10bitovým kódem (bity 9 a 8 do PCGHI).
 * @param x    Sloupec 0 až 39.
 * @param y    Řádek 0 až 24.
 * @param code Kód 0 až 3FFh.
 */
static void scr_set(unsigned x, unsigned y, unsigned code)
{
    const unsigned i = y * 40u + x;
    g_vcode[i] = (uint8_t)(code & 0xFFu);
    g_vhi[i] = (uint8_t)(0x08u | ((code >> 2) & 0xC0u));
}

/** @brief Navrhne pravidlo z g_vcode / g_vhi pro úsek from až to - 1 a ověří výsledek. */
static void check_suggest(unsigned from, unsigned to, unsigned gw, unsigned gh, unsigned sx, unsigned sy, unsigned nx, unsigned ny,
                          const char *name)
{
    st_PCG_VIEW_SUGGEST s;
    memset(&s, 0x55, sizeof(s));
    char msg[96];
    snprintf(msg, sizeof(msg), "-- %s", name);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, from, to, &s), msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(gw, s.gw, msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(gh, s.gh, msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(sx, s.step_x, msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(sy, s.step_y, msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(nx, s.samples_x, msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(ny, s.samples_y, msg);
}

/** @brief Objekt 2 x 2: levý horní roh (x, y), kódy a | b / c | d. */
static void scr_obj2x2(unsigned x, unsigned y, unsigned a, unsigned b, unsigned c, unsigned d)
{
    scr_set(x, y, a);
    scr_set(x + 1u, y, b);
    scr_set(x, y + 1u, c);
    scr_set(x + 1u, y + 1u, d);
}

/**
 * @brief Tři objekty 2 x 2 po řádcích (n, n+1 / n+2, n+3) na pozadí z opakovaného kódu 001h -> 2 x 2, krok 1, 2.
 *
 * Kód 001h je na obrazovce mnohokrát, a proto se nepočítá (počítají se jen kódy na obrazovce právě
 * jednou). Vodorovně
 * zbude uvnitř objektů 6 dvojic d = 1, svisle 6 dvojic d = 2. Běhy 2 a 2.
 */
static void test_suggest_2x2_rows_on_background(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 40; x++) scr_set(x, y, 0x001);
    scr_obj2x2(2, 2, 0x10, 0x11, 0x12, 0x13);
    scr_obj2x2(10, 5, 0x20, 0x21, 0x22, 0x23);
    scr_obj2x2(20, 10, 0x30, 0x31, 0x32, 0x33);
    check_suggest(0x000, 0x400, 2, 2, 1, 2, 6, 6, "2x2 rows");
}

/** @brief Objekty 2 x 2 s kódy n, n+16 / n+1, n+17 (bez pozadí) -> 2 x 2, krok 16, 1. */
static void test_suggest_2x2_step16(void)
{
    scr_obj2x2(1, 1, 0x40, 0x50, 0x41, 0x51);
    scr_obj2x2(6, 1, 0x42, 0x52, 0x43, 0x53);
    scr_obj2x2(30, 20, 0x60, 0x70, 0x61, 0x71);
    check_suggest(0x000, 0x400, 2, 2, 16, 1, 6, 6, "2x2 step 16,1");
}

/**
 * @brief Bitmapa po sloupcích: buňky x 0 až 30, y 0 až 24 s kódem 085h + 27x + y -> 31 x 25, krok 27, 1.
 *
 * Vodorovně 30 dvojic v každém z 25 řádků (750), běh 31 v každém řádku; svisle 24 dvojic v každém
 * z 31 sloupců (744), běh 25. Úsek jen z části (kódy do 085h + 27 * 10 + 5): sloupce 0 až 9 celé,
 * sloupec 10 řádky 0 až 4 -> vodorovně 9 * 25 + 5 = 230 dvojic, běhy 5 x 11 a 20 x 10 (gw 10);
 * svisle 10 * 24 + 4 = 244, běhy 10 x 25 a 1 x 5 (gh 25).
 */
static void test_suggest_bitmap_columns(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) scr_set(x, y, 0x085u + 27u * x + y);
    check_suggest(0x000, 0x400, 31, 25, 27, 1, 750, 744, "bitmap by columns");
    check_suggest(0x085, 0x085 + 27 * 10 + 5, 10, 25, 27, 1, 230, 244, "bitmap partly in the section");
}

/** @brief Bitmapa po řádcích přes celou obrazovku s kódem y * 40 + x (bity 9 a 8 v PCGHI) -> 40 x 25, krok 1, 40. */
static void test_suggest_bitmap_rows(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 40; x++) scr_set(x, y, y * 40u + x);
    TEST_ASSERT_EQUAL_HEX8(0xC8, g_vhi[999]); /* kód 999 = 3E7h: bity 9 a 8 = 11 */
    check_suggest(0x000, 0x400, 40, 25, 1, 40, 39 * 25, 40 * 24, "bitmap by rows");
}

/** @brief Bez dat k návrhu: jen opakovaná dlaždice, prázdná obrazovka, úsek mimo objekty, méně než 4 dvojice, PCG vypnuté. */
static void test_suggest_nothing_to_learn(void)
{
    st_PCG_VIEW_SUGGEST s;
    /* prázdná obrazovka */
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s), "-- empty screen");
    /* jen opakovaná dlaždice: kód není na obrazovce právě jednou, nepočítá se */
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 40; x++) scr_set(x, y, 0x001);
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s), "-- repeated tile only");
    /* objekty mimo úsek */
    scr_obj2x2(2, 2, 0x10, 0x11, 0x12, 0x13);
    scr_obj2x2(10, 5, 0x20, 0x21, 0x22, 0x23);
    TEST_ASSERT_TRUE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s));
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x100, 0x200, &s), "-- section without objects");
    /* prázdný úsek */
    TEST_ASSERT_FALSE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x200, 0x200, &s));

    /* mez 4 dvojic: tři samostatné vodorovné dvojice (řádky 0, 4, 8) nestačí, čtvrtá (řádek 12) ano */
    memset(g_vcode, 0, sizeof(g_vcode));
    memset(g_vhi, 0, sizeof(g_vhi));
    for (unsigned r = 0; r < 3; r++) {
        scr_set(0, 4u * r, 0x10u + 0x10u * r);
        scr_set(1, 4u * r, 0x11u + 0x10u * r);
    }
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s), "-- 3 pairs");
    scr_set(0, 12, 0x40);
    scr_set(1, 12, 0x41);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s), "-- 4 pairs");
    TEST_ASSERT_EQUAL_UINT(4, s.samples_x);
    TEST_ASSERT_EQUAL_UINT(0, s.samples_y);

    /* buňky 1000 až 1023 se nezobrazují: stejný kód v buňce 1005 jako v objektu (0, 0) nesmí
     * objekt vyřadit filtrem jedinečnosti (jinak by zbyly 3 dvojice) */
    g_vcode[1005] = 0x10;
    g_vhi[1005] = 0x08;
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s), "-- cell 1005 does not count");
    TEST_ASSERT_EQUAL_UINT(4, s.samples_x);

    /* bez povoleného PCG (bit 3 PCGHI) se buňky nepočítají */
    for (unsigned i = 0; i < 1024; i++) g_vhi[i] &= (uint8_t)~0x08u;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s), "-- PCG off in all cells");
}

/**
 * @brief Shoda četností: menší krok a menší délka běhu vyhrají; směr bez dvojice dá krok 1 a rozměr 1.
 *
 * Vodorovně d = 5 dvakrát a d = 3 dvakrát -> krok 3; běhy d = 3 jen délky 2 -> gw 2. Svisle žádná
 * dvojice -> krok 1, gh 1.
 * Druhá obrazovka: d = 1 šestkrát, běhy délky 3 dvakrát a délky 2 dvakrát -> gw 2.
 */
static void test_suggest_ties(void)
{
    scr_set(0, 0, 0x10);
    scr_set(1, 0, 0x15);
    scr_set(0, 2, 0x20);
    scr_set(1, 2, 0x23);
    scr_set(0, 4, 0x30);
    scr_set(1, 4, 0x35);
    scr_set(0, 6, 0x40);
    scr_set(1, 6, 0x43);
    check_suggest(0x000, 0x400, 2, 1, 3, 1, 2, 0, "tie of steps");

    memset(g_vcode, 0, sizeof(g_vcode));
    memset(g_vhi, 0, sizeof(g_vhi));
    for (unsigned i = 0; i < 3; i++) scr_set(i, 8, 0x50 + i);
    for (unsigned i = 0; i < 2; i++) scr_set(i, 10, 0x60 + i);
    for (unsigned i = 0; i < 3; i++) scr_set(i, 12, 0x70 + i);
    for (unsigned i = 0; i < 2; i++) scr_set(i, 14, 0x80 + i);
    check_suggest(0x000, 0x400, 2, 1, 1, 1, 6, 0, "tie of run lengths");
}

/**
 * @brief Pozadí ze dvou střídajících se dlaždic (100h, 122h) s objekty 2 x 2 rows -> 2 x 2, krok 1, 2.
 *
 * Dlaždice pozadí se na obrazovce opakují, a proto se nepočítají; bez toho by vodorovně vyhrál rozdíl
 * 122h - 100h = 34 (20 dvojic v každém řádku). Zbudou jen kódy objektů: 6 dvojic d = 1 a 6 dvojic d = 2.
 */
static void test_suggest_alternating_background(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 40; x++) scr_set(x, y, (x % 2u) ? 0x122u : 0x100u);
    scr_obj2x2(2, 2, 0x10, 0x11, 0x12, 0x13);
    scr_obj2x2(10, 5, 0x20, 0x21, 0x22, 0x23);
    scr_obj2x2(20, 10, 0x30, 0x31, 0x32, 0x33);
    check_suggest(0x000, 0x400, 2, 2, 1, 2, 6, 6, "objects on an alternating background");
}

/**
 * @brief Bitmapa po sloupcích 31 x 25 (085h + 27x + y), řádek 12 ve sloupcích 4 až 20 přepíše nápis
 *        s jinými kódy (3E0h až 3F0h) -> 31 x 25, krok 27, 1.
 *
 * Svislý běh ve sloupcích 4 až 20 přeskočí buňku nápisu (buňka o dvě dál má kód k + 2) a délka zůstane 25;
 * bez přeskoku by běhy byly 12 a 12. Dvojice s krokem: vodorovně 24 * 30 + 3 + 9 = 732 (řádek 12 jen sloupce
 * 0 až 3 a 21 až 30), svisle 14 * 24 + 17 * 22 = 710.
 */
static void test_suggest_bitmap_with_text_row(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) scr_set(x, y, 0x085u + 27u * x + y);
    for (unsigned x = 4; x <= 20; x++) scr_set(x, 12, 0x3E0u + (x - 4u));
    check_suggest(0x000, 0x400, 31, 25, 27, 1, 732, 710, "bitmap with a text row");
}

/**
 * @brief Nápis přes celou šířku bitmapy (řádek 12, sloupce 0 až 30, kódy 3E0h až 3FEh) -> 31 x 25, krok 27, 1.
 *
 * Ověřuje podmínku začátku běhu: buňka v řádku 13 má o dvě výš buňku s kódem k - 2, není tedy
 * začátkem běhu. Bez této podmínky by každý sloupec dal běh 25 i běh 12 (řádky 13 až 24), oba
 * 31krát, a při shodě by vyhrála menší délka 12. Dvojice: vodorovně 24 * 30 = 720 (nápis má d = 1,
 * ne krok 27), svisle 31 * 22 = 682.
 */
static void test_suggest_run_start_after_skip(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) scr_set(x, y, 0x085u + 27u * x + y);
    for (unsigned x = 0; x <= 30; x++) scr_set(x, 12, 0x3E0u + x);
    check_suggest(0x000, 0x400, 31, 25, 27, 1, 720, 682, "text row over the whole bitmap");
}

/**
 * @brief Rozsah struktury: code_min a code_max jsou nejmenší a největší kód buněk v bězích délky aspoň gw (gh).
 *
 * Bitmapa po sloupcích 31 x 25 od 085h; ve sloupcích 33 a 34 opakovaná dvojice kódů 041h, 05Ch
 * (rozdíl 27 = vítězný krok, ale kódy jsou na obrazovce víckrát, nepočítají se) -> 085h až
 * 085h + 27 * 30 + 24 = 3C7h. Bez filtru jedinečnosti by code_min byl 041h.
 * Objekty 2 x 2 rows 10h až 33h -> 10h až 33h.
 */
static void test_suggest_code_range(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) scr_set(x, y, 0x085u + 27u * x + y);
    for (unsigned y = 0; y < 25; y += 2) {
        scr_set(33, y, 0x041); /* písmo: stejné kódy na více místech, rozdíl 27 */
        scr_set(34, y, 0x041u + 27u);
    }
    st_PCG_VIEW_SUGGEST s;
    TEST_ASSERT_TRUE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s));
    TEST_ASSERT_EQUAL_UINT(31, s.gw);
    TEST_ASSERT_EQUAL_UINT(27, s.step_x);
    TEST_ASSERT_EQUAL_HEX16(0x085, s.code_min);
    TEST_ASSERT_EQUAL_HEX16(0x3C7, s.code_max);

    memset(g_vcode, 0, sizeof(g_vcode));
    memset(g_vhi, 0, sizeof(g_vhi));
    scr_obj2x2(2, 2, 0x10, 0x11, 0x12, 0x13);
    scr_obj2x2(10, 5, 0x20, 0x21, 0x22, 0x23);
    scr_obj2x2(20, 10, 0x30, 0x31, 0x32, 0x33);
    TEST_ASSERT_TRUE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s));
    TEST_ASSERT_EQUAL_HEX16(0x010, s.code_min);
    TEST_ASSERT_EQUAL_HEX16(0x033, s.code_max);
}

/**
 * @brief Krajní buňka struktury, jejíž oba sousedé jsou přepsaní nápisem, do rozsahu patří (svislý běh ji
 *        dosáhne přeskokem); osamělá jedinečná dvojice s vítězným krokem daleko od bitmapy rozsah nerozšíří.
 *
 * Buňka (30, 24) má největší kód bitmapy 3C7h; (29, 24) a (30, 23) přepíše nápis 3F0h a 3F1h. Sloupec 30
 * dojde přeskokem z (30, 22) na (30, 24) (3C5h + 2 = 3C7h), běh má délku 25 = gh. Dvojice 3E0h, 3FBh
 * v buňkách (35, 3) a (36, 3) má rozdíl 27 = krok, ale běh délky 2 < gw = 31.
 */
static void test_suggest_code_range_edges(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) scr_set(x, y, 0x085u + 27u * x + y);
    scr_set(29, 24, 0x3F0);
    scr_set(30, 23, 0x3F1);
    scr_set(35, 3, 0x3E0);
    scr_set(36, 3, 0x3E0u + 27u);
    st_PCG_VIEW_SUGGEST s;
    TEST_ASSERT_TRUE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0x000, 0x400, &s));
    TEST_ASSERT_EQUAL_UINT(31, s.gw);
    TEST_ASSERT_EQUAL_UINT(25, s.gh);
    TEST_ASSERT_EQUAL_HEX16(0x085, s.code_min);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x3C7, s.code_max, "-- edge cell reached over the skipped cell, lone pair not included");
}

/* ===== 5. scan ===== */

static void test_scan(void)
{
    static uint8_t flags[MZ1500_PCG_CHARS];
    static uint16_t use[MZ1500_PCG_CHARS];

    g_plane[1][5 * 8 + 3] = 0x18;            /* znak 5 definovaný */
    g_vhi[0] = 0x08; g_vcode[0] = 5;         /* buňka 0 -> znak 5 */
    g_vhi[1] = 0x00; g_vcode[1] = 5;         /* PCG nepovoleno: nepočítá se */
    g_vhi[1001] = 0x08; g_vcode[1001] = 5;   /* mimo 1000 buněk: nepočítá se */
    g_vhi[2] = 0xC8; g_vcode[2] = 0xFF;      /* kód 3FFh */
    g_vhi[3] = 0x48; g_vcode[3] = 0x10;      /* kód 110h */

    mz1500_pcg_view_scan((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, NULL, g_vcode, g_vhi, flags, use);
    TEST_ASSERT_EQUAL_HEX8(PCG_VIEW_F_DEFINED | PCG_VIEW_F_USED, flags[5]);
    TEST_ASSERT_EQUAL_UINT16(1, use[5]);
    TEST_ASSERT_EQUAL_HEX8(PCG_VIEW_F_USED, flags[0x3FF]);
    TEST_ASSERT_EQUAL_UINT16(1, use[0x3FF]);
    TEST_ASSERT_EQUAL_UINT16(1, use[0x110]);
    TEST_ASSERT_EQUAL_HEX8(0, flags[0x105]);
    TEST_ASSERT_EQUAL_UINT16(0, use[0x105]);
    TEST_ASSERT_EQUAL_HEX8(0, flags[0]);

    /* předchozí kopie se liší v jednom bajtu znaku 7 */
    memcpy(g_prev, g_plane, sizeof(g_prev));
    g_prev[2][7 * 8 + 6] = 0x01;
    mz1500_pcg_view_scan((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, (const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_prev,
                         g_vcode, g_vhi, flags, use);
    unsigned changed = 0;
    for (unsigned i = 0; i < MZ1500_PCG_CHARS; i++) {
        if (flags[i] & PCG_VIEW_F_CHANGED) changed++;
    }
    TEST_ASSERT_EQUAL_UINT(1, changed);
    TEST_ASSERT_TRUE(flags[7] & PCG_VIEW_F_CHANGED);
    TEST_ASSERT_FALSE(flags[7] & PCG_VIEW_F_DEFINED);
}


/* ===== 5a. pravidlo po bodech, shodné s e2e testem ===== */

/**
 * @brief Index bodu podle pravidla e2e testu `tests/mcp/test_mz1500_pcg_colors.py` (`_pcg_index`).
 *
 * Znak s vzorem `pat` a indexem `idx` má v bodě (px, py) index `idx`, když
 * `pat[py] >> (7 - px) & 1`, jinak 0. Kdo změní pravidlo v jednom testu, musí ho změnit i ve druhém.
 */
static uint8_t e2e_pcg_index(uint8_t idx, const uint8_t pat[8], unsigned px, unsigned py)
{
    return ((pat[py] >> (7 - px)) & 1u) ? idx : 0;
}

/** @brief Zapíše znak s indexem `idx` a vzorem `pat` do rovin (rovina j dostane vzor, má-li index bit j), jako `_load_screen` e2e testu. */
static void put_e2e_char(unsigned code, uint8_t idx, const uint8_t pat[8])
{
    for (unsigned py = 0; py < 8; py++)
        for (unsigned j = 0; j < 3; j++)
            if ((idx >> j) & 1u) g_plane[j][code * 8 + py] = pat[py];
}

/** @brief Znaky 0x18 (horní polovina index 2) a 0x19 (levá polovina 0xF0 index 7) z e2e testu: všech 64 bodů. */
static void test_pixel_rule_matches_e2e(void)
{
    static const uint8_t pat18[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00};
    static const uint8_t pat19[8] = {0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0};
    put_e2e_char(0x18, 2, pat18);
    put_e2e_char(0x19, 7, pat19);
    for (unsigned py = 0; py < 8; py++) {
        for (unsigned px = 0; px < 8; px++) {
            TEST_ASSERT_EQUAL_UINT8(e2e_pcg_index(2, pat18, px, py),
                                    mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 0x18, px, py));
            TEST_ASSERT_EQUAL_UINT8(e2e_pcg_index(7, pat19, px, py),
                                    mz1500_pcg_view_pixel_index((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, 0x19, px, py));
        }
    }
}

/* ===== 6. export PNG (skládání obrázku) ===== */

/** @brief Buffer exportu: největší v testech 512 x 512 bodů. */
static uint8_t g_exp[512 * 512 * 4];

static void test_export_whole_scale2(void)
{
    uint8_t colors[8][4];
    static const uint8_t pal_id[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    st_PCG_VIEW_ARRANGE *const l = &g_arr;
    unsigned w = 0, h = 0;

    build_simple(&g_arr, 32, PCG_VIEW_GROUP_NONE);
    g_plane[0][0 * 8 + 0] = 0x80;   /* znak 0, bod (0, 0): index 1 */
    g_plane[2][33 * 8 + 1] = 0x40;  /* znak 33, bod (1, 1): index 4 */
    mz1500_pcg_view_colors(pal_id, g_dist_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_IDENTITY, colors);
    mz1500_pcg_view_export_size(32, 32, 2, false, &w, &h);
    TEST_ASSERT_EQUAL_UINT(512, w);
    TEST_ASSERT_EQUAL_UINT(512, h);
    TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, l, 0, 0, 32, 32,
                                                    PCG_VIEW_COLOR, colors, 2, false, false, g_exp));
    assert_rgba(&g_exp[(0 * 512 + 0) * 4], 0x19, 0x29, 0x39, 0xFF);
    assert_rgba(&g_exp[(1 * 512 + 1) * 4], 0x19, 0x29, 0x39, 0xFF);   /* týž bod znaku, scale 2 */
    assert_rgba(&g_exp[(0 * 512 + 2) * 4], 0x00, 0x00, 0x00, 0xFF);   /* index 0 bez průhlednosti = černá */
    /* znak 33 = pozice (1, 1): bod (1, 1) na x = 16 + 2, y = 16 + 2 */
    assert_rgba(&g_exp[(18 * 512 + 18) * 4], 0x1C, 0x2C, 0x3C, 0xFF);

    TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, l, 0, 0, 32, 32,
                                                    PCG_VIEW_COLOR, colors, 2, false, true, g_exp));
    TEST_ASSERT_EQUAL_HEX8(0x00, g_exp[(0 * 512 + 2) * 4 + 3]);      /* s průhledností alfa 0 */
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_exp[(0 * 512 + 0) * 4 + 3]);
}

static void test_export_grid_and_selection(void)
{
    uint8_t colors[8][4];
    static const uint8_t pal_id[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    st_PCG_VIEW_ARRANGE *const l = &g_arr;
    st_PCG_VIEW_ARRANGE *const l40 = &g_arr2;
    unsigned w = 0, h = 0;

    build_simple(&g_arr, 32, PCG_VIEW_GROUP_NONE);
    build_simple(&g_arr2, 40, PCG_VIEW_GROUP_NONE);
    mz1500_pcg_view_colors(pal_id, g_dist_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_IDENTITY, colors);
    mz1500_pcg_view_export_size(32, 32, 1, true, &w, &h);
    TEST_ASSERT_EQUAL_UINT(32 * 8 + 31, w);
    TEST_ASSERT_EQUAL_UINT(32 * 8 + 31, h);
    TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, l, 0, 0, 32, 32,
                                                    PCG_VIEW_COLOR, colors, 1, true, false, g_exp));
    assert_rgba(&g_exp[(0 * w + 8) * 4], 0x36, 0x3A, 0x3F, 0xFF);    /* svislá čára za prvním znakem */
    assert_rgba(&g_exp[(8 * w + 0) * 4], 0x36, 0x3A, 0x3F, 0xFF);    /* vodorovná čára */
    assert_rgba(&g_exp[(9 * w + 9) * 4], 0x00, 0x00, 0x00, 0xFF);    /* první bod znaku 33 */

    /* výběr 2 x 2, scale 1 */
    mz1500_pcg_view_export_size(2, 2, 1, false, &w, &h);
    TEST_ASSERT_EQUAL_UINT(16, w);
    TEST_ASSERT_EQUAL_UINT(16, h);
    g_plane[1][35 * 8 + 0] = 0x80;  /* znak 35 = pozice (3, 1) */
    TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, l, 2, 1, 2, 2,
                                                    PCG_VIEW_COLOR, colors, 1, false, false, g_exp));
    assert_rgba(&g_exp[(0 * 16 + 8) * 4], 0x1A, 0x2A, 0x3A, 0xFF);

    /* prázdné místo (šířka 40, poslední řádek) bez průhlednosti černé, s ní alfa 0 */
    TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, l40, 39, 25, 1, 1,
                                                    PCG_VIEW_COLOR, colors, 1, false, false, g_exp));
    assert_rgba(&g_exp[0], 0x00, 0x00, 0x00, 0xFF);
    TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, l40, 39, 25, 1, 1,
                                                    PCG_VIEW_COLOR, colors, 1, false, true, g_exp));
    TEST_ASSERT_EQUAL_HEX8(0x00, g_exp[3]);

    /* neplatné: obdélník mimo arch, scale mimo rozsah */
    TEST_ASSERT_FALSE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, l, 31, 0, 2, 1,
                                                     PCG_VIEW_COLOR, colors, 1, false, false, g_exp));
    TEST_ASSERT_FALSE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, l, 0, 0, 1, 1,
                                                     PCG_VIEW_COLOR, colors, 9, false, false, g_exp));
}

/**
 * @brief render_sheet a export_compose nad sestaveným rozvržením 2 x 2 s krokem 16, 1 na šířce 32:
 *        bod (0, 0) znaku 10h leží na pozici (1, 0) podle test_block_step16_positions(), tedy na x = 8, y = 0.
 */
static void test_render_export_step16(void)
{
    uint8_t colors[8][4];
    static const uint8_t pal_id[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    st_PCG_VIEW_LAYOUT l;
    custom1(&l, 32, 2, 2, 16, 1);
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));

    g_plane[0][0x10 * 8 + 0] = 0x80; /* znak 10h, bod (0, 0): index 1 */
    g_plane[2][0x01 * 8 + 0] = 0x80; /* znak 01h, bod (0, 0): index 4 (pozice (0, 1)) */
    g_plane[1][0x00 * 8 + 0] = 0x80; /* znak 00h, bod (0, 0): index 2 (pozice (0, 0)) */
    mz1500_pcg_view_colors(pal_id, g_dist_table, PCG_VIEW_COLOR, PCG_VIEW_PAL_IDENTITY, colors);

    const size_t stride = 32 * 8 * 4;
    mz1500_pcg_view_render_sheet((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, &g_arr, PCG_VIEW_COLOR, colors, g_sheet, stride);
    assert_rgba(&g_sheet[0 * stride + 8 * 4], 0x19, 0x29, 0x39, 0xFF);   /* 10h na (1, 0) */
    assert_rgba(&g_sheet[8 * stride + 0 * 4], 0x1C, 0x2C, 0x3C, 0xFF);   /* 01h na (0, 1) */
    assert_rgba(&g_sheet[0 * stride + 0 * 4], 0x1A, 0x2A, 0x3A, 0xFF);   /* 00h na (0, 0), index 2 */
    TEST_ASSERT_EQUAL_INT(0x00, mz1500_pcg_view_layout_code_at(&g_arr, 0, 0));

    /* prázdné místo: šířka 33 má vpravo sloupec 32 bez znaku (16 bloků 2 x 2 na řadu) */
    st_PCG_VIEW_LAYOUT l33;
    custom1(&l33, 33, 2, 2, 16, 1);
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l33, &g_arr2));
    TEST_ASSERT_EQUAL_INT(-1, mz1500_pcg_view_layout_code_at(&g_arr2, 32, 0));
    const size_t stride33 = 33 * 8 * 4;
    memset(g_sheet, 0xAA, sizeof(g_sheet));
    mz1500_pcg_view_render_sheet((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, &g_arr2, PCG_VIEW_COLOR, colors, g_sheet, stride33);
    assert_rgba(&g_sheet[0 * stride33 + 32 * 8 * 4], 0, 0, 0, 0);         /* prázdné místo zapsané alfou 0 */
    assert_rgba(&g_sheet[0 * stride33 + 0 * 4], 0x1A, 0x2A, 0x3A, 0xFF);  /* 00h na (0, 0) */

    unsigned w = 0, h = 0;
    mz1500_pcg_view_export_size(32, 32, 1, false, &w, &h);
    TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, &g_arr, 0, 0, 32, 32,
                                                    PCG_VIEW_COLOR, colors, 1, false, true, g_exp));
    assert_rgba(&g_exp[(0 * w + 8) * 4], 0x19, 0x29, 0x39, 0xFF);
    assert_rgba(&g_exp[(8 * w + 0) * 4], 0x1C, 0x2C, 0x3C, 0xFF);
    /* výběr 1 x 1 na pozici (1, 0) */
    TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane, &g_arr, 1, 0, 1, 1,
                                                    PCG_VIEW_COLOR, colors, 1, false, true, g_exp));
    assert_rgba(&g_exp[0], 0x19, 0x29, 0x39, 0xFF);
}

/* ===== Rozdělení úseku a použití návrhu pravidla ===== */

/** @brief Načte úseky z textu (šířka 32) a ověří úspěch. */
static void lay_from(st_PCG_VIEW_LAYOUT *l, const char *text)
{
    memset(l, 0, sizeof(*l));
    l->width = 32;
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_layout_from_text(l, text), text);
}

/** @brief Ověří, že úseky rozvržení dají přesně daný text. */
static void assert_lay_text(const char *want, const st_PCG_VIEW_LAYOUT *l)
{
    char t[PCG_VIEW_LAYOUT_TEXT_MAX];
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_to_text(l, t, sizeof(t)));
    TEST_ASSERT_EQUAL_STRING(want, t);
}

/** @brief Hranice úseku: nový úsek s pravidlem původního, existující hranice a meze beze změny, plné rozvržení. */
static void test_layout_split_at(void)
{
    st_PCG_VIEW_LAYOUT l;
    lay_from(&l, "000:1x1");
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_split_at(&l, 0x040));
    assert_lay_text("000:1x1;040:1x1", &l);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_layout_split_at(&l, 0x040), "-- an existing boundary");
    assert_lay_text("000:1x1;040:1x1", &l);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_split_at(&l, 0x000));
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_split_at(&l, 0x400));
    assert_lay_text("000:1x1;040:1x1", &l);

    /* nový úsek dostane pravidlo úseku, do kterého kód padne (i vlastní) */
    lay_from(&l, "000:1x1;100:c2,2,16,1;200:2x2r");
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_split_at(&l, 0x180));
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_split_at(&l, 0x3FF));
    assert_lay_text("000:1x1;100:c2,2,16,1;180:c2,2,16,1;200:2x2r;3FF:2x2r", &l);

    /* 16 úseků: nová hranice neprojde, existující ano */
    lay_from(&l, "000:1x1;040:1x1;080:1x1;0C0:1x1;100:1x1;140:1x1;180:1x1;1C0:1x1;"
                 "200:1x1;240:1x1;280:1x1;2C0:1x1;300:1x1;340:1x1;380:1x1;3C0:1x1");
    const st_PCG_VIEW_LAYOUT full = l;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_split_at(&l, 0x041), "-- 16 sections and a new boundary");
    TEST_ASSERT_EQUAL_MEMORY(&full, &l, sizeof(l));
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_split_at(&l, 0x040));
    TEST_ASSERT_EQUAL_MEMORY(&full, &l, sizeof(l));

    lay_from(&l, "000:1x1");
    const st_PCG_VIEW_LAYOUT one = l;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_view_layout_split_at(&l, 0x401), "-- code above 400h");
    TEST_ASSERT_EQUAL_MEMORY(&one, &l, sizeof(l));
}

/** @brief Bitmapa 31 x 25 po sloupcích (kód 085h + 27 * x + y), vzor testů okna. */
static void scr_bitmap_columns(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) scr_set(x, y, 0x085u + 27u * x + y);
}

/**
 * @brief Navrhne pravidlo pro úsek i z g_vcode / g_vhi, použije ho a ověří výsledek.
 * @param l       Rozvržení (mění se).
 * @param i       Index úseku.
 * @param want    Očekávaný text úseků.
 * @param want_i  Očekávaný index úseku s pravidlem návrhu.
 * @param want_nr Očekávané no_room.
 */
static void check_apply(st_PCG_VIEW_LAYOUT *l, unsigned i, const char *want, unsigned want_i, bool want_nr)
{
    const unsigned from = l->sec[i].from;
    const unsigned to = (i + 1u < l->nsections) ? l->sec[i + 1u].from : 0x400u;
    st_PCG_VIEW_SUGGEST sg;
    TEST_ASSERT_TRUE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, from, to, &sg));
    bool no_room = !want_nr;
    TEST_ASSERT_EQUAL_UINT_MESSAGE(want_i, mz1500_pcg_view_layout_apply_suggest(l, i, &sg, &no_room), want);
    TEST_ASSERT_EQUAL_MESSAGE(want_nr, no_room, want);
    assert_lay_text(want, l);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(32, l->width, "-- the sheet width is not changed");
}

/**
 * @brief Použití návrhu na stejných vstupech jako testy okna (test_pcg_window.cpp, test_suggest_*); výsledné
 *        úseky jsou opsané z chování okna před přesunem pravidla do modulu.
 */
static void test_layout_apply_suggest(void)
{
    st_PCG_VIEW_LAYOUT l;

    /* test_suggest_2x2_rows: tři objekty 2 x 2 po řádcích, úsek se rozdělí před i za strukturou */
    scr_obj2x2(2, 2, 0x10, 0x11, 0x12, 0x13);
    scr_obj2x2(10, 5, 0x20, 0x21, 0x22, 0x23);
    scr_obj2x2(20, 10, 0x30, 0x31, 0x32, 0x33);
    lay_from(&l, "000:1x1");
    check_apply(&l, 0, "000:1x1;010:2x2r;034:1x1", 1, false);

    /* test_suggest_exact_section_not_split */
    setUp();
    scr_bitmap_columns();
    lay_from(&l, "000:1x1;085:1x1;3C8:1x1");
    check_apply(&l, 1, "000:1x1;085:c31,25,27,1;3C8:1x1", 1, false);

    /* test_suggest_full_sections_not_split: 16 úseků, pravidlo pro celý úsek 080h */
    lay_from(&l, "000:1x1;040:1x1;080:1x1;0C0:1x1;100:1x1;140:1x1;180:1x1;1C0:1x1;"
                 "200:1x1;240:1x1;280:1x1;2C0:1x1;300:1x1;340:1x1;380:1x1;3C0:1x1");
    check_apply(&l, 2,
                "000:1x1;040:1x1;080:c2,25,27,1;0C0:1x1;100:1x1;140:1x1;180:1x1;1C0:1x1;"
                "200:1x1;240:1x1;280:1x1;2C0:1x1;300:1x1;340:1x1;380:1x1;3C0:1x1",
                2, true);

    /* test_suggest_split_before_or_after_only */
    lay_from(&l, "000:1x1;3C8:2x2c");
    check_apply(&l, 0, "000:1x1;085:c31,25,27,1;3C8:2x2c", 1, false);
    lay_from(&l, "000:1x1;085:2x2r");
    check_apply(&l, 1, "000:1x1;085:c31,25,27,1;3C8:2x2r", 1, false);

    /* test_suggest_fifteen_sections_needing_two: 15 + 2 > 16, bez rozdělení */
    lay_from(&l, "000:1x1;3D0:1x1;3D1:1x1;3D2:1x1;3D3:1x1;3D4:1x1;3D5:1x1;3D6:1x1;"
                 "3D7:1x1;3D8:1x1;3D9:1x1;3DA:1x1;3DB:1x1;3DC:1x1;3DD:1x1");
    check_apply(&l, 0,
                "000:c31,25,27,1;3D0:1x1;3D1:1x1;3D2:1x1;3D3:1x1;3D4:1x1;3D5:1x1;3D6:1x1;"
                "3D7:1x1;3D8:1x1;3D9:1x1;3DA:1x1;3DB:1x1;3DC:1x1;3DD:1x1",
                0, true);

    /* test_suggest_bitmap_rows_width_40: před strukturou se nic nevkládá; šířku archu modul nemění */
    setUp();
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 40; x++) scr_set(x, y, y * 40u + x);
    lay_from(&l, "000:1x1");
    check_apply(&l, 0, "000:c40,25,1,40;3E8:1x1", 0, false);

    /* no_room smí být NULL */
    setUp();
    scr_bitmap_columns();
    lay_from(&l, "000:1x1");
    st_PCG_VIEW_SUGGEST sg;
    TEST_ASSERT_TRUE(mz1500_pcg_view_suggest_rule(g_vcode, g_vhi, 0, 0x400, &sg));
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_view_layout_apply_suggest(&l, 0, &sg, NULL));
    assert_lay_text("000:1x1;085:c31,25,27,1;3C8:1x1", &l);
}

/** @brief Návrh 2 x 2 po řádcích (kroky 1 a 2) se strukturou code_min až code_max. */
static st_PCG_VIEW_SUGGEST sg_2x2r(unsigned code_min, unsigned code_max)
{
    st_PCG_VIEW_SUGGEST sg;
    memset(&sg, 0, sizeof(sg));
    sg.gw = 2, sg.gh = 2, sg.step_x = 1, sg.step_y = 2;
    sg.samples_x = 4, sg.samples_y = 4;
    sg.code_min = code_min, sg.code_max = code_max;
    return sg;
}

/**
 * @brief Návrh spočítaný nad jiným rozsahem kódů, než je úsek: struktura se omezí na úsek,
 *        vložené úseky leží uvnitř a pořadí úseků zůstane vzestupné.
 */
static void test_layout_apply_suggest_outside_section(void)
{
    st_PCG_VIEW_LAYOUT l;
    bool no_room = true;

    /* struktura 040h..04Fh celá za úsekem 000h..03Fh: nic se nevloží, pravidlo pro celý úsek */
    st_PCG_VIEW_SUGGEST sg = sg_2x2r(0x040, 0x04F);
    lay_from(&l, "000:1x1;040:2x2r;050:1x1");
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_view_layout_apply_suggest(&l, 0, &sg, &no_room));
    TEST_ASSERT_FALSE(no_room);
    assert_lay_text("000:2x2r;040:2x2r;050:1x1", &l);
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_view_layout_valid(&l), "-- sections stay ascending");

    /* struktura 048h..057h přesahuje konec úseku 000h..04Fh: úsek od 048h, za ním nic navíc */
    sg = sg_2x2r(0x048, 0x057);
    lay_from(&l, "000:1x1;050:1x1");
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_view_layout_apply_suggest(&l, 0, &sg, &no_room));
    TEST_ASSERT_FALSE(no_room);
    assert_lay_text("000:1x1;048:2x2r;050:1x1", &l);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_valid(&l));

    /* struktura 030h..047h začíná před úsekem 040h..3FFh: úsek za strukturou od 048h */
    sg = sg_2x2r(0x030, 0x047);
    lay_from(&l, "000:1x1;040:1x1");
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_view_layout_apply_suggest(&l, 1, &sg, &no_room));
    assert_lay_text("000:1x1;040:2x2r;048:1x1", &l);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_valid(&l));
}

/** @brief Šířka archu pro blok: beze změny, když se vejde, jinak nejmenší z 16, 32, 40, jinak šířka bloku. */
static void test_width_for_block(void)
{
    TEST_ASSERT_EQUAL_UINT(32, mz1500_pcg_view_width_for_block(32, 2));
    TEST_ASSERT_EQUAL_UINT(32, mz1500_pcg_view_width_for_block(32, 32));
    TEST_ASSERT_EQUAL_UINT(40, mz1500_pcg_view_width_for_block(32, 33));
    TEST_ASSERT_EQUAL_UINT(32, mz1500_pcg_view_width_for_block(16, 20));
    TEST_ASSERT_EQUAL_UINT(16, mz1500_pcg_view_width_for_block(4, 5));
    TEST_ASSERT_EQUAL_UINT(41, mz1500_pcg_view_width_for_block(40, 41));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_pixel_rule_matches_e2e);
    RUN_TEST(test_export_whole_scale2);
    RUN_TEST(test_export_grid_and_selection);
    RUN_TEST(test_pixel_index_left_is_bit7);
    RUN_TEST(test_pixel_index_plane_weights);
    RUN_TEST(test_pixel_index_last_offset);
    RUN_TEST(test_color_to_igrb);
    RUN_TEST(test_colors_identity_and_machine);
    RUN_TEST(test_colors_palette_zero_is_black_not_transparent);
    RUN_TEST(test_colors_plane_view_ignores_palette);
    RUN_TEST(test_colors_standard_scheme_literals);
    RUN_TEST(test_render_sheet_char33_at_8_8);
    RUN_TEST(test_render_char_plane_view);
    RUN_TEST(test_layout_all);
    RUN_TEST(test_layout_2x2_positions);
    RUN_TEST(test_section_rule);
    RUN_TEST(test_regression_vs_step_a);
    RUN_TEST(test_bijection_set);
    RUN_TEST(test_block_step16_positions);
    RUN_TEST(test_sections_start_new_row);
    RUN_TEST(test_layout_invalid);
    RUN_TEST(test_layout_text);
    RUN_TEST(test_render_export_step16);
    RUN_TEST(test_big_block_bitmap_columns);
    RUN_TEST(test_big_block_64x32);
    RUN_TEST(test_suggest_2x2_rows_on_background);
    RUN_TEST(test_suggest_2x2_step16);
    RUN_TEST(test_suggest_bitmap_columns);
    RUN_TEST(test_suggest_bitmap_rows);
    RUN_TEST(test_suggest_nothing_to_learn);
    RUN_TEST(test_suggest_ties);
    RUN_TEST(test_suggest_alternating_background);
    RUN_TEST(test_suggest_bitmap_with_text_row);
    RUN_TEST(test_suggest_run_start_after_skip);
    RUN_TEST(test_suggest_code_range);
    RUN_TEST(test_suggest_code_range_edges);
    RUN_TEST(test_scan);
    RUN_TEST(test_layout_split_at);
    RUN_TEST(test_layout_apply_suggest);
    RUN_TEST(test_layout_apply_suggest_outside_section);
    RUN_TEST(test_width_for_block);
    return UNITY_END();
}
