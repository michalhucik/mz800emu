/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_image.c
 * @brief Soubor obrazu disku karty GIDE (kontrakt v gide_image.h).
 */

#include "main.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include <glib.h>
#include <glib/gstdio.h>

#include "mzarch/mzarch_config.h"
#include "media_exit.h"
#include "i18n.h"
#include "gide_ata.h"
#include "gide_image.h"

#ifndef O_BINARY
/** @brief Linux a macOS binární režim souboru nemají. */
#define O_BINARY 0
#endif

#if CFG_HWEXT_HAVE_IDE8
#include "../ide8/ide8.h"
#endif
#if CFG_HWEXT_HAVE_ROMDISK
#include "../romdisk/romdisk.h"
#endif

/**
 * @brief Nastaví 64bitovou pozici v souboru.
 * @param fp     Soubor.
 * @param pos    Pozice.
 * @param whence SEEK_SET nebo SEEK_END.
 * @return 0 = v pořádku.
 */
static int image_seek(FILE *fp, int64_t pos, int whence)
{
#ifdef _WIN32
    return _fseeki64(fp, pos, whence);
#else
    return fseeko(fp, (off_t)pos, whence);
#endif
}

/**
 * @brief Délka otevřeného souboru.
 * @param fp Soubor (pozice se změní).
 * @return Bajty, -1 = chyba.
 */
static int64_t image_length(FILE *fp)
{
    if (image_seek(fp, 0, SEEK_END) != 0)
        return -1;
#ifdef _WIN32
    return _ftelli64(fp);
#else
    return (int64_t)ftello(fp);
#endif
}

en_GIDE_IMG_RESULT gide_image_check_size(uint64_t bytes)
{
    uint64_t sectors = bytes / GIDE_SECTOR_SIZE;
    if (bytes % GIDE_SECTOR_SIZE != 0 || sectors < GIDE_MIN_SECTORS || sectors > GIDE_MAX_SECTORS)
        return GIDE_IMG_ERR_SIZE;
    return GIDE_IMG_OK;
}

en_GIDE_IMG_RESULT gide_image_open(st_GIDE_IMAGE *img, const char *path, bool want_readonly)
{
    memset(img, 0, sizeof(*img));
    FILE *fp = want_readonly ? NULL : g_fopen(path, "r+b");
    img->readonly = (fp == NULL);
    if (!fp)
        fp = g_fopen(path, "rb");
    if (!fp) {
        memset(img, 0, sizeof(*img));
        return GIDE_IMG_ERR_OPEN;
    }
    /* Bez bufferu v procesu: fwrite() předá sektor rovnou systému. */
    setvbuf(fp, NULL, _IONBF, 0);
    int64_t len = image_length(fp);
    en_GIDE_IMG_RESULT r = (len < 0) ? GIDE_IMG_ERR_OPEN : gide_image_check_size((uint64_t)len);
    if (r != GIDE_IMG_OK) {
        fclose(fp);
        memset(img, 0, sizeof(*img));
        return r;
    }
    img->fp = fp;
    img->path = g_strdup(path);
    img->sectors = (uint32_t)(len / GIDE_SECTOR_SIZE);
    fdc_fileid_init(&img->id, path);
    return GIDE_IMG_OK;
}

void gide_image_close(st_GIDE_IMAGE *img)
{
    if (img->fp)
        fclose(img->fp);
    g_free(img->path);
    fdc_fileid_clear(&img->id);
    memset(img, 0, sizeof(*img));
}

int gide_image_read_sectors(st_GIDE_IMAGE *img, uint32_t lba, uint32_t count, uint8_t *buf)
{
    if (!img->fp || lba >= img->sectors || count > img->sectors - lba)
        return -1;
    if (image_seek(img->fp, (int64_t)lba * GIDE_SECTOR_SIZE, SEEK_SET) != 0)
        return -1;
    return fread(buf, GIDE_SECTOR_SIZE, count, img->fp) == count ? 0 : -1;
}

int gide_image_read(st_GIDE_IMAGE *img, uint32_t lba, uint8_t *buf)
{
    return gide_image_read_sectors(img, lba, 1, buf);
}

int gide_image_write(st_GIDE_IMAGE *img, uint32_t lba, const uint8_t *buf)
{
    if (!img->fp || img->readonly || lba >= img->sectors)
        return -1;
    if (image_seek(img->fp, (int64_t)lba * GIDE_SECTOR_SIZE, SEEK_SET) != 0)
        return -1;
    size_t n = fwrite(buf, 1, GIDE_SECTOR_SIZE, img->fp);
    if (fflush(img->fp) != 0 || n != GIDE_SECTOR_SIZE)
        return -1;
    return 0;
}

bool gide_image_open_in_ide8(const st_FDC_FILEID *id)
{
#if CFG_HWEXT_HAVE_IDE8
    for (int d = 0; d < IDE8_DRIVES_COUNT; d++) {
        const st_IDE8_DRIVE *drv = &g_ide8.drive[d];
        if (drv->connected != IDE8_STATE_CONNECTED || !drv->image_path)
            continue;
        char *resolved = sdlapp_paths_resolve_cfg(g_sdlapp->paths, drv->image_path);
        st_FDC_FILEID other;
        fdc_fileid_init(&other, resolved);
        bool same = fdc_fileid_same(&other, id);
        fdc_fileid_clear(&other);
        g_free(resolved);
        if (same)
            return true;
    }
#endif
    (void)id;
    return false;
}

/**
 * @brief Drží soubor emulátor, i kdyby do něj nezapisoval?
 *
 * Společná kontrola s "Save as" (media_exit_file_in_use()); navíc obraz připojeného
 * ROM Disku, který ona nehlídá.
 * @param path Cesta (UTF-8).
 * @return Anglický důvod, NULL = soubor je volný.
 */
static const char *image_file_held(const char *path)
{
    const char *why = media_exit_file_in_use(path);
#if CFG_HWEXT_HAVE_ROMDISK
    if (!why && g_romdisk.state == ROMDISK_STATE_CONNECTED && g_romdisk.filepath && g_romdisk.filepath[0]) {
        char *resolved = sdlapp_paths_resolve_cfg(g_sdlapp->paths, g_romdisk.filepath);
        st_FDC_FILEID id, rom;
        fdc_fileid_init(&id, path);
        fdc_fileid_init(&rom, resolved);
        if (fdc_fileid_same(&id, &rom))
            why = "the file is the image of the connected ROM Disk";
        fdc_fileid_clear(&id);
        fdc_fileid_clear(&rom);
        g_free(resolved);
    }
#endif
    return why;
}

#ifdef MZTEST_HEADLESS
/** @brief [test] Háček gide_image_create(), NULL = žádný. */
static gide_image_test_hook_fn s_test_create_hook = NULL;

void gide_image_test_create_hook(gide_image_test_hook_fn fn)
{
    s_test_create_hook = fn;
}

/** @brief [test] Zavolá háček; true = krok pokračuje. */
#define IMAGE_CREATE_STAGE(stage, tmp, path) (!s_test_create_hook || s_test_create_hook(stage, tmp, path))
#else
/** @brief Krok gide_image_create(), který mohou testy nechat selhat; mimo testy vždy true. */
#define IMAGE_CREATE_STAGE(stage, tmp, path) (true)
#endif

/**
 * @brief Vytvoří vedle cíle hotový a zavřený dočasný obraz samých nul.
 * @param tmp  Šablona jména `<cíl>.XXXXXX`, doplní se jméno založeného souboru (výhradně nový).
 * @param mib  Velikost v MiB.
 * @param path Cíl (jen pro háček testů).
 * @return GIDE_IMG_OK; GIDE_IMG_ERR_OPEN = soubor nejde založit, GIDE_IMG_ERR_WRITE = zápis selhal.
 * @post Při chybě dočasný soubor neexistuje.
 */
static en_GIDE_IMG_RESULT image_write_temp(char *tmp, unsigned mib, const char *path)
{
    enum { CHUNK = 1024 * 1024 };
    (void)path;
    const int fd = g_mkstemp_full(tmp, O_RDWR | O_BINARY, 0666);
    if (fd < 0)
        return GIDE_IMG_ERR_OPEN;
    FILE *fp = fdopen(fd, "wb");
    bool ok = fp != NULL;
    uint8_t *zeros = g_malloc0(CHUNK);
    for (unsigned i = 0; i < mib && ok; i++)
        ok = fwrite(zeros, 1, CHUNK, fp) == CHUNK && (i != 0 || IMAGE_CREATE_STAGE(GIDE_IMG_TEST_WRITE, tmp, path));
    g_free(zeros);
    if ((fp ? fclose(fp) : close(fd)) != 0)
        ok = false;
    if (!ok)
        g_unlink(tmp);
    return ok ? GIDE_IMG_OK : GIDE_IMG_ERR_WRITE;
}

/**
 * @brief Najde soubor, na který ukazuje symbolický odkaz (i přes další odkazy).
 * @param path Cesta (UTF-8), nemusí existovat.
 * @return Nová cesta (g_free()); není-li @p path odkaz, jeho kopie.
 */
static char *image_follow_link(const char *path)
{
    char *cur = g_strdup(path), *to;
    for (int hops = 0; hops < 40 && (to = g_file_read_link(cur, NULL)) != NULL; hops++) { /* mez kvůli smyčce odkazů */
        if (!g_path_is_absolute(to)) {
            char *dir = g_path_get_dirname(cur), *rel = to;
            to = g_build_filename(dir, rel, NULL);
            g_free(rel);
            g_free(dir);
        }
        g_free(cur);
        cur = to;
    }
    return cur;
}

/**
 * @brief Vytvoří nový obraz v dočasném souboru a nahradí jím cíl (tělo gide_image_create()).
 * @param path      Cíl (UTF-8), ne symbolický odkaz.
 * @param mib       Velikost v MiB.
 * @param overwrite true = existující soubor přepsat.
 * @return Viz gide_image_create(), i stav souborů po chybě.
 */
static en_GIDE_IMG_RESULT image_replace(const char *path, unsigned mib, bool overwrite)
{
    /* přejmenování by na Linuxu nahradilo i soubor jen pro čtení */
    if (g_file_test(path, G_FILE_TEST_EXISTS) &&
        (!g_file_test(path, G_FILE_TEST_IS_REGULAR) || g_access(path, W_OK) != 0))
        return GIDE_IMG_ERR_OPEN;

    char *tmp = g_strconcat(path, ".XXXXXX", NULL);
    en_GIDE_IMG_RESULT r = image_write_temp(tmp, mib, path);
    if (r == GIDE_IMG_OK) {
        bool ok = IMAGE_CREATE_STAGE(GIDE_IMG_TEST_TARGET, tmp, path), reserved = false;
        if (ok && !overwrite) {
            /* cíl si zabere prázdný soubor: co se na cestě objevilo mezitím, přejmenování nepřepíše */
            const int fd = g_open(path, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, 0666);
            reserved = fd >= 0;
            if (reserved)
                close(fd);
            else if (errno == EEXIST)
                r = GIDE_IMG_ERR_EXISTS;
            ok = reserved;
        }
#ifndef _WIN32
        GStatBuf st;
        if (ok && overwrite && g_stat(path, &st) == 0)
            (void)g_chmod(tmp, st.st_mode & 07777); /* práva přepsaného souboru zůstanou */
#endif
        ok = ok && IMAGE_CREATE_STAGE(GIDE_IMG_TEST_REPLACE, tmp, path) && g_rename(tmp, path) == 0;
        if (!ok) {
            g_unlink(tmp);
            if (reserved)
                g_unlink(path);
            if (r == GIDE_IMG_OK)
                r = GIDE_IMG_ERR_WRITE;
        }
    }
    g_free(tmp);
    return r;
}

en_GIDE_IMG_RESULT gide_image_create(const char *path, unsigned mib, bool overwrite)
{
    if (mib != 8 && mib != 32 && mib != 128)
        return GIDE_IMG_ERR_SIZE;
    const char *why = image_file_held(path);
    if (why) {
        fprintf(stderr, "GIDE - Can't create image '%s': %s\n", path, why);
        return GIDE_IMG_ERR_IN_USE;
    }
    if (!overwrite && g_file_test(path, G_FILE_TEST_EXISTS))
        return GIDE_IMG_ERR_EXISTS;

    char *target = image_follow_link(path);
    const en_GIDE_IMG_RESULT r = image_replace(target, mib, overwrite);
    g_free(target);
    return r;
}

const char *gide_image_result_text(en_GIDE_IMG_RESULT r)
{
    switch (r) {
    case GIDE_IMG_OK:
        return "OK";
    case GIDE_IMG_ERR_OPEN:
        return N_("the file cannot be opened");
    case GIDE_IMG_ERR_SIZE:
        return N_("unsupported image size (a multiple of 512 bytes, 504 KiB to 128 GiB)");
    case GIDE_IMG_ERR_EXISTS:
        return N_("the file already exists");
    case GIDE_IMG_ERR_IN_USE:
        return N_("the file is used by the emulator (inserted medium, output file or the SD card folder of the Unicard)");
    case GIDE_IMG_ERR_WRITE:
        return N_("the file cannot be written");
    }
    return N_("unknown error");
}
