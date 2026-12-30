/**
 * @file test_open_files.c
 * @brief Soubory k otevření (app/open_files.h): druh, plán dávky, fronta, zpráva a start se soubory.
 *
 * Předání běžícímu emulátoru pokrývá test app-instance-link.
 */

#include <stdio.h>
#include <string.h>
#include <glib.h>

#include "unity.h"
#include "app/open_files.h"
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_options.h"

/** @brief Aplikace emulátoru; testy ji nevytvářejí. */
SdlApp *g_sdlapp = NULL;

/** @brief Volby testu: `--new-process` a jedna jiná. */
static const st_SDLAPP_OPTION_DEF s_options[] = {
    { "--new-process", SDLAPP_OPTION_FLAG, SDLAPP_OPTVAL_NONE, NULL, NULL, "" },
    { "--other", SDLAPP_OPTION_FLAG, SDLAPP_OPTVAL_NONE, NULL, NULL, "" },
    { NULL, SDLAPP_OPTION_FLAG, SDLAPP_OPTVAL_NONE, NULL, NULL, NULL }
};

void setUp(void) { open_files_set_accept(true); }
void tearDown(void) { open_files_exit(); }

/** @brief Krok plánu. @param steps Plán. @param i Pořadí. @return Krok. */
static const st_OPEN_FILES_STEP *step_at(const GPtrArray *steps, guint i)
{
    TEST_ASSERT_LESS_THAN_UINT(steps->len, i);
    return g_ptr_array_index(steps, i);
}

/** @brief Druh podle přípony, bez ohledu na velikost písmen; tečka v adresáři přípona není. */
static void test_kind(void)
{
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_DSK, open_files_kind("C:/a/Disk.DSK"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_QD, open_files_kind("a.mzq"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_QD, open_files_kind("a.qdf"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_QD, open_files_kind("a.QD"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_TAPE, open_files_kind("a.tmz"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_TAPE, open_files_kind("a.Wav"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_TAPE, open_files_kind("a.LEP"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_TAPE, open_files_kind("a.L16"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_MZF, open_files_kind("a.b.mzf"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_SNAPSHOT, open_files_kind("a.mzs"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_REPLAY, open_files_kind("a.mzr"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_UNKNOWN, open_files_kind("a.txt"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_UNKNOWN, open_files_kind("C:/x.mzf/readme"));
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_UNKNOWN, open_files_kind(NULL));
}

/** @brief Diskety dostanou mechaniky po řadě, pásky i MZF se spojí na konci. */
static void test_plan_mixed(void)
{
    const char *files[] = { "a.dsk", "t1.tmz", "b.dsk", "", "p.mzf", NULL, "q.mzq" };
    GPtrArray *p = open_files_plan(files, 7, true);
    TEST_ASSERT_EQUAL_UINT(4, p->len);
    TEST_ASSERT_EQUAL_INT(0, step_at(p, 0)->drive);
    TEST_ASSERT_EQUAL_STRING("b.dsk", g_ptr_array_index(step_at(p, 1)->paths, 0));
    TEST_ASSERT_EQUAL_INT(1, step_at(p, 1)->drive);
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_QD, step_at(p, 2)->kind);
    TEST_ASSERT_EQUAL_INT_MESSAGE(OPEN_FILE_TAPE, step_at(p, 3)->kind, "an MZF next to a tape is a tape");
    TEST_ASSERT_EQUAL_UINT(2, step_at(p, 3)->paths->len);
    TEST_ASSERT_EQUAL_STRING("p.mzf", g_ptr_array_index(step_at(p, 3)->paths, 1));
    g_ptr_array_unref(p);
}

/** @brief Jediný MZF se z příkazové řádky spustí, puštěný na okno je páska; dva MZF jsou vždy páska. */
static void test_plan_mzf(void)
{
    const char *files[] = { "p.mzf", "r.mzf" };
    GPtrArray *p = open_files_plan(files, 1, true);
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_MZF, step_at(p, 0)->kind);
    g_ptr_array_unref(p);
    p = open_files_plan(files, 1, false);
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_TAPE, step_at(p, 0)->kind);
    g_ptr_array_unref(p);
    p = open_files_plan(files, 2, true);
    TEST_ASSERT_EQUAL_UINT(1, p->len);
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_TAPE, step_at(p, 0)->kind);
    g_ptr_array_unref(p);
    p = open_files_plan(NULL, 0, true);
    TEST_ASSERT_EQUAL_UINT(0, p->len);
    g_ptr_array_unref(p);
}

/** @brief Vrácený krok je znovu první. */
static void test_queue(void)
{
    const char *files[] = { "a.dsk", "q.mzq" };
    open_files_push(files, 2, false);
    st_OPEN_FILES_STEP *s = open_files_take();
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_DSK, s->kind);
    open_files_put_back(s);
    s = open_files_take();
    TEST_ASSERT_EQUAL_INT(OPEN_FILE_DSK, s->kind);
    open_files_step_free(s);
    TEST_ASSERT_TRUE(open_files_pending());
    open_files_step_free(open_files_take());
    TEST_ASSERT_FALSE(open_files_pending());
    TEST_ASSERT_NULL(open_files_take());
}

/** @brief Zpráva se složí a rozebere; relativní cesta, cizí a zkrácená zpráva se odmítne. */
static void test_message(void)
{
    char *a = g_build_filename(g_get_tmp_dir(), "P\xC5\x99\xC3\xADklad 1.dsk", NULL);
    char *b = g_build_filename(g_get_tmp_dir(), "b.mzf", NULL);
    const char *files[] = { a, b };
    size_t size = 0;
    char *msg = open_files_msg_encode(files, 2, &size);
    TEST_ASSERT_NOT_NULL(msg);
    char **out = open_files_msg_decode(msg, size);
    TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_EQUAL_UINT(2, g_strv_length(out));
    TEST_ASSERT_EQUAL_STRING(a, out[0]);
    TEST_ASSERT_EQUAL_STRING(b, out[1]);
    g_strfreev(out);
    TEST_ASSERT_NULL_MESSAGE(open_files_msg_decode(msg, size - 1), "no final zero");
    msg[0] ^= 1;
    TEST_ASSERT_NULL_MESSAGE(open_files_msg_decode(msg, size), "foreign message");
    TEST_ASSERT_NULL(open_files_msg_decode("x", 2));
    g_free(msg);
    const char *rel[] = { "b.mzf" };
    TEST_ASSERT_NULL_MESSAGE(open_files_msg_encode(rel, 1, &size), "relative path");
    TEST_ASSERT_NULL(open_files_msg_encode(files, 0, &size));
    g_free(a);
    g_free(b);
}

/** @brief S jinou volbou se nic nepředává: soubory zůstanou tomuto procesu, relativní cesta je absolutní. */
static void test_startup_with_option_keeps_files(void)
{
    char *argv[] = { (char *)"emu", (char *)"--other", (char *)"disk.dsk" };
    sdlapp_options_init(3, argv);
    TEST_ASSERT_TRUE(sdlapp_options_validate(s_options));
    TEST_ASSERT_FALSE(open_files_startup());
    st_OPEN_FILES_STEP *s = open_files_take();
    TEST_ASSERT_NOT_NULL(s);
    const char *path = g_ptr_array_index(s->paths, 0);
    TEST_ASSERT_TRUE(g_path_is_absolute(path));
    TEST_ASSERT_TRUE(g_str_has_suffix(path, "disk.dsk"));
    open_files_step_free(s);
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_kind);
    RUN_TEST(test_plan_mixed);
    RUN_TEST(test_plan_mzf);
    RUN_TEST(test_queue);
    RUN_TEST(test_message);
    RUN_TEST(test_startup_with_option_keeps_files);
    return UNITY_END();
}
