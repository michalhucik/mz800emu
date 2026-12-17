/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_gide_rtc.c
 * @brief Testy modelu hodin RTC 72421 karty GIDE (gide_rtc.c).
 *
 * Standalone test: čas zdroje je proměnná @ref s_now, kterou testy posouvají.
 * Datum se do sekund od 1970 převádí nezávislým postupem (@ref epoch), ne funkcí modulu.
 */

#include "unity.h"

#include <stdint.h>
#include <string.h>

#include "emulator/hw-generic/gide/gide_rtc.h"

/** @brief Čas zdroje: sekundy od 1970-01-01. */
static int64_t s_now;
/** @brief Zkoušené hodiny. */
static st_GIDE_RTC s_rtc;

/**
 * @brief Zdroj času testů.
 * @param user Nepoužito.
 * @return Hodnota @ref s_now.
 */
static int64_t test_now(void *user)
{
    (void)user;
    return s_now;
}

/**
 * @brief Sekundy od 1970 pro datum a čas (nezávislý výpočet po letech a měsících).
 * @param y Rok (1970 a více).
 * @param mo Měsíc 1 až 12.
 * @param d Den 1 až 31.
 * @param h Hodina.
 * @param mi Minuta.
 * @param s Sekunda.
 * @return Sekundy od 1970-01-01 00:00:00.
 */
static int64_t epoch(int y, int mo, int d, int h, int mi, int s)
{
    static const int mlen[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int64_t days = 0;
    for (int i = 1970; i < y; i++)
        days += (i % 4 == 0 && (i % 100 != 0 || i % 400 == 0)) ? 366 : 365;
    for (int m = 1; m < mo; m++) {
        days += mlen[m - 1];
        if (m == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0))
            days++;
    }
    days += d - 1;
    return days * 86400 + h * 3600 + mi * 60 + s;
}

/**
 * @brief Nastaví zdroj na datum a inicializuje hodiny.
 * @param y Rok.
 * @param mo Měsíc.
 * @param d Den.
 * @param h Hodina.
 * @param mi Minuta.
 * @param s Sekunda.
 */
static void start_at(int y, int mo, int d, int h, int mi, int s)
{
    s_now = epoch(y, mo, d, h, mi, s);
    gide_rtc_init(&s_rtc, test_now, NULL);
}

/** @brief Příprava testu: čas 1999-12-31 23:59:58. */
void setUp(void)
{
    start_at(1999, 12, 31, 23, 59, 58);
}

/** @brief Úklid testu (nic). */
void tearDown(void)
{
}

/**
 * @brief Přečte číslice 0 až 12 do pole.
 * @param out Pole 13 bajtů.
 */
static void read_all(uint8_t *out)
{
    for (unsigned i = 0; i < 13; i++)
        out[i] = gide_rtc_read(&s_rtc, i);
}

/**
 * @brief Zapíše celý čas do číslic (24 h) při zapnutém HOLD, HOLD zůstane 1.
 * @param y2 Rok 0 až 99.
 * @param mo Měsíc.
 * @param d Den.
 * @param h Hodina.
 * @param mi Minuta.
 * @param s Sekunda.
 */
static void set_digits(int y2, int mo, int d, int h, int mi, int s)
{
    gide_rtc_write(&s_rtc, 0xD, 1);
    gide_rtc_write(&s_rtc, 0, (uint8_t)(s % 10));
    gide_rtc_write(&s_rtc, 1, (uint8_t)(s / 10));
    gide_rtc_write(&s_rtc, 2, (uint8_t)(mi % 10));
    gide_rtc_write(&s_rtc, 3, (uint8_t)(mi / 10));
    gide_rtc_write(&s_rtc, 4, (uint8_t)(h % 10));
    gide_rtc_write(&s_rtc, 5, (uint8_t)(h / 10));
    gide_rtc_write(&s_rtc, 6, (uint8_t)(d % 10));
    gide_rtc_write(&s_rtc, 7, (uint8_t)(d / 10));
    gide_rtc_write(&s_rtc, 8, (uint8_t)(mo % 10));
    gide_rtc_write(&s_rtc, 9, (uint8_t)(mo / 10));
    gide_rtc_write(&s_rtc, 0xA, (uint8_t)(y2 % 10));
    gide_rtc_write(&s_rtc, 0xB, (uint8_t)(y2 / 10));
}

/** @brief Init: 1999-12-31 23:59:58 (pátek). */
static void test_init_digits(void)
{
    static const uint8_t exp[13] = {8, 5, 9, 5, 3, 2, 1, 3, 2, 1, 9, 9, 5};
    uint8_t got[13];
    read_all(got);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(exp, got, 13);
    TEST_ASSERT_EQUAL_UINT8(0, s_rtc.cd);
    TEST_ASSERT_EQUAL_UINT8(0, s_rtc.ce);
    TEST_ASSERT_EQUAL_UINT8(GIDE_RTC_F_24H, s_rtc.cf);
}

/** @brief Přechod přes rok 2000 (přestupný, neděle následuje po sobotě). */
static void test_rollover(void)
{
    s_now += 2;
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 1));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 2));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 3));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 4));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 5));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 7));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 8));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 9));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0xA));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0xB));
    TEST_ASSERT_EQUAL_UINT8(6, gide_rtc_read(&s_rtc, 0xC));
}

/** @brief BUSY je negace HOLD. */
static void test_busy_follows_hold(void)
{
    TEST_ASSERT_EQUAL_HEX8(0x02, gide_rtc_read(&s_rtc, 0xD));
    gide_rtc_write(&s_rtc, 0xD, 0x01);
    TEST_ASSERT_EQUAL_HEX8(0x01, gide_rtc_read(&s_rtc, 0xD));
    gide_rtc_write(&s_rtc, 0xD, 0x00);
    TEST_ASSERT_EQUAL_HEX8(0x02, gide_rtc_read(&s_rtc, 0xD));
}

/** @brief HOLD zmrazí, uvolnění přičte nejvýš 1 s a jen když uplynula. */
static void test_hold_freezes_and_catches_one(void)
{
    gide_rtc_write(&s_rtc, 0xD, 0x01);
    s_now += 5;
    TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(5, gide_rtc_read(&s_rtc, 1));
    gide_rtc_write(&s_rtc, 0xD, 0x00);
    TEST_ASSERT_EQUAL_UINT8(9, gide_rtc_read(&s_rtc, 0));
    /* Další čas běží normálně od okamžiku uvolnění. */
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0));
    /* HOLD bez uplynutí sekundy nepřičte nic. */
    gide_rtc_write(&s_rtc, 0xD, 0x01);
    gide_rtc_write(&s_rtc, 0xD, 0x00);
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 1));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 2));
}

/** @brief STOP a RESET nic nedohánějí. */
static void test_stop_no_catch_up(void)
{
    static const uint8_t bits[2] = {GIDE_RTC_F_STOP, GIDE_RTC_F_RESET};
    for (int i = 0; i < 2; i++) {
        start_at(1999, 12, 31, 23, 59, 58);
        gide_rtc_write(&s_rtc, 0xF, (uint8_t)(GIDE_RTC_F_24H | bits[i]));
        s_now += 100;
        TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 0));
        gide_rtc_write(&s_rtc, 0xF, GIDE_RTC_F_24H);
        TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 0));
        TEST_ASSERT_EQUAL_UINT8(5, gide_rtc_read(&s_rtc, 1));
        TEST_ASSERT_EQUAL_UINT8(9, gide_rtc_read(&s_rtc, 2));
        s_now += 1;
        TEST_ASSERT_EQUAL_UINT8(9, gide_rtc_read(&s_rtc, 0));
    }
}

/** @brief HOLD i STOP naráz: uvolnění HOLD při STOP nedohání nic. */
static void test_hold_with_stop(void)
{
    gide_rtc_write(&s_rtc, 0xD, 0x01);
    gide_rtc_write(&s_rtc, 0xF, GIDE_RTC_F_24H | GIDE_RTC_F_STOP);
    s_now += 10;
    gide_rtc_write(&s_rtc, 0xD, 0x00);
    TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 0));
    gide_rtc_write(&s_rtc, 0xF, GIDE_RTC_F_24H);
    TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 0));
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(9, gide_rtc_read(&s_rtc, 0));
}

/** @brief Zápis po číslicích: zapsané se čte zpět, po uvolnění a +1 s je :57. */
static void test_digit_by_digit(void)
{
    /* Zdroj běží na čase, který se liší v každé číslici od zapisovaného 2011-12-28 12:34:56. */
    start_at(1987, 9, 7, 5, 6, 7);
    static const uint8_t val[13] = {6, 5, 4, 3, 2, 1, 8, 2, 2, 1, 1, 1, 0};
    gide_rtc_write(&s_rtc, 0xD, 1);
    for (int i = 0xB; i >= 0; i--) {
        if (i == 0xC)
            continue;
        TEST_ASSERT_NOT_EQUAL_UINT8(val[i], gide_rtc_read(&s_rtc, (unsigned)i));
        gide_rtc_write(&s_rtc, (unsigned)i, val[i]);
        TEST_ASSERT_EQUAL_UINT8(val[i], gide_rtc_read(&s_rtc, (unsigned)i));
    }
    for (unsigned i = 0; i < 0xC; i++)
        TEST_ASSERT_EQUAL_UINT8(val[i], gide_rtc_read(&s_rtc, i));
    gide_rtc_write(&s_rtc, 0xD, 0);
    s_now += 1;
    static const uint8_t exp[12] = {7, 5, 4, 3, 2, 1, 8, 2, 2, 1, 1, 1};
    for (unsigned i = 0; i < 12; i++)
        TEST_ASSERT_EQUAL_UINT8(exp[i], gide_rtc_read(&s_rtc, i));
}

/** @brief Neplatné datum 31. 2. se čte zpět; po +1 s je 3. 3. 2001. */
static void test_invalid_date_until_tick(void)
{
    start_at(2001, 1, 1, 10, 0, 0);
    set_digits(1, 2, 31, 10, 0, 0);
    gide_rtc_write(&s_rtc, 0xD, 0);
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 7));
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 8));
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 7));
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 8));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 9));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 0xA));
}

/** @brief Den v týdnu je nezávislý na datu, posouvá se o půlnoci modulo 7. */
static void test_weekday_independent(void)
{
    start_at(2001, 5, 10, 23, 59, 59);
    gide_rtc_write(&s_rtc, 0xC, 3);
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 0xC));
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(4, gide_rtc_read(&s_rtc, 0xC));
    gide_rtc_write(&s_rtc, 0xC, 6);
    s_now += 86400;
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0xC));
    /* Nepoužitý bit 3 se zahodí. */
    gide_rtc_write(&s_rtc, 0xC, 0x0F);
    TEST_ASSERT_EQUAL_UINT8(7, gide_rtc_read(&s_rtc, 0xC));
}

/** @brief Korekce 30 s: 0 až 29 -> 00, 30 až 59 -> 00 a minuta + 1. */
static void test_adj30(void)
{
    start_at(2001, 2, 28, 12, 34, 29);
    gide_rtc_write(&s_rtc, 0xD, GIDE_RTC_D_ADJ);
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 1));
    TEST_ASSERT_EQUAL_UINT8(4, gide_rtc_read(&s_rtc, 2));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0xD) & 0x0C);
    start_at(2001, 2, 28, 12, 34, 30);
    gide_rtc_write(&s_rtc, 0xD, GIDE_RTC_D_ADJ);
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 1));
    TEST_ASSERT_EQUAL_UINT8(5, gide_rtc_read(&s_rtc, 2));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0xD) & 0x0C);
    /* Přenos přes hodinu a den. */
    start_at(2001, 2, 28, 23, 59, 45);
    gide_rtc_write(&s_rtc, 0xD, GIDE_RTC_D_ADJ);
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 8));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 4));
}

/** @brief Režim 12 h: PM zůstane, 11:59:59 PM -> 12:00 AM a +1 den. */
static void test_12h_pm(void)
{
    start_at(2001, 3, 5, 13, 30, 0);
    gide_rtc_write(&s_rtc, 0xF, 0x00);
    gide_rtc_write(&s_rtc, 5, 4);
    gide_rtc_write(&s_rtc, 4, 1);
    s_now += 3600;
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 4));
    TEST_ASSERT_EQUAL_UINT8(4, gide_rtc_read(&s_rtc, 5));
    /* 11:59:59 PM + 1 s -> 12:00 AM, den + 1. */
    start_at(2001, 3, 5, 23, 59, 59);
    gide_rtc_write(&s_rtc, 0xF, 0x00);
    gide_rtc_write(&s_rtc, 5, 4 | 1);
    gide_rtc_write(&s_rtc, 4, 1);
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 4));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 5));
    TEST_ASSERT_EQUAL_UINT8(6, gide_rtc_read(&s_rtc, 6));
    /* 11:59:59 AM + 1 s -> 12:00 PM, den stejný. */
    gide_rtc_write(&s_rtc, 5, 1);
    gide_rtc_write(&s_rtc, 4, 1);
    gide_rtc_write(&s_rtc, 3, 5);
    gide_rtc_write(&s_rtc, 2, 9);
    gide_rtc_write(&s_rtc, 1, 5);
    gide_rtc_write(&s_rtc, 0, 9);
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 4));
    TEST_ASSERT_EQUAL_UINT8(5, gide_rtc_read(&s_rtc, 5));
    TEST_ASSERT_EQUAL_UINT8(6, gide_rtc_read(&s_rtc, 6));
    /* 12:59:59 PM + 1 s -> 1:00 PM. */
    gide_rtc_write(&s_rtc, 3, 5);
    gide_rtc_write(&s_rtc, 2, 9);
    gide_rtc_write(&s_rtc, 1, 5);
    gide_rtc_write(&s_rtc, 0, 9);
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 4));
    TEST_ASSERT_EQUAL_UINT8(4, gide_rtc_read(&s_rtc, 5));
}

/** @brief V režimu 24 h čte PM/AM bit registru 5 jako 0, obsah zůstane. */
static void test_24h_pm_bit_reads_zero(void)
{
    gide_rtc_write(&s_rtc, 5, 7);
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 5));
    gide_rtc_write(&s_rtc, 0xF, 0x00);
    TEST_ASSERT_EQUAL_UINT8(7, gide_rtc_read(&s_rtc, 5));
}

/** @brief Čas o hodinu zpět posune číslice o hodinu zpět. */
static void test_time_backwards(void)
{
    start_at(2001, 3, 1, 0, 30, 0);
    s_now -= 3600;
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 4));
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 5));
    TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 7));
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 8));
    /* Záporný rozdíl při uvolnění HOLD se počítá jako 0. */
    gide_rtc_write(&s_rtc, 0xD, 1);
    s_now -= 100;
    gide_rtc_write(&s_rtc, 0xD, 0);
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0));
}

/** @brief Peek odpovídá čtení a nemění stav. */
static void test_peek_is_const(void)
{
    s_now += 7;
    st_GIDE_RTC before = s_rtc;
    uint8_t pk[16];
    for (unsigned i = 0; i < 16; i++)
        pk[i] = gide_rtc_peek(&s_rtc, i);
    TEST_ASSERT_EQUAL_MEMORY(&before, &s_rtc, sizeof(before));
    for (unsigned i = 0; i < 16; i++)
        TEST_ASSERT_EQUAL_UINT8(gide_rtc_read(&s_rtc, i), pk[i]);
}

/** @brief Reset pinu CS1 nuluje HOLD a RESET, STOP a 24/12 nechá. */
static void test_machine_reset(void)
{
    gide_rtc_write(&s_rtc, 0xD, 1);
    gide_rtc_write(&s_rtc, 0xF, GIDE_RTC_F_24H | GIDE_RTC_F_STOP | GIDE_RTC_F_RESET);
    gide_rtc_reset(&s_rtc);
    TEST_ASSERT_EQUAL_HEX8(0x02, gide_rtc_read(&s_rtc, 0xD));
    TEST_ASSERT_EQUAL_HEX8(GIDE_RTC_F_24H | GIDE_RTC_F_STOP, gide_rtc_read(&s_rtc, 0xF));
}

/** @brief Řídicí registry: nepoužité bity D se zahodí, E a F se čtou zpět. */
static void test_control_bits(void)
{
    gide_rtc_write(&s_rtc, 0xD, 0xFE);
    TEST_ASSERT_EQUAL_HEX8(0x02, gide_rtc_read(&s_rtc, 0xD));
    gide_rtc_write(&s_rtc, 0xE, 0x0A);
    TEST_ASSERT_EQUAL_HEX8(0x0A, gide_rtc_read(&s_rtc, 0xE));
    gide_rtc_write(&s_rtc, 0xF, 0xFC);
    TEST_ASSERT_EQUAL_HEX8(0x0C, gide_rtc_read(&s_rtc, 0xF));
    gide_rtc_write(&s_rtc, 0x7, 0xFF);
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 0x7));
    gide_rtc_write(&s_rtc, 0x9, 0xFF);
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 0x9));
    gide_rtc_write(&s_rtc, 0x1, 0xFF);
    TEST_ASSERT_EQUAL_UINT8(7, gide_rtc_read(&s_rtc, 0x1));
}

/** @brief Neplatné číslice a velké skoky nikdy nevyjdou z rozsahů. */
static void test_invalid_digits_and_big_jumps(void)
{
    static const int64_t jumps[] = {1, -1, 86400LL * 366 * 100, -86400LL * 366 * 100,
                                    1LL << 40, -(1LL << 40), INT64_MAX / 2, INT64_MIN / 2};
    static const uint8_t mask[13] = {15, 7, 15, 7, 15, 7, 15, 3, 15, 1, 15, 15, 7};
    for (unsigned j = 0; j < sizeof(jumps) / sizeof(jumps[0]); j++) {
        start_at(2001, 3, 1, 0, 30, 0);
        for (unsigned i = 0; i < 13; i++)
            gide_rtc_write(&s_rtc, i, 0x0F);
        s_now += jumps[j];
        for (unsigned i = 0; i < 13; i++) {
            uint8_t v = gide_rtc_read(&s_rtc, i);
            TEST_ASSERT_EQUAL_UINT8(0, v & (uint8_t)~mask[i]);
        }
        /* Po normalizaci je to platný čas. */
        TEST_ASSERT_TRUE(gide_rtc_read(&s_rtc, 0) <= 9);
        TEST_ASSERT_TRUE(gide_rtc_read(&s_rtc, 1) <= 5);
        TEST_ASSERT_TRUE(gide_rtc_read(&s_rtc, 0xC) <= 6);
    }
}

/** @brief Skok o desítky let dopředu i zpět dá správné datum (rok modulo 100). */
static void test_big_jump_exact(void)
{
    start_at(2001, 3, 1, 12, 0, 0);
    s_now = epoch(2057, 12, 25, 6, 7, 8);
    TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(7, gide_rtc_read(&s_rtc, 2));
    TEST_ASSERT_EQUAL_UINT8(6, gide_rtc_read(&s_rtc, 4));
    TEST_ASSERT_EQUAL_UINT8(5, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 7));
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 8));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 9));
    TEST_ASSERT_EQUAL_UINT8(7, gide_rtc_read(&s_rtc, 0xA));
    TEST_ASSERT_EQUAL_UINT8(5, gide_rtc_read(&s_rtc, 0xB));
    s_now = epoch(1983, 2, 28, 23, 59, 59);
    TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 0xA));
    TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 0xB));
}

/** @brief Přestupný rok: 29. 2. 2000 existuje (rok 00 = 2000). */
static void test_leap_year(void)
{
    start_at(2000, 2, 28, 23, 59, 59);
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(9, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 7));
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 8));
}

/** @brief Zdroj NULL: čas se nikdy neposune a nic nespadne. */
static void test_null_source(void)
{
    gide_rtc_init(&s_rtc, NULL, NULL);
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 8));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0xA));
    TEST_ASSERT_EQUAL_UINT8(7, gide_rtc_read(&s_rtc, 0xB));
    TEST_ASSERT_EQUAL_UINT8(4, gide_rtc_read(&s_rtc, 0xC));
}

/** @brief ADJ s číslicemi sekund 60 (neplatné) je zaokrouhlí na celou minutu 12:35:00. */
static void test_adj_sec_60(void)
{
    start_at(2001, 2, 28, 12, 34, 0);
    gide_rtc_write(&s_rtc, 1, 6);
    gide_rtc_write(&s_rtc, 0xD, GIDE_RTC_D_ADJ);
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 1));
    TEST_ASSERT_EQUAL_UINT8(5, gide_rtc_read(&s_rtc, 2));
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 3));
}

/** @brief ADJ zapsané spolu s HOLD: korekce proběhne a HOLD zůstane. */
static void test_adj_with_hold(void)
{
    start_at(2001, 2, 28, 12, 34, 45);
    gide_rtc_write(&s_rtc, 0xD, GIDE_RTC_D_ADJ | GIDE_RTC_D_HOLD);
    TEST_ASSERT_EQUAL_HEX8(0x01, gide_rtc_read(&s_rtc, 0xD));
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0));
    TEST_ASSERT_EQUAL_UINT8(5, gide_rtc_read(&s_rtc, 2));
    TEST_ASSERT_EQUAL_UINT8(3, gide_rtc_read(&s_rtc, 3));
}

/** @brief Hranice století: 79 -> 80 dopředu i zpět. */
static void test_century_step(void)
{
    start_at(2079, 12, 31, 23, 59, 59);
    TEST_ASSERT_EQUAL_UINT8(9, gide_rtc_read(&s_rtc, 0xA));
    TEST_ASSERT_EQUAL_UINT8(7, gide_rtc_read(&s_rtc, 0xB));
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0xA));
    TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 0xB));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 6));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 8));
    s_now -= 1;
    TEST_ASSERT_EQUAL_UINT8(9, gide_rtc_read(&s_rtc, 0xA));
    TEST_ASSERT_EQUAL_UINT8(7, gide_rtc_read(&s_rtc, 0xB));
    start_at(1980, 1, 1, 0, 0, 0);
    s_now -= 1;
    TEST_ASSERT_EQUAL_UINT8(9, gide_rtc_read(&s_rtc, 0xA));
    TEST_ASSERT_EQUAL_UINT8(7, gide_rtc_read(&s_rtc, 0xB));
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 8));
    TEST_ASSERT_EQUAL_UINT8(1, gide_rtc_read(&s_rtc, 9));
    s_now += 1;
    TEST_ASSERT_EQUAL_UINT8(0, gide_rtc_read(&s_rtc, 0xA));
    TEST_ASSERT_EQUAL_UINT8(8, gide_rtc_read(&s_rtc, 0xB));
}

/** @brief Den v týdnu se při přechodu půlnoci zpět sníží (0 -> 6). */
static void test_weekday_backward(void)
{
    start_at(2001, 5, 11, 0, 0, 0);
    gide_rtc_write(&s_rtc, 0xC, 3);
    s_now -= 1;
    TEST_ASSERT_EQUAL_UINT8(2, gide_rtc_read(&s_rtc, 0xC));
    gide_rtc_write(&s_rtc, 0xC, 0);
    s_now -= 86400;
    TEST_ASSERT_EQUAL_UINT8(6, gide_rtc_read(&s_rtc, 0xC));
}

/** @brief Reset pinu CS1 zachová číslice. */
static void test_reset_keeps_digits(void)
{
    start_at(2001, 2, 28, 12, 34, 56);
    set_digits(1, 2, 28, 12, 34, 56);
    uint8_t before[13], after[13];
    for (unsigned i = 0; i < 13; i++)
        before[i] = gide_rtc_read(&s_rtc, i);
    gide_rtc_reset(&s_rtc);
    for (unsigned i = 0; i < 13; i++)
        after[i] = gide_rtc_read(&s_rtc, i);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(before, after, 13);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_digits);
    RUN_TEST(test_rollover);
    RUN_TEST(test_busy_follows_hold);
    RUN_TEST(test_hold_freezes_and_catches_one);
    RUN_TEST(test_stop_no_catch_up);
    RUN_TEST(test_hold_with_stop);
    RUN_TEST(test_digit_by_digit);
    RUN_TEST(test_invalid_date_until_tick);
    RUN_TEST(test_weekday_independent);
    RUN_TEST(test_adj30);
    RUN_TEST(test_12h_pm);
    RUN_TEST(test_24h_pm_bit_reads_zero);
    RUN_TEST(test_time_backwards);
    RUN_TEST(test_peek_is_const);
    RUN_TEST(test_machine_reset);
    RUN_TEST(test_control_bits);
    RUN_TEST(test_invalid_digits_and_big_jumps);
    RUN_TEST(test_big_jump_exact);
    RUN_TEST(test_leap_year);
    RUN_TEST(test_null_source);
    RUN_TEST(test_adj_sec_60);
    RUN_TEST(test_adj_with_hold);
    RUN_TEST(test_century_step);
    RUN_TEST(test_weekday_backward);
    RUN_TEST(test_reset_keeps_digits);
    return UNITY_END();
}
