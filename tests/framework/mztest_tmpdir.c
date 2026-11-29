/**
 * @file mztest_tmpdir.c
 * @brief Implementace registru dočasných cest testů (viz mztest_tmpdir.h).
 *
 * Licence: GPLv3
 */

#include "mztest_tmpdir.h"

#include <stdbool.h>
#include <stdio.h>
#include <glib.h>
#include <glib/gstdio.h>

/** @brief Zaregistrované cesty (g_strdup), v pořadí registrace; NULL = prázdný registr. */
static GPtrArray *s_paths = NULL;

/** @brief Společný adresář procesu (mztest_tmpdir_shared); ukazuje do s_paths, NULL = nezaložen. */
static const char *s_shared = NULL;


/** @brief Přidá kopii cesty do registru (bez kontroly duplicit). */
static void reg_add(const char *path)
{
    if (!s_paths) s_paths = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(s_paths, g_strdup(path));
}


/**
 * @brief Smaže soubor nebo adresář i s obsahem.
 * @param path Cesta.
 * @return true = cesta neexistuje (smazaná nebo nebyla), false = něco zůstalo.
 */
static bool remove_tree(const char *path)
{
    if (!g_file_test(path, G_FILE_TEST_EXISTS)) return true;
    if (g_file_test(path, G_FILE_TEST_IS_DIR) && !g_file_test(path, G_FILE_TEST_IS_SYMLINK))
    {
        GDir *d = g_dir_open(path, 0, NULL);
        if (d)
        {
            const char *name;
            while ((name = g_dir_read_name(d)) != NULL)
            {
                char *p = g_build_filename(path, name, NULL);
                remove_tree(p);
                g_free(p);
            }
            g_dir_close(d);
        }
        g_rmdir(path);
    }
    else
    {
        g_remove(path);
    }
    return !g_file_test(path, G_FILE_TEST_EXISTS);
}


const char *mztest_tmpdir_make(const char *tmpl)
{
    GError *err = NULL;
    char *dir = g_dir_make_tmp(tmpl, &err);
    if (!dir)
    {
        fprintf(stderr, "mztest_tmpdir: cannot create temporary directory '%s': %s\n", tmpl,
                err ? err->message : "?");
        g_clear_error(&err);
        return NULL;
    }
    reg_add(dir);
    g_free(dir);
    return (const char *)g_ptr_array_index(s_paths, s_paths->len - 1);
}


const char *mztest_tmpdir_shared(const char *tmpl)
{
    if (!s_shared) s_shared = mztest_tmpdir_make(tmpl);
    return s_shared ? s_shared : g_get_tmp_dir();
}


void mztest_tmp_register(const char *path)
{
    if (path) reg_add(path);
}


int mztest_tmpdir_finish(int failures)
{
    if (!s_paths) return failures;
    for (guint i = 0; i < s_paths->len; i++)
    {
        const char *p = (const char *)g_ptr_array_index(s_paths, i);
        if (failures != 0)
        {
            if (g_file_test(p, G_FILE_TEST_EXISTS))
                fprintf(stderr, "mztest_tmpdir: test failed, kept for analysis: %s\n", p);
        }
        else if (!remove_tree(p))
        {
            fprintf(stderr, "mztest_tmpdir: WARNING: cannot remove %s\n", p);
        }
    }
    g_ptr_array_free(s_paths, TRUE);
    s_paths = NULL;
    s_shared = NULL;
    return failures;
}
