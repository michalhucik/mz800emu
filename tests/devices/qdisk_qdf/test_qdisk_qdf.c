/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_qdisk_qdf.c
 * @brief Testy převodu obrazu Quick Disku QDF na proud MZQ (qdisk_qdf.c).
 *
 * Pokrytí:
 *  - CRC-16/ARC: kontrolní hodnoty (A5 04 = 937Ah, "123456789" = BB3Dh);
 *  - rozpoznání hlavičky `-QD format-` (krátká data, jiný text, NULL);
 *  - převod obrazu se třemi bloky: uvození 00h 16h 16h, obsah a CRC beze změny,
 *    vypuštění mezer a přebytečných bajtů 16h, doplnění nulami;
 *  - blok s vadným CRC se převede a započte; useknutý poslední blok se vynechá;
 *  - režim "jen spočítat velikost" (out == NULL) a malý buffer (nic se nezapíše);
 *  - data, která nejsou QDF;
 *  - mez velikosti souboru (qdisk_qdf_max_file_size()): známé velikosti obrazů
 *    projdou, přetečení dá SIZE_MAX (odmítnutí většího souboru při vložení
 *    ověřuje e2e test mcp_mz1500_qdf).
 *
 * Obraz si test skládá sám z vlastních bajtů. Standalone: bez emulátoru a MZARCH.
 */

#include "unity.h"

#include <stdint.h>
#include <string.h>

#include "emulator/hw-generic/qdisk/qdisk_qdf.h"


/** @brief Velikost testovacího obrazu (hlavička + proud jako u skutečného QDF). */
#define IMG_SIZE (16 + 81920)

/** @brief Testovací obraz QDF. */
static uint8_t g_img[IMG_SIZE];

/** @brief Výstupní buffer převodu. */
static uint8_t g_out[IMG_SIZE + 4096];

/** @brief Poloha zápisu při skládání obrazu. */
static size_t g_pos;

/** @brief Obsah tří bloků testovacího obrazu (bez značky a CRC). */
static const uint8_t s_b0[] = { 0x02 };
static const uint8_t s_b1[] = { 0x00, 0x04, 0x00, 0x01, 0x51, 0x44, 0x0D };
static const uint8_t s_b2[] = { 0x05, 0x03, 0x00, 0x3E, 0x5A, 0xC9 };

void setUp(void)
{
    memset(g_img, 0, sizeof(g_img));
    memset(g_out, 0xAA, sizeof(g_out));
    memcpy(g_img, "-QD format-\xFF\xFF\xFF\xFF\xFF", 16);
    g_pos = 16 + 100;
}

void tearDown(void) { }

/**
 * @brief Připíše blok: sync x 16h, 0A5h, obsah, CRC (LE, volitelně pokažené), trail x 16h a mezeru z nul.
 * @return Poloha značky 0A5h v obrazu.
 */
static size_t put_block(const uint8_t *content, size_t len, unsigned sync, unsigned trail, int bad_crc)
{
    memset(&g_img[g_pos], 0x16, sync);
    g_pos += sync;
    size_t mark = g_pos;
    g_img[g_pos++] = 0xA5;
    memcpy(&g_img[g_pos], content, len);
    g_pos += len;
    uint16_t crc = qdisk_qdf_crc16(&g_img[mark], 1 + len);
    if (bad_crc) crc ^= 0x0101;
    g_img[g_pos++] = (uint8_t) (crc & 0xFF);
    g_img[g_pos++] = (uint8_t) (crc >> 8);
    memset(&g_img[g_pos], 0x16, trail);
    g_pos += trail;
    g_pos += 260;
    return mark;
}

/** @brief Ověří převedený blok na poloze o: 00 16 16 A5 obsah CRC. @return poloha za blokem. */
static size_t expect_block(size_t o, const uint8_t *content, size_t len, size_t src_mark)
{
    const uint8_t prefix[4] = { 0x00, 0x16, 0x16, 0xA5 };
    TEST_ASSERT_EQUAL_HEX8_ARRAY(prefix, &g_out[o], 4);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(content, &g_out[o + 4], len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_img[src_mark + 1 + len], &g_out[o + 4 + len], 2);
    return o + 4 + len + 2;
}

static void test_crc16_reference_values(void)
{
    const uint8_t a[] = { 0xA5, 0x04 };
    TEST_ASSERT_EQUAL_HEX16(0x937A, qdisk_qdf_crc16(a, sizeof(a)));
    /* CRC-16/ARC "123456789" = BB3Dh (kontrolní hodnota katalogu CRC) */
    TEST_ASSERT_EQUAL_HEX16(0xBB3D, qdisk_qdf_crc16((const uint8_t *) "123456789", 9));
    TEST_ASSERT_EQUAL_HEX16(0x0000, qdisk_qdf_crc16(NULL, 0));
}

static void test_is_qdf(void)
{
    TEST_ASSERT_EQUAL_INT(1, qdisk_qdf_is_qdf(g_img, sizeof(g_img)));
    TEST_ASSERT_EQUAL_INT(0, qdisk_qdf_is_qdf(g_img, 15));
    TEST_ASSERT_EQUAL_INT(0, qdisk_qdf_is_qdf(NULL, 100));
    g_img[1] = 'q';
    TEST_ASSERT_EQUAL_INT(0, qdisk_qdf_is_qdf(g_img, sizeof(g_img)));
}

static void test_convert_three_blocks(void)
{
    size_t m0 = put_block(s_b0, sizeof(s_b0), 10, 6, 0);
    size_t m1 = put_block(s_b1, sizeof(s_b1), 9, 6, 0);
    size_t m2 = put_block(s_b2, sizeof(s_b2), 10, 2, 0);

    st_QDISK_QDF_INFO info;
    size_t need = qdisk_qdf_to_stream(g_img, sizeof(g_img), NULL, 0, 0, &info);
    size_t expect_len = (4 + 1 + 2) + (4 + 7 + 2) + (4 + 6 + 2);
    TEST_ASSERT_EQUAL_size_t(expect_len, need);

    size_t n = qdisk_qdf_to_stream(g_img, sizeof(g_img), g_out, sizeof(g_out), 0, &info);
    TEST_ASSERT_EQUAL_size_t(expect_len, n);
    TEST_ASSERT_EQUAL_UINT(3, info.blocks);
    TEST_ASSERT_EQUAL_UINT(0, info.bad_crc);
    TEST_ASSERT_EQUAL_UINT(0, info.truncated);

    size_t o = expect_block(0, s_b0, sizeof(s_b0), m0);
    o = expect_block(o, s_b1, sizeof(s_b1), m1);
    o = expect_block(o, s_b2, sizeof(s_b2), m2);
    TEST_ASSERT_EQUAL_size_t(n, o);
}

static void test_padding(void)
{
    put_block(s_b0, sizeof(s_b0), 10, 6, 0);
    /* doplnění na 82958 B (QDISK_FORMAT_SIZE, víc než má obraz QDF) */
    size_t n = qdisk_qdf_to_stream(g_img, sizeof(g_img), g_out, sizeof(g_out), 82958, NULL);
    TEST_ASSERT_EQUAL_size_t(82958, n);
    for (size_t i = 7; i < 82958; i++) TEST_ASSERT_EQUAL_HEX8(0x00, g_out[i]);
    TEST_ASSERT_EQUAL_HEX8(0xAA, g_out[82958]);
    /* bez místa na doplnění se nezapíše nic */
    memset(g_out, 0xAA, sizeof(g_out));
    n = qdisk_qdf_to_stream(g_img, sizeof(g_img), g_out, 82957, 82958, NULL);
    TEST_ASSERT_EQUAL_size_t(0, n);
    TEST_ASSERT_EQUAL_HEX8(0xAA, g_out[0]);
}

static void test_bad_crc_converted_and_counted(void)
{
    put_block(s_b0, sizeof(s_b0), 10, 6, 0);
    size_t m1 = put_block(s_b1, sizeof(s_b1), 10, 6, 1);
    put_block(s_b2, sizeof(s_b2), 10, 6, 1);
    st_QDISK_QDF_INFO info;
    size_t n = qdisk_qdf_to_stream(g_img, sizeof(g_img), g_out, sizeof(g_out), 0, &info);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_EQUAL_UINT(3, info.blocks);
    TEST_ASSERT_EQUAL_UINT(2, info.bad_crc);
    TEST_ASSERT_EQUAL_UINT(1, info.first_bad_block);
    /* vadné CRC se převádí beze změny */
    expect_block(4 + 1 + 2, s_b1, sizeof(s_b1), m1);
}

static void test_truncated_last_block(void)
{
    put_block(s_b0, sizeof(s_b0), 10, 6, 0);
    /* blok s délkou 1000h těsně před koncem obrazu */
    g_pos = IMG_SIZE - 20;
    memset(&g_img[g_pos], 0x16, 4);
    g_img[g_pos + 4] = 0xA5;
    g_img[g_pos + 5] = 0x05;
    g_img[g_pos + 6] = 0x00;
    g_img[g_pos + 7] = 0x10;
    st_QDISK_QDF_INFO info;
    size_t n = qdisk_qdf_to_stream(g_img, sizeof(g_img), g_out, sizeof(g_out), 0, &info);
    TEST_ASSERT_EQUAL_size_t(4 + 1 + 2, n);
    TEST_ASSERT_EQUAL_UINT(1, info.blocks);
    TEST_ASSERT_EQUAL_UINT(1, info.truncated);
}

static void test_small_buffer_writes_nothing(void)
{
    put_block(s_b0, sizeof(s_b0), 10, 6, 0);
    put_block(s_b1, sizeof(s_b1), 10, 6, 0);
    size_t n = qdisk_qdf_to_stream(g_img, sizeof(g_img), g_out, 10, 0, NULL);
    TEST_ASSERT_EQUAL_size_t(0, n);
    TEST_ASSERT_EQUAL_HEX8(0xAA, g_out[0]);
}

static void test_not_qdf(void)
{
    memcpy(g_img, "\x00\x16\x16\xA5", 4);   /* začátek obrazu MZQ */
    st_QDISK_QDF_INFO info;
    info.blocks = 99;
    TEST_ASSERT_EQUAL_size_t(0, qdisk_qdf_to_stream(g_img, sizeof(g_img), g_out, sizeof(g_out), 0, &info));
    TEST_ASSERT_EQUAL_UINT(0, info.blocks);
}

/** @brief QDISK_FORMAT_SIZE z qdisk.h (test je standalone a qdisk.h nezahrnuje). */
#define TEST_QDISK_FORMAT_SIZE 82958u

static void test_max_file_size(void)
{
    size_t max = qdisk_qdf_max_file_size(TEST_QDISK_FORMAT_SIZE);
    /* hlavička + 4 x stopa emulace */
    TEST_ASSERT_EQUAL_size_t(16u + 4u * TEST_QDISK_FORMAT_SIZE, max);
    /* velikosti známých obrazů QDF (16 + 81920 B, výjimečně 82816 B) projdou */
    TEST_ASSERT_TRUE(IMG_SIZE <= max);
    TEST_ASSERT_TRUE(82816u <= max);
    /* odmítnutí souboru nad mezí při vložení ověřuje e2e mcp_mz1500_qdf */
    /* přetečení */
    TEST_ASSERT_EQUAL_size_t(SIZE_MAX, qdisk_qdf_max_file_size(SIZE_MAX));
    TEST_ASSERT_EQUAL_size_t(SIZE_MAX, qdisk_qdf_max_file_size(SIZE_MAX / 4u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc16_reference_values);
    RUN_TEST(test_is_qdf);
    RUN_TEST(test_convert_three_blocks);
    RUN_TEST(test_padding);
    RUN_TEST(test_bad_crc_converted_and_counted);
    RUN_TEST(test_truncated_last_block);
    RUN_TEST(test_small_buffer_writes_nothing);
    RUN_TEST(test_not_qdf);
    RUN_TEST(test_max_file_size);
    return UNITY_END();
}
