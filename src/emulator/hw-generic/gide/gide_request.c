/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_request.c
 * @brief Zásahy GUI do karty GIDE přes emu vlákno (kontrakt v gide_request.h).
 *
 * Argumenty zásahu (st_DEVICE_REQ_ARGS): i[0] = disk, příznak připojení nebo základna,
 * i[1] = Read-only nebo velikost, i[2] = přepis souboru, str = cesta.
 */

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include <stdbool.h>
#include <glib.h>

#include "mzarch/mzarch_config.h"
#include "gide_request.h"

#if CFG_HWEXT_HAVE_GIDE

#include "baseui/baseui.h"
#include "device_request.h"
#include "i18n.h"
#include "snapshot/snapshot_config.h"
#include "gide.h"


/**
 * @brief Ohlásí uživateli obraz, který nejde použít.
 * @param unit Disk.
 * @param path Cesta k obrazu.
 * @param r    Důvod; GIDE_IMG_OK neohlásí nic.
 * @return @p r.
 */
static en_GIDE_IMG_RESULT report(int unit, const char *path, en_GIDE_IMG_RESULT r)
{
    if (r != GIDE_IMG_OK)
        baseui_show_message_tr(1, N_("GIDE HDD%d: the disk image '%s' cannot be used: %s"), unit, path,
                               baseui_translate(gide_image_result_text(r)));
    return r;
}

/** @brief Je číslo disku platné? */
static bool unit_ok(int unit)
{
    return unit >= 0 && unit < GIDE_UNITS;
}

/**
 * @brief Zařadí zásah bez cesty.
 * @param name Jméno zásahu (literál).
 * @param fn   Funkce zásahu.
 * @param i0   Argument i[0].
 * @param i1   Argument i[1].
 * @return Pořadové číslo zásahu.
 */
static uint32_t submit(const char *name, device_request_fn_t fn, int i0, int i1)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = i0;
    a.i[1] = i1;
    return device_request_submit(name, fn, &a);
}


/** @brief Zásah: připojení karty (i[0] 0/1). */
static int exec_set_connected(const st_DEVICE_REQ_ARGS *a)
{
    const bool was_connected = (g_gide.connected != 0);
    gide_set_connected(a->i[0] != 0);
    snapshot_config_unpin("GIDE", "connected");
    en_GIDE_IMG_RESULT first = GIDE_IMG_OK;
    if (was_connected)
        return first; /* odpojení, nebo beze změny: žádný obraz se neotvíral */
    for (int u = 0; u < GIDE_UNITS; u++) {
        const en_GIDE_IMG_RESULT r = report(u, g_gide.drive[u].filepath, g_gide.drive[u].open_result);
        if (first == GIDE_IMG_OK)
            first = r;
    }
    return first;
}

uint32_t gide_request_set_connected(int on)
{
    return submit("gide_set_connected", exec_set_connected, on ? 1 : 0, 0);
}


/** @brief Zásah: základna portů (i[0]). */
static int exec_set_base(const st_DEVICE_REQ_ARGS *a)
{
    const int rc = gide_set_base((unsigned)a->i[0]);
    snapshot_config_unpin("GIDE", "base");
    return rc;
}

uint32_t gide_request_set_base(unsigned base)
{
    return gide_base_is_allowed(base) ? submit("gide_set_base", exec_set_base, (int)base, 0) : 0;
}


/** @brief Zásah: vložení obrazu (i[0] disk, str cesta). */
static int exec_insert(const st_DEVICE_REQ_ARGS *a)
{
    return report(a->i[0], a->str, gide_drive_insert(a->i[0], a->str));
}

uint32_t gide_request_insert(int unit, const char *path)
{
    st_DEVICE_REQ_ARGS a;
    if (!unit_ok(unit) || !path || !path[0] || !device_request_args_set_str(&a, path))
        return 0;
    a.i[0] = unit;
    return device_request_submit("gide_insert", exec_insert, &a);
}


/** @brief Zásah: nové připojení disku podle INI (i[0] disk). */
static int exec_reopen(const st_DEVICE_REQ_ARGS *a)
{
    const en_GIDE_IMG_RESULT r = gide_drive_reopen(a->i[0]);
    return report(a->i[0], g_gide.drive[a->i[0]].filepath, r);
}

uint32_t gide_request_reopen(int unit)
{
    return unit_ok(unit) ? submit("gide_reopen", exec_reopen, unit, 0) : 0;
}


/** @brief Zásah: vysunutí disku (i[0] disk). */
static int exec_eject(const st_DEVICE_REQ_ARGS *a)
{
    gide_drive_eject(a->i[0]);
    return 0;
}

uint32_t gide_request_eject(int unit)
{
    return unit_ok(unit) ? submit("gide_eject", exec_eject, unit, 0) : 0;
}


/** @brief Zásah: volba Read-only (i[0] disk, i[1] 0/1). */
static int exec_set_readonly(const st_DEVICE_REQ_ARGS *a)
{
    const en_GIDE_IMG_RESULT r = gide_drive_set_readonly(a->i[0], a->i[1] != 0);
    return report(a->i[0], g_gide.drive[a->i[0]].filepath, r);
}

uint32_t gide_request_set_readonly(int unit, int on)
{
    return unit_ok(unit) ? submit("gide_set_readonly", exec_set_readonly, unit, on ? 1 : 0) : 0;
}


/** @brief Zásah: založení obrazu (i[0] disk, i[1] velikost v MiB, i[2] přepis, str cesta) a vložení. */
static int exec_create(const st_DEVICE_REQ_ARGS *a)
{
    char *resolved = sdlapp_paths_resolve_cfg(g_sdlapp->paths, a->str); /* vložení rozřeší cestu stejně */
    en_GIDE_IMG_RESULT r = gide_image_create(resolved, (unsigned)a->i[1], a->i[2] != 0);
    g_free(resolved);
    if (r == GIDE_IMG_ERR_EXISTS)
        return r; /* na přepis se zeptá menu */
    if (r == GIDE_IMG_OK)
        r = gide_drive_insert(a->i[0], a->str);
    return report(a->i[0], a->str, r);
}

uint32_t gide_request_create(int unit, const char *path, unsigned mib, int overwrite)
{
    st_DEVICE_REQ_ARGS a;
    if (!unit_ok(unit) || (mib != 8 && mib != 32 && mib != 128) || !path || !path[0] ||
        !device_request_args_set_str(&a, path))
        return 0;
    a.i[0] = unit;
    a.i[1] = (int)mib;
    a.i[2] = overwrite ? 1 : 0;
    return device_request_submit(GIDE_REQUEST_CREATE_NAME, exec_create, &a);
}

#endif /* CFG_HWEXT_HAVE_GIDE */
