/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_cg_undo.c
 * @brief Testy zásobníku změn znaků (cg_undo.c) pro okno Character Generator.
 *
 * Pokrytí: krok bez změny, uložení jen změněných znaků, návrat a zopakování (dvoufázově),
 * zahození kroků k zopakování, mez paměti (odstranění nejstaršího, krok větší než mez),
 * značka cíle, konflikty, krok se znakem mimo data, uvolnění a opětovné použití, sto kroků.
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH. Nástroj na úniky paměti
 * v prostředí sestavení není; sto vložení a uvolnění test jen projde bez pádu.
 */

#include "unity.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "emulator/debugger/cg/cg_undo.h"

/** @brief Počet znaků dat testu. */
#define T_CHARS 16u

/** @brief Data před změnou. */
static uint8_t s_before[T_CHARS * 8];
/** @brief Data po změně. */
static uint8_t s_after[T_CHARS * 8];
/** @brief Zásobník testu. */
static st_CG_UNDO s_u;

void setUp(void)
{
    for (unsigned i = 0; i < sizeof(s_before); i++) s_before[i] = (uint8_t)(i * 3u + 1u);
    memcpy(s_after, s_before, sizeof(s_after));
    cg_undo_init(&s_u, CG_UNDO_DEFAULT_LIMIT);
}

void tearDown(void)
{
    cg_undo_free(&s_u);
}

/**
 * @brief Množina s jedním nebo dvěma znaky.
 * @param a První znak.
 * @param b Druhý znak (-1 = žádný).
 * @return Množina.
 */
static st_CG_CHARSET set_of(unsigned a, int b)
{
    st_CG_CHARSET s;
    cg_charset_clear(&s);
    cg_charset_add(&s, a);
    if (b >= 0) cg_charset_add(&s, (unsigned)b);
    return s;
}

/** @brief Krok bez změny se neuloží a kroky k zopakování zůstanou. */
static void test_push_no_change_keeps_redo(void)
{
    s_after[3 * 8] ^= 0x01u;
    st_CG_CHARSET s = set_of(3, -1);
    TEST_ASSERT_TRUE(cg_undo_push(&s_u, "Draw", 0, s_before, s_after, T_CHARS, &s));
    uint8_t data[T_CHARS * 8];
    memcpy(data, s_after, sizeof(data));
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    TEST_ASSERT_TRUE(cg_undo_apply(&s_u, false, data, T_CHARS, &ch));
    cg_undo_step(&s_u, false);
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_count(&s_u, true));
    /* krok bez rozdílu */
    TEST_ASSERT_FALSE(cg_undo_push(&s_u, "Clear", 0, s_before, s_before, T_CHARS, &s));
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_count(&s_u, true));
    TEST_ASSERT_EQUAL_UINT(0, cg_undo_count(&s_u, false));
}

/** @brief Ze dvou znaků množiny (jeden beze změny) se uloží jen jeden; apply undo / redo a changed. */
static void test_push_apply_step(void)
{
    s_after[5 * 8 + 2] = 0xEE;
    st_CG_CHARSET s = set_of(5, 6);
    TEST_ASSERT_TRUE(cg_undo_push(&s_u, "Draw", 7, s_before, s_after, T_CHARS, &s));
    TEST_ASSERT_EQUAL_UINT(cg_undo_record_bytes(1), s_u.bytes);
    TEST_ASSERT_TRUE(cg_undo_can(&s_u, false));
    TEST_ASSERT_FALSE(cg_undo_can(&s_u, true));
    TEST_ASSERT_EQUAL_STRING("Draw", cg_undo_label(&s_u, false));
    TEST_ASSERT_NULL(cg_undo_label(&s_u, true));
    TEST_ASSERT_EQUAL_INT(7, cg_undo_tag(&s_u, false));
    TEST_ASSERT_EQUAL_INT(-1, cg_undo_tag(&s_u, true));

    uint8_t data[T_CHARS * 8];
    memcpy(data, s_after, sizeof(data));
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    TEST_ASSERT_TRUE(cg_undo_apply(&s_u, false, data, T_CHARS, &ch));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(s_before, data, sizeof(data));
    TEST_ASSERT_EQUAL_UINT(1, cg_charset_count(&ch));
    TEST_ASSERT_TRUE(cg_charset_has(&ch, 5));
    /* apply zásobník neposune */
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_count(&s_u, false));
    cg_undo_step(&s_u, false);
    TEST_ASSERT_EQUAL_UINT(0, cg_undo_count(&s_u, false));
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_count(&s_u, true));
    cg_undo_step(&s_u, false); /* nejde: nic */
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_count(&s_u, true));

    cg_charset_clear(&ch);
    TEST_ASSERT_TRUE(cg_undo_apply(&s_u, true, data, T_CHARS, &ch));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(s_after, data, sizeof(data));
    cg_undo_step(&s_u, true);
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_count(&s_u, false));
    TEST_ASSERT_FALSE(cg_undo_apply(&s_u, true, data, T_CHARS, &ch));
}

/** @brief Nový uložený krok zahodí kroky k zopakování. */
static void test_push_drops_redo(void)
{
    s_after[1 * 8] ^= 0xFFu;
    st_CG_CHARSET s = set_of(1, -1);
    TEST_ASSERT_TRUE(cg_undo_push(&s_u, "A", 0, s_before, s_after, T_CHARS, &s));
    TEST_ASSERT_TRUE(cg_undo_push(&s_u, "B", 0, s_before, s_after, T_CHARS, &s));
    cg_undo_step(&s_u, false);
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_count(&s_u, true));
    TEST_ASSERT_TRUE(cg_undo_push(&s_u, "C", 0, s_before, s_after, T_CHARS, &s));
    TEST_ASSERT_EQUAL_UINT(0, cg_undo_count(&s_u, true));
    TEST_ASSERT_EQUAL_UINT(2, cg_undo_count(&s_u, false));
    TEST_ASSERT_EQUAL_STRING("C", cg_undo_label(&s_u, false));
    TEST_ASSERT_EQUAL_UINT(2u * cg_undo_record_bytes(1), s_u.bytes);
}

/** @brief Mez pro tři kroky: čtvrtý odstraní nejstarší; krok větší než mez se neuloží. */
static void test_limit(void)
{
    cg_undo_free(&s_u);
    cg_undo_init(&s_u, 3u * cg_undo_record_bytes(1));
    s_after[0] ^= 0x01u;
    st_CG_CHARSET s = set_of(0, -1);
    static const char *const labels[4] = {"1", "2", "3", "4"};
    for (int i = 0; i < 4; i++) TEST_ASSERT_TRUE(cg_undo_push(&s_u, labels[i], 0, s_before, s_after, T_CHARS, &s));
    TEST_ASSERT_EQUAL_UINT(3, cg_undo_count(&s_u, false));
    TEST_ASSERT_TRUE(s_u.bytes <= s_u.limit);
    /* nejstarší je "2": tři kroky zpět */
    for (int i = 0; i < 2; i++) cg_undo_step(&s_u, false);
    TEST_ASSERT_EQUAL_STRING("2", cg_undo_label(&s_u, false));

    /* krok se dvěma znaky je větší než mez pro jeden krok */
    cg_undo_free(&s_u);
    cg_undo_init(&s_u, cg_undo_record_bytes(1));
    s_after[8] ^= 0x01u;
    st_CG_CHARSET s2 = set_of(0, 1);
    TEST_ASSERT_FALSE(cg_undo_push(&s_u, "big", 0, s_before, s_after, T_CHARS, &s2));
    TEST_ASSERT_EQUAL_UINT(0, cg_undo_count(&s_u, false));
    TEST_ASSERT_EQUAL_UINT(0, (unsigned)s_u.bytes);
}

/** @brief Konflikty: znak kroku změněný v current = 1; redo porovnává se stavem před. */
static void test_conflicts(void)
{
    s_after[2 * 8] ^= 0x10u;
    s_after[4 * 8] ^= 0x10u;
    st_CG_CHARSET s = set_of(2, 4);
    TEST_ASSERT_TRUE(cg_undo_push(&s_u, "X", 0, s_before, s_after, T_CHARS, &s));
    uint8_t cur[T_CHARS * 8];
    memcpy(cur, s_after, sizeof(cur));
    TEST_ASSERT_EQUAL_UINT(0, cg_undo_conflicts(&s_u, false, cur, T_CHARS));
    cur[4 * 8 + 7] ^= 0x01u;
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_conflicts(&s_u, false, cur, T_CHARS));
    TEST_ASSERT_EQUAL_UINT(0, cg_undo_conflicts(&s_u, true, cur, T_CHARS)); /* krok k zopakování není */
    cg_undo_step(&s_u, false);
    memcpy(cur, s_before, sizeof(cur));
    TEST_ASSERT_EQUAL_UINT(0, cg_undo_conflicts(&s_u, true, cur, T_CHARS));
    cur[2 * 8] ^= 0x80u;
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_conflicts(&s_u, true, cur, T_CHARS));
}

/** @brief Apply se sadou menší, než je index znaku kroku: false a data beze změny. */
static void test_apply_small_set(void)
{
    s_after[9 * 8] ^= 0x01u;
    st_CG_CHARSET s = set_of(9, -1);
    TEST_ASSERT_TRUE(cg_undo_push(&s_u, "X", 0, s_before, s_after, T_CHARS, &s));
    uint8_t data[T_CHARS * 8];
    memcpy(data, s_after, sizeof(data));
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    TEST_ASSERT_FALSE(cg_undo_apply(&s_u, false, data, 8, &ch));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(s_after, data, sizeof(data));
    TEST_ASSERT_EQUAL_UINT(0, cg_charset_count(&ch));
}

/** @brief Uvolnění a opětovné použití; sto kroků, návraty a uvolnění bez pádu. */
static void test_free_and_reuse(void)
{
    st_CG_CHARSET s;
    cg_charset_clear(&s);
    for (unsigned c = 0; c < T_CHARS; c++) cg_charset_add(&s, c);
    for (unsigned i = 0; i < 100; i++) {
        s_after[(i % T_CHARS) * 8] ^= (uint8_t)(1u << (i % 8u));
        TEST_ASSERT_TRUE(cg_undo_push(&s_u, "Draw", i, s_before, s_after, T_CHARS, &s));
        memcpy(s_before, s_after, sizeof(s_before));
    }
    TEST_ASSERT_EQUAL_UINT(100, cg_undo_count(&s_u, false));
    TEST_ASSERT_EQUAL_INT(99, cg_undo_tag(&s_u, false));
    for (unsigned i = 0; i < 40; i++) cg_undo_step(&s_u, false);
    TEST_ASSERT_EQUAL_UINT(40, cg_undo_count(&s_u, true));
    const size_t limit = s_u.limit;
    cg_undo_free(&s_u);
    TEST_ASSERT_EQUAL_UINT(0, cg_undo_count(&s_u, false));
    TEST_ASSERT_EQUAL_UINT(0, cg_undo_count(&s_u, true));
    TEST_ASSERT_EQUAL_UINT(0, (unsigned)s_u.bytes);
    TEST_ASSERT_EQUAL_UINT((unsigned)limit, (unsigned)s_u.limit);
    s_after[0] ^= 0x01u;
    st_CG_CHARSET s0 = set_of(0, -1);
    TEST_ASSERT_TRUE(cg_undo_push(&s_u, "Again", 3, s_before, s_after, T_CHARS, &s0));
    TEST_ASSERT_EQUAL_UINT(1, cg_undo_count(&s_u, false));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_push_no_change_keeps_redo);
    RUN_TEST(test_push_apply_step);
    RUN_TEST(test_push_drops_redo);
    RUN_TEST(test_limit);
    RUN_TEST(test_conflicts);
    RUN_TEST(test_apply_small_set);
    RUN_TEST(test_free_and_reuse);
    return UNITY_END();
}
