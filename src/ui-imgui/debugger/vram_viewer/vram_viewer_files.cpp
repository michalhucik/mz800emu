/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_files.cpp
 * @brief Soubory okna VRAM Viewer (viz vram_viewer_files.h).
 *
 * V testech (MZTEST_HEADLESS) se souborové dialogy neotevírají; jejich potvrzení nahrazují
 * vv_files_test_save() a vv_files_test_load().
 */

#include "mzarch/mzarch_config.h"

#if (MZARCH == 800) && (defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS))

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#ifndef MZTEST_HEADLESS
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#endif

extern "C" {
#include "emulator/display.h"
}
#include "emulator/debugger/png_encode.h"

#include "i18n.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_files.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Klíč souborového dialogu Save (v aplikaci jedinečný). */
#define VV_SAVE_FD_KEY "VramViewerSaveFch"
/** @brief Klíč souborového dialogu Load (v aplikaci jedinečný). */
#define VV_LOAD_FD_KEY "VramViewerLoadFch"
/** @brief Volba "obraz do PNG" v nabídce Save (0 až VV_PLANES_ALL jsou roviny). */
#define VV_SAVE_PNG 5
/** @brief Velikost jedné roviny v souboru. */
#define VV_PLANE_BYTES ((size_t)VRAM_SIM_PLANE_SIZE)

/** @brief Jména rovin. */
static const char *const k_names[4] = {"I", "II", "III", "IV"};

/**
 * @brief Stav souborů (jediné okno).
 *
 * Invariant: `save_data != NULL` právě když data čekají na souborový dialog Save (vlastní je tento soubor, g_free()).
 */
typedef struct st_VV_FILES {
    int save_req;        /**< volba nabídky Save k vyřízení, -1 = žádná */
    int load_req;        /**< cíl načtení k otevření dialogu, -1 = žádný */
    uint8_t *save_data;  /**< obsah ukládaného souboru */
    size_t save_len;     /**< délka `save_data` */
    int load_target;     /**< cíl načítaného souboru */
    int load_planes;     /**< počet rovin v `load_data` */
    uint8_t load_data[4 * VRAM_SIM_PLANE_SIZE + 1]; /**< načtený soubor; bajt navíc pozná delší soubor */
    bool confirm;        /**< dotaz před načtením je otevřený */
    bool error;          /**< modál chyby je otevřený */
    bool error_load;     /**< chyba patří načtení (titulek) */
} st_VV_FILES;

static st_VV_FILES s_f = {-1, -1, NULL, 0, 0, 0, {0}, false, false, false};
/** @brief Text dotazu a chyby. */
static std::string s_text;

/* ================================================================
 * Data
 * ================================================================ */

uint8_t *vv_files_rgba(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, const uint8_t *img)
{
    if (!snap->valid || l->w <= 0 || l->h <= 0) return NULL;
    static st_VRAM_VIEW_SNAP normal; /* kopie jen kvůli barvám; na zásobník je velká */
    normal = *snap;
    memcpy(normal.color_rgb, g_display_predef_colors, sizeof(normal.color_rgb));
    uint32_t rgb[16];
    vram_view_colors(&normal, o, rgb);

    const int h = l->h * l->y_aspect;
    uint8_t *rgba = (uint8_t *)g_malloc((size_t)l->w * (size_t)h * 4u);
    vram_view_rgba(l, img, rgb, 1, rgba);
    return rgba;
}

/** @brief Zahodí data čekající na dialog Save. */
static void vv_save_drop(void)
{
    g_free(s_f.save_data);
    s_f.save_data = NULL;
    s_f.save_len = 0;
}

/** @brief Otevře modál chyby: příčina, soubor a systémová chyba (0 = bez ní). */
static void vv_fail(bool load, const char *cause, const char *path, int err_no)
{
    s_text = cause;
    char line[1200];
    if (path) {
        snprintf(line, sizeof(line), _("File: %s"), path);
        s_text += std::string("\n\n") + line;
    }
    if (err_no) {
        snprintf(line, sizeof(line), _("System error: %s"), g_strerror(err_no));
        s_text += std::string("\n") + line;
    }
    s_f.error = true;
    s_f.error_load = load;
}

/** @brief Zapíše čekající data do souboru a ohlásí výsledek. */
static void vv_save_path(const char *path)
{
    if (!s_f.save_data) return;
    errno = 0;
    FILE *fp = g_fopen(path, "wb");
    if (!fp) {
        vv_fail(false, _("Cannot open the file for writing."), path, errno);
    } else {
        errno = 0;
        const bool written = fwrite(s_f.save_data, 1, s_f.save_len, fp) == s_f.save_len;
        const int e = errno;
        errno = 0;
        const bool closed = fclose(fp) == 0;
        if (!written) {
            vv_fail(false, _("Writing to the file failed; the file may be incomplete."), path, e);
        } else if (!closed) {
            vv_fail(false, _("Closing the file failed; the data may not be complete on the disk."), path, errno);
        } else {
            gchar *base = g_path_get_basename(path);
            char msg[256];
            snprintf(msg, sizeof(msg), _("Saved to %s"), base);
            g_free(base);
            vv_ok_message(msg);
        }
    }
    vv_save_drop();
}

/** @brief Přečte soubor pro cíl @p target; při správné velikosti otevře dotaz, jinak chybu. */
static void vv_load_path(const char *path, int target)
{
    errno = 0;
    FILE *fp = g_fopen(path, "rb");
    if (!fp) {
        vv_fail(true, _("Cannot open the file for reading."), path, errno);
        return;
    }
    errno = 0;
    const size_t n = fread(s_f.load_data, 1, sizeof(s_f.load_data), fp);
    const int e = errno;
    const bool bad = ferror(fp) != 0;
    fclose(fp);
    if (bad) {
        vv_fail(true, _("Reading the file failed."), path, e);
        return;
    }
    if (target == VV_PLANES_ALL ? (n != 2 * VV_PLANE_BYTES && n != 4 * VV_PLANE_BYTES) : n != VV_PLANE_BYTES) {
        vv_fail(true,
                target == VV_PLANES_ALL ? _("The file must have 32768 bytes (planes I to IV) or 16384 bytes (planes I and II).")
                                        : _("The file of one plane must have 8192 bytes."),
                path, 0);
        return;
    }
    if (n == 4 * VV_PLANE_BYTES && !vram_viewer_window_live_exvram()) {
        vv_fail(true, _("The file has planes III and IV, but the VRAM extension is not installed."), path, 0);
        return;
    }
    s_f.load_target = target;
    s_f.load_planes = (int)(n / VV_PLANE_BYTES);
    gchar *base = g_path_get_basename(path);
    char text[1600];
    if (target == VV_PLANES_ALL)
        snprintf(text, sizeof(text), _("The file %s replaces planes %s in the machine. There is no undo."), base,
                 s_f.load_planes == 4 ? "I, II, III, IV" : "I, II");
    else snprintf(text, sizeof(text), _("The file %s replaces plane %s in the machine. There is no undo."), base, k_names[target]);
    g_free(base);
    s_text = text;
    s_f.confirm = true;
}

/** @brief Připraví data volby nabídky Save (snímek a obraz tohoto okamžiku). */
static void vv_save_prepare(int what, const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, const uint8_t *img)
{
    vv_save_drop();
    if (what == VV_SAVE_PNG) {
        uint8_t *rgba = vv_files_rgba(snap, o, l, img);
        if (rgba) s_f.save_data = png_encode_rgba(rgba, (uint32_t)l->w, (uint32_t)(l->h * l->y_aspect), &s_f.save_len);
        g_free(rgba);
        if (!s_f.save_data) vv_fail(false, _("The PNG image could not be created."), NULL, 0);
        return;
    }
    const int first = what == VV_PLANES_ALL ? 0 : what;
    const int count = what == VV_PLANES_ALL ? (snap->has_exvram ? 4 : 2) : 1;
    s_f.save_len = (size_t)count * VV_PLANE_BYTES;
    s_f.save_data = (uint8_t *)g_malloc(s_f.save_len);
    for (int i = 0; i < count; i++) memcpy(s_f.save_data + (size_t)i * VV_PLANE_BYTES, snap->plane[first + i], VV_PLANE_BYTES);
}

/* ================================================================
 * Nabídky a dialogy
 * ================================================================ */

/** @brief Položka nabídky, zakázaná s bublinou důvodu @p why (NULL = povolená). */
static bool vv_item(const char *label, const char *why)
{
    ImGui::BeginDisabled(why != NULL);
    const bool hit = ImGui::Selectable(label);
    ImGui::EndDisabled();
    if (why && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui_tooltip_show(why);
    return hit && !why;
}

/** @brief Položky rovin společné oběma nabídkám (@p exvram = roviny III a IV jsou k dispozici); vrací zvolený cíl, nebo -1. */
static int vv_plane_items(bool exvram)
{
    int hit = -1;
    if (vv_item(_L("All planes...##vv_all"), NULL)) hit = VV_PLANES_ALL;
    ui_test_mark("vv.planes_all");
    for (int i = 0; i < 4; i++) {
        char label[96];
        snprintf(label, sizeof(label), _("Plane %s..."), k_names[i]);
        ImGui::PushID(i);
        if (vv_item(label, i >= 2 && !exvram ? _("The VRAM extension is not installed.") : NULL)) hit = i;
        ImGui::PopID();
    }
    ui_test_mark("vv.plane_4");
    return hit;
}

void vv_files_buttons(const st_VRAM_VIEW_SNAP *snap)
{
    if (ui_toolbar_icon_button("##vv_load", ICON_LC_FILE_INPUT, _("Load"), snap->valid, _("Load planes from a file into the machine")))
        ImGui::OpenPopup("##vv_load_menu");
    ui_test_mark("vv.load");
    if (ImGui::BeginPopup("##vv_load_menu")) {
        const int hit = vv_plane_items(vram_viewer_window_live_exvram()); /* zápis jde do stroje, ne do zmrazeného snímku */
        if (hit >= 0) s_f.load_req = hit;
        ImGui::EndPopup();
    }
    if (ui_toolbar_icon_button("##vv_save", ICON_LC_FILE_OUTPUT, _("Save"), snap->valid, _("Save the picture or the planes to a file")))
        ImGui::OpenPopup("##vv_save_menu");
    ui_test_mark("vv.save");
    if (ImGui::BeginPopup("##vv_save_menu")) {
        if (vv_item(_L("Picture as PNG...##vv_png"), NULL)) s_f.save_req = VV_SAVE_PNG;
        ui_test_mark("vv.save_png");
        ImGui::Separator();
        const int hit = vv_plane_items(snap->has_exvram != 0);
        if (hit >= 0) s_f.save_req = hit;
        ImGui::EndPopup();
    }
}

#ifndef MZTEST_HEADLESS
/** @brief Otevře souborový dialog; @p file je výchozí jméno (nepřekládá se), NULL = načtení. */
static void vv_open_dialog(const char *key, const char *title, const char *filter, const char *file, int category)
{
    IGFD::FileDialogConfig config;
    config.path = ".";
    if (file) config.fileName = file;
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton;
    if (file) config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    if (category) imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_EXPORT, config);
    else imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_MEMORY, config);
    ImGuiFileDialog::Instance()->OpenDialog(key, title, filter, config);
}
#endif

void vv_files_dialogs(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, const uint8_t *img)
{
    if (s_f.save_req >= 0 && snap->valid) {
        const int what = s_f.save_req;
        vv_save_prepare(what, snap, o, l, img);
#ifndef MZTEST_HEADLESS
        char file[32];
        if (what == VV_SAVE_PNG) snprintf(file, sizeof(file), "vram.png");
        else if (what == VV_PLANES_ALL) snprintf(file, sizeof(file), "vram.bin");
        else snprintf(file, sizeof(file), "vram-%d.bin", what + 1);
        if (s_f.save_data)
            vv_open_dialog(VV_SAVE_FD_KEY, what == VV_SAVE_PNG ? _("Save picture") : _("Save planes"), what == VV_SAVE_PNG ? ".png" : ".bin", file,
                           what == VV_SAVE_PNG);
#endif
    }
    s_f.save_req = -1;
    if (s_f.load_req >= 0) {
        s_f.load_target = s_f.load_req;
#ifndef MZTEST_HEADLESS
        vv_open_dialog(VV_LOAD_FD_KEY, _("Load planes"), ".bin,.*", NULL, 0);
#endif
    }
    s_f.load_req = -1;

#ifndef MZTEST_HEADLESS
    if (ui_file_dialog_display(VV_SAVE_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk()) vv_save_path(ImGuiFileDialog::Instance()->GetFilePathName().c_str());
        else vv_save_drop();
        ImGuiFileDialog::Instance()->Close();
    }
    if (ui_file_dialog_display(VV_LOAD_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk())
            vv_load_path(ImGuiFileDialog::Instance()->GetFilePathName().c_str(), s_f.load_target);
        ImGuiFileDialog::Instance()->Close();
    }
#endif
    if (ui_confirm_modal("vv_load_confirm", &s_f.confirm, _("Load planes into the machine?"), s_text.c_str(), _L("Load##vv_load_ok"), true) == 1) {
        const int first = s_f.load_target == VV_PLANES_ALL ? 0 : s_f.load_target;
        vv_write_message(vram_viewer_window_write_planes(first, s_f.load_planes, s_f.load_data), _("Loaded into the machine."));
    }
    (void)ui_message_modal("vv_file_error", &s_f.error, s_f.error_load ? _("Load Failed") : _("Save Failed"), s_text.c_str());
}

void vv_files_reset(void)
{
#ifndef MZTEST_HEADLESS
    /* dialog kreslí jen toto okno: bez zavření by se po novém otevření okna vrátil bez dat */
    IGFD::FileDialog *fd = ImGuiFileDialog::Instance();
    if (fd->IsOpened(VV_SAVE_FD_KEY) || fd->IsOpened(VV_LOAD_FD_KEY)) fd->Close();
#endif
    vv_save_drop();
    s_f.save_req = s_f.load_req = -1;
    s_f.confirm = s_f.error = false;
}

#ifdef MZTEST_HEADLESS
const uint8_t *vv_files_test_pending(size_t *len)
{
    *len = s_f.save_len;
    return s_f.save_data;
}

void vv_files_test_save(const char *path)
{
    vv_save_path(path);
}

void vv_files_test_load(const char *path, int target)
{
    vv_load_path(path, target);
}

int vv_files_test_modal(void)
{
    return s_f.confirm ? 1 : (s_f.error ? 2 : 0);
}
#endif

#endif /* MZ-800 s debuggerem nebo testy */
