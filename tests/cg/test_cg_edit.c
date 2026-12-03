/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_cg_edit.c
 * @brief Testy čistého modulu editace znaků (cg_edit.c) pro okno Character Generator.
 *
 * Pokrytí:
 *  - množina znaků (add, has, count, union, úseky včetně meze CG_EDIT_RUNS_MAX);
 *  - plátno z archu (přes hranici sad, prázdné místo, neplatné obdélníky);
 *  - bod plátna v obou pořadích bitů, čára, obdélník, výplň;
 *  - transformace (zrcadla, otočení, posun s rotací, prázdné místo);
 *  - vymazání, inverze, prohození, kopie z předlohy (protějšky, pořadí bitů);
 *  - schránka (kopie a vložení, převod pořadí bitů, okraj archu, pozice bez znaku).
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH. Vzory znaků jsou vlastní,
 * hodnoty spočítané ručně a zapsané jako literály.
 */

#include "unity.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "emulator/debugger/cg/cg_edit.h"

void setUp(void)
{
}

void tearDown(void)
{
}

/** @brief Data sady pro testy (512 znaků po 8 bajtech). */
static uint8_t s_buf[CG_CHARS_MAX * CG_CHAR_BYTES];

/**
 * @brief Sada nad s_buf (vynulovanou).
 * @param chars Počet znaků.
 * @param order Pořadí bitů.
 * @return Sada.
 */
static st_CG_DATA data_new(unsigned chars, en_CG_BITORDER order)
{
    memset(s_buf, 0, sizeof(s_buf));
    st_CG_DATA d = {s_buf, chars, order};
    return d;
}

/**
 * @brief Pohled pro čtení na zapisovatelnou sadu.
 * @param d Sada.
 * @return Sada pro čtení.
 */
static st_CG_FONT font_of(const st_CG_DATA *d)
{
    st_CG_FONT f = {d->data, d->chars, d->order};
    return f;
}

/**
 * @brief Plátno w x h se znaky po řádcích pozic od @p first (bez prázdných míst).
 * @param w     Šířka ve znacích.
 * @param h     Výška ve znacích.
 * @param first Index prvního znaku; další pozice po jedné.
 * @return Plátno.
 */
static st_CG_CANVAS canvas_seq(unsigned w, unsigned h, int first)
{
    st_CG_CANVAS cv;
    cv.w = w;
    cv.h = h;
    for (unsigned y = 0; y < CG_EDIT_CANVAS_MAX; y++)
        for (unsigned x = 0; x < CG_EDIT_CANVAS_MAX; x++) cv.ch[y][x] = (x < w && y < h) ? (int16_t)(first + (int)(y * w + x)) : (int16_t)-1;
    return cv;
}

/** @brief Množina: add / has / count, mez indexu, sjednocení a úseky. */
static void test_charset(void)
{
    st_CG_CHARSET s;
    cg_charset_clear(&s);
    TEST_ASSERT_EQUAL_UINT(0, cg_charset_count(&s));
    st_CG_RUN runs[CG_EDIT_RUNS_MAX];
    TEST_ASSERT_EQUAL_UINT(0, cg_charset_runs(&s, runs));
    cg_charset_add(&s, 0);
    cg_charset_add(&s, 1);
    cg_charset_add(&s, 2);
    cg_charset_add(&s, 5);
    cg_charset_add(&s, 511);
    cg_charset_add(&s, 512); /* mimo rozsah: ignoruje se */
    TEST_ASSERT_EQUAL_UINT(5, cg_charset_count(&s));
    TEST_ASSERT_TRUE(cg_charset_has(&s, 5));
    TEST_ASSERT_FALSE(cg_charset_has(&s, 4));
    TEST_ASSERT_FALSE(cg_charset_has(&s, 512));
    TEST_ASSERT_EQUAL_UINT(3, cg_charset_runs(&s, runs));
    TEST_ASSERT_EQUAL_UINT16(0, runs[0].first);
    TEST_ASSERT_EQUAL_UINT16(3, runs[0].count);
    TEST_ASSERT_EQUAL_UINT16(5, runs[1].first);
    TEST_ASSERT_EQUAL_UINT16(1, runs[1].count);
    TEST_ASSERT_EQUAL_UINT16(511, runs[2].first);
    TEST_ASSERT_EQUAL_UINT16(1, runs[2].count);

    st_CG_CHARSET t;
    cg_charset_clear(&t);
    cg_charset_add(&t, 3);
    cg_charset_add(&t, 4);
    cg_charset_union(&s, &t);
    TEST_ASSERT_EQUAL_UINT(7, cg_charset_count(&s));
    TEST_ASSERT_EQUAL_UINT(2, cg_charset_runs(&s, runs)); /* (0, 6), (511, 1) */
    TEST_ASSERT_EQUAL_UINT16(6, runs[0].count);

    st_CG_CHARSET all;
    cg_charset_clear(&all);
    for (unsigned c = 0; c < CG_CHARS_MAX; c++) cg_charset_add(&all, c);
    TEST_ASSERT_EQUAL_UINT(1, cg_charset_runs(&all, runs));
    TEST_ASSERT_EQUAL_UINT16(0, runs[0].first);
    TEST_ASSERT_EQUAL_UINT16(512, runs[0].count);

    st_CG_CHARSET odd;
    cg_charset_clear(&odd);
    for (unsigned c = 0; c < CG_CHARS_MAX; c += 2) cg_charset_add(&odd, c);
    TEST_ASSERT_EQUAL_UINT(256, cg_charset_runs(&odd, runs));
    TEST_ASSERT_EQUAL_UINT16(510, runs[255].first);
}

/** @brief Plátno z archu: 2 x 2, přes hranici sad, 9 x 1 a přes okraj false, prázdné místo -1. */
static void test_canvas_from_sheet(void)
{
    const st_CG_SHEET s = {2, 256, 32, CG_SETS_STACKED};
    st_CG_CANVAS cv;
    TEST_ASSERT_TRUE(cg_canvas_from_sheet(&cv, &s, 0, 0, 2, 2));
    TEST_ASSERT_EQUAL_UINT(2, cv.w);
    TEST_ASSERT_EQUAL_UINT(2, cv.h);
    TEST_ASSERT_EQUAL_INT16(0, cv.ch[0][0]);
    TEST_ASSERT_EQUAL_INT16(1, cv.ch[0][1]);
    TEST_ASSERT_EQUAL_INT16(32, cv.ch[1][0]);
    TEST_ASSERT_EQUAL_INT16(33, cv.ch[1][1]);
    TEST_ASSERT_EQUAL_INT16(-1, cv.ch[0][2]);
    TEST_ASSERT_EQUAL_INT16(-1, cv.ch[2][0]);
    TEST_ASSERT_EQUAL_UINT(4, cg_canvas_chars(&cv));

    TEST_ASSERT_TRUE(cg_canvas_from_sheet(&cv, &s, 0, 7, 1, 2));
    TEST_ASSERT_EQUAL_INT16(224, cv.ch[0][0]);
    TEST_ASSERT_EQUAL_INT16(256, cv.ch[1][0]);

    const st_CG_CANVAS keep = cv;
    TEST_ASSERT_FALSE(cg_canvas_from_sheet(&cv, &s, 0, 0, 9, 1));
    TEST_ASSERT_FALSE(cg_canvas_from_sheet(&cv, &s, 31, 0, 2, 1));
    TEST_ASSERT_FALSE(cg_canvas_from_sheet(&cv, &s, 0, 15, 1, 2));
    TEST_ASSERT_FALSE(cg_canvas_from_sheet(&cv, &s, 0, 0, 0, 1));
    TEST_ASSERT_EQUAL_MEMORY(&keep, &cv, sizeof(cv));

    const st_CG_SHEET t = {1, 100, 32, CG_SETS_STACKED};
    TEST_ASSERT_TRUE(cg_canvas_from_sheet(&cv, &t, 3, 3, 2, 1));
    TEST_ASSERT_EQUAL_INT16(99, cv.ch[0][0]);
    TEST_ASSERT_EQUAL_INT16(-1, cv.ch[0][1]);
    TEST_ASSERT_EQUAL_UINT(1, cg_canvas_chars(&cv));
}

/** @brief Bod plátna v obou pořadích bitů, mez plochy, množina změněných znaků. */
static void test_put_get(void)
{
    st_CG_DATA d = data_new(512, CG_BIT0_LEFT);
    const st_CG_CANVAS cv = canvas_seq(2, 1, 0);
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    TEST_ASSERT_TRUE(cg_edit_put(&d, &cv, 0, 0, true, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x01, s_buf[0]);
    TEST_ASSERT_TRUE(cg_edit_put(&d, &cv, 9, 3, true, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x02, s_buf[8 + 3]);
    TEST_ASSERT_EQUAL_UINT(2, cg_charset_count(&ch));
    const st_CG_FONT f = font_of(&d);
    TEST_ASSERT_EQUAL_INT(1, cg_edit_get(&f, &cv, 9, 3));
    TEST_ASSERT_EQUAL_INT(0, cg_edit_get(&f, &cv, 8, 3));
    TEST_ASSERT_EQUAL_INT(-1, cg_edit_get(&f, &cv, 16, 0));
    TEST_ASSERT_EQUAL_INT(-1, cg_edit_get(&f, &cv, 0, 8));
    TEST_ASSERT_EQUAL_INT(-1, cg_edit_get(&f, &cv, -1, 0));

    /* stejná hodnota: znak se do množiny nepřidá */
    cg_charset_clear(&ch);
    TEST_ASSERT_TRUE(cg_edit_put(&d, &cv, 0, 0, true, &ch));
    TEST_ASSERT_EQUAL_UINT(0, cg_charset_count(&ch));
    TEST_ASSERT_TRUE(cg_edit_put(&d, &cv, 9, 3, false, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x00, s_buf[8 + 3]);
    TEST_ASSERT_TRUE(cg_charset_has(&ch, 1));
    TEST_ASSERT_FALSE(cg_edit_put(&d, &cv, 16, 0, true, NULL));
    TEST_ASSERT_FALSE(cg_edit_put(&d, &cv, -1, 0, true, NULL));

    /* levý bod v bitu 7 */
    st_CG_DATA d7 = data_new(512, CG_BIT7_LEFT);
    TEST_ASSERT_TRUE(cg_edit_put(&d7, &cv, 0, 0, true, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x80, s_buf[0]);
    TEST_ASSERT_TRUE(cg_edit_put(&d7, &cv, 9, 3, true, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x40, s_buf[8 + 3]);

    /* prázdné místo a znak mimo sadu */
    st_CG_CANVAS e = canvas_seq(2, 1, 0);
    e.ch[0][1] = -1;
    TEST_ASSERT_FALSE(cg_edit_put(&d7, &e, 9, 0, true, NULL));
    st_CG_DATA small = data_new(1, CG_BIT0_LEFT);
    TEST_ASSERT_FALSE(cg_edit_put(&small, &cv, 9, 0, true, NULL));
    const st_CG_FONT fs = font_of(&small);
    TEST_ASSERT_EQUAL_INT(-1, cg_edit_get(&fs, &cv, 9, 0));
}

/**
 * @brief Počet svítících bodů znaku 0 (bit 0 vlevo).
 * @return Počet bodů.
 */
static unsigned dots0(void)
{
    unsigned n = 0;
    for (unsigned y = 0; y < 8; y++)
        for (unsigned b = s_buf[y]; b; b &= b - 1u) n++;
    return n;
}

/** @brief Čára (0, 0) -> (7, 3), obdélník (obvod 10, plný 12), výplň uzavřené oblasti a prázdné místo. */
static void test_line_rect_fill(void)
{
    st_CG_DATA d = data_new(512, CG_BIT0_LEFT);
    const st_CG_CANVAS cv = canvas_seq(1, 1, 0);
    cg_edit_line(&d, &cv, 0, 0, 7, 3, true, NULL);
    /* body (0,0) (1,0) (2,1) (3,1) (4,2) (5,2) (6,3) (7,3) */
    const uint8_t line[8] = {0x03, 0x0C, 0x30, 0xC0, 0, 0, 0, 0};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(line, s_buf, 8);

    d = data_new(512, CG_BIT0_LEFT);
    cg_edit_rect(&d, &cv, 4, 3, 1, 1, true, false, NULL); /* rohy v opačném pořadí */
    TEST_ASSERT_EQUAL_UINT(10, dots0());
    const uint8_t rect[8] = {0, 0x1E, 0x12, 0x1E, 0, 0, 0, 0};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(rect, s_buf, 8);
    d = data_new(512, CG_BIT0_LEFT);
    cg_edit_rect(&d, &cv, 1, 1, 4, 3, true, true, NULL);
    TEST_ASSERT_EQUAL_UINT(12, dots0());

    /* výplň uvnitř obrysu 6 x 6: 16 bodů, obrys ani okolí se nemění */
    d = data_new(512, CG_BIT0_LEFT);
    cg_edit_rect(&d, &cv, 0, 0, 5, 5, true, false, NULL);
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    TEST_ASSERT_EQUAL_UINT(16, cg_edit_fill(&d, &cv, 2, 2, true, &ch));
    const uint8_t filled[8] = {0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0, 0};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(filled, s_buf, 8);
    TEST_ASSERT_TRUE(cg_charset_has(&ch, 0));
    /* start s cílovou hodnotou nic */
    TEST_ASSERT_EQUAL_UINT(0, cg_edit_fill(&d, &cv, 2, 2, true, NULL));
    /* výplň pozadím nad plnou oblastí ji vymaže */
    TEST_ASSERT_EQUAL_UINT(36, cg_edit_fill(&d, &cv, 0, 0, false, NULL));
    TEST_ASSERT_EQUAL_UINT(0, dots0());

    /* přes prázdné místo nepřejde: plátno 2 x 1 s prázdnou pravou pozicí */
    d = data_new(512, CG_BIT0_LEFT);
    st_CG_CANVAS e = canvas_seq(2, 1, 0);
    e.ch[0][1] = -1;
    TEST_ASSERT_EQUAL_UINT(64, cg_edit_fill(&d, &e, 3, 3, true, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x00, s_buf[8]);
    TEST_ASSERT_EQUAL_UINT(0, cg_edit_fill(&d, &e, 12, 3, true, NULL));
    TEST_ASSERT_EQUAL_UINT(0, cg_edit_fill(&d, &e, -1, 0, true, NULL));
}

/** @brief Zrcadla, otočení (nesymetrický vzor, čtyřikrát = původní), posun s rotací a prázdné místo. */
static void test_transform(void)
{
    static const uint8_t pat[8] = {0x01, 0x03, 0, 0, 0, 0, 0, 0x10};
    const st_CG_CANVAS cv = canvas_seq(1, 1, 0);
    st_CG_DATA d = data_new(512, CG_BIT0_LEFT);
    memcpy(s_buf, pat, 8);
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &cv, CG_XFORM_FLIP_H, &ch));
    const uint8_t fh[8] = {0x80, 0xC0, 0, 0, 0, 0, 0, 0x08};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(fh, s_buf, 8);
    TEST_ASSERT_TRUE(cg_charset_has(&ch, 0));
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &cv, CG_XFORM_FLIP_H, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(pat, s_buf, 8);
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &cv, CG_XFORM_FLIP_V, NULL));
    const uint8_t fv[8] = {0x10, 0, 0, 0, 0, 0, 0x03, 0x01};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(fv, s_buf, 8);
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &cv, CG_XFORM_FLIP_V, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(pat, s_buf, 8);
    for (int i = 0; i < 4; i++) TEST_ASSERT_TRUE(cg_edit_transform(&d, &cv, CG_XFORM_ROTATE_CW, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(pat, s_buf, 8);

    /* otočení nesymetrického vzoru: body (0,0) (1,0) (2,0) (0,1) -> (7,0) (7,1) (7,2) (6,0) */
    static const uint8_t r_in[8] = {0x07, 0x01, 0, 0, 0, 0, 0, 0};
    static const uint8_t r_out[8] = {0xC0, 0x80, 0x80, 0, 0, 0, 0, 0};
    memcpy(s_buf, r_in, 8);
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &cv, CG_XFORM_ROTATE_CW, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(r_out, s_buf, 8);

    /* plátno 2 x 1: otočení nejde a nic se nezmění */
    const st_CG_CANVAS wide = canvas_seq(2, 1, 0);
    d = data_new(512, CG_BIT0_LEFT);
    s_buf[0] = 0x01;
    cg_charset_clear(&ch);
    TEST_ASSERT_FALSE(cg_edit_transform(&d, &wide, CG_XFORM_ROTATE_CW, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x01, s_buf[0]);
    TEST_ASSERT_EQUAL_UINT(0, cg_charset_count(&ch));
    /* posun doleva: bod (0, 0) se objeví v (15, 0) */
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &wide, CG_XFORM_SHIFT_LEFT, &ch));
    TEST_ASSERT_EQUAL_HEX8(0x00, s_buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x80, s_buf[8]);
    TEST_ASSERT_EQUAL_UINT(2, cg_charset_count(&ch));
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &wide, CG_XFORM_SHIFT_RIGHT, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x01, s_buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, s_buf[8]);
    /* posun nahoru a dolů s rotací */
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &wide, CG_XFORM_SHIFT_UP, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x01, s_buf[7]);
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &wide, CG_XFORM_SHIFT_DOWN, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x01, s_buf[0]);

    /* prázdné místo: bod posunutý do něj zmizí, z něj přijde 0 */
    st_CG_CANVAS e = canvas_seq(2, 1, 0);
    e.ch[0][1] = -1;
    d = data_new(512, CG_BIT0_LEFT);
    s_buf[0] = 0x80; /* bod (7, 0) */
    s_buf[8] = 0xFF; /* znak 1 není na plátně: nesmí se změnit */
    TEST_ASSERT_TRUE(cg_edit_transform(&d, &e, CG_XFORM_SHIFT_RIGHT, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x00, s_buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, s_buf[8]);
    TEST_ASSERT_FALSE(cg_edit_transform(&d, &e, (en_CG_XFORM)99, NULL));
}

/** @brief Vymazání, inverze (dvakrát = původní), prohození; množina změn jen při skutečné změně. */
static void test_clear_invert_swap(void)
{
    st_CG_DATA d = data_new(512, CG_BIT0_LEFT);
    for (unsigned i = 0; i < 8; i++) {
        s_buf[i] = (uint8_t)(0x11u * (i + 1u));
        s_buf[8 + i] = (uint8_t)(0xA0u + i);
    }
    uint8_t orig[24];
    memcpy(orig, s_buf, sizeof(orig));
    const uint16_t list[3] = {0, 1, 2};
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    cg_edit_invert(&d, list, 2, &ch);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)~orig[0], s_buf[0]);
    TEST_ASSERT_EQUAL_UINT(2, cg_charset_count(&ch));
    cg_edit_invert(&d, list, 2, NULL);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, s_buf, 24);

    cg_charset_clear(&ch);
    TEST_ASSERT_FALSE(cg_edit_swap(&d, 1, 1, &ch));
    TEST_ASSERT_FALSE(cg_edit_swap(&d, 0, 512, &ch));
    TEST_ASSERT_EQUAL_UINT(0, cg_charset_count(&ch));
    TEST_ASSERT_TRUE(cg_edit_swap(&d, 0, 1, &ch));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&orig[8], &s_buf[0], 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&orig[0], &s_buf[8], 8);
    TEST_ASSERT_EQUAL_UINT(2, cg_charset_count(&ch));
    /* prohození dvou shodných (prázdných) znaků nic nezmění */
    cg_charset_clear(&ch);
    TEST_ASSERT_TRUE(cg_edit_swap(&d, 2, 3, &ch));
    TEST_ASSERT_EQUAL_UINT(0, cg_charset_count(&ch));

    cg_charset_clear(&ch);
    cg_edit_clear(&d, list, 3, &ch); /* znak 2 je prázdný: do množiny nepatří */
    TEST_ASSERT_EQUAL_UINT(2, cg_charset_count(&ch));
    TEST_ASSERT_FALSE(cg_charset_has(&ch, 2));
    TEST_ASSERT_EACH_EQUAL_HEX8(0, s_buf, 24);
}

/** @brief Kopie z předlohy: protějšek na offsetu 400h, obrácené pořadí bitů, protějšek mimo předlohu, shodný znak. */
static void test_copy_from(void)
{
    static uint8_t ref[0x1000];
    for (unsigned i = 0; i < sizeof(ref); i++) ref[i] = (uint8_t)(i * 7u + 3u);
    static uint16_t ref_of[CG_CHARS_MAX];
    for (unsigned c = 0; c < 128; c++) ref_of[c] = (uint16_t)((0x80u + c) * 8u);
    st_CG_DATA d = data_new(128, CG_BIT0_LEFT);
    const uint16_t list[2] = {0, 1};
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    TEST_ASSERT_EQUAL_UINT(2, cg_edit_copy_from(&d, list, 2, ref, sizeof(ref), CG_BIT0_LEFT, ref_of, &ch));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&ref[0x400], s_buf, 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&ref[0x408], &s_buf[8], 8);
    TEST_ASSERT_EQUAL_UINT(2, cg_charset_count(&ch));
    /* shodné znaky se nepočítají */
    TEST_ASSERT_EQUAL_UINT(0, cg_edit_copy_from(&d, list, 2, ref, sizeof(ref), CG_BIT0_LEFT, ref_of, NULL));
    /* opačné pořadí bitů předlohy: bajty bitově obrácené */
    TEST_ASSERT_EQUAL_UINT(2, cg_edit_copy_from(&d, list, 2, ref, sizeof(ref), CG_BIT7_LEFT, ref_of, NULL));
    for (unsigned i = 0; i < 8; i++) TEST_ASSERT_EQUAL_HEX8(cg_glyph_reverse(ref[0x400 + i]), s_buf[i]);
    /* protějšek mimo předlohu se přeskočí */
    d = data_new(128, CG_BIT0_LEFT);
    TEST_ASSERT_EQUAL_UINT(0, cg_edit_copy_from(&d, list, 2, ref, 0x400, CG_BIT0_LEFT, ref_of, NULL));
    TEST_ASSERT_EACH_EQUAL_HEX8(0, s_buf, 16);
    /* bez ref_of protějšek c * 8 */
    TEST_ASSERT_EQUAL_UINT(1, cg_edit_copy_from(&d, &list[1], 1, ref, sizeof(ref), CG_BIT0_LEFT, NULL, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&ref[8], &s_buf[8], 8);
}

/** @brief Schránka: kopie a vložení, převod pořadí bitů, tvar přes okraj, pozice bez znaku, příliš velký obdélník. */
static void test_clip(void)
{
    static st_CG_CLIP clip;
    memset(&clip, 0, sizeof(clip));
    const st_CG_SHEET s = {1, 512, 32, CG_SETS_STACKED};
    st_CG_DATA d = data_new(512, CG_BIT0_LEFT);
    for (unsigned i = 0; i < 16; i++) s_buf[i] = (uint8_t)(0x31u + i * 5u);
    const st_CG_FONT f = font_of(&d);
    TEST_ASSERT_TRUE(cg_clip_copy(&clip, &f, &s, 0, 0, 2, 1));
    TEST_ASSERT_TRUE(clip.valid);
    TEST_ASSERT_EQUAL_UINT(2, clip.w);
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    TEST_ASSERT_TRUE(cg_clip_paste(&clip, &d, &s, 4, 0, &ch));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&s_buf[0], &s_buf[4 * 8], 16);
    TEST_ASSERT_EQUAL_UINT(2, cg_charset_count(&ch));
    TEST_ASSERT_TRUE(cg_charset_has(&ch, 4));

    /* tvar přes okraj archu: nic se nezmění */
    uint8_t keep[CG_CHARS_MAX * CG_CHAR_BYTES];
    memcpy(keep, s_buf, sizeof(keep));
    TEST_ASSERT_FALSE(cg_clip_paste(&clip, &d, &s, 31, 0, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(keep, s_buf, sizeof(keep));

    /* kopie ze sady s bitem 7 vlevo, vložení do sady s bitem 0 vlevo: bajty obrácené, obraz stejný */
    static uint8_t src7[CG_CHAR_BYTES * 2];
    for (unsigned i = 0; i < sizeof(src7); i++) src7[i] = (uint8_t)(0x13u * (i + 1u));
    const st_CG_FONT f7 = {src7, 2, CG_BIT7_LEFT};
    const st_CG_SHEET s2 = {1, 2, 4, CG_SETS_STACKED};
    TEST_ASSERT_TRUE(cg_clip_copy(&clip, &f7, &s2, 0, 0, 1, 1));
    d = data_new(512, CG_BIT0_LEFT);
    TEST_ASSERT_TRUE(cg_clip_paste(&clip, &d, &s, 0, 0, NULL));
    const st_CG_FONT f0 = font_of(&d);
    for (unsigned y = 0; y < 8; y++) {
        TEST_ASSERT_EQUAL_HEX8(cg_glyph_reverse(src7[y]), s_buf[y]);
        for (unsigned x = 0; x < 8; x++) TEST_ASSERT_EQUAL(cg_glyph_dot(&f7, 0, x, y), cg_glyph_dot(&f0, 0, x, y));
    }
    /* vložení do sady s bitem 7 vlevo: bajty jako ve zdroji */
    st_CG_DATA d7 = data_new(512, CG_BIT7_LEFT);
    TEST_ASSERT_TRUE(cg_clip_paste(&clip, &d7, &s, 0, 0, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(src7, s_buf, 8);

    /* pozice bez znaku (prázdné místo) cíl nemění */
    const st_CG_SHEET t = {1, 100, 32, CG_SETS_STACKED};
    d = data_new(100, CG_BIT0_LEFT);
    memset(&s_buf[99 * 8], 0x5A, 8);
    memset(&s_buf[1 * 8], 0xC3, 8);
    const st_CG_FONT ft = font_of(&d);
    TEST_ASSERT_TRUE(cg_clip_copy(&clip, &ft, &t, 3, 3, 2, 1));
    TEST_ASSERT_EQUAL_UINT8(1, clip.has[0]);
    TEST_ASSERT_EQUAL_UINT8(0, clip.has[1]);
    TEST_ASSERT_TRUE(cg_clip_paste(&clip, &d, &t, 0, 0, NULL));
    TEST_ASSERT_EACH_EQUAL_HEX8(0x5A, s_buf, 8);
    TEST_ASSERT_EACH_EQUAL_HEX8(0xC3, &s_buf[8], 8);

    /* obdélník přes okraj nebo s víc než 512 pozicemi: schránka se nemění */
    const st_CG_CLIP before = clip;
    TEST_ASSERT_FALSE(cg_clip_copy(&clip, &ft, &t, 31, 0, 2, 1));
    const st_CG_SHEET big = {2, 256, 60, CG_SETS_SIDE}; /* 120 x 5 = 600 pozic */
    TEST_ASSERT_TRUE(cg_sheet_valid(&big));
    st_CG_DATA db = data_new(512, CG_BIT0_LEFT);
    const st_CG_FONT fb = font_of(&db);
    TEST_ASSERT_FALSE(cg_clip_copy(&clip, &fb, &big, 0, 0, 120, 5));
    TEST_ASSERT_EQUAL_MEMORY(&before, &clip, sizeof(clip));
    /* prázdná schránka nejde vložit */
    static st_CG_CLIP empty;
    memset(&empty, 0, sizeof(empty));
    TEST_ASSERT_FALSE(cg_clip_paste(&empty, &db, &s, 0, 0, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_charset);
    RUN_TEST(test_canvas_from_sheet);
    RUN_TEST(test_put_get);
    RUN_TEST(test_line_rect_fill);
    RUN_TEST(test_transform);
    RUN_TEST(test_clear_invert_swap);
    RUN_TEST(test_copy_from);
    RUN_TEST(test_clip);
    return UNITY_END();
}
