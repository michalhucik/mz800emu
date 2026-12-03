/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_cg_screen.c
 * @brief Testy mapy textu obrazovky 40 x 25 (cg_screen.c) pro okno Character Generator.
 *
 * Pokrytí: shoda mapy s referenčním pravidlem buňky pro tři pseudonáhodné obrazovky, ručně
 * spočítané body (sada 1 i 2, nesouměrný vzor), offsety řádků a přetečení na 1024, ustálené
 * offsety řádků, údaje o buňce, počty použití glyfů, převod glyf <-> index znaku zdroje, převod
 * barev na RGBA a mez řádku cíle, paleta MZ-1500, výřez mapy zvětšený do RGBA.
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH.
 */

#include "unity.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "emulator/debugger/cg/cg_screen.h"

/** @brief Generátor testu (dvě sady po 256 znacích). */
static uint8_t s_gen[CG_SCREEN_GEN_BYTES];
/** @brief VRAM znaků testu. */
static uint8_t s_chr[CG_SCREEN_VRAM];
/** @brief VRAM atributů testu. */
static uint8_t s_attr[CG_SCREEN_VRAM];
/** @brief Výstup mapy. */
static uint8_t s_out[CG_SCREEN_H][CG_SCREEN_W];
/** @brief Stav generátoru pseudonáhodných čísel testu. */
static uint32_t s_rng;

/**
 * @brief Pseudonáhodné číslo (lineární kongruenční generátor; pevná posloupnost).
 * @return Hodnota 0 až 0FFFFh.
 */
static unsigned t_rand(void)
{
    s_rng = s_rng * 1103515245u + 12345u;
    return (s_rng >> 16) & 0xFFFFu;
}

/**
 * @brief Referenční pravidlo buňky: barva stroje bodu (x, y) obrazovky s offsety řádků r * 40.
 *
 * Shodné s funkcí `_model()` v `tests/mcp/test_cg_text_screen.py` (tam se pravidlo ověřuje proti
 * snímku obrazovky emulátoru); obě funkce se mění spolu.
 *
 * @param chr  VRAM znaků.
 * @param attr VRAM atributů.
 * @param gen  Generátor 4096 bajtů, levý bod = bit 0.
 * @param x    Bod 0 až 319.
 * @param y    Bod 0 až 199.
 * @return Barva stroje 0 až 7.
 */
static unsigned ref_point(const uint8_t *chr, const uint8_t *attr, const uint8_t *gen, unsigned x, unsigned y)
{
    const unsigned cell = (y / 8u) * 40u + x / 8u;
    const unsigned k = chr[cell], a = attr[cell];
    const unsigned b = gen[((a & 0x80u) << 4) | (k * 8u + y % 8u)];
    return ((b >> (x % 8u)) & 1u) ? (a >> 4) & 7u : a & 7u;
}

void setUp(void)
{
    memset(s_gen, 0, sizeof(s_gen));
    memset(&s_gen[0x01 * 8], 0xFF, 8);
    memset(&s_gen[0x02 * 8], 0x0F, 8);
    static const uint8_t diag[8] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80};
    memcpy(&s_gen[0x03 * 8], diag, 8);
    memset(&s_gen[0x800 + 0x01 * 8], 0xF0, 8);
    memset(s_chr, 0, sizeof(s_chr));
    memset(s_attr, 0, sizeof(s_attr));
    s_rng = 1u;
}

void tearDown(void)
{
}

/** @brief Zdroj nad poli testu. */
static st_CG_SCREEN_SRC t_src(const uint16_t *row_off)
{
    st_CG_SCREEN_SRC s = {s_chr, s_attr, s_gen, row_off, NULL};
    return s;
}

/** @brief Mapa tří pseudonáhodných obrazovek = referenční pravidlo ve všech 64 000 bodech. */
static void test_render_matches_reference(void)
{
    for (int screen = 0; screen < 3; screen++) {
        for (unsigned i = 0; i < CG_SCREEN_VRAM; i++) {
            s_chr[i] = (uint8_t)(t_rand() & 3u);
            s_attr[i] = (uint8_t)t_rand();
        }
        const st_CG_SCREEN_SRC s = t_src(NULL);
        cg_screen_render(&s, s_out);
        unsigned bad = 0;
        for (unsigned y = 0; y < CG_SCREEN_H; y++)
            for (unsigned x = 0; x < CG_SCREEN_W; x++)
                if (s_out[y][x] != ref_point(s_chr, s_attr, s_gen, x, y)) bad++;
        TEST_ASSERT_EQUAL_UINT(0, bad);
    }
}

/** @brief Ručně spočítané body: nesouměrný vzor, sada 2 s nulovým znakem, sada 2 se vzorem 0F0h. */
static void test_render_literals(void)
{
    s_chr[0] = 0x03;
    s_attr[0] = 0x71;
    s_chr[24 * 40 + 39] = 0x02;
    s_attr[24 * 40 + 39] = 0xA4;
    s_chr[3 * 40 + 5] = 0x01;
    s_attr[3 * 40 + 5] = 0xF2;
    const st_CG_SCREEN_SRC s = t_src(NULL);
    cg_screen_render(&s, s_out);
    TEST_ASSERT_EQUAL_UINT8(7, s_out[0][0]);
    TEST_ASSERT_EQUAL_UINT8(1, s_out[0][1]);
    TEST_ASSERT_EQUAL_UINT8(7, s_out[1][1]);
    for (unsigned y = 192; y < 200; y++)
        for (unsigned x = 312; x < 320; x++) TEST_ASSERT_EQUAL_UINT8(4, s_out[y][x]);
    TEST_ASSERT_EQUAL_UINT8(2, s_out[24][40]);
    TEST_ASSERT_EQUAL_UINT8(7, s_out[24][44]);
}

/** @brief Offsety řádků: r * 40 = NULL; řádek od offsetu 1000 přeteče na 1024. */
static void test_row_offsets(void)
{
    for (unsigned i = 0; i < CG_SCREEN_VRAM; i++) {
        s_chr[i] = (uint8_t)(t_rand() & 3u);
        s_attr[i] = (uint8_t)t_rand();
    }
    uint16_t off[CG_SCREEN_ROWS];
    for (unsigned r = 0; r < CG_SCREEN_ROWS; r++) off[r] = (uint16_t)(r * 40u);
    static uint8_t ref_map[CG_SCREEN_H][CG_SCREEN_W];
    st_CG_SCREEN_SRC s = t_src(NULL);
    cg_screen_render(&s, ref_map);
    s = t_src(off);
    cg_screen_render(&s, s_out);
    TEST_ASSERT_EQUAL_MEMORY(ref_map, s_out, sizeof(s_out));

    off[0] = 1000;
    TEST_ASSERT_EQUAL_UINT(1000, cg_screen_cell_offset(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT(1023, cg_screen_cell_offset(&s, 23, 0));
    TEST_ASSERT_EQUAL_UINT(0, cg_screen_cell_offset(&s, 24, 0));
    TEST_ASSERT_EQUAL_UINT(15, cg_screen_cell_offset(&s, 39, 0));
    TEST_ASSERT_EQUAL_UINT(40, cg_screen_cell_offset(&s, 0, 1));
    TEST_ASSERT_EQUAL_UINT(CG_SCREEN_NO_OFFSET, cg_screen_cell_offset(&s, 40, 0));
    TEST_ASSERT_EQUAL_UINT(CG_SCREEN_NO_OFFSET, cg_screen_cell_offset(&s, 0, 25));
    /* obraz: řádek 0 z bajtů 1000 až 1023 a 0 až 15, ostatní řádky beze změny */
    static uint8_t chr2[CG_SCREEN_VRAM], attr2[CG_SCREEN_VRAM];
    memcpy(chr2, s_chr, sizeof(chr2));
    memcpy(attr2, s_attr, sizeof(attr2));
    for (unsigned c = 0; c < 40u; c++) {
        chr2[c] = s_chr[(1000u + c) & 0x3FFu];
        attr2[c] = s_attr[(1000u + c) & 0x3FFu];
    }
    cg_screen_render(&s, s_out);
    unsigned bad = 0;
    for (unsigned y = 0; y < CG_SCREEN_H; y++)
        for (unsigned x = 0; x < CG_SCREEN_W; x++)
            if (s_out[y][x] != ref_point(chr2, attr2, s_gen, x, y)) bad++;
    TEST_ASSERT_EQUAL_UINT(0, bad);
}

/** @brief Ustálené offsety řádků. */
static void test_rows_regular(void)
{
    uint16_t off[CG_SCREEN_ROWS];
    for (unsigned r = 0; r < CG_SCREEN_ROWS; r++) off[r] = (uint16_t)(r * 40u);
    TEST_ASSERT_TRUE(cg_screen_rows_regular(NULL));
    TEST_ASSERT_TRUE(cg_screen_rows_regular(off));
    off[24] = 0;
    TEST_ASSERT_FALSE(cg_screen_rows_regular(off));
}

/** @brief Údaje o buňce; buňka mimo 40 x 25 výstup nezmění. */
static void test_cell(void)
{
    s_chr[12 * 40 + 17] = 0x41;
    s_attr[12 * 40 + 17] = 0xF2;
    const st_CG_SCREEN_SRC s = t_src(NULL);
    st_CG_SCREEN_CELL c;
    memset(&c, 0, sizeof(c));
    TEST_ASSERT_TRUE(cg_screen_cell(&s, 17, 12, &c));
    TEST_ASSERT_EQUAL_UINT(17, c.col);
    TEST_ASSERT_EQUAL_UINT(12, c.row);
    TEST_ASSERT_EQUAL_UINT(497, c.cell);
    TEST_ASSERT_EQUAL_UINT(497, c.vram_off);
    TEST_ASSERT_EQUAL_HEX8(0x41, c.code);
    TEST_ASSERT_EQUAL_HEX8(0xF2, c.attr);
    TEST_ASSERT_EQUAL_UINT(1, c.set);
    TEST_ASSERT_EQUAL_UINT(7, c.fg);
    TEST_ASSERT_EQUAL_UINT(2, c.bg);
    TEST_ASSERT_EQUAL_HEX(0x141, c.glyph);
    st_CG_SCREEN_CELL keep;
    memset(&keep, 0x5A, sizeof(keep));
    st_CG_SCREEN_CELL o = keep;
    TEST_ASSERT_FALSE(cg_screen_cell(&s, 40, 0, &o));
    TEST_ASSERT_EQUAL_MEMORY(&keep, &o, sizeof(o));
    TEST_ASSERT_FALSE(cg_screen_cell(&s, 0, 25, &o));
    TEST_ASSERT_EQUAL_MEMORY(&keep, &o, sizeof(o));
}

/** @brief Počty použití: podle kódu a sady, součet 1000, bajty za buňkou 999 bez vlivu. */
static void test_usage(void)
{
    const unsigned cells[5] = {0, 7, 999, 400, 401};
    for (int i = 0; i < 5; i++) {
        s_chr[cells[i]] = 0x01;
        s_attr[cells[i]] = (uint8_t)(i < 3 ? 0x70 : 0xF0);
    }
    for (unsigned i = 1000; i < CG_SCREEN_VRAM; i++) {
        s_chr[i] = 0x01;
        s_attr[i] = 0x80;
    }
    static uint16_t use[CG_SCREEN_GLYPHS];
    const st_CG_SCREEN_SRC s = {s_chr, s_attr, NULL, NULL, NULL};
    cg_screen_usage(&s, use);
    TEST_ASSERT_EQUAL_UINT16(3, use[0x001]);
    TEST_ASSERT_EQUAL_UINT16(2, use[0x101]);
    TEST_ASSERT_EQUAL_UINT16(995, use[0x000]);
    unsigned sum = 0;
    for (unsigned g = 0; g < CG_SCREEN_GLYPHS; g++) sum += use[g];
    TEST_ASSERT_EQUAL_UINT(1000, sum);
}

/** @brief Převod glyf -> index a zpět pro čtyři stavby zdroje. */
static void test_glyph_index(void)
{
    TEST_ASSERT_EQUAL_INT(321, cg_screen_glyph_to_index(0x141, 2, 256, 0));
    TEST_ASSERT_EQUAL_INT(0, cg_screen_glyph_to_index(0x080, 2, 128, 0x80));
    TEST_ASSERT_EQUAL_INT(127, cg_screen_glyph_to_index(0x0FF, 2, 128, 0x80));
    TEST_ASSERT_EQUAL_INT(128, cg_screen_glyph_to_index(0x180, 2, 128, 0x80));
    TEST_ASSERT_EQUAL_INT(-1, cg_screen_glyph_to_index(0x07F, 2, 128, 0x80));
    TEST_ASSERT_EQUAL_INT(-1, cg_screen_glyph_to_index(0x141, 1, 512, 0));
    TEST_ASSERT_EQUAL_INT(65, cg_screen_glyph_to_index(0x041, 1, 512, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_screen_glyph_to_index(0x064, 1, 100, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_screen_glyph_to_index(0x200, 2, 256, 0));

    static const unsigned k[4][3] = {{2, 256, 0}, {2, 128, 0x80}, {1, 512, 0}, {1, 100, 0}};
    for (int b = 0; b < 4; b++) {
        const unsigned sets = k[b][0], per_set = k[b][1], first = k[b][2];
        const unsigned n = sets * per_set;
        for (unsigned i = 0; i < n; i++) {
            const int g = cg_screen_index_to_glyph(i, sets, per_set, first);
            const unsigned code = first + i % per_set;
            if (code > 0xFFu) {
                TEST_ASSERT_EQUAL_INT(-1, g);
                continue;
            }
            TEST_ASSERT_TRUE(g >= 0);
            TEST_ASSERT_EQUAL_INT((int)i, cg_screen_glyph_to_index((unsigned)g, sets, per_set, first));
        }
        TEST_ASSERT_EQUAL_INT(-1, cg_screen_index_to_glyph(n, sets, per_set, first));
    }
    TEST_ASSERT_EQUAL_INT(0x141, cg_screen_index_to_glyph(321, 2, 256, 0));
    TEST_ASSERT_EQUAL_INT(0x190, cg_screen_index_to_glyph(144, 2, 128, 0x80));
    TEST_ASSERT_EQUAL_INT(-1, cg_screen_index_to_glyph(300, 1, 512, 0));
}

/** @brief Barvy na RGBA: barva 1 = položka 9 tabulky, alfa 255; bajty za řádkem se nepřepíšou. */
static void test_to_rgba(void)
{
    uint32_t table[16];
    for (unsigned i = 0; i < 16; i++) table[i] = 0x00102030u + i * 0x00010101u;
    memset(s_out, 0, sizeof(s_out));
    s_out[0][0] = 1;
    s_out[199][319] = 7;
    enum { STRIDE = 1300 };
    static uint8_t dst[CG_SCREEN_H * STRIDE];
    memset(dst, 0xAA, sizeof(dst));
    cg_screen_to_rgba((const uint8_t(*)[CG_SCREEN_W])s_out, table, dst, STRIDE);
    TEST_ASSERT_EQUAL_HEX8((table[9] >> 16) & 0xFF, dst[0]);
    TEST_ASSERT_EQUAL_HEX8((table[9] >> 8) & 0xFF, dst[1]);
    TEST_ASSERT_EQUAL_HEX8(table[9] & 0xFF, dst[2]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, dst[3]);
    const uint8_t *last = &dst[199 * STRIDE + 319 * 4];
    TEST_ASSERT_EQUAL_HEX8((table[15] >> 16) & 0xFF, last[0]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, last[3]);
    TEST_ASSERT_EQUAL_HEX8(table[0] & 0xFF, dst[4 + 2]);
    for (unsigned y = 0; y < CG_SCREEN_H; y++)
        for (unsigned b = 1280; b < STRIDE; b++) TEST_ASSERT_EQUAL_HEX8(0xAA, dst[y * STRIDE + b]);
}

/**
 * @brief Paleta (MZ-1500, port 0F1h): bod má barvu palety[popředí] nebo palety[pozadí];
 *        bez palety (NULL) barvy atributu; cg_screen_color() dává totéž pro kartu buňky.
 */
static void test_render_palette(void)
{
    static const uint8_t pal[8] = {1, 2, 3, 4, 5, 6, 0, 0x0B}; /* 0Bh: berou se dolní tři bity */
    s_chr[0] = 0x03;
    s_attr[0] = 0x71;
    s_chr[1] = 0x00;
    s_attr[1] = 0x06; /* pozadí 6 -> 0 */
    st_CG_SCREEN_SRC s = t_src(NULL);
    TEST_ASSERT_EQUAL_UINT(7, cg_screen_color(&s, 7));
    TEST_ASSERT_EQUAL_UINT(1, cg_screen_color(&s, 9)); /* vyšší bity než 2 se odříznou */
    s.palette = pal;
    cg_screen_render(&s, s_out);
    TEST_ASSERT_EQUAL_UINT8(3, s_out[0][0]); /* popředí 7 -> paleta[7] = 0Bh -> 3 */
    TEST_ASSERT_EQUAL_UINT8(2, s_out[0][1]); /* pozadí 1 -> 2 */
    TEST_ASSERT_EQUAL_UINT8(0, s_out[0][8]); /* buňka 1, prázdný znak: pozadí 6 -> 0 */
    TEST_ASSERT_EQUAL_UINT(3, cg_screen_color(&s, 7));
    TEST_ASSERT_EQUAL_UINT(2, cg_screen_color(&s, 1));
    /* referenční pravidlo s paletou ve všech bodech */
    for (unsigned i = 0; i < CG_SCREEN_VRAM; i++) {
        s_chr[i] = (uint8_t)(t_rand() & 3u);
        s_attr[i] = (uint8_t)t_rand();
    }
    cg_screen_render(&s, s_out);
    unsigned bad = 0;
    for (unsigned y = 0; y < CG_SCREEN_H; y++)
        for (unsigned x = 0; x < CG_SCREEN_W; x++)
            if (s_out[y][x] != (pal[ref_point(s_chr, s_attr, s_gen, x, y)] & 7u)) bad++;
    TEST_ASSERT_EQUAL_UINT(0, bad);
}

/**
 * @brief Výřez mapy: 2 x 1 buněk se zvětšením 2 = 32 x 16 bodů; každý bod je bod
 *        cg_screen_render() zvětšený a převedený tabulkou barev; obdélník přes okraj, prázdný,
 *        zvětšení mimo rozsah a malý cíl = false bez zápisu.
 */
static void test_compose(void)
{
    uint32_t table[16];
    for (unsigned i = 0; i < 16; i++) table[i] = 0x00102030u + i * 0x00010101u;
    static const uint16_t off[CG_SCREEN_ROWS] = {1000, 40, 80}; /* řádek 0 přetéká na 1024 */
    for (unsigned i = 0; i < CG_SCREEN_VRAM; i++) {
        s_chr[i] = (uint8_t)(t_rand() & 3u);
        s_attr[i] = (uint8_t)t_rand();
    }
    st_CG_SCREEN_SRC s = t_src(off);
    static uint8_t work[CG_SCREEN_H * CG_SCREEN_W];
    static uint8_t dst[32 * 16 * 4 + 8];
    memset(dst, 0xAA, sizeof(dst));
    unsigned w = 0, h = 0;
    TEST_ASSERT_TRUE(cg_screen_compose(&s, table, 38, 0, 2, 1, 2, work, dst, 32 * 16 * 4, &w, &h));
    TEST_ASSERT_EQUAL_UINT(32, w);
    TEST_ASSERT_EQUAL_UINT(16, h);
    cg_screen_render(&s, s_out);
    unsigned bad = 0;
    for (unsigned y = 0; y < 16; y++) {
        for (unsigned x = 0; x < 32; x++) {
            const uint32_t rgb = table[cg_glyph_color_to_igrb(s_out[y / 2u][38u * 8u + x / 2u])];
            const uint8_t *p = &dst[(y * 32u + x) * 4u];
            if (p[0] != ((rgb >> 16) & 0xFFu) || p[1] != ((rgb >> 8) & 0xFFu) || p[2] != (rgb & 0xFFu) || p[3] != 0xFFu) bad++;
        }
    }
    TEST_ASSERT_EQUAL_UINT(0, bad);
    for (unsigned i = 32 * 16 * 4; i < sizeof(dst); i++) TEST_ASSERT_EQUAL_HEX8(0xAA, dst[i]);
    /* odmítnuté vstupy výstupy nemění */
    w = h = 77;
    memset(dst, 0xAA, sizeof(dst));
    TEST_ASSERT_FALSE(cg_screen_compose(&s, table, 39, 0, 2, 1, 2, work, dst, sizeof(dst), &w, &h));
    TEST_ASSERT_FALSE(cg_screen_compose(&s, table, 0, 24, 1, 2, 1, work, dst, sizeof(dst), &w, &h));
    TEST_ASSERT_FALSE(cg_screen_compose(&s, table, 0, 0, 0, 1, 1, work, dst, sizeof(dst), &w, &h));
    TEST_ASSERT_FALSE(cg_screen_compose(&s, table, 0, 0, 1, 1, 0, work, dst, sizeof(dst), &w, &h));
    TEST_ASSERT_FALSE(cg_screen_compose(&s, table, 0, 0, 1, 1, 9, work, dst, sizeof(dst), &w, &h));
    TEST_ASSERT_FALSE(cg_screen_compose(&s, table, 0, 0, 2, 1, 2, work, dst, 32 * 16 * 4 - 1, &w, &h));
    TEST_ASSERT_EQUAL_UINT(77, w);
    TEST_ASSERT_EQUAL_UINT(77, h);
    for (unsigned i = 0; i < sizeof(dst); i++) TEST_ASSERT_EQUAL_HEX8(0xAA, dst[i]);
    /* celá mapa se zvětšením 1 = cg_screen_to_rgba() */
    static uint8_t full[CG_SCREEN_W * CG_SCREEN_H * 4], ref[CG_SCREEN_W * CG_SCREEN_H * 4];
    TEST_ASSERT_TRUE(cg_screen_compose(&s, table, 0, 0, 40, 25, 1, work, full, sizeof(full), &w, &h));
    cg_screen_to_rgba((const uint8_t(*)[CG_SCREEN_W])s_out, table, ref, CG_SCREEN_W * 4u);
    TEST_ASSERT_EQUAL_MEMORY(ref, full, sizeof(ref));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_compose);
    RUN_TEST(test_render_palette);
    RUN_TEST(test_render_matches_reference);
    RUN_TEST(test_render_literals);
    RUN_TEST(test_row_offsets);
    RUN_TEST(test_rows_regular);
    RUN_TEST(test_cell);
    RUN_TEST(test_usage);
    RUN_TEST(test_glyph_index);
    RUN_TEST(test_to_rgba);
    return UNITY_END();
}
