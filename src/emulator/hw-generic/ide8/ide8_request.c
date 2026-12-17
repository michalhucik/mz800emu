/**
 * @file ide8_request.c
 * @brief Zásahy GUI do IDE8 přes emu vlákno (kontrakt v ide8_request.h).
 *
 * Argumenty zásahu (st_DEVICE_REQ_ARGS): i[0] = mechanika, i[1] = připojit,
 * str = cesta obrazu.
 */

#include <stdlib.h>

#include <glib.h>

#include "ide8.h"
#include "ide8_request.h"
#include "device_request.h"
#include "baseui/baseui.h"
#include "i18n.h"


/** @brief Ohlásí uživateli obraz, který nejde otevřít; vrací -1 (výsledek zásahu). */
static int ide8_request_open_failed(int drive_id, const char *path)
{
    baseui_show_message_tr(1, N_("IDE8 HDD%d: the disk image '%s' cannot be opened. The disk stays disconnected."), drive_id, path);
    return -1;
}


/** @brief Zásah: připojení (i[0] mechanika, i[1] 0/1). Vrací -1, když obraz nejde otevřít. */
static int ide8_request_exec_set_connected(const st_DEVICE_REQ_ARGS *a)
{
    const en_IDE8_STATE want = a->i[1] ? IDE8_STATE_CONNECTED : IDE8_STATE_DISCONNECTED;
    ide8_drive_set_connected((en_IDE8_DRIVE)a->i[0], want);
    const st_IDE8_DRIVE *drive = &g_ide8.drive[a->i[0]];
    return (drive->connected == want) ? 0 : ide8_request_open_failed(a->i[0], drive->filepath);
}


uint32_t ide8_request_set_connected(int drive_id, int connected)
{
    if (drive_id != IDE8_DRIVE_MASTER && drive_id != IDE8_DRIVE_SLAVE) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = drive_id;
    a.i[1] = connected ? 1 : 0;
    return device_request_submit("ide8_set_connected", ide8_request_exec_set_connected, &a);
}


/** @brief Zásah: zrušení ochrany po přehrání záznamu (i[0] mechanika). */
static int ide8_request_exec_end_replay_protect(const st_DEVICE_REQ_ARGS *a)
{
    ide8_drive_set_replay_protect(&g_ide8.drive[a->i[0]], false);
    return 0;
}


uint32_t ide8_request_end_replay_protect(int drive_id)
{
    if (drive_id != IDE8_DRIVE_MASTER && drive_id != IDE8_DRIVE_SLAVE) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = drive_id;
    return device_request_submit("ide8_end_replay_protect", ide8_request_exec_end_replay_protect, &a);
}


/** @brief Zásah: nový obraz (i[0] mechanika, str cesta). */
static int ide8_request_exec_set_image(const st_DEVICE_REQ_ARGS *a)
{
    if (EXIT_SUCCESS == ide8_drive_insert_image(&g_ide8.drive[a->i[0]], a->str)) return 0;
    return ide8_request_open_failed(a->i[0], a->str);
}


uint32_t ide8_request_set_image(int drive_id, const char *path)
{
    if (drive_id != IDE8_DRIVE_MASTER && drive_id != IDE8_DRIVE_SLAVE) return 0;
    if (!path || !path[0]) return 0;
    st_DEVICE_REQ_ARGS a;
    if (!device_request_args_set_str(&a, path)) return 0; /* delší cestu neořezávat */
    a.i[0] = drive_id;
    return device_request_submit("ide8_set_image", ide8_request_exec_set_image, &a);
}
