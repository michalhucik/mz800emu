/**
 * @file test_ide8_image.c
 * @brief Soubor obrazu IDE8: kdy vznikne, kdo do něj zapisuje a co zůstane v INI.
 *
 *  - chybějící obraz založí jen pokyn uživatele, start a návrat po
 *    přehrávání ne; disk pak zůstane odpojený a v INI připojený,
 *  - jeden soubor má jednoho zapisovatele: druhý disk IDE8 a disk GIDE
 *    v obou pořadích,
 *  - zápis na chráněný disk skončí chybou a soubor se nezmění.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "hw-generic/ide8/ide8.h"
#include "hw-generic/gide/gide.h"
#include "hw-generic/mediafile/mediafile_writer.h"
#include "snapshot/snapshot_config.h"

/** @brief Velikost obrazu: nejmenší, který přijme i karta GIDE. */
#define IMG_SIZE (1008 * 512)

#define MASTER (&g_ide8.drive[IDE8_DRIVE_MASTER])
#define SLAVE (&g_ide8.drive[IDE8_DRIVE_SLAVE])

/** @brief Dočasný adresář testu, existující obraz a cesta, kde nic není. */
static char *s_tmpdir, *s_img, *s_missing;


/** @brief Zapíše sektor 0 v LBA; vrátí stav hned po příkazu. */
static uint8_t write_sector0(en_IDE8_DRIVE d, uint8_t value)
{
    ide8_write_byte(IDE8_ADDR_HEAD, d == IDE8_DRIVE_SLAVE ? 0xF0 : 0xE0);
    ide8_write_byte(IDE8_ADDR_SCOUNT, 1);
    ide8_write_byte(IDE8_ADDR_SECTOR, 0);
    ide8_write_byte(IDE8_ADDR_LCYL, 0);
    ide8_write_byte(IDE8_ADDR_HCYL, 0);
    ide8_write_byte(IDE8_ADDR_COMMAND, IDE8_CMD_SECTOR_WRITE);
    const uint8_t status = ide8_read_byte(IDE8_ADDR_STATUS);
    for (int i = 0; i < IDE8_SECTOR_SIZE; i++) ide8_write_byte(IDE8_ADDR_DATA, value);
    return status;
}

/** @brief První bajt souboru obrazu. */
static uint8_t first_byte(const char *path)
{
    gchar *d = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(path, &d, &len, NULL));
    TEST_ASSERT_EQUAL_size_t(IMG_SIZE, len);
    const uint8_t v = (uint8_t)d[0];
    g_free(d);
    return v;
}

/** @brief Nastaví cestu disku z INI. */
static void set_ini_path(st_IDE8_DRIVE *drive, const char *path)
{
    g_free(drive->filepath);
    drive->filepath = g_strdup(path);
}


void setUp(void)
{
    char *zeros = g_malloc0(IMG_SIZE);
    TEST_ASSERT_TRUE(g_file_set_contents(s_img, zeros, IMG_SIZE, NULL));
    g_free(zeros);
    g_remove(s_missing);
    ide8_reset();
}

void tearDown(void)
{
    ide8_drive_eject_image(MASTER);
    ide8_drive_eject_image(SLAVE);
    gide_drive_eject(0);
    gide_set_connected(false);
}


/** @brief Bez pokynu uživatele se chybějící obraz nezaloží a v INI zůstane disk připojený. */
void test_missing_image_is_not_created(void)
{
    set_ini_path(MASTER, s_missing);
    TEST_ASSERT_EQUAL_INT(EXIT_FAILURE, ide8_drive_reopen_image(MASTER, 0));
    TEST_ASSERT_FALSE(g_file_test(s_missing, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_DISCONNECTED, MASTER->connected);
    TEST_ASSERT_NULL(MASTER->fp);
    TEST_ASSERT_EQUAL_UINT(1, snapshot_config_user_value("IDE8", "hdd0_connected", MASTER->connected));
    TEST_ASSERT_EQUAL_UINT(0, snapshot_config_user_value("IDE8", "hdd1_connected", SLAVE->connected));

    /* neúspěšné připojení volbu v INI nezruší (obraz na odpojené jednotce) */
    set_ini_path(MASTER, s_tmpdir);
    ide8_drive_set_connected(IDE8_DRIVE_MASTER, IDE8_STATE_CONNECTED);
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_DISCONNECTED, MASTER->connected);
    TEST_ASSERT_EQUAL_UINT(1, snapshot_config_user_value("IDE8", "hdd0_connected", MASTER->connected));

    /* uživatel disk výslovně odpojí: v INI už připojený nebude */
    ide8_drive_set_connected(IDE8_DRIVE_MASTER, IDE8_STATE_DISCONNECTED);
    TEST_ASSERT_EQUAL_UINT(0, snapshot_config_user_value("IDE8", "hdd0_connected", MASTER->connected));
}

/** @brief Připojení na pokyn uživatele chybějící obraz založí. */
void test_user_connect_creates(void)
{
    set_ini_path(MASTER, s_missing);
    TEST_ASSERT_EQUAL_INT(EXIT_FAILURE, ide8_drive_reopen_image(MASTER, 0));
    ide8_drive_set_connected(IDE8_DRIVE_MASTER, IDE8_STATE_CONNECTED);
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_CONNECTED, MASTER->connected);
    TEST_ASSERT_TRUE(g_file_test(s_missing, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_UINT8(0, MASTER->readonly);
    ide8_drive_set_connected(IDE8_DRIVE_MASTER, IDE8_STATE_DISCONNECTED);
    TEST_ASSERT_EQUAL_UINT(0, snapshot_config_user_value("IDE8", "hdd0_connected", MASTER->connected));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_reopen_image(MASTER, 0)); /* soubor už existuje */
}

/** @brief Tentýž obraz v obou discích: druhý je jen pro čtení a vidí zápisy prvního. */
void test_both_drives_one_file(void)
{
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(MASTER, s_img));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(SLAVE, s_img));
    TEST_ASSERT_EQUAL_UINT8(0, MASTER->readonly);
    TEST_ASSERT_EQUAL_UINT8(1, SLAVE->readonly);
    TEST_ASSERT_EQUAL_UINT8(1, SLAVE->in_use);

    TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY | IDE8_STS_WRERROR | IDE8_STS_ERROR, write_sector0(IDE8_DRIVE_SLAVE, 0x77));
    TEST_ASSERT_EQUAL_HEX8(0x00, first_byte(s_img));
    TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY | IDE8_STS_DRQ, write_sector0(IDE8_DRIVE_MASTER, 0x55));
    TEST_ASSERT_EQUAL_HEX8(0x55, first_byte(s_img));

    ide8_write_byte(IDE8_ADDR_HEAD, 0xF0);
    ide8_write_byte(IDE8_ADDR_COMMAND, IDE8_CMD_SECTOR_READ);
    TEST_ASSERT_EQUAL_HEX8(0x55, ide8_read_byte(IDE8_ADDR_DATA));

    /* nové vložení téhož obrazu do téhož disku samo sobě nepřekáží */
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(MASTER, s_img));
    TEST_ASSERT_EQUAL_UINT8(0, MASTER->readonly);
}

/** @brief IDE8 a GIDE nad jedním souborem: zapisuje ten, kdo ho měl první. */
void test_gide_and_ide8(void)
{
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_img));
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(MASTER, s_img));
    TEST_ASSERT_EQUAL_UINT8(1, MASTER->in_use);
    TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY | IDE8_STS_WRERROR | IDE8_STS_ERROR, write_sector0(IDE8_DRIVE_MASTER, 0x77));
    /* chráněný disk IDE8 sám zapisovatel není */
    TEST_ASSERT_NULL(mediafile_writer_find(&MASTER->id, MEDIAFILE_SUBSYS_GIDE));
    ide8_drive_close_image(MASTER);
    gide_drive_eject(0);

    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(MASTER, s_img));
    TEST_ASSERT_EQUAL_UINT8(0, MASTER->readonly);
    TEST_ASSERT_EQUAL_STRING("IDE8 hard disk", mediafile_writer_find(&MASTER->id, MEDIAFILE_SUBSYS_FDC));
    TEST_ASSERT_NULL(mediafile_writer_find(&MASTER->id, MEDIAFILE_SUBSYS_IDE8));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_img));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(0));
}

/** @brief Soubor, který nejde otevřít k zápisu, se vloží jen pro čtení; adresář se odmítne. */
void test_unwritable_file(void)
{
    g_chmod(s_img, 0444);
    const int rc = ide8_drive_open_image(MASTER, s_img);
    const uint8_t readonly = MASTER->readonly, in_use = MASTER->in_use;
    ide8_drive_close_image(MASTER);
    g_chmod(s_img, 0644);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, rc);
#ifdef _WIN32 /* na Linuxu ochrana neplatí pro roota */
    TEST_ASSERT_EQUAL_UINT8(1, readonly);
#endif
    (void)readonly;
    TEST_ASSERT_EQUAL_UINT8(0, in_use);
    TEST_ASSERT_EQUAL_UINT8(0, MASTER->readonly);

    TEST_ASSERT_EQUAL_INT(EXIT_FAILURE, ide8_drive_open_image(MASTER, s_tmpdir));
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_DISCONNECTED, MASTER->connected);
    TEST_ASSERT_NULL(MASTER->fp);
}

/** @brief Vyžádaná ochrana platí jen pro toto otevření a není "file in use". */
void test_requested_readonly(void)
{
    set_ini_path(MASTER, s_img);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_reopen_image(MASTER, IDE8_OPEN_READONLY));
    TEST_ASSERT_EQUAL_UINT8(1, MASTER->readonly);
    TEST_ASSERT_EQUAL_UINT8(0, MASTER->in_use);
    write_sector0(IDE8_DRIVE_MASTER, 0x77);
    TEST_ASSERT_EQUAL_HEX8(0x00, first_byte(s_img));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_reopen_image(MASTER, 0));
    TEST_ASSERT_EQUAL_UINT8(0, MASTER->readonly);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_tmpdir = g_dir_make_tmp("ide8_image_XXXXXX", NULL);
    s_img = g_build_filename(s_tmpdir, "a.img", NULL);
    s_missing = g_build_filename(s_tmpdir, "missing.img", NULL);
    char *saved = g_strdup(MASTER->filepath);

    UNITY_BEGIN();
    RUN_TEST(test_missing_image_is_not_created);
    RUN_TEST(test_user_connect_creates);
    RUN_TEST(test_both_drives_one_file);
    RUN_TEST(test_gide_and_ide8);
    RUN_TEST(test_unwritable_file);
    RUN_TEST(test_requested_readonly);
    int result = UNITY_END();

    set_ini_path(MASTER, saved);
    g_free(saved);
    g_remove(s_img);
    g_remove(s_missing);
    g_rmdir(s_tmpdir);
    g_free(s_img);
    g_free(s_missing);
    g_free(s_tmpdir);
    mztest_teardown();
    return result;
}
