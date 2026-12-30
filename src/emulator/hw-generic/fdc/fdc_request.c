/**
 * @file fdc_request.c
 * @brief Zásahy GUI do FDC přes emu vlákno (kontrakt v fdc_request.h).
 *
 * Argumenty zásahu (st_DEVICE_REQ_ARGS): i[0] = index řadiče, i[1] =
 * mechanika, i[2] = hodnota volby, i[3] = příznak (save_first), str =
 * cesta nebo režim úložiště.
 *
 * Stejný obraz ve více mechanikách (fdc.h): zásah vložení ohlásí oknem
 * se zprávou, že obraz dostal ochranu kvůli sdílení; zásah read-only
 * odmítne sundání ochrany, dokud soubor drží jiná mechanika se zápisem.
 * Texty zpráv jsou anglické msgid označené N_(), překládá je až
 * baseui_show_message_tr() (jádro samo nepřekládá).
 *
 * Vysunutí a výměna obrazu nejdřív uloží změny dosavadního obrazu
 * (fdc_drive_save_before_release()); když to nejde, zásah se odmítne,
 * obraz i změny zůstanou a GUI ukáže dialog s volbou "... without saving"
 * (device_request_refuse_unsaved(); zopakování s výslovným zahozením
 * device_request_submit_discard(), media_unsaved.h).
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "fdc.h"
#include "fdc_request.h"
#include "device_request.h"
#include "baseui/baseui.h"
#include "i18n.h"


/**
 * @brief Ověří index řadiče a mechaniky.
 * @param fdc_index Index řadiče.
 * @param drive_id  Mechanika.
 * @return true = obojí v rozsahu.
 */
static bool fdc_request_valid(unsigned fdc_index, unsigned drive_id)
{
    return fdc_index < FDC_INSTANCE_COUNT && drive_id < FDC_NUM_DRIVES;
}


/**
 * @brief Remount nasazeného obrazu (nová volba úložiště).
 * @param fdc      Řadič.
 * @param drive_id Mechanika.
 * @pre Emu vlákno (zásah).
 */
static void fdc_request_remount(st_FDC *fdc, unsigned drive_id)
{
    if (!FDC_TEST_DRIVE_ID_MOUNTED(fdc, drive_id)) return;
    fdc_drive_reopen(fdc, drive_id);
}


/**
 * @brief Odmítne vysunutí nebo výměnu obrazu kvůli změnám, které nejde uložit.
 *
 * Bez okna se zprávou: GUI ukáže dialog s volbou "... without saving"
 * (device_request_refuse_unsaved()), důvod selhání zapsalo uložení.
 * @param fdc      Řadič.
 * @param drive_id Mechanika.
 * @param action   Vysunutí nebo výměna.
 * @return -1 (výsledek zásahu).
 */
static int fdc_request_refuse_unsaved(const st_FDC *fdc, unsigned drive_id, en_MEDIA_UNSAVED_ACTION action)
{
    fprintf(stderr, "fdc: FDD %d keeps its image: its changes could not be saved\n",
            FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id));
    device_request_refuse_unsaved(action);
    return -1;
}


/**
 * @brief Zásah: mount DSK (i[0] řadič, i[1] mechanika, str cesta).
 *
 * Když soubor už drží jiná mechanika, obraz se vloží s ochranou kvůli
 * sdílení a uživatel dostane zprávu (návratová hodnota zůstává 0).
 *
 * Výměna vloženého obrazu má dvě fáze: nejdřív se ověří, že nový soubor
 * jde otevřít (fdc_drive_check_replace(); jinak zpráva a mechanika drží
 * dosavadní obraz), a uloží se změny dosavadního obrazu
 * (fdc_drive_save_before_release(); jinak odmítnutí s dialogem "Replace
 * without saving", obraz i změny zůstanou). Teprve pak se obraz vymění.
 * Dřív (i 2.0.7) se dosavadní obraz zavřel vždy: změny, které nešlo uložit,
 * se ztratily, a když nový obraz nešel otevřít, zůstala mechanika prázdná.
 *
 * @return 0 = zásah proběhl (i když se obraz do prázdné mechaniky nebo
 *         neplatný DSK nepodařilo vložit, jako dřív); -1 = odpojený řadič,
 *         příliš dlouhá cesta, nový obraz nejde otevřít nebo změny
 *         dosavadního nejde uložit.
 */
static int fdc_request_exec_mount(const st_DEVICE_REQ_ARGS *a)
{
    st_FDC *fdc = &g_fdc[a->i[0]];
    unsigned drive_id = (unsigned)a->i[1];

    if (fdc->connected != FDC_CONNECTED) {
        baseui_show_message(0, "Can't mount DSK image into FDC%u FD%u, because the FD controller is not connected.",
                            fdc->index, drive_id);
        return -1;
    }
    if (strlen(a->str) >= sizeof(fdc->drive[drive_id].filename)) {
        baseui_show_message(0, "Sorry, filepath is too big (%d).", (int)strlen(a->str));
        return -1;
    }
    if (fdc_drive_check_replace(fdc, drive_id, a->str) != 0) {
        baseui_show_message_tr(1, N_("The image file %s cannot be opened. The drive keeps its disk."), a->str);
        return -1;
    }
    if (!fdc_drive_save_before_release(fdc, drive_id))
        return fdc_request_refuse_unsaved(fdc, drive_id, MEDIA_UNSAVED_ACTION_REPLACE);
    char *path = g_strdup(a->str);
    fdc_mount_dskfile(fdc, drive_id, path);
    g_free(path);
    int other = fdc_drive_take_share_notice(fdc, drive_id);
    if (other == FDC_SHARE_OTHER_MEDIUM) {
        baseui_show_message_tr(0, N_("Another medium already writes to this image file. It was inserted write-protected here to keep the image file safe."));
    } else if (other >= 0) {
        baseui_show_message_tr(0, N_("The image is already inserted in FDD %d. It was inserted write-protected here to keep the image file safe."),
                               other);
    }
    return 0;
}


uint32_t fdc_request_mount(unsigned fdc_index, unsigned drive_id, const char *path)
{
    if (!fdc_request_valid(fdc_index, drive_id) || !path || !path[0]) return 0;
    st_DEVICE_REQ_ARGS a;
    if (!device_request_args_set_str(&a, path)) return 0; /* delší cestu neořezávat */
    a.i[0] = (int)fdc_index;
    a.i[1] = (int)drive_id;
    return device_request_submit("fdc_mount", fdc_request_exec_mount, &a);
}


/**
 * @brief Zásah: umount (i[0] řadič, i[1] mechanika).
 *
 * Změny se nejdřív uloží (fdc_drive_save_before_release()); když to nejde,
 * vysunutí se odmítne s dialogem "Eject without saving" a obraz i změny
 * zůstanou. Dřív (i 2.0.7) se změny, které nešlo uložit, při vysunutí ztratily.
 * @return 0 = vysunuto; -1 = změny nejde uložit, nic se nezměnilo.
 */
static int fdc_request_exec_umount(const st_DEVICE_REQ_ARGS *a)
{
    st_FDC *fdc = &g_fdc[a->i[0]];
    unsigned drive_id = (unsigned)a->i[1];
    if (!fdc_drive_save_before_release(fdc, drive_id))
        return fdc_request_refuse_unsaved(fdc, drive_id, MEDIA_UNSAVED_ACTION_EJECT);
    fdc_umount(fdc, drive_id);
    return 0;
}


uint32_t fdc_request_umount(unsigned fdc_index, unsigned drive_id)
{
    if (!fdc_request_valid(fdc_index, drive_id)) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = (int)fdc_index;
    a.i[1] = (int)drive_id;
    return device_request_submit("fdc_umount", fdc_request_exec_umount, &a);
}


/**
 * @brief Zásah: read-only (i[0] řadič, i[1] mechanika, i[2] hodnota).
 *
 * Volá fdc_drive_set_write_protect(). Sundání ochrany odmítnuté kvůli jiné
 * mechanice se zápisem na tentýž soubor nebo jinému médiu, které do souboru
 * zapisuje (E25b H3), nic nezmění a ohlásí se zprávou. Zprávou se ohlásí
 * i jméno, které neoznačuje soubor načteného obrazu (E26b R3), neúspěšné
 * nové otevření (E26b R4, E26c S1) a neúspěšné uložení předem (E26c).
 *
 * @return 0 = provedeno; -1 = odmítnuto.
 */
static int fdc_request_exec_set_readonly(const st_DEVICE_REQ_ARGS *a)
{
    st_FDC *fdc = &g_fdc[a->i[0]];
    unsigned drive_id = (unsigned)a->i[1];
    int blocker = -1;
    int rc = fdc_drive_set_write_protect(fdc, drive_id, a->i[2] ? 1 : 0, &blocker);
    if (rc == -1) {
        baseui_show_message_tr(1, N_("The image is also inserted in FDD %d, which may write to it."), blocker);
    } else if (rc == -3) {
        baseui_show_message_tr(1, N_("Another medium writes to this image file, so it stays write-protected."));
    } else if (rc == -4) {
        baseui_show_message_tr(1, N_("The drive now refers to a different image file than the one it was loaded from. Re-insert the image to continue."));
    } else if (rc == -5) {
        baseui_show_message_tr(1, N_("The image file cannot be opened again."));
    } else if (rc == -6) {
        baseui_show_message_tr(1, N_("The image could not be saved, so the write protection was not changed."));
    } else if (rc == -7) {
        baseui_show_message_tr(1, N_("The image file cannot be opened for writing, so the drive stays write-protected."));
    }
    return (rc == 0) ? 0 : -1;
}


uint32_t fdc_request_set_readonly(unsigned fdc_index, unsigned drive_id, int readonly)
{
    if (!fdc_request_valid(fdc_index, drive_id)) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = (int)fdc_index;
    a.i[1] = (int)drive_id;
    a.i[2] = readonly ? 1 : 0;
    return device_request_submit("fdc_set_readonly", fdc_request_exec_set_readonly, &a);
}


/**
 * @brief Zásah: režim úložiště (i[0] řadič, i[1] mechanika, i[3] save_first, str režim).
 *
 * Se `save_first` se kopie se změnami nejdřív uloží
 * (fdc_drive_force_save_to_file()). Když uložení selže nebo se odmítne
 * (soubor zapisuje jiná mechanika nebo jiné médium, E26 N15), režim se
 * nepřepne, INI se nezmění a kopie v paměti zůstane (invariant 4).
 * Bez `save_first` se kopie CACHED se změnami uloží také předem (zavření
 * při přepnutí by ji ukládalo a chybu jen ohlásilo); když to nejde, režim
 * se nepřepne (E27). Kopie DISCARD se bez `save_first` zahodí.
 * @return 0 = přepnuto, -1 = uložení selhalo, nic se nezměnilo.
 */
static int fdc_request_exec_set_storage_mode(const st_DEVICE_REQ_ARGS *a)
{
    st_FDC *fdc = &g_fdc[a->i[0]];
    unsigned drive_id = (unsigned)a->i[1];
    if (a->i[3] && fdc_drive_has_ram_changes(fdc, drive_id) && !fdc_drive_force_save_to_file(fdc, drive_id))
        return -1;
    /* Bez "Save": nové vložení mechaniku zavře a zavření kopii CACHED
     * ukládá; selhání by tam jen ohlásilo a změny zahodilo. Uloží se proto
     * předem a při neúspěchu se režim nezmění (E27, pravidlo dvou fází).
     * DISCARD ("Discard and switch") a DIRECT neukládají nic. */
    if (!a->i[3] && !fdc_sync_drive(fdc, drive_id)) {
        baseui_show_message_tr(1, N_("The image could not be saved, so the storage mode was not changed."));
        return -1;
    }
    fdc_cfg_set_storage_mode(fdc, drive_id, a->str);
    fdc_request_remount(fdc, drive_id);
    return 0;
}


uint32_t fdc_request_set_storage_mode(unsigned fdc_index, unsigned drive_id,
                                      const char *mode, bool save_first)
{
    if (!fdc_request_valid(fdc_index, drive_id) || !mode) return 0;
    if (strcmp(mode, "cached") != 0 && strcmp(mode, "direct") != 0 && strcmp(mode, "discard") != 0)
        return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, mode);
    a.i[0] = (int)fdc_index;
    a.i[1] = (int)drive_id;
    a.i[3] = save_first ? 1 : 0;
    return device_request_submit("fdc_set_storage_mode", fdc_request_exec_set_storage_mode, &a);
}


/** @brief Zásah: sync (i[0] řadič, i[1] mechanika). */
static int fdc_request_exec_sync(const st_DEVICE_REQ_ARGS *a)
{
    return fdc_sync_drive(&g_fdc[a->i[0]], (unsigned)a->i[1]) ? 0 : -1;
}


uint32_t fdc_request_sync(unsigned fdc_index, unsigned drive_id)
{
    if (!fdc_request_valid(fdc_index, drive_id)) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = (int)fdc_index;
    a.i[1] = (int)drive_id;
    return device_request_submit("fdc_sync", fdc_request_exec_sync, &a);
}


/** @brief Zásah: HD Patch (i[0] řadič, i[2] hodnota). */
static int fdc_request_exec_set_hd_patch(const st_DEVICE_REQ_ARGS *a)
{
    g_fdc[a->i[0]].hd_patch = a->i[2] ? 1 : 0;
    return 0;
}


uint32_t fdc_request_set_hd_patch(unsigned fdc_index, int enabled)
{
    if (!fdc_request_valid(fdc_index, 0)) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = (int)fdc_index;
    a.i[2] = enabled ? 1 : 0;
    return device_request_submit("fdc_set_hd_patch", fdc_request_exec_set_hd_patch, &a);
}


/** @brief Zásah: BUS translation (i[0] řadič, i[2] hodnota). */
static int fdc_request_exec_set_bus_xlate(const st_DEVICE_REQ_ARGS *a)
{
    g_fdc[a->i[0]].bus_xlate = (en_FDC_BUS_XLATE)a->i[2];
    return 0;
}


uint32_t fdc_request_set_bus_xlate(unsigned fdc_index, en_FDC_BUS_XLATE xlate)
{
    if (!fdc_request_valid(fdc_index, 0)) return 0;
    if (xlate != FDC_BUS_XLATE_INVERT && xlate != FDC_BUS_XLATE_PASSTHROUGH) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = (int)fdc_index;
    a.i[2] = (int)xlate;
    return device_request_submit("fdc_set_bus_xlate", fdc_request_exec_set_bus_xlate, &a);
}


static int fdc_request_exec_set_sfd800(const st_DEVICE_REQ_ARGS *a)
{
    if (fdc_set_sfd800(a->i[0])) return 0;
    device_request_refuse_unsaved(MEDIA_UNSAVED_ACTION_CHANGE);
    return -1;
}

uint32_t fdc_request_set_sfd800(int enabled)
{
    st_DEVICE_REQ_ARGS a = {0};
    a.i[0] = enabled;
    return device_request_submit("fdc_set_sfd800", fdc_request_exec_set_sfd800, &a);
}

static int fdc_request_exec_set_tolerate_invalid_dsk(const st_DEVICE_REQ_ARGS *a)
{
    fdc_set_tolerate_invalid_dsk(a->i[0]);
    return 0;
}

uint32_t fdc_request_set_tolerate_invalid_dsk(int enabled)
{
    st_DEVICE_REQ_ARGS a = {0};
    a.i[0] = enabled;
    return device_request_submit("fdc_set_tolerate_invalid_dsk", fdc_request_exec_set_tolerate_invalid_dsk, &a);
}

/** @brief Zásah: připojení řadiče (i[0] řadič, i[2] hodnota). */
static int fdc_request_exec_set_connected(const st_DEVICE_REQ_ARGS *a)
{
    st_FDC *fdc = &g_fdc[a->i[0]];
    if (!a->i[2] && fdc->connected && fdc->wd279x.wd1773) {
        for (unsigned i = 0; i < FDC_NUM_DRIVES; ++i)
            if (!fdc_drive_save_before_release(fdc, i))
                return fdc_request_refuse_unsaved(fdc, i, MEDIA_UNSAVED_ACTION_EJECT);
        wd279x_reset(&fdc->wd279x);
    }
    fdc->connected = a->i[2] ? FDC_CONNECTED : FDC_DISCONNECTED;
    return 0;
}


uint32_t fdc_request_set_connected(unsigned fdc_index, int connected)
{
    if (!fdc_request_valid(fdc_index, 0)) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = (int)fdc_index;
    a.i[2] = connected ? 1 : 0;
    return device_request_submit("fdc_set_connected", fdc_request_exec_set_connected, &a);
}
