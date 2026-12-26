/**
 * @file open_files_ui.cpp
 * @brief Otevření souborů v GUI: implementace open_files_ui.h.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include "open_files_ui.h"

#include <string>
#include <vector>
#include <glib.h>

#include "libs/imgui/imgui.h"
#include "i18n.h"
#include "app/open_files.h"
#include "ui-imgui/imgui_modal.h"
#include "ui-imgui/cmt/cmt_window.h"
#include "ui-imgui/cmt/imgui_cmt.h"
#include "ui-imgui/devices/media_exit_dialog.h"
#include "ui-imgui/devices/media_unsaved_dialog.h"
#include "ui-imgui/message/message_window.h"

extern "C" {
#include "mzarch/mzarch_config.h"
#include "mzarch/mzarch_request.h"
#include "device_request.h"
#if CFG_HWEXT_HAVE_FDC
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/fdc/fdc_request.h"
#endif
#if CFG_HWEXT_HAVE_QDISK
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/qdisk/qdisk_request.h"
#endif
}


/**
 * @brief Ukáže, proč se soubor neotevřel.
 * @param format Přeložený text s jedním %s. @param path Soubor.
 */
static void open_files_error(const char *format, const char *path)
{
    char *text = g_strdup_printf(format, path);
    imgui_message_create(MESSAGE_TYPE_ERROR, text);
    g_free(text);
}


/**
 * @brief Vloží disketu do mechaniky FDC0.
 * @param path Obraz. @param drive Mechanika od 0 (>= OPEN_FILES_DRIVES = žádná nezbyla).
 */
static void open_files_floppy(const char *path, int drive)
{
#if CFG_HWEXT_HAVE_FDC
    device_state_lock();
    const bool connected = (g_fdc[FDC0].connected == FDC_CONNECTED);
    device_state_unlock();
    if (!connected)
        open_files_error(_("The disk image %s was not inserted: FD controller FDC0 is not connected."), path);
    else if (drive >= OPEN_FILES_DRIVES)
        open_files_error(_("The disk image %s was not inserted: there are only 4 floppy drives."), path);
    else if (!fdc_request_mount(FDC0, (unsigned)drive, path))
        open_files_error(_("The file path is too long: %s"), path);
#else
    (void)drive;
    open_files_error(_("The disk image %s was not inserted: this computer has no floppy disk controller."), path);
#endif
}


/**
 * @brief Vloží obraz Quick Disku; mechaniku, která obraz nepoužívá, nejdřív přepne na MZ-1F11.
 *
 * Přepnutí je samostatný zásah (může skončit dotazem na neuložené změny),
 * proto se krok vrátí do fronty a disk se vloží až po něm. Mechaniku, kterou
 * řídí karta Unicard, neodebírá.
 *
 * @param step Krok. @return true = krok se vrací do fronty.
 */
static bool open_files_quick_disk(st_OPEN_FILES_STEP *step)
{
    const char *path = (const char *)g_ptr_array_index(step->paths, 0);
#if CFG_HWEXT_HAVE_QDISK
    device_state_lock();
    const bool connected = QDISK_TEST_CONNECTED;
    const bool image = connected && QDISK_TEST_TYPE_IMAGE;
    const bool unicard = connected && QDISK_TEST_TYPE_UNICARD;
    device_state_unlock();
    if (unicard) {
        open_files_error(_("The disk image %s was not inserted: Quick Disk is controlled by Unicard."), path);
        return false;
    }
    if (!image && !step->qd_switched) {
        step->qd_switched = true;
        return qdisk_request_set_connection(QDISK_REQ_MZ1F11) != 0;
    }
    if (!image) return false; /* přepnutí odmítnuté: důvod už uživatel viděl */
    if (!qdisk_request_mount(path, 0)) open_files_error(_("The file path is too long: %s"), path);
#else
    open_files_error(_("The disk image %s was not inserted: this computer has no Quick Disk."), path);
#endif
    return false;
}


/**
 * @brief Provede jeden krok.
 * @param step Krok. @return true = krok se vrací do fronty (čeká na předchozí zásah nebo dotaz).
 */
static bool open_files_run(st_OPEN_FILES_STEP *step)
{
    const char *path = (const char *)g_ptr_array_index(step->paths, 0);
    for (guint i = 0; i < step->paths->len; i++) {
        const char *p = (const char *)g_ptr_array_index(step->paths, i);
        if (step->kind != OPEN_FILE_UNKNOWN && !g_file_test(p, G_FILE_TEST_IS_REGULAR)) {
            open_files_error(_("File not found: %s"), p);
            return false;
        }
    }
    switch (step->kind) {
        case OPEN_FILE_DSK:
            open_files_floppy(path, step->drive);
            return false;
        case OPEN_FILE_QD:
            return open_files_quick_disk(step);
        case OPEN_FILE_TAPE:
            return !imgui_cmt_tape_open_paths((const char *const *)step->paths->pdata, (int)step->paths->len);
        case OPEN_FILE_MZF:
            if (!mzarch_request_run_mzf(path)) open_files_error(_("The file path is too long: %s"), path);
            return false;
        case OPEN_FILE_SNAPSHOT:
            return !imgui_cmt_tape_open_file_action(IMGUI_CMT_TAPE_ACTION_SNAPSHOT_LOAD_FILE, path);
        case OPEN_FILE_REPLAY:
            return !imgui_cmt_tape_open_file_action(IMGUI_CMT_TAPE_ACTION_REPLAY_PLAY_FILE, path);
        case OPEN_FILE_UNKNOWN:
        default:
            open_files_error(_("The emulator cannot open this file: %s\n\n"
                               "Supported files: .dsk, .mzq, .qdf, .mzf, .tmz, .tzx, .mzt, .m12, .tap, .wav, .mzs and .mzr."), path);
            return false;
    }
}


void imgui_open_files(void)
{
    std::vector<std::string> dropped;
    if (imgui_cmt_window_os_drop_take_unclaimed(&dropped)) {
        std::vector<const char *> paths;
        for (const std::string &f : dropped) paths.push_back(f.c_str());
        open_files_push(paths.data(), (int)paths.size(), false);
    }
    /* soubory od systému bez okna (macOS: ikona programu, dvojklik) = jako z příkazové řádky */
    if (imgui_cmt_window_os_drop_take_system(&dropped)) {
        std::vector<const char *> paths;
        for (const std::string &f : dropped) paths.push_back(f.c_str());
        open_files_push(paths.data(), (int)paths.size(), true);
    }

    const bool quitting = imgui_media_exit_active();
    open_files_set_accept(!quitting);
    if (!open_files_pending() || quitting) return;
    if (!imgui_modal_can_open() || imgui_cmt_tape_flow_active() || imgui_media_unsaved_dialog_pending()) return;
    if (device_request_pending() > 0) return;

    st_OPEN_FILES_STEP *step = open_files_take();
    if (open_files_run(step)) open_files_put_back(step);
    else open_files_step_free(step);
}
