/**
 * @file test_cmt_cli_dir.c
 * @brief Testy výpisu adresáře pro --cmt <adresář> (cmt_cli_dir_files(), krok S28).
 *
 * Nad skutečnými dočasnými adresáři (mztest_tmpdir_make()):
 *   - jen přípony .mzf, .m12, .mzt bez ohledu na velikost písmen, podle
 *     jména s čísly jako čísly (hra2 před hra10);
 *   - s podadresáři podle jména do hloubky: soubory adresáře, pak
 *     podadresáře podle jména; bez přepínače podadresáře nic nepřidají;
 *   - podle času změny vzestupně, všechny soubory dohromady (i z
 *     podadresářů), shoda času podle jména (relativní cesty);
 *   - diakritika ve jménu souboru i adresáře;
 *   - pořadí jmen s písmeny mimo ASCII nezávislé na nastavení systému;
 *   - adresář bez vhodného souboru = prázdné pole, nečitelný adresář = NULL;
 *   - podadresář, který je odkazem (symlink, na Windows junction), se
 *     neprochází (na Windows se junction zakládá příkazem mklink /J; když
 *     nejde založit, test se přeskočí).
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include "mztest_tmpdir.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <utime.h>
#ifndef G_OS_WIN32
#include <unistd.h>
#endif

#include "hw-generic/cmt/cmt.h"
#include "hw-generic/cmt/cmt_cli.h"

/** @brief Založí soubor @p rel (relativní cesta s '/') v adresáři @p dir, případně s časem změny @p mtime (0 = beze změny). */
static void mk_file(const char *dir, const char *rel, time_t mtime)
{
    char *p = g_build_filename(dir, rel, NULL);
    char *parent = g_path_get_dirname(p);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(parent, 0755));
    TEST_ASSERT_TRUE_MESSAGE(g_file_set_contents(p, "x", 1, NULL), p);
    if (mtime)
    {
        struct utimbuf ut;
        ut.actime = mtime;
        ut.modtime = mtime;
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_utime(p, &ut), p);
    };
    g_free(parent);
    g_free(p);
}

/**
 * @brief Výsledek výpisu jako relativní cesty oddělené čárkou ('/' jako oddělovač).
 * @param dir Kořen výpisu. @param files Výsledek cmt_cli_dir_files() (uvolní ho).
 * @return Text (g_free); "(null)" pro NULL.
 */
static char *rel_list(const char *dir, GPtrArray *files)
{
    if (!files) return g_strdup("(null)");
    GString *s = g_string_new("");
    size_t dl = strlen(dir);
    for (guint i = 0; i < files->len; i++)
    {
        const char *p = (const char *)g_ptr_array_index(files, i);
        const char *r = (strncmp(p, dir, dl) == 0) ? p + dl : p;
        while (*r == '/' || *r == '\\') r++;
        if (i) g_string_append_c(s, ',');
        for (; *r; r++) g_string_append_c(s, (*r == '\\') ? '/' : *r);
    };
    g_ptr_array_unref(files);
    return g_string_free(s, FALSE);
}

/** @brief Ověří výpis @p dir proti očekávanému seznamu @p exp (relativní cesty, čárky). */
static void expect_list(const char *exp, const char *dir, gboolean recursive, en_CMT_DIR_ORDER order)
{
    char *got = rel_list(dir, cmt_cli_dir_files(dir, recursive, order));
    printf("dir_files(%s, %s): %s\n", recursive ? "recursive" : "flat", order == CMT_DIR_ORDER_TIME ? "time" : "name", got);
    TEST_ASSERT_EQUAL_STRING(exp, got);
    g_free(got);
}

/** @brief Odkaz na adresář založený testem (g_free); tearDown() ho smaže i po selhání (úklid adresáře by ho jinak procházel). */
static char *s_link = NULL;

/** @brief Smaže odkaz s_link (junction jako adresář, symlink jako soubor; cíl zůstane). */
static void remove_link(void)
{
    if (!s_link) return;
#ifdef G_OS_WIN32
    g_rmdir(s_link);
#else
    g_unlink(s_link);
#endif
    g_free(s_link);
    s_link = NULL;
}

void setUp(void)
{
}

void tearDown(void)
{
    remove_link();
}

/* Jen vhodné přípony (i velkými písmeny), čísla jako čísla. */
void test_s28_dir_files_name_order(void)
{
    const char *d = mztest_tmpdir_make("cmt_cli_dir_name_XXXXXX");
    TEST_ASSERT_NOT_NULL(d);
    mk_file(d, "hra10.mzf", 0);
    mk_file(d, "hra2.MZF", 0);
    mk_file(d, "a.txt", 0);
    mk_file(d, "b.tmz", 0);
    mk_file(d, "c.M12", 0);
    mk_file(d, "d.mzt", 0);
    mk_file(d, "e.wav", 0);
    expect_list("c.M12,d.mzt,hra2.MZF,hra10.mzf", d, FALSE, CMT_DIR_ORDER_NAME);
}

/* S podadresáři podle jména: soubory adresáře, pak podadresáře podle jména, do hloubky. */
void test_s28_dir_files_recursive_name(void)
{
    const char *d = mztest_tmpdir_make("cmt_cli_dir_rec_XXXXXX");
    TEST_ASSERT_NOT_NULL(d);
    mk_file(d, "a.mzf", 0);
    mk_file(d, "c.mzf", 0);
    mk_file(d, "b/x.mzf", 0);
    mk_file(d, "b/y/z.mzf", 0);
    mk_file(d, "b/w.mzf", 0);
    mk_file(d, "a2/k.mzf", 0);
    mk_file(d, "empty/readme.txt", 0);
    expect_list("a.mzf,c.mzf,a2/k.mzf,b/w.mzf,b/x.mzf,b/y/z.mzf", d, TRUE, CMT_DIR_ORDER_NAME);
    expect_list("a.mzf,c.mzf", d, FALSE, CMT_DIR_ORDER_NAME);
}

/* Podle času změny vzestupně, všechny soubory dohromady; shoda času podle jména. */
void test_s28_dir_files_time(void)
{
    const char *d = mztest_tmpdir_make("cmt_cli_dir_time_XXXXXX");
    TEST_ASSERT_NOT_NULL(d);
    const time_t t0 = 1700000000;
    mk_file(d, "z.mzf", t0 + 10);
    mk_file(d, "a.mzf", t0 + 300);
    mk_file(d, "b.mzf", t0 + 200);
    mk_file(d, "sub/n.mzf", t0 + 200);
    mk_file(d, "sub/m.mzf", t0 + 200);
    mk_file(d, "sub/first.mzf", t0 + 1);
    expect_list("sub/first.mzf,z.mzf,b.mzf,sub/m.mzf,sub/n.mzf,a.mzf", d, TRUE, CMT_DIR_ORDER_TIME);
    expect_list("z.mzf,b.mzf,a.mzf", d, FALSE, CMT_DIR_ORDER_TIME);
}

/* Diakritika ve jménu souboru i adresáře (UTF-8). */
void test_s28_dir_files_diacritics(void)
{
    const char *d = mztest_tmpdir_make("cmt_cli_dir_utf_XXXXXX");
    TEST_ASSERT_NOT_NULL(d);
    mk_file(d, "d\xc3\xadl-\xc4\x8d.mzf", 0);                  /* díl-č.mzf */
    mk_file(d, "\xc5\xa1kola/\xc3\xbakol.MZF", 0);              /* škola/úkol.MZF */
    char *sub = g_build_filename(d, "\xc5\xa1kola", NULL);
    expect_list("d\xc3\xadl-\xc4\x8d.mzf,\xc5\xa1kola/\xc3\xbakol.MZF", d, TRUE, CMT_DIR_ORDER_NAME);
    expect_list("\xc3\xbakol.MZF", sub, FALSE, CMT_DIR_ORDER_NAME);
    g_free(sub);
}

/* Písmena mimo ASCII a mimo kódovou stránku Windows: pořadí nezávisí na
 * nastavení systému. Dřív (g_utf8_collate_key_for_filename()) šlo v české
 * Windows aж.mzf i aé.mzf za b.mzf a s kódovou stránkou 1252 hra-ž.mzf před
 * díl-č.mzf. Velikost písmen a diakritika rozhodují až při jinak shodném
 * jménu, čísla dál jako čísla. */
void test_dir_files_name_order_non_ascii(void)
{
    const char *d = mztest_tmpdir_make("cmt_cli_dir_nonascii_XXXXXX");
    TEST_ASSERT_NOT_NULL(d);
    mk_file(d, "b.mzf", 0);
    mk_file(d, "a\xd0\xb6.mzf", 0);                     /* aж.mzf (azbuka) */
    mk_file(d, "a\xc3\xa9.mzf", 0);                     /* aé.mzf */
    mk_file(d, "C.mzf", 0);
    mk_file(d, "hra-\xc5\xbe.mzf", 0);                  /* hra-ž.mzf */
    mk_file(d, "d\xc3\xadl-\xc4\x8d.mzf", 0);           /* díl-č.mzf */
    mk_file(d, "\xc4\x8d" "10.mzf", 0);                 /* č10.mzf */
    mk_file(d, "c9.mzf", 0);
    expect_list("a\xc3\xa9.mzf,a\xd0\xb6.mzf,b.mzf,C.mzf,c9.mzf,\xc4\x8d" "10.mzf,"
                "d\xc3\xadl-\xc4\x8d.mzf,hra-\xc5\xbe.mzf", d, FALSE, CMT_DIR_ORDER_NAME);
}

/* Adresář bez vhodného souboru = prázdné pole; nečitelný (chybějící) = NULL. */
void test_s28_dir_files_empty_and_missing(void)
{
    const char *d = mztest_tmpdir_make("cmt_cli_dir_empty_XXXXXX");
    TEST_ASSERT_NOT_NULL(d);
    mk_file(d, "tape.tmz", 0);
    mk_file(d, "sub/x.mzf", 0);
    expect_list("", d, FALSE, CMT_DIR_ORDER_NAME);
    char *missing = g_build_filename(d, "missing", NULL);
    TEST_ASSERT_NULL(cmt_cli_dir_files(missing, TRUE, CMT_DIR_ORDER_NAME));
    g_free(missing);
}

/* Podadresář-odkaz (symlink, junction) se při procházení podadresářů vynechá. */
void test_s28_dir_files_link_not_followed(void)
{
    const char *d = mztest_tmpdir_make("cmt_cli_dir_link_XXXXXX");
    TEST_ASSERT_NOT_NULL(d);
    mk_file(d, "real/x.mzf", 0);
    char *target = g_build_filename(d, "real", NULL);
    char *link = g_build_filename(d, "loop", NULL);
    gboolean made = FALSE;
#ifdef G_OS_WIN32
    {
        /* junction bez práv správce; system() předá příkaz cmd.exe (cesty v TEMP testů jsou ASCII) */
        gchar *cmd = g_strdup_printf("mklink /J \"%s\" \"%s\" >NUL 2>NUL", link, target);
        const int rc = system(cmd);
        made = (rc == 0) && g_file_test(link, G_FILE_TEST_IS_DIR);
        if (!made) printf("mklink /J failed (%d): %s\n", rc, cmd);
        g_free(cmd);
    }
#else
    made = (symlink(target, link) == 0);
#endif
    if (!made)
    {
        g_free(target);
        g_free(link);
        TEST_IGNORE_MESSAGE("cannot create a directory link here");
        return;
    };
    printf("link %s -> %s, g_file_test IS_SYMLINK: %d\n", link, target, g_file_test(link, G_FILE_TEST_IS_SYMLINK) ? 1 : 0);
    s_link = link; /* smaže tearDown() i po selhání */
    g_free(target);
    expect_list("real/x.mzf", d, TRUE, CMT_DIR_ORDER_NAME);
    expect_list("real/x.mzf", d, TRUE, CMT_DIR_ORDER_TIME);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_s28_dir_files_name_order);
    RUN_TEST(test_s28_dir_files_recursive_name);
    RUN_TEST(test_s28_dir_files_time);
    RUN_TEST(test_s28_dir_files_diacritics);
    RUN_TEST(test_dir_files_name_order_non_ascii);
    RUN_TEST(test_s28_dir_files_empty_and_missing);
    RUN_TEST(test_s28_dir_files_link_not_followed);
    int result = mztest_tmpdir_finish(UNITY_END());
    mztest_teardown();
    return result;
}
