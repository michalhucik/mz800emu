/**
 * @file test_cursor556.c
 * @brief Jednotkové testy modelu oscilátoru blikání kurzoru (cursor556).
 *
 * Model se volá přímo, čas je v mikrosekundách (1 000 000 taktů za sekundu),
 * takže časy v testech odpovídají konstantám CURSOR556_LOW_US a
 * CURSOR556_HIGH_US.
 */

#include "mztest.h"

#include "hw-generic/cursor556/cursor556.h"

/** @brief Časová základna testů: jeden takt = jedna mikrosekunda. */
#define HZ 1000000u

void setUp(void) { }
void tearDown(void) { }

/** @brief Krátký nulovací pulz (15 us) v čase t. */
static void pulse(st_CURSOR556 *s, uint64_t t)
{
    cursor556_set_reset(s, t, HZ, 1);
    cursor556_set_reset(s, t + 15, HZ, 0);
}

/** Volný běh: nula po dobu LOW, jednička po dobu HIGH, opakovaně; i po dlouhé době. */
void test_free_run(void)
{
    st_CURSOR556 s;
    cursor556_init(&s, 0, HZ);
    const uint64_t period = (uint64_t)CURSOR556_LOW_US + CURSOR556_HIGH_US;

    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, 0, HZ));
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, CURSOR556_LOW_US - 1, HZ));
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, CURSOR556_LOW_US, HZ));
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, period - 1, HZ));
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, period, HZ));

    /* hodina emulovaného času: fáze se nesmí rozejít */
    const uint64_t far = 5000 * period;
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, far + CURSOR556_LOW_US - 1, HZ));
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, far + CURSOR556_LOW_US, HZ));

    /* peek stav nemění */
    TEST_ASSERT_EQUAL_UINT(0, s.out);
    TEST_ASSERT_EQUAL_UINT64(CURSOR556_LOW_US, s.flip_ticks);
}

/**
 * BASIC 1Z-016: při PC6 = 0 nuluje každých 0,84 ms. Na stroji kurzor bliká
 * normálně, nulování při výstupu v nule tedy náběh neoddaluje.
 */
void test_reset_while_low_does_not_delay_rise(void)
{
    st_CURSOR556 s;
    cursor556_init(&s, 0, HZ);
    const uint64_t period = (uint64_t)CURSOR556_LOW_US + CURSOR556_HIGH_US;

    uint64_t t = 0;
    unsigned rises = 0, prev = 0;
    uint64_t first_rise = 0;
    for (; t < 3 * period; t += 840)
    {
        unsigned out = cursor556_peek(&s, t, HZ);
        if (out && !prev)
        {
            if (!rises) first_rise = t;
            rises++;
        }
        prev = out;
        if (!out) pulse(&s, t + 100); /* nuluje jen při PC6 = 0, jako BASIC */
    }
    TEST_ASSERT_EQUAL_UINT(3, rises);
    TEST_ASSERT_UINT64_WITHIN(840, CURSOR556_LOW_US, first_rise);
}

/** Nulování při výstupu v jedničce: výstup spadne, doba do náběhu roste s dobou nabíjení. */
void test_reset_while_high(void)
{
    st_CURSOR556 s;

    /* hned po náběhu: napětí je u 1/3 Vcc, výstup naběhne skoro hned */
    cursor556_init(&s, 0, HZ);
    pulse(&s, CURSOR556_LOW_US + 100);
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, CURSOR556_LOW_US + 110, HZ));
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, CURSOR556_LOW_US + 1000, HZ));

    /* v polovině doby v jedničce: g(-0,5) = log2(3 - sqrt(2)) = 0,665 doby v nule */
    cursor556_init(&s, 0, HZ);
    uint64_t t = CURSOR556_LOW_US + CURSOR556_HIGH_US / 2;
    pulse(&s, t);
    const uint64_t expect = (uint64_t)(0.6652 * CURSOR556_LOW_US);
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, t + expect - 2000, HZ));
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, t + expect + 2000, HZ));

    /* těsně před koncem doby v jedničce: skoro celá doba v nule */
    cursor556_init(&s, 0, HZ);
    t = CURSOR556_LOW_US + CURSOR556_HIGH_US - 100;
    pulse(&s, t);
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, t + CURSOR556_LOW_US - 2000, HZ));
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, t + CURSOR556_LOW_US + 2000, HZ));
}

/** Dlouhé držení nulování: výstup v nule, po uvolnění hned jednička a první jednička delší. */
void test_long_hold(void)
{
    st_CURSOR556 s;
    cursor556_init(&s, 0, HZ);
    cursor556_set_reset(&s, 1000, HZ, 1);
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, 2000000, HZ));
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, 5000000, HZ));
    cursor556_set_reset(&s, 5000000, HZ, 0);
    /* náběh až CURSOR556_RISE_DELAY_US po uvolnění */
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, 5000000 + CURSOR556_RISE_DELAY_US - 1, HZ));
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, 5000000 + CURSOR556_RISE_DELAY_US, HZ));

    /* nabíjení skoro z nuly: log2(3) = 1,585 doby v jedničce (tabulka končí na 1,581) */
    const uint64_t first_high = (uint64_t)(1.581 * CURSOR556_HIGH_US);
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, 5000000 + first_high - 3000, HZ));
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, 5000000 + first_high + 3000, HZ));

    /* další perioda už je běžná */
    const uint64_t t2 = 5000000 + first_high + CURSOR556_LOW_US;
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, t2 - 3000, HZ));
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, t2 + 3000, HZ));
}

/** Nulování během dobíjení pod 1/3 Vcc (po dlouhém držení): po uvolnění hned jednička. */
void test_reset_during_undershoot(void)
{
    st_CURSOR556 s;
    cursor556_init(&s, 0, HZ);
    cursor556_set_reset(&s, 1000, HZ, 1);
    cursor556_set_reset(&s, 5000000, HZ, 0);
    pulse(&s, 5000000 + 10000); /* napětí je ještě hluboko pod 1/3 Vcc */
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, 5000000 + 10015 + CURSOR556_RISE_DELAY_US, HZ));
    /* první jednička zůstává prodloužená */
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, 5000000 + CURSOR556_HIGH_US + 50000, HZ));
}

/**
 * Husté nulování (měření cur556.mzf, řádek B1): PA7 v nule 6 us každých 26 us,
 * čtení 3 us po uvolnění. Na stroji PC6 při takovém čtení nenaběhl za 1,7 s.
 */
void test_dense_reset_keeps_sampled_output_low(void)
{
    st_CURSOR556 s;
    cursor556_init(&s, 0, HZ);
    unsigned seen_high = 0;
    for (uint64_t t = 0; t < 2000000; t += 26)
    {
        cursor556_set_reset(&s, t, HZ, 1);
        cursor556_set_reset(&s, t + 6, HZ, 0);
        if (cursor556_peek(&s, t + 9, HZ)) seen_high++;
    }
    TEST_ASSERT_EQUAL_UINT(0, seen_high);
    /* po skončení nulování oscilátor běží dál */
    TEST_ASSERT_EQUAL_UINT(1, cursor556_peek(&s, 2000000 + 100, HZ));
    TEST_ASSERT_EQUAL_UINT(0, cursor556_peek(&s, 2000000 + CURSOR556_HIGH_US + 5000, HZ));
}

/** Opakované volání se stejnou úrovní stav nemění. */
void test_same_level_is_noop(void)
{
    st_CURSOR556 s;
    cursor556_init(&s, 0, HZ);
    cursor556_set_reset(&s, 100, HZ, 0);
    TEST_ASSERT_EQUAL_UINT64(CURSOR556_LOW_US, s.flip_ticks);
    cursor556_set_reset(&s, 200, HZ, 1);
    const uint64_t flip = s.flip_ticks;
    cursor556_set_reset(&s, 300, HZ, 1);
    TEST_ASSERT_EQUAL_UINT64(flip, s.flip_ticks);
    TEST_ASSERT_EQUAL_UINT(1, s.reset);
}

/**
 * Test 2 programu pf2027cz: nulování každých asi 1,2 ms, 64 vzorků po 18 us
 * (64 T). Na stroji vyšlo aspoň 8 různých indexů prvního vzorku s PC6 = 1.
 */
void test_reset_series_gives_varied_rise_times(void)
{
    st_CURSOR556 s;
    cursor556_init(&s, 0, HZ);
    unsigned seen[64] = { 0 };
    unsigned distinct = 0;
    uint64_t t = 0;
    for (unsigned n = 0; n < 956; n++, t += 1200)
    {
        cursor556_set_reset(&s, t, HZ, 1);
        cursor556_set_reset(&s, t + 5, HZ, 0);
        if (n < 700) continue;
        for (unsigned i = 0; i < 64; i++)
        {
            if (cursor556_peek(&s, t + 8 + (uint64_t)i * 18, HZ))
            {
                if (!seen[i]) distinct++;
                seen[i] = 1;
                break;
            }
        }
    }
    TEST_ASSERT_GREATER_OR_EQUAL_UINT(8, distinct);
}

/** Stav ze starého snapshotu: výstup se převezme, další průběh je periodický. */
void test_legacy_state(void)
{
    st_CURSOR556 s;
    cursor556_set_legacy(&s, 1);
    TEST_ASSERT_EQUAL_UINT(1, s.out);
    TEST_ASSERT_EQUAL_UINT(0, s.reset);
    const uint64_t period = (uint64_t)CURSOR556_LOW_US + CURSOR556_HIGH_US;
    const uint64_t t = 123456789;
    TEST_ASSERT_EQUAL_UINT(cursor556_peek(&s, t, HZ), cursor556_peek(&s, t + period, HZ));
    TEST_ASSERT_NOT_EQUAL(cursor556_peek(&s, t, HZ), cursor556_peek(&s, t + period / 2, HZ));
}

int main(void)
{
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_free_run);
    RUN_TEST(test_reset_while_low_does_not_delay_rise);
    RUN_TEST(test_reset_while_high);
    RUN_TEST(test_long_hold);
    RUN_TEST(test_reset_during_undershoot);
    RUN_TEST(test_dense_reset_keeps_sampled_output_low);
    RUN_TEST(test_same_level_is_noop);
    RUN_TEST(test_reset_series_gives_varied_rise_times);
    RUN_TEST(test_legacy_state);
    int result = UNITY_END();
    mztest_teardown();
    return result;
}
