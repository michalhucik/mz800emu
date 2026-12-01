/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_pcg1500_undo.c
 * @brief Testy zásobníku změn znaků PCG MZ-1500 (mz1500_pcg_undo.c).
 *
 * Pokrytí: vložení jen změněných znaků, vrácení a zopakování (dvoufázové apply + step),
 * zahození redo novým krokem, mez paměti (odstranění nejstaršího, záznam větší než mez),
 * paleta, konflikty se současnými rovinami, popis kroku, uvolnění a opětovné použití.
 *
 * Standalone test bez emulátoru. valgrind v MSYS2 není; uvolnění se proto kontroluje jen
 * během (sto vložení a free bez pádu).
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_undo.h"


/** @brief Roviny před krokem. */
static uint8_t g_before[3][MZ1500_PCG_PLANE_SIZE];
/** @brief Roviny po kroku. */
static uint8_t g_after[3][MZ1500_PCG_PLANE_SIZE];
/** @brief Pracovní roviny pro apply. */
static uint8_t g_work[3][MZ1500_PCG_PLANE_SIZE];
/** @brief Zásobník testu. */
static st_PCG_UNDO g_u;

/** @brief Popisy kroků (statické texty jako v okně). */
static const char k_draw[] = "Draw";
static const char k_clear[] = "Clear";

void setUp(void)
{
    memset(g_before, 0, sizeof(g_before));
    memset(g_after, 0, sizeof(g_after));
    memset(g_work, 0, sizeof(g_work));
    mz1500_pcg_undo_init(&g_u, PCG_UNDO_DEFAULT_LIMIT);
}

void tearDown(void)
{
    mz1500_pcg_undo_free(&g_u);
}

/** @brief Množina dvou kódů. */
static st_PCG_EDIT_SET set2(unsigned a, unsigned b)
{
    st_PCG_EDIT_SET s;
    mz1500_pcg_edit_set_clear(&s);
    mz1500_pcg_edit_set_add(&s, a);
    mz1500_pcg_edit_set_add(&s, b);
    return s;
}


static void test_push_only_changed(void)
{
    st_PCG_EDIT_SET s = set2(0x010, 0x011);
    /* beze změny = false */
    TEST_ASSERT_FALSE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, NULL, NULL));
    TEST_ASSERT_FALSE(mz1500_pcg_undo_can(&g_u, false));
    TEST_ASSERT_EQUAL_UINT(0, g_u.bytes);

    /* změní se jen 010h (011h v množině je beze změny) */
    g_after[1][0x010 * 8 + 3] = 0x5A;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, NULL, NULL));
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_undo_count(&g_u, false));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_undo_count(&g_u, true));
    TEST_ASSERT_EQUAL_PTR(k_draw, mz1500_pcg_undo_label(&g_u, false));
    TEST_ASSERT_NULL(mz1500_pcg_undo_label(&g_u, true));

    /* undo: work = after, apply vrátí bajty před, changed = jen 010h */
    memcpy(g_work, g_after, sizeof(g_work));
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    bool palc = true;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_apply(&g_u, false, g_work, &ch, NULL, &palc));
    TEST_ASSERT_FALSE(palc);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_work, sizeof(g_work));
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_edit_set_count(&ch));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x010));
    /* apply zásobník neposune */
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_undo_count(&g_u, false));
    mz1500_pcg_undo_step(&g_u, false);
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_undo_count(&g_u, false));
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_undo_count(&g_u, true));
    TEST_ASSERT_FALSE(mz1500_pcg_undo_apply(&g_u, false, g_work, &ch, NULL, NULL));

    /* redo zase */
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_TRUE(mz1500_pcg_undo_apply(&g_u, true, g_work, &ch, NULL, NULL));
    TEST_ASSERT_EQUAL_MEMORY(g_after, g_work, sizeof(g_work));
    TEST_ASSERT_TRUE(mz1500_pcg_edit_set_has(&ch, 0x010));
    TEST_ASSERT_EQUAL_PTR(k_draw, mz1500_pcg_undo_label(&g_u, true));
    mz1500_pcg_undo_step(&g_u, true);
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_undo_count(&g_u, false));
    /* step bez kroku nic nezmění */
    mz1500_pcg_undo_step(&g_u, true);
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_undo_count(&g_u, false));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_undo_count(&g_u, true));
}

static void test_new_push_drops_redo(void)
{
    st_PCG_EDIT_SET s = set2(0x020, 0x021);
    g_after[0][0x020 * 8] = 0x01;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, NULL, NULL));
    memcpy(g_before, g_after, sizeof(g_before));
    g_after[0][0x021 * 8] = 0x02;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_clear, g_before, g_after, &s, NULL, NULL));
    mz1500_pcg_undo_step(&g_u, false);
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_undo_count(&g_u, true));
    /* push bez rozdílu redo nezahodí */
    TEST_ASSERT_FALSE(mz1500_pcg_undo_push(&g_u, k_draw, g_after, g_after, &s, NULL, NULL));
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_undo_count(&g_u, true));
    /* nový krok redo zahodí */
    g_after[2][0x020 * 8 + 7] = 0x80;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, NULL, NULL));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_undo_count(&g_u, true));
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_undo_count(&g_u, false));
    TEST_ASSERT_EQUAL_UINT(2, g_u.count);
}

static void test_limit(void)
{
    st_PCG_EDIT_SET s = set2(0x030, 0x030);
    /* velikost záznamu jednoho znaku zjistí první vložení */
    g_after[0][0x030 * 8] = 1;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, NULL, NULL));
    const size_t one = g_u.bytes;
    TEST_ASSERT_TRUE(one > 0);
    mz1500_pcg_undo_free(&g_u);
    TEST_ASSERT_EQUAL_UINT(0, g_u.count);
    TEST_ASSERT_EQUAL_UINT(PCG_UNDO_DEFAULT_LIMIT, g_u.limit);

    /* mez pro tři záznamy: čtvrtý odstraní nejstarší */
    mz1500_pcg_undo_init(&g_u, one * 3 + one / 2);
    const char *labels[4] = {"a", "b", "c", "d"};
    for (unsigned i = 0; i < 4; i++) {
        g_after[0][0x030 * 8] = (uint8_t)(i + 2);
        TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, labels[i], g_before, g_after, &s, NULL, NULL));
        memcpy(g_before, g_after, sizeof(g_before));
    }
    TEST_ASSERT_EQUAL_UINT(3, mz1500_pcg_undo_count(&g_u, false));
    TEST_ASSERT_TRUE(g_u.bytes <= g_u.limit);
    TEST_ASSERT_EQUAL_PTR(labels[3], mz1500_pcg_undo_label(&g_u, false));
    /* tři kroky zpět dojdou ke "b", dál nic */
    for (unsigned i = 0; i < 2; i++) mz1500_pcg_undo_step(&g_u, false);
    TEST_ASSERT_EQUAL_PTR(labels[1], mz1500_pcg_undo_label(&g_u, false));
    mz1500_pcg_undo_step(&g_u, false);
    TEST_ASSERT_FALSE(mz1500_pcg_undo_can(&g_u, false));
    mz1500_pcg_undo_free(&g_u);

    /* záznam větší než mez = false */
    mz1500_pcg_undo_init(&g_u, one / 2);
    TEST_ASSERT_FALSE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, NULL, NULL));
    g_after[0][0x030 * 8] = 0xEE;
    TEST_ASSERT_FALSE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, NULL, NULL));
    TEST_ASSERT_EQUAL_UINT(0, g_u.count);
    TEST_ASSERT_EQUAL_UINT(0, g_u.bytes);
}

static void test_palette(void)
{
    uint8_t pb[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    uint8_t pa[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    uint8_t pal[8];
    st_PCG_EDIT_SET s;
    mz1500_pcg_edit_set_clear(&s);
    /* jen jedna paleta zadaná = false */
    TEST_ASSERT_FALSE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, pb, NULL));
    /* stejné palety a žádný znak = false */
    TEST_ASSERT_FALSE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, pb, pa));
    /* změna jen palety stačí */
    pa[3] = 6;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, pb, pa));
    memset(pal, 0xAA, sizeof(pal));
    bool palc = false;
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    TEST_ASSERT_TRUE(mz1500_pcg_undo_apply(&g_u, false, g_work, &ch, pal, &palc));
    TEST_ASSERT_TRUE(palc);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pb, pal, 8);
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_edit_set_count(&ch));
    mz1500_pcg_undo_step(&g_u, false);
    palc = false;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_apply(&g_u, true, g_work, &ch, pal, &palc));
    TEST_ASSERT_TRUE(palc);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pa, pal, 8);

    /* znaky a paleta v jednom kroku */
    mz1500_pcg_undo_step(&g_u, true);
    mz1500_pcg_edit_set_add(&s, 0x044);
    g_after[2][0x044 * 8 + 1] = 0x3C;
    pb[0] = 7;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, pa, pb));
    memcpy(g_work, g_after, sizeof(g_work));
    TEST_ASSERT_TRUE(mz1500_pcg_undo_apply(&g_u, false, g_work, &ch, pal, &palc));
    TEST_ASSERT_TRUE(palc);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pa, pal, 8);
    TEST_ASSERT_EQUAL_MEMORY(g_before, g_work, sizeof(g_work));
}

static void test_conflicts(void)
{
    st_PCG_EDIT_SET s = set2(0x050, 0x051);
    g_after[0][0x050 * 8] = 0x11;
    g_after[0][0x051 * 8] = 0x22;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, NULL, NULL));
    /* současný stav = after: bez konfliktu */
    memcpy(g_work, g_after, sizeof(g_work));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_undo_conflicts(&g_u, false, g_work));
    /* "program" změnil jeden znak */
    g_work[1][0x051 * 8 + 4] = 0x99;
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_undo_conflicts(&g_u, false, g_work));
    /* znak mimo záznam se nepočítá */
    g_work[1][0x052 * 8] = 0x99;
    TEST_ASSERT_EQUAL_UINT(1, mz1500_pcg_undo_conflicts(&g_u, false, g_work));
    /* redo čeká before */
    mz1500_pcg_undo_step(&g_u, false);
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_undo_conflicts(&g_u, false, g_work));
    TEST_ASSERT_EQUAL_UINT(2, mz1500_pcg_undo_conflicts(&g_u, true, g_work));
    TEST_ASSERT_EQUAL_UINT(0, mz1500_pcg_undo_conflicts(&g_u, true, g_before));
}

static void test_free_and_reuse(void)
{
    st_PCG_EDIT_SET s;
    mz1500_pcg_edit_set_clear(&s);
    for (unsigned c = 0; c < 64; c++) mz1500_pcg_edit_set_add(&s, c);
    for (unsigned i = 0; i < 100; i++) {
        g_after[i % 3][(i % 64) * 8 + (i % 8)] ^= (uint8_t)(i + 1);
        TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_draw, g_before, g_after, &s, NULL, NULL));
        memcpy(g_before, g_after, sizeof(g_before));
        if (i % 7 == 0) mz1500_pcg_undo_step(&g_u, false);
    }
    TEST_ASSERT_TRUE(g_u.count > 0);
    mz1500_pcg_undo_free(&g_u);
    TEST_ASSERT_EQUAL_UINT(0, g_u.count);
    TEST_ASSERT_EQUAL_UINT(0, g_u.pos);
    TEST_ASSERT_EQUAL_UINT(0, g_u.bytes);
    TEST_ASSERT_FALSE(mz1500_pcg_undo_can(&g_u, false));
    TEST_ASSERT_FALSE(mz1500_pcg_undo_can(&g_u, true));
    /* znovu použitelný */
    g_after[0][0] ^= 0xFF;
    TEST_ASSERT_TRUE(mz1500_pcg_undo_push(&g_u, k_clear, g_before, g_after, &s, NULL, NULL));
    TEST_ASSERT_EQUAL_PTR(k_clear, mz1500_pcg_undo_label(&g_u, false));
    /* dvojí free nevadí */
    mz1500_pcg_undo_free(&g_u);
    mz1500_pcg_undo_free(&g_u);
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_push_only_changed);
    RUN_TEST(test_new_push_drops_redo);
    RUN_TEST(test_limit);
    RUN_TEST(test_palette);
    RUN_TEST(test_conflicts);
    RUN_TEST(test_free_and_reuse);
    return UNITY_END();
}
