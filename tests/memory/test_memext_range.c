/**
 * @file   test_memext_range.c
 * @brief  Unit testy mezí rozsahů dialogů Load MemExt a Save MemExt (memext_range.h).
 *
 * Ověřuje:
 * - po zvětšení počátku From se velikost Size ořízne na zbytek paměti
 *   (dřív se mez uplatnila jen při zápisu do pole Size a Save pak četl
 *   za konec paměti),
 * - počátek za koncem paměti se ořízne na poslední bajt,
 * - u Load se velikost ořízne i na zbytek souboru od posunu a posun na
 *   poslední bajt souboru,
 * - kontrolu rozsahu těsně před čtením a zápisem včetně hodnot, jejichž
 *   součet přeteče 32 bitů,
 * - podmínku povolení hlavního tlačítka (velikost 0 ho zakáže).
 *
 * Velikost paměti v testech je velikost MemExt RAM i FLASH (0x80000);
 * modul sám ji nezná.
 *
 * @par Licence: GPLv3
 */

#include "unity.h"

#include "memext_range.h"

/** @brief Velikost paměti MemExt RAM i FLASH v bajtech (MEMEXT_RAM_SIZE, MEMEXT_FLASH_SIZE). */
#define MEM_SIZE 0x80000u


void setUp(void) {}
void tearDown(void) {}


/** @brief Save: velikost se po změně počátku ořízne na zbytek paměti. */
void test_memext_range_save_size_follows_from(void)
{
    /* výchozí stav dialogu: celá paměť */
    uint32_t from = 0, size = MEM_SIZE;
    memext_range_clamp_save(MEM_SIZE, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(0, from);
    TEST_ASSERT_EQUAL_UINT32(MEM_SIZE, size);

    /* uživatel zvětší From, pole Size nechá být */
    from = MEM_SIZE - 16;
    size = MEM_SIZE;
    memext_range_clamp_save(MEM_SIZE, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(MEM_SIZE - 16, from);
    TEST_ASSERT_EQUAL_UINT32(16, size);

    /* zmenšení From velikost nezvětší */
    from = 0;
    memext_range_clamp_save(MEM_SIZE, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(16, size);

    /* rozsah, který se vejde, zůstává */
    from = 0x1000;
    size = 0x2000;
    memext_range_clamp_save(MEM_SIZE, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(0x1000, from);
    TEST_ASSERT_EQUAL_UINT32(0x2000, size);
}


/** @brief Počátek za koncem paměti se ořízne na poslední bajt; největší velikost od počátku. */
void test_memext_range_from_clamped(void)
{
    uint32_t from = MEM_SIZE, size = MEM_SIZE;
    memext_range_clamp_save(MEM_SIZE, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(MEM_SIZE - 1, from);
    TEST_ASSERT_EQUAL_UINT32(1, size);

    from = 0xFFFFFFFFu;
    size = 0xFFFFFFFFu;
    memext_range_clamp_save(MEM_SIZE, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(MEM_SIZE - 1, from);
    TEST_ASSERT_EQUAL_UINT32(1, size);

    /* paměť nulové velikosti: nic nejde vybrat */
    from = 5;
    size = 5;
    memext_range_clamp_save(0, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(0, from);
    TEST_ASSERT_EQUAL_UINT32(0, size);

    TEST_ASSERT_EQUAL_UINT32(MEM_SIZE, memext_range_max_size(MEM_SIZE, 0));
    TEST_ASSERT_EQUAL_UINT32(16, memext_range_max_size(MEM_SIZE, MEM_SIZE - 16));
    TEST_ASSERT_EQUAL_UINT32(0, memext_range_max_size(MEM_SIZE, MEM_SIZE));
    TEST_ASSERT_EQUAL_UINT32(0, memext_range_max_size(MEM_SIZE, 0xFFFFFFFFu));
}


/** @brief Load: velikost se ořízne na zbytek paměti i na zbytek souboru od posunu. */
void test_memext_range_load_size_follows_offset_and_from(void)
{
    /* soubor 100 B, posun 90: nejvýš 10 bajtů */
    uint32_t offset = 90, from = 0, size = 100;
    memext_range_clamp_load(MEM_SIZE, 100, &offset, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(90, offset);
    TEST_ASSERT_EQUAL_UINT32(0, from);
    TEST_ASSERT_EQUAL_UINT32(10, size);

    /* posun za koncem souboru se ořízne na poslední bajt */
    offset = 100;
    size = 100;
    memext_range_clamp_load(MEM_SIZE, 100, &offset, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(99, offset);
    TEST_ASSERT_EQUAL_UINT32(1, size);

    /* strana paměti: From = konec - 16, soubor větší než paměť */
    offset = 0;
    from = MEM_SIZE - 16;
    size = MEM_SIZE;
    memext_range_clamp_load(MEM_SIZE, 2 * MEM_SIZE, &offset, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(MEM_SIZE - 16, from);
    TEST_ASSERT_EQUAL_UINT32(16, size);

    /* platí přísnější z obou mezí */
    offset = 95;
    from = MEM_SIZE - 16;
    size = MEM_SIZE;
    memext_range_clamp_load(MEM_SIZE, 100, &offset, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(5, size);

    /* bez souboru: posun 0, velikost omezuje jen paměť */
    offset = 7;
    from = MEM_SIZE - 16;
    size = MEM_SIZE;
    memext_range_clamp_load(MEM_SIZE, 0, &offset, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(0, offset);
    TEST_ASSERT_EQUAL_UINT32(MEM_SIZE - 16, from);
    TEST_ASSERT_EQUAL_UINT32(16, size);

    /* počátek za koncem paměti */
    offset = 0;
    from = MEM_SIZE + 1;
    size = 4;
    memext_range_clamp_load(MEM_SIZE, 100, &offset, &from, &size);
    TEST_ASSERT_EQUAL_UINT32(MEM_SIZE - 1, from);
    TEST_ASSERT_EQUAL_UINT32(1, size);
}


/** @brief Kontrola rozsahu před čtením a zápisem. */
void test_memext_range_valid(void)
{
    TEST_ASSERT_TRUE(memext_range_valid(MEM_SIZE, 0, MEM_SIZE));
    TEST_ASSERT_TRUE(memext_range_valid(MEM_SIZE, MEM_SIZE - 16, 16));
    TEST_ASSERT_TRUE(memext_range_valid(MEM_SIZE, MEM_SIZE - 1, 1));

    /* stav, který dřív vedl ke čtení za konec paměti */
    TEST_ASSERT_FALSE(memext_range_valid(MEM_SIZE, MEM_SIZE - 16, MEM_SIZE));
    TEST_ASSERT_FALSE(memext_range_valid(MEM_SIZE, MEM_SIZE - 16, 17));
    TEST_ASSERT_FALSE(memext_range_valid(MEM_SIZE, MEM_SIZE, 1));
    TEST_ASSERT_FALSE(memext_range_valid(MEM_SIZE, 1, MEM_SIZE));
    TEST_ASSERT_FALSE(memext_range_valid(MEM_SIZE, 0, 0));
    TEST_ASSERT_FALSE(memext_range_valid(0, 0, 1));

    /* součet přeteče 32 bitů */
    TEST_ASSERT_FALSE(memext_range_valid(MEM_SIZE, 16, 0xFFFFFFF8u));
    TEST_ASSERT_FALSE(memext_range_valid(MEM_SIZE, 0xFFFFFFF8u, 16));

    /* soubor 100 B */
    TEST_ASSERT_TRUE(memext_range_valid(100, 90, 10));
    TEST_ASSERT_FALSE(memext_range_valid(100, 90, 11));
}


/** @brief Hlavní tlačítko je zakázané při nulové velikosti (Load i bez souboru). */
void test_memext_range_main_button(void)
{
    TEST_ASSERT_TRUE(memext_range_can_save(1));
    TEST_ASSERT_FALSE(memext_range_can_save(0));

    TEST_ASSERT_TRUE(memext_range_can_load(true, 100, 10));
    TEST_ASSERT_FALSE(memext_range_can_load(true, 100, 0));
    TEST_ASSERT_FALSE(memext_range_can_load(false, 100, 10));
    TEST_ASSERT_FALSE(memext_range_can_load(true, 0, 10));

    /* oříznutí na nulu tlačítko zakáže: paměť nulové velikosti */
    uint32_t from = 0, size = 8;
    memext_range_clamp_save(0, &from, &size);
    TEST_ASSERT_FALSE(memext_range_can_save(size));
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_memext_range_save_size_follows_from);
    RUN_TEST(test_memext_range_from_clamped);
    RUN_TEST(test_memext_range_load_size_follows_offset_and_from);
    RUN_TEST(test_memext_range_valid);
    RUN_TEST(test_memext_range_main_button);
    return UNITY_END();
}
