/**
 * @file fdc_fileid.c
 * @brief Identita souboru obrazu diskety (kontrakt v fdc_fileid.h).
 *
 * Samostatný soubor kvůli hlavičce <windows.h>, která se do fdc.c netahá.
 *
 * License: GPLv3.
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#ifdef G_OS_WIN32
#include <windows.h>
#endif

#include "fdc_fileid.h"


/**
 * @brief Vyrobí klíč cesty: absolutní cesta bez `.` a `..`, na Windows s `/` a bez ohledu na velikost písmen.
 * @param path Neprázdná cesta.
 * @return Nový řetězec (g_free), nikdy NULL.
 */
static char *fdc_fileid_make_path_key(const char *path)
{
    char *canon = g_canonicalize_filename(path, NULL);
#ifdef G_OS_WIN32
    for (char *p = canon; *p; p++)
        if (*p == '\\') *p = '/';
    if (g_utf8_validate(canon, -1, NULL))
    {
        char *folded = g_utf8_casefold(canon, -1);
        g_free(canon);
        canon = folded;
    }
    else
    {
        /* cesta mimo UTF-8: aspoň písmena ASCII */
        char *lower = g_ascii_strdown(canon, -1);
        g_free(canon);
        canon = lower;
    }
#endif
    return canon;
}


/**
 * @brief Společné zjištění identity souboru nebo adresáře.
 * @param id   Výstup (viz fdc_fileid_init()).
 * @param path Cesta (UTF-8), NULL nebo "" = prázdná identita.
 * @param dir  true = cesta je adresář (na Windows FILE_FLAG_BACKUP_SEMANTICS,
 *             bez kterého CreateFileW adresář neotevře); false = soubor.
 */
static void fdc_fileid_init_ex(st_FDC_FILEID *id, const char *path, bool dir)
{
    if (!id)
        return;
    memset(id, 0, sizeof(*id));
    if (!path || !path[0])
        return;

    id->path_key = fdc_fileid_make_path_key(path);
    id->open_path = g_canonicalize_filename(path, NULL);

#ifdef G_OS_WIN32
    wchar_t *wpath = (wchar_t *)g_utf8_to_utf16(path, -1, NULL, NULL, NULL);
    if (!wpath)
        return;
    /* přístup 0 = jen dotaz na metadata; symbolický odkaz se následuje */
    HANDLE h = CreateFileW(wpath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, dir ? FILE_FLAG_BACKUP_SEMANTICS : FILE_ATTRIBUTE_NORMAL, NULL);
    g_free(wpath);
    if (h == INVALID_HANDLE_VALUE)
        return;
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileInformationByHandle(h, &info))
    {
        uint64_t file = ((uint64_t)info.nFileIndexHigh << 32) | (uint64_t)info.nFileIndexLow;
        /* nulový index = souborový systém číslo souboru nevydává */
        if (file != 0)
        {
            id->volume = (uint64_t)info.dwVolumeSerialNumber;
            id->file = file;
            id->has_id = 1;
        }
    }
    CloseHandle(h);
#else
    (void)dir;
    GStatBuf st;
    if (g_stat(path, &st) == 0 && st.st_ino != 0)
    {
        id->volume = (uint64_t)st.st_dev;
        id->file = (uint64_t)st.st_ino;
        id->has_id = 1;
    }
#endif
}


void fdc_fileid_init(st_FDC_FILEID *id, const char *path)
{
    fdc_fileid_init_ex(id, path, false);
}


void fdc_fileid_init_dir(st_FDC_FILEID *id, const char *path)
{
    fdc_fileid_init_ex(id, path, true);
}


void fdc_fileid_refresh(st_FDC_FILEID *id)
{
    if (!id || !id->path_key || !id->open_path || id->has_id)
        return;
    /* otevírá se původní tvar cesty; klíč (na Windows po casefold) slouží
     * jen k porovnání (E25c K1). Init identitu přepíše, proto kopie. */
    char *path = id->open_path;
    id->open_path = NULL;
    g_free(id->path_key);
    fdc_fileid_init(id, path);
    g_free(path);
}


void fdc_fileid_clear(st_FDC_FILEID *id)
{
    if (!id)
        return;
    g_free(id->path_key);
    g_free(id->open_path);
    memset(id, 0, sizeof(*id));
}


bool fdc_fileid_same(const st_FDC_FILEID *a, const st_FDC_FILEID *b)
{
    if (!a || !b || !a->path_key || !b->path_key)
        return false;
    if (strcmp(a->path_key, b->path_key) == 0)
        return true;
    return a->has_id && b->has_id && a->volume == b->volume && a->file == b->file;
}


/** @brief Počáteční hodnota FNV-1a 64. */
#define FDC_FILEPRINT_FNV_OFFSET 14695981039346656037ULL
/** @brief Násobitel FNV-1a 64. */
#define FDC_FILEPRINT_FNV_PRIME 1099511628211ULL


/**
 * @brief Přidá bajty k otisku (výsledek nezávisí na rozdělení do volání).
 * @param p    Otisk s platnou počáteční hodnotou.
 * @param data Bajty.
 * @param size Počet bajtů.
 */
static void fdc_fileprint_add(st_FDC_FILEPRINT *p, const uint8_t *data, size_t size)
{
    uint64_t hash = p->hash;
    for (size_t i = 0; i < size; i++)
        hash = (hash ^ data[i]) * FDC_FILEPRINT_FNV_PRIME;
    p->hash = hash;
    p->size += size;
}


void fdc_fileprint_data(st_FDC_FILEPRINT *p, const void *data, size_t size)
{
    memset(p, 0, sizeof(*p));
    if (!data)
        return;
    p->hash = FDC_FILEPRINT_FNV_OFFSET;
    fdc_fileprint_add(p, (const uint8_t *)data, size);
    p->valid = 1;
}


void fdc_fileprint_file(st_FDC_FILEPRINT *p, const char *path)
{
    memset(p, 0, sizeof(*p));
    FILE *f = (path && path[0]) ? g_fopen(path, "rb") : NULL;
    if (!f)
        return;
    p->hash = FDC_FILEPRINT_FNV_OFFSET;
    uint8_t buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        fdc_fileprint_add(p, buf, n);
    if (ferror(f))
        memset(p, 0, sizeof(*p));
    else
        p->valid = 1;
    fclose(f);
}


bool fdc_fileprint_file_changed(const st_FDC_FILEPRINT *p, const char *path)
{
    if (!p || !p->valid)
        return false;
    st_FDC_FILEPRINT now;
    fdc_fileprint_file(&now, path);
    return now.valid && (now.size != p->size || now.hash != p->hash);
}
