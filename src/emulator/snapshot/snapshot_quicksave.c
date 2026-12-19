/**
 * @file snapshot_quicksave.c
 * @brief Quick Save/Load logika — 3 módy (Basic, Incremental, Rotational)
 *
 * Módy:
 * 0 = Basic — přepisuje jeden soubor {basename}_mzXXX.mzs
 * 1 = Incremental — {basename}_mzXXX-0001.mzs, -0002.mzs, ...
 * 2 = Rotational — jako Incremental, ale po dosažení max_slots smaže nejstarší
 */

#include "snapshot_quicksave.h"
#include "snapshot_xml.h"
#include "mzarch/mzarch_config.h"
#include "main.h"   /* g_sdlapp pro sdlapp_paths_resolve_work() */
#include "libs/sdlapp/sdlapp.h"

#include <stdio.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>


#ifdef MZTEST_HEADLESS
/** @brief [test] Viz snapshot_quicksave_test_before_save(). */
static void (*s_test_before_save)(const char *path) = NULL;

void snapshot_quicksave_test_before_save(void (*hook)(const char *path))
{
    s_test_before_save = hook;
}
#endif

/** @brief Kolikrát Quick Save zkusí další číslo, když ho předtím obsadí jiná instance. */
#define QUICKSAVE_NUMBER_ATTEMPTS 100


/**
 * Vytvoří cestu pro Basic mód: {dir}/{basename}_mzXXX.mzs
 */
static void quicksave_basic_path(char *out, size_t out_size,
                                   const char *dir, const char *basename)
{
    /* Precision specifier - shoda s formátem v Incremental/Rotational
     * větvi (~ř. 203), kde out je char[1024] a dir/basename mohou být
     * libovolně dlouhé. Brání format-truncation warningu (-O2). */
    snprintf(out, out_size, "%.700s/%.200s_mz%d.mzs", dir, basename, MZARCH);
}


int snapshot_quicksave_find_next_number(const char *dir, const char *basename)
{
    int max_num = 0;

    /* Sestavit vzor pro hledání: {basename}_mzXXX-*.mzs */
    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s_mz%d-", basename, MZARCH);
    size_t prefix_len = strlen(pattern);

    GDir *gdir = g_dir_open(dir, 0, NULL);
    if (!gdir)
        return 1;

    const gchar *name;
    while ((name = g_dir_read_name(gdir)) != NULL) {
        if (g_str_has_prefix(name, pattern)) {
            /* Extrahovat číslo ze jména */
            const char *num_str = name + prefix_len;
            char *endptr = NULL;
            long num = strtol(num_str, &endptr, 10);
            /* Ověřit, že po čísle je .mzs */
            if (endptr && g_strcmp0(endptr, ".mzs") == 0 && num > 0) {
                if (num > max_num)
                    max_num = (int)num;
            }
        }
    }

    g_dir_close(gdir);
    return max_num + 1;
}


bool snapshot_quicksave_find_latest(char *out_path, size_t out_size,
                                     const char *dir, const char *basename,
                                     int mode)
{
    if (mode == 0) {
        /* Basic mód — pevný soubor */
        quicksave_basic_path(out_path, out_size, dir, basename);
        return g_file_test(out_path, G_FILE_TEST_EXISTS);
    }

    /* Incremental/Rotational — najít soubor s nejvyšším číslem */
    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s_mz%d-", basename, MZARCH);
    size_t prefix_len = strlen(pattern);

    int max_num = 0;
    char best_name[512] = "";

    GDir *gdir = g_dir_open(dir, 0, NULL);
    if (!gdir)
        return false;

    const gchar *name;
    while ((name = g_dir_read_name(gdir)) != NULL) {
        if (g_str_has_prefix(name, pattern)) {
            const char *num_str = name + prefix_len;
            char *endptr = NULL;
            long num = strtol(num_str, &endptr, 10);
            if (endptr && g_strcmp0(endptr, ".mzs") == 0 && num > 0) {
                if (num > max_num) {
                    max_num = (int)num;
                    snprintf(best_name, sizeof(best_name), "%s", name);
                }
            }
        }
    }

    g_dir_close(gdir);

    if (max_num == 0)
        return false;

    snprintf(out_path, out_size, "%s/%s", dir, best_name);
    return true;
}


void snapshot_quicksave_cleanup_oldest(const char *dir, const char *basename,
                                        int max_slots)
{
    if (max_slots <= 0)
        return;

    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s_mz%d-", basename, MZARCH);
    size_t prefix_len = strlen(pattern);

    /* Sesbírat všechny soubory s čísly */
    GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
    GArray *numbers = g_array_new(FALSE, FALSE, sizeof(int));

    GDir *gdir = g_dir_open(dir, 0, NULL);
    if (!gdir) {
        g_ptr_array_free(files, TRUE);
        g_array_free(numbers, TRUE);
        return;
    }

    const gchar *name;
    while ((name = g_dir_read_name(gdir)) != NULL) {
        if (g_str_has_prefix(name, pattern)) {
            const char *num_str = name + prefix_len;
            char *endptr = NULL;
            long num = strtol(num_str, &endptr, 10);
            if (endptr && g_strcmp0(endptr, ".mzs") == 0 && num > 0) {
                g_ptr_array_add(files, g_strdup(name));
                int n = (int)num;
                g_array_append_val(numbers, n);
            }
        }
    }

    g_dir_close(gdir);

    /* Smazat nejstarší pokud je jich víc než max_slots */
    while ((int)files->len > max_slots) {
        /* Najít index s nejnižším číslem */
        int min_idx = 0;
        int min_val = g_array_index(numbers, int, 0);
        for (guint i = 1; i < numbers->len; i++) {
            int val = g_array_index(numbers, int, i);
            if (val < min_val) {
                min_val = val;
                min_idx = (int)i;
            }
        }

        /* Smazat soubor */
        char filepath[1024];
        snprintf(filepath, sizeof(filepath), "%s/%s",
                 dir, (const char *)g_ptr_array_index(files, min_idx));
        g_remove(filepath);

        /* Odstranit z polí */
        g_ptr_array_remove_index(files, min_idx);
        g_array_remove_index(numbers, min_idx);
    }

    g_ptr_array_free(files, TRUE);
    g_array_free(numbers, TRUE);
}


/**
 * @brief Adresář pro Quick Save a Quick Load.
 *
 * `[SNAPSHOT] default_directory`; prázdný = pracovní adresář (--work-dir,
 * výchozí aktuální adresář při startu), relativní se bere vůči němu
 * (stejně jako ostatní výstupy: export CDL, záznamy trace). Bez
 * inicializované aplikace (testy bez SdlApp) zůstává dřívější chování:
 * prázdný = ".", relativní vůči aktuálnímu adresáři.
 *
 * @param[out] out  Buffer na cestu.
 * @param      size Velikost bufferu; delší cesta se zkrátí.
 */
static void quicksave_dir(char *out, size_t size)
{
    const char *dir = g_snapshot_settings.default_directory;
    if (g_sdlapp && g_sdlapp->paths) {
        char *resolved = sdlapp_paths_resolve_work(g_sdlapp->paths, dir[0] ? dir : NULL);
        g_strlcpy(out, resolved ? resolved : ".", size);
        g_free(resolved);
        return;
    }
    g_strlcpy(out, dir[0] ? dir : ".", size);
}


/**
 * @brief Uloží Quick Save pod dalším volným číslem (Incremental, Rotational).
 *
 * Když číslo mezitím obsadí jiná instance, zkusí další; cizí soubor nepřepíše.
 *
 * @param[out] path Cesta posledního pokusu.
 * @param size Velikost @p path. @param dir Adresář. @param basename Základ jména.
 * @return SNAPSHOT_OK; jinak chyba ze snapshot_save_new().
 */
static en_SNAPSHOT_RESULT quicksave_numbered(char *path, size_t size, const char *dir, const char *basename)
{
    en_SNAPSHOT_RESULT result = SNAPSHOT_ERR_EXISTS;
    for (int attempt = 0; attempt < QUICKSAVE_NUMBER_ATTEMPTS && result == SNAPSHOT_ERR_EXISTS; attempt++) {
        const int next = snapshot_quicksave_find_next_number(dir, basename);
        snprintf(path, size, "%.700s/%.200s_mz%d-%04d.mzs", dir, basename, MZARCH, next);
#ifdef MZTEST_HEADLESS
        if (s_test_before_save) s_test_before_save(path);
#endif
        result = snapshot_save_new(path, "Quick Save");
    }
    return result;
}


en_SNAPSHOT_RESULT snapshot_quicksave(void)
{
    char dir[1024];
    quicksave_dir(dir, sizeof(dir));
    const char *basename = g_snapshot_settings.quicksave_filename;
    int mode = g_snapshot_settings.quicksave_mode;

    /* Vytvořit adresář, pokud neexistuje */
    g_mkdir_with_parents(dir, 0755);

    char path[1024];
    en_SNAPSHOT_RESULT result;

    switch (mode) {
        case 0: /* Basic */
            quicksave_basic_path(path, sizeof(path), dir, basename);
            result = snapshot_save(path, "Quick Save");
            break;

        case 1: /* Incremental */
        case 2: /* Rotational */
            result = quicksave_numbered(path, sizeof(path), dir, basename);
            if (mode == 2 && result == SNAPSHOT_OK) {
                snapshot_quicksave_cleanup_oldest(dir, basename,
                                                   g_snapshot_settings.quicksave_max_slots);
            }
            break;

        default:
            return SNAPSHOT_ERR_IO;
    }

    if (result == SNAPSHOT_OK) {
        fprintf(stderr, "Snapshot: Quick Save written to '%s'\n", path);
    }

    return result;
}


en_SNAPSHOT_RESULT snapshot_quickload(void)
{
    char dir[1024];
    quicksave_dir(dir, sizeof(dir));
    const char *basename = g_snapshot_settings.quicksave_filename;
    int mode = g_snapshot_settings.quicksave_mode;

    char path[1024];
    if (!snapshot_quicksave_find_latest(path, sizeof(path), dir, basename, mode)) {
        SNAP_ERR("quickload", "no quicksave file found");
        return SNAPSHOT_ERR_MISSING_FILE;
    }

    fprintf(stderr, "Snapshot: Quick Load from '%s'\n", path);
    return snapshot_load(path);
}
