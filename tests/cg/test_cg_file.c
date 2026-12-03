/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_cg_file.c
 * @brief Testy souborů sady znaků (cg_file.c) pro okno Character Generator.
 *
 * Pokrytí: celé znaky od offsetu, kontrola voleb a pořadí chyb, načtení v pořadí souboru
 * (jen změněné znaky, cíl beze změny při chybě), obrácení pořadí bitů, offset uvnitř většího
 * obrazu, načtení podle display kódu, uložení rozsahu a návrat, hlavička a tělo MZF; arch PNG
 * (rozměr, složení, návrat, chyby barvy, alfy a rozměru), návěští ASM a text ASM a hex.
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH. Data testu skládá test sám
 * (bajt i má hodnotu odvozenou z i, aby šel znak poznat).
 */

#include "unity.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "emulator/debugger/cg/cg_file.h"

/** @brief Zdrojová data testu (až obraz ROM 16 KB). */
static uint8_t s_src[0x4000 + 16];
/** @brief Cíl testu (512 znaků). */
static uint8_t s_dst[CG_CHARS_MAX * 8];
/** @brief Kopie cíle pro porovnání. */
static uint8_t s_ref[CG_CHARS_MAX * 8];

/** @brief Bajt i zdroje: hodnota poznatelná podle pozice. */
static uint8_t pat(size_t i)
{
    return (uint8_t)((i * 7u + 3u) & 0xFFu);
}

void setUp(void)
{
    for (size_t i = 0; i < sizeof(s_src); i++) s_src[i] = pat(i);
    memset(s_dst, 0, sizeof(s_dst));
}

void tearDown(void) {}

/** @brief Volby LINEAR. */
static st_CG_FILE_BIN lin(size_t offset, unsigned count, unsigned to, en_CG_BITORDER order)
{
    st_CG_FILE_BIN o;
    memset(&o, 0, sizeof(o));
    o.offset = offset;
    o.count = count;
    o.to = to;
    o.map = CG_FILE_MAP_LINEAR;
    o.order = order;
    return o;
}

/** @brief Cíl s chars znaky v pořadí bitů 0 vlevo nad s_dst. */
static st_CG_DATA dst(unsigned chars)
{
    st_CG_DATA d = {s_dst, chars, CG_BIT0_LEFT};
    return d;
}

/** @brief Celé znaky od offsetu. */
static void test_avail(void)
{
    TEST_ASSERT_EQUAL_UINT(512, cg_file_bin_avail(4096, 0));
    TEST_ASSERT_EQUAL_UINT(0, cg_file_bin_avail(4096, 4090));
    TEST_ASSERT_EQUAL_UINT(512, cg_file_bin_avail(4097, 1));
    TEST_ASSERT_EQUAL_UINT(1, cg_file_bin_avail(10, 0));
    TEST_ASSERT_EQUAL_UINT(0, cg_file_bin_avail(8, 8));
    TEST_ASSERT_EQUAL_UINT(0, cg_file_bin_avail(8, 100));
}

/** @brief Kontrola voleb LINEAR nad cílem dvou sad po 256 znacích. */
static void test_check_linear(void)
{
    const st_CG_FILE_LAYOUT t = {2, 256, 0};
    unsigned n = 99;
    st_CG_FILE_BIN o = lin(0, 512, 0, CG_BIT0_LEFT);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_check(4096, &o, &t, &n));
    TEST_ASSERT_EQUAL_UINT(512, n);
    o.count = 0;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_EMPTY, cg_file_bin_check(4096, &o, &t, &n));
    TEST_ASSERT_EQUAL_UINT(0, n);
    o.count = 512;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_EMPTY, cg_file_bin_check(0, &o, &t, NULL));
    o.offset = 4090;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_OFFSET, cg_file_bin_check(4096, &o, &t, NULL));
    o.offset = 0;
    o.count = 513;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_COUNT, cg_file_bin_check(4096, &o, &t, NULL));
    o = lin(0, 256, 256, CG_BIT0_LEFT);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_check(2048, &o, &t, &n));
    TEST_ASSERT_EQUAL_UINT(256, n);
    o.to = 257;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_RANGE, cg_file_bin_check(2048, &o, &t, NULL));
    o.to = 512;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_RANGE, cg_file_bin_check(2048, &o, &t, NULL));
}

/** @brief Načtení 2048 B do sady 2: jen sada 2, v changed jen odlišné znaky; při chybě cíl beze změny. */
static void test_load_linear(void)
{
    const st_CG_FILE_LAYOUT t = {2, 256, 0};
    st_CG_DATA d = dst(512);
    /* znak 256 cíle už má bajty znaku 0 dat - nesmí být v changed */
    memcpy(&s_dst[256 * 8], s_src, 8);
    memcpy(s_ref, s_dst, sizeof(s_ref));
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    unsigned n = 0;
    st_CG_FILE_BIN o = lin(0, 256, 256, CG_BIT0_LEFT);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_load(s_src, 2048, &o, &t, &d, &ch, &n));
    TEST_ASSERT_EQUAL_UINT(256, n);
    TEST_ASSERT_EQUAL_MEMORY(s_ref, s_dst, 256 * 8);
    TEST_ASSERT_EQUAL_MEMORY(s_src, &s_dst[256 * 8], 2048);
    TEST_ASSERT_FALSE(cg_charset_has(&ch, 256));
    TEST_ASSERT_TRUE(cg_charset_has(&ch, 257));
    TEST_ASSERT_TRUE(cg_charset_has(&ch, 511));
    TEST_ASSERT_FALSE(cg_charset_has(&ch, 255));
    TEST_ASSERT_EQUAL_UINT(255, cg_charset_count(&ch));
    /* chyba RANGE: cíl ani množina se nezmění */
    memcpy(s_ref, s_dst, sizeof(s_ref));
    st_CG_CHARSET ch2;
    cg_charset_clear(&ch2);
    o.to = 257;
    n = 7;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_RANGE, cg_file_bin_load(s_src, 2048, &o, &t, &d, &ch2, &n));
    TEST_ASSERT_EQUAL_MEMORY(s_ref, s_dst, sizeof(s_dst));
    TEST_ASSERT_EQUAL_UINT(0, cg_charset_count(&ch2));
    TEST_ASSERT_EQUAL_UINT(0, n);
    /* cíl jiné velikosti než rozvržení */
    st_CG_DATA d2 = dst(256);
    o.to = 0;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_RANGE, cg_file_bin_load(s_src, 2048, &o, &t, &d2, NULL, NULL));
}

/** @brief Pořadí bitů: data s levým bodem v bitu 7 do cíle s bitem 0 obrátí bajt. */
static void test_load_bit_order(void)
{
    const st_CG_FILE_LAYOUT t = {1, 1, 0};
    st_CG_DATA d = dst(1);
    const uint8_t one[8] = {0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0};
    st_CG_FILE_BIN o = lin(0, 1, 0, CG_BIT7_LEFT);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_load(one, 8, &o, &t, &d, NULL, NULL));
    const uint8_t rev[8] = {0x80, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(rev, s_dst, 8);
    o.order = CG_BIT0_LEFT;
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_load(one, 8, &o, &t, &d, NULL, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(one, s_dst, 8);
}

/** @brief Offset uvnitř obrazu ROM 16 KB a délka, která nekončí na hranici znaku. */
static void test_load_offset(void)
{
    const st_CG_FILE_LAYOUT t = {2, 256, 0};
    st_CG_DATA d = dst(512);
    st_CG_FILE_BIN o = lin(0x1000, 512, 0, CG_BIT0_LEFT);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_load(s_src, 0x4000, &o, &t, &d, NULL, NULL));
    TEST_ASSERT_EQUAL_MEMORY(&s_src[0x1000], s_dst, 4096);
    o.offset = 3;
    unsigned n = 0;
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_load(s_src, 4099, &o, &t, &d, NULL, &n));
    TEST_ASSERT_EQUAL_UINT(512, n);
    TEST_ASSERT_EQUAL_MEMORY(&s_src[3], s_dst, 4096);
}

/** @brief Podle display kódu: písmo 4096 B do RAM karty PCG-700 (2 x 128 znaků od kódu 80h). */
static void test_load_by_code(void)
{
    const st_CG_FILE_LAYOUT t = {2, 128, 0x80};
    st_CG_DATA d = dst(256);
    st_CG_FILE_BIN o = lin(0, 0, 0, CG_BIT0_LEFT);
    o.map = CG_FILE_MAP_BY_CODE;
    unsigned n = 0;
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_load(s_src, 4096, &o, &t, &d, NULL, &n));
    TEST_ASSERT_EQUAL_UINT(256, n);
    TEST_ASSERT_EQUAL_MEMORY(&s_src[0x400], &s_dst[0], 8);
    TEST_ASSERT_EQUAL_MEMORY(&s_src[0x7F8], &s_dst[127 * 8], 8);
    TEST_ASSERT_EQUAL_MEMORY(&s_src[0xC00], &s_dst[128 * 8], 8);
    TEST_ASSERT_EQUAL_MEMORY(&s_src[0xFF8], &s_dst[255 * 8], 8);
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_MAP, cg_file_bin_check(2048, &o, &t, NULL));
    /* rozvržení celého generátoru: totéž co LINEAR */
    const st_CG_FILE_LAYOUT t2 = {2, 256, 0};
    st_CG_DATA d2 = dst(512);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_load(s_src, 4096, &o, &t2, &d2, NULL, &n));
    TEST_ASSERT_EQUAL_UINT(512, n);
    TEST_ASSERT_EQUAL_MEMORY(s_src, s_dst, 4096);
    /* kódy přes konec sady */
    const st_CG_FILE_LAYOUT t3 = {1, 200, 0x80};
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_MAP, cg_file_bin_check(4096, &o, &t3, NULL));
}

/** @brief Uložení rozsahu, obrácené pořadí bitů, meze a návrat uložené sady. */
static void test_save(void)
{
    const st_CG_FONT f = {s_src, 512, CG_BIT0_LEFT};
    uint8_t out[4096];
    TEST_ASSERT_TRUE(cg_file_bin_save(&f, 65, 2, CG_BIT0_LEFT, out, sizeof(out)));
    TEST_ASSERT_EQUAL_MEMORY(&s_src[65 * 8], out, 16);
    TEST_ASSERT_TRUE(cg_file_bin_save(&f, 65, 2, CG_BIT7_LEFT, out, sizeof(out)));
    for (unsigned i = 0; i < 16; i++) TEST_ASSERT_EQUAL_HEX8(cg_glyph_reverse(s_src[65 * 8 + i]), out[i]);
    TEST_ASSERT_FALSE(cg_file_bin_save(&f, 0, 0, CG_BIT0_LEFT, out, sizeof(out)));
    TEST_ASSERT_FALSE(cg_file_bin_save(&f, 512, 1, CG_BIT0_LEFT, out, sizeof(out)));
    TEST_ASSERT_FALSE(cg_file_bin_save(&f, 511, 2, CG_BIT0_LEFT, out, sizeof(out)));
    TEST_ASSERT_FALSE(cg_file_bin_save(&f, 0, 2, CG_BIT0_LEFT, out, 15));
    const st_CG_FILE_LAYOUT t = {2, 256, 0};
    for (int k = 0; k < 2; k++) {
        const en_CG_BITORDER ord = k ? CG_BIT7_LEFT : CG_BIT0_LEFT;
        TEST_ASSERT_TRUE(cg_file_bin_save(&f, 0, 512, ord, out, sizeof(out)));
        memset(s_dst, 0, sizeof(s_dst));
        st_CG_DATA d = dst(512);
        st_CG_FILE_BIN o = lin(0, 512, 0, ord);
        TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_load(out, sizeof(out), &o, &t, &d, NULL, NULL));
        TEST_ASSERT_EQUAL_MEMORY(s_src, s_dst, 4096);
    }
}

/** @brief Složí soubor MZF: hlavička s délkou, adresou načtení a startem a tělo ze s_src. */
static size_t mzf_build(uint8_t *buf, uint16_t fsize, uint16_t fstrt, uint16_t fexec, size_t body)
{
    memset(buf, 0, CG_FILE_MZF_HEADER);
    buf[0] = 0x01;
    buf[0x12] = (uint8_t)(fsize & 0xFF);
    buf[0x13] = (uint8_t)(fsize >> 8);
    buf[0x14] = (uint8_t)(fstrt & 0xFF);
    buf[0x15] = (uint8_t)(fstrt >> 8);
    buf[0x16] = (uint8_t)(fexec & 0xFF);
    buf[0x17] = (uint8_t)(fexec >> 8);
    memcpy(buf + CG_FILE_MZF_HEADER, s_src, body);
    return CG_FILE_MZF_HEADER + body;
}

/** @brief Hlavička MZF, převod adresy na offset v těle a načtení znaků z těla. */
static void test_mzf(void)
{
    static uint8_t buf[CG_FILE_MZF_HEADER + 4096];
    const size_t len = mzf_build(buf, 0x0800, 0x1200, 0x1234, 2048);
    st_CG_FILE_MZF m;
    memset(&m, 0, sizeof(m));
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_mzf_parse(buf, len, &m));
    TEST_ASSERT_EQUAL_HEX8(0x01, m.ftype);
    TEST_ASSERT_EQUAL_HEX16(0x0800, m.fsize);
    TEST_ASSERT_EQUAL_HEX16(0x1200, m.fstrt);
    TEST_ASSERT_EQUAL_HEX16(0x1234, m.fexec);
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_MZF_HEADER, cg_file_mzf_parse(buf, 127, &m));
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_mzf_parse(buf, len + 100, &m));
    st_CG_FILE_MZF m0;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_MZF_SIZE, cg_file_mzf_parse(buf, mzf_build(buf, 0, 0x1200, 0, 2048), &m0));
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_MZF_SIZE, cg_file_mzf_parse(buf, mzf_build(buf, 0x0801, 0x1200, 0, 2048), &m0));
    (void)mzf_build(buf, 0x0800, 0x1200, 0x1234, 2048);
    size_t off = 99;
    TEST_ASSERT_TRUE(cg_file_mzf_addr_offset(&m, 0x1200, &off));
    TEST_ASSERT_EQUAL_UINT(0, off);
    TEST_ASSERT_TRUE(cg_file_mzf_addr_offset(&m, 0x19FF, &off));
    TEST_ASSERT_EQUAL_UINT(0x7FF, off);
    TEST_ASSERT_FALSE(cg_file_mzf_addr_offset(&m, 0x11FF, &off));
    TEST_ASSERT_FALSE(cg_file_mzf_addr_offset(&m, 0x1A00, &off));
    TEST_ASSERT_EQUAL_UINT(0x7FF, off);
    /* znaky od adresy 1400h = tělo od 200h */
    TEST_ASSERT_TRUE(cg_file_mzf_addr_offset(&m, 0x1400, &off));
    const st_CG_FILE_LAYOUT t = {1, 4, 0};
    st_CG_DATA d = dst(4);
    st_CG_FILE_BIN o = lin(off, 4, 0, CG_BIT0_LEFT);
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_bin_load(buf + CG_FILE_MZF_HEADER, m.fsize, &o, &t, &d, NULL, NULL));
    TEST_ASSERT_EQUAL_MEMORY(&s_src[0x200], s_dst, 32);
}

/* ================================================================
 * Arch PNG
 * ================================================================ */

/** @brief Body archu 512 znaků (256 x 128 x RGBA). */
static uint8_t s_rgba[CG_FILE_PNG_W * CG_FILE_PNG_H_MAX * 4];

/** @brief Bod (x, y) archu: ukazatel na R. */
static uint8_t *px(unsigned x, unsigned y)
{
    return &s_rgba[((size_t)y * CG_FILE_PNG_W + x) * 4u];
}

/** @brief Rozměr archu a vhodnost rozměru pro načtení. */
static void test_png_size(void)
{
    unsigned w = 0, h = 0;
    TEST_ASSERT_TRUE(cg_file_png_size(512, &w, &h));
    TEST_ASSERT_EQUAL_UINT(256, w);
    TEST_ASSERT_EQUAL_UINT(128, h);
    TEST_ASSERT_TRUE(cg_file_png_size(256, &w, &h));
    TEST_ASSERT_EQUAL_UINT(64, h);
    TEST_ASSERT_TRUE(cg_file_png_size(100, &w, &h));
    TEST_ASSERT_EQUAL_UINT(32, h);
    TEST_ASSERT_TRUE(cg_file_png_size(1, &w, &h));
    TEST_ASSERT_EQUAL_UINT(8, h);
    TEST_ASSERT_FALSE(cg_file_png_size(0, &w, &h));
    TEST_ASSERT_FALSE(cg_file_png_size(513, &w, &h));
    TEST_ASSERT_TRUE(cg_file_png_size_ok(256, 8));
    TEST_ASSERT_TRUE(cg_file_png_size_ok(256, 128));
    TEST_ASSERT_FALSE(cg_file_png_size_ok(255, 8));
    TEST_ASSERT_FALSE(cg_file_png_size_ok(256, 0));
    TEST_ASSERT_FALSE(cg_file_png_size_ok(256, 12));
    TEST_ASSERT_FALSE(cg_file_png_size_ok(256, 136));
}

/** @brief Složení archu: bod znaku 33 bílý, sousední černý, místo za posledním znakem černé. */
static void test_png_compose(void)
{
    memset(s_dst, 0, sizeof(s_dst));
    s_dst[33 * 8] = 0x01;
    st_CG_FONT f = {s_dst, 100, CG_BIT0_LEFT};
    memset(s_rgba, 0x55, sizeof(s_rgba));
    TEST_ASSERT_TRUE(cg_file_png_compose(&f, s_rgba, 256u * 32u * 4u));
    /* znak 33 = sloupec 1, řádek 1 -> bod (8, 8) */
    const uint8_t white[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t black[4] = {0x00, 0x00, 0x00, 0xFF};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(white, px(8, 8), 4);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(black, px(9, 8), 4);
    /* místo za posledním znakem (znak 100 = sloupec 4, řádek 3) */
    TEST_ASSERT_EQUAL_HEX8_ARRAY(black, px(4 * 8, 3 * 8), 4);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(black, px(255, 31), 4);
    TEST_ASSERT_FALSE(cg_file_png_compose(&f, s_rgba, 256u * 32u * 4u - 1u));
}

/** @brief Složení a načtení zpět dává shodné bajty (obě pořadí bitů sady). */
static void test_png_roundtrip(void)
{
    for (int k = 0; k < 2; k++) {
        const en_CG_BITORDER ord = k ? CG_BIT7_LEFT : CG_BIT0_LEFT;
        st_CG_FONT f = {s_src, 512, ord};
        TEST_ASSERT_TRUE(cg_file_png_compose(&f, s_rgba, sizeof(s_rgba)));
        memset(s_dst, 0, sizeof(s_dst));
        st_CG_DATA d = {s_dst, 512, ord};
        unsigned n = 0;
        TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_png_load(s_rgba, 256, 128, 1024, 0, &d, NULL, &n, NULL));
        TEST_ASSERT_EQUAL_UINT(512, n);
        TEST_ASSERT_EQUAL_MEMORY(s_src, s_dst, 4096);
    }
    /* stejný obraz z obou pořadí bitů */
    static uint8_t a[sizeof(s_rgba)];
    st_CG_FONT f0 = {s_src, 512, CG_BIT0_LEFT};
    TEST_ASSERT_TRUE(cg_file_png_compose(&f0, a, sizeof(a)));
    for (size_t i = 0; i < 4096; i++) s_dst[i] = cg_glyph_reverse(s_src[i]);
    st_CG_FONT f7 = {s_dst, 512, CG_BIT7_LEFT};
    TEST_ASSERT_TRUE(cg_file_png_compose(&f7, s_rgba, sizeof(s_rgba)));
    TEST_ASSERT_EQUAL_MEMORY(a, s_rgba, sizeof(a));
}

/** @brief Načtení archu: výška 64 do sady 2, meze, alfa, barva, průhledná barva, šířka, délka řádku. */
static void test_png_load(void)
{
    st_CG_FONT f = {s_src, 256, CG_BIT0_LEFT};
    TEST_ASSERT_TRUE(cg_file_png_compose(&f, s_rgba, sizeof(s_rgba)));
    memset(s_dst, 0, sizeof(s_dst));
    st_CG_DATA d = {s_dst, 512, CG_BIT0_LEFT};
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    unsigned n = 0;
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_png_load(s_rgba, 256, 64, 1024, 256, &d, &ch, &n, NULL));
    TEST_ASSERT_EQUAL_UINT(256, n);
    TEST_ASSERT_EACH_EQUAL_HEX8(0, s_dst, 2048);
    TEST_ASSERT_EQUAL_MEMORY(s_src, &s_dst[2048], 2048);
    TEST_ASSERT_FALSE(cg_charset_has(&ch, 0));
    TEST_ASSERT_TRUE(cg_charset_has(&ch, 256));
    memcpy(s_ref, s_dst, sizeof(s_ref));
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_RANGE, cg_file_png_load(s_rgba, 256, 64, 1024, 257, &d, NULL, &n, NULL));
    TEST_ASSERT_EQUAL_UINT(0, n);
    /* alfa 128 */
    st_CG_FILE_PNG_INFO info;
    memset(&info, 0, sizeof(info));
    px(10, 20)[3] = 128;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_PNG_ALPHA, cg_file_png_load(s_rgba, 256, 64, 1024, 0, &d, NULL, NULL, &info));
    TEST_ASSERT_EQUAL_UINT(10, info.x);
    TEST_ASSERT_EQUAL_UINT(20, info.y);
    TEST_ASSERT_EQUAL_HEX8(128, info.a);
    px(10, 20)[3] = 0xFF;
    /* červený neprůhledný bod */
    uint8_t *p = px(3, 5);
    p[0] = 0xFF;
    p[1] = 0x00;
    p[2] = 0x00;
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_PNG_COLOR, cg_file_png_load(s_rgba, 256, 64, 1024, 0, &d, NULL, NULL, &info));
    TEST_ASSERT_EQUAL_UINT(3, info.x);
    TEST_ASSERT_EQUAL_UINT(5, info.y);
    TEST_ASSERT_EQUAL_HEX8(0xFF, info.r);
    TEST_ASSERT_EQUAL_HEX8(0x00, info.g);
    /* týž bod průhledný = pozadí */
    p[3] = 0;
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_file_png_load(s_rgba, 256, 64, 1024, 0, &d, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_HEX8(s_src[0 * 8 + 5] & (uint8_t)~(1u << 3), s_dst[0 * 8 + 5]);
    memcpy(s_ref, s_dst, sizeof(s_ref));
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_PNG_SIZE, cg_file_png_load(s_rgba, 255, 64, 1024, 0, &d, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(CG_FILE_ERR_PNG_SIZE, cg_file_png_load(s_rgba, 256, 64, 1023, 0, &d, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_MEMORY(s_ref, s_dst, sizeof(s_dst));
}

/* ================================================================
 * Text ASM a hex
 * ================================================================ */

/** @brief Návěští ASM ze jména. */
static void test_asm_label(void)
{
    char out[64];
    cg_file_asm_label("font 1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("font_1", out);
    cg_file_asm_label("1up", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("cg_1up", out);
    cg_file_asm_label("", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("cg_", out);
    cg_file_asm_label(NULL, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("cg_", out);
    cg_file_asm_label("\xC4\x8D" "aj", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("cg__aj", out);
    cg_file_asm_label("abcdefghijabcdefghijabcdefghijabcdefghij", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("abcdefghijabcdefghijabcdefghija", out);
    const char *valid[3] = {"cg_chars", "cg_1up", "cg__aj"};
    for (int i = 0; i < 3; i++) {
        cg_file_asm_label(valid[i], out, sizeof(out));
        TEST_ASSERT_EQUAL_STRING(valid[i], out);
    }
}

/** @brief Sada se známými znaky 41h (sada 1) a 0C0h (sada 2). */
static st_CG_FONT text_font(en_CG_BITORDER order)
{
    static const uint8_t a[8] = {0x18, 0x24, 0x42, 0x7E, 0x42, 0x42, 0x42, 0x00};
    static const uint8_t b[8] = {0xFF, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xFF};
    memset(s_dst, 0, sizeof(s_dst));
    memcpy(&s_dst[0x41 * 8], a, 8);
    memcpy(&s_dst[0x1C0 * 8], b, 8);
    st_CG_FONT f = {s_dst, 512, order};
    return f;
}

/** @brief Text ASM: celý text, jednotné číslo, obrácené pořadí bitů, popisy jedné sady a RAM karty. */
static void test_export_asm(void)
{
    const st_CG_FONT f = text_font(CG_BIT0_LEFT);
    const uint16_t chars[2] = {0x41, 0x1C0};
    st_CG_TEXT_OPTS o = {CG_TEXT_ASM, CG_BIT0_LEFT, {2, 256, 0}, NULL};
    char buf[1024];
    size_t len = cg_file_export_text(&f, chars, 2, &o, buf, sizeof(buf));
    const char *want = "; Sharp MZ character data, exported by Character Generator\n"
                       "; 2 characters, 8 bytes each from the top row, bit 0 = left dot\n"
                       "cg_chars:\n"
                       "        DB 18h,24h,42h,7Eh,42h,42h,42h,00h  ; 1:41\n"
                       "        DB 0FFh,81h,81h,81h,81h,81h,81h,0FFh  ; 2:C0\n";
    TEST_ASSERT_EQUAL_STRING(want, buf);
    TEST_ASSERT_EQUAL_UINT(strlen(want), len);
    (void)cg_file_export_text(&f, chars, 1, &o, buf, sizeof(buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "; 1 character, 8 bytes"));
    o.order = CG_BIT7_LEFT;
    o.label = "font 1";
    (void)cg_file_export_text(&f, chars, 1, &o, buf, sizeof(buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "bit 7 = left dot\nfont_1:\n"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "DB 18h,24h,42h,7Eh,42h,42h,42h,00h"));
    o.order = CG_BIT0_LEFT;
    o.label = NULL;
    o.layout = (st_CG_FILE_LAYOUT){1, 512, 0};
    (void)cg_file_export_text(&f, chars, 1, &o, buf, sizeof(buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "  ; 041\n"));
    o.layout = (st_CG_FILE_LAYOUT){2, 128, 0x80};
    const uint16_t first = 0;
    (void)cg_file_export_text(&f, &first, 1, &o, buf, sizeof(buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "  ; 1:80\n"));
    /* znak mimo sadu se přeskočí */
    const uint16_t bad[2] = {0x41, 600};
    o.layout = (st_CG_FILE_LAYOUT){2, 256, 0};
    (void)cg_file_export_text(&f, bad, 2, &o, buf, sizeof(buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "; 1 character, 8 bytes"));
}

/** @brief Text hex: dva řádky; návratová délka nezávisí na velikosti bufferu. */
static void test_export_hex(void)
{
    const st_CG_FONT f = text_font(CG_BIT0_LEFT);
    const uint16_t chars[2] = {0x41, 0x1C0};
    const st_CG_TEXT_OPTS o = {CG_TEXT_HEX, CG_BIT0_LEFT, {2, 256, 0}, NULL};
    char buf[256];
    const char *want = "1:41: 18 24 42 7E 42 42 42 00\n"
                       "2:C0: FF 81 81 81 81 81 81 FF\n";
    TEST_ASSERT_EQUAL_UINT(strlen(want), cg_file_export_text(&f, chars, 2, &o, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING(want, buf);
    TEST_ASSERT_EQUAL_UINT(strlen(want), cg_file_export_text(&f, chars, 2, &o, NULL, 0));
    memset(buf, 'x', sizeof(buf));
    TEST_ASSERT_EQUAL_UINT(strlen(want), cg_file_export_text(&f, chars, 2, &o, buf, 10));
    TEST_ASSERT_EQUAL_STRING("1:41: 18 ", buf);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_avail);
    RUN_TEST(test_check_linear);
    RUN_TEST(test_load_linear);
    RUN_TEST(test_load_bit_order);
    RUN_TEST(test_load_offset);
    RUN_TEST(test_load_by_code);
    RUN_TEST(test_save);
    RUN_TEST(test_mzf);
    RUN_TEST(test_png_size);
    RUN_TEST(test_png_compose);
    RUN_TEST(test_png_roundtrip);
    RUN_TEST(test_png_load);
    RUN_TEST(test_asm_label);
    RUN_TEST(test_export_asm);
    RUN_TEST(test_export_hex);
    return UNITY_END();
}
