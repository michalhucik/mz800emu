/**
 * @file test_snapshot_quicksave_dir.c
 * @brief Adresář Quick Save a Quick Load vůči pracovnímu adresáři (N96).
 *
 * `[SNAPSHOT] default_directory` prázdný = pracovní adresář (--work-dir,
 * g_sdlapp->paths->work_dir), relativní = vůči němu, absolutní beze změny.
 * Test podstrčí pracovní adresář do dočasného adresáře, uloží Quick Save
 * (mód Basic), ověří umístění souboru a že ho Quick Load najde.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <glib/gstdio.h>

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "emulator/snapshot/snapshot.h"
#include "emulator/snapshot/snapshot_quicksave.h"
#include "emulator/emulator.h"


/** @brief Dočasný pracovní adresář testu (vytvoří setUp). */
static char *s_work = NULL;
/** @brief Původní pracovní adresář aplikace (vrátí tearDown). */
static char *s_saved_work = NULL;
/** @brief Původní nastavení snapshotů (vrátí tearDown). */
static st_SNAPSHOT_SETTINGS s_saved_settings;


void setUp(void)
{
    s_work = g_dir_make_tmp("mz_qs_dir_XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(s_work);
    s_saved_work = g_sdlapp->paths->work_dir;
    g_sdlapp->paths->work_dir = g_strdup(s_work);
    s_saved_settings = g_snapshot_settings;
    g_emulator.paused = true; /* snapshot_save() vyžaduje pauzu */
    g_snapshot_settings.quicksave_mode = 0; /* Basic */
    g_strlcpy(g_snapshot_settings.quicksave_filename, "qs_n96",
              sizeof(g_snapshot_settings.quicksave_filename));
}


/**
 * @brief Smaže soubor Quick Save (Basic) v adresáři a adresář, pokud je prázdný.
 * @param dir Adresář.
 */
static void remove_qs(const char *dir)
{
    char *name = g_strdup_printf("qs_n96_mz%d.mzs", MZARCH);
    char *path = g_build_filename(dir, name, NULL);
    g_remove(path);
    g_rmdir(dir);
    g_free(path);
    g_free(name);
}


void tearDown(void)
{
    char *sub = g_build_filename(s_work, "sub", NULL);
    remove_qs(sub);
    remove_qs(s_work);
    g_free(sub);
    g_free(g_sdlapp->paths->work_dir);
    g_sdlapp->paths->work_dir = s_saved_work;
    g_snapshot_settings = s_saved_settings;
    g_emulator.paused = false;
    g_free(s_work);
    s_work = NULL;
}


/**
 * @brief Existuje soubor Quick Save (Basic) v adresáři?
 * @param dir Adresář.
 * @return true, pokud soubor existuje.
 */
static bool qs_exists(const char *dir)
{
    char *name = g_strdup_printf("qs_n96_mz%d.mzs", MZARCH);
    char *path = g_build_filename(dir, name, NULL);
    bool ok = g_file_test(path, G_FILE_TEST_IS_REGULAR);
    g_free(path);
    g_free(name);
    return ok;
}


void test_empty_directory_uses_work_dir(void)
{
    g_snapshot_settings.default_directory[0] = '\0';
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_quicksave());
    TEST_ASSERT_TRUE(qs_exists(s_work));
    TEST_ASSERT_FALSE(qs_exists("."));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_quickload());
}


void test_relative_directory_is_under_work_dir(void)
{
    g_strlcpy(g_snapshot_settings.default_directory, "sub",
              sizeof(g_snapshot_settings.default_directory));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_quicksave());
    char *sub = g_build_filename(s_work, "sub", NULL);
    TEST_ASSERT_TRUE(qs_exists(sub));
    g_free(sub);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_quickload());
}


void test_absolute_directory_is_kept(void)
{
    char *abs = g_build_filename(s_work, "sub", NULL);
    g_strlcpy(g_snapshot_settings.default_directory, abs,
              sizeof(g_snapshot_settings.default_directory));
    /* Pracovní adresář jinam: absolutní cesta na něm nesmí záviset. */
    g_free(g_sdlapp->paths->work_dir);
    g_sdlapp->paths->work_dir = g_strdup("does-not-matter");
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_quicksave());
    TEST_ASSERT_TRUE(qs_exists(abs));
    g_free(abs);
}


/** @brief Kolikrát ještě háček obsadí zvolené číslo. */
static int s_steal = 0;

/** @brief Háček: jiná instance obsadí zvolené číslo těsně před uložením. */
static void steal_number(const char *path)
{
    if (s_steal-- > 0) TEST_ASSERT_TRUE(g_file_set_contents(path, "cizi", -1, NULL));
}

/**
 * @brief Ověří soubor Quick Save s číslem @p num a smaže ho.
 * @param num Číslo. @param foreign true = obsah jiné instance, false = snapshot.
 */
static void check_and_remove(int num, bool foreign)
{
    char *name = g_strdup_printf("qs_n96_mz%d-%04d.mzs", MZARCH, num);
    char *path = g_build_filename(s_work, name, NULL);
    char *text = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &text, &len, NULL), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(foreign, len == 4 && memcmp(text, "cizi", 4) == 0, name);
    g_remove(path);
    g_free(text);
    g_free(path);
    g_free(name);
}


/* Číslo obsazené jinou instancí se přeskočí a její soubor zůstane (oba číslované módy). */
void test_taken_number_is_skipped(void)
{
    g_snapshot_settings.default_directory[0] = '\0';
    g_snapshot_settings.quicksave_max_slots = 5;
    for (int mode = 1; mode <= 2; mode++) {
        g_snapshot_settings.quicksave_mode = mode;
        s_steal = 2;
        snapshot_quicksave_test_before_save(steal_number);
        const en_SNAPSHOT_RESULT r = snapshot_quicksave();
        snapshot_quicksave_test_before_save(NULL);
        TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, r);
        TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_quickload());
        check_and_remove(1, true);
        check_and_remove(2, true);
        check_and_remove(3, false);
    }
}


int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_empty_directory_uses_work_dir);
    RUN_TEST(test_relative_directory_is_under_work_dir);
    RUN_TEST(test_absolute_directory_is_kept);
    RUN_TEST(test_taken_number_is_skipped);
    int result = UNITY_END();

    mztest_teardown();
    return result;
}
