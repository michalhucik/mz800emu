/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_pcg1500_file.c
 * @brief Testy souborů sady znaků PCG MZ-1500 (mz1500_pcg_file.c).
 *
 * Pokrytí: uložení a načtení celé sady v obou formátech BIN, rozložení bajtů (první bajt
 * druhého bloku po rovinách, znak 1 po znacích), rozsah from / count, chyby délky, rozsahu
 * a prázdných dat; PNG složené exportem archu a načtené zpět, pravidlo barev (neprůhledná černá,
 * dvě stejné barvy palety, alfa, cizí barva), rozměr obrázku, částečná výška, roviny beze změny
 * při chybě.
 *
 * Standalone test bez emulátoru; vzory bajtů jsou vlastní (žádná data her).
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_file.h"


/** @brief Zdrojové roviny (vzor). */
static uint8_t g_src[3][MZ1500_PCG_PLANE_SIZE];
/** @brief Cílové roviny. */
static uint8_t g_dst[3][MZ1500_PCG_PLANE_SIZE];
/** @brief Kopie cílových rovin pro kontrolu "beze změny". */
static uint8_t g_keep[3][MZ1500_PCG_PLANE_SIZE];
/** @brief Buffer souboru BIN. */
static uint8_t g_bin[PCG_FILE_BIN_MAX + 64];
/** @brief Obrázek RGBA 256 x 256. */
static uint8_t g_img[PCG_FILE_PNG_W * PCG_FILE_PNG_H_MAX * 4];
/** @brief Sestavení archu pro složení obrázku (velká struktura). */
static st_PCG_VIEW_ARRANGE g_arr;

/** @brief Tabulka barev displeje: 16 navzájem různých barev, položka 0 černá. */
static const uint32_t k_rgb[16] = {0x000000, 0x100804, 0x201008, 0x30180C, 0x402010, 0x502814, 0x603018, 0x70381C,
                                   0x804020, 0x904824, 0xA05028, 0xB0582C, 0xC06030, 0xD06834, 0xE07038, 0xF0783C};
/** @brief Paleta identita. */
static const uint8_t k_identity[8] = {0, 1, 2, 3, 4, 5, 6, 7};

void setUp(void)
{
    /* vlastní vzor: bajt závisí na rovině a offsetu */
    for (unsigned p = 0; p < 3; p++)
        for (unsigned i = 0; i < MZ1500_PCG_PLANE_SIZE; i++) g_src[p][i] = (uint8_t)((i * 7u + p * 31u + (i >> 8)) & 0xFF);
    memset(g_dst, 0, sizeof(g_dst));
}

void tearDown(void)
{
}

/** @brief Barvy indexů pro paletu (pohled Color). */
static void colors_for(const uint8_t pal[8], en_PCG_VIEW_PALETTE mode, uint8_t out[8][4])
{
    mz1500_pcg_view_colors(pal, k_rgb, PCG_VIEW_COLOR, mode, out);
}

/** @brief Složí obrázek archu šířky 32 (1 x 1) pro prvních rows řádků znaků, průhledný index 0. */
static void compose(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const uint8_t colors[8][4], unsigned rows)
{
    st_PCG_VIEW_LAYOUT l;
    mz1500_pcg_view_layout_simple(&l, 32, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));
    TEST_ASSERT_TRUE(mz1500_pcg_view_export_compose(plane, &g_arr, 0, 0, 32, rows, PCG_VIEW_COLOR, colors, 1, false, true, g_img));
}

/** @brief Celá sada po rovinách i po znacích: uložení a načtení dá shodné roviny; rozložení bajtů. */
static void test_bin_roundtrip_full(void)
{
    unsigned n = 0;
    st_PCG_EDIT_SET ch;

    /* po rovinách: 3 x 2000h, první bajt druhého bloku = bajt 0 červené roviny */
    TEST_ASSERT_TRUE(mz1500_pcg_file_bin_save(g_src, PCG_FILE_BIN_PLANES, 0, 1024, g_bin, sizeof(g_bin)));
    TEST_ASSERT_EQUAL_HEX8(g_src[1][0], g_bin[0x2000]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(g_src[2], &g_bin[0x4000], MZ1500_PCG_PLANE_SIZE);
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, mz1500_pcg_file_bin_load(g_bin, 3 * 0x2000, PCG_FILE_BIN_PLANES, 0, g_dst, &n, &ch));
    TEST_ASSERT_EQUAL_UINT(1024, n);
    TEST_ASSERT_EQUAL_MEMORY(g_src, g_dst, sizeof(g_src));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_count(&ch) > 1000);

    /* po znacích: bajty 24 až 47 = znak 1 */
    memset(g_dst, 0, sizeof(g_dst));
    TEST_ASSERT_TRUE(mz1500_pcg_file_bin_save(g_src, PCG_FILE_BIN_CHARS, 0, 1024, g_bin, sizeof(g_bin)));
    uint8_t c1[24];
    mz1500_pcg_edit_char_get(g_src, 1, c1);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(c1, &g_bin[24], 24);
    TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, mz1500_pcg_file_bin_load(g_bin, PCG_FILE_BIN_MAX, PCG_FILE_BIN_CHARS, 0, g_dst, &n, NULL));
    TEST_ASSERT_EQUAL_UINT(1024, n);
    TEST_ASSERT_EQUAL_MEMORY(g_src, g_dst, sizeof(g_src));

    /* znovu načtená stejná data nemění nic */
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, mz1500_pcg_file_bin_load(g_bin, PCG_FILE_BIN_MAX, PCG_FILE_BIN_CHARS, 0, g_dst, &n, &ch));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&ch));
}

/** @brief Rozsah from 100h, count 2 (48 B) načtený jinam (200h); ostatní znaky beze změny. */
static void test_bin_range_elsewhere(void)
{
    for (int f = PCG_FILE_BIN_PLANES; f <= PCG_FILE_BIN_CHARS; f++) {
        memset(g_dst, 0, sizeof(g_dst));
        TEST_ASSERT_TRUE(mz1500_pcg_file_bin_save(g_src, (en_PCG_FILE_FORMAT)f, 0x100, 2, g_bin, 48));
        unsigned n = 0;
        st_PCG_EDIT_SET ch;
        mz1500_pcg_edit_set_clear(&ch);
        TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, mz1500_pcg_file_bin_load(g_bin, 48, (en_PCG_FILE_FORMAT)f, 0x200, g_dst, &n, &ch));
        TEST_ASSERT_EQUAL_UINT(2, n);
        uint8_t a[24], b[24];
        for (unsigned i = 0; i < 2; i++) {
            mz1500_pcg_edit_char_get(g_src, 0x100 + i, a);
            mz1500_pcg_edit_char_get(g_dst, 0x200 + i, b);
            TEST_ASSERT_EQUAL_HEX8_ARRAY(a, b, 24);
        }
        TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_edit_set_count(&ch));
        TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x201));
        mz1500_pcg_edit_char_get(g_dst, 0x100, b);
        for (unsigned i = 0; i < 24; i++) TEST_ASSERT_EQUAL_HEX8(0, b[i]);
    }
    /* po rovinách: blok červené začíná za 16 bajty modré */
    TEST_ASSERT_TRUE(mz1500_pcg_file_bin_save(g_src, PCG_FILE_BIN_PLANES, 0x100, 2, g_bin, 48));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_src[1][0x100 * 8], &g_bin[16], 16);
}

/** @brief Chyby: délka 25, from 3FFh se dvěma znaky, prázdná data, formát PNG, malý buffer; roviny beze změny. */
static void test_bin_errors(void)
{
    memcpy(g_dst, g_src, sizeof(g_dst));
    memcpy(g_keep, g_dst, sizeof(g_keep));
    unsigned n = 77;
    memset(g_bin, 0xAA, 48);
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_SIZE, mz1500_pcg_file_bin_load(g_bin, 25, PCG_FILE_BIN_CHARS, 0, g_dst, &n, NULL));
    TEST_ASSERT_EQUAL_UINT(0, n);
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_SIZE, mz1500_pcg_file_bin_load(g_bin, PCG_FILE_BIN_MAX + 24, PCG_FILE_BIN_CHARS, 0, g_dst, &n, NULL));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_RANGE, mz1500_pcg_file_bin_load(g_bin, 48, PCG_FILE_BIN_PLANES, 0x3FF, g_dst, &n, NULL));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_RANGE, mz1500_pcg_file_bin_load(g_bin, 24, PCG_FILE_BIN_PLANES, 0x400, g_dst, &n, NULL));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_EMPTY, mz1500_pcg_file_bin_load(g_bin, 0, PCG_FILE_BIN_PLANES, 0, g_dst, &n, NULL));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_EMPTY, mz1500_pcg_file_bin_load(NULL, 0, PCG_FILE_BIN_PLANES, 0, g_dst, &n, NULL));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_SIZE, mz1500_pcg_file_bin_load(g_bin, 48, PCG_FILE_PNG, 0, g_dst, &n, NULL));
    TEST_ASSERT_EQUAL_MEMORY(g_keep, g_dst, sizeof(g_dst));

    /* uložení: meze */
    TEST_ASSERT_FALSE(mz1500_pcg_file_bin_save(g_src, PCG_FILE_BIN_CHARS, 0x3FF, 2, g_bin, sizeof(g_bin)));
    TEST_ASSERT_FALSE(mz1500_pcg_file_bin_save(g_src, PCG_FILE_BIN_CHARS, 0, 0, g_bin, sizeof(g_bin)));
    TEST_ASSERT_FALSE(mz1500_pcg_file_bin_save(g_src, PCG_FILE_PNG, 0, 1, g_bin, sizeof(g_bin)));
    TEST_ASSERT_FALSE(mz1500_pcg_file_bin_save(g_src, PCG_FILE_BIN_PLANES, 0, 2, g_bin, 47));
    TEST_ASSERT_TRUE(mz1500_pcg_file_bin_save(g_src, PCG_FILE_BIN_CHARS, 0x3FF, 1, g_bin, 24));
}

/** @brief PNG složené exportem archu (identita, průhledný index 0) načtené zpět dá shodné roviny. */
static void test_png_roundtrip(void)
{
    uint8_t colors[8][4];
    colors_for(k_identity, PCG_VIEW_PAL_IDENTITY, colors);
    compose(g_src, colors, 32);
    st_PCG_FILE_PNG_INFO info;
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, mz1500_pcg_file_png_load(g_img, 256, 256, 256 * 4, colors, g_dst, &ch, &info));
    TEST_ASSERT_EQUAL_UINT(1024, info.chars);
    TEST_ASSERT_EQUAL_MEMORY(g_src, g_dst, sizeof(g_src));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_count(&ch) > 1000);
}

/** @brief Výška 64 načte 256 znaků a zbytek nezmění; řádky delší než 4 * w (stride). */
static void test_png_partial_height_and_stride(void)
{
    uint8_t colors[8][4];
    colors_for(k_identity, PCG_VIEW_PAL_IDENTITY, colors);
    compose(g_src, colors, 8);
    /* kopie do obrázku s řádky po 1100 bajtech */
    static uint8_t wide[1100 * 64];
    memset(wide, 0x5A, sizeof(wide));
    for (unsigned y = 0; y < 64; y++) memcpy(&wide[y * 1100], &g_img[y * 1024], 1024);
    memset(g_dst, 0x33, sizeof(g_dst));
    memcpy(g_keep, g_dst, sizeof(g_keep));
    st_PCG_FILE_PNG_INFO info;
    TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, mz1500_pcg_file_png_load(wide, 256, 64, 1100, colors, g_dst, NULL, &info));
    TEST_ASSERT_EQUAL_UINT(256, info.chars);
    for (unsigned p = 0; p < 3; p++) {
        TEST_ASSERT_EQUAL_HEX8_ARRAY(g_src[p], g_dst[p], 256 * 8);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_keep[p][256 * 8], &g_dst[p][256 * 8], MZ1500_PCG_PLANE_SIZE - 256 * 8);
    }
}

/** @brief Pravidlo barev: neprůhledná černá při identitě = index 0; dvě stejné barvy palety = AMBIGUOUS. */
static void test_png_colors(void)
{
    uint8_t colors[8][4];
    colors_for(k_identity, PCG_VIEW_PAL_IDENTITY, colors);
    /* jeden řádek znaků: bod (9, 0) barvy indexu 6, ostatní neprůhledná černá */
    for (unsigned i = 0; i < 256 * 8; i++) {
        g_img[i * 4 + 0] = g_img[i * 4 + 1] = g_img[i * 4 + 2] = 0;
        g_img[i * 4 + 3] = 255;
    }
    memcpy(&g_img[9 * 4], colors[6], 4);
    memcpy(g_dst, g_src, sizeof(g_dst));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_OK, mz1500_pcg_file_png_load(g_img, 256, 8, 1024, colors, g_dst, NULL, NULL));
    /* znak 1, řádek 0: bod 1 = index 6 (červená a zelená) */
    TEST_ASSERT_EQUAL_HEX8(0x00, g_dst[0][1 * 8]);
    TEST_ASSERT_EQUAL_HEX8(0x40, g_dst[1][1 * 8]);
    TEST_ASSERT_EQUAL_HEX8(0x40, g_dst[2][1 * 8]);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_dst[0][0]);

    /* paleta stroje s položkami 2 a 5 = barva 3: bod té barvy je nejednoznačný */
    static const uint8_t pal[8] = {0, 1, 3, 7, 4, 3, 6, 2};
    uint8_t mc[8][4];
    colors_for(pal, PCG_VIEW_PAL_MACHINE, mc);
    memcpy(&g_img[(2 * 256 + 5) * 4], mc[2], 4); /* bod (5, 2) */
    memcpy(&g_img[9 * 4], mc[6], 4);
    memcpy(g_keep, g_dst, sizeof(g_keep));
    st_PCG_FILE_PNG_INFO info;
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_AMBIGUOUS, mz1500_pcg_file_png_load(g_img, 256, 8, 1024, mc, g_dst, NULL, &info));
    TEST_ASSERT_EQUAL_UINT(5, info.x);
    TEST_ASSERT_EQUAL_UINT(2, info.y);
    TEST_ASSERT_EQUAL_UINT(2, info.idx_a);
    TEST_ASSERT_EQUAL_UINT(5, info.idx_b);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(mc[2], info.rgba, 4);
    TEST_ASSERT_EQUAL_MEMORY(g_keep, g_dst, sizeof(g_dst));

    /* index s černou barvou: neprůhledná černá odpovídá indexu 0 i jemu */
    static const uint8_t pal_black[8] = {0, 1, 2, 0, 4, 5, 6, 7};
    colors_for(pal_black, PCG_VIEW_PAL_MACHINE, mc);
    memcpy(&g_img[(2 * 256 + 5) * 4], mc[5], 4);
    memcpy(&g_img[9 * 4], mc[6], 4);
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_AMBIGUOUS, mz1500_pcg_file_png_load(g_img, 256, 8, 1024, mc, g_dst, NULL, &info));
    TEST_ASSERT_EQUAL_UINT(0, info.x);
    TEST_ASSERT_EQUAL_UINT(0, info.y);
    TEST_ASSERT_EQUAL_UINT(0, info.idx_a);
    TEST_ASSERT_EQUAL_UINT(3, info.idx_b);
}

/** @brief Alfa 128 = ALPHA se souřadnicí; barva mimo osm = COLOR; šířka 255 a výška 12 = PNG_SIZE; roviny beze změny. */
static void test_png_errors(void)
{
    uint8_t colors[8][4];
    colors_for(k_identity, PCG_VIEW_PAL_IDENTITY, colors);
    memset(g_img, 0, 256 * 8 * 4); /* vše průhledné */
    memcpy(g_dst, g_src, sizeof(g_dst));
    memcpy(g_keep, g_dst, sizeof(g_keep));
    st_PCG_FILE_PNG_INFO info;

    g_img[(3 * 256 + 17) * 4 + 3] = 128; /* bod (17, 3) */
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_ALPHA, mz1500_pcg_file_png_load(g_img, 256, 8, 1024, colors, g_dst, NULL, &info));
    TEST_ASSERT_EQUAL_UINT(17, info.x);
    TEST_ASSERT_EQUAL_UINT(3, info.y);
    TEST_ASSERT_EQUAL_UINT8(128, info.rgba[3]);

    g_img[(3 * 256 + 17) * 4 + 3] = 0;
    const uint8_t odd[4] = {0x12, 0x34, 0x56, 0xFF};
    memcpy(&g_img[(7 * 256 + 255) * 4], odd, 4); /* bod (255, 7) */
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_COLOR, mz1500_pcg_file_png_load(g_img, 256, 8, 1024, colors, g_dst, NULL, &info));
    TEST_ASSERT_EQUAL_UINT(255, info.x);
    TEST_ASSERT_EQUAL_UINT(7, info.y);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(odd, info.rgba, 4);

    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_SIZE, mz1500_pcg_file_png_load(g_img, 255, 8, 1024, colors, g_dst, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_SIZE, mz1500_pcg_file_png_load(g_img, 256, 12, 1024, colors, g_dst, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_SIZE, mz1500_pcg_file_png_load(g_img, 256, 264, 1024, colors, g_dst, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_SIZE, mz1500_pcg_file_png_load(g_img, 256, 0, 1024, colors, g_dst, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(PCG_FILE_ERR_PNG_SIZE, mz1500_pcg_file_png_load(g_img, 256, 8, 1000, colors, g_dst, NULL, NULL));
    TEST_ASSERT_EQUAL_MEMORY(g_keep, g_dst, sizeof(g_dst));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_bin_roundtrip_full);
    RUN_TEST(test_bin_range_elsewhere);
    RUN_TEST(test_bin_errors);
    RUN_TEST(test_png_roundtrip);
    RUN_TEST(test_png_partial_height_and_stride);
    RUN_TEST(test_png_colors);
    RUN_TEST(test_png_errors);
    return UNITY_END();
}
