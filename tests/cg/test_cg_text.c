/**
 * @file   test_cg_text.c
 * @brief  Testy úprav textu obrazovky v buňkách (cg_text.c).
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#include <string.h>

#include "unity.h"

#include "emulator/debugger/cg/cg_text.h"

static uint8_t s_chr[CG_SCREEN_VRAM], s_attr[CG_SCREEN_VRAM];
static bool s_mask[CG_SCREEN_CELLS];
static st_CG_TEXT_EDIT s_edit;
static st_CG_SCREEN_SRC s_src;

void setUp(void)
{
    memset(s_chr, 0, sizeof(s_chr));
    memset(s_attr, 0x71, sizeof(s_attr));
    memset(s_mask, 0, sizeof(s_mask));
    memset(&s_edit, 0, sizeof(s_edit));
    memset(&s_src, 0, sizeof(s_src));
    s_src.chr = s_chr;
    s_src.attr = s_attr;
}

void tearDown(void)
{
}

/** @brief Počet vyznačených buněk. */
static unsigned marked(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < CG_SCREEN_CELLS; i++) n += s_mask[i];
    return n;
}

/** @brief Čára, obdélník a výplň v rozích plochy. */
static void test_shapes(void)
{
    cg_text_line(s_mask, 39, 24, 0, 0);
    TEST_ASSERT_EQUAL_UINT(40, marked());
    TEST_ASSERT_TRUE(s_mask[0] && s_mask[999]);
    memset(s_mask, 0, sizeof(s_mask));
    cg_text_rect(s_mask, 39, 24, 30, 20, false);
    TEST_ASSERT_EQUAL_UINT(26, marked());
    cg_text_rect(s_mask, 39, 24, 30, 20, true);
    TEST_ASSERT_EQUAL_UINT(50, marked());
    for (unsigned i = 0; i < CG_SCREEN_CELLS; i++) s_chr[i] = s_mask[i] ? 5 : 0;
    s_attr[21 * 40 + 31] = 0x17; /* týž znak, jiná barva: hranice výplně */
    memset(s_mask, 0, sizeof(s_mask));
    cg_text_fill(s_mask, &s_src, 39, 24);
    TEST_ASSERT_EQUAL_UINT(49, marked());
    memset(s_mask, 0, sizeof(s_mask));
    cg_text_fill(s_mask, &s_src, 0, 0);
    TEST_ASSERT_EQUAL_UINT(950, marked());
    cg_text_fill(s_mask, &s_src, 40, 0);
    TEST_ASSERT_EQUAL_UINT(950, marked());
}

/** @brief Štětec: jen znak, jen barvy, obojí; bit 3 atributu zůstane, buňka beze změny se nezapíše. */
static void test_paint(void)
{
    s_mask[41] = true;
    s_attr[41] = 0x7F;
    st_CG_TEXT_BRUSH b = {true, false, 0x141, 2, 3};
    TEST_ASSERT_EQUAL_UINT(1, cg_text_paint(&s_edit, &s_src, s_mask, &b));
    TEST_ASSERT_EQUAL_UINT(1, s_edit.n);
    TEST_ASSERT_EQUAL_HEX16(41, s_edit.c[0].off);
    TEST_ASSERT_EQUAL_HEX8(0x41, s_edit.c[0].chr1);
    TEST_ASSERT_EQUAL_HEX8(0xFF, s_edit.c[0].attr1);
    s_chr[41] = 0x41;
    s_attr[41] = 0xFF;
    b.chr = false;
    b.color = true;
    TEST_ASSERT_EQUAL_UINT(1, cg_text_paint(&s_edit, &s_src, s_mask, &b));
    TEST_ASSERT_EQUAL_UINT(1, s_edit.n); /* táž buňka: stav před zůstává */
    TEST_ASSERT_EQUAL_HEX8(0x00, s_edit.c[0].chr0);
    TEST_ASSERT_EQUAL_HEX8(0x7F, s_edit.c[0].attr0);
    TEST_ASSERT_EQUAL_HEX8(0xAB, s_edit.c[0].attr1);
    s_attr[41] = 0xAB;
    TEST_ASSERT_EQUAL_UINT(0, cg_text_paint(&s_edit, &s_src, s_mask, &b));
    cg_text_reverse(&s_edit);
    TEST_ASSERT_EQUAL_HEX8(0x41, s_edit.c[0].chr0);
    TEST_ASSERT_EQUAL_HEX8(0x00, s_edit.c[0].chr1);
    TEST_ASSERT_EQUAL_HEX8(0x7F, s_edit.c[0].attr1);
}

/** @brief Posunutý řádek textu: offset přeteče na 1024 a dvě buňky s týmž offsetem jsou jedna změna. */
static void test_row_offsets(void)
{
    uint16_t off[CG_SCREEN_ROWS];
    for (unsigned r = 0; r < CG_SCREEN_ROWS; r++) off[r] = (uint16_t)(r * 40);
    off[1] = 1000;
    off[2] = 1000;
    s_src.row_off = off;
    s_mask[40 + 30] = s_mask[80 + 30] = true;
    const st_CG_TEXT_BRUSH b = {true, true, 7, 7, 0};
    TEST_ASSERT_EQUAL_UINT(2, cg_text_paint(&s_edit, &s_src, s_mask, &b));
    TEST_ASSERT_EQUAL_UINT(1, s_edit.n);
    TEST_ASSERT_EQUAL_HEX16(6, s_edit.c[0].off);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_shapes);
    RUN_TEST(test_paint);
    RUN_TEST(test_row_offsets);
    return UNITY_END();
}
