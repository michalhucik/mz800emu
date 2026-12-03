/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_cg_glyph.c
 * @brief Testy čistého modulu znaků znakového generátoru (cg_glyph.c) pro okno Character Generator.
 *
 * Pokrytí:
 *  - bod znaku v obou pořadích bitů, poslední bajt sady 512 znaků, meze, obrácení bajtu;
 *  - obraz znaku 8 x 8 RGBA (ink a paper, bajty za řádkem cíle beze změny);
 *  - barvy stroje -> tabulka barev displeje;
 *  - rozvržení archu (sady pod sebou a vedle sebe, prázdná místa, inverze pozice <-> znak,
 *    neplatná rozvržení) a meze bufferu přes všechna platná rozvržení;
 *  - obraz archu;
 *  - příznaky Blank, Differs a Changed, offsety protějšků, rozdíl dvou sad a dvou znaků;
 *  - rozměr a skládání exportu (mřížka, výběr, chybné vstupy).
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH. Vzory znaků jsou vlastní,
 * hodnoty spočítané ručně a zapsané jako literály.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "emulator/debugger/cg/cg_glyph.h"

void setUp(void)
{
}

void tearDown(void)
{
}

/** @brief Barva bodu v testech (R, G, B, A). */
static const uint8_t k_ink[4] = {0xF0, 0xE0, 0xD0, 0xFF};
/** @brief Barva pozadí v testech. */
static const uint8_t k_paper[4] = {0x10, 0x20, 0x30, 0xFF};
/** @brief Barva prázdného místa archu v testech. */
static const uint8_t k_empty[4] = {0x55, 0x66, 0x77, 0xFF};

/** @brief Data dvou sad po 256 znacích (4096 bajtů); testy je plní samy. */
static uint8_t s_data[CG_CHARS_MAX * CG_CHAR_BYTES];

/**
 * @brief Porovná bod RGBA s očekávanou barvou.
 * @param px  Bod (4 bajty).
 * @param exp Očekávaná barva.
 */
static void assert_px(const uint8_t *px, const uint8_t exp[4])
{
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp, px, 4);
}

/* ================================================================
 * Bod znaku
 * ================================================================ */

static void test_dot_bit_order(void)
{
    memset(s_data, 0, sizeof(s_data));
    s_data[0] = 0x01;
    st_CG_FONT f = {s_data, 512, CG_BIT0_LEFT};
    TEST_ASSERT_TRUE(cg_glyph_dot(&f, 0, 0, 0));
    TEST_ASSERT_FALSE(cg_glyph_dot(&f, 0, 7, 0));
    f.order = CG_BIT7_LEFT;
    TEST_ASSERT_FALSE(cg_glyph_dot(&f, 0, 0, 0));
    TEST_ASSERT_TRUE(cg_glyph_dot(&f, 0, 7, 0));
}

static void test_dot_last_byte_and_bounds(void)
{
    memset(s_data, 0, sizeof(s_data));
    s_data[4095] = 0x80; /* znak 511, řádek 7, bit 7 */
    st_CG_FONT f = {s_data, 512, CG_BIT0_LEFT};
    TEST_ASSERT_TRUE(cg_glyph_dot(&f, 511, 7, 7));
    TEST_ASSERT_FALSE(cg_glyph_dot(&f, 511, 6, 7));
    TEST_ASSERT_FALSE(cg_glyph_dot(&f, 512, 7, 7));
    TEST_ASSERT_FALSE(cg_glyph_dot(&f, 511, 8, 7));
    TEST_ASSERT_FALSE(cg_glyph_dot(&f, 511, 7, 8));
    TEST_ASSERT_FALSE(cg_glyph_dot(NULL, 0, 0, 0));
}

static void test_reverse(void)
{
    TEST_ASSERT_EQUAL_HEX8(0x80, cg_glyph_reverse(0x01));
    TEST_ASSERT_EQUAL_HEX8(0xA5, cg_glyph_reverse(0xA5));
    TEST_ASSERT_EQUAL_HEX8(0x48, cg_glyph_reverse(0x12));
    TEST_ASSERT_EQUAL_HEX8(0x00, cg_glyph_reverse(0x00));
}

/* ================================================================
 * Obraz znaku a barvy
 * ================================================================ */

static void test_render_char(void)
{
    memset(s_data, 0, sizeof(s_data));
    s_data[3 * 8 + 0] = 0x81; /* znak 3, řádek 0: body 0 a 7 */
    st_CG_FONT f = {s_data, 512, CG_BIT0_LEFT};
    const size_t stride = 40; /* 8 bajtů za každým řádkem se nesmí změnit */
    uint8_t buf[8 * 40];
    memset(buf, 0xCC, sizeof(buf));
    cg_glyph_render_char(&f, 3, k_ink, k_paper, buf, stride);
    assert_px(&buf[0 * stride + 0 * 4], k_ink);
    assert_px(&buf[0 * stride + 7 * 4], k_ink);
    assert_px(&buf[0 * stride + 1 * 4], k_paper);
    assert_px(&buf[1 * stride + 0 * 4], k_paper);
    for (unsigned y = 0; y < 8; y++) {
        for (unsigned i = 32; i < stride; i++) TEST_ASSERT_EQUAL_HEX8(0xCC, buf[y * stride + i]);
    }
    /* znak mimo sadu je celý pozadím */
    st_CG_FONT f4 = {s_data, 4, CG_BIT0_LEFT};
    cg_glyph_render_char(&f4, 4, k_ink, k_paper, buf, stride);
    assert_px(&buf[0], k_paper);
}

static void test_colors(void)
{
    static const uint8_t k_exp[8] = {0, 9, 10, 11, 12, 13, 14, 15};
    for (unsigned c = 0; c < 8; c++) TEST_ASSERT_EQUAL_UINT8(k_exp[c], cg_glyph_color_to_igrb(c));
    TEST_ASSERT_EQUAL_UINT8(0, cg_glyph_color_to_igrb(8));
    uint32_t table[16];
    for (unsigned i = 0; i < 16; i++) table[i] = 0x010203u * i;
    uint8_t out[4];
    cg_glyph_color_rgba(table, 1, out); /* barva 1 -> položka 9 -> 0x09121B */
    const uint8_t exp[4] = {0x09, 0x12, 0x1B, 0xFF};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp, out, 4);
}

/* ================================================================
 * Rozvržení archu
 * ================================================================ */

/**
 * @brief Ověří, že cg_sheet_pos_of() a cg_sheet_char_at() jsou navzájem inverzní přes všechny znaky.
 * @param s Platné rozvržení.
 */
static void assert_bijection(const st_CG_SHEET *s)
{
    const unsigned n = s->sets * s->per_set;
    unsigned filled = 0;
    for (unsigned ch = 0; ch < n; ch++) {
        unsigned c = 999, r = 999;
        TEST_ASSERT_TRUE(cg_sheet_pos_of(s, ch, &c, &r));
        TEST_ASSERT_EQUAL_INT((int)ch, cg_sheet_char_at(s, c, r));
    }
    for (unsigned r = 0; r < cg_sheet_rows(s); r++)
        for (unsigned c = 0; c < cg_sheet_cols(s); c++)
            if (cg_sheet_char_at(s, c, r) >= 0) filled++;
    TEST_ASSERT_EQUAL_UINT(n, filled);
}

static void test_sheet_stacked(void)
{
    const st_CG_SHEET s = {2, 256, 32, CG_SETS_STACKED};
    TEST_ASSERT_TRUE(cg_sheet_valid(&s));
    TEST_ASSERT_EQUAL_UINT(32, cg_sheet_cols(&s));
    TEST_ASSERT_EQUAL_UINT(16, cg_sheet_rows(&s));
    unsigned c = 0, r = 0;
    TEST_ASSERT_TRUE(cg_sheet_pos_of(&s, 0, &c, &r));
    TEST_ASSERT_EQUAL_UINT(0, c);
    TEST_ASSERT_EQUAL_UINT(0, r);
    TEST_ASSERT_TRUE(cg_sheet_pos_of(&s, 255, &c, &r));
    TEST_ASSERT_EQUAL_UINT(31, c);
    TEST_ASSERT_EQUAL_UINT(7, r);
    TEST_ASSERT_TRUE(cg_sheet_pos_of(&s, 256, &c, &r));
    TEST_ASSERT_EQUAL_UINT(0, c);
    TEST_ASSERT_EQUAL_UINT(8, r);
    TEST_ASSERT_TRUE(cg_sheet_pos_of(&s, 511, &c, &r));
    TEST_ASSERT_EQUAL_UINT(31, c);
    TEST_ASSERT_EQUAL_UINT(15, r);
    TEST_ASSERT_FALSE(cg_sheet_pos_of(&s, 512, &c, &r));
    TEST_ASSERT_EQUAL_INT(-1, cg_sheet_char_at(&s, 32, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_sheet_char_at(&s, 0, 16));
    assert_bijection(&s);
}

static void test_sheet_side(void)
{
    const st_CG_SHEET s = {2, 256, 16, CG_SETS_SIDE};
    TEST_ASSERT_TRUE(cg_sheet_valid(&s));
    TEST_ASSERT_EQUAL_UINT(32, cg_sheet_cols(&s));
    TEST_ASSERT_EQUAL_UINT(16, cg_sheet_rows(&s));
    unsigned c = 0, r = 0;
    TEST_ASSERT_TRUE(cg_sheet_pos_of(&s, 256, &c, &r));
    TEST_ASSERT_EQUAL_UINT(16, c);
    TEST_ASSERT_EQUAL_UINT(0, r);
    TEST_ASSERT_EQUAL_INT(17, cg_sheet_char_at(&s, 1, 1));
    TEST_ASSERT_EQUAL_INT(256 + 17, cg_sheet_char_at(&s, 17, 1));
    assert_bijection(&s);
}

static void test_sheet_other_shapes(void)
{
    const st_CG_SHEET a = {2, 128, 32, CG_SETS_STACKED};
    TEST_ASSERT_EQUAL_UINT(8, cg_sheet_rows(&a));
    assert_bijection(&a);
    const st_CG_SHEET b = {1, 512, 32, CG_SETS_STACKED};
    TEST_ASSERT_EQUAL_UINT(16, cg_sheet_rows(&b));
    assert_bijection(&b);
    const st_CG_SHEET d = {1, 100, 32, CG_SETS_STACKED};
    TEST_ASSERT_EQUAL_UINT(4, cg_sheet_rows(&d));
    TEST_ASSERT_EQUAL_INT(99, cg_sheet_char_at(&d, 3, 3));
    for (unsigned c = 4; c < 32; c++) TEST_ASSERT_EQUAL_INT(-1, cg_sheet_char_at(&d, c, 3));
    assert_bijection(&d);
    const st_CG_SHEET e = {2, 100, 24, CG_SETS_SIDE};
    assert_bijection(&e);
}

static void test_sheet_invalid(void)
{
    const st_CG_SHEET bad[] = {
        {0, 256, 32, CG_SETS_STACKED}, {3, 128, 32, CG_SETS_STACKED}, {2, 256, 3, CG_SETS_STACKED},
        {2, 256, 65, CG_SETS_STACKED}, {1, 0, 32, CG_SETS_STACKED},   {2, 257, 32, CG_SETS_STACKED},
        {1, 256, 32, (en_CG_SETS_PLACE)2},
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        TEST_ASSERT_FALSE(cg_sheet_valid(&bad[i]));
        TEST_ASSERT_EQUAL_UINT(0, cg_sheet_cols(&bad[i]));
        TEST_ASSERT_EQUAL_UINT(0, cg_sheet_rows(&bad[i]));
        TEST_ASSERT_EQUAL_INT(-1, cg_sheet_char_at(&bad[i], 0, 0));
    }
    TEST_ASSERT_FALSE(cg_sheet_valid(NULL));
}

static void test_sheet_limits_all_layouts(void)
{
    unsigned checked = 0;
    for (unsigned sets = 1; sets <= 2; sets++) {
        for (unsigned per = 1; per <= CG_CHARS_MAX / sets; per++) {
            for (unsigned w = CG_SHEET_WIDTH_MIN; w <= CG_SHEET_WIDTH_MAX; w++) {
                for (unsigned p = 0; p < 2; p++) {
                    const st_CG_SHEET s = {sets, per, w, (en_CG_SETS_PLACE)p};
                    TEST_ASSERT_TRUE(cg_sheet_valid(&s));
                    const unsigned cols = cg_sheet_cols(&s), rows = cg_sheet_rows(&s);
                    TEST_ASSERT_TRUE(cols * rows <= CG_SHEET_MAX_CELLS);
                    TEST_ASSERT_TRUE(cols * 8u <= CG_SHEET_MAX_PX);
                    TEST_ASSERT_TRUE(rows * 8u <= CG_SHEET_MAX_PX);
                    checked++;
                }
            }
        }
    }
    TEST_ASSERT_EQUAL_UINT(2u * (512u + 256u) * 61u, checked);
}

static void test_sheet_render(void)
{
    memset(s_data, 0, sizeof(s_data));
    s_data[33 * 8 + 0] = 0x01; /* znak 33, bod (0, 0) */
    st_CG_FONT f = {s_data, 512, CG_BIT0_LEFT};
    const st_CG_SHEET s = {2, 256, 32, CG_SETS_STACKED};
    const size_t stride = 32u * 8u * 4u;
    uint8_t *buf = (uint8_t *)malloc(stride * 16u * 8u);
    TEST_ASSERT_NOT_NULL(buf);
    cg_sheet_render(&f, &s, k_ink, k_paper, k_empty, buf, stride);
    assert_px(&buf[8 * stride + 8 * 4], k_ink); /* znak 33 = pozice (1, 1) */
    assert_px(&buf[8 * stride + 9 * 4], k_paper);
    assert_px(&buf[0], k_paper);
    free(buf);

    const st_CG_SHEET d = {1, 100, 32, CG_SETS_STACKED};
    const size_t stride_d = 32u * 8u * 4u;
    uint8_t *bd = (uint8_t *)malloc(stride_d * 4u * 8u);
    TEST_ASSERT_NOT_NULL(bd);
    st_CG_FONT f100 = {s_data, 100, CG_BIT0_LEFT};
    cg_sheet_render(&f100, &d, k_ink, k_paper, k_empty, bd, stride_d);
    assert_px(&bd[(3 * 8 + 2) * stride_d + (4 * 8 + 1) * 4], k_empty); /* pozice (4, 3) je prázdná */
    assert_px(&bd[(3 * 8) * stride_d + (3 * 8) * 4], k_paper);         /* znak 99 */
    free(bd);
}

/* ================================================================
 * Příznaky a rozdíl
 * ================================================================ */

static void test_scan_flags(void)
{
    static uint8_t ref[4096];
    static uint8_t prev[4096];
    static uint8_t flags[512];
    memset(s_data, 0xAA, sizeof(s_data));
    memset(&s_data[5 * 8], 0, 8); /* znak 5 prázdný */
    memcpy(ref, s_data, sizeof(ref));
    memcpy(prev, s_data, sizeof(prev));
    ref[7 * 8 + 3] ^= 0x10;  /* znak 7 se liší od reference */
    prev[9 * 8 + 0] ^= 0x01; /* znak 9 se liší od předchozí kopie */
    st_CG_FONT f = {s_data, 512, CG_BIT0_LEFT};
    cg_glyph_scan(&f, ref, sizeof(ref), NULL, prev, flags);
    for (unsigned c = 0; c < 512; c++) {
        uint8_t exp = 0;
        if (c == 5) exp |= CG_F_BLANK;
        if (c == 7) exp |= CG_F_DIFFERS;
        if (c == 9) exp |= CG_F_CHANGED;
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(exp, flags[c], "flags");
    }
    memset(flags, 0xFF, sizeof(flags));
    cg_glyph_scan(&f, NULL, 0, NULL, NULL, flags);
    for (unsigned c = 0; c < 512; c++) TEST_ASSERT_EQUAL_HEX8(c == 5 ? CG_F_BLANK : 0, flags[c]);
}

static void test_scan_ref_offsets(void)
{
    static uint8_t ref[4096];
    static uint8_t flags[128];
    static uint16_t ref_of[128];
    memset(s_data, 0, sizeof(s_data));
    memset(ref, 0, sizeof(ref));
    s_data[0] = 0x3C;     /* znak 0 sady 128 znaků */
    ref[0x400] = 0x3C;    /* protějšek znaku 0 = kód 80h */
    ref[0x408] = 0x01;    /* protějšek znaku 1 se liší */
    for (unsigned c = 0; c < 128; c++) ref_of[c] = (uint16_t)((0x80u + c) * 8u);
    st_CG_FONT f = {s_data, 128, CG_BIT0_LEFT};
    cg_glyph_scan(&f, ref, sizeof(ref), ref_of, NULL, flags);
    TEST_ASSERT_EQUAL_HEX8(0, flags[0]);
    TEST_ASSERT_EQUAL_HEX8(CG_F_BLANK | CG_F_DIFFERS, flags[1]);
    TEST_ASSERT_EQUAL_HEX8(CG_F_BLANK, flags[2]);
    /* protějšek mimo velikost reference: bez Differs */
    cg_glyph_scan(&f, ref, 0x408, ref_of, NULL, flags);
    TEST_ASSERT_EQUAL_HEX8(0, flags[0]);
    TEST_ASSERT_EQUAL_HEX8(CG_F_BLANK, flags[1]);
}

static void test_diff(void)
{
    static uint8_t a[4096], b[4096];
    uint8_t bits[64];
    memset(a, 0x11, sizeof(a));
    memcpy(b, a, sizeof(b));
    b[1 * 8 + 2] = 0x00;
    b[300 * 8 + 7] = 0xFF;
    memset(bits, 0xFF, sizeof(bits));
    TEST_ASSERT_EQUAL_UINT(2, cg_glyph_diff(a, b, 512, bits));
    for (unsigned c = 0; c < 512; c++) {
        const bool set = (bits[c / 8] >> (c & 7)) & 1;
        TEST_ASSERT_EQUAL(c == 1 || c == 300, set);
    }
    TEST_ASSERT_EQUAL_UINT(2, cg_glyph_diff(a, b, 512, NULL));
    TEST_ASSERT_EQUAL_UINT(0, cg_glyph_diff(a, a, 512, NULL));

    const uint8_t x[8] = {0x01, 0, 0, 0, 0, 0, 0, 0};
    const uint8_t y[8] = {0x03, 0, 0, 0, 0, 0, 0, 0};
    const uint8_t z[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t o[8] = {0};
    TEST_ASSERT_EQUAL_UINT(1, cg_glyph_diff_dots(x, y));
    TEST_ASSERT_EQUAL_UINT(64, cg_glyph_diff_dots(z, o));
    TEST_ASSERT_EQUAL_UINT(0, cg_glyph_diff_dots(x, x));
}

/* ================================================================
 * Export
 * ================================================================ */

static void test_export_size(void)
{
    const st_CG_SHEET s = {2, 256, 32, CG_SETS_STACKED};
    unsigned w = 0, h = 0;
    TEST_ASSERT_TRUE(cg_export_size(&s, 0, 0, 32, 16, 2, false, &w, &h));
    TEST_ASSERT_EQUAL_UINT(512, w);
    TEST_ASSERT_EQUAL_UINT(256, h);
    TEST_ASSERT_TRUE(cg_export_size(&s, 0, 0, 32, 16, 2, true, &w, &h));
    TEST_ASSERT_EQUAL_UINT(32 * 16 + 31, w);
    TEST_ASSERT_EQUAL_UINT(16 * 16 + 15, h);
    TEST_ASSERT_TRUE(cg_export_size(&s, 3, 4, 2, 2, 1, false, &w, &h));
    TEST_ASSERT_EQUAL_UINT(16, w);
    TEST_ASSERT_EQUAL_UINT(16, h);
    TEST_ASSERT_FALSE(cg_export_size(&s, 0, 0, 32, 16, 0, false, &w, &h));
    TEST_ASSERT_FALSE(cg_export_size(&s, 0, 0, 32, 16, 9, false, &w, &h));
    TEST_ASSERT_FALSE(cg_export_size(&s, 31, 0, 2, 1, 1, false, &w, &h));
    TEST_ASSERT_FALSE(cg_export_size(&s, 0, 15, 1, 2, 1, false, &w, &h));
    TEST_ASSERT_FALSE(cg_export_size(&s, 0, 0, 0, 1, 1, false, &w, &h));
}

static void test_export_compose(void)
{
    memset(s_data, 0, sizeof(s_data));
    s_data[0] = 0x01;          /* znak 0, bod (0, 0) */
    s_data[33 * 8 + 7] = 0x80; /* znak 33, bod (7, 7) */
    st_CG_FONT f = {s_data, 512, CG_BIT0_LEFT};
    const st_CG_SHEET s = {2, 256, 32, CG_SETS_STACKED};
    const unsigned w = 32 * 16 + 31, h = 16 * 16 + 15;
    const size_t size = (size_t)w * h * 4u;
    uint8_t *img = (uint8_t *)malloc(size);
    TEST_ASSERT_NOT_NULL(img);
    TEST_ASSERT_TRUE(cg_export_compose(&f, &s, 0, 0, 32, 16, k_ink, k_paper, 2, true, img, size));
    const uint8_t ink_a[4] = {k_ink[0], k_ink[1], k_ink[2], 0xFF};
    const uint8_t paper_a[4] = {k_paper[0], k_paper[1], k_paper[2], 0xFF};
    const uint8_t grid[4] = {0x36, 0x3A, 0x3F, 0xFF};
    /* bod (0, 0) znaku 0 = obrazové body (0..1, 0..1) */
    assert_px(&img[(0 * w + 1) * 4], ink_a);
    assert_px(&img[(1 * w + 1) * 4], ink_a);
    assert_px(&img[(0 * w + 2) * 4], paper_a);
    /* bod (7, 7) znaku 33 (pozice 1, 1): x = 17 + 14 .. 15, y obdobně */
    assert_px(&img[((17 + 15) * w + 17 + 15) * 4], ink_a);
    /* čára mřížky mezi sloupci 0 a 1 */
    assert_px(&img[(5 * w + 16) * 4], grid);
    free(img);

    /* výběr 2 x 2, scale 1 */
    uint8_t sel[16 * 16 * 4];
    TEST_ASSERT_TRUE(cg_export_compose(&f, &s, 0, 0, 2, 2, k_ink, k_paper, 1, false, sel, sizeof(sel)));
    assert_px(&sel[0], ink_a);
    assert_px(&sel[((8 + 7) * 16 + 8 + 7) * 4], ink_a);
    /* chybné vstupy: malý buffer, zvětšení 0 a 9, obdélník přes okraj */
    TEST_ASSERT_FALSE(cg_export_compose(&f, &s, 0, 0, 2, 2, k_ink, k_paper, 1, false, sel, sizeof(sel) - 1));
    TEST_ASSERT_FALSE(cg_export_compose(&f, &s, 0, 0, 2, 2, k_ink, k_paper, 0, false, sel, sizeof(sel)));
    TEST_ASSERT_FALSE(cg_export_compose(&f, &s, 0, 0, 1, 1, k_ink, k_paper, 9, false, sel, sizeof(sel)));
    TEST_ASSERT_FALSE(cg_export_compose(&f, &s, 31, 0, 2, 2, k_ink, k_paper, 1, false, sel, sizeof(sel)));

    /* prázdné místo exportu má barvu pozadí */
    const st_CG_SHEET d = {1, 100, 32, CG_SETS_STACKED};
    uint8_t one[8 * 8 * 4];
    memset(one, 0xEE, sizeof(one));
    TEST_ASSERT_TRUE(cg_export_compose(&f, &d, 31, 3, 1, 1, k_ink, k_paper, 1, false, one, sizeof(one)));
    assert_px(&one[0], paper_a);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_dot_bit_order);
    RUN_TEST(test_dot_last_byte_and_bounds);
    RUN_TEST(test_reverse);
    RUN_TEST(test_render_char);
    RUN_TEST(test_colors);
    RUN_TEST(test_sheet_stacked);
    RUN_TEST(test_sheet_side);
    RUN_TEST(test_sheet_other_shapes);
    RUN_TEST(test_sheet_invalid);
    RUN_TEST(test_sheet_limits_all_layouts);
    RUN_TEST(test_sheet_render);
    RUN_TEST(test_scan_flags);
    RUN_TEST(test_scan_ref_offsets);
    RUN_TEST(test_diff);
    RUN_TEST(test_export_size);
    RUN_TEST(test_export_compose);
    return UNITY_END();
}
