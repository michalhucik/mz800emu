/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_pcg1500_sprite.c
 * @brief Testy čistého modulu spritů PCG MZ-1500 (mz1500_pcg_sprite.c).
 *
 * Pokrytí:
 *  - založení spritu a meze (rozměr, jméno: prázdné, 32 bajtů, řídicí znak, UTF-8);
 *  - změna rozměru, nastavení buňky, jedinečné kódy;
 *  - sejmutí z obrazovky (bit 3 PCGHI, bity 9 a 8 kódu, obdélník přes okraj) a z archu
 *    (rozvržení 2 x 2 po řádcích, prázdná místa);
 *  - obraz spritu a export PNG (rozměr, mřížka, průhlednost prázdné buňky);
 *  - návěští ASM a textový export ve třech tvarech (celý text proti literálu, mapa buněk,
 *    zápis bajtů 9Fh a 0A0h, délka při malém bufferu).
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH. Hodnoty jsou spočítané ručně
 * a zapsané jako literály.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.h"


/* ===== Fixture ===== */

/** @brief Roviny (modrá, červená, zelená). */
static uint8_t g_plane[3][MZ1500_PCG_PLANE_SIZE];
/** @brief VRAM 0D400h (dolních 8 bitů kódu PCG). */
static uint8_t g_vcode[1024];
/** @brief VRAM 0DC00h (PCGHI). */
static uint8_t g_vhi[1024];
/** @brief Sestavené rozvržení archu (velká struktura, proto statická). */
static st_PCG_VIEW_ARRANGE g_arr;
/** @brief Výstup textového exportu. */
static char g_text[8192];
/** @brief Buffer obrazu. */
static uint8_t g_img[64 * 64 * 4];

/** @brief Bajty znaku 04Ch z příkladu exportu: modrá, červená, zelená. */
static const uint8_t k_4c[3][8] = {
    {0x00, 0x00, 0x18, 0x18, 0x00, 0x00, 0x00, 0x00},
    {0x3C, 0x7E, 0xFF, 0xFF, 0xFF, 0xFF, 0xDB, 0x91},
    {0x00, 0x00, 0x24, 0x24, 0x00, 0x00, 0x00, 0x00},
};

void setUp(void)
{
    memset(g_plane, 0, sizeof(g_plane));
    memset(g_vcode, 0, sizeof(g_vcode));
    memset(g_vhi, 0, sizeof(g_vhi));
    memset(g_text, 0xAA, sizeof(g_text));
    memset(g_img, 0xAA, sizeof(g_img));
    for (int p = 0; p < 3; p++) memcpy(&g_plane[p][0x4C * 8], k_4c[p], 8);
}

void tearDown(void)
{
}

/** @brief Roviny jako parametr modulu. */
#define PLANES ((const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane)


/* ===== 1. založení, meze, jméno ===== */

static void test_init_and_limits(void)
{
    st_PCG_SPRITE s;
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&s, "hero", 2, 3));
    TEST_ASSERT_EQUAL_STRING("hero", s.name);
    TEST_ASSERT_EQUAL_UINT(2, s.w);
    TEST_ASSERT_EQUAL_UINT(3, s.h);
    for (unsigned y = 0; y < PCG_SPRITE_H_MAX; y++)
        for (unsigned x = 0; x < PCG_SPRITE_W_MAX; x++) TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s.cell[y][x]);
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&s, "x", 40, 25));

    st_PCG_SPRITE before = s;
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_init(&s, "a", 41, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_init(&s, "a", 1, 26));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_init(&s, "a", 0, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_init(&s, "", 1, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_init(&s, "abcdefghijklmnopqrstuvwxyz012345", 1, 1)); /* 32 bajtů */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_init(&s, "a\tb", 1, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_init(&s, NULL, 1, 1));
    TEST_ASSERT_EQUAL_MEMORY(&before, &s, sizeof(s));

    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("abcdefghijklmnopqrstuvwxyz01234")); /* 31 bajtů */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("\xC4\x9B\xC5\xA1\xC4\x8D"));       /* ěšč */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("a\x7F"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xC4"));                           /* useknutý znak UTF-8 */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\x9B"));                           /* osamělý pokračovací bajt */
}

/**
 * @brief Jméno spritu: UTF-8 přísně podle RFC 3629 (meze tvarů, surrogáty, nejvyšší bod, řídicí znaky C1).
 *
 * Literály jsou rozdělené tam, kde by za escape \\x následovala hexadecimální číslice.
 */
static void test_name_utf8_strict(void)
{
    /* hraniční platné tvary */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("\xC2\xA0"));          /* U+00A0, první bod za C1 */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("\xDF\xBF"));          /* U+07FF */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("\xE0\xA0\x80"));      /* U+0800, nejmenší trojbajtový */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("\xED\x9F\xBF"));      /* U+D7FF, těsně pod surrogáty */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("\xEE\x80\x80"));      /* U+E000, těsně nad surrogáty */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("\xEF\xBF\xBD"));      /* U+FFFD */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("\xF0\x90\x80\x80"));  /* U+10000, nejmenší čtyřbajtový */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_name_valid("\xF4\x8F\xBF\xBF"));  /* U+10FFFF, nejvyšší bod */

    /* přeplněné (overlong) tvary */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xC0\x80"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xC1\xBF"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xE0\x80\x80"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xE0\x9F\xBF"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xF0\x80\x80\x80"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xF0\x8F\xBF\xBF"));
    /* surrogáty U+D800 až U+DFFF */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xED\xA0\x80"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xED\xBF\xBF"));
    /* nad U+10FFFF a vedoucí bajty F5h až FFh */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xF4\x90\x80\x80"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xF4\xBF\xBF\xBF"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xF5\x80\x80\x80"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xF7\xBF\xBF\xBF"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xF8\x88\x80\x80\x80"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xFF"));
    /* řídicí znaky C1 U+0080 až U+009F */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xC2\x80"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("a\xC2\x85" "b"));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xC2\x9F"));
    /* krátká sekvence uprostřed jména */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_name_valid("\xE0\xA0" "a"));
}

static void test_resize_keeps_top_left(void)
{
    st_PCG_SPRITE s;
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&s, "s", 2, 2));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 0, 0, 1));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 1, 0, 2));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 0, 1, 3));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 1, 1, 4));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_resize(&s, 3, 1));
    TEST_ASSERT_EQUAL_UINT(3, s.w);
    TEST_ASSERT_EQUAL_UINT(1, s.h);
    TEST_ASSERT_EQUAL_INT16(1, s.cell[0][0]);
    TEST_ASSERT_EQUAL_INT16(2, s.cell[0][1]);
    TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s.cell[0][2]);
    TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s.cell[1][0]);
    TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s.cell[1][1]);
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_resize(&s, 0, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_resize(&s, 41, 1));
    TEST_ASSERT_EQUAL_UINT(3, s.w);
}

static void test_set_cell_and_chars(void)
{
    st_PCG_SPRITE s;
    uint16_t out[PCG_SPRITE_W_MAX * PCG_SPRITE_H_MAX];
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&s, "s", 2, 2));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_sprite_chars(&s, out));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 0, 0, 5));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 1, 0, 5));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 1, 1, 7));
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_sprite_chars(&s, out));
    TEST_ASSERT_EQUAL_UINT16(5, out[0]);
    TEST_ASSERT_EQUAL_UINT16(7, out[1]);

    TEST_ASSERT_FALSE(mz1500_pcg_sprite_set_cell(&s, 2, 0, 1));    /* mimo šířku */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_set_cell(&s, 0, 2, 1));    /* mimo výšku */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_set_cell(&s, 0, 0, 1024));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_set_cell(&s, 0, 0, -2));
    TEST_ASSERT_EQUAL_INT16(5, s.cell[0][0]);
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 0, 0, PCG_SPRITE_EMPTY));
    TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s.cell[0][0]);
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 0, 0, 0x3FF));
}


/* ===== 2. sejmutí z obrazovky a z archu ===== */

static void test_grab_screen(void)
{
    st_PCG_SPRITE s;
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&s, "grab", 1, 1));
    g_vcode[2 * 40 + 8] = 0x12;
    g_vhi[2 * 40 + 8] = 0x08;         /* (8, 2): PCG 12h */
    g_vcode[2 * 40 + 9] = 0x34;       /* (9, 2): kód bez povolení */
    g_vhi[2 * 40 + 9] = 0x40;
    g_vcode[3 * 40 + 8] = 0xFF;
    g_vhi[3 * 40 + 8] = 0xC8;         /* (8, 3): 3FFh */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_grab_screen(&s, g_vcode, g_vhi, 8, 2, 2, 1));
    TEST_ASSERT_EQUAL_STRING("grab", s.name);
    TEST_ASSERT_EQUAL_UINT(2, s.w);
    TEST_ASSERT_EQUAL_UINT(1, s.h);
    TEST_ASSERT_EQUAL_INT16(0x12, s.cell[0][0]);
    TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s.cell[0][1]);
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_grab_screen(&s, g_vcode, g_vhi, 8, 3, 1, 1));
    TEST_ASSERT_EQUAL_INT16(0x3FF, s.cell[0][0]);

    st_PCG_SPRITE before = s;
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_grab_screen(&s, g_vcode, g_vhi, 39, 0, 2, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_grab_screen(&s, g_vcode, g_vhi, 0, 24, 1, 2));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_grab_screen(&s, g_vcode, g_vhi, 0, 0, 0, 1));
    TEST_ASSERT_EQUAL_MEMORY(&before, &s, sizeof(s));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_grab_screen(&s, g_vcode, g_vhi, 0, 0, 40, 25));
}

static void test_from_sheet(void)
{
    st_PCG_SPRITE s;
    st_PCG_VIEW_LAYOUT l;
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&s, "sheet", 1, 1));
    mz1500_pcg_view_layout_simple(&l, 32, PCG_VIEW_GROUP_2X2_ROWS);
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_from_sheet(&s, &g_arr, 0, 0, 2, 2));
    TEST_ASSERT_EQUAL_INT16(0x000, s.cell[0][0]);
    TEST_ASSERT_EQUAL_INT16(0x001, s.cell[0][1]);
    TEST_ASSERT_EQUAL_INT16(0x002, s.cell[1][0]);
    TEST_ASSERT_EQUAL_INT16(0x003, s.cell[1][1]);
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_from_sheet(&s, &g_arr, 31, 0, 2, 1)); /* přes pravý okraj */
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_from_sheet(&s, NULL, 0, 0, 1, 1));

    /* šířka 33: 16 bloků na řadu, sloupec 32 je prázdné místo; blok 15 = 60 až 63 */
    mz1500_pcg_view_layout_simple(&l, 33, PCG_VIEW_GROUP_2X2_ROWS);
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_from_sheet(&s, &g_arr, 31, 0, 2, 2));
    TEST_ASSERT_EQUAL_INT16(61, s.cell[0][0]);
    TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s.cell[0][1]);
    TEST_ASSERT_EQUAL_INT16(63, s.cell[1][0]);
    TEST_ASSERT_EQUAL_INT16(PCG_SPRITE_EMPTY, s.cell[1][1]);
}


/* ===== 3. obraz a export PNG ===== */

/** @brief Ověří čtyři bajty RGBA. */
static void assert_rgba(const uint8_t *p, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    TEST_ASSERT_EQUAL_HEX8(r, p[0]);
    TEST_ASSERT_EQUAL_HEX8(g, p[1]);
    TEST_ASSERT_EQUAL_HEX8(b, p[2]);
    TEST_ASSERT_EQUAL_HEX8(a, p[3]);
}

/** @brief Barvy indexů: index i = R 10h + i, G 20h + i, B 30h + i, index 0 průhledný. */
static void dist_colors(uint8_t colors[8][4])
{
    for (unsigned i = 0; i < 8; i++) {
        colors[i][0] = (uint8_t)(0x10 + i);
        colors[i][1] = (uint8_t)(0x20 + i);
        colors[i][2] = (uint8_t)(0x30 + i);
        colors[i][3] = i ? 0xFF : 0x00;
    }
    colors[0][0] = colors[0][1] = colors[0][2] = 0;
}

static void test_render_and_export_compose(void)
{
    uint8_t colors[8][4];
    dist_colors(colors);
    st_PCG_SPRITE s;
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&s, "s", 2, 1));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 0, 0, 0x10));
    g_plane[0][0x10 * 8 + 0] = 0x80;  /* znak 10h, bod (0, 0): index 1 */

    mz1500_pcg_sprite_render(PLANES, &s, PCG_VIEW_COLOR, colors, g_img, 16 * 4);
    assert_rgba(&g_img[0], 0x11, 0x21, 0x31, 0xFF);
    assert_rgba(&g_img[1 * 4], 0, 0, 0, 0);            /* index 0 */
    assert_rgba(&g_img[8 * 4], 0, 0, 0, 0);            /* prázdná buňka */
    assert_rgba(&g_img[(7 * 16 + 15) * 4], 0, 0, 0, 0);

    unsigned w = 0, h = 0;
    mz1500_pcg_sprite_export_size(&s, 2, true, &w, &h);
    TEST_ASSERT_EQUAL_UINT(33, w);   /* 2 * 8 * 2 + 1 */
    TEST_ASSERT_EQUAL_UINT(16, h);
    mz1500_pcg_sprite_export_size(&s, 1, false, &w, &h);
    TEST_ASSERT_EQUAL_UINT(16, w);
    TEST_ASSERT_EQUAL_UINT(8, h);

    TEST_ASSERT_TRUE(mz1500_pcg_sprite_export_compose(PLANES, &s, PCG_VIEW_COLOR, colors, 2, true, true, g_img));
    assert_rgba(&g_img[0], 0x11, 0x21, 0x31, 0xFF);
    assert_rgba(&g_img[(1 * 33 + 1) * 4], 0x11, 0x21, 0x31, 0xFF); /* týž bod, scale 2 */
    assert_rgba(&g_img[2 * 4], 0, 0, 0, 0);                        /* index 0, průhlednost */
    assert_rgba(&g_img[16 * 4], 0x36, 0x3A, 0x3F, 0xFF);           /* čára mřížky */
    assert_rgba(&g_img[20 * 4], 0, 0, 0, 0);                       /* prázdná buňka průhledná */

    TEST_ASSERT_TRUE(mz1500_pcg_sprite_export_compose(PLANES, &s, PCG_VIEW_COLOR, colors, 1, false, false, g_img));
    assert_rgba(&g_img[9 * 4], 0, 0, 0, 0xFF);                     /* prázdná buňka černá */
    assert_rgba(&g_img[1 * 4], 0, 0, 0, 0xFF);                     /* index 0 černá */

    TEST_ASSERT_FALSE(mz1500_pcg_sprite_export_compose(PLANES, &s, PCG_VIEW_COLOR, colors, 0, false, false, g_img));
    TEST_ASSERT_FALSE(mz1500_pcg_sprite_export_compose(PLANES, &s, PCG_VIEW_COLOR, colors, 9, false, false, g_img));
}


/* ===== 4. návěští a textový export ===== */

static void test_asm_label(void)
{
    char out[64];
    mz1500_pcg_asm_label("hero", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("hero", out);
    mz1500_pcg_asm_label("3d hero", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("pcg_3d_hero", out);
    mz1500_pcg_asm_label("\xC4\x9B\xC5\xA1\xC4\x8D", out, sizeof(out)); /* ěšč: tři znaky */
    TEST_ASSERT_EQUAL_STRING("pcg____", out);
    mz1500_pcg_asm_label("", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("pcg_", out);
    mz1500_pcg_asm_label("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdef", out, sizeof(out)); /* 32 znaků */
    TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNOPQRSTUVWXYZabcde", out);
    mz1500_pcg_asm_label("_x", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("pcg__x", out);
    mz1500_pcg_asm_label("pcg_3d_hero", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("pcg_3d_hero", out);
    mz1500_pcg_asm_label("hero", out, 3);
    TEST_ASSERT_EQUAL_STRING("he", out);
}

/** @brief Hlavička ASM pro N znaků (N > 1). */
#define HDR(n) \
    "; PCG characters for Sharp MZ-1500, exported by PCG Editor\n" \
    "; " n " characters, 24 bytes each: plane 1 (blue), plane 2 (red), plane 3 (green),\n" \
    "; 8 bytes per plane from the top row, bit 7 = left dot\n"

static void test_export_text_formats(void)
{
    static const uint16_t codes[1] = {0x4C};
    static const char k_by_char[] =
        "; PCG characters for Sharp MZ-1500, exported by PCG Editor\n"
        "; 1 character, 24 bytes each: plane 1 (blue), plane 2 (red), plane 3 (green),\n"
        "; 8 bytes per plane from the top row, bit 7 = left dot\n"
        "\n"
        "hero_chars:\n"
        "; 04Ch\n"
        "        DB      00h,00h,18h,18h,00h,00h,00h,00h ; blue\n"
        "        DB      3Ch,7Eh,0FFh,0FFh,0FFh,0FFh,0DBh,91h ; red\n"
        "        DB      00h,00h,24h,24h,00h,00h,00h,00h ; green\n";
    static const char k_by_plane[] =
        "; PCG characters for Sharp MZ-1500, exported by PCG Editor\n"
        "; 1 character, 24 bytes each: plane 1 (blue), plane 2 (red), plane 3 (green),\n"
        "; 8 bytes per plane from the top row, bit 7 = left dot\n"
        "\n"
        "hero_blue:\n"
        "        DB      00h,00h,18h,18h,00h,00h,00h,00h ; 04Ch\n"
        "hero_red:\n"
        "        DB      3Ch,7Eh,0FFh,0FFh,0FFh,0FFh,0DBh,91h ; 04Ch\n"
        "hero_green:\n"
        "        DB      00h,00h,24h,24h,00h,00h,00h,00h ; 04Ch\n";
    static const char k_hex24[] = "04C: 00001818000000003C7EFFFFFFFFDB910000242400000000\n";

    size_t n = mz1500_pcg_export_text(PLANES, codes, 1, NULL, "hero", PCG_TEXT_ASM_BY_CHAR, g_text, sizeof(g_text));
    TEST_ASSERT_EQUAL_STRING(k_by_char, g_text);
    TEST_ASSERT_EQUAL_size_t(strlen(k_by_char), n);
    n = mz1500_pcg_export_text(PLANES, codes, 1, NULL, "hero", PCG_TEXT_ASM_BY_PLANE, g_text, sizeof(g_text));
    TEST_ASSERT_EQUAL_STRING(k_by_plane, g_text);
    TEST_ASSERT_EQUAL_size_t(strlen(k_by_plane), n);
    n = mz1500_pcg_export_text(PLANES, codes, 1, NULL, "hero", PCG_TEXT_HEX24, g_text, sizeof(g_text));
    TEST_ASSERT_EQUAL_STRING(k_hex24, g_text);
    TEST_ASSERT_EQUAL_size_t(strlen(k_hex24), n);

    /* délka celého textu i při nulovém a malém bufferu */
    TEST_ASSERT_EQUAL_size_t(strlen(k_by_char), mz1500_pcg_export_text(PLANES, codes, 1, NULL, "hero", PCG_TEXT_ASM_BY_CHAR, NULL, 0));
    memset(g_text, 0xAA, 16);
    TEST_ASSERT_EQUAL_size_t(strlen(k_by_char), mz1500_pcg_export_text(PLANES, codes, 1, NULL, "hero", PCG_TEXT_ASM_BY_CHAR, g_text, 10));
    TEST_ASSERT_EQUAL_STRING("; PCG cha", g_text);
}

static void test_export_text_with_map(void)
{
    /* 04Dh: bajty 9Fh a 0A0h (a 0Ah) v modré rovině */
    g_plane[0][0x4D * 8 + 0] = 0x9F;
    g_plane[0][0x4D * 8 + 1] = 0xA0;
    g_plane[0][0x4D * 8 + 2] = 0x0A;
    st_PCG_SPRITE s;
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&s, "hero", 2, 2));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 0, 0, 0x4C));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 1, 0, 0x4D));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&s, 0, 1, 0x6C));
    uint16_t codes[PCG_SPRITE_W_MAX * PCG_SPRITE_H_MAX];
    const unsigned nc = mz1500_pcg_sprite_chars(&s, codes);
    TEST_ASSERT_EQUAL_UINT(3, nc);

    static const char k_want[] =
        HDR("3")
        "\n"
        "hero_map:                       ; 2 x 2 cells, row by row, 0FFFFh = empty cell\n"
        "        DW      004Ch,004Dh\n"
        "        DW      006Ch,0FFFFh\n"
        "\n"
        "hero_blue:\n"
        "        DB      00h,00h,18h,18h,00h,00h,00h,00h ; 04Ch\n"
        "        DB      9Fh,0A0h,0Ah,00h,00h,00h,00h,00h ; 04Dh\n"
        "        DB      00h,00h,00h,00h,00h,00h,00h,00h ; 06Ch\n"
        "hero_red:\n"
        "        DB      3Ch,7Eh,0FFh,0FFh,0FFh,0FFh,0DBh,91h ; 04Ch\n"
        "        DB      00h,00h,00h,00h,00h,00h,00h,00h ; 04Dh\n"
        "        DB      00h,00h,00h,00h,00h,00h,00h,00h ; 06Ch\n"
        "hero_green:\n"
        "        DB      00h,00h,24h,24h,00h,00h,00h,00h ; 04Ch\n"
        "        DB      00h,00h,00h,00h,00h,00h,00h,00h ; 04Dh\n"
        "        DB      00h,00h,00h,00h,00h,00h,00h,00h ; 06Ch\n";
    const size_t n = mz1500_pcg_export_text(PLANES, codes, nc, &s, "hero", PCG_TEXT_ASM_BY_PLANE, g_text, sizeof(g_text));
    TEST_ASSERT_EQUAL_STRING(k_want, g_text);
    TEST_ASSERT_EQUAL_size_t(strlen(k_want), n);

    /* návěští delší než sloupec komentáře: jedna mezera; návěští se upraví (mezera -> _) */
    (void)mz1500_pcg_export_text(PLANES, codes, nc, &s, "abcdefghijklmnopqrstuvwx yz", PCG_TEXT_ASM_BY_CHAR, g_text, sizeof(g_text));
    TEST_ASSERT_NOT_NULL(strstr(g_text, "\nabcdefghijklmnopqrstuvwx_yz_map: ; 2 x 2 cells"));
    TEST_ASSERT_NOT_NULL(strstr(g_text, "\n\nabcdefghijklmnopqrstuvwx_yz_chars:\n; 04Ch\n"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_and_limits);
    RUN_TEST(test_name_utf8_strict);
    RUN_TEST(test_resize_keeps_top_left);
    RUN_TEST(test_set_cell_and_chars);
    RUN_TEST(test_grab_screen);
    RUN_TEST(test_from_sheet);
    RUN_TEST(test_render_and_export_compose);
    RUN_TEST(test_asm_label);
    RUN_TEST(test_export_text_formats);
    RUN_TEST(test_export_text_with_map);
    return UNITY_END();
}
