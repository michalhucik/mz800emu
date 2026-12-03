/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_cg_query.c
 * @brief Testy převodů pro nástroje MCP znakového generátoru (cg_query.c).
 *
 * Pokrytí: znak jako hex v obou pořadích bitů a zpět, znak jako body a zpět, neplatné vstupy,
 * (sada, kód) -> index pro stavby zdrojů okna (dvě sady po 256, RAM karty PCG-700 s kódy od 80h,
 * jedna sada s neúplným posledním řádkem), řádek archu jako text (tři stavby, malý buffer),
 * řádek obrazovky jako text (offset řádku přes 1024, ASCII), každá tabulka jmen tam a zpět
 * a neznámý text.
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH.
 */

#include "unity.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "emulator/debugger/cg/cg_glyph.h"
#include "emulator/debugger/cg/cg_query.h"

void setUp(void)
{
}

void tearDown(void)
{
}

/** @brief Hex: 01h uložené s levým bodem v bitu 0 je s levým bodem v bitu 7 80h; tam a zpět. */
static void test_char_hex(void)
{
    static const uint8_t ch[8] = {0x01, 0x02, 0x10, 0xF0, 0x00, 0xFF, 0x81, 0x3C};
    char out[17];
    cg_query_char_hex(ch, CG_BIT0_LEFT, CG_BIT0_LEFT, out);
    TEST_ASSERT_EQUAL_STRING("010210F000FF813C", out);
    cg_query_char_hex(ch, CG_BIT0_LEFT, CG_BIT7_LEFT, out);
    TEST_ASSERT_EQUAL_STRING("8040080F00FF813C", out);
    cg_query_char_hex(ch, CG_BIT7_LEFT, CG_BIT0_LEFT, out);
    TEST_ASSERT_EQUAL_STRING("8040080F00FF813C", out);

    uint8_t back[8];
    TEST_ASSERT_TRUE(cg_query_char_from_hex("8040080F00FF813C", CG_BIT7_LEFT, CG_BIT0_LEFT, back));
    TEST_ASSERT_EQUAL_MEMORY(ch, back, 8);
    TEST_ASSERT_TRUE(cg_query_char_from_hex("010210f000ff813c", CG_BIT0_LEFT, CG_BIT0_LEFT, back));
    TEST_ASSERT_EQUAL_MEMORY(ch, back, 8);

    /* neplatné vstupy výstup nemění */
    memset(back, 0x55, sizeof(back));
    TEST_ASSERT_FALSE(cg_query_char_from_hex("010210F000FF813", CG_BIT0_LEFT, CG_BIT0_LEFT, back));
    TEST_ASSERT_FALSE(cg_query_char_from_hex("010210F000FF813C0", CG_BIT0_LEFT, CG_BIT0_LEFT, back));
    TEST_ASSERT_FALSE(cg_query_char_from_hex("010210F000FF813G", CG_BIT0_LEFT, CG_BIT0_LEFT, back));
    TEST_ASSERT_FALSE(cg_query_char_from_hex("0x0210F000FF813C", CG_BIT0_LEFT, CG_BIT0_LEFT, back));
    for (unsigned i = 0; i < 8; i++) TEST_ASSERT_EQUAL_HEX8(0x55, back[i]);
}

/** @brief Body: bajt 01h je při levém bodu v bitu 0 "10000000", při bitu 7 "00000001"; zpět beze ztráty. */
static void test_char_dots(void)
{
    static const uint8_t ch[8] = {0x01, 0x03, 0x80, 0x00, 0xFF, 0x11, 0x0E, 0x70};
    char d[8][9];
    cg_query_char_dots(ch, CG_BIT0_LEFT, d);
    TEST_ASSERT_EQUAL_STRING("10000000", d[0]);
    TEST_ASSERT_EQUAL_STRING("11000000", d[1]);
    TEST_ASSERT_EQUAL_STRING("00000001", d[2]);
    TEST_ASSERT_EQUAL_STRING("00000000", d[3]);
    TEST_ASSERT_EQUAL_STRING("11111111", d[4]);
    TEST_ASSERT_EQUAL_STRING("10001000", d[5]);
    cg_query_char_dots(ch, CG_BIT7_LEFT, d);
    TEST_ASSERT_EQUAL_STRING("00000001", d[0]);
    TEST_ASSERT_EQUAL_STRING("10000000", d[2]);
    TEST_ASSERT_EQUAL_STRING("00001110", d[6]);

    for (int o = 0; o < 2; o++) {
        const en_CG_BITORDER ord = (en_CG_BITORDER)o;
        cg_query_char_dots(ch, ord, d);
        const char *rows[8];
        for (unsigned y = 0; y < 8; y++) rows[y] = d[y];
        uint8_t back[8];
        TEST_ASSERT_TRUE(cg_query_char_from_dots(rows, ord, back));
        TEST_ASSERT_EQUAL_MEMORY(ch, back, 8);
        /* uložení v druhém pořadí = bajty s obrácenými bity */
        TEST_ASSERT_TRUE(cg_query_char_from_dots(rows, (en_CG_BITORDER)(1 - o), back));
        for (unsigned y = 0; y < 8; y++) TEST_ASSERT_EQUAL_HEX8(cg_glyph_reverse(ch[y]), back[y]);
    }

    /* neplatné řádky výstup nemění */
    const char *bad_len[8] = {"1000000", "0", "0", "0", "0", "0", "0", "0"};
    const char *bad_chr[8] = {"10000002", "00000000", "00000000", "00000000", "00000000", "00000000", "00000000", "00000000"};
    const char *bad_last[8] = {"00000000", "00000000", "00000000", "00000000", "00000000", "00000000", "00000000", "000000001"};
    uint8_t back[8];
    memset(back, 0x55, sizeof(back));
    TEST_ASSERT_FALSE(cg_query_char_from_dots(bad_len, CG_BIT0_LEFT, back));
    TEST_ASSERT_FALSE(cg_query_char_from_dots(bad_chr, CG_BIT0_LEFT, back));
    TEST_ASSERT_FALSE(cg_query_char_from_dots(bad_last, CG_BIT0_LEFT, back));
    for (unsigned i = 0; i < 8; i++) TEST_ASSERT_EQUAL_HEX8(0x55, back[i]);
}

/** @brief (sada, kód) -> index pro stavby zdrojů okna. */
static void test_char_index(void)
{
    /* CG-RAM a CG-ROM: dvě sady po 256 */
    TEST_ASSERT_EQUAL_INT(0, cg_query_char_index(1, 0x00, 2, 256, 0));
    TEST_ASSERT_EQUAL_INT(0x41, cg_query_char_index(1, 0x41, 2, 256, 0));
    TEST_ASSERT_EQUAL_INT(256 + 0xFF, cg_query_char_index(2, 0xFF, 2, 256, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_query_char_index(0, 0x41, 2, 256, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_query_char_index(3, 0x41, 2, 256, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_query_char_index(1, 0x100, 2, 256, 0));
    /* RAM karty PCG-700: dvě sady po 128 s kódy 80h až 0FFh */
    TEST_ASSERT_EQUAL_INT(0, cg_query_char_index(1, 0x80, 2, 128, 0x80));
    TEST_ASSERT_EQUAL_INT(127, cg_query_char_index(1, 0xFF, 2, 128, 0x80));
    TEST_ASSERT_EQUAL_INT(128, cg_query_char_index(2, 0x80, 2, 128, 0x80));
    TEST_ASSERT_EQUAL_INT(-1, cg_query_char_index(1, 0x7F, 2, 128, 0x80));
    TEST_ASSERT_EQUAL_INT(-1, cg_query_char_index(2, 0x00, 2, 128, 0x80));
    /* surový region: jedna sada, 37 znaků (neúplný poslední řádek archu) */
    TEST_ASSERT_EQUAL_INT(0, cg_query_char_index(1, 0, 1, 37, 0));
    TEST_ASSERT_EQUAL_INT(36, cg_query_char_index(1, 36, 1, 37, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_query_char_index(1, 37, 1, 37, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_query_char_index(2, 0, 1, 37, 0));
    /* jedna sada 512 znaků: kód je pořadí až 511 */
    TEST_ASSERT_EQUAL_INT(511, cg_query_char_index(1, 511, 1, 512, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_query_char_index(1, 512, 1, 512, 0));
}

/** @brief Řádek archu jako text pro tři stavby; malý buffer vrátí potřebnou délku a text ořízne. */
static void test_code_row(void)
{
    char buf[128];
    /* dvě sady po 256, arch STACKED šířky 4: řádek 0 = kódy 00h až 03h sady 1 */
    st_CG_SHEET sh = {2, 256, 4, CG_SETS_STACKED};
    const unsigned cols = cg_sheet_cols(&sh), rows = cg_sheet_rows(&sh);
    static int16_t pos[CG_SHEET_MAX_CELLS];
    for (unsigned r = 0; r < rows; r++)
        for (unsigned c = 0; c < cols; c++) pos[r * cols + c] = (int16_t)cg_sheet_char_at(&sh, c, r);
    size_t n = cg_query_code_row(pos, cols, 0, 2, 256, 0, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("1:00 1:01 1:02 1:03", buf);
    TEST_ASSERT_EQUAL_size_t(strlen("1:00 1:01 1:02 1:03"), n);
    n = cg_query_code_row(pos, cols, 64, 2, 256, 0, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("2:00 2:01 2:02 2:03", buf);

    /* RAM PCG-700: dvě sady po 128, SIDE šířky 5: řádek 25 = 7Dh až 7Fh sady 1, dvě prázdná, pak sada 2 */
    st_CG_SHEET sp = {2, 128, 5, CG_SETS_SIDE};
    const unsigned cols2 = cg_sheet_cols(&sp);
    for (unsigned r = 0; r < cg_sheet_rows(&sp); r++)
        for (unsigned c = 0; c < cols2; c++) pos[r * cols2 + c] = (int16_t)cg_sheet_char_at(&sp, c, r);
    cg_query_code_row(pos, cols2, 25, 2, 128, 0x80, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("1:FD 1:FE 1:FF ---- ---- 2:FD 2:FE 2:FF ---- ----", buf);
    cg_query_code_row(pos, cols2, 0, 2, 128, 0x80, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("1:80 1:81 1:82 1:83 1:84 2:80 2:81 2:82 2:83 2:84", buf);

    /* jedna sada 37 znaků, šířka 8: poslední řádek 020h až 024h a tři prázdná místa */
    st_CG_SHEET s1 = {1, 37, 8, CG_SETS_STACKED};
    for (unsigned r = 0; r < cg_sheet_rows(&s1); r++)
        for (unsigned c = 0; c < 8; c++) pos[r * 8 + c] = (int16_t)cg_sheet_char_at(&s1, c, r);
    n = cg_query_code_row(pos, 8, 4, 1, 37, 0, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("020 021 022 023 024 --- --- ---", buf);

    /* malý buffer: ořezaný text s nulou, návrat = celá délka */
    char small[6];
    memset(small, 'x', sizeof(small));
    const size_t full = cg_query_code_row(pos, 8, 4, 1, 37, 0, small, sizeof(small));
    TEST_ASSERT_EQUAL_size_t(n, full);
    TEST_ASSERT_EQUAL_STRING("020 0", small);
    TEST_ASSERT_EQUAL_size_t(n, cg_query_code_row(pos, 8, 4, 1, 37, 0, NULL, 0));
}

/** @brief Řádek obrazovky: kódy, atributy a ASCII; offset řádku přetéká přes 1024. */
static void test_screen_row(void)
{
    static uint8_t chr[CG_SCREEN_VRAM], attr[CG_SCREEN_VRAM];
    static uint16_t off[CG_SCREEN_ROWS];
    for (unsigned r = 0; r < CG_SCREEN_ROWS; r++) off[r] = (uint16_t)(r * 40u);
    off[3] = 1020; /* buňky 4 až 7 řádku leží na 0 až 3 */
    for (unsigned i = 0; i < CG_SCREEN_VRAM; i++) {
        chr[i] = (uint8_t)i;
        attr[i] = (uint8_t)(0xFFu - (i & 0xFFu));
    }
    st_CG_SCREEN_SRC s = {chr, attr, NULL, off, NULL};
    char buf[160];
    size_t n = cg_query_screen_row(&s, NULL, CG_QUERY_GRID_CODE, 3, 2, 6, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("FE FF 00 01 02 03", buf);
    TEST_ASSERT_EQUAL_size_t(17, n);
    cg_query_screen_row(&s, NULL, CG_QUERY_GRID_ATTR, 3, 2, 6, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("01 00 FF FE FD FC", buf);

    static int16_t ascii[256];
    for (unsigned i = 0; i < 256; i++) ascii[i] = -1;
    ascii[0x00] = ' ';
    ascii[0x01] = 'A';
    ascii[0xFF] = 0x7F; /* mimo 20h až 7Eh -> '.' */
    cg_query_screen_row(&s, ascii, CG_QUERY_GRID_ASCII, 3, 2, 6, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING(".. A..", buf);
    cg_query_screen_row(&s, NULL, CG_QUERY_GRID_ASCII, 3, 2, 2, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("..", buf);

    /* úsek mimo 40 x 25 */
    TEST_ASSERT_EQUAL_size_t(0, cg_query_screen_row(&s, NULL, CG_QUERY_GRID_CODE, 25, 0, 1, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("", buf);
    TEST_ASSERT_EQUAL_size_t(0, cg_query_screen_row(&s, NULL, CG_QUERY_GRID_CODE, 0, 39, 2, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_size_t(0, cg_query_screen_row(&s, NULL, CG_QUERY_GRID_CODE, 0, 0, 0, buf, sizeof(buf)));
    /* celý řádek 40 buněk: 40 * 3 - 1 znaků */
    TEST_ASSERT_EQUAL_size_t(119, cg_query_screen_row(&s, NULL, CG_QUERY_GRID_CODE, 0, 0, 40, NULL, 0));
}

/** @brief Každá tabulka jmen tam a zpět; neznámý text a hodnota mimo rozsah. */
static void test_tables(void)
{
    static const unsigned expect[CG_QT_COUNT] = {5, 2, 2, 3, 10, 8, 5, 4, 4, 3, 2, 4, 4, 16, 2, 2, 2, 2};
    for (int t = 0; t < (int)CG_QT_COUNT; t++) {
        const unsigned n = cg_query_count((en_CG_QUERY_TABLE)t);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(expect[t], n, "table size");
        for (int v = 0; v < (int)n; v++) {
            const char *s = cg_query_to_str((en_CG_QUERY_TABLE)t, v);
            TEST_ASSERT_NOT_NULL(s);
            int back = -7;
            TEST_ASSERT_TRUE(cg_query_from_str((en_CG_QUERY_TABLE)t, s, &back));
            TEST_ASSERT_EQUAL_INT(v, back);
        }
        TEST_ASSERT_NULL(cg_query_to_str((en_CG_QUERY_TABLE)t, (int)n));
        TEST_ASSERT_NULL(cg_query_to_str((en_CG_QUERY_TABLE)t, -1));
        int keep = 42;
        TEST_ASSERT_FALSE(cg_query_from_str((en_CG_QUERY_TABLE)t, "no_such_name", &keep));
        TEST_ASSERT_FALSE(cg_query_from_str((en_CG_QUERY_TABLE)t, NULL, &keep));
        TEST_ASSERT_EQUAL_INT(42, keep);
    }
    TEST_ASSERT_NULL(cg_query_table(CG_QT_COUNT));
    TEST_ASSERT_EQUAL_UINT(0, cg_query_count(CG_QT_COUNT));

    /* hodnoty, na kterých závisí tělo okna a INI */
    int v = -1;
    TEST_ASSERT_TRUE(cg_query_from_str(CG_QT_ZOOM, "fit_width", &v));
    TEST_ASSERT_EQUAL_INT(9, v);
    TEST_ASSERT_EQUAL_STRING("5", cg_query_to_str(CG_QT_ZOOM, 5));
    TEST_ASSERT_EQUAL_STRING("48", cg_query_to_str(CG_QT_CANVAS_ZOOM, 7));
    TEST_ASSERT_EQUAL_STRING("fill", cg_query_to_str(CG_QT_TOOL, 4));
    TEST_ASSERT_EQUAL_STRING("everything", cg_query_to_str(CG_QT_SCOPE, 3));
    TEST_ASSERT_EQUAL_STRING("mz1500", cg_query_to_str(CG_QT_MACHINE, 2));
    TEST_ASSERT_EQUAL_STRING("frozen", cg_query_to_str(CG_QT_EDIT_BLOCKED, 3));
    TEST_ASSERT_EQUAL_STRING("", cg_query_to_str(CG_QT_EDIT_BLOCKED, 0));
    TEST_ASSERT_FALSE(cg_query_from_str(CG_QT_ZOOM, "Fit", &v)); /* velikost písmen se rozlišuje */

    TEST_ASSERT_TRUE(cg_query_source_from_str("pcg700_effective", &v));
    TEST_ASSERT_EQUAL_INT(3, v);
    TEST_ASSERT_FALSE(cg_query_source_from_str("auto", &v)); /* "auto" řeší volající */
    TEST_ASSERT_EQUAL_STRING("region", cg_query_source_to_str(4));
    TEST_ASSERT_NULL(cg_query_source_to_str(5));
    en_CG_BITORDER o = CG_BIT0_LEFT;
    TEST_ASSERT_TRUE(cg_query_bitorder_from_str("bit7_left", &o));
    TEST_ASSERT_EQUAL_INT(CG_BIT7_LEFT, o);
    TEST_ASSERT_FALSE(cg_query_bitorder_from_str("bit7", &o));
    TEST_ASSERT_EQUAL_INT(CG_BIT7_LEFT, o);
    TEST_ASSERT_EQUAL_STRING("bit0_left", cg_query_bitorder_to_str(CG_BIT0_LEFT));
    TEST_ASSERT_NULL(cg_query_bitorder_to_str((en_CG_BITORDER)2));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_char_hex);
    RUN_TEST(test_char_dots);
    RUN_TEST(test_char_index);
    RUN_TEST(test_code_row);
    RUN_TEST(test_screen_row);
    RUN_TEST(test_tables);
    return UNITY_END();
}
