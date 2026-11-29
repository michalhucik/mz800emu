/**
 * @file test_ide8_temp_image.c
 * @brief Dočasný obraz disku IDE8 se smaže při zavření, jiný obraz nikdy (S36).
 *
 * ide8_drive_open_temp_image() otevře soubor, který vytvořil emulátor sám
 * (určeno pro MCP `media_insert` s `bytes_b64`), a ide8_drive_close_image()
 * ho po zavření smaže: při vysunutí, při vložení jiného obrazu a při
 * odpojení disku. Obraz otevřený přes ide8_drive_open_image() nebo
 * ide8_drive_insert_image() (cesta od uživatele nebo z INI) zůstane vždy.
 * Na Windows otevřený soubor smazat nejde, proto se maže až po zavření.
 *
 * Testy pracují jen v dočasném adresáři testu a jen s diskem slave.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "hw-generic/ide8/ide8.h"

/** @brief Dočasný adresář testu. */
static char *s_tmpdir = NULL;
/** @brief Disk testu (slave, ať se nemíchá s obrazem master z INI). */
#define DRIVE (&g_ide8.drive[IDE8_DRIVE_SLAVE])


/**
 * @brief Vytvoří v adresáři testu soubor @p name (4 KB nul) a vrátí jeho cestu.
 *
 * @param name Jméno souboru.
 * @return Cesta (g_free()).
 */
static char *make_file(const char *name)
{
    char *p = g_build_filename(s_tmpdir, name, NULL);
    char zeros[4096];
    memset(zeros, 0, sizeof(zeros));
    TEST_ASSERT_TRUE(g_file_set_contents(p, zeros, sizeof(zeros), NULL));
    return p;
}


void setUp(void)
{
}

void tearDown(void)
{
    ide8_drive_close_image(DRIVE);
}


/**
 * @brief Dočasný obraz se po vysunutí smaže.
 */
void test_temp_image_deleted_on_close(void)
{
    char *tmp = make_file("mcp-media-AAAAAA");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_temp_image(DRIVE, tmp));
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_CONNECTED, DRIVE->connected);
    TEST_ASSERT_EQUAL_UINT8(1, DRIVE->image_is_temp);
    TEST_ASSERT_TRUE(g_file_test(tmp, G_FILE_TEST_EXISTS));

    ide8_drive_close_image(DRIVE);
    TEST_ASSERT_FALSE(g_file_test(tmp, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_UINT8(0, DRIVE->image_is_temp);
    TEST_ASSERT_NULL(DRIVE->image_path);
    g_free(tmp);
}


/**
 * @brief Vložení jiného obrazu dočasný obraz smaže, obraz uživatele zůstane.
 */
void test_temp_image_deleted_on_other_insert(void)
{
    char *tmp = make_file("mcp-media-BBBBBB");
    char *user = make_file("user.img");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_temp_image(DRIVE, tmp));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(DRIVE, user));
    TEST_ASSERT_FALSE(g_file_test(tmp, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_UINT8(0, DRIVE->image_is_temp);

    ide8_drive_close_image(DRIVE);
    TEST_ASSERT_TRUE(g_file_test(user, G_FILE_TEST_EXISTS));
    g_remove(user);
    g_free(user);
    g_free(tmp);
}


/**
 * @brief Odpojení disku dočasný obraz smaže.
 */
void test_temp_image_deleted_on_disconnect(void)
{
    char *tmp = make_file("mcp-media-CCCCCC");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_temp_image(DRIVE, tmp));
    ide8_drive_set_connected(IDE8_DRIVE_SLAVE, IDE8_STATE_DISCONNECTED);
    TEST_ASSERT_FALSE(g_file_test(tmp, G_FILE_TEST_EXISTS));
    g_free(tmp);
}


/**
 * @brief Obraz uživatele (open_image, insert_image) se po zavření nikdy nesmaže,
 *        ani se jménem jako dočasný soubor.
 */
void test_user_image_never_deleted(void)
{
    char *user = make_file("mcp-media-USERXX");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(DRIVE, user));
    TEST_ASSERT_EQUAL_UINT8(0, DRIVE->image_is_temp);
    ide8_drive_close_image(DRIVE);
    TEST_ASSERT_TRUE(g_file_test(user, G_FILE_TEST_EXISTS));

    char *saved = g_strdup(DRIVE->filepath);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_insert_image(DRIVE, user));
    ide8_drive_close_image(DRIVE);
    TEST_ASSERT_TRUE(g_file_test(user, G_FILE_TEST_EXISTS));

    /* INI cesta disku slave zpět */
    g_free(DRIVE->filepath);
    DRIVE->filepath = saved;
    g_remove(user);
    g_free(user);
}


/**
 * @brief Neúspěšné otevření dočasného obrazu nic neoznačí a nic nesmaže.
 */
void test_temp_image_open_failure(void)
{
    char *bad = g_build_filename(s_tmpdir, "no-such-dir", "mcp-media-DDDDDD", NULL);
    TEST_ASSERT_EQUAL_INT(EXIT_FAILURE, ide8_drive_open_temp_image(DRIVE, bad));
    TEST_ASSERT_EQUAL_UINT8(0, DRIVE->image_is_temp);
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_DISCONNECTED, DRIVE->connected);
    g_free(bad);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_tmpdir = g_dir_make_tmp("ide8_temp_image_XXXXXX", NULL);

    UNITY_BEGIN();
    RUN_TEST(test_temp_image_deleted_on_close);
    RUN_TEST(test_temp_image_deleted_on_other_insert);
    RUN_TEST(test_temp_image_deleted_on_disconnect);
    RUN_TEST(test_user_image_never_deleted);
    RUN_TEST(test_temp_image_open_failure);
    int result = UNITY_END();

    g_rmdir(s_tmpdir);
    g_free(s_tmpdir);
    mztest_teardown();
    return result;
}
