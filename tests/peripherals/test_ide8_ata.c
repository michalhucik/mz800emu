/**
 * @file test_ide8_ata.c
 * @brief Řadič IDE8 přes jeho porty: adresace, meze, počet sektorů, odpojený disk.
 *
 * Test hraje roli programu: zapisuje registry a příkazy ide8_write_byte()
 * a data čte a píše po bajtu v osmibitovém režimu. Obsah souboru obrazu
 * kontroluje po zavření disku. Každý test má vlastní obraz v dočasném
 * adresáři, sektory se navzájem liší.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "hw-generic/ide8/ide8.h"

/** @brief Počet sektorů výchozího obrazu. */
#define SECTORS 70
/** @brief Výběr disku: master CHS, master LBA, slave LBA. */
enum { CHS0 = 0xA0, LBA0 = 0xE0, LBA1 = 0xF0 };
/** @brief Stav po příkazu s nepovolenou adresou a po skončeném přenosu. */
enum { ST_BAD_ADDR = IDE8_STS_READY | IDE8_STS_ERROR, ST_DONE = IDE8_STS_READY };

/** @brief Dočasný adresář testu. */
static char *s_tmpdir = NULL;
/** @brief Obraz disku master. */
static char *s_img = NULL;
/** @brief Původní obsah obrazu. */
static uint8_t s_orig[SECTORS * IDE8_SECTOR_SIZE];


/** @brief Naplní sektor vzorkem podle čísla (žádné dva sektory obrazu nejsou stejné). */
static void fill(uint8_t *buf, unsigned n)
{
    for (int i = 0; i < IDE8_SECTOR_SIZE; i++) buf[i] = (uint8_t)(0x11 + n * 7 + i * 3 + (i == 2 ? n : 0));
}

/** @brief Zapíše registry adresy a příkaz. */
static void command(uint8_t head, uint32_t addr, uint8_t count, uint8_t cmd)
{
    ide8_write_byte(IDE8_ADDR_HEAD, (uint8_t)(head | ((addr >> 24) & 0x0F)));
    ide8_write_byte(IDE8_ADDR_SCOUNT, count);
    ide8_write_byte(IDE8_ADDR_SECTOR, (uint8_t)addr);
    ide8_write_byte(IDE8_ADDR_LCYL, (uint8_t)(addr >> 8));
    ide8_write_byte(IDE8_ADDR_HCYL, (uint8_t)(addr >> 16));
    ide8_write_byte(IDE8_ADDR_COMMAND, cmd);
}

/** @brief Přečte sektor z datového portu. */
static void data_in(uint8_t *buf)
{
    for (int i = 0; i < IDE8_SECTOR_SIZE; i++) buf[i] = ide8_read_byte(IDE8_ADDR_DATA);
}

/** @brief Zapíše sektor do datového portu. */
static void data_out(const uint8_t *buf)
{
    for (int i = 0; i < IDE8_SECTOR_SIZE; i++) ide8_write_byte(IDE8_ADDR_DATA, buf[i]);
}

static uint8_t status(void)
{
    return ide8_read_byte(IDE8_ADDR_STATUS);
}

/** @brief Zavře disk a ověří, že se obraz nezměnil. */
static void assert_image_untouched(void)
{
    gchar *d = NULL;
    gsize len = 0;
    ide8_drive_close_image(&g_ide8.drive[0]);
    TEST_ASSERT_TRUE(g_file_get_contents(s_img, &d, &len, NULL));
    TEST_ASSERT_EQUAL_size_t(sizeof(s_orig), len);
    TEST_ASSERT_EQUAL_MEMORY(s_orig, d, len);
    g_free(d);
}


void setUp(void)
{
    for (unsigned n = 0; n < SECTORS; n++) fill(s_orig + n * IDE8_SECTOR_SIZE, n);
    TEST_ASSERT_TRUE(g_file_set_contents(s_img, (const char *)s_orig, sizeof(s_orig), NULL));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(&g_ide8.drive[0], s_img));
    ide8_reset();
    for (int d = 0; d < 2; d++)
    {
        ide8_write_byte(IDE8_ADDR_HEAD, d ? LBA1 : LBA0);
        ide8_write_byte(IDE8_ADDR_FEATURES, IDE8_FEATURE_8BITON);
        ide8_write_byte(IDE8_ADDR_COMMAND, IDE8_CMD_SET_FEATURES);
    }
}

void tearDown(void)
{
    ide8_drive_close_image(&g_ide8.drive[0]);
    ide8_drive_close_image(&g_ide8.drive[1]);
}


/** @brief LBA n je sektor n obrazu, CHS čísluje sektory od 1. */
void test_addressing(void)
{
    uint8_t buf[IDE8_SECTOR_SIZE];
    const unsigned lba[] = { 0, 1, 2, SECTORS - 1 };
    for (size_t i = 0; i < G_N_ELEMENTS(lba); i++)
    {
        command(LBA0, lba[i], 1, IDE8_CMD_SECTOR_READ);
        TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY | IDE8_STS_DRQ, status());
        data_in(buf);
        TEST_ASSERT_EQUAL_MEMORY(s_orig + lba[i] * IDE8_SECTOR_SIZE, buf, IDE8_SECTOR_SIZE);
        TEST_ASSERT_EQUAL_HEX8(ST_DONE, status());
    }
    command(CHS0, 1, 1, IDE8_CMD_SECTOR_READ); /* 0/0/1 */
    data_in(buf);
    TEST_ASSERT_EQUAL_MEMORY(s_orig, buf, IDE8_SECTOR_SIZE);
    command(CHS0 | 1, 2, 1, IDE8_CMD_SECTOR_READ); /* 0/1/2: 64 sektorů na stopu, blok 65 */
    data_in(buf);
    TEST_ASSERT_EQUAL_MEMORY(s_orig + 65 * IDE8_SECTOR_SIZE, buf, IDE8_SECTOR_SIZE);
}

/** @brief Zápis v LBA skončí v sektoru, který program zvolil, i v sektoru 0. */
void test_write_lands_on_lba(void)
{
    uint8_t buf[IDE8_SECTOR_SIZE];
    memset(buf, 0xEE, sizeof(buf));
    const unsigned lba[] = { 0, 12 };
    for (size_t i = 0; i < G_N_ELEMENTS(lba); i++)
    {
        command(LBA0, lba[i], 1, IDE8_CMD_SECTOR_WRITE);
        TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY | IDE8_STS_DRQ, status());
        data_out(buf);
        TEST_ASSERT_EQUAL_HEX8(ST_DONE, status());
        memcpy(s_orig + lba[i] * IDE8_SECTOR_SIZE, buf, sizeof(buf));
    }
    assert_image_untouched();
}

/** @brief Nepovolená adresa: chyba hned, data zápisu se nepřijmou a obraz zůstane beze změny. */
void test_bad_address(void)
{
    const struct { uint8_t head; uint32_t addr; } bad[] = {
        { CHS0, 0 },                           /* sektor 0 */
        { CHS0, 65 },                          /* sektor za stopou */
        { CHS0, 1u | (1000u << 8) },           /* válec za geometrií */
        { LBA0, IDE8_MAX_IMG_BLOCKS },         /* první za mezí */
        { LBA0, 0x00800005 },                  /* poloha nad 4 GiB: ve 32 bitech sektor 5 */
        { LBA0, 0x0FFFFFFF },
    };
    uint8_t buf[IDE8_SECTOR_SIZE], in[IDE8_SECTOR_SIZE];
    memset(buf, 0xEE, sizeof(buf));
    for (int primed = 0; primed < 2; primed++)
    {
        for (size_t i = 0; i < G_N_ELEMENTS(bad); i++)
        {
            if (primed) /* předchozí přenos nechá v řadiči blok a data */
            {
                command(LBA0, 5, 1, IDE8_CMD_SECTOR_READ);
                data_in(in);
            }
            command(bad[i].head, bad[i].addr, 1, IDE8_CMD_SECTOR_READ);
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(ST_BAD_ADDR, status(), "read");
            TEST_ASSERT_EQUAL_HEX8(0x00, ide8_read_byte(IDE8_ADDR_DATA));
            command(bad[i].head, bad[i].addr, 1, IDE8_CMD_SECTOR_WRITE);
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(ST_BAD_ADDR, status(), "write");
            data_out(buf);
            TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY, status());
        }
    }
    assert_image_untouched();
}

/** @brief Čtení za koncem obrazu dá nuly a soubor nezvětší; zápis ho zvětší a mezeru vyplní nulami. */
void test_past_end(void)
{
    uint8_t buf[IDE8_SECTOR_SIZE], zero[IDE8_SECTOR_SIZE] = { 0 };
    command(LBA0, SECTORS - 1, 3, IDE8_CMD_SECTOR_READ); /* poslední sektor a dva za koncem */
    data_in(buf);
    TEST_ASSERT_EQUAL_MEMORY(s_orig + (SECTORS - 1) * IDE8_SECTOR_SIZE, buf, sizeof(buf));
    data_in(buf);
    TEST_ASSERT_EQUAL_MEMORY(zero, buf, sizeof(buf));
    data_in(buf);
    TEST_ASSERT_EQUAL_MEMORY(zero, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_HEX8(ST_DONE, status());
    TEST_ASSERT_EQUAL_UINT32(SECTORS, g_ide8.drive[0].total_blocks);
    assert_image_untouched();

    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(&g_ide8.drive[0], s_img));
    memset(buf, 0xEE, sizeof(buf));
    command(LBA0, SECTORS + 2, 1, IDE8_CMD_SECTOR_WRITE);
    data_out(buf);
    TEST_ASSERT_EQUAL_HEX8(ST_DONE, status());
    ide8_drive_close_image(&g_ide8.drive[0]);
    gchar *d = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(s_img, &d, &len, NULL));
    TEST_ASSERT_EQUAL_size_t((SECTORS + 3) * IDE8_SECTOR_SIZE, len);
    TEST_ASSERT_EQUAL_MEMORY(s_orig, d, sizeof(s_orig));
    TEST_ASSERT_EQUAL_MEMORY(zero, d + SECTORS * IDE8_SECTOR_SIZE, sizeof(zero));
    TEST_ASSERT_EQUAL_MEMORY(zero, d + (SECTORS + 1) * IDE8_SECTOR_SIZE, sizeof(zero));
    TEST_ASSERT_EQUAL_MEMORY(buf, d + (SECTORS + 2) * IDE8_SECTOR_SIZE, sizeof(buf));
    g_free(d);
}

/** @brief Přenos, který za běhu dojde na mez, skončí chybou na prvním nepovoleném sektoru. */
void test_transfer_crosses_limit(void)
{
    uint8_t buf[IDE8_SECTOR_SIZE];
    command(LBA0, IDE8_MAX_IMG_BLOCKS - 1, 2, IDE8_CMD_SECTOR_READ);
    TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY | IDE8_STS_DRQ, status());
    data_in(buf);
    TEST_ASSERT_EQUAL_HEX8(ST_BAD_ADDR, status());
    TEST_ASSERT_EQUAL_INT(IDE8_CMD_NONE, g_ide8.drive[0].cmd);
    assert_image_untouched();
}

/** @brief Reset uprostřed zápisu přenos zruší: zbytek dat se do obrazu nedostane. */
void test_reset_aborts_transfer(void)
{
    uint8_t buf[IDE8_SECTOR_SIZE];
    memset(buf, 0xEE, sizeof(buf));
    command(LBA0, 3, 1, IDE8_CMD_SECTOR_WRITE);
    ide8_write_byte(IDE8_ADDR_DATA, 0xEE);
    ide8_reset();
    TEST_ASSERT_EQUAL_INT(IDE8_CMD_NONE, g_ide8.drive[0].cmd);
    data_out(buf);
    assert_image_untouched();
}

/** @brief Počet 0 je 256 sektorů při čtení i zápisu, 1 a 2 jsou 1 a 2. */
void test_sector_count(void)
{
    uint8_t buf[IDE8_SECTOR_SIZE];
    const struct { uint8_t reg; int sectors; } c[] = { { 1, 1 }, { 2, 2 }, { 255, 255 }, { 0, 256 } };
    for (size_t i = 0; i < G_N_ELEMENTS(c); i++)
    {
        command(LBA0, 0, c[i].reg, IDE8_CMD_SECTOR_READ);
        for (int n = 0; n < c[i].sectors; n++)
        {
            TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY | IDE8_STS_DRQ, status());
            data_in(buf);
        }
        TEST_ASSERT_EQUAL_HEX8(ST_DONE, status());
    }
    command(LBA0, 0, 0, IDE8_CMD_SECTOR_WRITE);
    for (int n = 0; n < 256; n++)
    {
        TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY | IDE8_STS_DRQ, status());
        fill(buf, (unsigned)n);
        data_out(buf);
    }
    TEST_ASSERT_EQUAL_HEX8(ST_DONE, status());
    TEST_ASSERT_EQUAL_UINT32(256, g_ide8.drive[0].total_blocks);
}

/** @brief Odpojený disk odmítne čtení i zápis chybou a druhého disku se to nedotkne. */
void test_disconnected_drive(void)
{
    uint8_t buf[IDE8_SECTOR_SIZE];
    memset(buf, 0xEE, sizeof(buf));
    const uint8_t cmd[] = { IDE8_CMD_SECTOR_READ, IDE8_CMD_SECTOR_WRITE };
    for (size_t i = 0; i < G_N_ELEMENTS(cmd); i++)
    {
        command(LBA1, 3, 1, cmd[i]);
        TEST_ASSERT_EQUAL_HEX8(IDE8_STS_ERROR, status());
        TEST_ASSERT_EQUAL_INT(IDE8_CMD_NONE, g_ide8.drive[1].cmd);
        data_out(buf);
    }
    assert_image_untouched();
}

/** @brief Vysunutí uprostřed přenosu ho zruší; do obrazu vloženého potom se zbytek nezapíše. */
void test_close_aborts_transfer(void)
{
    uint8_t buf[IDE8_SECTOR_SIZE];
    memset(buf, 0xEE, sizeof(buf));
    command(LBA0, 4, 2, IDE8_CMD_SECTOR_WRITE);
    for (int i = 0; i < 100; i++) ide8_write_byte(IDE8_ADDR_DATA, 0xEE);
    ide8_drive_close_image(&g_ide8.drive[0]);
    TEST_ASSERT_NULL(g_ide8.drive[0].fp);
    TEST_ASSERT_EQUAL_INT(IDE8_CMD_NONE, g_ide8.drive[0].cmd);
    TEST_ASSERT_EQUAL_HEX8(0, g_ide8.drive[0].status & IDE8_STS_DRQ);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(&g_ide8.drive[0], s_img));
    data_out(buf);
    data_out(buf);
    assert_image_untouched();
}

/** @brief Šestnáctibitový režim předá sudé bajty sektoru (NIPOS). */
void test_bus16(void)
{
    ide8_write_byte(IDE8_ADDR_HEAD, LBA0);
    ide8_write_byte(IDE8_ADDR_FEATURES, IDE8_FEATURE_8BITOFF);
    ide8_write_byte(IDE8_ADDR_COMMAND, IDE8_CMD_SET_FEATURES);
    command(LBA0, 7, 1, IDE8_CMD_SECTOR_READ);
    for (int i = 0; i < IDE8_SECTOR_SIZE; i += 2)
        TEST_ASSERT_EQUAL_HEX8(s_orig[7 * IDE8_SECTOR_SIZE + i], ide8_read_byte(IDE8_ADDR_DATA));
    TEST_ASSERT_EQUAL_HEX8(ST_DONE, status());
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_tmpdir = g_dir_make_tmp("ide8_ata_XXXXXX", NULL);
    s_img = g_build_filename(s_tmpdir, "master.img", NULL);

    UNITY_BEGIN();
    RUN_TEST(test_addressing);
    RUN_TEST(test_write_lands_on_lba);
    RUN_TEST(test_bad_address);
    RUN_TEST(test_past_end);
    RUN_TEST(test_transfer_crosses_limit);
    RUN_TEST(test_reset_aborts_transfer);
    RUN_TEST(test_sector_count);
    RUN_TEST(test_disconnected_drive);
    RUN_TEST(test_close_aborts_transfer);
    RUN_TEST(test_bus16);
    int result = UNITY_END();

    g_remove(s_img);
    g_rmdir(s_tmpdir);
    g_free(s_img);
    g_free(s_tmpdir);
    mztest_teardown();
    return result;
}
