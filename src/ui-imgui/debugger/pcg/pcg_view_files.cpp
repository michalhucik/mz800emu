/**
 * @file   pcg_view_files.cpp
 * @brief  Sada znaků v souboru okna PCG Editor: Save characters... a Load characters... (BIN po rovinách,
 *         BIN po znacích, PNG archu).
 *
 * Uložení bere roviny snímku, který okno ukazuje (v režimu Project projekt). PNG se skládá
 * exportem archu 1 x 1 o šířce 32 znaků s průhledným indexem 0 (mz1500_pcg_view_export_compose()),
 * takže jde vždy načíst zpět. Načtení dekóduje PNG přes SDL3_image, převede body na indexy
 * pravidlem barev modulu mz1500_pcg_file.c a výsledek zapíše do aktivního režimu jako jeden krok
 * undo (pv_edit_op_begin(), pv_edit_op_commit(): Live = stroj, Project = projekt).
 *
 * Celý obsah souboru je pod `#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)` jako tělo
 * okna (pcg_view_ui.cpp).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "mzarch/mzarch_config.h"

#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)

#include <stdio.h>
#include <string.h>
#include <string>

#include <glib.h>
#include <glib/gstdio.h>

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

#ifndef MZTEST_HEADLESS
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#endif

#include "emulator/debugger/png_encode.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_file.h"

#include "libs/imgui/imgui.h"

#include "i18n.h"
#include "ui-imgui/debugger/pcg/pcg_view_internal.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Klíč souborového dialogu Save characters (v aplikaci jedinečný). */
#define PCG_CHARS_SAVE_FD_KEY "PcgCharsSaveFch"
/** @brief Klíč souborového dialogu Load characters (v aplikaci jedinečný). */
#define PCG_CHARS_LOAD_FD_KEY "PcgCharsLoadFch"
/** @brief Největší soubor, který Load characters přečte (4 MB). */
#define PCG_CHARS_FILE_MAX (4u * 1024u * 1024u)

/**
 * @brief Stav modálů sady znaků (jediná instance).
 *
 * Invarianty: `load_data` (g_malloc) drží obsah vybraného souboru jen při otevřeném nebo
 * otevíraném modálu Load Characters, jinak je NULL a `load_len` 0; `save_count` je 1 až
 * 1024 - `save_from`.
 */
typedef struct st_PV_FILES {
    bool save_req;           /**< otevřít modál Save Characters při příštím kreslení */
    bool save_open;          /**< modál Save Characters je otevřený */
    int save_fmt;            /**< formát uložení (en_PCG_FILE_FORMAT) */
    unsigned save_from;      /**< první znak uložení BIN */
    int save_count;          /**< počet znaků uložení BIN */
    int save_pal;            /**< paleta obrázku PNG: 0 stroj, 1 identita */
    bool load_dialog_req;    /**< otevřít souborový dialog Load characters při příštím kreslení */
    bool load_req;           /**< otevřít modál Load Characters při příštím kreslení */
    bool load_open;          /**< modál Load Characters je otevřený */
    uint8_t *load_data;      /**< obsah vybraného souboru (g_malloc), NULL = žádný */
    size_t load_len;         /**< délka obsahu */
    char load_name[256];     /**< jméno souboru bez cesty */
    bool load_png;           /**< soubor je PNG (podle signatury) */
    int load_fmt;            /**< formát BIN (en_PCG_FILE_FORMAT, jen BIN) */
    unsigned load_from;      /**< první cílový znak BIN */
    int load_pal;            /**< paleta pro barvy PNG: 0 stroj, 1 identita */
    bool error_open;         /**< modál Load Failed je otevřený */
    char error_text[640];    /**< text modálu Load Failed */
} st_PV_FILES;

/** @brief Stav modálů sady znaků. */
static st_PV_FILES s_fl = {false, false, PCG_FILE_BIN_PLANES, 0, MZ1500_PCG_CHARS, 0, false, false, false, NULL, 0, "", false, PCG_FILE_BIN_PLANES,
                           0, 0, false, ""};

/** @brief Sestavení archu 1 x 1 šířky 32 pro obrázek PNG (asi 130 KB, proto statické). */
static st_PCG_VIEW_ARRANGE s_png_arr;

void pv_files_load_request(void)
{
    s_fl.load_dialog_req = true;
}

void pv_files_save_request(void)
{
    s_fl.save_req = true;
}

int pv_files_dialog(void)
{
    if (s_fl.save_open || s_fl.save_req) return MCP_PCG_WIN_DIALOG_SAVE_CHARACTERS;
    if (s_fl.load_open || s_fl.load_req) return MCP_PCG_WIN_DIALOG_LOAD_CHARACTERS;
    if (s_fl.error_open) return MCP_PCG_WIN_DIALOG_LOAD_FAILED;
    if (s_fl.load_dialog_req) return MCP_PCG_WIN_DIALOG_FILE_DIALOG;
    return MCP_PCG_WIN_DIALOG_NONE;
}

/** @brief Uvolní obsah vybraného souboru. */
static void pv_files_load_drop(void)
{
    g_free(s_fl.load_data);
    s_fl.load_data = NULL;
    s_fl.load_len = 0;
}

void pv_files_reset(void)
{
    pv_files_load_drop();
    s_fl.save_req = s_fl.save_open = false;
    s_fl.save_fmt = PCG_FILE_BIN_PLANES;
    s_fl.save_from = 0;
    s_fl.save_count = MZ1500_PCG_CHARS;
    s_fl.save_pal = 0;
    s_fl.load_dialog_req = s_fl.load_req = s_fl.load_open = false;
    s_fl.load_name[0] = 0;
    s_fl.load_png = false;
    s_fl.load_fmt = PCG_FILE_BIN_PLANES;
    s_fl.load_from = 0;
    s_fl.load_pal = 0;
    s_fl.error_open = false;
    s_fl.error_text[0] = 0;
}

/**
 * @brief Barvy indexů pro obrázek PNG (pohled Color).
 * @param snap     Snímek (paleta a tabulka barev).
 * @param pal_mode 0 stroj, 1 identita.
 * @param[out] colors Osm barev RGBA.
 */
static void pv_files_colors(const st_PCG_SNAPSHOT *snap, int pal_mode, uint8_t colors[8][4])
{
    mz1500_pcg_view_colors(snap->palette, snap->color_rgb, PCG_VIEW_COLOR, pal_mode ? PCG_VIEW_PAL_IDENTITY : PCG_VIEW_PAL_MACHINE, colors);
}

/**
 * @brief Půjde obrázek PNG s touto paletou načíst zpět?
 *
 * Nepůjde, když dva indexy 1 až 7 mají stejnou barvu, nebo když některý z nich má černou
 * (neprůhledná černá by pak odpovídala i indexu 0; pravidlo mz1500_pcg_file_png_load()).
 *
 * @param colors Barvy indexů.
 * @return true = každá barva obrázku určuje index jednoznačně.
 */
static bool pv_files_colors_unique(const uint8_t colors[8][4])
{
    for (int i = 1; i < 8; i++) {
        if (colors[i][0] == 0 && colors[i][1] == 0 && colors[i][2] == 0) return false;
        for (int j = i + 1; j < 8; j++) {
            if (memcmp(colors[i], colors[j], 3) == 0) return false;
        }
    }
    return true;
}

uint8_t *pv_files_encode(const st_PCG_SNAPSHOT *snap, int fmt, unsigned from, unsigned count, int pal_mode, size_t *len)
{
    *len = 0;
    if (fmt != PCG_FILE_PNG) {
        if (count == 0 || count > MZ1500_PCG_CHARS) return NULL;
        const size_t n = (size_t)count * PCG_EDIT_CHAR_BYTES;
        uint8_t *out = (uint8_t *)g_malloc(n);
        if (!mz1500_pcg_file_bin_save(snap->plane, (en_PCG_FILE_FORMAT)fmt, from, count, out, n)) {
            g_free(out);
            return NULL;
        }
        *len = n;
        return out;
    }
    /* PNG: arch 1 x 1 šířky 32, bez mřížky, 1x, průhledný index 0 (obrázek jde načíst zpět) */
    st_PCG_VIEW_LAYOUT l;
    mz1500_pcg_view_layout_simple(&l, 32, PCG_VIEW_GROUP_NONE);
    if (!mz1500_pcg_view_arrange_build(&l, &s_png_arr)) return NULL;
    uint8_t colors[8][4];
    pv_files_colors(snap, pal_mode, colors);
    uint8_t *rgba = (uint8_t *)g_malloc((gsize)PCG_FILE_PNG_W * PCG_FILE_PNG_H_MAX * 4u);
    uint8_t *png = NULL;
    if (mz1500_pcg_view_export_compose(snap->plane, &s_png_arr, 0, 0, 32, 32, PCG_VIEW_COLOR, colors, 1, false, true, rgba))
        png = png_encode_rgba(rgba, PCG_FILE_PNG_W, PCG_FILE_PNG_H_MAX, len);
    g_free(rgba);
    return png;
}

/**
 * @brief Otevře modál Load Failed s důvodem a jménem souboru.
 * @param cause Přeložený důvod.
 */
static void pv_files_fail(const char *cause)
{
    char file_line[400];
    snprintf(file_line, sizeof(file_line), _("File: %s"), s_fl.load_name[0] ? s_fl.load_name : "-");
    snprintf(s_fl.error_text, sizeof(s_fl.error_text), "%s\n\n%s", cause, file_line);
    s_fl.error_open = true;
}

/**
 * @brief Přeložený důvod chyby načtení sady znaků.
 * @param e     Chyba.
 * @param info  Podrobnosti PNG (u chyb PNG); smí být NULL.
 * @param len   Délka souboru (BIN).
 * @param from  První cílový znak (BIN).
 * @param w     Šířka obrázku (PNG_SIZE).
 * @param h     Výška obrázku (PNG_SIZE).
 * @param[out] buf  Text.
 * @param size  Velikost bufferu.
 */
static void pv_files_err_text(en_PCG_FILE_ERR e, const st_PCG_FILE_PNG_INFO *info, size_t len, unsigned from, unsigned w, unsigned h, char *buf,
                              size_t size)
{
    const unsigned rgb = info ? ((unsigned)info->rgba[0] << 16) | ((unsigned)info->rgba[1] << 8) | info->rgba[2] : 0u;
    switch (e) {
        case PCG_FILE_ERR_EMPTY:
            snprintf(buf, size, "%s", _("The file is empty."));
            break;
        case PCG_FILE_ERR_SIZE:
            snprintf(buf, size, _("The file has %u bytes; a character set must have a multiple of 24 bytes, at most %u."), (unsigned)len,
                     (unsigned)PCG_FILE_BIN_MAX);
            break;
        case PCG_FILE_ERR_RANGE:
            snprintf(buf, size, _("%u characters from 0x%03X do not fit into the 1024 characters."), (unsigned)(len / PCG_EDIT_CHAR_BYTES), from);
            break;
        case PCG_FILE_ERR_PNG_SIZE:
            snprintf(buf, size, _("The image is %u x %u dots; it must be 256 dots wide and 8 to 256 dots high in multiples of 8."), w, h);
            break;
        case PCG_FILE_ERR_PNG_ALPHA:
            snprintf(buf, size, _("The dot at %u, %u is partly transparent (alpha %u); only fully transparent or opaque dots can be loaded."),
                     info ? info->x : 0u, info ? info->y : 0u, info ? (unsigned)info->rgba[3] : 0u);
            break;
        case PCG_FILE_ERR_PNG_COLOR:
            snprintf(buf, size, _("The dot at %u, %u has the color #%06X, which is not the color of any index. Choose the other palette or change the image."),
                     info ? info->x : 0u, info ? info->y : 0u, rgb);
            break;
        case PCG_FILE_ERR_PNG_AMBIGUOUS:
            snprintf(buf, size, _("The dot at %u, %u has the color #%06X, which matches indexes %u and %u. Choose the Identity palette or change the image."),
                     info ? info->x : 0u, info ? info->y : 0u, rgb, info ? info->idx_a : 0u, info ? info->idx_b : 0u);
            break;
        default:
            snprintf(buf, size, "%s", _("The characters could not be loaded."));
            break;
    }
}

/**
 * @brief Má obrázek rozměr archu sady znaků (šířka PCG_FILE_PNG_W, výška 8 až PCG_FILE_PNG_H_MAX v násobcích 8)?
 * @param w Šířka.
 * @param h Výška.
 * @return true = rozměr odpovídá pravidlu mz1500_pcg_file_png_load().
 */
static bool pv_files_png_size_ok(uint32_t w, uint32_t h)
{
    return w == PCG_FILE_PNG_W && h >= 8 && h <= PCG_FILE_PNG_H_MAX && h % 8 == 0;
}

/**
 * @brief Rozměr obrázku z hlavičky PNG (signatura a první blok IHDR) bez dekódování.
 * @param data Obsah souboru.
 * @param len  Délka.
 * @param[out] w Šířka (jen při true).
 * @param[out] h Výška (jen při true).
 * @return true = data začínají signaturou PNG a blokem IHDR; false = hlavička se nepoznala
 *         (rozhodne až dekódování).
 */
static bool pv_files_png_header_size(const uint8_t *data, size_t len, uint32_t *w, uint32_t *h)
{
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!data || len < 24 || memcmp(data, sig, sizeof(sig)) != 0 || memcmp(data + 12, "IHDR", 4) != 0) return false;
    *w = ((uint32_t)data[16] << 24) | ((uint32_t)data[17] << 16) | ((uint32_t)data[18] << 8) | data[19];
    *h = ((uint32_t)data[20] << 24) | ((uint32_t)data[21] << 16) | ((uint32_t)data[22] << 8) | data[23];
    return true;
}

/**
 * @brief Dekóduje PNG přes SDL3_image do bodů RGBA (těsné řádky).
 *
 * Rozměr se ověří dřív, než se alokuje obraz: obrázek, jehož hlavička IHDR hlásí jiný rozměr
 * než arch sady znaků, se vůbec nedekóduje (malý soubor může hlásit obří rozměr); po dekódování
 * se rozměr ověří znovu ještě před převodem na RGBA a kopií bodů.
 *
 * @param data Obsah souboru.
 * @param len  Délka.
 * @param[out] w Šířka (i při nevhodném rozměru).
 * @param[out] h Výška (i při nevhodném rozměru).
 * @param[out] bad_size true = obrázek má jiný rozměr než arch sady znaků (návrat NULL).
 * @return Body (uvolnit g_free()); NULL při nevhodném rozměru (@p bad_size), nebo když obrázek nejde
 *         dekódovat (chybu SDL vrátí SDL_GetError()).
 */
static uint8_t *pv_files_png_decode(const uint8_t *data, size_t len, unsigned *w, unsigned *h, bool *bad_size)
{
    *w = *h = 0;
    *bad_size = false;
    uint32_t hw = 0, hh = 0;
    if (pv_files_png_header_size(data, len, &hw, &hh) && !pv_files_png_size_ok(hw, hh)) {
        *w = hw;
        *h = hh;
        *bad_size = true;
        return NULL;
    }
    SDL_IOStream *io = SDL_IOFromConstMem(data, len);
    if (!io) return NULL;
    SDL_Surface *s = IMG_Load_IO(io, true); /* true = io se zavře */
    if (!s) return NULL;
    if (s->w <= 0 || s->h <= 0 || !pv_files_png_size_ok((uint32_t)s->w, (uint32_t)s->h)) {
        *w = s->w > 0 ? (unsigned)s->w : 0u;
        *h = s->h > 0 ? (unsigned)s->h : 0u;
        *bad_size = true;
        SDL_DestroySurface(s);
        return NULL;
    }
    SDL_Surface *rgba = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(s);
    if (!rgba) return NULL;
    uint8_t *out = NULL;
    if (rgba->w > 0 && rgba->h > 0 && SDL_LockSurface(rgba)) {
        *w = (unsigned)rgba->w;
        *h = (unsigned)rgba->h;
        out = (uint8_t *)g_malloc((gsize)*w * *h * 4u);
        for (unsigned y = 0; y < *h; y++) memcpy(out + (size_t)y * *w * 4u, (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch, (size_t)*w * 4u);
        SDL_UnlockSurface(rgba);
    }
    SDL_DestroySurface(rgba);
    return out;
}

/**
 * @brief Doplní podrobnosti chyby načtení sady znaků do popisu chyby (pro volajícího bez modálu).
 * @param err  Popis; NULL = nic.
 * @param e    Chyba.
 * @param info Podrobnosti PNG; smí být NULL.
 * @param len  Délka souboru. @param from První cílový znak. @param w Šířka obrázku. @param h Výška obrázku.
 */
static void pv_files_err_fill(st_PV_IO_ERR *err, en_PCG_FILE_ERR e, const st_PCG_FILE_PNG_INFO *info, size_t len, unsigned from, unsigned w,
                              unsigned h)
{
    if (!err) return;
    err->kind = PV_IO_CONTENT;
    err->code = (int)e;
    err->len = len;
    err->from = from;
    err->w = w;
    err->h = h;
    if (info) {
        err->x = info->x;
        err->y = info->y;
        err->idx_a = info->idx_a;
        err->idx_b = info->idx_b;
        err->rgba = ((uint32_t)info->rgba[0] << 24) | ((uint32_t)info->rgba[1] << 16) | ((uint32_t)info->rgba[2] << 8) | info->rgba[3];
    }
}

int pv_files_load(const st_PCG_SNAPSHOT *snap, const uint8_t *data, size_t len, int fmt, unsigned from, int pal_mode, bool report, st_PV_IO_ERR *err,
                  unsigned *chars, unsigned *changed)
{
    if (err) memset(err, 0, sizeof(*err));
    if (chars) *chars = 0;
    if (changed) *changed = 0;
    pv_plane_ptr work = pv_edit_op_begin(snap);
    if (!work) {
        if (err) err->kind = PV_IO_BLOCKED;
        return -1;
    }
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    en_PCG_FILE_ERR e;
    unsigned n = 0;
    char reason[512];
    if (fmt == PCG_FILE_PNG) {
        unsigned w = 0, h = 0;
        bool bad_size = false;
        uint8_t *rgba = (data && len > 0) ? pv_files_png_decode(data, len, &w, &h, &bad_size) : NULL;
        if (!rgba && bad_size) {
            pv_files_err_fill(err, PCG_FILE_ERR_PNG_SIZE, NULL, len, from, w, h);
            if (report) {
                pv_files_err_text(PCG_FILE_ERR_PNG_SIZE, NULL, len, from, w, h, reason, sizeof(reason));
                pv_files_fail(reason);
            }
            return (int)PCG_FILE_ERR_PNG_SIZE;
        }
        if (!rgba) {
            if (err) {
                err->kind = PV_IO_PNG_UNREADABLE;
                snprintf(err->msg, sizeof(err->msg), "%s", SDL_GetError());
            }
            if (report) {
                snprintf(reason, sizeof(reason), _("The file is not a PNG image that can be read (%s)."), SDL_GetError());
                pv_files_fail(reason);
            }
            return -1;
        }
        uint8_t colors[8][4];
        pv_files_colors(snap, pal_mode, colors);
        st_PCG_FILE_PNG_INFO info;
        e = mz1500_pcg_file_png_load(rgba, w, h, (size_t)w * 4u, colors, work, &ch, &info);
        g_free(rgba);
        if (e != PCG_FILE_OK) {
            pv_files_err_fill(err, e, &info, len, from, w, h);
            if (report) {
                pv_files_err_text(e, &info, len, from, w, h, reason, sizeof(reason));
                pv_files_fail(reason);
            }
            return (int)e;
        }
        n = info.chars;
    } else {
        e = mz1500_pcg_file_bin_load(data, len, (en_PCG_FILE_FORMAT)fmt, from, work, &n, &ch);
        if (e != PCG_FILE_OK) {
            pv_files_err_fill(err, e, NULL, len, from, 0, 0);
            if (report) {
                pv_files_err_text(e, NULL, len, from, 0, 0, reason, sizeof(reason));
                pv_files_fail(reason);
            }
            return (int)e;
        }
    }
    const unsigned nch = mz1500_pcg_edit_set_count(&ch);
    if (pv_edit_op_commit(&ch, N_("Load characters"))) {
        char m[128];
        snprintf(m, sizeof(m), _("Characters loaded: %u."), n);
        pv_status_message(m, UI_STATUS_OK);
        if (chars) *chars = n;
        if (changed) *changed = nch;
    } else if (err) {
        err->kind = PV_IO_MACHINE;
    }
    return (int)PCG_FILE_OK;
}

int pv_files_read_path(const char *path, uint8_t **data, size_t *len, st_PV_IO_ERR *err)
{
    if (err) memset(err, 0, sizeof(*err));
    *data = NULL;
    *len = 0;
    GStatBuf st;
    if (g_stat(path, &st) == 0 && (guint64)st.st_size > PCG_CHARS_FILE_MAX) {
        if (err) err->kind = PV_IO_TOO_LARGE;
        return -1;
    }
    gchar *contents = NULL;
    gsize n = 0;
    GError *gerr = NULL;
    if (!g_file_get_contents(path, &contents, &n, &gerr)) {
        if (err) {
            err->kind = PV_IO_READ;
            snprintf(err->msg, sizeof(err->msg), "%s", gerr ? gerr->message : "");
        }
        if (gerr) g_error_free(gerr);
        return -1;
    }
    if (n > PCG_CHARS_FILE_MAX) {
        g_free(contents);
        if (err) err->kind = PV_IO_TOO_LARGE;
        return -1;
    }
    *data = (uint8_t *)contents;
    *len = n;
    return 0;
}

/**
 * @brief Přečte vybraný soubor (nejvýš 4 MB) a připraví modál Load Characters.
 * @param path Cesta (UTF-8).
 */
static void pv_files_open_path(const char *path)
{
    pv_files_load_drop();
    gchar *base = g_path_get_basename(path);
    snprintf(s_fl.load_name, sizeof(s_fl.load_name), "%s", base);
    g_free(base);
    uint8_t *contents = NULL;
    size_t len = 0;
    st_PV_IO_ERR err;
    if (pv_files_read_path(path, &contents, &len, &err) != 0) {
        if (err.kind == PV_IO_TOO_LARGE) {
            pv_files_fail(_("The file is too large for a character set (at most 4 MB)."));
        } else {
            char reason[sizeof(err.msg) + 160];
            snprintf(reason, sizeof(reason), "%s %s", _("Cannot read the file."), err.msg);
            pv_files_fail(reason);
        }
        return;
    }
    s_fl.load_data = (uint8_t *)contents;
    s_fl.load_len = len;
    /* PNG podle signatury souboru, ne podle přípony */
    static const uint8_t k_png_sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    s_fl.load_png = len >= 8 && memcmp(contents, k_png_sig, 8) == 0;
    s_fl.load_fmt = PCG_FILE_BIN_PLANES;
    s_fl.load_from = 0;
    s_fl.load_pal = pv_ui()->opts.palette_mode == PCG_VIEW_PAL_IDENTITY ? 1 : 0;
    s_fl.load_req = true;
}

/** @brief Otevře souborový dialog sady znaků (v testech nic). */
static void pv_files_file_dialog(bool save)
{
#ifndef MZTEST_HEADLESS
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton;
    if (save) {
        config.fileName = (s_fl.save_fmt == PCG_FILE_PNG) ? "pcg_chars.png" : "pcg_chars.bin"; /* jméno souboru se nepřekládá */
        config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    }
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_MEMORY, config);
    if (save)
        ImGuiFileDialog::Instance()->OpenDialog(PCG_CHARS_SAVE_FD_KEY, _("Save PCG characters"), (s_fl.save_fmt == PCG_FILE_PNG) ? ".png" : ".bin",
                                                config);
    else
        ImGuiFileDialog::Instance()->OpenDialog(PCG_CHARS_LOAD_FD_KEY, _("Load PCG characters"), ".bin,.png,.*", config);
#else
    (void)save;
#endif
}

/**
 * @brief Volba palety PNG s varováním, když by obrázek nešel načíst zpět (modál Save Characters).
 * @param snap Snímek (barvy).
 * @param id   ID prvku.
 * @param value Volba: 0 stroj, 1 identita.
 * @param warn Ukázat varování o stejných barvách.
 */
static void pv_files_palette_row(const st_PCG_SNAPSHOT *snap, const char *id, int *value, bool warn)
{
    const char *pl[2] = {_("Machine"), _("Identity")};
    ImGui::SetNextItemWidth(ui_combo_fit_width(pl, 2));
    (void)ui_combo(id, value, pl, 2);
    if (!warn) return;
    uint8_t colors[8][4];
    pv_files_colors(snap, *value, colors);
    if (pv_files_colors_unique(colors)) return;
    ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_AMBER));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_px(360.0f));
    ImGui::TextUnformatted(_("Two indexes have the same color, or an index is black; the image cannot be loaded back. Use the Identity palette."));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

/**
 * @brief Modál Save Characters: Format, From, Count / Palette, Cancel a Save...
 * @param snap Snímek, který okno ukazuje.
 */
static void pv_files_save_modal(const st_PCG_SNAPSHOT *snap)
{
    char name[128];
    snprintf(name, sizeof(name), "%s###pcg_chars_save_dlg", _("Save Characters"));
    if (s_fl.save_req) {
        s_fl.save_req = false;
        if (snap->valid) {
            s_fl.save_pal = pv_ui()->opts.palette_mode == PCG_VIEW_PAL_IDENTITY ? 1 : 0;
            ImGui::OpenPopup(name);
        }
    }
    s_fl.save_open = false;
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        return;
    }
    s_fl.save_open = true;
    ui_layout_push();
    bool close = false;

    const char *labels[4] = {_("Format"), _("From"), _("Count"), _("Palette")};
    if (ui_form_begin("pcg_chars_save_form", labels, 4)) {
        ui_form_row(labels[0]);
        const char *fl[3] = {_("Binary by planes"), _("Binary by characters (24 bytes each)"), _("PNG sheet (32 x 32 characters)")};
        ImGui::SetNextItemWidth(ui_combo_fit_width(fl, 3));
        (void)ui_combo("##pcg_chars_save_fmt", &s_fl.save_fmt, fl, 3);
        ui_test_mark("pcg.chars_save_fmt");
        if (s_fl.save_fmt != PCG_FILE_PNG) {
            ui_form_row(labels[1]);
            unsigned from = s_fl.save_from;
            if (ui_hex_field_prefixed("##pcg_chars_save_from", &from, 3)) s_fl.save_from = from > 0x3FFu ? 0x3FFu : from;
            ui_form_row(labels[2]);
            const int max = (int)MZ1500_PCG_CHARS - (int)s_fl.save_from;
            if (s_fl.save_count > max) s_fl.save_count = max;
            if (s_fl.save_count < 1) s_fl.save_count = 1;
            char range[32];
            snprintf(range, sizeof(range), "1 - %d", max);
            (void)ui_stepper_int("##pcg_chars_save_count", &s_fl.save_count, 1, max, 1, range);
        } else {
            ui_form_row(labels[3]);
            pv_files_palette_row(snap, "##pcg_chars_save_pal", &s_fl.save_pal, true);
        }
        ui_form_end();
    }

    const char *cancel_lbl = _L("Cancel##pcg_chars_save_cancel");
    const char *save_lbl = _L("Save...##pcg_chars_save_ok");
    const char *buttons[2] = {cancel_lbl, save_lbl};
    ui_dialog_footer_begin(NULL, buttons, 2);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    const bool save = ui_dialog_footer_button(save_lbl, UI_BUTTON_PRIMARY);
    ui_test_mark("pcg.chars_save_ok");
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;
    if (save && !close) {
        close = true;
        pv_files_file_dialog(true);
    }
    ui_layout_pop();
    if (close) {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
        s_fl.save_open = false;
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

/**
 * @brief Modál Load Characters: soubor, u BIN Format a From, u PNG Palette; Cancel a Load.
 * @param snap Snímek, který okno ukazuje.
 */
static void pv_files_load_modal(const st_PCG_SNAPSHOT *snap)
{
    char name[128];
    snprintf(name, sizeof(name), "%s###pcg_chars_load_dlg", _("Load Characters"));
    if (s_fl.load_req) {
        s_fl.load_req = false;
        if (s_fl.load_data) ImGui::OpenPopup(name);
    }
    s_fl.load_open = false;
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        if (s_fl.load_data && !s_fl.load_req) pv_files_load_drop(); /* modál zavřený jinak než tlačítky */
        return;
    }
    s_fl.load_open = true;
    ui_layout_push();
    bool close = false;

    char file_line[400];
    snprintf(file_line, sizeof(file_line), _("%s, %u B"), s_fl.load_name, (unsigned)s_fl.load_len);
    ImGui::TextUnformatted(file_line);
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP)));
    const char *labels[4] = {_("Format"), _("From"), _("Characters"), _("Palette")};
    if (ui_form_begin("pcg_chars_load_form", labels, 4)) {
        if (!s_fl.load_png) {
            ui_form_row(labels[0]);
            const char *fl[2] = {_("Binary by planes"), _("Binary by characters (24 bytes each)")};
            ImGui::SetNextItemWidth(ui_combo_fit_width(fl, 2));
            (void)ui_combo("##pcg_chars_load_fmt", &s_fl.load_fmt, fl, 2);
            ui_form_row(labels[1]);
            unsigned from = s_fl.load_from;
            if (ui_hex_field_prefixed("##pcg_chars_load_from", &from, 3)) s_fl.load_from = from > 0x3FFu ? 0x3FFu : from;
            ui_form_row(labels[2]);
            char cnt[64];
            snprintf(cnt, sizeof(cnt), "%u", (unsigned)(s_fl.load_len / PCG_EDIT_CHAR_BYTES));
            ImGui::TextUnformatted(cnt);
        } else {
            ui_form_row(labels[3]);
            pv_files_palette_row(snap, "##pcg_chars_load_pal", &s_fl.load_pal, false);
        }
        ui_form_end();
    }

    const bool blocked = pv_edit_blocked(snap);
    if (blocked) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_AMBER));
        ImGui::TextUnformatted(_("Unfreeze the view to edit."));
        ImGui::PopStyleColor();
    }
    const char *cancel_lbl = _L("Cancel##pcg_chars_load_cancel");
    const char *load_lbl = _L("Load##pcg_chars_load_ok");
    const char *buttons[2] = {cancel_lbl, load_lbl};
    ui_dialog_footer_begin(NULL, buttons, 2);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    ImGui::BeginDisabled(blocked);
    const bool load = ui_dialog_footer_button(load_lbl, UI_BUTTON_PRIMARY);
    ImGui::EndDisabled();
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;
    if (load && !close && !blocked) {
        close = true;
        (void)pv_files_load(snap, s_fl.load_data, s_fl.load_len, s_fl.load_png ? PCG_FILE_PNG : s_fl.load_fmt, s_fl.load_from, s_fl.load_pal, true,
                            NULL, NULL, NULL);
    }
    ui_layout_pop();
    if (close) {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
        s_fl.load_open = false;
        pv_files_load_drop();
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void pv_files_dialogs(const st_PCG_SNAPSHOT *snap)
{
    if (s_fl.load_dialog_req) {
        s_fl.load_dialog_req = false;
        pv_files_file_dialog(false);
    }
    pv_files_save_modal(snap);
    pv_files_load_modal(snap);
#ifndef MZTEST_HEADLESS
    if (ui_file_dialog_display(PCG_CHARS_SAVE_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk() && snap->valid) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            size_t len = 0;
            uint8_t *data = pv_files_encode(snap, s_fl.save_fmt, s_fl.save_from, (unsigned)s_fl.save_count, s_fl.save_pal, &len);
            if (data) (void)pv_export_write_file(path.c_str(), data, len);
            else pv_export_error(_("The character set could not be created."), path.c_str(), 0);
            g_free(data);
        }
        ImGuiFileDialog::Instance()->Close();
    }
    if (ui_file_dialog_display(PCG_CHARS_LOAD_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            pv_files_open_path(path.c_str());
        }
        ImGuiFileDialog::Instance()->Close();
    }
#else
    (void)pv_files_open_path; /* čtení souboru testy nespouštějí (nemají souborový dialog) */
#endif
    (void)ui_message_modal("pcg_chars_error", &s_fl.error_open, _("Load Failed"), s_fl.error_text);
#ifdef MZTEST_HEADLESS
    st_PCG_VIEW_UI_TEST *t = pv_test();
    t->chars_save_open = s_fl.save_open;
    t->chars_load_open = s_fl.load_open;
    t->chars_error_open = s_fl.error_open;
    snprintf(t->chars_error, sizeof(t->chars_error), "%s", s_fl.error_text);
#endif
}

#ifdef MZTEST_HEADLESS
extern "C" int pcg_view_ui_test_chars_load(const uint8_t *data, size_t len, int format, unsigned from, int pal_mode)
{
    const st_PCG_SNAPSHOT *snap = pv_edit_test_snap();
    if (!snap) return -1;
    snprintf(s_fl.load_name, sizeof(s_fl.load_name), "%s", "test.bin");
    return pv_files_load(snap, data, len, format, from, pal_mode, true, NULL, NULL, NULL);
}

extern "C" uint8_t *pcg_view_ui_test_chars_save(int format, unsigned from, unsigned count, int pal_mode, size_t *len)
{
    *len = 0;
    const st_PCG_SNAPSHOT *snap = pv_edit_test_snap();
    if (!snap || !snap->valid) return NULL;
    return pv_files_encode(snap, format, from, count, pal_mode, len);
}
#endif

#endif /* (MZARCH == 1500) || defined(MZTEST_HEADLESS) */
