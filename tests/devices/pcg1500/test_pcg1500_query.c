/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_pcg1500_query.c
 * @brief Testy čistého modulu dotazů nad stavem PCG MZ-1500 (mz1500_pcg_query.c).
 *
 * Pokrytí:
 *  - volby z textu (pohled, paleta, vrstvy): jen přesné texty malými písmeny;
 *  - rozvržení ze šířky a textu úseků, token pravidla úseku;
 *  - úsek návrhu pravidla pro rozsah kódů přes víc úseků (oříznutí na úsek, hranice) a celý
 *    postup návrhu nad ním (vzestupné úseky);
 *  - obdélník archu pro rozsah kódů, obrázek archu jen se znaky rozsahu (shoda s exportem
 *    okna, prázdná místa, čáry mřížky), řádky kódů;
 *  - znak jako hex a jako číslice indexů bodů a obrácené převody (ručně spočítaný znak 04Ch);
 *  - řádky mapy obrazovky (kód PCG, znak textu, atribut), kódy PCG všech buněk;
 *  - obraz mapy pro obdélník buněk proti mz1500_pcg_screen_render() a
 *    mz1500_pcg_screen_to_rgba(), zvětšení, průhlednost vrstvy PCG, meze.
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH. Hodnoty jsou spočítané ručně
 * a zapsané jako literály.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_query.h"


/* ===== Fixture ===== */

/** @brief Kopie stavu (velká, proto statická). */
static st_MZ1500_PCG_STATE g_st;

/** @brief Sestavené rozvržení (velká struktura, proto statická). */
static st_PCG_VIEW_ARRANGE g_arr;

/** @brief Obrázky: výsledek modulu a reference (nejvýš 320 x 200 bodů po 4 B). */
static uint8_t g_img[320 * 200 * 4];
static uint8_t g_ref[320 * 200 * 4];

/** @brief Mapa barev stroje (reference pro obraz mapy). */
static uint8_t g_map[MZ1500_SCREEN_H][MZ1500_SCREEN_W];

/** @brief Pracovní paměť, kterou mz1500_pcg_query_screen_rgba() dostává od volajícího. */
static st_MZ1500_PCG_QUERY_SCREEN_WORK g_work;

/** @brief Display kódy znaků CG-ROM: plný znak, levá polovina (body 0 až 3, levý bod textu = bit 0). */
#define CH_FULL 0x43
#define CH_LEFT 0x7B

void setUp(void)
{
    memset(&g_st, 0, sizeof(g_st));
    memset(&g_arr, 0, sizeof(g_arr));
    memset(g_img, 0xAA, sizeof(g_img));
    memset(g_ref, 0x55, sizeof(g_ref));
    /* tabulka barev displeje: 16 různých barev */
    for (unsigned i = 0; i < 16; i++) g_st.color_rgb[i] = (uint32_t)((0x10u + i) << 16 | (0x20u + i) << 8 | (0x30u + i));
    memset(g_st.cgrom + CH_FULL * 8, 0xFF, 8);
    memset(g_st.cgrom + CH_LEFT * 8, 0x0F, 8);
}

void tearDown(void)
{
}

/** @brief Roviny stavu jako parametr funkcí modulu. */
#define PLANES ((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_st.plane)

/** @brief Zapíše 24 bajtů znaku (8 B modrá, 8 B červená, 8 B zelená) do rovin stavu. */
static void put_char(unsigned code, const uint8_t b[24])
{
    for (unsigned p = 0; p < 3; p++) memcpy(&g_st.plane[p][code * 8], b + p * 8, 8);
}

/** @brief Znak 04Ch ze vzoru exportu: modrá, červená, zelená. */
static const uint8_t k_char4c[24] = {
    0x00, 0x00, 0x18, 0x18, 0x00, 0x00, 0x00, 0x00,
    0x3C, 0x7E, 0xFF, 0xFF, 0xFF, 0xFF, 0xDB, 0x91,
    0x00, 0x00, 0x24, 0x24, 0x00, 0x00, 0x00, 0x00,
};

/** @brief Buňka obrazovky: text, atribut, kód PCG (záporný = bez povolení PCG, dolních 10 bitů se zapíše i tak). */
static void put_cell(unsigned col, unsigned row, uint8_t text, uint8_t attr, unsigned pcg, bool enabled)
{
    const unsigned i = row * 40u + col;
    g_st.vram[i] = text;
    g_st.vram[0x400 + i] = (uint8_t)(pcg & 0xFFu);
    g_st.vram[0x800 + i] = attr;
    g_st.vram[0xC00 + i] = (uint8_t)(((pcg >> 2) & 0xC0u) | (enabled ? 0x08u : 0x00u));
}

static void assert_px(const uint8_t *img, unsigned w, unsigned x, unsigned y, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    const uint8_t *p = &img[((size_t)y * w + x) * 4u];
    char msg[64];
    snprintf(msg, sizeof(msg), "pixel (%u, %u)", x, y);
    const uint8_t want[4] = {r, g, b, a};
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(want, p, 4, msg);
}


/* ===== Volby ===== */

static void test_options_from_str(void)
{
    en_PCG_VIEW_PLANES v = PCG_VIEW_GREEN;
    TEST_ASSERT_TRUE(mz1500_pcg_query_view_from_str("color", &v));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_COLOR, v);
    TEST_ASSERT_TRUE(mz1500_pcg_query_view_from_str("blue", &v));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_BLUE, v);
    TEST_ASSERT_TRUE(mz1500_pcg_query_view_from_str("red", &v));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_RED, v);
    TEST_ASSERT_TRUE(mz1500_pcg_query_view_from_str("green", &v));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GREEN, v);
    TEST_ASSERT_FALSE(mz1500_pcg_query_view_from_str("Color", &v));
    TEST_ASSERT_FALSE(mz1500_pcg_query_view_from_str("", &v));
    TEST_ASSERT_FALSE(mz1500_pcg_query_view_from_str(NULL, &v));
    TEST_ASSERT_FALSE(mz1500_pcg_query_view_from_str("rgb", &v));
    TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_VIEW_GREEN, v, "-- out unchanged on failure");

    en_PCG_VIEW_PALETTE p = PCG_VIEW_PAL_IDENTITY;
    TEST_ASSERT_TRUE(mz1500_pcg_query_palette_from_str("machine", &p));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_PAL_MACHINE, p);
    TEST_ASSERT_TRUE(mz1500_pcg_query_palette_from_str("identity", &p));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_PAL_IDENTITY, p);
    TEST_ASSERT_FALSE(mz1500_pcg_query_palette_from_str("Color", &p));
    TEST_ASSERT_FALSE(mz1500_pcg_query_palette_from_str("", &p));
    TEST_ASSERT_FALSE(mz1500_pcg_query_palette_from_str(NULL, &p));
    TEST_ASSERT_FALSE(mz1500_pcg_query_palette_from_str("rgb", &p));
    TEST_ASSERT_FALSE(mz1500_pcg_query_palette_from_str("Machine", &p));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_PAL_IDENTITY, p);

    en_PCG_SCREEN_LAYERS l = PCG_SCREEN_LAYERS_TEXT;
    TEST_ASSERT_TRUE(mz1500_pcg_query_layers_from_str("all", &l));
    TEST_ASSERT_EQUAL_INT(PCG_SCREEN_LAYERS_ALL, l);
    TEST_ASSERT_TRUE(mz1500_pcg_query_layers_from_str("pcg", &l));
    TEST_ASSERT_EQUAL_INT(PCG_SCREEN_LAYERS_PCG, l);
    TEST_ASSERT_TRUE(mz1500_pcg_query_layers_from_str("text", &l));
    TEST_ASSERT_EQUAL_INT(PCG_SCREEN_LAYERS_TEXT, l);
    TEST_ASSERT_FALSE(mz1500_pcg_query_layers_from_str("Color", &l));
    TEST_ASSERT_FALSE(mz1500_pcg_query_layers_from_str("", &l));
    TEST_ASSERT_FALSE(mz1500_pcg_query_layers_from_str(NULL, &l));
    TEST_ASSERT_FALSE(mz1500_pcg_query_layers_from_str("rgb", &l));
    TEST_ASSERT_EQUAL_INT(PCG_SCREEN_LAYERS_TEXT, l);
}


/* ===== Rozvržení a pravidlo ===== */

static void test_layout(void)
{
    st_PCG_VIEW_LAYOUT l;
    memset(&l, 0x5A, sizeof(l));
    const st_PCG_VIEW_LAYOUT before = l;
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1", &l));
    TEST_ASSERT_EQUAL_UINT(32, l.width);
    TEST_ASSERT_EQUAL_UINT(1, l.nsections);

    st_PCG_VIEW_LAYOUT k = before;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_layout(1, "000:1x1", &k), "-- width 1");
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_layout(32, "000:c64,1,1,1", &k), "-- block wider than the sheet");
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_layout(32, "000:1x1;", &k), "-- trailing separator");
    TEST_ASSERT_FALSE(mz1500_pcg_query_layout(32, NULL, &k));
    TEST_ASSERT_FALSE(mz1500_pcg_query_layout(32, "", &k));
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&before, &k, sizeof(k), "-- out unchanged on failure");

    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1;100:2x2c", &l));
    TEST_ASSERT_EQUAL_UINT(2, l.nsections);
    TEST_ASSERT_EQUAL_UINT(0x100, l.sec[1].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_COLS, l.sec[1].group);
}

static void test_rule_text(void)
{
    st_PCG_VIEW_SECTION s;
    memset(&s, 0, sizeof(s));
    char buf[24];

    s.group = PCG_VIEW_GROUP_NONE;
    TEST_ASSERT_TRUE(mz1500_pcg_query_rule_text(&s, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("1x1", buf);
    s.group = PCG_VIEW_GROUP_2X2_ROWS;
    TEST_ASSERT_TRUE(mz1500_pcg_query_rule_text(&s, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("2x2r", buf);
    s.group = PCG_VIEW_GROUP_2X2_COLS;
    TEST_ASSERT_TRUE(mz1500_pcg_query_rule_text(&s, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("2x2c", buf);
    s.group = PCG_VIEW_GROUP_CUSTOM;
    s.gw = 2, s.gh = 2, s.step_x = 16, s.step_y = 1;
    TEST_ASSERT_TRUE(mz1500_pcg_query_rule_text(&s, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("c2,2,16,1", buf);
    s.gw = 64, s.gh = 32, s.step_x = 1023, s.step_y = 1023;
    TEST_ASSERT_TRUE_MESSAGE(mz1500_pcg_query_rule_text(&s, buf, sizeof(buf)), "-- the longest rule fits 24 bytes");
    TEST_ASSERT_EQUAL_STRING("c64,32,1023,1023", buf);

    s.group = PCG_VIEW_GROUP_NONE;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_rule_text(&s, buf, 3), "-- 3 bytes are too few for 1x1");
    TEST_ASSERT_FALSE(mz1500_pcg_query_rule_text(&s, buf, 0));
}


/** @brief Ověří text úseků rozvržení. */
static void assert_sections(const char *want, const st_PCG_VIEW_LAYOUT *l)
{
    char t[PCG_VIEW_LAYOUT_TEXT_MAX];
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_to_text(l, t, sizeof(t)));
    TEST_ASSERT_EQUAL_STRING(want, t);
}

/** @brief Úsek návrhu pro rozsah kódů: rozsah se ořízne na úsek s first, hranice na first a konci rozsahu. */
static void test_suggest_section(void)
{
    st_PCG_VIEW_LAYOUT l;
    unsigned used = 0, sec = 99;

    /* rozsah přes tři úseky: oříznutí na úsek 000h..03Fh, rozvržení beze změny */
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1;040:2x2r;050:1x1", &l));
    TEST_ASSERT_TRUE(mz1500_pcg_query_suggest_section(&l, 0x000, 0x3FF, &used, &sec));
    TEST_ASSERT_EQUAL_HEX(0x03F, used);
    TEST_ASSERT_EQUAL_UINT(0, sec);
    assert_sections("000:1x1;040:2x2r;050:1x1", &l);

    /* first uvnitř úseku 040h..04Fh: nová hranice na first, konec rozsahu na hranici 050h */
    TEST_ASSERT_TRUE(mz1500_pcg_query_suggest_section(&l, 0x045, 0x3FF, &used, &sec));
    TEST_ASSERT_EQUAL_HEX(0x04F, used);
    TEST_ASSERT_EQUAL_UINT(2, sec);
    assert_sections("000:1x1;040:2x2r;045:2x2r;050:1x1", &l);

    /* rozsah uvnitř jednoho úseku: bez oříznutí, hranice na obou koncích */
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1", &l));
    TEST_ASSERT_TRUE(mz1500_pcg_query_suggest_section(&l, 0x100, 0x1FF, &used, &sec));
    TEST_ASSERT_EQUAL_HEX(0x1FF, used);
    TEST_ASSERT_EQUAL_UINT(1, sec);
    assert_sections("000:1x1;100:1x1;200:1x1", &l);

    /* last přesně na konci úseku: bez oříznutí, nic nového */
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1;040:2x2r;050:1x1", &l));
    TEST_ASSERT_TRUE(mz1500_pcg_query_suggest_section(&l, 0x040, 0x04F, &used, &sec));
    TEST_ASSERT_EQUAL_HEX(0x04F, used);
    TEST_ASSERT_EQUAL_UINT(1, sec);
    assert_sections("000:1x1;040:2x2r;050:1x1", &l);

    /* 16 úseků a nová hranice: false, nic se nemění */
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1;010:1x1;020:1x1;030:1x1;040:1x1;050:1x1;060:1x1;070:1x1;"
                                                 "080:1x1;090:1x1;0A0:1x1;0B0:1x1;0C0:1x1;0D0:1x1;0E0:1x1;0F0:1x1", &l));
    const st_PCG_VIEW_LAYOUT full = l;
    used = 77, sec = 77;
    TEST_ASSERT_FALSE(mz1500_pcg_query_suggest_section(&l, 0x100, 0x1FF, &used, &sec));
    TEST_ASSERT_EQUAL_MEMORY(&full, &l, sizeof(l));
    TEST_ASSERT_EQUAL_UINT(77, used);
    TEST_ASSERT_EQUAL_UINT(77, sec);
    /* stávající hranice stačí: true i při 16 úsecích */
    TEST_ASSERT_TRUE(mz1500_pcg_query_suggest_section(&l, 0x0F0, 0x3FF, &used, &sec));
    TEST_ASSERT_EQUAL_HEX(0x3FF, used);
    TEST_ASSERT_EQUAL_UINT(15, sec);

    /* meze */
    TEST_ASSERT_FALSE(mz1500_pcg_query_suggest_section(&l, 5, 4, &used, &sec));
    TEST_ASSERT_FALSE(mz1500_pcg_query_suggest_section(&l, 0, 0x400, &used, &sec));
    TEST_ASSERT_EQUAL_MEMORY(&full, &l, sizeof(l));
}

/**
 * @brief Celý postup návrhu nad rozsahem přes víc úseků (oříznutí, návrh, použití) dá totéž co
 *        okno nad úsekem: vzestupné úseky, struktura jen z kódů úseku.
 */
static void test_suggest_section_then_apply(void)
{
    /* čtyři objekty 2 x 2 po řádcích (n, n+1 / n+2, n+3): 040h, 044h, 048h, 04Ch */
    static const unsigned objs[4][3] = {{2, 2, 0x40}, {10, 5, 0x44}, {20, 10, 0x48}, {30, 15, 0x4C}};
    for (unsigned k = 0; k < 4; k++) {
        const unsigned x = objs[k][0], y = objs[k][1], n = objs[k][2];
        put_cell(x, y, 0, 0, n, true);
        put_cell(x + 1, y, 0, 0, n + 1, true);
        put_cell(x, y + 1, 0, 0, n + 2, true);
        put_cell(x + 1, y + 1, 0, 0, n + 3, true);
    }
    st_PCG_VIEW_LAYOUT l;
    unsigned used = 0, sec = 0;
    st_PCG_VIEW_SUGGEST sg;

    /* hranice 04Eh dělí poslední objekt: návrh jen z kódů 040h..04Dh, struktura do 04Dh */
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1;04E:1x1", &l));
    TEST_ASSERT_TRUE(mz1500_pcg_query_suggest_section(&l, 0x040, 0x3FF, &used, &sec));
    TEST_ASSERT_EQUAL_HEX(0x04D, used);
    TEST_ASSERT_TRUE(mz1500_pcg_view_suggest_rule(g_st.vram + 0x400, g_st.vram + 0xC00, 0x040, used + 1u, &sg));
    TEST_ASSERT_EQUAL_HEX(0x040, sg.code_min);
    TEST_ASSERT_EQUAL_HEX(0x04D, sg.code_max);
    const unsigned rule_i = mz1500_pcg_view_layout_apply_suggest(&l, sec, &sg, NULL);
    TEST_ASSERT_EQUAL_UINT(1, rule_i);
    assert_sections("000:1x1;040:2x2r;04E:1x1", &l);
    TEST_ASSERT_TRUE(mz1500_pcg_view_layout_valid(&l));

    /* rozsah 000h..3FFh nad úseky 000h, 040h, 050h: úsek 000h..03Fh nemá na obrazovce nic */
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1;040:2x2r;050:1x1", &l));
    TEST_ASSERT_TRUE(mz1500_pcg_query_suggest_section(&l, 0x000, 0x3FF, &used, &sec));
    TEST_ASSERT_FALSE(mz1500_pcg_view_suggest_rule(g_st.vram + 0x400, g_st.vram + 0xC00, 0x000, used + 1u, &sg));
    assert_sections("000:1x1;040:2x2r;050:1x1", &l);
}


/* ===== Arch: obdélník, obrázek, řádky kódů ===== */

static void test_sheet_rect(void)
{
    st_PCG_VIEW_LAYOUT l;
    st_MZ1500_PCG_QUERY_RECT r;
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1", &l));
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));

    TEST_ASSERT_TRUE(mz1500_pcg_query_sheet_rect(&g_arr, 0x000, 0x3FF, &r));
    TEST_ASSERT_EQUAL_UINT(0, r.col);
    TEST_ASSERT_EQUAL_UINT(0, r.row);
    TEST_ASSERT_EQUAL_UINT(32, r.cols);
    TEST_ASSERT_EQUAL_UINT(32, r.rows);

    TEST_ASSERT_TRUE(mz1500_pcg_query_sheet_rect(&g_arr, 0x040, 0x05F, &r));
    TEST_ASSERT_EQUAL_UINT(0, r.col);
    TEST_ASSERT_EQUAL_UINT(2, r.row);
    TEST_ASSERT_EQUAL_UINT(32, r.cols);
    TEST_ASSERT_EQUAL_UINT(1, r.rows);

    TEST_ASSERT_TRUE(mz1500_pcg_query_sheet_rect(&g_arr, 0x041, 0x041, &r));
    TEST_ASSERT_EQUAL_UINT(1, r.col);
    TEST_ASSERT_EQUAL_UINT(2, r.row);
    TEST_ASSERT_EQUAL_UINT(1, r.cols);
    TEST_ASSERT_EQUAL_UINT(1, r.rows);

    const st_MZ1500_PCG_QUERY_RECT keep = r;
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_sheet_rect(&g_arr, 5, 4, &r), "-- first > last");
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_sheet_rect(&g_arr, 0, 0x400, &r), "-- last > 3FFh");
    TEST_ASSERT_EQUAL_MEMORY(&keep, &r, sizeof(r));

    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:2x2r", &l));
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));
    TEST_ASSERT_TRUE(mz1500_pcg_query_sheet_rect(&g_arr, 0x000, 0x002, &r));
    TEST_ASSERT_EQUAL_UINT(0, r.col);
    TEST_ASSERT_EQUAL_UINT(0, r.row);
    TEST_ASSERT_EQUAL_UINT(2, r.cols);
    TEST_ASSERT_EQUAL_UINT(2, r.rows);

    memset(&g_arr, 0, sizeof(g_arr));
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_sheet_rect(&g_arr, 0, 1, &r), "-- empty arrangement");
}

/** @brief Rozvržení 2x2r šířky 32, znaky 000h, 001h, 002h a 003h definované, barvy identita. */
static void sheet_2x2r(uint8_t colors[8][4], st_MZ1500_PCG_QUERY_RECT *r)
{
    st_PCG_VIEW_LAYOUT l;
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:2x2r", &l));
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));
    for (unsigned c = 0; c < 4; c++) {
        for (unsigned y = 0; y < 8; y++) g_st.plane[c % 3][c * 8 + y] = (uint8_t)(0x81u | (y << 2));
    }
    static const uint8_t pal_id[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    mz1500_pcg_view_colors(pal_id, g_st.color_rgb, PCG_VIEW_COLOR, PCG_VIEW_PAL_IDENTITY, colors);
    TEST_ASSERT_TRUE(mz1500_pcg_query_sheet_rect(&g_arr, 0x000, 0x002, r));
}

static void test_sheet_compose_range(void)
{
    uint8_t colors[8][4];
    st_MZ1500_PCG_QUERY_RECT r;
    sheet_2x2r(colors, &r);

    for (int transparent = 0; transparent < 2; transparent++) {
        memset(g_img, 0xAA, sizeof(g_img));
        memset(g_ref, 0x55, sizeof(g_ref));
        TEST_ASSERT_TRUE(mz1500_pcg_query_sheet_compose(PLANES, &g_arr, &r, 0x000, 0x002, PCG_VIEW_COLOR, colors, 1, false,
                                                        transparent != 0, g_img));
        TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose(PLANES, &g_arr, 0, 0, 2, 2, PCG_VIEW_COLOR, colors, 1, false,
                                                        transparent != 0, g_ref));
        /* pozice (0, 0) a (1, 0) a (0, 1) jako export okna, pozice (1, 1) (kód 003h) prázdné místo */
        for (unsigned y = 0; y < 16; y++) {
            for (unsigned x = 0; x < 16; x++) {
                const size_t o = ((size_t)y * 16u + x) * 4u;
                if (x >= 8 && y >= 8) {
                    assert_px(g_img, 16, x, y, 0, 0, 0, transparent ? 0 : 255);
                } else {
                    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_ref[o], &g_img[o], 4);
                }
            }
        }
        /* kontrola, že znak 003h na pozici (1, 1) je opravdu definovaný: export ho kreslí */
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xFF, g_ref[((8u * 16u) + 8u) * 4u + 3u], "-- the export draws code 003h");
    }

    /* s mřížkou: 17 x 17, čáry mřížky zůstanou i vedle vyprázdněné pozice */
    memset(g_img, 0xAA, sizeof(g_img));
    TEST_ASSERT_TRUE(mz1500_pcg_query_sheet_compose(PLANES, &g_arr, &r, 0x000, 0x002, PCG_VIEW_COLOR, colors, 1, true, true, g_img));
    const uint8_t gr = (uint8_t)(PCG_VIEW_EXPORT_GRID_RGB >> 16), gg = (uint8_t)(PCG_VIEW_EXPORT_GRID_RGB >> 8),
                  gb = (uint8_t)PCG_VIEW_EXPORT_GRID_RGB;
    assert_px(g_img, 17, 8, 12, gr, gg, gb, 255);   /* svislá čára vlevo od pozice (1, 1) */
    assert_px(g_img, 17, 12, 8, gr, gg, gb, 255);   /* vodorovná čára nad pozicí (1, 1) */
    assert_px(g_img, 17, 9, 9, 0, 0, 0, 0);         /* plocha pozice (1, 1) */
    assert_px(g_img, 17, 16, 16, 0, 0, 0, 0);
    /* neplatné zvětšení */
    TEST_ASSERT_FALSE(mz1500_pcg_query_sheet_compose(PLANES, &g_arr, &r, 0x000, 0x002, PCG_VIEW_COLOR, colors, 9, false, false, g_img));
}

static void test_code_row(void)
{
    uint8_t colors[8][4];
    st_MZ1500_PCG_QUERY_RECT r;
    sheet_2x2r(colors, &r);
    char buf[64];
    TEST_ASSERT_EQUAL_size_t(7, mz1500_pcg_query_code_row(&g_arr, &r, 0, 0x000, 0x002, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("000 001", buf);
    TEST_ASSERT_EQUAL_size_t(7, mz1500_pcg_query_code_row(&g_arr, &r, 1, 0x000, 0x002, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("002 ---", buf);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(7, mz1500_pcg_query_code_row(&g_arr, &r, 1, 0x000, 0x002, NULL, 0), "-- size 0 gives the length");
    TEST_ASSERT_EQUAL_size_t(7, mz1500_pcg_query_code_row(&g_arr, &r, 0, 0x000, 0x002, buf, 4));
    TEST_ASSERT_EQUAL_STRING_MESSAGE("000", buf, "-- truncated and terminated");
    TEST_ASSERT_EQUAL_size_t(0, mz1500_pcg_query_code_row(&g_arr, &r, 2, 0x000, 0x002, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("", buf);

    /* šířka 32, 1x1: 010h až 01Fh leží v řádku 0 od sloupce 16 */
    st_PCG_VIEW_LAYOUT l;
    TEST_ASSERT_TRUE(mz1500_pcg_query_layout(32, "000:1x1", &l));
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));
    TEST_ASSERT_TRUE(mz1500_pcg_query_sheet_rect(&g_arr, 0x010, 0x01F, &r));
    TEST_ASSERT_EQUAL_UINT(16, r.col);
    TEST_ASSERT_EQUAL_size_t(63, mz1500_pcg_query_code_row(&g_arr, &r, 0, 0x010, 0x01F, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("010 011 012 013 014 015 016 017 018 019 01A 01B 01C 01D 01E 01F", buf);
}


/* ===== Znak jako text ===== */

static void test_char_text(void)
{
    put_char(0x4C, k_char4c);
    char b[17], r[17], g[17];
    mz1500_pcg_query_char_hex(PLANES, 0x4C, b, r, g);
    TEST_ASSERT_EQUAL_STRING("0000181800000000", b);
    TEST_ASSERT_EQUAL_STRING("3C7EFFFFFFFFDB91", r);
    TEST_ASSERT_EQUAL_STRING("0000242400000000", g);

    char px[8][9];
    mz1500_pcg_query_char_pixels(PLANES, 0x4C, px);
    /* červená = index 2, modrá + 1, zelená + 4, bit 7 = levý bod */
    TEST_ASSERT_EQUAL_STRING("00222200", px[0]);  /* červená 3Ch */
    TEST_ASSERT_EQUAL_STRING("02222220", px[1]);  /* červená 7Eh */
    TEST_ASSERT_EQUAL_STRING("22633622", px[2]);  /* červená FFh, modrá 18h, zelená 24h */
    TEST_ASSERT_EQUAL_STRING("22633622", px[3]);
    TEST_ASSERT_EQUAL_STRING("22222222", px[4]);
    TEST_ASSERT_EQUAL_STRING("22222222", px[5]);
    TEST_ASSERT_EQUAL_STRING("22022022", px[6]);  /* červená DBh */
    TEST_ASSERT_EQUAL_STRING("20020002", px[7]);  /* červená 91h */

    /* vyšší bity kódu se odříznou: 44Ch = 04Ch */
    mz1500_pcg_query_char_hex(PLANES, 0x44C, b, r, g);
    TEST_ASSERT_EQUAL_STRING("3C7EFFFFFFFFDB91", r);
}

static void test_char_from_text(void)
{
    put_char(0x4C, k_char4c);
    char px[8][9];
    mz1500_pcg_query_char_pixels(PLANES, 0x4C, px);
    const char *rows[8];
    for (unsigned i = 0; i < 8; i++) rows[i] = px[i];
    uint8_t out[MZ1500_PCG_QUERY_CHAR_BYTES];
    memset(out, 0xEE, sizeof(out));
    TEST_ASSERT_TRUE(mz1500_pcg_query_char_from_pixels(rows, out));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_char4c, out, 24);

    memset(out, 0xEE, sizeof(out));
    TEST_ASSERT_TRUE(mz1500_pcg_query_char_from_hex("0000181800000000", "3c7effffffffdb91", "0000242400000000", out));
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(k_char4c, out, 24, "-- lower case hex accepted");

    uint8_t keep[MZ1500_PCG_QUERY_CHAR_BYTES];
    memset(out, 0x77, sizeof(out));
    memcpy(keep, out, sizeof(out));
    const char *bad8[8] = {"00222200", "02222220", "22633622", "22633622", "22222222", "22222228", "22022022", "20020002"};
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_char_from_pixels(bad8, out), "-- digit 8");
    const char *short7[8] = {"00222200", "02222220", "22633622", "2263362", "22222222", "22222222", "22022022", "20020002"};
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_char_from_pixels(short7, out), "-- row of 7 characters");
    const char *long9[8] = {"00222200", "02222220", "22633622", "226336220", "22222222", "22222222", "22022022", "20020002"};
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_char_from_pixels(long9, out), "-- row of 9 characters");
    const char *nullrow[8] = {"00222200", NULL, "22633622", "22633622", "22222222", "22222222", "22022022", "20020002"};
    TEST_ASSERT_FALSE(mz1500_pcg_query_char_from_pixels(nullrow, out));
    TEST_ASSERT_FALSE(mz1500_pcg_query_char_from_pixels(NULL, out));
    TEST_ASSERT_FALSE_MESSAGE(mz1500_pcg_query_char_from_hex("000018180000000", "3C7EFFFFFFFFDB91", "0000242400000000", out),
                              "-- 15 hex digits");
    TEST_ASSERT_FALSE(mz1500_pcg_query_char_from_hex("0000181800000000", "3C7EFFFFFFFFDB9G", "0000242400000000", out));
    TEST_ASSERT_FALSE(mz1500_pcg_query_char_from_hex("0000181800000000", "3C7EFFFFFFFFDB91", "00002424000000001", out));
    TEST_ASSERT_FALSE(mz1500_pcg_query_char_from_hex(NULL, "3C7EFFFFFFFFDB91", "0000242400000000", out));
    TEST_ASSERT_FALSE(mz1500_pcg_query_char_from_hex("0000181800000000", NULL, "0000242400000000", out));
    TEST_ASSERT_FALSE(mz1500_pcg_query_char_from_hex("0000181800000000", "3C7EFFFFFFFFDB91", NULL, out));
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(keep, out, 24, "-- out unchanged on failure");
}


/* ===== Mapa obrazovky ===== */

static void test_screen_row(void)
{
    put_cell(0, 0, 0x00, 0x70, 0x04C, true);
    put_cell(1, 0, 0x43, 0x07, 0x012, false);
    put_cell(2, 0, 0x00, 0xF0, 0x119, true);
    st_PCG_SCREEN_SRC src;
    mz1500_pcg_query_screen_src(&g_st, &src);
    char buf[MZ1500_PCG_QUERY_ROW_TEXT_MAX];

    TEST_ASSERT_EQUAL_size_t(11, mz1500_pcg_query_screen_row(&src, MZ1500_PCG_QUERY_GRID_PCG, 0, 0, 3, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("04C --- 119", buf);
    TEST_ASSERT_EQUAL_size_t(8, mz1500_pcg_query_screen_row(&src, MZ1500_PCG_QUERY_GRID_TEXT, 0, 0, 3, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("00 43 00", buf);
    TEST_ASSERT_EQUAL_size_t(8, mz1500_pcg_query_screen_row(&src, MZ1500_PCG_QUERY_GRID_ATTR, 0, 0, 3, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("70 07 F0", buf);
    TEST_ASSERT_EQUAL_size_t(0, mz1500_pcg_query_screen_row(&src, MZ1500_PCG_QUERY_GRID_PCG, 25, 0, 3, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("", buf);
    TEST_ASSERT_EQUAL_size_t(0, mz1500_pcg_query_screen_row(&src, MZ1500_PCG_QUERY_GRID_PCG, 0, 39, 2, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_size_t(0, mz1500_pcg_query_screen_row(&src, MZ1500_PCG_QUERY_GRID_PCG, 0, 0, 0, buf, sizeof(buf)));

    /* celý řádek se vejde do MZ1500_PCG_QUERY_ROW_TEXT_MAX */
    TEST_ASSERT_EQUAL_size_t(159, mz1500_pcg_query_screen_row(&src, MZ1500_PCG_QUERY_GRID_PCG, 0, 0, 40, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_size_t(119, mz1500_pcg_query_screen_row(&src, MZ1500_PCG_QUERY_GRID_TEXT, 24, 0, 40, buf, sizeof(buf)));
    /* sloupce 1 a 2 */
    mz1500_pcg_query_screen_row(&src, MZ1500_PCG_QUERY_GRID_PCG, 0, 1, 2, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("--- 119", buf);
}

/** @brief Obrazovka pro obraz mapy: text a buňky PCG s indexy 0 až 7, paleta posunutá o 1. */
static void screen_fixture(void)
{
    for (unsigned k = 0; k < 8; k++) {
        memset(&g_st.plane[0][(0x10 + k) * 8], (k & 1) ? 0xFF : 0x00, 8);
        memset(&g_st.plane[1][(0x10 + k) * 8], (k & 2) ? 0xFF : 0x00, 8);
        memset(&g_st.plane[2][(0x10 + k) * 8], (k & 4) ? 0xFF : 0x00, 8);
    }
    put_char(0x4C, k_char4c);
    for (unsigned c = 0; c < 8; c++) put_cell(c, 0, CH_LEFT, (uint8_t)(0x60 | c), 0x10 + c, true);
    put_cell(8, 2, CH_FULL, 0x35, 0x04C, true);
    put_cell(9, 2, CH_LEFT, 0x21, 0x04C, false);
    put_cell(10, 2, 0x00, 0x07, 0x04C, true);
    for (unsigned i = 0; i < 8; i++) g_st.palette[i] = (uint8_t)((i + 1) & 7);
    g_st.dmd = 0x01;
}

static void test_screen_rgba(void)
{
    screen_fixture();
    st_PCG_SCREEN_SRC src;
    mz1500_pcg_query_screen_src(&g_st, &src);

    /* celá obrazovka, zvětšení 1, vrstvy All, paleta stroje = render + to_rgba */
    const st_MZ1500_PCG_QUERY_RECT full = {0, 0, 40, 25};
    TEST_ASSERT_TRUE(mz1500_pcg_query_screen_rgba(&src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_st.color_rgb, &full, 1, false, &g_work, g_img));
    mz1500_pcg_screen_render(&src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_map);
    mz1500_pcg_screen_to_rgba((const uint8_t(*)[MZ1500_SCREEN_W])g_map, g_st.color_rgb, g_ref, 320u * 4u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(g_ref, g_img, 320u * 200u * 4u);
    /* pracovní paměť volajícího nese složenou mapu celé obrazovky a její RGBA */
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(&g_map[0][0], &g_work.map[0][0], MZ1500_SCREEN_W * MZ1500_SCREEN_H,
                                         "-- the caller's work map holds the full screen map");
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(g_ref, g_work.rgba, 320u * 200u * 4u,
                                         "-- the caller's work RGBA holds mz1500_pcg_screen_to_rgba() of the map");

    /* obdélník (8, 2, 1, 1), zvětšení 2: 16 x 16, bod (x, y) = bod (64 + x / 2, 16 + y / 2) plné mapy */
    const st_MZ1500_PCG_QUERY_RECT one = {8, 2, 1, 1};
    memset(g_img, 0xAA, sizeof(g_img));
    TEST_ASSERT_TRUE(mz1500_pcg_query_screen_rgba(&src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_st.color_rgb, &one, 2, false, &g_work, g_img));
    for (unsigned y = 0; y < 16; y++) {
        for (unsigned x = 0; x < 16; x++) {
            TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_ref[((16u + y / 2u) * 320u + 64u + x / 2u) * 4u], &g_img[(y * 16u + x) * 4u], 4);
        }
    }
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xAA, g_img[16u * 16u * 4u], "-- nothing written past the image");

    /* vrstva PCG s průhledností: alfa 0 tam, kde mapa nemá barvu */
    TEST_ASSERT_TRUE(mz1500_pcg_query_screen_rgba(&src, PCG_SCREEN_LAYERS_PCG, PCG_VIEW_PAL_MACHINE, g_st.color_rgb, &full, 1, true, &g_work, g_img));
    mz1500_pcg_screen_render(&src, PCG_SCREEN_LAYERS_PCG, PCG_VIEW_PAL_MACHINE, g_map);
    unsigned transparent = 0;
    for (unsigned y = 0; y < 200; y++) {
        for (unsigned x = 0; x < 320; x++) {
            const uint8_t a = g_img[(y * 320u + x) * 4u + 3u];
            if (g_map[y][x] == PCG_SCREEN_TRANSPARENT) {
                TEST_ASSERT_EQUAL_HEX8(0, a);
                transparent++;
            } else {
                TEST_ASSERT_EQUAL_HEX8(0xFF, a);
            }
        }
    }
    TEST_ASSERT_TRUE(transparent > 0 && transparent < 64000u);
    /* bez průhlednosti: neprůhledná černá */
    TEST_ASSERT_TRUE(mz1500_pcg_query_screen_rgba(&src, PCG_SCREEN_LAYERS_PCG, PCG_VIEW_PAL_MACHINE, g_st.color_rgb, &full, 1, false, &g_work, g_img));
    assert_px(g_img, 320, 319, 199, 0, 0, 0, 255);

    /* meze */
    memset(g_img, 0xAA, 16);
    memset(&g_work, 0xAA, sizeof(g_work));
    TEST_ASSERT_FALSE(mz1500_pcg_query_screen_rgba(&src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_st.color_rgb, &full, 9, false, &g_work, g_img));
    const st_MZ1500_PCG_QUERY_RECT over = {39, 0, 2, 1};
    TEST_ASSERT_FALSE(mz1500_pcg_query_screen_rgba(&src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_st.color_rgb, &over, 1, false, &g_work, g_img));
    const st_MZ1500_PCG_QUERY_RECT empty = {0, 0, 0, 1};
    TEST_ASSERT_FALSE(mz1500_pcg_query_screen_rgba(&src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_st.color_rgb, &empty, 1, false, &g_work, g_img));
    TEST_ASSERT_FALSE(mz1500_pcg_query_screen_rgba(&src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_st.color_rgb, &full, 0, false, &g_work, g_img));
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xAA, g_img[0], "-- nothing written on failure");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xAA, g_work.map[0][0], "-- the work map is not touched on failure");
    TEST_ASSERT_EQUAL_HEX8(0xAA, g_work.map[MZ1500_SCREEN_H - 1][MZ1500_SCREEN_W - 1]);
    TEST_ASSERT_EQUAL_HEX8(0xAA, g_work.rgba[0]);
    TEST_ASSERT_EQUAL_HEX8(0xAA, g_work.rgba[sizeof(g_work.rgba) - 1u]);
}

/** @brief Kódy PCG buněk: kód z 0D400h a bitů 7, 6 na 0DC00h, -1 bez bitu 3; totéž co mz1500_pcg_screen_cell(). */
static void test_cell_codes(void)
{
    put_cell(0, 0, 0x00, 0x70, 0x04C, true);
    put_cell(1, 0, 0x43, 0x07, 0x012, false);
    put_cell(2, 0, 0x00, 0xF0, 0x119, true);
    put_cell(39, 24, 0x00, 0x00, 0x3FF, true);
    g_st.vram[0xC00 + 3] = 0xC8;   /* bity 9, 8 = 11b, povoleno, dolní bajt 0 */
    st_PCG_SCREEN_SRC src;
    mz1500_pcg_query_screen_src(&g_st, &src);
    int code[MZ1500_PCG_SCREEN_CELLS];
    memset(code, 0x55, sizeof(code));
    mz1500_pcg_query_cell_codes(&src, code);
    TEST_ASSERT_EQUAL_INT(0x04C, code[0]);
    TEST_ASSERT_EQUAL_INT(-1, code[1]);
    TEST_ASSERT_EQUAL_INT(0x119, code[2]);
    TEST_ASSERT_EQUAL_INT(0x300, code[3]);
    TEST_ASSERT_EQUAL_INT(-1, code[4]);
    TEST_ASSERT_EQUAL_INT(0x3FF, code[999]);
    for (unsigned i = 0; i < MZ1500_PCG_SCREEN_CELLS; i++) {
        st_PCG_SCREEN_CELL ce;
        TEST_ASSERT_TRUE(mz1500_pcg_screen_cell(&src, i, &ce));
        TEST_ASSERT_EQUAL_INT(ce.pcg_enabled ? (int)ce.pcg_code : -1, code[i]);
    }
}

static void test_screen_src(void)
{
    st_PCG_SCREEN_SRC src;
    g_st.dmd = 0x03;
    mz1500_pcg_query_screen_src(&g_st, &src);
    TEST_ASSERT_EQUAL_PTR(g_st.vram, src.vram_text);
    TEST_ASSERT_EQUAL_PTR(g_st.vram + 0x400, src.vram_code);
    TEST_ASSERT_EQUAL_PTR(g_st.vram + 0x800, src.vram_attr);
    TEST_ASSERT_EQUAL_PTR(g_st.vram + 0xC00, src.vram_hi);
    TEST_ASSERT_EQUAL_PTR(g_st.cgrom, src.cgrom);
    TEST_ASSERT_EQUAL_PTR(g_st.palette, src.palette);
    TEST_ASSERT_EQUAL_PTR(g_st.plane, src.plane);
    TEST_ASSERT_EQUAL_HEX8(0x03, src.dmd);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_options_from_str);
    RUN_TEST(test_layout);
    RUN_TEST(test_rule_text);
    RUN_TEST(test_suggest_section);
    RUN_TEST(test_suggest_section_then_apply);
    RUN_TEST(test_sheet_rect);
    RUN_TEST(test_sheet_compose_range);
    RUN_TEST(test_code_row);
    RUN_TEST(test_char_text);
    RUN_TEST(test_char_from_text);
    RUN_TEST(test_screen_row);
    RUN_TEST(test_screen_rgba);
    RUN_TEST(test_cell_codes);
    RUN_TEST(test_screen_src);
    return UNITY_END();
}
