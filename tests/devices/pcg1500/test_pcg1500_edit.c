/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_pcg1500_edit.c
 * @brief Testy čistého modulu editace znaků PCG MZ-1500 (mz1500_pcg_edit.c).
 *
 * Pokrytí:
 *  - množina kódů (přidání, dotaz, počet, kód nad 3FFh, sjednocení, úseky);
 *  - bajty znaku (pořadí rovin, množina změněných jen při skutečné změně);
 *  - plátno z obdélníku archu (rozvržení 2 x 2 po řádcích, meze, prázdná místa);
 *  - bod, čára (Bresenham), obdélník, výplň;
 *  - transformace (zrcadla, otočení, posuny s rotací, prázdná místa plátna);
 *  - vymazání, inverze rovin, prohození;
 *  - schránka (kopie, vložení, prázdná místa, meze).
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH. Vzory jsou vlastní, hodnoty
 * spočítané ručně a zapsané jako literály.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.h"


/* ===== Fixture ===== */

/** @brief Roviny (modrá, červená, zelená). */
static uint8_t g_plane[3][MZ1500_PCG_PLANE_SIZE];
/** @brief Kopie rovin pro kontrolu, že se nic nezměnilo. */
static uint8_t g_copy[3][MZ1500_PCG_PLANE_SIZE];
/** @brief Sestavené rozvržení archu (velká struktura, proto statická). */
static st_PCG_VIEW_ARRANGE g_arr;
/** @brief Schránka (velká struktura, proto statická). */
static st_PCG_EDIT_CLIP g_clip;

void setUp(void)
{
    memset(g_plane, 0, sizeof(g_plane));
    memset(g_copy, 0, sizeof(g_copy));
    memset(&g_clip, 0, sizeof(g_clip));
}

void tearDown(void) {}

/** @brief Sestaví arch dané šířky s jediným úsekem s předvolbou. */
static void arr_build(unsigned width, en_PCG_VIEW_GROUP group)
{
    st_PCG_VIEW_LAYOUT l;
    mz1500_pcg_view_layout_simple(&l, width, group);
    TEST_ASSERT_TRUE(mz1500_pcg_view_arrange_build(&l, &g_arr));
}

/** @brief Bajt řádku y znaku code v rovině p. */
static uint8_t pb(unsigned p, unsigned code, unsigned y)
{
    return g_plane[p][code * 8u + y];
}

/** @brief Počet bodů plátna s indexem idx. */
static unsigned count_index(const st_PCG_EDIT_CANVAS *cv, unsigned idx)
{
    unsigned n = 0;
    for (int y = 0; y < (int)cv->h * 8; y++) {
        for (int x = 0; x < (int)cv->w * 8; x++) {
            if (mz1500_pcg_edit_get(g_plane, cv, x, y) == idx) n++;
        }
    }
    return n;
}


/* ===== Množina ===== */

static void test_set_basic_and_runs(void)
{
    st_PCG_EDIT_SET s, t;
    st_PCG_EDIT_RUN runs[PCG_EDIT_RUNS_MAX];
    mz1500_pcg_edit_set_clear(&s);
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&s));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_runs(&s, runs));

    mz1500_pcg_edit_set_add(&s, 0x000);
    mz1500_pcg_edit_set_add(&s, 0x001);
    mz1500_pcg_edit_set_add(&s, 0x002);
    mz1500_pcg_edit_set_add(&s, 0x005);
    mz1500_pcg_edit_set_add(&s, 0x3FF);
    mz1500_pcg_edit_set_add(&s, 0x400); /* ignoruje se */
    mz1500_pcg_edit_set_add(&s, 0x002); /* podruhé */
    TEST_ASSERT_EQUAL_UINT(5, mz1500_pcg_edit_set_count(&s));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&s, 0x005));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_set_has(&s, 0x003));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_set_has(&s, 0x400));

    TEST_ASSERT_EQUAL_UINT(3, mz1500_pcg_edit_set_runs(&s, runs));
    TEST_ASSERT_EQUAL_UINT16(0x000, runs[0].first);
    TEST_ASSERT_EQUAL_UINT16(3, runs[0].count);
    TEST_ASSERT_EQUAL_UINT16(0x005, runs[1].first);
    TEST_ASSERT_EQUAL_UINT16(1, runs[1].count);
    TEST_ASSERT_EQUAL_UINT16(0x3FF, runs[2].first);
    TEST_ASSERT_EQUAL_UINT16(1, runs[2].count);

    mz1500_pcg_edit_set_clear(&t);
    mz1500_pcg_edit_set_add(&t, 0x003);
    mz1500_pcg_edit_set_add(&t, 0x005);
    mz1500_pcg_edit_set_union(&s, &t);
    TEST_ASSERT_EQUAL_UINT(6, mz1500_pcg_edit_set_count(&s));
    TEST_ASSERT_EQUAL_UINT(3, mz1500_pcg_edit_set_runs(&s, runs));
    TEST_ASSERT_EQUAL_UINT16(4, runs[0].count);

    /* všech 1024 kódů = jeden úsek */
    mz1500_pcg_edit_set_clear(&s);
    for (unsigned c = 0; c < 1024; c++) mz1500_pcg_edit_set_add(&s, c);
    TEST_ASSERT_EQUAL_UINT(1024, mz1500_pcg_edit_set_count(&s));
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_edit_set_runs(&s, runs));
    TEST_ASSERT_EQUAL_UINT16(0, runs[0].first);
    TEST_ASSERT_EQUAL_UINT16(1024, runs[0].count);

    /* každý druhý kód = 512 úseků (mez pole) */
    mz1500_pcg_edit_set_clear(&s);
    for (unsigned c = 0; c < 1024; c += 2) mz1500_pcg_edit_set_add(&s, c);
    TEST_ASSERT_EQUAL_UINT(512, mz1500_pcg_edit_set_runs(&s, runs));
    TEST_ASSERT_EQUAL_UINT16(0x3FE, runs[511].first);
}


/* ===== Bajty znaku ===== */

static void test_char_get_set(void)
{
    uint8_t in[PCG_EDIT_CHAR_BYTES], out[PCG_EDIT_CHAR_BYTES];
    st_PCG_EDIT_SET ch;
    for (unsigned i = 0; i < PCG_EDIT_CHAR_BYTES; i++) in[i] = (uint8_t)(0x10 + i);

    mz1500_pcg_edit_set_clear(&ch);
    mz1500_pcg_edit_char_set(g_plane, 0x04C, in, &ch);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x04C));
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_edit_set_count(&ch));
    TEST_ASSERT_EQUAL_HEX8(0x10, pb(0, 0x04C, 0));
    TEST_ASSERT_EQUAL_HEX8(0x17, pb(0, 0x04C, 7));
    TEST_ASSERT_EQUAL_HEX8(0x18, pb(1, 0x04C, 0));
    TEST_ASSERT_EQUAL_HEX8(0x1F, pb(1, 0x04C, 7));
    TEST_ASSERT_EQUAL_HEX8(0x20, pb(2, 0x04C, 0));
    TEST_ASSERT_EQUAL_HEX8(0x27, pb(2, 0x04C, 7));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0x04B, 7));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0x04D, 0));

    mz1500_pcg_edit_char_get(g_plane, 0x04C, out);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(in, out, PCG_EDIT_CHAR_BYTES);

    /* stejné bajty podruhé: kód se do množiny nepřidá */
    mz1500_pcg_edit_set_clear(&ch);
    mz1500_pcg_edit_char_set(g_plane, 0x04C, in, &ch);
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&ch));
    /* NULL množina smí být */
    in[23] = 0x99;
    mz1500_pcg_edit_char_set(g_plane, 0x04C, in, NULL);
    TEST_ASSERT_EQUAL_HEX8(0x99, pb(2, 0x04C, 7));
}


/* ===== Plátno ===== */

static void test_canvas_from_sheet(void)
{
    st_PCG_EDIT_CANVAS cv;
    arr_build(32, PCG_VIEW_GROUP_2X2_ROWS);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 0, 2, 2));
    TEST_ASSERT_EQUAL_UINT(2, cv.w);
    TEST_ASSERT_EQUAL_UINT(2, cv.h);
    TEST_ASSERT_EQUAL_INT16(0x000, cv.code[0][0]);
    TEST_ASSERT_EQUAL_INT16(0x001, cv.code[0][1]);
    TEST_ASSERT_EQUAL_INT16(0x002, cv.code[1][0]);
    TEST_ASSERT_EQUAL_INT16(0x003, cv.code[1][1]);
    TEST_ASSERT_EQUAL_INT16(-1, cv.code[0][2]);
    TEST_ASSERT_EQUAL_INT16(-1, cv.code[7][7]);
    TEST_ASSERT_EQUAL_UINT(4, mz1500_pcg_edit_canvas_chars(&cv));

    st_PCG_EDIT_CANVAS before = cv;
    TEST_ASSERT_FALSE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 0, 9, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 31, 0, 2, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 31, 1, 2));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 0, 0, 1));
    TEST_ASSERT_EQUAL_MEMORY(&before, &cv, sizeof(cv));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 24, 24, 8, 8));

    /* šířka 33: řádek 31 nese jen kód 3FFh ve sloupci 0, zbytek jsou prázdná místa */
    arr_build(33, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 31, 3, 1));
    TEST_ASSERT_EQUAL_INT16(0x3FF, cv.code[0][0]);
    TEST_ASSERT_EQUAL_INT16(-1, cv.code[0][1]);
    TEST_ASSERT_EQUAL_INT16(-1, cv.code[0][2]);
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_edit_canvas_chars(&cv));
}

static void test_put_get(void)
{
    st_PCG_EDIT_CANVAS cv;
    st_PCG_EDIT_SET ch;
    arr_build(32, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 0, 2, 1)); /* 000h, 001h */

    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_put(g_plane, &cv, 0, 0, 5, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x80, pb(0, 0x000, 0));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(1, 0x000, 0));
    TEST_ASSERT_EQUAL_HEX8(0x80, pb(2, 0x000, 0));
    TEST_ASSERT_EQUAL_UINT8(5, mz1500_pcg_edit_get(g_plane, &cv, 0, 0));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x000));

    /* bod (9, 3): znak 001h, bit 0x40 řádku 3; index 0Fh se maskuje na 7 */
    TEST_ASSERT_TRUE(mz1500_pcg_edit_put(g_plane, &cv, 9, 3, 0x0F, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x40, pb(0, 0x001, 3));
    TEST_ASSERT_EQUAL_HEX8(0x40, pb(1, 0x001, 3));
    TEST_ASSERT_EQUAL_HEX8(0x40, pb(2, 0x001, 3));
    TEST_ASSERT_EQUAL_UINT8(7, mz1500_pcg_edit_get(g_plane, &cv, 9, 3));
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_edit_set_count(&ch));

    /* stejný index znovu: množina se nemění */
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_put(g_plane, &cv, 9, 3, 7, &ch));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&ch));

    /* index 0 vynuluje všechny tři bity */
    TEST_ASSERT_TRUE(mz1500_pcg_edit_put(g_plane, &cv, 9, 3, 0, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0x001, 3));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(1, 0x001, 3));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(2, 0x001, 3));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x001));

    /* mimo plátno */
    memcpy(g_copy, g_plane, sizeof(g_plane));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_put(g_plane, &cv, 16, 0, 3, NULL));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_put(g_plane, &cv, -1, 0, 3, NULL));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_put(g_plane, &cv, 0, 8, 3, NULL));
    TEST_ASSERT_EQUAL_MEMORY(g_copy, g_plane, sizeof(g_plane));
    TEST_ASSERT_EQUAL_UINT8(PCG_EDIT_NONE, mz1500_pcg_edit_get(g_plane, &cv, 16, 0));
    TEST_ASSERT_EQUAL_UINT8(PCG_EDIT_NONE, mz1500_pcg_edit_get(g_plane, &cv, 0, -1));

    /* prázdné místo plátna */
    arr_build(33, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 31, 2, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_put(g_plane, &cv, 8, 0, 3, NULL));
    TEST_ASSERT_EQUAL_UINT8(PCG_EDIT_NONE, mz1500_pcg_edit_get(g_plane, &cv, 8, 0));
    TEST_ASSERT_EQUAL_MEMORY(g_copy, g_plane, sizeof(g_plane));
}

static void test_line_rect_fill(void)
{
    st_PCG_EDIT_CANVAS cv;
    st_PCG_EDIT_SET ch;
    arr_build(32, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 0, 1, 1)); /* 000h */

    /* Bresenham (0, 0) -> (7, 3): body (0,0) (1,0) (2,1) (3,1) (4,2) (5,2) (6,3) (7,3) */
    mz1500_pcg_edit_set_clear(&ch);
    mz1500_pcg_edit_line(g_plane, &cv, 0, 0, 7, 3, 1, &ch);
    TEST_ASSERT_EQUAL_HEX8(0xC0, pb(0, 0, 0));
    TEST_ASSERT_EQUAL_HEX8(0x30, pb(0, 0, 1));
    TEST_ASSERT_EQUAL_HEX8(0x0C, pb(0, 0, 2));
    TEST_ASSERT_EQUAL_HEX8(0x03, pb(0, 0, 3));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0, 4));
    TEST_ASSERT_EQUAL_UINT(8, count_index(&cv, 1));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x000));
    /* opačný směr dá tytéž body */
    memset(g_plane, 0, sizeof(g_plane));
    mz1500_pcg_edit_line(g_plane, &cv, 7, 3, 0, 0, 1, NULL);
    TEST_ASSERT_EQUAL_HEX8(0xC0, pb(0, 0, 0));
    TEST_ASSERT_EQUAL_HEX8(0x03, pb(0, 0, 3));
    TEST_ASSERT_EQUAL_UINT(8, count_index(&cv, 1));
    /* čára přes okraj: body mimo se přeskočí */
    memset(g_plane, 0, sizeof(g_plane));
    mz1500_pcg_edit_line(g_plane, &cv, -3, 2, 10, 2, 4, NULL);
    TEST_ASSERT_EQUAL_HEX8(0xFF, pb(2, 0, 2));
    TEST_ASSERT_EQUAL_UINT(8, count_index(&cv, 4));

    /* obdélník 4 x 3: obvod 10 bodů, plný 12; rohy v libovolném pořadí */
    memset(g_plane, 0, sizeof(g_plane));
    mz1500_pcg_edit_rect(g_plane, &cv, 4, 3, 1, 1, 2, false, NULL);
    TEST_ASSERT_EQUAL_UINT(10, count_index(&cv, 2));
    TEST_ASSERT_EQUAL_UINT8(0, mz1500_pcg_edit_get(g_plane, &cv, 2, 2));
    TEST_ASSERT_EQUAL_HEX8(0x78, pb(1, 0, 1));
    TEST_ASSERT_EQUAL_HEX8(0x48, pb(1, 0, 2));
    TEST_ASSERT_EQUAL_HEX8(0x78, pb(1, 0, 3));
    memset(g_plane, 0, sizeof(g_plane));
    mz1500_pcg_edit_rect(g_plane, &cv, 1, 1, 4, 3, 2, true, NULL);
    TEST_ASSERT_EQUAL_UINT(12, count_index(&cv, 2));

    /* výplň uzavřené oblasti nepřeteče přes obrys */
    memset(g_plane, 0, sizeof(g_plane));
    mz1500_pcg_edit_rect(g_plane, &cv, 0, 0, 5, 5, 1, false, NULL);
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_EQUAL_UINT(16, mz1500_pcg_edit_fill(g_plane, &cv, 2, 2, 6, &ch));
    TEST_ASSERT_EQUAL_UINT(16, count_index(&cv, 6));
    TEST_ASSERT_EQUAL_UINT(20, count_index(&cv, 1));
    TEST_ASSERT_EQUAL_UINT8(0, mz1500_pcg_edit_get(g_plane, &cv, 7, 7));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x000));
    /* stejný index = 0 a nic se nemění */
    memcpy(g_copy, g_plane, sizeof(g_plane));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_fill(g_plane, &cv, 2, 2, 6, NULL));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_fill(g_plane, &cv, 8, 0, 6, NULL));
    TEST_ASSERT_EQUAL_MEMORY(g_copy, g_plane, sizeof(g_plane));
    /* vnějšek obrysu: 64 - 36 = 28 bodů */
    TEST_ASSERT_EQUAL_UINT(28, mz1500_pcg_edit_fill(g_plane, &cv, 7, 7, 3, NULL));

    /* výplň nepřejde do prázdného místa: plátno 3FFh + dvě prázdná místa */
    memset(g_plane, 0, sizeof(g_plane));
    arr_build(33, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 31, 3, 1));
    TEST_ASSERT_EQUAL_UINT(64, mz1500_pcg_edit_fill(g_plane, &cv, 0, 0, 7, NULL));
    TEST_ASSERT_EQUAL_HEX8(0xFF, pb(0, 0x3FF, 7));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0x3FE, 7));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_fill(g_plane, &cv, 9, 0, 1, NULL));
}


/* ===== Transformace ===== */

/** @brief Nesymetrický vzor znaku 000h: modrá "Γ" vlevo nahoře, červený bod (2, 2). */
static void pattern_gamma(void)
{
    memset(g_plane, 0, sizeof(g_plane));
    g_plane[0][0] = 0xF0;
    g_plane[0][1] = 0x80;
    g_plane[1][2] = 0x20;
}

static void test_transform(void)
{
    st_PCG_EDIT_CANVAS cv;
    st_PCG_EDIT_SET ch;
    arr_build(32, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 0, 1, 1));

    /* FLIP_H */
    pattern_gamma();
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_FLIP_H, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x0F, pb(0, 0, 0));
    TEST_ASSERT_EQUAL_HEX8(0x01, pb(0, 0, 1));
    TEST_ASSERT_EQUAL_HEX8(0x04, pb(1, 0, 2));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x000));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_FLIP_H, NULL));
    memcpy(g_copy, g_plane, sizeof(g_plane));
    pattern_gamma();
    TEST_ASSERT_EQUAL_MEMORY(g_plane, g_copy, sizeof(g_plane));

    /* FLIP_V */
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_FLIP_V, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0, 0));
    TEST_ASSERT_EQUAL_HEX8(0x80, pb(0, 0, 6));
    TEST_ASSERT_EQUAL_HEX8(0xF0, pb(0, 0, 7));
    TEST_ASSERT_EQUAL_HEX8(0x20, pb(1, 0, 5));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(1, 0, 2));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_FLIP_V, NULL));
    TEST_ASSERT_EQUAL_MEMORY(g_copy, g_plane, sizeof(g_plane));

    /* ROTATE_CW: (x, y) <- (y, 7 - x); levý horní roh jde doprava nahoru */
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_ROTATE_CW, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x03, pb(0, 0, 0));
    TEST_ASSERT_EQUAL_HEX8(0x01, pb(0, 0, 1));
    TEST_ASSERT_EQUAL_HEX8(0x01, pb(0, 0, 2));
    TEST_ASSERT_EQUAL_HEX8(0x01, pb(0, 0, 3));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0, 4));
    TEST_ASSERT_EQUAL_HEX8(0x04, pb(1, 0, 2));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(1, 0, 5));
    for (int i = 0; i < 3; i++) TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_ROTATE_CW, NULL));
    TEST_ASSERT_EQUAL_MEMORY(g_copy, g_plane, sizeof(g_plane));

    /* otočení nečtvercového plátna se odmítne a nic nezmění */
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 0, 2, 1));
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_FALSE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_ROTATE_CW, &ch));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_transform(g_plane, &cv, (en_PCG_EDIT_XFORM)99, &ch));
    TEST_ASSERT_EQUAL_MEMORY(g_copy, g_plane, sizeof(g_plane));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&ch));

    /* SHIFT_LEFT nad 2 x 1: bod (0, 0) se objeví v (15, 0), tedy znak 001h bit 0x01 */
    memset(g_plane, 0, sizeof(g_plane));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_put(g_plane, &cv, 0, 0, 1, NULL));
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_SHIFT_LEFT, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0x000, 0));
    TEST_ASSERT_EQUAL_HEX8(0x01, pb(0, 0x001, 0));
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_edit_set_count(&ch));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_SHIFT_RIGHT, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x80, pb(0, 0x000, 0));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0x001, 0));
    /* SHIFT_UP: řádek 0 vstoupí dole, SHIFT_DOWN zpět */
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_SHIFT_UP, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0x000, 0));
    TEST_ASSERT_EQUAL_HEX8(0x80, pb(0, 0x000, 7));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_SHIFT_DOWN, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x80, pb(0, 0x000, 0));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(0, 0x000, 7));

    /* prázdné místo v plátně: bod do něj posunutý zmizí, z něj přijde 0 */
    memset(g_plane, 0, sizeof(g_plane));
    arr_build(33, PCG_VIEW_GROUP_NONE);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_canvas_from_sheet(&cv, &g_arr, 0, 31, 2, 1)); /* 3FFh, prázdné */
    TEST_ASSERT_TRUE(mz1500_pcg_edit_put(g_plane, &cv, 0, 0, 3, NULL));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_put(g_plane, &cv, 7, 0, 5, NULL));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_transform(g_plane, &cv, PCG_EDIT_SHIFT_RIGHT, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x40, pb(0, 0x3FF, 0));
    TEST_ASSERT_EQUAL_HEX8(0x40, pb(1, 0x3FF, 0));
    TEST_ASSERT_EQUAL_HEX8(0x00, pb(2, 0x3FF, 0));
}


/* ===== Vymazání, inverze, prohození ===== */

static void test_clear_invert_swap(void)
{
    st_PCG_EDIT_SET ch;
    uint8_t a[PCG_EDIT_CHAR_BYTES], b[PCG_EDIT_CHAR_BYTES], out[PCG_EDIT_CHAR_BYTES];
    for (unsigned i = 0; i < PCG_EDIT_CHAR_BYTES; i++) {
        a[i] = (uint8_t)(0x40 + i);
        b[i] = (uint8_t)(0x80 + i);
    }
    mz1500_pcg_edit_char_set(g_plane, 0x010, a, NULL);
    mz1500_pcg_edit_char_set(g_plane, 0x011, b, NULL);

    /* clear: 010h a 012h (012h je už nulový, do množiny nepatří); kód 500h se ignoruje */
    const uint16_t codes[] = {0x010, 0x012, 0x500};
    mz1500_pcg_edit_set_clear(&ch);
    mz1500_pcg_edit_clear(g_plane, codes, 3, &ch);
    mz1500_pcg_edit_char_get(g_plane, 0x010, out);
    for (unsigned i = 0; i < PCG_EDIT_CHAR_BYTES; i++) TEST_ASSERT_EQUAL_HEX8(0, out[i]);
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_edit_set_count(&ch));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x010));

    /* invert maska 2 = jen červená rovina */
    const uint16_t inv[] = {0x011};
    mz1500_pcg_edit_set_clear(&ch);
    mz1500_pcg_edit_invert(g_plane, inv, 1, 2, &ch);
    mz1500_pcg_edit_char_get(g_plane, 0x011, out);
    for (unsigned i = 0; i < 8; i++) {
        TEST_ASSERT_EQUAL_HEX8(b[i], out[i]);
        TEST_ASSERT_EQUAL_HEX8((uint8_t)(b[8 + i] ^ 0xFF), out[8 + i]);
        TEST_ASSERT_EQUAL_HEX8(b[16 + i], out[16 + i]);
    }
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x011));
    mz1500_pcg_edit_invert(g_plane, inv, 1, 2, NULL);
    mz1500_pcg_edit_char_get(g_plane, 0x011, out);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(b, out, PCG_EDIT_CHAR_BYTES);
    /* maska 7 nad nulovým znakem = samé 0FFh */
    const uint16_t inv0[] = {0x010};
    mz1500_pcg_edit_invert(g_plane, inv0, 1, 7, NULL);
    mz1500_pcg_edit_char_get(g_plane, 0x010, out);
    for (unsigned i = 0; i < PCG_EDIT_CHAR_BYTES; i++) TEST_ASSERT_EQUAL_HEX8(0xFF, out[i]);
    /* maska 0 nic nemění */
    mz1500_pcg_edit_set_clear(&ch);
    mz1500_pcg_edit_invert(g_plane, inv0, 1, 0, &ch);
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&ch));

    /* swap */
    mz1500_pcg_edit_char_set(g_plane, 0x010, a, NULL);
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_FALSE(mz1500_pcg_edit_swap(g_plane, 0x010, 0x010, &ch));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_swap(g_plane, 0x010, 0x400, &ch));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&ch));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_swap(g_plane, 0x010, 0x011, &ch));
    mz1500_pcg_edit_char_get(g_plane, 0x010, out);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(b, out, PCG_EDIT_CHAR_BYTES);
    mz1500_pcg_edit_char_get(g_plane, 0x011, out);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(a, out, PCG_EDIT_CHAR_BYTES);
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_edit_set_count(&ch));
    /* prohození dvou stejných znaků: true, nic se nezmění */
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_swap(g_plane, 0x020, 0x021, &ch));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&ch));
}


/* ===== Schránka ===== */

static void test_clipboard(void)
{
    st_PCG_EDIT_SET ch;
    uint8_t a[PCG_EDIT_CHAR_BYTES], b[PCG_EDIT_CHAR_BYTES], m[PCG_EDIT_CHAR_BYTES], out[PCG_EDIT_CHAR_BYTES];
    for (unsigned i = 0; i < PCG_EDIT_CHAR_BYTES; i++) {
        a[i] = (uint8_t)(0x40 + i);
        b[i] = (uint8_t)(0x80 + i);
        m[i] = 0x5A;
    }
    arr_build(32, PCG_VIEW_GROUP_NONE);
    mz1500_pcg_edit_char_set(g_plane, 0x000, a, NULL);
    mz1500_pcg_edit_char_set(g_plane, 0x001, b, NULL);

    /* kopie 2 x 1 a vložení na (4, 2) = kódy 044h a 045h */
    TEST_ASSERT_TRUE(mz1500_pcg_edit_clip_copy(&g_clip, g_plane, &g_arr, 0, 0, 2, 1));
    TEST_ASSERT_TRUE(g_clip.valid);
    TEST_ASSERT_EQUAL_UINT(2, g_clip.w);
    TEST_ASSERT_EQUAL_UINT(1, g_clip.h);
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_clip_paste(&g_clip, g_plane, &g_arr, 4, 2, &ch));
    mz1500_pcg_edit_char_get(g_plane, 0x044, out);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(a, out, PCG_EDIT_CHAR_BYTES);
    mz1500_pcg_edit_char_get(g_plane, 0x045, out);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(b, out, PCG_EDIT_CHAR_BYTES);
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_edit_set_count(&ch));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x044));

    /* tvar přes okraj archu: false a nic se nezmění */
    memcpy(g_copy, g_plane, sizeof(g_plane));
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_FALSE(mz1500_pcg_edit_clip_paste(&g_clip, g_plane, &g_arr, 31, 0, &ch));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_clip_paste(&g_clip, g_plane, &g_arr, 0, 32, &ch));
    TEST_ASSERT_EQUAL_MEMORY(g_copy, g_plane, sizeof(g_plane));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&ch));

    /* pozice s has == 0 cíl nemění: arch 33, kopie (0, 31) 2 x 1 = 3FFh a prázdné místo */
    arr_build(33, PCG_VIEW_GROUP_NONE);
    mz1500_pcg_edit_char_set(g_plane, 0x3FF, b, NULL);
    mz1500_pcg_edit_char_set(g_plane, 0x001, m, NULL);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_clip_copy(&g_clip, g_plane, &g_arr, 0, 31, 2, 1));
    TEST_ASSERT_EQUAL_UINT8(1, g_clip.has[0]);
    TEST_ASSERT_EQUAL_UINT8(0, g_clip.has[1]);
    TEST_ASSERT_TRUE(mz1500_pcg_edit_clip_paste(&g_clip, g_plane, &g_arr, 0, 0, NULL));
    mz1500_pcg_edit_char_get(g_plane, 0x000, out);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(b, out, PCG_EDIT_CHAR_BYTES);
    mz1500_pcg_edit_char_get(g_plane, 0x001, out);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(m, out, PCG_EDIT_CHAR_BYTES);
    /* vložení do prázdného místa archu: cíl (1, 31) je prázdné, vloží se nic */
    memcpy(g_copy, g_plane, sizeof(g_plane));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_clip_paste(&g_clip, g_plane, &g_arr, 1, 31, NULL));
    TEST_ASSERT_EQUAL_MEMORY(g_copy, g_plane, sizeof(g_plane));

    /* 33 x 32 pozic = 1056 > 1024: false a schránka se nemění */
    st_PCG_EDIT_CLIP *before = &g_clip;
    unsigned bw = before->w;
    TEST_ASSERT_FALSE(mz1500_pcg_edit_clip_copy(&g_clip, g_plane, &g_arr, 0, 0, 33, 32));
    TEST_ASSERT_EQUAL_UINT(bw, g_clip.w);
    TEST_ASSERT_TRUE(g_clip.valid);
    TEST_ASSERT_FALSE(mz1500_pcg_edit_clip_copy(&g_clip, g_plane, &g_arr, 32, 0, 2, 1));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_clip_copy(&g_clip, g_plane, &g_arr, 0, 0, 0, 1));
    /* 32 x 32 = 1024 projde */
    TEST_ASSERT_TRUE(mz1500_pcg_edit_clip_copy(&g_clip, g_plane, &g_arr, 0, 0, 32, 32));
    TEST_ASSERT_EQUAL_UINT(32, g_clip.w);

    /* prázdná schránka: false */
    memset(&g_clip, 0, sizeof(g_clip));
    TEST_ASSERT_FALSE(mz1500_pcg_edit_clip_paste(&g_clip, g_plane, &g_arr, 0, 0, NULL));
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_set_basic_and_runs);
    RUN_TEST(test_char_get_set);
    RUN_TEST(test_canvas_from_sheet);
    RUN_TEST(test_put_get);
    RUN_TEST(test_line_rect_fill);
    RUN_TEST(test_transform);
    RUN_TEST(test_clear_invert_swap);
    RUN_TEST(test_clipboard);
    return UNITY_END();
}
