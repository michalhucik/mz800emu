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

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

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
#include "ui-imgui/debugger/vram_viewer/vram_viewer_doc.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_edit.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_files.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_view.h"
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
/** @brief Volba "obrázek .mzvram" v nabídce Save. */
#define VV_SAVE_PICTURE 6
/** @brief Volba "zdroj ASM" v nabídce Save. */
#define VV_SAVE_ASM 7
/** @brief Volba "hex" v nabídce Save. */
#define VV_SAVE_HEX 8
/** @brief Největší přijatý soubor obrázku v bajtech. */
#define VV_PICTURE_FILE_MAX ((size_t)32 * 1024 * 1024)

/** @brief Vlastnosti ukládaného souboru podle volby nabídky (od VV_SAVE_PNG). */
static const struct {
    const char *ext;   /**< přípona a filtr dialogu */
    const char *file;  /**< výchozí jméno (nepřekládá se) */
    const char *title; /**< titulek dialogu k překladu */
} k_save[4] = {{".png", "vram.png", N_("Save picture")},
               {".mzvram", "vram.mzvram", N_("Save picture")},
               {".asm", "vram.asm", N_("Save as ASM source")},
               {".txt", "vram.txt", N_("Save as hex")}};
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
    int save_kind;       /**< volba nabídky Save, ze které jsou `save_data` */
    bool write_doc;      /**< dotaz před zápisem obrázku do stroje je otevřený */
    bool discard;        /**< dotaz na zahození změn obrázku je otevřený */
    bool discard_open;   /**< po zahození otevřít dialog Load picture (jinak zpět ke stroji) */
    bool doc_confirmed;  /**< zahození změn je potvrzené, dialog Load picture smí otevřít */
} st_VV_FILES;

static st_VV_FILES s_f = {-1, -1, NULL, 0, 0, 0, {0}, false, false, false, 0, false, false, false, false};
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

void vv_files_picture(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o, st_VRAM_PIC *out)
{
    memset(out, 0, sizeof(*out));
    if (vv_doc_open()) {
        vv_doc_get(out); /* paleta zvolená jen pro pohled do obrázku nepatří, stejně jako u zápisu do stroje */
        return;
    }
    memcpy(out->plane, snap->plane, sizeof(out->plane));
    out->dmd = (uint8_t)vram_view_dmd(snap, o);
    out->palette = snap->palette;
    out->border = snap->border;
    out->plane_mask = (uint8_t)((snap->has_exvram ? 0x0Fu : 0x03u) | vram_pic_mode_planes(out->dmd));
    if (out->dmd & 0x08) return;
    if (o->palette != VRAM_VIEW_PAL_GRAY) vram_view_palette(snap, o, out->dmd, &out->palette);
    if (o->scroll != VRAM_VIEW_SCROLL_MACHINE || !snap->scroll_enabled) return;
    st_VRAM_SIM_STATE s;
    memset(&s, 0, sizeof(s));
    s.dmd = out->dmd;
    s.has_exvram = 1;
    s.hwscroll_sof = snap->scroll_sof;
    s.hwscroll_sw = snap->scroll_sw;
    s.hwscroll_ssa = snap->scroll_ssa;
    s.hwscroll_sea = snap->scroll_sea;
    s.hwscroll_enabled = 1;
    for (int i = 0; i < 4; i++) s.plane_data[i] = snap->plane[i];
    const size_t w = (out->dmd & 0x04) ? 640 : 320;
    uint8_t *codes = (uint8_t *)g_malloc(w * VRAM_SIM_CANVAS_H);
    if (vram_sim_render_codes(&s, VRAM_SIM_PLANE_MASK_ALL, codes, w)) vram_pic_put_codes(out, codes);
    g_free(codes);
}

void vv_files_edit_copy(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o)
{
    st_VRAM_PIC *pic = g_new(st_VRAM_PIC, 1);
    vv_files_picture(snap, o, pic);
    vv_doc_set(pic, k_save[VV_SAVE_PICTURE - VV_SAVE_PNG].file);
    g_free(pic);
    vv_doc_shown();
    vv_edit_set_tool(VV_TOOL_PENCIL);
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
            if (s_f.save_kind == VV_SAVE_PICTURE) vv_doc_saved(base);
            g_free(base);
            vv_ok_message(msg);
        }
    }
    vv_save_drop();
}

/** @brief Dekóduje PNG do bodů RGBA; NULL = nejde přečíst (SDL_GetError()), nebo @p too_big. Uvolnit g_free(). */
static uint8_t *vv_png_decode(const uint8_t *data, size_t len, int *w, int *h, bool *too_big)
{
    *too_big = false;
    if (len >= 24 && memcmp(data + 12, "IHDR", 4) == 0) {
        /* rozměr z hlavičky dřív než dekódování: malý soubor může hlásit obří obrázek */
        const uint32_t iw = (uint32_t)data[16] << 24 | (uint32_t)data[17] << 16 | (uint32_t)data[18] << 8 | data[19];
        const uint32_t ih = (uint32_t)data[20] << 24 | (uint32_t)data[21] << 16 | (uint32_t)data[22] << 8 | data[23];
        *too_big = iw > VRAM_PIC_SRC_MAX || ih > VRAM_PIC_SRC_MAX;
        if (*too_big) return NULL;
    }
    SDL_IOStream *io = SDL_IOFromConstMem(data, len);
    if (!io) return NULL;
    SDL_Surface *raw = IMG_Load_IO(io, true); /* true = io se zavře */
    if (!raw) return NULL;
    *too_big = raw->w > VRAM_PIC_SRC_MAX || raw->h > VRAM_PIC_SRC_MAX;
    SDL_Surface *s = *too_big ? NULL : SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(raw);
    if (!s) return NULL;
    uint8_t *out = NULL;
    if (s->w > 0 && s->h > 0 && SDL_LockSurface(s)) {
        *w = s->w;
        *h = s->h;
        const size_t row = (size_t)s->w * 4u;
        out = (uint8_t *)g_malloc(row * (size_t)s->h);
        for (int y = 0; y < s->h; y++) memcpy(out + (size_t)y * row, (const uint8_t *)s->pixels + (size_t)y * (size_t)s->pitch, row);
        SDL_UnlockSurface(s);
    }
    SDL_DestroySurface(s);
    return out;
}

/** @brief Otevře v okně obrázek .mzvram nebo převedené PNG (podle obsahu, ne podle přípony). */
static void vv_load_picture(const char *path)
{
    errno = 0;
    FILE *fp = g_fopen(path, "rb");
    if (!fp) {
        vv_fail(true, _("Cannot open the file for reading."), path, errno);
        return;
    }
    GByteArray *buf = g_byte_array_new();
    static uint8_t chunk[65536];
    size_t n;
    errno = 0;
    while (buf->len <= VV_PICTURE_FILE_MAX && (n = fread(chunk, 1, sizeof(chunk), fp)) > 0) g_byte_array_append(buf, chunk, (guint)n);
    const int e = errno;
    const bool bad = ferror(fp) != 0;
    fclose(fp);

    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    gchar *base = g_path_get_basename(path);
    bool ok = false;
    if (bad) {
        vv_fail(true, _("Reading the file failed."), path, e);
    } else if (buf->len > VV_PICTURE_FILE_MAX) {
        vv_fail(true, _("The file is too large."), path, 0);
    } else if (buf->len >= sizeof(sig) && memcmp(buf->data, sig, sizeof(sig)) == 0) {
        int w = 0, h = 0;
        bool too_big = false;
        uint8_t *rgba = vv_png_decode(buf->data, buf->len, &w, &h, &too_big);
        if (too_big) {
            vv_fail(true, _("The picture is larger than 4096 x 4096 pixels."), path, 0);
        } else if (!rgba) {
            vv_fail(true, _("The PNG picture cannot be read."), path, 0);
        } else {
            st_VRAM_VIEWER_REGS live;
            vram_viewer_window_read_regs(&live);
            ok = vv_doc_set_png(rgba, w, h, base, live.dmd, &live.palette, live.border);
        }
    } else {
        st_VRAM_PIC *pic = g_new(st_VRAM_PIC, 1);
        switch (vram_pic_from_json((const char *)buf->data, buf->len, pic)) {
            case VRAM_PIC_OK:
                vv_doc_set(pic, base);
                ok = true;
                break;
            case VRAM_PIC_ERR_VERSION:
                vv_fail(true, _("The file is from a newer version of the emulator."), path, 0);
                break;
            case VRAM_PIC_ERR_DATA:
                vv_fail(true, _("The picture file is damaged or incomplete."), path, 0);
                break;
            default:
                vv_fail(true, _("The file is not a VRAM picture (.mzvram) or a PNG picture."), path, 0);
                break;
        }
        g_free(pic);
    }
    if (ok) {
        char msg[256];
        vv_doc_shown();
        snprintf(msg, sizeof(msg), _("Opened %s"), base);
        vv_ok_message(msg);
    }
    g_free(base);
    g_byte_array_free(buf, TRUE);
}

/** @brief Přečte soubor pro cíl @p target; roviny správné velikosti otevřou dotaz, obrázek se ukáže v okně, jinak chyba. */
static void vv_load_path(const char *path, int target)
{
    if (target == VV_LOAD_PICTURE) {
        vv_load_picture(path);
        return;
    }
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
    s_f.save_kind = what;
    if (what >= VV_SAVE_PICTURE) {
        st_VRAM_PIC *pic = g_new(st_VRAM_PIC, 1);
        vv_files_picture(snap, o, pic);
        char *text = what == VV_SAVE_PICTURE ? vram_pic_to_json(pic)
                                             : vram_pic_export_text(pic, what == VV_SAVE_ASM ? VRAM_PIC_TEXT_ASM : VRAM_PIC_TEXT_HEX, NULL);
        g_free(pic);
        s_f.save_data = (uint8_t *)text;
        s_f.save_len = text ? strlen(text) : 0;
        return;
    }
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

/** @brief Zavře obrázek a vrátí okno ke stroji. */
static void vv_doc_leave(void)
{
    vv_doc_close();
    vv_doc_shown();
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

void vv_files_doc_buttons(void)
{
    const bool need = (vv_doc_info()->plane_mask & 0x0Cu) != 0 && !vram_viewer_window_live_exvram();
    if (ui_toolbar_button(_L("Write to machine...##vv_doc_write"), ICON_LC_UPLOAD, !need,
                          need ? _("The picture uses planes III and IV, but the VRAM extension is not installed.")
                               : _("Write the picture into the VRAM of the machine")))
        s_f.write_doc = true;
    ui_test_mark("vv.doc_write");
    if (ui_toolbar_button(_L("Back to Live##vv_doc_live"), ICON_LC_RADIO, true, _("Show the machine again instead of the picture"))) {
        s_f.discard_open = false;
        if (vv_doc_info()->dirty) s_f.discard = true;
        else vv_doc_leave();
    }
    ui_test_mark("vv.doc_live");
}

void vv_files_buttons(const st_VRAM_VIEW_SNAP *snap)
{
    if (ui_toolbar_icon_button("##vv_load", ICON_LC_FILE_INPUT, _("Load"), snap->valid || vv_doc_open(),
                               _("Open a picture in the window, or load planes from a file into the machine")))
        ImGui::OpenPopup("##vv_load_menu");
    ui_test_mark("vv.load");
    if (ImGui::BeginPopup("##vv_load_menu")) {
        if (vv_item(_L("Picture (.mzvram, PNG)...##vv_open_picture"), NULL)) s_f.load_req = VV_LOAD_PICTURE;
        ui_test_mark("vv.open_picture");
        ImGui::Separator();
        /* zápis jde do stroje, ne do zmrazeného snímku ani do otevřeného obrázku */
        ImGui::TextDisabled("%s", _("Into the machine:"));
        ImGui::BeginDisabled(vv_doc_open());
        const int hit = vv_plane_items(vram_viewer_window_live_exvram());
        ImGui::EndDisabled();
        if (hit >= 0) s_f.load_req = hit;
        ImGui::EndPopup();
    }
    if (ui_toolbar_icon_button("##vv_save", ICON_LC_FILE_OUTPUT, _("Save"), snap->valid, _("Save the picture or the planes to a file")))
        ImGui::OpenPopup("##vv_save_menu");
    ui_test_mark("vv.save");
    if (ImGui::BeginPopup("##vv_save_menu")) {
        const bool text_mode = (vram_view_dmd(snap, &vram_viewer_view_opts()->view) & 0x08) != 0;
        if (vv_item(_L("Picture as PNG...##vv_png"), NULL)) s_f.save_req = VV_SAVE_PNG;
        ui_test_mark("vv.save_png");
        if (vv_item(_L("Picture with mode and palette (.mzvram)...##vv_mzvram"), NULL)) s_f.save_req = VV_SAVE_PICTURE;
        ui_test_mark("vv.save_picture");
        const char *why = text_mode ? _("Only the graphics display modes can be exported.") : NULL;
        if (vv_item(_L("ASM source (DB)...##vv_asm"), why)) s_f.save_req = VV_SAVE_ASM;
        ui_test_mark("vv.save_asm");
        if (vv_item(_L("Hex text...##vv_hex"), why)) s_f.save_req = VV_SAVE_HEX;
        ui_test_mark("vv.save_hex");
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

/**
 * @brief Zapíše otevřený obrázek do stroje: režim, paleta a border (jen @p all), pak roviny.
 *
 * Režim jde první: návrat z režimu MZ-700 přepíše registry palety. Při chybě se další části nezapíšou.
 */
static void vv_doc_write(bool all)
{
    static st_VRAM_PIC pic;
    static uint8_t data[4 * VRAM_SIM_PLANE_SIZE];
    vv_doc_get(&pic);
    en_VRAM_VIEWER_WRITE res = VRAM_VIEWER_WRITE_OK;
    if (all) {
        res = vram_viewer_window_write_mode(pic.dmd);
        if (res == VRAM_VIEWER_WRITE_OK) {
            const bool text = (pic.dmd & 0x08) != 0;
            res = vram_viewer_window_write_palette(text ? NULL : &pic.palette, pic.dmd & 7, pic.border);
        }
    }
    if (res == VRAM_VIEWER_WRITE_OK) {
        const int first = (pic.plane_mask & 0x03u) ? 0 : 2;
        const int count = pic.plane_mask == 0x0Fu ? 4 : 2;
        memcpy(data, pic.plane[first], (size_t)count * VV_PLANE_BYTES);
        res = vram_viewer_window_write_planes(first, count, data);
    }
    vv_write_message(res, _("The picture is in the machine."));
}

/** @brief Dotazy otevřeného obrázku: zápis do stroje a zahození neuložených změn. */
static void vv_doc_dialogs(void)
{
    if (!vv_doc_open()) s_f.write_doc = s_f.discard = false;
    char text[768] = "", planes[16] = "";
    if (s_f.write_doc) {
        for (int i = 0; i < 4; i++) {
            if (!(vv_doc_info()->plane_mask >> i & 1u)) continue;
            const size_t n = strlen(planes);
            snprintf(planes + n, sizeof(planes) - n, "%s%s", n ? ", " : "", k_names[i]);
        }
        snprintf(text, sizeof(text),
                 _("The picture %s replaces planes %s in the machine. There is no undo.\n\nWrite all also sets the display mode, the palette and the border, as the program would (ports 0xCE, 0xF0 and 0x06CF)."),
                 vv_doc_info()->name, planes);
    }
    const char *const choices[2] = {_L("Planes only##vv_write_planes"), _L("Write all##vv_write_all")};
    const int c = ui_choice_modal("vv_doc_write_modal", &s_f.write_doc, _("Write the picture to the machine?"), text, choices, 2, true);
    if (c >= 0) vv_doc_write(c == 1);

    if (s_f.discard) snprintf(text, sizeof(text), _("The changes of the picture %s are not saved. Discard them?"), vv_doc_info()->name);
    if (ui_confirm_modal("vv_doc_discard", &s_f.discard, _("Discard the changes?"), text, _L("Discard##vv_doc_discard_ok"), true) == 1) {
        if (s_f.discard_open) {
            s_f.doc_confirmed = true;
            s_f.load_req = VV_LOAD_PICTURE; /* obrázek zůstane, dokud se neotevře jiný */
        } else {
            vv_doc_leave();
        }
    }
}

void vv_files_dialogs(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, const uint8_t *img)
{
    if (s_f.save_req >= 0 && snap->valid) {
        const int what = s_f.save_req;
        vv_save_prepare(what, snap, o, l, img);
#ifndef MZTEST_HEADLESS
        char file[32];
        const bool planes = what < VV_SAVE_PNG;
        if (!planes) snprintf(file, sizeof(file), "%s", k_save[what - VV_SAVE_PNG].file);
        else if (what == VV_PLANES_ALL) snprintf(file, sizeof(file), "vram.bin");
        else snprintf(file, sizeof(file), "vram-%d.bin", what + 1);
        if (s_f.save_data)
            vv_open_dialog(VV_SAVE_FD_KEY, planes ? _("Save planes") : _(k_save[what - VV_SAVE_PNG].title),
                           planes ? ".bin" : k_save[what - VV_SAVE_PNG].ext, file, !planes);
#endif
    }
    s_f.save_req = -1;
    if (s_f.load_req == VV_LOAD_PICTURE && vv_doc_open() && vv_doc_info()->dirty && !s_f.doc_confirmed) {
        s_f.discard = s_f.discard_open = true;
    } else if (s_f.load_req >= 0) {
        s_f.load_target = s_f.load_req;
        s_f.doc_confirmed = false;
#ifndef MZTEST_HEADLESS
        if (s_f.load_req == VV_LOAD_PICTURE) vv_open_dialog(VV_LOAD_FD_KEY, _("Open picture"), "Picture (*.mzvram *.png){.mzvram,.png},.*", NULL, 1);
        else vv_open_dialog(VV_LOAD_FD_KEY, _("Load planes"), ".bin,.*", NULL, 0);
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
    vv_doc_dialogs();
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
    s_f.confirm = s_f.error = s_f.write_doc = s_f.discard = s_f.doc_confirmed = false;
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
    return s_f.confirm ? 1 : (s_f.error ? 2 : (s_f.write_doc ? 3 : (s_f.discard ? 4 : 0)));
}
#endif

#endif /* MZ-800 s debuggerem nebo testy */
