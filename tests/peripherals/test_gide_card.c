/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_gide_card.c
 * @brief Testy karty GIDE (gide_card.c): dekodér offsetu, fáze LH a záchytné bajty.
 *
 * Standalone test: úložiště disku je v paměti, čas RTC je pevný (1970-01-01).
 */

#include "unity.h"

#include <stdint.h>
#include <string.h>

#include "emulator/hw-generic/gide/gide_card.h"

/** @brief Počet sektorů zkušebního disku. */
#define T_SECTORS 1008u
/** @brief Úložiště disku 0 a 1. */
static uint8_t s_store[GIDE_UNITS][T_SECTORS][GIDE_SECTOR_SIZE];
/** @brief Počet volání čtení a zápisu úložiště. */
static int s_reads, s_writes;
/** @brief Zkoušená karta. */
static st_GIDE_CARD s_card;

/**
 * @brief Slovo číslo `k` sektoru `lba` (vzor dat).
 * @param lba Sektor.
 * @param k   Pořadí slova 0 až 255.
 * @return Slovo.
 */
static uint16_t sec_word(uint32_t lba, unsigned k)
{
    return (uint16_t)(lba * 257u + k * 3u + 0x1234u);
}

/** @brief Zpětné volání čtení úložiště. */
static int io_read(void *user, int unit, uint32_t lba, uint8_t *buf)
{
    (void)user;
    s_reads++;
    memcpy(buf, s_store[unit][lba], GIDE_SECTOR_SIZE);
    return 0;
}

/** @brief Zpětné volání zápisu úložiště. */
static int io_write(void *user, int unit, uint32_t lba, const uint8_t *buf)
{
    (void)user;
    s_writes++;
    memcpy(s_store[unit][lba], buf, GIDE_SECTOR_SIZE);
    return 0;
}

/** @brief Čas zdroje RTC v sekundách od 1970 (setUp nuluje). */
static int64_t s_now;

/** @brief Počet volání zdroje času a krok, o který se čas posune při každém volání. */
static int s_now_calls;
static int64_t s_now_step;

/** @brief Zdroj času: s_now (výchozí 1970-01-01 00:00:00). */
static int64_t now_cb(void *user)
{
    (void)user;
    s_now_calls++;
    int64_t t = s_now;
    s_now += s_now_step;
    return t;
}

/** @brief Naplní úložiště vzorem a vytvoří kartu s diskem 0 (master). */
void setUp(void)
{
    st_GIDE_ATA_IO io = { io_read, io_write, NULL };
    for (int u = 0; u < GIDE_UNITS; u++)
        for (uint32_t s = 0; s < T_SECTORS; s++)
            for (unsigned k = 0; k < 256; k++) {
                uint16_t w = sec_word(s, k);
                s_store[u][s][2 * k] = (uint8_t)(w & 0xFF);
                s_store[u][s][2 * k + 1] = (uint8_t)(w >> 8);
            }
    s_now = 0;
    s_now_step = 0;
    s_now_calls = 0;
    s_reads = s_writes = 0;
    gide_card_init(&s_card, &io, now_cb, NULL);
    gide_ata_set_media(&s_card.ata, 0, T_SECTORS, false);
}

/** @brief Bez úklidu. */
void tearDown(void)
{
}

/** @brief Čtení portu s offsetem `off` (idle A0h, bez výstupu driven). */
static uint8_t in(unsigned off)
{
    return gide_card_read(&s_card, (uint16_t)(0x80 + off), 0xA0, NULL);
}

/** @brief Zápis na port s offsetem `off`. */
static void out(unsigned off, uint8_t v)
{
    gide_card_write(&s_card, (uint16_t)(0x80 + off), v);
}

/**
 * @brief Zahájí přenos `cnt` sektorů od LBA `lba` příkazem `cmd` na disku 0.
 * @param cmd 20h čtení, 30h zápis.
 * @param lba Adresa LBA.
 * @param cnt Počet sektorů.
 */
static void start(uint8_t cmd, uint32_t lba, uint8_t cnt)
{
    out(8 + 2, cnt);
    out(8 + 3, (uint8_t)lba);
    out(8 + 4, (uint8_t)(lba >> 8));
    out(8 + 5, (uint8_t)(lba >> 16));
    out(8 + 6, 0xE0);
    out(8 + 7, cmd);
}

/** @brief IN, IN: dolní a horní bajt, disk přečten jednou. */
static void test_read_word_order(void)
{
    start(0x20, 2, 1);
    TEST_ASSERT_EQUAL_UINT8(sec_word(2, 0) & 0xFF, in(8));
    TEST_ASSERT_EQUAL_UINT8(sec_word(2, 0) >> 8, in(8));
    TEST_ASSERT_EQUAL_UINT8(sec_word(2, 1) & 0xFF, in(8));
    TEST_ASSERT_EQUAL_INT(1, s_reads);
}

/** @brief Offsety 4 až 7 fázi nemění. */
static void test_altstatus_keeps_phase(void)
{
    start(0x20, 0, 1);
    in(8);
    in(6); in(7); in(5); in(4);
    TEST_ASSERT_EQUAL_UINT8(1, s_card.phase);
    TEST_ASSERT_EQUAL_UINT8(sec_word(0, 0) >> 8, in(8));
    out(4, 1); out(5, 1); out(6, 0); out(7, 1);
    TEST_ASSERT_EQUAL_UINT8(0, s_card.phase);
}

/** @brief Offsety 9 až 15 nulují fázi při čtení i zápisu. */
static void test_status_resets_phase(void)
{
    for (unsigned off = 9; off <= 15; off++) {
        setUp();
        start(0x20, 0, 1);
        in(8);
        TEST_ASSERT_EQUAL_UINT8(1, s_card.phase);
        in(off);
        TEST_ASSERT_EQUAL_UINT8(0, s_card.phase);
        in(8);
        out(off, off == 15 ? 0xE7 : 0); /* zápis ve fázi 1; na offset 15 neškodný příkaz E7h */
        TEST_ASSERT_EQUAL_UINT8(0, s_card.phase);
    }
    setUp();
    start(0x20, 0, 1);
    in(8);
    in(0xF);
    TEST_ASSERT_EQUAL_UINT8(sec_word(0, 1) & 0xFF, in(8));
}

/** @brief Po IN a OUT dostane disk dolní bajt přečteného slova a nový horní bajt. */
static void test_in_then_out(void)
{
    start(0x20, 0, 1);
    TEST_ASSERT_EQUAL_UINT8(0x34, in(8)); /* sec_word(0, 0) = 1234h */
    TEST_ASSERT_EQUAL_UINT8(1, s_card.phase);
    gide_ata_set_reg(&s_card.ata, 7, 0x30); /* bez dat na kartě: zápis sektoru od LBA 0 */
    out(8, 0x56);
    TEST_ASSERT_EQUAL_UINT8(0, s_card.phase);
    for (unsigned i = 1; i < 256; i++) { out(8, 0); out(8, 0); }
    TEST_ASSERT_EQUAL_INT(1, s_writes);
    TEST_ASSERT_EQUAL_UINT8(0x34, s_store[0][0][0]);
    TEST_ASSERT_EQUAL_UINT8(0x56, s_store[0][0][1]);
}

/** @brief OUT, IN: druhý bajt je FFh i po jiných datech, disk se nečte ani neposune. */
static void test_out_then_in(void)
{
    start(0x20, 0, 1);
    in(8);
    in(8); /* latch_hi nyní nese horní bajt slova 0 (nikoli FFh) */
    uint16_t pos = s_card.ata.unit[0].word_pos;
    out(8, 0x12);
    TEST_ASSERT_EQUAL_UINT8(1, s_card.phase);
    TEST_ASSERT_EQUAL_UINT8(0x12, s_card.latch_lo);
    TEST_ASSERT_EQUAL_UINT8(0xFF, in(8));
    TEST_ASSERT_EQUAL_UINT8(0, s_card.phase);
    TEST_ASSERT_EQUAL_INT(1, s_reads);
    TEST_ASSERT_EQUAL_UINT16(pos, s_card.ata.unit[0].word_pos);
}

/** @brief RESET fázi ani záchyty nemění, power_on je vrací. */
static void test_machine_reset_keeps_phase(void)
{
    start(0x20, 0, 1);
    in(8);
    uint8_t hi = s_card.latch_hi;
    gide_card_reset(&s_card);
    TEST_ASSERT_EQUAL_UINT8(1, s_card.phase);
    TEST_ASSERT_EQUAL_UINT8(hi, s_card.latch_hi);
    gide_card_power_on(&s_card);
    TEST_ASSERT_EQUAL_UINT8(0, s_card.phase);
    TEST_ASSERT_EQUAL_UINT8(0xFF, s_card.latch_hi);
    TEST_ASSERT_EQUAL_UINT8(0xFF, s_card.latch_lo);
}

/** @brief Datový port bez DRQ vrací FFh a fáze se přepíná. */
static void test_phase_toggles_without_drq(void)
{
    TEST_ASSERT_EQUAL_UINT8(0xFF, in(8));
    TEST_ASSERT_EQUAL_UINT8(1, s_card.phase);
}

/** @brief RTC: registr podle A8 až A11, horní bity z idle, driven 0Fh. */
static void test_rtc_register_select(void)
{
    uint8_t d = 0;
    uint8_t v = gide_card_read(&s_card, 0x0B85, 0xA0, &d);
    TEST_ASSERT_EQUAL_UINT8(0xA7, v); /* rok 1970: desítky 7 */
    TEST_ASSERT_EQUAL_UINT8(0x0F, d);
}

/** @brief Offset 4 nebudí, offset 7 vrací FFh. */
static void test_offset4(void)
{
    uint8_t d = 0x55;
    TEST_ASSERT_EQUAL_UINT8(0xA0, gide_card_read(&s_card, 0x84, 0xA0, &d));
    TEST_ASSERT_EQUAL_UINT8(0x00, d);
    TEST_ASSERT_FALSE(gide_card_write(&s_card, 0x84, 1));
    TEST_ASSERT_FALSE(gide_card_write(&s_card, 0x80, 1));
    TEST_ASSERT_EQUAL_UINT8(0xA0, gide_card_read(&s_card, 0x82, 0xA0, &d));
    TEST_ASSERT_EQUAL_UINT8(0x00, d);
    TEST_ASSERT_EQUAL_UINT8(0xFF, gide_card_read(&s_card, 0x87, 0xA0, &d));
    TEST_ASSERT_EQUAL_UINT8(0xFF, d);
    TEST_ASSERT_TRUE(gide_card_write(&s_card, 0x87, 1));
}

/** @brief Peek mezi bajty nic nemění a vrací, co by vrátilo čtení. */
static void test_peek_between_bytes(void)
{
    start(0x20, 1, 1);
    st_GIDE_CARD before;
    memcpy(&before, &s_card, sizeof before);
    uint8_t d;
    TEST_ASSERT_EQUAL_UINT8(sec_word(1, 0) & 0xFF, gide_card_peek(&s_card, 0x88, 0xA0, &d));
    TEST_ASSERT_EQUAL_MEMORY(&before, &s_card, sizeof before);
    in(8);
    memcpy(&before, &s_card, sizeof before);
    TEST_ASSERT_EQUAL_UINT8(sec_word(1, 0) >> 8, gide_card_peek(&s_card, 0x88, 0xA0, &d));
    TEST_ASSERT_EQUAL_UINT8(0x58, gide_card_peek(&s_card, 0x86, 0xA0, &d)); /* DRDY, DSC, DRQ */
    gide_card_peek(&s_card, 0x0885, 0xA0, &d);
    gide_card_peek(&s_card, 0x8F, 0xA0, &d);
    TEST_ASSERT_EQUAL_MEMORY(&before, &s_card, sizeof before);
}

/** @brief Celý sektor po bajtech v obou směrech. */
static void test_full_sector_256_words(void)
{
    start(0x20, 5, 1);
    for (unsigned k = 0; k < 256; k++) {
        TEST_ASSERT_EQUAL_UINT8(sec_word(5, k) & 0xFF, in(8));
        TEST_ASSERT_EQUAL_UINT8(sec_word(5, k) >> 8, in(8));
    }
    TEST_ASSERT_EQUAL_UINT8(0x50, in(0xF));
    start(0x30, 7, 1);
    for (unsigned k = 0; k < 256; k++) {
        out(8, (uint8_t)k);
        out(8, (uint8_t)(255 - k));
    }
    TEST_ASSERT_EQUAL_INT(1, s_writes);
    for (unsigned k = 0; k < 256; k++) {
        TEST_ASSERT_EQUAL_UINT8(k, s_store[0][7][2 * k]);
        TEST_ASSERT_EQUAL_UINT8(255 - k, s_store[0][7][2 * k + 1]);
    }
}

/** @brief RTC: zápis a čtení zpět přes adresové bity A8 až A11, sousední registry beze změny. */
static void test_rtc_write_roundtrip(void)
{
    uint8_t r0 = gide_card_read(&s_card, 0x0085, 0xA0, NULL);
    TEST_ASSERT_TRUE(gide_card_write(&s_card, 0x0185, 5));
    TEST_ASSERT_TRUE(gide_card_write(&s_card, 0x0385, 3));
    TEST_ASSERT_EQUAL_UINT8(0xA5, gide_card_read(&s_card, 0x0185, 0xA0, NULL));
    TEST_ASSERT_EQUAL_UINT8(0xA3, gide_card_read(&s_card, 0x0385, 0xA0, NULL));
    TEST_ASSERT_EQUAL_UINT8(r0, gide_card_read(&s_card, 0x0085, 0xA0, NULL));
}

/** @brief SRST přes offset 6 se čte jako 80h na offsetech 6 i 15 a po uvolnění zmizí. */
static void test_srst_via_offset6(void)
{
    out(6, GIDE_DEVCTL_SRST);
    TEST_ASSERT_EQUAL_UINT8(0x80, in(6));
    TEST_ASSERT_EQUAL_UINT8(0x80, in(15));
    out(6, 0);
    TEST_ASSERT_EQUAL_UINT8(0x50, in(6));
}

/** @brief Zápisy na offsety 4 až 7 ve fázi 1 fázi nemění. */
static void test_write_4_7_keeps_phase_1(void)
{
    start(0x20, 0, 1);
    in(8);
    for (unsigned off = 4; off <= 7; off++) {
        gide_card_write(&s_card, (uint16_t)(0x80 + off), 0);
        TEST_ASSERT_EQUAL_UINT8(1, s_card.phase);
    }
}

/** @brief Čtení i peek na všech 16 offsetech ve fázích 0 i 1: stejná hodnota, maska i očekávaná maska. */
static void test_peek_equals_read_all_offsets(void)
{
    for (unsigned ph = 0; ph < 2; ph++)
        for (unsigned off = 0; off < 16; off++) {
            setUp();
            start(0x20, 0, 1);
            if (ph)
                in(8);
            uint16_t addr = (uint16_t)(0x0780 + off);
            uint8_t pd = 0x55, rd = 0xAA;
            uint8_t pv = gide_card_peek(&s_card, addr, 0xA0, &pd);
            uint8_t rv = gide_card_read(&s_card, addr, 0xA0, &rd);
            uint8_t want = off < 5 ? 0x00 : (off == 5 ? 0x0F : 0xFF);
            TEST_ASSERT_EQUAL_UINT8(rv, pv);
            TEST_ASSERT_EQUAL_UINT8(rd, pd);
            TEST_ASSERT_EQUAL_UINT8(want, rd);
        }
}

/** @brief Zápis na offset 7 nemění stav karty. */
static void test_write7_no_effect(void)
{
    start(0x20, 0, 1);
    in(8);
    st_GIDE_CARD before;
    memcpy(&before, &s_card, sizeof before);
    TEST_ASSERT_TRUE(gide_card_write(&s_card, 0x87, 0x5A));
    TEST_ASSERT_EQUAL_MEMORY(&before, &s_card, sizeof before);
}

/** @brief RESET a power_on zahodí rozpracovaný přenos (DRQ zmizí). */
static void test_reset_power_on_discard_transfer(void)
{
    start(0x20, 0, 1);
    in(8);
    TEST_ASSERT_BITS_HIGH(GIDE_ST_DRQ, in(6));
    gide_card_reset(&s_card);
    TEST_ASSERT_BITS_LOW(GIDE_ST_DRQ, in(6));
    start(0x20, 0, 1);
    TEST_ASSERT_BITS_HIGH(GIDE_ST_DRQ, in(6));
    gide_card_power_on(&s_card);
    TEST_ASSERT_BITS_LOW(GIDE_ST_DRQ, in(6));
}

/** @brief RESET nuluje HOLD a nemění záchyty; power_on HOLD i číslice RTC ponechá. */
static void test_reset_power_on_rtc_and_latches(void)
{
    gide_card_write(&s_card, 0x0185, 5);
    gide_card_write(&s_card, 0x0D85, GIDE_RTC_D_HOLD);
    start(0x20, 0, 1);
    in(8);
    s_card.latch_lo = 0x11;
    s_card.latch_hi = 0x22;
    gide_card_power_on(&s_card);
    TEST_ASSERT_BITS_HIGH(GIDE_RTC_D_HOLD, gide_card_read(&s_card, 0x0D85, 0, NULL));
    TEST_ASSERT_EQUAL_UINT8(5, gide_card_read(&s_card, 0x0185, 0, NULL));
    s_card.latch_lo = 0x11;
    s_card.latch_hi = 0x22;
    s_card.phase = 1;
    gide_card_reset(&s_card);
    TEST_ASSERT_BITS_LOW(GIDE_RTC_D_HOLD, gide_card_read(&s_card, 0x0D85, 0, NULL));
    TEST_ASSERT_EQUAL_UINT8(5, gide_card_read(&s_card, 0x0185, 0, NULL));
    TEST_ASSERT_EQUAL_UINT8(0x11, s_card.latch_lo);
    TEST_ASSERT_EQUAL_UINT8(0x22, s_card.latch_hi);
    TEST_ASSERT_EQUAL_UINT8(1, s_card.phase);
}

/** @brief Čtení RTC posune číslice podle času zdroje, peek ne. */
static void test_rtc_read_advances_time_peek_not(void)
{
    s_now = 5;
    uint8_t d;
    gide_card_peek(&s_card, 0x0085, 0xA0, &d);
    TEST_ASSERT_EQUAL_UINT8(0, s_card.rtc.digit[0]);
    TEST_ASSERT_EQUAL_UINT8(0xA5, gide_card_read(&s_card, 0x0085, 0xA0, &d));
    TEST_ASSERT_EQUAL_UINT8(5, s_card.rtc.digit[0]);
}

/** @brief Inicializace nastaví stav po zapnutí bez ohledu na původní obsah struktury. */
static void test_init_power_on_state(void)
{
    st_GIDE_ATA_IO io = { io_read, io_write, NULL };
    memset(&s_card, 0xAA, sizeof s_card);
    gide_card_init(&s_card, &io, now_cb, NULL);
    TEST_ASSERT_EQUAL_UINT8(0, s_card.phase);
    TEST_ASSERT_EQUAL_UINT8(0xFF, s_card.latch_lo);
    TEST_ASSERT_EQUAL_UINT8(0xFF, s_card.latch_hi);
}

/** @brief Čtení RTC zjistí čas jen jednou a vrácená číslice je ta, která se uložila. */
static void test_rtc_read_fetches_time_once(void)
{
    s_now = 5;
    s_now_step = 1;
    s_now_calls = 0;
    uint8_t v = gide_card_read(&s_card, 0x0085, 0xA0, NULL);
    TEST_ASSERT_EQUAL_INT(1, s_now_calls);
    TEST_ASSERT_EQUAL_UINT8(0xA0 | s_card.rtc.digit[0], v);
}

/** @brief Poslední příkaz disku přežije RESET stroje, vypnutí a zapnutí karty ho zapomene. */
static void test_last_command_cleared_by_power_on(void)
{
    start(0x20, 0, 1);
    gide_card_reset(&s_card);
    TEST_ASSERT_TRUE(s_card.ata.unit[0].cmd_seen);
    TEST_ASSERT_EQUAL_HEX8(0x20, s_card.ata.unit[0].last_cmd);
    gide_card_power_on(&s_card);
    TEST_ASSERT_FALSE(s_card.ata.unit[0].cmd_seen);
    TEST_ASSERT_EQUAL_HEX8(0x00, s_card.ata.unit[0].last_cmd);
}

/** @brief Spouští všechny testy karty. */
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_read_word_order);
    RUN_TEST(test_altstatus_keeps_phase);
    RUN_TEST(test_status_resets_phase);
    RUN_TEST(test_in_then_out);
    RUN_TEST(test_out_then_in);
    RUN_TEST(test_machine_reset_keeps_phase);
    RUN_TEST(test_phase_toggles_without_drq);
    RUN_TEST(test_rtc_register_select);
    RUN_TEST(test_offset4);
    RUN_TEST(test_peek_between_bytes);
    RUN_TEST(test_full_sector_256_words);
    RUN_TEST(test_rtc_write_roundtrip);
    RUN_TEST(test_srst_via_offset6);
    RUN_TEST(test_write_4_7_keeps_phase_1);
    RUN_TEST(test_peek_equals_read_all_offsets);
    RUN_TEST(test_write7_no_effect);
    RUN_TEST(test_reset_power_on_discard_transfer);
    RUN_TEST(test_reset_power_on_rtc_and_latches);
    RUN_TEST(test_rtc_read_advances_time_peek_not);
    RUN_TEST(test_init_power_on_state);
    RUN_TEST(test_rtc_read_fetches_time_once);
    RUN_TEST(test_last_command_cleared_by_power_on);
    return UNITY_END();
}
