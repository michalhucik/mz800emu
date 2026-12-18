/*
 * File:   baseui_tools.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 20. září 2015, 22:05
 *
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

/**
 * @file   baseui_tools.c
 * @brief  Pomocné funkce baseui: paměť, jména souborů, soubory a adresáře přes GLib.
 *
 * Cesty jsou všude v UTF-8 (UI, příkazová řádka, INI, MCP). Souborové
 * funkce je předávají GLib (g_fopen(), g_access(), g_open(), g_rename(),
 * g_dir_open()), která je na Windows převede do UTF-16; na locale CRT ani
 * na kódové stránce ANSI tedy nezávisí.
 */

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/types.h>
#ifdef _WIN32
#include <io.h> /* _chsize_s(), _close() */
#endif

#include <glib.h>
#include <glib/gstdio.h>

#include "baseui_tools.h"

GError *g_baseui_tools_error;

/*
 *
 * Obecne
 *
 */

const char *baseui_tools_get_error_message(void)
{
    if (NULL == g_baseui_tools_error)
    {
        return "(null error message)";
    }
    return g_baseui_tools_error->message;
}

char *baseui_tools_strerror(void)
{
    return strerror(errno);
}

void baseui_tools_mem_free(void *ptr)
{
    g_free(ptr);
}

void *baseui_tools_mem_alloc_raw(uint32_t size, int initialize0, const char *func, int line)
{
    if (size == 0)
        return NULL;
    void *ptr;
    if (initialize0)
    {
        ptr = g_malloc0(size);
    }
    else
    {
        ptr = g_malloc(size);
    };
    if (ptr == NULL)
    {
        fprintf(stderr, "%s():%d - Could not allocate %u bytes in memory: %s\n", func, line, size, baseui_tools_strerror());
    };
    return ptr;
}

void *baseui_tools_mem_realloc_raw(void *ptr, uint32_t size, const char *func, int line)
{
    if ((ptr == NULL) && (size == 0))
        return NULL;
    if (size == 0)
    {
        baseui_tools_mem_free(ptr);
        return NULL;
    };
    void *newptr = g_realloc(ptr, size);
    if (newptr == NULL)
    {
        fprintf(stderr, "%s():%d - Could not reallocate %u bytes in memory: %s\n", func, line, size, baseui_tools_strerror());
    };
    return newptr;
}

/**
 * basename() z <libgen.h> nefunguje v mingw32
 */
char *baseui_tools_basename(const char *file_name)
{
    return g_path_get_basename(file_name);
}

/*
 *
 * Souborove funkce
 *
 *
 */

/**
 * @brief Převede jméno souboru z UTF-8 do kódování locale (jen pro výpis).
 *
 * Výsledek slouží jen k vypsání jména na stdout / stderr. Do souborových
 * funkcí ho nepředávat: na Windows je to kódová stránka ANSI, kdežto CRT
 * po setlocale(LC_ALL, "") z libintl (i18n_init()) čeká UTF-8, a znak
 * mimo stránku ANSI se nepřevede vůbec. Soubory otevírají funkce níže
 * (GLib, cesta v UTF-8).
 *
 * @param filename_in_utf8 Jméno v UTF-8 (nesmí být NULL).
 * @return Nově alokovaný řetězec (uvolnit baseui_tools_mem_free() nebo
 *         g_free()), nebo NULL, když převod selže.
 */
char *baseui_tools_file_name_locale_from_utf8(const char *filename_in_utf8)
{
    return g_locale_from_utf8(filename_in_utf8, -1, NULL, NULL, NULL);
}

/**
 * @brief Otevře soubor s cestou v UTF-8.
 *
 * g_fopen() (GLib): na Windows převede cestu do UTF-16 a volá _wfopen(),
 * takže výsledek nezávisí na locale CRT ani na kódové stránce ANSI; jinde
 * je to fopen(). Dřív se cesta převáděla do kódové stránky ANSI a volalo
 * se fopen(): po i18n_init() (CRT v UTF-8) se pak soubor s diakritikou
 * v cestě neotevřel.
 *
 * @param filename_in_utf8 Cesta v UTF-8 (nesmí být NULL).
 * @param mode Režim jako u fopen().
 * @return Otevřený soubor (zavřít baseui_tools_file_close()), nebo NULL
 *         při chybě (errno nastaví CRT).
 */
FILE *baseui_tools_file_open(const char *filename_in_utf8, const char *mode)
{
    return g_fopen(filename_in_utf8, mode);
}

/**
 * @brief Zkrátí (nebo prodlouží nulami) soubor s cestou v UTF-8 na @p length bajtů.
 *
 * Na Windows otevře soubor přes g_open() (cesta v UTF-8, UTF-16 pro CRT)
 * a délku nastaví _chsize_s(); jinde volá truncate() s cestou beze změny
 * (g_open() i souborové funkce tam berou cestu tak, jak je). Dřív se
 * cesta převáděla do kódové stránky ANSI (viz baseui_tools_file_open()).
 *
 * @param filename_in_utf8 Cesta v UTF-8 (nesmí být NULL).
 * @param length Nová délka v bajtech (nezáporná).
 * @return 0 při úspěchu, -1 při chybě; errno popisuje chybu (otevření,
 *         nebo kód z _chsize_s()). Při chybě otevření se soubor nemění.
 * @note Soubor po návratu není otevřený.
 */
int baseui_tools_file_truncate(const char *filename_in_utf8, off_t length)
{
#ifdef _WIN32
    int fd = g_open(filename_in_utf8, O_RDWR | O_BINARY, 0);
    if (fd < 0)
        return -1;
    errno_t err = _chsize_s(fd, (__int64)length);
    _close(fd);
    if (err != 0)
    {
        errno = err;
        return -1;
    };
    return 0;
#else
    return truncate(filename_in_utf8, length);
#endif
}

void baseui_tools_file_close(FILE *fh)
{
    fclose(fh);
}

unsigned int baseui_tools_file_read(void *buffer, unsigned int size, unsigned int count_bytes, FILE *fh)
{
#ifdef WINDOWS
    /*  stdio bug projevujici se pri "RW" mode :( */
    fseek(fh, ftell(fh), SEEK_SET);
#endif
    return fread(buffer, size, count_bytes, fh);
}

unsigned int baseui_tools_file_write(void *buffer, unsigned int size, unsigned int count_bytes, FILE *fh)
{
#ifdef WINDOWS
    /*  stdio bug projevujici se pri "RW" mode :( */
    fseek(fh, ftell(fh), SEEK_SET);
#endif
    return fwrite(buffer, size, count_bytes, fh);
}

/**
 * @brief Zkouška přístupu k souboru s cestou v UTF-8 (jako access()).
 *
 * g_access() (GLib): na Windows převede cestu do UTF-16 (_waccess()),
 * jinde access(). Dřív se cesta převáděla do kódové stránky ANSI (viz
 * baseui_tools_file_open()), takže soubor s diakritikou v cestě po
 * i18n_init() "neexistoval" a W_OK hlásilo ochranu proti zápisu.
 *
 * @param filename_in_utf8 Cesta v UTF-8 (nesmí být NULL).
 * @param type F_OK, R_OK, W_OK (nebo jejich součet) jako u access().
 * @return 0 = přístup je možný, -1 = není nebo chyba (errno nastaví CRT).
 */
int baseui_tools_file_access(const char *filename_in_utf8, int type)
{
    return g_access(filename_in_utf8, type);
}

int baseui_tools_file_rename(char *path, char *oldname, char *newname)
{
    char *filepath1 = g_build_filename(path, oldname, (char *)NULL);
    char *filepath2 = g_build_filename(path, newname, (char *)NULL);

    int retval = g_rename(filepath1, filepath2);

    baseui_tools_mem_free((void *)filepath1);
    baseui_tools_mem_free((void *)filepath2);

    return retval;
}

/*
 *
 *
 * Prace s adresari
 *
 *
 */

/**
 * @brief Další znak jména pro porovnání bez ohledu na velikost písmen.
 *
 * Bajt, který není platné UTF-8 (jméno souboru v Linuxu může být libovolné),
 * dostane hodnotu nad rozsahem Unicode, pořadí tak zůstane úplné.
 * @param[in,out] p Ukazatel do jména (ne na konec), posune se za znak.
 * @return Velké písmeno znaku.
 */
static gunichar baseui_tools_name_next(const char **p)
{
    gunichar c = g_utf8_get_char_validated(*p, -1);
    if ((c == (gunichar)-1) || (c == (gunichar)-2))
    {
        c = 0x110000u + (uint8_t)**p;
        (*p)++;
        return c;
    };
    *p = g_utf8_next_char(*p);
    return g_unichar_toupper(c);
}

int baseui_tools_name_casecmp(const char *a, const char *b)
{
    while (*a && *b)
    {
        gunichar ca = baseui_tools_name_next(&a);
        gunichar cb = baseui_tools_name_next(&b);
        if (ca != cb) return (ca < cb) ? -1 : 1;
    };
    return (*a != 0) - (*b != 0);
}

gint baseui_tools_name_sort(gconstpointer a, gconstpointer b)
{
    const char *na = *(const char *const *)a;
    const char *nb = *(const char *const *)b;
    int r = baseui_tools_name_casecmp(na, nb);
    return r ? r : strcmp(na, nb);
}

BASEUI_TOOLS_DIR_HANDLE *baseui_tools_dir_open(char *path)
{
    return g_dir_open(path, 0, &g_baseui_tools_error);
}

void baseui_tools_dir_close(BASEUI_TOOLS_DIR_HANDLE *dh)
{
    g_dir_close(dh);
}

BASEUI_TOOLS_DIR_ITEM *baseui_tools_dir_read(BASEUI_TOOLS_DIR_HANDLE *dh)
{
    return g_dir_read_name(dh);
}

const char *baseui_tools_ditem_get_name(BASEUI_TOOLS_DIR_ITEM *ditem)
{
    return ditem;
}

const char *baseui_tools_ditem_get_filepath(const char *path, BASEUI_TOOLS_DIR_ITEM *ditem)
{
    return g_build_filename(path, ditem, (char *)NULL);
}

unsigned baseui_tools_ditem_is_file(char *path, BASEUI_TOOLS_DIR_ITEM *ditem)
{
    const char *filepath = baseui_tools_ditem_get_filepath(path, ditem);
    unsigned retval = g_file_test(filepath, G_FILE_TEST_IS_REGULAR);
    baseui_tools_mem_free((void *)filepath);
    return retval;
}
