/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide.c
 * @brief Zařízení GIDE: konfigurace, porty, připojení karty a její disky (kontrakt v gide.h).
 */

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include <stdio.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "mzarch/mzarch_config.h"
#include "mzarch/mzarch.h"
#include "cfgmain.h"
#include "device_request.h"
#include "media_writes.h"
#include "replay.h"
#include "gide.h"
#include "../devbus/devbus.h"
#include "../mediafile/mediafile_writer.h"

st_GIDE g_gide = { .base = GIDE_BASE_DEFAULT, .port_match = GIDE_PORT_NONE };


/* ------------------------------------------------------------------ */
/* Zdroje pro model karty                                              */
/* ------------------------------------------------------------------ */

/** @brief Místní čas hostitele jako sekundy od 1970-01-01 bez časového pásma. */
static int64_t host_now(void)
{
    GDateTime *t = g_date_time_new_now_local();
    int64_t s = g_date_time_to_unix(t) + g_date_time_get_utc_offset(t) / G_TIME_SPAN_SECOND;
    g_date_time_unref(t);
    return s;
}

/**
 * @brief Zdroj času RTC: při záznamu a přehrání vstupů emulovaný čas, jinak čas hostitele.
 * @param user Nepoužito.
 * @return Sekundy od 1970-01-01 bez časového pásma.
 * @note Kterékoli vlákno (volá ho i peek).
 */
static int64_t gide_now(void *user)
{
    (void)user;
    int64_t s;
    return replay_rtc_seconds(&s) ? s : host_now();
}

/**
 * @brief Čtení sektoru pro model disků (st_GIDE_ATA_IO::read).
 * @param user Nepoužito.
 * @param unit Disk.
 * @param lba  Sektor.
 * @param buf  Cíl, 512 B.
 * @return 0 = v pořádku, jinak chyba.
 */
static int io_read(void *user, int unit, uint32_t lba, uint8_t *buf)
{
    (void)user;
    return gide_image_read(&g_gide.drive[unit].img, lba, buf);
}

/**
 * @brief Zápis sektoru pro model disků (st_GIDE_ATA_IO::write).
 *
 * Zápis na médium se zaznamená i při chybě hostitele: část sektoru v souboru být může
 * a checkpoint stroje by pak obrazu neodpovídal. Chráněný disk se sem dostane jen se
 * zápisem rozdělaným při zapnutí ochrany po přehrávání; skončí chybou.
 * @param user Nepoužito.
 * @param unit Disk.
 * @param lba  Sektor.
 * @param buf  Data, 512 B.
 * @return 0 = v pořádku, jinak chyba.
 */
static int io_write(void *user, int unit, uint32_t lba, const uint8_t *buf)
{
    (void)user;
    if (g_gide.drive[unit].replay_protect)
        return -1;
    MEDIA_WRITES_NOTE();
    return gide_image_write(&g_gide.drive[unit].img, lba, buf);
}

/** @brief Úložiště disků pro model karty. */
static const st_GIDE_ATA_IO s_io = { io_read, io_write, NULL };


/* ------------------------------------------------------------------ */
/* Obrazy a karta                                                      */
/* ------------------------------------------------------------------ */

/** @brief Je @p unit platné číslo disku? */
static bool unit_ok(int unit)
{
    return unit >= 0 && unit < GIDE_UNITS;
}

/**
 * @brief Kdo jiný do souboru zapisuje: jiné médium nebo druhý disk karty.
 * @param unit Disk, pro který se obraz otvírá (sám se nepočítá).
 * @param id   Identita souboru.
 * @return Anglický popis, NULL = nikdo.
 */
static const char *other_writer(int unit, const st_FDC_FILEID *id)
{
    const char *who = mediafile_writer_find(id, MEDIAFILE_SUBSYS_GIDE);
    if (who)
        return who;
    for (int u = 0; u < GIDE_UNITS; u++) {
        const st_GIDE_IMAGE *img = &g_gide.drive[u].img;
        if (u != unit && img->fp && !img->readonly && fdc_fileid_same(&img->id, id))
            return "the other GIDE disk";
    }
    return NULL;
}

/**
 * @brief Otevře obraz pro disk: rozřeší cestu a určí skutečnou ochranu.
 * @param unit          Disk.
 * @param path          Cesta, relativní vůči cfg_dir.
 * @param want_readonly Požadovaná ochrana.
 * @param img           Výstup; dosud otevřený obraz disku se nemění.
 * @return Výsledek gide_image_open(); při chybě je @p img vynulovaný.
 */
static en_GIDE_IMG_RESULT open_image(int unit, const char *path, bool want_readonly, st_GIDE_IMAGE *img)
{
    char *resolved = sdlapp_paths_resolve_cfg(g_sdlapp->paths, path);
    const char *who = NULL;
    if (!want_readonly) {
        st_FDC_FILEID id;
        fdc_fileid_init(&id, resolved);
        who = other_writer(unit, &id);
        fdc_fileid_clear(&id);
    }
    en_GIDE_IMG_RESULT r = gide_image_open(img, resolved, want_readonly || who);
    if (r == GIDE_IMG_OK && who) {
        img->in_use = true;
        fprintf(stderr, "GIDE HDD%d - image '%s' is written by %s, opened read-only\n", unit, resolved, who);
    }
    g_free(resolved);
    return r;
}

/**
 * @brief Zavře obraz disku, dočasný soubor smaže. Modelu karty se nedotkne.
 * @param unit Disk.
 */
static void close_image(int unit)
{
    st_GIDE_DRIVE *drv = &g_gide.drive[unit];
    char *temp = drv->temp ? g_strdup(drv->img.path) : NULL;
    gide_image_close(&drv->img);
    drv->temp = false;
    drv->replay_protect = false;
    if (temp && g_unlink(temp) != 0)
        fprintf(stderr, "GIDE HDD%d - Can't delete temporary image '%s'\n", unit, temp);
    g_free(temp);
}

/**
 * @brief Předá modelu karty médium disku (nebo jeho nepřítomnost).
 * @param unit Disk.
 */
static void sync_media(int unit)
{
    const st_GIDE_IMAGE *img = &g_gide.drive[unit].img;
    gide_ata_set_media(&g_gide.card.ata, unit, img->sectors, gide_drive_is_readonly(unit));
}

/**
 * @brief Po změně disku vypne a zapne připojenou kartu (viz úvod gide.h); hodiny běží dál.
 * @param unit Disk, jehož obraz se změnil.
 */
static void power_cycle(int unit)
{
    if (!g_gide.connected)
        return;
    sync_media(unit);
    gide_card_power_on(&g_gide.card);
}

/** @brief Zapne připojovanou kartu s právě otevřenými obrazy a hodinami podle zdroje času. */
static void card_start(void)
{
    gide_card_init(&g_gide.card, &s_io, gide_now, NULL);
    for (int u = 0; u < GIDE_UNITS; u++)
        sync_media(u);
    g_gide.connected = 1;
    g_gide.port_match = g_gide.base;
}

/** @brief Odpojí kartu od portů; obrazy nechá být. */
static void card_stop(void)
{
    g_gide.connected = 0;
    g_gide.port_match = GIDE_PORT_NONE;
}


/* ------------------------------------------------------------------ */
/* Konfigurace a životní cyklus                                        */
/* ------------------------------------------------------------------ */

void gide_init(void)
{
    static const char *const path_key[GIDE_UNITS] = { "hdd0_filepath", "hdd1_filepath" };
    static const char *const ro_key[GIDE_UNITS] = { "hdd0_readonly", "hdd1_readonly" };

    /* při startu a konci emulátoru už a ještě běží okna, cesty a obrazy proto mění jen pod zámkem */
    const bool took_lock = !device_state_lock_held();
    if (took_lock)
        device_state_lock();
    memset(&g_gide, 0, sizeof(g_gide));
    g_gide.port_match = GIDE_PORT_NONE;

    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, "GIDE");
    CFGELM *elm = cfgmodule_register_new_element(cmod, "connected", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, &g_gide.connected, &g_gide.connected);
    elm = cfgmodule_register_new_element(cmod, "base", CFGENTYPE_UNSIGNED, GIDE_BASE_DEFAULT, 0, 0xFF);
    cfgelement_set_handlers(elm, &g_gide.base, &g_gide.base);
    for (int u = 0; u < GIDE_UNITS; u++) {
        st_GIDE_DRIVE *drv = &g_gide.drive[u];
        elm = cfgmodule_register_new_element(cmod, (char *)path_key[u], CFGENTYPE_TEXT, "");
        cfgelement_set_pointers(elm, (void *)&drv->filepath, (void *)&drv->filepath);
        elm = cfgmodule_register_new_element(cmod, (char *)ro_key[u], CFGENTYPE_BOOL, 0);
        cfgelement_set_handlers(elm, &drv->want_readonly, &drv->want_readonly);
    }
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);

    if (!gide_base_is_allowed(g_gide.base)) {
        fprintf(stderr, "GIDE - port base 0x%02x from the configuration is not supported, using 0x%02x\n",
                g_gide.base, GIDE_BASE_DEFAULT);
        g_gide.base = GIDE_BASE_DEFAULT;
    }
    const bool connect = (g_gide.connected != 0);
    g_gide.connected = 0;
    if (connect)
        gide_set_connected(true);
    if (took_lock)
        device_state_unlock();
}

void gide_exit(void)
{
    const bool took_lock = !device_state_lock_held();
    if (took_lock)
        device_state_lock();
    card_stop();
    for (int u = 0; u < GIDE_UNITS; u++) {
        close_image(u);
        g_free(g_gide.drive[u].filepath);
        g_gide.drive[u].filepath = NULL;
    }
    if (took_lock)
        device_state_unlock();
}

void gide_reset(void)
{
    if (g_gide.connected)
        gide_card_reset(&g_gide.card);
}

bool gide_base_is_allowed(unsigned base)
{
    switch (base) {
    case 0x10:
    case 0x20:
    case 0x30:
    case 0x40:
    case 0x80:
    case 0x90:
    case 0xB0:
#if MZARCH == 700
    case 0xA0:
#endif
        return true;
    default:
        return false;
    }
}

int gide_set_base(unsigned base)
{
    if (!gide_base_is_allowed(base))
        return -1;
    if (base == g_gide.base)
        return 0;
    g_gide.base = base;
    if (g_gide.connected) {
        g_gide.port_match = base;
        gide_card_power_on(&g_gide.card);
    }
    return 0;
}

void gide_set_connected(bool on)
{
    if (on && g_gide.connected)
        return;
    card_stop();
    for (int u = 0; u < GIDE_UNITS; u++) {
        st_GIDE_DRIVE *drv = &g_gide.drive[u];
        close_image(u);
        drv->open_result = GIDE_IMG_OK;
        if (!on || !drv->filepath[0])
            continue;
        en_GIDE_IMG_RESULT r = open_image(u, drv->filepath, drv->want_readonly != 0, &drv->img);
        if (r != GIDE_IMG_OK)
            fprintf(stderr, "GIDE HDD%d - Can't open image '%s': %s\n", u, drv->filepath, gide_image_result_text(r));
        drv->open_result = r;
    }
    if (on)
        card_start();
}

void gide_set_connected_runtime(bool on, unsigned base)
{
    g_gide.base = gide_base_is_allowed(base) ? base : GIDE_BASE_DEFAULT;
    if (on)
        card_start();
    else
        card_stop();
}


/* ------------------------------------------------------------------ */
/* Porty                                                               */
/* ------------------------------------------------------------------ */

/** @brief Hodnota nebuzených bitů sběrnice: model devbus (MZ-700), jinak poslední bajt na sběrnici. */
static uint8_t idle_byte(void)
{
    return devbus_is_initialized() ? devbus_idle_byte() : g_mzarch_main.regDBUS_latch;
}

bool gide_port_read(uint16_t addr, uint8_t *value)
{
    uint8_t driven = 0;
    uint8_t v = gide_card_read(&g_gide.card, addr, idle_byte(), &driven);
    if (!driven)
        return false;
    *value = v;
    return true;
}

bool gide_port_write(uint16_t addr, uint8_t value)
{
    return gide_card_write(&g_gide.card, addr, value);
}

bool gide_port_peek(uint16_t addr, uint8_t *value, uint8_t *driven)
{
    *driven = 0;
    if (!GIDE_TEST_PORT(addr))
        return false;
    st_GIDE_CARD card = g_gide.card; /* kopie: stav se během výpočtu nemění */
    uint8_t v = gide_card_peek(&card, addr, idle_byte(), driven);
    if (!*driven)
        return false;
    *value = v;
    return true;
}


/* ------------------------------------------------------------------ */
/* Disky                                                               */
/* ------------------------------------------------------------------ */

/**
 * @brief Je soubor právě otevřený jako dočasný obraz některého disku karty?
 * @param path Cesta, relativní vůči cfg_dir.
 * @return true = ano (podle identity souboru, i pod jinou cestou).
 */
static bool is_temp_file(const char *path)
{
    char *resolved = sdlapp_paths_resolve_cfg(g_sdlapp->paths, path);
    st_FDC_FILEID id;
    fdc_fileid_init(&id, resolved);
    g_free(resolved);
    bool hit = false;
    for (int u = 0; u < GIDE_UNITS && !hit; u++)
        hit = g_gide.drive[u].temp && fdc_fileid_same(&g_gide.drive[u].img.id, &id);
    fdc_fileid_clear(&id);
    return hit;
}

en_GIDE_IMG_RESULT gide_drive_insert(int unit, const char *path)
{
    if (!unit_ok(unit) || !path || !path[0])
        return GIDE_IMG_ERR_OPEN;
    if (is_temp_file(path))
        return GIDE_IMG_ERR_IN_USE; /* zavření dočasného obrazu by soubor smazalo a v INI by zůstala jeho cesta */
    st_GIDE_DRIVE *drv = &g_gide.drive[unit];
    st_GIDE_IMAGE img;
    en_GIDE_IMG_RESULT r = open_image(unit, path, drv->want_readonly != 0, &img);
    if (r != GIDE_IMG_OK)
        return r;
    char *copy = g_strdup(path); /* path smí být drv->filepath */
    g_free(drv->filepath);       /* i řetězec od cfgfile (malloc), viz ide8_drive_insert_image() */
    drv->filepath = copy;
    drv->open_result = GIDE_IMG_OK;
    close_image(unit);           /* i u karty, kterou odpojil snapshot s otevřenými obrazy */
    if (!g_gide.connected) {
        gide_image_close(&img);
        return GIDE_IMG_OK;
    }
    drv->img = img; /* přesun vlastnictví, img se dál nepoužije */
    power_cycle(unit);
    return GIDE_IMG_OK;
}

/**
 * @brief Patří soubor uživateli karty: cesta z INI nebo otevřený obraz některého disku?
 * @param path Cesta, relativní vůči cfg_dir.
 * @return true = ano (podle identity souboru, i pod jinou cestou).
 */
static bool is_card_file(const char *path)
{
    char *resolved = sdlapp_paths_resolve_cfg(g_sdlapp->paths, path);
    st_FDC_FILEID id;
    fdc_fileid_init(&id, resolved);
    g_free(resolved);
    bool hit = false;
    for (int u = 0; u < GIDE_UNITS && !hit; u++) {
        const st_GIDE_DRIVE *drv = &g_gide.drive[u];
        hit = fdc_fileid_same(&drv->img.id, &id);
        if (hit || !drv->filepath || !drv->filepath[0])
            continue;
        char *ini = sdlapp_paths_resolve_cfg(g_sdlapp->paths, drv->filepath);
        st_FDC_FILEID ini_id;
        fdc_fileid_init(&ini_id, ini);
        hit = fdc_fileid_same(&ini_id, &id);
        fdc_fileid_clear(&ini_id);
        g_free(ini);
    }
    fdc_fileid_clear(&id);
    return hit;
}

en_GIDE_IMG_RESULT gide_drive_open_temp(int unit, const char *path, bool readonly)
{
    if (!unit_ok(unit) || !path || !path[0])
        return GIDE_IMG_ERR_OPEN;
    st_GIDE_DRIVE *drv = &g_gide.drive[unit];
    const bool refuse = is_card_file(path);
    close_image(unit);
    drv->open_result = GIDE_IMG_OK;
    en_GIDE_IMG_RESULT r = refuse ? GIDE_IMG_ERR_IN_USE : open_image(unit, path, readonly, &drv->img);
    drv->temp = (r == GIDE_IMG_OK);
    power_cycle(unit);
    return r;
}

void gide_drive_close(int unit)
{
    if (!unit_ok(unit) || !g_gide.drive[unit].img.fp)
        return;
    close_image(unit);
    power_cycle(unit);
}

void gide_drive_eject(int unit)
{
    if (!unit_ok(unit))
        return;
    gide_drive_close(unit);
    g_free(g_gide.drive[unit].filepath);
    g_gide.drive[unit].filepath = g_strdup("");
    g_gide.drive[unit].open_result = GIDE_IMG_OK;
}

en_GIDE_IMG_RESULT gide_drive_reopen(int unit)
{
    if (!unit_ok(unit))
        return GIDE_IMG_ERR_OPEN;
    st_GIDE_DRIVE *drv = &g_gide.drive[unit];
    en_GIDE_IMG_RESULT r = gide_drive_insert(unit, drv->filepath);
    if (r != GIDE_IMG_OK && !drv->img.fp && drv->filepath && drv->filepath[0])
        drv->open_result = r;
    return r;
}

en_GIDE_IMG_RESULT gide_drive_set_readonly(int unit, bool on)
{
    if (!unit_ok(unit))
        return GIDE_IMG_ERR_OPEN;
    st_GIDE_DRIVE *drv = &g_gide.drive[unit];
    if (!on)
        gide_drive_set_replay_protect(unit, false);
    if ((drv->want_readonly != 0) == on)
        return GIDE_IMG_OK;
    drv->want_readonly = on;
    if (!drv->img.fp || drv->temp)
        return GIDE_IMG_OK;
    char *path = g_strdup(drv->img.path);
    const bool protect = drv->replay_protect;
    close_image(unit);
    en_GIDE_IMG_RESULT r = open_image(unit, path, on, &drv->img);
    drv->open_result = r;
    drv->replay_protect = protect && r == GIDE_IMG_OK;
    g_free(path);
    power_cycle(unit);
    return r;
}

bool gide_drive_is_readonly(int unit)
{
    return unit_ok(unit) && (g_gide.drive[unit].img.readonly || g_gide.drive[unit].replay_protect);
}

void gide_drive_set_replay_protect(int unit, bool on)
{
    if (!unit_ok(unit))
        return;
    st_GIDE_DRIVE *drv = &g_gide.drive[unit];
    if (on && !drv->img.fp)
        return;
    drv->replay_protect = on;
    g_gide.card.ata.unit[unit].readonly = gide_drive_is_readonly(unit);
}

const char *gide_drive_open_path(int unit)
{
    return unit_ok(unit) ? g_gide.drive[unit].img.path : NULL;
}

uint64_t gide_drive_image_size(int unit)
{
    return unit_ok(unit) ? (uint64_t)g_gide.drive[unit].img.sectors * GIDE_SECTOR_SIZE : 0;
}

int gide_drive_read_image(int unit, int (*cb)(const uint8_t *d, size_t n, void *user), void *user)
{
    enum { CHUNK_SECTORS = 512 };
    if (!unit_ok(unit) || !g_gide.drive[unit].img.fp)
        return -1;
    st_GIDE_IMAGE *img = &g_gide.drive[unit].img;
    uint8_t *buf = g_malloc(CHUNK_SECTORS * GIDE_SECTOR_SIZE);
    int rc = 0;
    for (uint32_t lba = 0; lba < img->sectors && rc == 0; lba += CHUNK_SECTORS) {
        uint32_t n = MIN(img->sectors - lba, (uint32_t)CHUNK_SECTORS);
        if (gide_image_read_sectors(img, lba, n, buf) != 0 || cb(buf, (size_t)n * GIDE_SECTOR_SIZE, user) != 0)
            rc = -1;
    }
    g_free(buf);
    return rc;
}

const char *gide_file_writer(const st_FDC_FILEID *id)
{
    for (int u = 0; u < GIDE_UNITS; u++) {
        const st_GIDE_IMAGE *img = &g_gide.drive[u].img;
        if (img->fp && !img->readonly && fdc_fileid_same(&img->id, id))
            return "GIDE hard disk";
    }
    return NULL;
}
