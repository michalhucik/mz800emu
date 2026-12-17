/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_gide_ata.c
 * @brief Testy modelu dvou disků ATA karty GIDE (gide_ata.c).
 *
 * Standalone test: modul nezávisí na emulátoru. Úložiště je v paměti, každý sektor
 * má obsah odvozený z čísla sektoru (@ref sec_word), zpětná volání počítají své
 * zavolání a umí selhat na požádání. Disk 0 má 2016 + 5 sektorů (ocas jen přes LBA),
 * disk 1 má 1008 sektorů.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "emulator/hw-generic/gide/gide_ata.h"

/** @brief Počet sektorů disku 0: 2016 (2 válce 16 x 63) + 5 navíc. */
#define T0_SECTORS 2021u
/** @brief Počet sektorů disku 1: 1 válec. */
#define T1_SECTORS 1008u

/** @brief Úložiště obou disků v paměti. */
static uint8_t s_store[GIDE_UNITS][T0_SECTORS][GIDE_SECTOR_SIZE];
/** @brief Počet volání read. */
static int s_reads;
/** @brief Počet volání write. */
static int s_writes;
/** @brief Příznak: read selhává. */
static bool s_fail_read;
/** @brief Příznak: write selhává. */
static bool s_fail_write;
/** @brief Kanál ATA zkoušený testy. */
static st_GIDE_ATA s_ata;

/**
 * @brief Očekávané k-té slovo sektoru `lba` (vzorec, kterým se plní úložiště).
 * @param lba Číslo sektoru.
 * @param k   Pořadí slova 0 až 255.
 * @return Slovo.
 */
static uint16_t sec_word(uint32_t lba, unsigned k)
{
    return (uint16_t)(lba * 257u + k * 3u + 0x1234u);
}

/** @brief Zpětné volání čtení: kopie z úložiště, počítá volání. */
static int io_read(void *user, int unit, uint32_t lba, uint8_t *buf)
{
    (void)user;
    s_reads++;
    if (s_fail_read) return -1;
    memcpy(buf, s_store[unit][lba], GIDE_SECTOR_SIZE);
    return 0;
}

/** @brief Zpětné volání zápisu: kopie do úložiště, počítá volání. */
static int io_write(void *user, int unit, uint32_t lba, const uint8_t *buf)
{
    (void)user;
    s_writes++;
    if (s_fail_write) return -1;
    memcpy(s_store[unit][lba], buf, GIDE_SECTOR_SIZE);
    return 0;
}

void setUp(void)
{
    st_GIDE_ATA_IO io = { io_read, io_write, NULL };
    for (int u = 0; u < GIDE_UNITS; u++)
        for (uint32_t s = 0; s < T0_SECTORS; s++)
            for (unsigned k = 0; k < 256; k++) {
                uint16_t w = sec_word(s, k);
                s_store[u][s][2 * k] = (uint8_t)(w & 0xFF);
                s_store[u][s][2 * k + 1] = (uint8_t)(w >> 8);
            }
    s_reads = s_writes = 0;
    s_fail_read = s_fail_write = false;
    gide_ata_init(&s_ata, &io);
    gide_ata_set_media(&s_ata, 0, T0_SECTORS, false);
    gide_ata_set_media(&s_ata, 1, T1_SECTORS, false);
}

void tearDown(void)
{
}

/**
 * @brief Nastaví adresaci LBA a počet sektorů pro disk `unit` (registry 2 až 6).
 * @param unit Disk 0 nebo 1.
 * @param lba  Adresa LBA28.
 * @param cnt  Sector Count (0 = 256).
 */
static void set_lba(int unit, uint32_t lba, uint8_t cnt)
{
    gide_ata_set_reg(&s_ata, 2, cnt);
    gide_ata_set_reg(&s_ata, 3, (uint8_t)lba);
    gide_ata_set_reg(&s_ata, 4, (uint8_t)(lba >> 8));
    gide_ata_set_reg(&s_ata, 5, (uint8_t)(lba >> 16));
    gide_ata_set_reg(&s_ata, 6, (uint8_t)(0xE0u | (unit ? GIDE_DH_DEV : 0) | ((lba >> 24) & 0x0F)));
}

/** @brief Přečte `n` slov a vrátí poslední z nich. */
static uint16_t read_words(unsigned n)
{
    uint16_t w = 0;
    for (unsigned i = 0; i < n; i++) w = gide_ata_read_data(&s_ata);
    return w;
}

/** @brief Zapíše `n` slov hodnotou `v + pořadí`. */
static void write_words(unsigned n, uint16_t v)
{
    for (unsigned i = 0; i < n; i++) gide_ata_write_data(&s_ata, (uint16_t)(v + i));
}

/** @brief Ověří podpis po resetu na vybraném disku. */
static void assert_signature(void)
{
    static const uint8_t exp[6] = { 0x01, 0x01, 0x01, 0x00, 0x00, 0x00 };
    for (unsigned r = 1; r <= 6; r++) TEST_ASSERT_EQUAL_HEX8(exp[r - 1], gide_ata_get_reg(&s_ata, r));
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
}

static void test_signature_after_reset(void)
{
    gide_ata_reset(&s_ata);
    assert_signature();
    set_lba(0, 5, 3);
    gide_ata_set_devctl(&s_ata, GIDE_DEVCTL_SRST);
    gide_ata_set_devctl(&s_ata, 0);
    assert_signature();
}

static void test_srst_held(void)
{
    set_lba(0, 0, 1);
    gide_ata_set_devctl(&s_ata, GIDE_DEVCTL_SRST);
    TEST_ASSERT_EQUAL_HEX8(0x80, gide_ata_get_altstatus(&s_ata));
    TEST_ASSERT_EQUAL_HEX8(0x80, gide_ata_get_reg(&s_ata, 7));
    gide_ata_set_reg(&s_ata, 7, 0x20);
    TEST_ASSERT_EQUAL_INT(0, s_reads);
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, gide_ata_read_data(&s_ata));
    gide_ata_set_devctl(&s_ata, 0);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_altstatus(&s_ata));
    TEST_ASSERT_EQUAL_INT(0, s_reads);
}

static void test_diag_runs_on_both(void)
{
    gide_ata_set_reg(&s_ata, 2, 5);
    gide_ata_set_reg(&s_ata, 6, GIDE_DH_DEV);
    gide_ata_set_reg(&s_ata, 7, 0x90);
    for (int u = 0; u < 2; u++) {
        TEST_ASSERT_EQUAL_HEX8(0x01, s_ata.unit[u].error);
        TEST_ASSERT_EQUAL_HEX8(0x01, s_ata.unit[u].count);
        TEST_ASSERT_EQUAL_HEX8(0x00, s_ata.unit[u].devhead);
    }
    TEST_ASSERT_EQUAL_HEX8(0x00, gide_ata_get_reg(&s_ata, 6));
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
}

static void test_read_lba0_first_sector(void)
{
    set_lba(0, 0, 1);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    TEST_ASSERT_EQUAL_HEX8(0x58, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX16(sec_word(0, 0), gide_ata_read_data(&s_ata));
    TEST_ASSERT_EQUAL_HEX16(sec_word(0, 1), gide_ata_read_data(&s_ata));
    TEST_ASSERT_EQUAL_HEX16(sec_word(0, 255), read_words(254));
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_INT(1, s_reads);
}

static void test_chs_matches_lba(void)
{
    uint32_t lba = (1 * 16 + 2) * 63 + 2;
    gide_ata_set_reg(&s_ata, 2, 1);
    gide_ata_set_reg(&s_ata, 3, 3);
    gide_ata_set_reg(&s_ata, 4, 1);
    gide_ata_set_reg(&s_ata, 5, 0);
    gide_ata_set_reg(&s_ata, 6, 0xA2);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    TEST_ASSERT_EQUAL_HEX8(0x58, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX16(sec_word(lba, 0), gide_ata_read_data(&s_ata));
}

static void test_count_zero_is_256(void)
{
    set_lba(0, 0, 0);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    for (unsigned s = 0; s < 256; s++) {
        for (unsigned k = 0; k < 256; k++) {
            TEST_ASSERT_EQUAL_HEX8(0x58, gide_ata_get_reg(&s_ata, 7));
            TEST_ASSERT_EQUAL_HEX16(sec_word(s, k), gide_ata_read_data(&s_ata));
        }
    }
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_INT(256, s_reads);
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 2));
}

static void test_multi_updates_regs(void)
{
    set_lba(0, 10, 3);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    read_words(256);
    TEST_ASSERT_EQUAL_HEX8(2, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_HEX8(11, gide_ata_get_reg(&s_ata, 3));
    TEST_ASSERT_EQUAL_HEX16(sec_word(11, 0), gide_ata_peek_data(&s_ata));
    read_words(256);
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_HEX8(12, gide_ata_get_reg(&s_ata, 3));
    read_words(256);
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_HEX8(12, gide_ata_get_reg(&s_ata, 3));
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
}

static void test_read_past_end(void)
{
    uint32_t total = T0_SECTORS;
    set_lba(0, total - 2, 4);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    read_words(512);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_IDNF, gide_ata_get_reg(&s_ata, 1));
    TEST_ASSERT_EQUAL_HEX8(2, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_HEX8((uint8_t)total, gide_ata_get_reg(&s_ata, 3));
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(total >> 8), gide_ata_get_reg(&s_ata, 4));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 5));
    TEST_ASSERT_EQUAL_INT(2, s_reads);
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, gide_ata_read_data(&s_ata));
}

static void test_write_two_sectors(void)
{
    static uint8_t before[GIDE_UNITS][T0_SECTORS][GIDE_SECTOR_SIZE];
    memcpy(before, s_store, sizeof(before));
    set_lba(0, 100, 2);
    gide_ata_set_reg(&s_ata, 7, 0x30);
    TEST_ASSERT_EQUAL_HEX8(0x58, gide_ata_get_reg(&s_ata, 7));
    write_words(256, 0x4000);
    TEST_ASSERT_EQUAL_INT(1, s_writes);
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_HEX8(101, gide_ata_get_reg(&s_ata, 3));
    TEST_ASSERT_EQUAL_HEX8(0x58, gide_ata_get_reg(&s_ata, 7));
    write_words(256, 0x5000);
    TEST_ASSERT_EQUAL_INT(2, s_writes);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_HEX8(0x00, s_store[0][100][0]);
    TEST_ASSERT_EQUAL_HEX8(0x40, s_store[0][100][1]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, s_store[0][100][510]);
    TEST_ASSERT_EQUAL_HEX8(0x40, s_store[0][100][511]);
    TEST_ASSERT_EQUAL_HEX8(0x00, s_store[0][101][0]);
    TEST_ASSERT_EQUAL_HEX8(0x50, s_store[0][101][1]);
    memcpy(s_store[0][100], before[0][100], 2 * GIDE_SECTOR_SIZE);
    TEST_ASSERT_EQUAL_MEMORY(before, s_store, sizeof(before));
}

/** @brief Spustí zápis 2 sektorů a zapíše 255 slov z 256. */
static void start_partial_write(void)
{
    set_lba(0, 50, 2);
    gide_ata_set_reg(&s_ata, 7, 0x30);
    write_words(255, 0x1111);
}

static void test_partial_write_discarded(void)
{
    start_partial_write();
    gide_ata_set_reg(&s_ata, 7, 0xE7);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    gide_ata_write_data(&s_ata, 0x2222);
    TEST_ASSERT_EQUAL_INT(0, s_writes);

    setUp();
    start_partial_write();
    gide_ata_set_devctl(&s_ata, GIDE_DEVCTL_SRST);
    gide_ata_set_devctl(&s_ata, 0);
    gide_ata_write_data(&s_ata, 0x2222);
    TEST_ASSERT_EQUAL_INT(0, s_writes);

    setUp();
    start_partial_write();
    gide_ata_reset(&s_ata);
    gide_ata_write_data(&s_ata, 0x2222);
    TEST_ASSERT_EQUAL_INT(0, s_writes);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
}

static void test_write_readonly(void)
{
    gide_ata_set_media(&s_ata, 0, T0_SECTORS, true);
    set_lba(0, 5, 1);
    gide_ata_set_reg(&s_ata, 7, 0x30);
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_ABRT, gide_ata_get_reg(&s_ata, 1));
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    write_words(256, 0);
    TEST_ASSERT_EQUAL_INT(0, s_writes);
}

static void test_host_error_is_unc(void)
{
    s_fail_read = true;
    set_lba(0, 5, 1);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_UNC, gide_ata_get_reg(&s_ata, 1));
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    s_fail_read = false;
    gide_ata_set_reg(&s_ata, 7, 0x20);
    TEST_ASSERT_EQUAL_HEX8(0x58, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 1));
    read_words(256);

    s_fail_write = true;
    set_lba(0, 6, 1);
    gide_ata_set_reg(&s_ata, 7, 0x30);
    write_words(256, 0);
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_UNC, gide_ata_get_reg(&s_ata, 1));
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    s_fail_write = false;
    gide_ata_set_reg(&s_ata, 7, 0xE7);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
}

static void test_seek_recalibrate(void)
{
    set_lba(0, 5, 1);
    gide_ata_set_reg(&s_ata, 7, 0x70);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(5, gide_ata_get_reg(&s_ata, 3));
    set_lba(0, T0_SECTORS, 1);
    gide_ata_set_reg(&s_ata, 7, 0x7F);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_IDNF, gide_ata_get_reg(&s_ata, 1));
    TEST_ASSERT_EQUAL_HEX8((uint8_t)T0_SECTORS, gide_ata_get_reg(&s_ata, 3));

    /* RECALIBRATE v CHS: válec 0, hlava 0, sektor 1 */
    gide_ata_set_reg(&s_ata, 3, 9);
    gide_ata_set_reg(&s_ata, 4, 1);
    gide_ata_set_reg(&s_ata, 5, 0);
    gide_ata_set_reg(&s_ata, 6, 0xA3);
    gide_ata_set_reg(&s_ata, 7, 0x10);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 4));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 5));
    TEST_ASSERT_EQUAL_HEX8(0xA0, gide_ata_get_reg(&s_ata, 6));
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 3));
    /* v LBA: sektor 0 */
    set_lba(0, 0x0100FF, 1);
    gide_ata_set_reg(&s_ata, 7, 0x1F);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 3));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 4));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 5));
    TEST_ASSERT_EQUAL_HEX8(0xE0, gide_ata_get_reg(&s_ata, 6));
}

/** @brief Spustí IDENTIFY na vybraném disku a přečte 256 slov do `w`. */
static void do_identify(uint16_t *w)
{
    gide_ata_set_reg(&s_ata, 7, 0xEC);
    TEST_ASSERT_EQUAL_HEX8(0x58, gide_ata_get_reg(&s_ata, 7));
    for (int i = 0; i < 256; i++) w[i] = gide_ata_read_data(&s_ata);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, gide_ata_read_data(&s_ata));
}

static void test_init_params(void)
{
    uint16_t w[256];
    gide_ata_set_reg(&s_ata, 2, 40);
    gide_ata_set_reg(&s_ata, 6, 0xA3);
    gide_ata_set_reg(&s_ata, 7, 0x91);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    do_identify(w);
    TEST_ASSERT_EQUAL_UINT16(T0_SECTORS / 160, w[54]);
    TEST_ASSERT_EQUAL_UINT16(4, w[55]);
    TEST_ASSERT_EQUAL_UINT16(40, w[56]);
    TEST_ASSERT_EQUAL_UINT16((T0_SECTORS / 160) * 160, w[57]);
    TEST_ASSERT_EQUAL_UINT16(0, w[58]);
    /* Sector Count 0 = ABRT beze změny geometrie */
    gide_ata_set_reg(&s_ata, 2, 0);
    gide_ata_set_reg(&s_ata, 6, 0xA7);
    gide_ata_set_reg(&s_ata, 7, 0x91);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_ABRT, gide_ata_get_reg(&s_ata, 1));
    TEST_ASSERT_EQUAL_UINT8(4, s_ata.unit[0].heads);
    TEST_ASSERT_EQUAL_UINT8(40, s_ata.unit[0].spt);
}

static void test_identify_words(void)
{
    uint16_t w[256];
    uint16_t exp[256];
    memset(exp, 0, sizeof(exp));
    exp[0] = 0x0040;
    exp[1] = T0_SECTORS / 1008;
    exp[3] = 16;
    exp[6] = 63;
    const char *ser = "GIDE-HDD0           ";
    const char *fw = "1.0     ";
    const char *mod = "MZ800EMU GIDE DISK                      ";
    for (int i = 0; i < 10; i++) exp[10 + i] = (uint16_t)((ser[2 * i] << 8) | ser[2 * i + 1]);
    for (int i = 0; i < 4; i++) exp[23 + i] = (uint16_t)((fw[2 * i] << 8) | fw[2 * i + 1]);
    for (int i = 0; i < 20; i++) exp[27 + i] = (uint16_t)((mod[2 * i] << 8) | mod[2 * i + 1]);
    exp[49] = 0x0200;
    exp[53] = 0x0001;
    exp[54] = T0_SECTORS / 1008;
    exp[55] = 16;
    exp[56] = 63;
    exp[57] = (uint16_t)((T0_SECTORS / 1008) * 16 * 63);
    exp[60] = (uint16_t)T0_SECTORS;
    do_identify(w);
    TEST_ASSERT_EQUAL_HEX16_ARRAY(exp, w, 256);
    TEST_ASSERT_EQUAL_HEX16(('M' << 8) | 'Z', w[27]);

    gide_ata_set_reg(&s_ata, 6, GIDE_DH_DEV);
    do_identify(w);
    TEST_ASSERT_EQUAL_HEX16(('1' << 8) | ' ', w[14]);
    TEST_ASSERT_EQUAL_UINT16(1, w[1]);
    TEST_ASSERT_EQUAL_UINT16(T1_SECTORS, w[60]);
}

static void test_tail_only_by_lba(void)
{
    set_lba(0, 2016, 5);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    for (unsigned s = 2016; s < 2021; s++) TEST_ASSERT_EQUAL_HEX16(sec_word(s, 255), read_words(256));
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    /* CHS válec 2 už neexistuje */
    gide_ata_set_reg(&s_ata, 2, 1);
    gide_ata_set_reg(&s_ata, 3, 1);
    gide_ata_set_reg(&s_ata, 4, 2);
    gide_ata_set_reg(&s_ata, 5, 0);
    gide_ata_set_reg(&s_ata, 6, 0xA0);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_IDNF, gide_ata_get_reg(&s_ata, 1));
}

static void test_set_features(void)
{
    gide_ata_set_reg(&s_ata, 1, 0x03);
    gide_ata_set_reg(&s_ata, 2, 0x00);
    gide_ata_set_reg(&s_ata, 7, 0xEF);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 1));
    gide_ata_set_reg(&s_ata, 2, 0x01);
    gide_ata_set_reg(&s_ata, 7, 0xEF);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_ABRT, gide_ata_get_reg(&s_ata, 1));
    gide_ata_set_reg(&s_ata, 1, 0x02);
    gide_ata_set_reg(&s_ata, 2, 0x00);
    gide_ata_set_reg(&s_ata, 7, 0xEF);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_ABRT, gide_ata_get_reg(&s_ata, 1));
}

static void test_flush(void)
{
    gide_ata_set_reg(&s_ata, 7, 0xE7);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
}

static void test_unknown(void)
{
    gide_ata_set_reg(&s_ata, 7, 0xC4);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_ABRT, gide_ata_get_reg(&s_ata, 1));
}

static void test_missing_slave(void)
{
    gide_ata_set_media(&s_ata, 1, 0, false);
    set_lba(0, 0, 7);
    gide_ata_set_reg(&s_ata, 6, GIDE_DH_DEV);
    TEST_ASSERT_EQUAL_HEX8(0x00, gide_ata_get_altstatus(&s_ata));
    TEST_ASSERT_EQUAL_HEX8(0x00, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(7, gide_ata_get_reg(&s_ata, 2));
    gide_ata_set_reg(&s_ata, 7, 0x20);
    TEST_ASSERT_EQUAL_INT(0, s_reads);
    TEST_ASSERT_EQUAL_HEX8(0x00, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, gide_ata_read_data(&s_ata));
}

static void test_no_drives(void)
{
    gide_ata_set_media(&s_ata, 0, 0, false);
    gide_ata_set_media(&s_ata, 1, 0, false);
    for (unsigned r = 1; r <= 7; r++) TEST_ASSERT_EQUAL_HEX8(0xFF, gide_ata_get_reg(&s_ata, r));
    TEST_ASSERT_EQUAL_HEX8(0xFF, gide_ata_get_altstatus(&s_ata));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, gide_ata_read_data(&s_ata));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, gide_ata_peek_data(&s_ata));
}

static void test_data_without_drq(void)
{
    st_GIDE_ATA before = s_ata;
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, gide_ata_read_data(&s_ata));
    gide_ata_write_data(&s_ata, 0x1234);
    TEST_ASSERT_EQUAL_MEMORY(&before, &s_ata, sizeof(before));
    TEST_ASSERT_EQUAL_INT(0, s_writes);
}

static void test_peek_data_no_side_effect(void)
{
    set_lba(0, 3, 1);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    read_words(7);
    uint16_t pos = s_ata.unit[0].word_pos;
    uint16_t p1 = gide_ata_peek_data(&s_ata);
    uint16_t p2 = gide_ata_peek_data(&s_ata);
    TEST_ASSERT_EQUAL_HEX16(p1, p2);
    TEST_ASSERT_EQUAL_UINT16(pos, s_ata.unit[0].word_pos);
    TEST_ASSERT_EQUAL_HEX16(sec_word(3, 7), p1);
    TEST_ASSERT_EQUAL_HEX16(p1, gide_ata_read_data(&s_ata));
    TEST_ASSERT_EQUAL_UINT16(pos + 1, s_ata.unit[0].word_pos);

    /* Kopie pořízená jiným vláknem uprostřed čtení posledního slova: pozice 256
     * s bitem DRQ. Peek nesmí číst za bufferem. */
    st_GIDE_ATA torn = s_ata;
    torn.unit[0].word_pos = GIDE_SECTOR_SIZE / 2;
    TEST_ASSERT_EQUAL_HEX16(sec_word(3, 0), gide_ata_peek_data(&torn));
}

static void test_media_change_resets_unit(void)
{
    set_lba(0, 3, 2);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    read_words(10);
    set_lba(1, 4, 2);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    read_words(10);
    st_GIDE_ATA_UNIT slave = s_ata.unit[1];
    gide_ata_set_media(&s_ata, 0, T1_SECTORS, false);
    TEST_ASSERT_EQUAL_INT(GIDE_XFER_NONE, s_ata.unit[0].xfer);
    TEST_ASSERT_EQUAL_UINT32(T1_SECTORS, s_ata.unit[0].total_sectors);
    TEST_ASSERT_EQUAL_HEX8(0x50, s_ata.unit[0].status);
    TEST_ASSERT_EQUAL_HEX8(0x01, s_ata.unit[0].error);
    TEST_ASSERT_EQUAL_HEX8(0x01, s_ata.unit[0].count);
    TEST_ASSERT_EQUAL_HEX8(0x01, s_ata.unit[0].sector);
    TEST_ASSERT_EQUAL_MEMORY(&slave, &s_ata.unit[1], sizeof(slave));
}

static void test_srst_selects_master(void)
{
    /* slave vybraný, oba přítomné: po SRST 1->0 je vybraný master */
    gide_ata_set_reg(&s_ata, 6, GIDE_DH_DEV);
    gide_ata_set_devctl(&s_ata, GIDE_DEVCTL_SRST);
    gide_ata_set_reg(&s_ata, 6, GIDE_DH_DEV);   /* zápis za držení SRST */
    gide_ata_set_devctl(&s_ata, 0);
    TEST_ASSERT_EQUAL_UINT8(0, s_ata.sel);
    TEST_ASSERT_EQUAL_HEX8(0x00, gide_ata_get_reg(&s_ata, 6));
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
    /* jen master přítomen, vybrán slave (chybí) */
    gide_ata_set_media(&s_ata, 1, 0, false);
    gide_ata_set_reg(&s_ata, 6, GIDE_DH_DEV);
    TEST_ASSERT_EQUAL_HEX8(0x00, gide_ata_get_reg(&s_ata, 7));
    gide_ata_set_devctl(&s_ata, GIDE_DEVCTL_SRST);
    gide_ata_set_devctl(&s_ata, 0);
    TEST_ASSERT_EQUAL_UINT8(0, s_ata.sel);
    TEST_ASSERT_EQUAL_HEX8(0x00, gide_ata_get_reg(&s_ata, 6));
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
}

static void test_geometry_reset_rules(void)
{
    uint16_t w[256];
    gide_ata_set_reg(&s_ata, 2, 40);
    gide_ata_set_reg(&s_ata, 6, 0xA3);
    gide_ata_set_reg(&s_ata, 7, 0x91);
    /* 90h geometrii nemění */
    gide_ata_set_reg(&s_ata, 7, 0x90);
    TEST_ASSERT_EQUAL_UINT8(4, s_ata.unit[0].heads);
    TEST_ASSERT_EQUAL_UINT8(40, s_ata.unit[0].spt);
    /* SRST vrací výchozí geometrii (čl. 7.2) */
    gide_ata_set_devctl(&s_ata, GIDE_DEVCTL_SRST);
    gide_ata_set_devctl(&s_ata, 0);
    TEST_ASSERT_EQUAL_UINT8(16, s_ata.unit[0].heads);
    TEST_ASSERT_EQUAL_UINT8(63, s_ata.unit[0].spt);
    TEST_ASSERT_EQUAL_UINT16(T0_SECTORS / 1008, s_ata.unit[0].cyls);
    do_identify(w);
    TEST_ASSERT_EQUAL_UINT16(16, w[55]);
    TEST_ASSERT_EQUAL_UINT16(63, w[56]);
}

static void test_chs_transfer_stops_at_chs_end(void)
{
    static uint8_t before[T0_SECTORS - 2016][GIDE_SECTOR_SIZE];
    memcpy(before, s_store[0][2016], sizeof(before));
    /* zápis C1 H15 S63 = LBA 2015, count 2: první sektor projde, druhý IDNF */
    gide_ata_set_reg(&s_ata, 2, 2);
    gide_ata_set_reg(&s_ata, 3, 63);
    gide_ata_set_reg(&s_ata, 4, 1);
    gide_ata_set_reg(&s_ata, 5, 0);
    gide_ata_set_reg(&s_ata, 6, 0xAF);
    gide_ata_set_reg(&s_ata, 7, 0x30);
    write_words(256, 0x7000);
    TEST_ASSERT_EQUAL_INT(1, s_writes);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_IDNF, gide_ata_get_reg(&s_ata, 1));
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 2));
    /* adresa za koncem v CHS: válec 2, hlava 0, sektor 1 */
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 3));
    TEST_ASSERT_EQUAL_HEX8(2, gide_ata_get_reg(&s_ata, 4));
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 5));
    TEST_ASSERT_EQUAL_HEX8(0xA0, gide_ata_get_reg(&s_ata, 6));
    write_words(256, 0x7000);
    TEST_ASSERT_EQUAL_INT(1, s_writes);
    TEST_ASSERT_EQUAL_MEMORY(before, s_store[0][2016], sizeof(before));

    /* čtení stejně */
    gide_ata_set_reg(&s_ata, 2, 2);
    gide_ata_set_reg(&s_ata, 3, 63);
    gide_ata_set_reg(&s_ata, 4, 1);
    gide_ata_set_reg(&s_ata, 6, 0xAF);
    s_reads = 0;
    gide_ata_set_reg(&s_ata, 7, 0x20);
    read_words(256);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_IDNF, gide_ata_get_reg(&s_ata, 1));
    TEST_ASSERT_EQUAL_INT(1, s_reads);
}

static void test_chs_registers_advance(void)
{
    /* C0 H15 S62, count 3: sektory 62, 63 a přechod na C1 H0 S1 */
    gide_ata_set_reg(&s_ata, 2, 3);
    gide_ata_set_reg(&s_ata, 3, 62);
    gide_ata_set_reg(&s_ata, 4, 0);
    gide_ata_set_reg(&s_ata, 5, 0);
    gide_ata_set_reg(&s_ata, 6, 0xAF);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    read_words(256);
    TEST_ASSERT_EQUAL_HEX8(2, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_HEX8(63, gide_ata_get_reg(&s_ata, 3));
    TEST_ASSERT_EQUAL_HEX8(0xAF, gide_ata_get_reg(&s_ata, 6));
    read_words(256);
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 3));
    TEST_ASSERT_EQUAL_HEX8(0xA0, gide_ata_get_reg(&s_ata, 6));
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 4));
    read_words(256);
    TEST_ASSERT_EQUAL_HEX8(0, gide_ata_get_reg(&s_ata, 2));
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 3));
    TEST_ASSERT_EQUAL_HEX8(0xA0, gide_ata_get_reg(&s_ata, 6));
    TEST_ASSERT_EQUAL_HEX8(1, gide_ata_get_reg(&s_ata, 4));
}

static void test_word_pos_zero_after_transfer(void)
{
    set_lba(0, 7, 2);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    read_words(512);
    TEST_ASSERT_EQUAL_UINT16(0, s_ata.unit[0].word_pos);
    TEST_ASSERT_EQUAL_INT(GIDE_XFER_NONE, s_ata.unit[0].xfer);
    set_lba(0, 9, 2);
    gide_ata_set_reg(&s_ata, 7, 0x30);
    write_words(512, 0);
    TEST_ASSERT_EQUAL_UINT16(0, s_ata.unit[0].word_pos);
    TEST_ASSERT_EQUAL_INT(GIDE_XFER_NONE, s_ata.unit[0].xfer);
}

static void test_abort_transfer(void)
{
    set_lba(0, 20, 1);
    gide_ata_set_reg(&s_ata, 7, 0x30);
    write_words(100, 0x3333);
    gide_ata_abort_transfer(&s_ata, 0);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_ABRT, gide_ata_get_reg(&s_ata, 1));
    write_words(256, 0x3333);
    TEST_ASSERT_EQUAL_INT(0, s_writes);
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, gide_ata_read_data(&s_ata));
    /* bez přenosu beze změny */
    gide_ata_set_reg(&s_ata, 7, 0xE7);
    st_GIDE_ATA before = s_ata;
    gide_ata_abort_transfer(&s_ata, 0);
    gide_ata_abort_transfer(&s_ata, 1);
    TEST_ASSERT_EQUAL_MEMORY(&before, &s_ata, sizeof(before));
}

/**
 * @brief Nastaví geometrii příkazem 91h na disku 0.
 * @param heads Počet hlav 1 až 16.
 * @param spt   Sektorů na stopu 1 až 255.
 */
static void init_params(unsigned heads, uint8_t spt)
{
    gide_ata_set_reg(&s_ata, 2, spt);
    gide_ata_set_reg(&s_ata, 6, (uint8_t)(0xA0u | (heads - 1)));
    gide_ata_set_reg(&s_ata, 7, 0x91);
    TEST_ASSERT_EQUAL_HEX8(0x50, gide_ata_get_reg(&s_ata, 7));
}

/** @brief Kontrola stavu přijme, co model sám vytvoří (i krajní geometrie), a odmítne porušené invarianty. */
static void test_state_valid(void)
{
    TEST_ASSERT_TRUE(gide_ata_state_valid(&s_ata));
    static const uint32_t sizes[] = { GIDE_MIN_SECTORS, 16384u * 1008u, GIDE_MAX_SECTORS };
    for (int i = 0; i < 3; i++) {
        gide_ata_set_media(&s_ata, 0, sizes[i], false);
        TEST_ASSERT_TRUE_MESSAGE(gide_ata_state_valid(&s_ata), "default geometry");
        init_params(1, 1);
        TEST_ASSERT_TRUE_MESSAGE(gide_ata_state_valid(&s_ata), "smallest track");
        init_params(16, 63);
        TEST_ASSERT_TRUE_MESSAGE(gide_ata_state_valid(&s_ata), "default track set by the program");
        init_params(16, 255);
        TEST_ASSERT_TRUE_MESSAGE(gide_ata_state_valid(&s_ata), "largest track");
    }
    gide_ata_set_media(&s_ata, 0, T0_SECTORS, false);
    set_lba(0, T0_SECTORS - 1, 2);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    read_words(256);
    TEST_ASSERT_EQUAL_HEX8(0x51, gide_ata_get_reg(&s_ata, 7));
    TEST_ASSERT_TRUE_MESSAGE(gide_ata_state_valid(&s_ata), "a transfer that ran past the end");
    set_lba(0, 3, 0);
    gide_ata_set_reg(&s_ata, 7, 0x30);
    write_words(10, 0);
    TEST_ASSERT_TRUE_MESSAGE(gide_ata_state_valid(&s_ata), "a write of 256 sectors");

    /* každé porušení zvlášť, ostatní členy odpovídají */
    const st_GIDE_ATA good = s_ata;
    s_ata.unit[0].xfer = GIDE_XFER_NONE; /* DRQ bez přenosu */
    s_ata.unit[0].remaining = 0;
    s_ata.unit[0].word_pos = 0;
    TEST_ASSERT_FALSE(gide_ata_state_valid(&s_ata));
    s_ata.unit[0].status = 0x50;
    TEST_ASSERT_TRUE(gide_ata_state_valid(&s_ata));
    s_ata.unit[0].heads = 17;
    s_ata.unit[0].cyls = (uint16_t)(T0_SECTORS / (17u * 63u));
    TEST_ASSERT_FALSE(gide_ata_state_valid(&s_ata));
    s_ata.unit[0].heads = 16;
    s_ata.unit[0].total_sectors = GIDE_MIN_SECTORS - 1;
    s_ata.unit[0].lba = 0;
    s_ata.unit[0].cyls = 0;
    TEST_ASSERT_FALSE(gide_ata_state_valid(&s_ata));
    s_ata = good;
    s_ata.unit[0].identify = true; /* IDENTIFY nikdy nezapisuje */
    s_ata.unit[0].remaining = 1;
    TEST_ASSERT_FALSE(gide_ata_state_valid(&s_ata));
}

/** @brief Nově vložený disk žádný příkaz nezná, ani ten, který dostal jeho předchůdce. */
static void test_last_command_none_after_insert(void)
{
    gide_ata_set_reg(&s_ata, 7, 0x10);
    TEST_ASSERT_TRUE(s_ata.unit[0].cmd_seen);
    gide_ata_set_media(&s_ata, 0, T0_SECTORS, false);
    TEST_ASSERT_FALSE(s_ata.unit[0].cmd_seen);
}

/** @brief Příkaz se pamatuje jen u vybraného disku, i odmítnutý a s kódem 00h. */
static void test_last_command_selected_unit(void)
{
    set_lba(1, 3, 1);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    TEST_ASSERT_TRUE(s_ata.unit[1].cmd_seen);
    TEST_ASSERT_EQUAL_HEX8(0x20, s_ata.unit[1].last_cmd);
    TEST_ASSERT_FALSE(s_ata.unit[0].cmd_seen);

    gide_ata_set_reg(&s_ata, 7, 0x00);
    TEST_ASSERT_TRUE(s_ata.unit[1].cmd_seen);
    TEST_ASSERT_EQUAL_HEX8(0x00, s_ata.unit[1].last_cmd);
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_ABRT, s_ata.unit[1].error);
}

/** @brief Diagnostiku 90h dostanou oba disky; SRST paměť nechá a příkaz během něj se nepočítá. */
static void test_last_command_diag_and_srst(void)
{
    gide_ata_set_reg(&s_ata, 7, 0x90);
    for (int u = 0; u < GIDE_UNITS; u++) {
        TEST_ASSERT_TRUE(s_ata.unit[u].cmd_seen);
        TEST_ASSERT_EQUAL_HEX8(0x90, s_ata.unit[u].last_cmd);
    }
    gide_ata_set_devctl(&s_ata, GIDE_DEVCTL_SRST);
    gide_ata_set_reg(&s_ata, 7, 0xEC);
    gide_ata_set_devctl(&s_ata, 0);
    TEST_ASSERT_TRUE(s_ata.unit[0].cmd_seen);
    TEST_ASSERT_EQUAL_HEX8(0x90, s_ata.unit[0].last_cmd);
}

/** @brief Chybějící disk žádný příkaz nedostane a druhému disku se cizí příkaz nepřičte. */
static void test_last_command_missing_unit(void)
{
    gide_ata_set_media(&s_ata, 1, 0, false);
    gide_ata_set_reg(&s_ata, 6, GIDE_DH_DEV);
    gide_ata_set_reg(&s_ata, 7, 0x20);
    TEST_ASSERT_FALSE(s_ata.unit[0].cmd_seen);
    TEST_ASSERT_FALSE(s_ata.unit[1].cmd_seen);
    gide_ata_set_reg(&s_ata, 7, 0x90);
    TEST_ASSERT_TRUE(s_ata.unit[0].cmd_seen);
    TEST_ASSERT_FALSE(s_ata.unit[1].cmd_seen);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_signature_after_reset);
    RUN_TEST(test_srst_held);
    RUN_TEST(test_diag_runs_on_both);
    RUN_TEST(test_read_lba0_first_sector);
    RUN_TEST(test_chs_matches_lba);
    RUN_TEST(test_count_zero_is_256);
    RUN_TEST(test_multi_updates_regs);
    RUN_TEST(test_read_past_end);
    RUN_TEST(test_write_two_sectors);
    RUN_TEST(test_partial_write_discarded);
    RUN_TEST(test_write_readonly);
    RUN_TEST(test_host_error_is_unc);
    RUN_TEST(test_seek_recalibrate);
    RUN_TEST(test_init_params);
    RUN_TEST(test_identify_words);
    RUN_TEST(test_tail_only_by_lba);
    RUN_TEST(test_set_features);
    RUN_TEST(test_flush);
    RUN_TEST(test_unknown);
    RUN_TEST(test_missing_slave);
    RUN_TEST(test_no_drives);
    RUN_TEST(test_data_without_drq);
    RUN_TEST(test_peek_data_no_side_effect);
    RUN_TEST(test_media_change_resets_unit);
    RUN_TEST(test_srst_selects_master);
    RUN_TEST(test_geometry_reset_rules);
    RUN_TEST(test_chs_transfer_stops_at_chs_end);
    RUN_TEST(test_chs_registers_advance);
    RUN_TEST(test_word_pos_zero_after_transfer);
    RUN_TEST(test_abort_transfer);
    RUN_TEST(test_state_valid);
    RUN_TEST(test_last_command_none_after_insert);
    RUN_TEST(test_last_command_selected_unit);
    RUN_TEST(test_last_command_diag_and_srst);
    RUN_TEST(test_last_command_missing_unit);
    return UNITY_END();
}
