/**
 * @file   cg_view_files.cpp
 * @brief  Tělo okna Character Generator: Save characters a Load characters (binární soubor, tělo MZF, arch PNG).
 *
 * Save ukládá zobrazený zdroj (i jen ke čtení) jako holá binární data (rozsah znaků, pořadí bitů)
 * nebo jako arch PNG pevného tvaru, který jde načíst zpět. Load čte soubor (nejvýš 4 MB) do
 * paměti okna a ukáže modál s volbami a náhledem; načtení jde cestou jednorázové úpravy
 * editoru (cv_edit_op_start() a cv_edit_op_finish()): jeden zápis do stroje a jeden krok undo.
 * Data skládá a kontroluje čistý modul cg_file; PNG kóduje png_encode_rgba() a dekóduje
 * SDL3_image. Rozměr PNG se ověří z hlavičky IHDR před dekódováním a znovu z povrchu před
 * alokací bodů.
 *
 * V testech (MZTEST_HEADLESS) se souborové dialogy neotevírají a textura náhledu se nevytváří;
 * cestu tlačítek bez dialogů zkoušejí háčky cg_view_ui_test_chars_load(),
 * cg_view_ui_test_chars_save(), cg_view_ui_test_load_open() a cg_view_ui_test_open_path() (čtení
 * souboru z disku jako po souborovém dialogu).
 *
 * Celý obsah souboru je pod `#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)`.
 *
 * @par Vlákna
 * Jen UI vlákno. Obsah načítaného souboru vlastní tento soubor (uvolní ho zavření modálu,
 * cv_files_reset() a nové načtení).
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

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include <glib.h>
#include <glib/gstdio.h>

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

#ifndef MZTEST_HEADLESS
#include <SDL3/SDL_opengl.h>

#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#endif

#include "emulator/debugger/cg/cg_file.h"
#include "emulator/debugger/png_encode.h"

#include "libs/imgui/imgui.h"

#include "i18n.h"
#include "ui-imgui/debugger/cg/cg_view_internal.h"
#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Klíč souborového dialogu Save characters (v aplikaci jedinečný). */
#define CG_CHARS_SAVE_FD_KEY "CgCharsSaveFch"
/** @brief Klíč souborového dialogu Load characters (v aplikaci jedinečný). */
#define CG_CHARS_LOAD_FD_KEY "CgCharsLoadFch"
/** @brief Největší soubor, který Load characters přečte (4 MB). */
#define CG_CHARS_FILE_MAX (4u * 1024u * 1024u)
/** @brief Formát Save characters: holá binární data. */
#define CV_SAVE_BINARY 0
/** @brief Formát Save characters: arch PNG. */
#define CV_SAVE_PNG 1

/**
 * @brief Stav souborů sady znaků okna.
 *
 * Invarianty: `data != NULL` právě když je soubor načtený pro modál Load Characters (`len > 0`);
 * `png_rgba` je NULL, nebo nese `png_w * png_h` bodů RGBA dekódovaného obrázku (jen u PNG).
 * Paměť `data` a `png_rgba` vlastní tento soubor (g_free()).
 */
typedef struct st_CV_FILES {
    bool save_req;     /**< otevřít modál Save Characters při příštím kreslení */
    bool save_open;    /**< modál Save Characters je otevřený */
    int save_fmt;      /**< CV_SAVE_BINARY nebo CV_SAVE_PNG */
    unsigned save_from; /**< první ukládaný znak (index ve zdroji) */
    int save_count;    /**< počet ukládaných znaků */
    int save_bit7;     /**< pořadí bitů souboru (1 = bit 7 vlevo) */
    bool save_dialog;  /**< po Save... se má otevřít souborový dialog */
    bool load_dialog_req; /**< otevřít souborový dialog Load při příštím kreslení */
    bool load_req;     /**< otevřít modál Load Characters při příštím kreslení */
    bool load_open;    /**< modál Load Characters je otevřený */
    bool defaults;     /**< při příštím kreslení modálu nastavit výchozí volby podle snímku */
    uint8_t *data;     /**< obsah souboru */
    size_t len;        /**< délka obsahu */
    char name[256];    /**< jméno souboru (bez cesty) */
    bool png;          /**< obsah začíná signaturou PNG */
    uint8_t *png_rgba; /**< dekódovaný obrázek (jen PNG s vyhovujícím rozměrem) */
    unsigned png_w, png_h; /**< rozměr obrázku (i nevyhovující) */
    int png_state;     /**< CG_FILE_OK, CG_FILE_ERR_PNG_SIZE, nebo -1 = obrázek nejde přečíst */
    char png_msg[256]; /**< chyba SDL při nečitelném obrázku */
    bool mzf_ok;       /**< obsah má platnou hlavičku MZF */
    en_CG_FILE_ERR mzf_err; /**< výsledek cg_file_mzf_parse() */
    st_CG_FILE_MZF mzf; /**< hlavička MZF (platí při `mzf_ok`) */
    st_CV_LOAD lo;     /**< volby modálu */
    bool count_auto;   /**< počet znaků sleduje největší možný (uživatel ho neměnil) */
    bool error_open;   /**< modál Load Failed je otevřený */
    char error_text[640]; /**< text modálu Load Failed */
    st_CV_TEX tex;     /**< textura náhledu */
    st_CV_LOAD tex_key; /**< volby, ze kterých je textura náhledu */
    bool tex_valid;    /**< textura odpovídá `tex_key` */
} st_CV_FILES;

/** @brief Stav souborů sady znaků (jediné okno). */
static st_CV_FILES s_fl;
/** @brief Pracovní data náhledu (zkušební načtení do tvaru cíle). */
static uint8_t s_prev_data[CG_SRC_BYTES_MAX];
/** @brief Body náhledu (arch 256 x 128). */
static uint8_t s_prev_rgba[CG_FILE_PNG_W * CG_FILE_PNG_H_MAX * 4u];
#ifdef MZTEST_HEADLESS
/** @brief Snímek posledního kreslení (pro háčky testů). */
static const st_CG_SNAPSHOT *s_last_snap;
#endif

/* ================================================================
 * Pomocné funkce
 * ================================================================ */

/**
 * @brief Tvar zobrazeného zdroje pro modul cg_file.
 * @param snap Snímek.
 * @param[out] t     Tvar (sady, znaků v sadě, kód prvního znaku).
 * @param[out] order Pořadí bitů zdroje; smí být NULL.
 * @return false = zdroj nemá znaky.
 */
static bool cv_files_layout(const st_CG_SNAPSHOT *snap, st_CG_FILE_LAYOUT *t, en_CG_BITORDER *order)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    if (!snap->valid || !src->available) return false;
    const unsigned chars = src->bytes / CG_CHAR_BYTES;
    if (chars < 1u || chars > CG_CHARS_MAX) return false;
    t->sets = (src->sets == 2u && chars >= 2u) ? 2u : 1u;
    t->per_set = chars / t->sets;
    t->first_code = src->first_code;
    if (order) *order = src->order;
    return true;
}

/**
 * @brief Popis znaku cíle jako v archu ("1:41" u dvou sad, "041" u jedné).
 * @param snap Snímek. @param t Tvar. @param ch Index znaku. @param buf Výstup. @param size Velikost.
 */
static void cv_files_desc(const st_CG_SNAPSHOT *snap, const st_CG_FILE_LAYOUT *t, unsigned ch, char *buf, size_t size)
{
    st_CG_SHEET s;
    memset(&s, 0, sizeof(s));
    s.sets = t->sets;
    s.per_set = t->per_set;
    cv_code_text(cv_source(snap), &s, ch, buf, size);
}

/**
 * @brief Pole znaku: u dvou sad přepínač Set 1 | Set 2 a kód v sadě, u jedné sady index.
 * @param id    ID prvku.
 * @param index Index znaku ve zdroji (oříznutý do sady).
 * @param t     Tvar zdroje.
 * @return true = hodnota se změnila.
 */
static bool cv_files_char_field(const char *id, unsigned *index, const st_CG_FILE_LAYOUT *t)
{
    const unsigned chars = t->sets * t->per_set;
    if (*index >= chars) *index = chars - 1u;
    bool changed = false;
    ImGui::PushID(id);
    if (t->sets == 2u) {
        int set = (int)(*index / t->per_set);
        unsigned code = t->first_code + *index % t->per_set;
        const char *sl[2] = {_("Set 1"), _("Set 2")};
        /* přepínač jen v šířce popisků: za ním je na řádku ještě pole kódu (jinak modál s automatickou
           velikostí roste každý snímek) */
        ImGui::SetNextItemWidth(ui_segmented_fit_width(sl, 2));
        if (ui_segmented("##set", sl, 2, &set)) changed = true;
        ImGui::SameLine();
        if (ui_hexdec_field("##code", &code, t->first_code + t->per_set - 1u)) changed = true;
        if (code < t->first_code) code = t->first_code;
        if (code > t->first_code + t->per_set - 1u) code = t->first_code + t->per_set - 1u;
        *index = (unsigned)set * t->per_set + (code - t->first_code);
    } else {
        unsigned v = *index;
        if (ui_hexdec_field("##index", &v, chars - 1u)) changed = true;
        *index = v < chars ? v : chars - 1u;
    }
    ImGui::PopID();
    return changed;
}

/**
 * @brief Otevře modál Load Failed s textem.
 * @param reason Přeložený text.
 */
static void cv_files_fail(const char *reason)
{
    snprintf(s_fl.error_text, sizeof(s_fl.error_text), "%s", reason);
    s_fl.error_open = true;
}

/**
 * @brief Text pro uživatele okna (přeložený), nebo anglický msgid (odpověď MCP).
 * @param msgid Anglický text označený N_().
 * @param tr    true = přeložit.
 * @return Text; platí jako výsledek gettext(). Formátovací řetězec zůstává formátem msgid
 *         (G_GNUC_FORMAT, kontrola argumentů překladačem).
 */
static const char *cv_files_tr(const char *msgid, bool tr) G_GNUC_FORMAT(1);
static const char *cv_files_tr(const char *msgid, bool tr)
{
    return tr ? _(msgid) : msgid;
}

/**
 * @brief Text chyby načtení podle kódu.
 * @param e    Kód (en_CG_FILE_ERR).
 * @param info Vadný bod PNG; smí být NULL.
 * @param w    Šířka obrázku (PNG_SIZE).
 * @param h    Výška obrázku (PNG_SIZE).
 * @param tr   true = přeložený text (okno); false = anglický msgid (MCP).
 * @param buf  Výstup.
 * @param size Velikost výstupu.
 */
static void cv_files_err_text(int e, const st_CG_FILE_PNG_INFO *info, unsigned w, unsigned h, bool tr, char *buf, size_t size)
{
    switch (e) {
        case CG_FILE_ERR_EMPTY:
            snprintf(buf, size, "%s", cv_files_tr(N_("The file is empty."), tr));
            break;
        case CG_FILE_ERR_OFFSET:
            snprintf(buf, size, "%s", cv_files_tr(N_("There is no whole character at this position."), tr));
            break;
        case CG_FILE_ERR_COUNT:
            snprintf(buf, size, "%s", cv_files_tr(N_("The file does not contain that many characters from this position."), tr));
            break;
        case CG_FILE_ERR_RANGE:
            snprintf(buf, size, "%s", cv_files_tr(N_("The characters do not fit into the target."), tr));
            break;
        case CG_FILE_ERR_MAP:
            snprintf(buf, size, "%s", cv_files_tr(N_("The data do not hold a whole character generator from this position."), tr));
            break;
        case CG_FILE_ERR_MZF_HEADER:
            snprintf(buf, size, "%s", cv_files_tr(N_("The file is shorter than an MZF header."), tr));
            break;
        case CG_FILE_ERR_MZF_SIZE:
            snprintf(buf, size, "%s", cv_files_tr(N_("The body size in the MZF header does not match the file."), tr));
            break;
        case CG_FILE_ERR_MZF_ADDR:
            snprintf(buf, size, "%s", cv_files_tr(N_("The address is outside the MZF body."), tr));
            break;
        case CG_FILE_ERR_PNG_SIZE:
            snprintf(buf, size, cv_files_tr(N_("The image must be 256 dots wide and 8 to 128 dots high in multiples of 8 (it is %u x %u)."), tr), w, h);
            break;
        case CG_FILE_ERR_PNG_ALPHA:
            snprintf(buf, size, cv_files_tr(N_("The dot at %u, %u is partly transparent."), tr), info ? info->x : 0u, info ? info->y : 0u);
            break;
        case CG_FILE_ERR_PNG_COLOR:
            snprintf(buf, size, cv_files_tr(N_("The dot at %u, %u has the color #%06X; only black and white are allowed."), tr), info ? info->x : 0u,
                     info ? info->y : 0u, info ? ((unsigned)info->r << 16) | ((unsigned)info->g << 8) | info->b : 0u);
            break;
        default:
            snprintf(buf, size, "%s", "");
            break;
    }
}

/* ================================================================
 * PNG
 * ================================================================ */

/**
 * @brief Rozměr obrázku z hlavičky PNG (signatura a první blok IHDR) bez dekódování.
 * @param data Obsah. @param len Délka.
 * @param[out] w Šířka (jen při true). @param[out] h Výška (jen při true).
 * @return true = data začínají signaturou PNG a blokem IHDR.
 */
static bool cv_files_png_header_size(const uint8_t *data, size_t len, uint32_t *w, uint32_t *h)
{
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!data || len < 24 || memcmp(data, sig, sizeof(sig)) != 0 || memcmp(data + 12, "IHDR", 4) != 0) return false;
    *w = ((uint32_t)data[16] << 24) | ((uint32_t)data[17] << 16) | ((uint32_t)data[18] << 8) | data[19];
    *h = ((uint32_t)data[20] << 24) | ((uint32_t)data[21] << 16) | ((uint32_t)data[22] << 8) | data[23];
    return true;
}

/**
 * @brief Začínají data signaturou PNG?
 * @param data Obsah. @param len Délka.
 * @return true = PNG.
 */
static bool cv_files_is_png(const uint8_t *data, size_t len)
{
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    return data && len >= 8 && memcmp(data, sig, 8) == 0;
}

/**
 * @brief Dekóduje PNG přes SDL3_image do bodů RGBA (těsné řádky).
 *
 * Obrázek, jehož hlavička IHDR hlásí jiný rozměr než arch, se vůbec nedekóduje (malý soubor může
 * hlásit obří rozměr); po dekódování se rozměr ověří znovu před převodem a alokací bodů.
 *
 * @param data Obsah. @param len Délka.
 * @param[out] w Šířka (i při nevhodném rozměru). @param[out] h Výška (i při nevhodném rozměru).
 * @param[out] bad_size true = jiný rozměr než arch (návrat NULL).
 * @return Body (uvolnit g_free()); NULL při nevhodném rozměru nebo nečitelném obrázku (SDL_GetError()).
 */
static uint8_t *cv_files_png_decode(const uint8_t *data, size_t len, unsigned *w, unsigned *h, bool *bad_size)
{
    *w = *h = 0;
    *bad_size = false;
    uint32_t hw = 0, hh = 0;
    if (cv_files_png_header_size(data, len, &hw, &hh) && !cg_file_png_size_ok(hw, hh)) {
        *w = hw;
        *h = hh;
        *bad_size = true;
        return NULL;
    }
    SDL_IOStream *io = SDL_IOFromConstMem(data, len);
    if (!io) return NULL;
    SDL_Surface *s = IMG_Load_IO(io, true); /* true = io se zavře */
    if (!s) return NULL;
    if (s->w <= 0 || s->h <= 0 || !cg_file_png_size_ok((unsigned)s->w, (unsigned)s->h)) {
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

/* ================================================================
 * Uložení
 * ================================================================ */

/**
 * @brief Složí obsah souboru Save characters ze zobrazeného zdroje.
 * @param snap   Snímek.
 * @param fmt    CV_SAVE_BINARY nebo CV_SAVE_PNG.
 * @param from   První znak (Binary).
 * @param count  Počet znaků (Binary).
 * @param bit7   Pořadí bitů souboru (Binary).
 * @param[out] len Délka.
 * @return Data (uvolnit g_free()); NULL = zdroj bez znaků, rozsah mimo sadu nebo chyba kódování.
 */
static uint8_t *cv_files_encode(const st_CG_SNAPSHOT *snap, int fmt, unsigned from, unsigned count, bool bit7, size_t *len)
{
    *len = 0;
    st_CG_FONT f;
    st_CG_SHEET s;
    if (!cv_layout(snap, &f, &s)) return NULL;
    if (fmt == CV_SAVE_PNG) {
        unsigned w = 0, h = 0;
        if (!cg_file_png_size(f.chars, &w, &h)) return NULL;
        if (!cg_file_png_compose(&f, s_prev_rgba, sizeof(s_prev_rgba))) return NULL;
        s_fl.tex_valid = false; /* buffer náhledu se použil jinak */
        return png_encode_rgba(s_prev_rgba, w, h, len);
    }
    if (count == 0 || from >= f.chars || count > f.chars - from) return NULL;
    const size_t bytes = (size_t)count * CG_CHAR_BYTES;
    uint8_t *out = (uint8_t *)g_malloc(bytes);
    if (!cg_file_bin_save(&f, from, count, bit7 ? CG_BIT7_LEFT : CG_BIT0_LEFT, out, bytes)) {
        g_free(out);
        return NULL;
    }
    *len = bytes;
    return out;
}

uint8_t *cv_files_save_encode(const st_CG_SNAPSHOT *snap, bool png, unsigned from, unsigned count, bool bit7, size_t *len)
{
    return cv_files_encode(snap, png ? CV_SAVE_PNG : CV_SAVE_BINARY, from, count, bit7, len);
}

/**
 * @brief Tvoří znaky výběru souvislou řadu indexů?
 * @param snap Snímek.
 * @param[out] first První znak řady.
 * @param[out] n     Počet znaků řady.
 * @return true = výběr má znaky a jdou po sobě.
 */
static bool cv_files_sel_range(const st_CG_SNAPSHOT *snap, unsigned *first, unsigned *n)
{
    st_CG_FONT f;
    st_CG_SHEET s;
    if (!cv_layout(snap, &f, &s)) return false;
    static uint16_t list[CG_CHARS_MAX];
    const unsigned cnt = cv_edit_sel_list(&s, f.chars, list);
    if (cnt == 0) return false;
    for (unsigned i = 1; i < cnt; i++)
        if (list[i] != list[0] + i) return false;
    *first = list[0];
    *n = cnt;
    return true;
}

/** @brief Otevře souborový dialog Save characters (v testech nic). */
static void cv_files_save_dialog(void)
{
#ifndef MZTEST_HEADLESS
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.countSelectionMax = 1;
    config.fileName = (s_fl.save_fmt == CV_SAVE_PNG) ? "chargen-sheet.png" : "chargen.bin"; /* jméno souboru se nepřekládá */
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton |
                   ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_MEMORY, config);
    ImGuiFileDialog::Instance()->OpenDialog(CG_CHARS_SAVE_FD_KEY, _("Save characters"), (s_fl.save_fmt == CV_SAVE_PNG) ? ".png" : ".bin", config);
#endif
}

/**
 * @brief Modál Save Characters: Format, u Binary From, Count, rychlé volby rozsahu a Bit order; Cancel a Save...
 * @param snap Snímek.
 */
static void cv_files_save_modal(const st_CG_SNAPSHOT *snap)
{
    char name[128];
    snprintf(name, sizeof(name), "%s###cg_chars_save_dlg", _("Save Characters"));
    st_CG_FILE_LAYOUT t;
    const bool have = cv_files_layout(snap, &t, NULL);
    if (s_fl.save_req) {
        s_fl.save_req = false;
        if (have) {
            s_fl.save_bit7 = cv_ui()->opts.file_bit7 ? 1 : 0;
            s_fl.save_from = 0;
            s_fl.save_count = (int)(t.sets * t.per_set);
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
    bool close = !have;
    if (have) {
        const unsigned chars = t.sets * t.per_set;
        const char *labels[5] = {_("Format"), _("From"), _("Count"), _("Range"), _("Bit order")};
        if (ui_form_begin("cg_chars_save_form", labels, 5)) {
            ui_form_row(labels[0]);
            const char *fl[2] = {_("Binary"), _("PNG sheet (32 characters per row)")};
            (void)ui_segmented("##cg_chars_save_fmt", fl, 2, &s_fl.save_fmt);
            ui_test_mark("cg.chars_save_fmt");
            if (s_fl.save_fmt == CV_SAVE_BINARY) {
                ui_form_row(labels[1]);
                (void)cv_files_char_field("cg_chars_save_from", &s_fl.save_from, &t);
                ui_form_row(labels[2]);
                const int max = (int)(chars - s_fl.save_from);
                if (s_fl.save_count > max) s_fl.save_count = max;
                if (s_fl.save_count < 1) s_fl.save_count = 1;
                char range[32];
                snprintf(range, sizeof(range), "1 - %d", max);
                (void)ui_stepper_int("##cg_chars_save_count", &s_fl.save_count, 1, max, 1, range);
                ui_form_row(labels[3]);
                if (ui_button(_L("Everything##cg_chars_save_all"), UI_BUTTON_DEFAULT)) {
                    s_fl.save_from = 0;
                    s_fl.save_count = (int)chars;
                }
                if (t.sets == 2u) {
                    ImGui::SameLine();
                    if (ui_button(_L("Set 1##cg_chars_save_set1"), UI_BUTTON_DEFAULT)) {
                        s_fl.save_from = 0;
                        s_fl.save_count = (int)t.per_set;
                    }
                    ImGui::SameLine();
                    if (ui_button(_L("Set 2##cg_chars_save_set2"), UI_BUTTON_DEFAULT)) {
                        s_fl.save_from = t.per_set;
                        s_fl.save_count = (int)t.per_set;
                    }
                }
                ImGui::SameLine();
                unsigned sf = 0, sn = 0;
                const bool sel_ok = cv_files_sel_range(snap, &sf, &sn);
                ImGui::BeginDisabled(!sel_ok);
                if (ui_button(_L("Selection##cg_chars_save_sel"), UI_BUTTON_DEFAULT) && sel_ok) {
                    s_fl.save_from = sf;
                    s_fl.save_count = (int)sn;
                }
                ImGui::EndDisabled();
                if (!sel_ok && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ui_tooltip_show(_("The selection is not a continuous range of characters."));
                ui_form_row(labels[4]);
                const char *bl[2] = {_("Bit 0 left"), _("Bit 7 left")};
                (void)ui_segmented("##cg_chars_save_bit", bl, 2, &s_fl.save_bit7);
                ui_form_hint(_("Bit 0 left: emulator ROM files and MZ-800 memory. Bit 7 left: PCG-700 and MZ-1500 data and many other tools."));
                ui_form_row_wide();
                char sz[64];
                snprintf(sz, sizeof(sz), _("File size: %u B"), (unsigned)s_fl.save_count * CG_CHAR_BYTES);
                ImGui::TextUnformatted(sz);
            } else {
                ui_form_row_wide();
                unsigned w = 0, h = 0;
                (void)cg_file_png_size(chars, &w, &h);
                char info[160];
                snprintf(info, sizeof(info), _("Black and white image %u x %u dots; it can be loaded back."), w, h);
                ImGui::TextUnformatted(info);
            }
            ui_form_end();
        }
    }
    const char *cancel_lbl = _L("Cancel##cg_chars_save_cancel");
    const char *save_lbl = _L("Save...##cg_chars_save_ok");
    const char *buttons[2] = {cancel_lbl, save_lbl};
    ui_dialog_footer_begin(NULL, buttons, 2);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    const bool save = ui_dialog_footer_button(save_lbl, UI_BUTTON_PRIMARY);
    ui_test_mark("cg.chars_save_go");
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;
    if (save && !close) {
        close = true;
        if (s_fl.save_fmt == CV_SAVE_BINARY) cv_ui()->opts.file_bit7 = s_fl.save_bit7;
        s_fl.save_dialog = true;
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

/* ================================================================
 * Načtení
 * ================================================================ */

/** @brief Uvolní obsah načítaného souboru a dekódovaný obrázek. */
static void cv_files_load_drop(void)
{
    g_free(s_fl.data);
    g_free(s_fl.png_rgba);
    s_fl.data = NULL;
    s_fl.png_rgba = NULL;
    s_fl.len = 0;
    s_fl.png = false;
    s_fl.tex_valid = false;
}

/**
 * @brief Vyhodnotí volby binárních dat: úsek dat (celý soubor, nebo tělo MZF), volby modulu a jejich kontrolu.
 * @param data Obsah souboru. @param len Délka.
 * @param lo   Volby. @param t Tvar cíle.
 * @param[out] base Začátek úseku. @param[out] blen Délka úseku.
 * @param[out] o    Volby pro cg_file_bin_*().
 * @param[out] n    Počet znaků k načtení (0 při chybě).
 * @return Výsledek kontroly.
 *
 * Počet `lo->count` 0 u map CG_FILE_MAP_LINEAR = největší počet, který dovolí data od pozice
 * a cíl od `lo->to` (jako počet modálu, dokud ho uživatel nezmění).
 */
static en_CG_FILE_ERR cv_files_bin_resolve(const uint8_t *data, size_t len, const st_CV_LOAD *lo, const st_CG_FILE_LAYOUT *t, const uint8_t **base,
                                           size_t *blen, st_CG_FILE_BIN *o, unsigned *n)
{
    *n = 0;
    *base = data;
    *blen = len;
    memset(o, 0, sizeof(*o));
    o->offset = lo->pos;
    o->count = lo->count;
    o->to = lo->to;
    o->map = (en_CG_FILE_MAP)lo->map;
    o->order = lo->bit7 ? CG_BIT7_LEFT : CG_BIT0_LEFT;
    if (lo->mzf) {
        st_CG_FILE_MZF m;
        const en_CG_FILE_ERR e = cg_file_mzf_parse(data, len, &m);
        if (e != CG_FILE_OK) return e;
        *base = data + CG_FILE_MZF_HEADER;
        *blen = m.fsize;
        if (lo->by_address) {
            size_t off = 0;
            if (!cg_file_mzf_addr_offset(&m, lo->pos, &off)) return CG_FILE_ERR_MZF_ADDR;
            o->offset = off;
        }
    }
    if (o->count == 0 && o->map == CG_FILE_MAP_LINEAR) {
        const unsigned chars = t->sets * t->per_set;
        const unsigned room = lo->to < chars ? chars - lo->to : 0u;
        const unsigned avail = cg_file_bin_avail(*blen, o->offset);
        o->count = avail < room ? avail : room;
        /* jako modál: nejméně 1, kontrola pak řekne skutečný důvod (pozice nebo cíl), ne "prázdný soubor" */
        if (o->count == 0) o->count = 1;
    }
    return cg_file_bin_check(*blen, o, t, n);
}

int cv_files_load_run(const st_CG_SNAPSHOT *snap, const uint8_t *data, size_t len, bool png, const st_CV_LOAD *lo, bool tr, unsigned *n_out,
                      unsigned *changed, char *reason, size_t rsize)
{
    *n_out = 0;
    *changed = 0;
    reason[0] = '\0';
    st_CG_FILE_LAYOUT t;
    if (!data || len == 0 || !cv_files_layout(snap, &t, NULL)) return CV_LOAD_UNREADABLE;
    st_CG_DATA d;
    const int blocked = cv_edit_op_start(snap, &d);
    if (blocked != CG_EDIT_OK) {
        /* důvod se ohlásí: modál, ze kterého se načítalo, pak nezmizí beze slova */
        cv_status_message(cv_edit_blocked_text(blocked), UI_STATUS_WARN);
        return CV_LOAD_BLOCKED;
    }
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    unsigned n = 0;
    en_CG_FILE_ERR e;
    st_CG_FILE_PNG_INFO info;
    memset(&info, 0, sizeof(info));
    unsigned w = 0, h = 0;
    if (png) {
        bool bad_size = false;
        uint8_t *rgba = cv_files_png_decode(data, len, &w, &h, &bad_size);
        if (!rgba && !bad_size) {
            snprintf(reason, rsize, cv_files_tr(N_("The file is not a PNG image that can be read (%s)."), tr), SDL_GetError());
            return CV_LOAD_UNREADABLE;
        }
        if (!rgba) {
            e = CG_FILE_ERR_PNG_SIZE;
        } else {
            e = cg_file_png_load(rgba, w, h, (size_t)w * 4u, lo->to, &d, &ch, &n, &info);
            g_free(rgba);
        }
    } else {
        const uint8_t *base = NULL;
        size_t blen = 0;
        st_CG_FILE_BIN o;
        e = cv_files_bin_resolve(data, len, lo, &t, &base, &blen, &o, &n);
        if (e == CG_FILE_OK) e = cg_file_bin_load(base, blen, &o, &t, &d, &ch, &n);
    }
    if (e != CG_FILE_OK) {
        cv_files_err_text(e, &info, w, h, tr, reason, rsize);
        return (int)e;
    }
    *n_out = n;
    if (cg_charset_count(&ch) == 0) {
        cv_status_message(_("The characters already match the file."), UI_STATUS_WARN);
        if (!png) cv_ui()->opts.file_bit7 = lo->bit7 ? 1 : 0;
        return (int)CG_FILE_OK;
    }
    if (!cv_edit_op_finish(snap, &ch, N_("Load characters"))) return CV_LOAD_WRITE_FAILED;
    *changed = cg_charset_count(&ch);
    char m[128];
    snprintf(m, sizeof(m), _("Characters loaded: %u."), n);
    cv_status_message(m, UI_STATUS_OK);
    if (!png) cv_ui()->opts.file_bit7 = lo->bit7 ? 1 : 0;
    return (int)CG_FILE_OK;
}

/**
 * @brief Provede načtení z modálu (cv_files_load_run()); důvod chyby obsahu nebo voleb ukáže modálem Load Failed.
 *
 * Žádný změněný znak = jen zpráva ve stavovém řádku. Při úspěchu se u binárních dat uloží
 * pořadí bitů do volby `file_bit7`.
 *
 * @param snap Snímek.
 * @param data Obsah souboru. @param len Délka.
 * @param png  Obsah je PNG (platí jen `lo->to`).
 * @param lo   Volby.
 * @return Jako cv_files_load_run(): en_CG_FILE_ERR; @ref CV_LOAD_UNREADABLE (u nečitelného PNG
 *         s modálem Load Failed); @ref CV_LOAD_WRITE_FAILED (stav ve stavovém řádku);
 *         @ref CV_LOAD_BLOCKED (důvod z cv_edit_blocked_text() ve stavovém řádku).
 */
static int cv_files_load_apply(const st_CG_SNAPSHOT *snap, const uint8_t *data, size_t len, bool png, const st_CV_LOAD *lo)
{
    char reason[512];
    unsigned n = 0, changed = 0;
    const int rc = cv_files_load_run(snap, data, len, png, lo, true, &n, &changed, reason, sizeof(reason));
    if (reason[0]) cv_files_fail(reason);
    return rc;
}

/**
 * @brief Převezme obsah souboru pro modál Load Characters: druh (PNG podle signatury), hlavička MZF, dekódování PNG.
 * @param data Obsah (převezme vlastnictví; g_malloc()).
 * @param len  Délka.
 * @param name Jméno souboru (bez cesty).
 */
static void cv_files_load_prepare(uint8_t *data, size_t len, const char *name)
{
    cv_files_load_drop();
    s_fl.data = data;
    s_fl.len = len;
    snprintf(s_fl.name, sizeof(s_fl.name), "%s", name);
    s_fl.png = cv_files_is_png(data, len);
    s_fl.png_state = CG_FILE_OK;
    s_fl.png_msg[0] = '\0';
    s_fl.png_w = s_fl.png_h = 0;
    if (s_fl.png) {
        bool bad_size = false;
        s_fl.png_rgba = cv_files_png_decode(data, len, &s_fl.png_w, &s_fl.png_h, &bad_size);
        if (!s_fl.png_rgba) {
            s_fl.png_state = bad_size ? (int)CG_FILE_ERR_PNG_SIZE : -1;
            snprintf(s_fl.png_msg, sizeof(s_fl.png_msg), "%s", SDL_GetError());
        }
    }
    s_fl.mzf_err = cg_file_mzf_parse(data, len, &s_fl.mzf);
    s_fl.mzf_ok = s_fl.mzf_err == CG_FILE_OK;
    s_fl.defaults = true;
    s_fl.load_req = true;
}

/**
 * @brief Má jméno souboru příponu obrazu pásky (.mzf, .m12, .mzt bez ohledu na velikost písmen)?
 * @param name Jméno.
 * @return true = přípona obrazu pásky.
 */
static bool cv_files_tape_ext(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    return g_ascii_strcasecmp(dot, ".mzf") == 0 || g_ascii_strcasecmp(dot, ".m12") == 0 || g_ascii_strcasecmp(dot, ".mzt") == 0;
}

/**
 * @brief Úsek binárních dat podle voleb (celý soubor, nebo tělo MZF) bez kontroly voleb.
 * @param[out] blen Délka úseku.
 * @return Začátek úseku.
 */
static const uint8_t *cv_files_bin_area(size_t *blen)
{
    if (s_fl.lo.mzf && s_fl.mzf_ok) {
        *blen = s_fl.mzf.fsize;
        return s_fl.data + CG_FILE_MZF_HEADER;
    }
    *blen = s_fl.len;
    return s_fl.data;
}

/**
 * @brief Offset prvního znaku v úseku podle voleb (adresa MZF převedená na offset).
 * @param[out] off Offset.
 * @return false = adresa mimo tělo MZF.
 */
static bool cv_files_bin_offset(size_t *off)
{
    if (s_fl.lo.mzf && s_fl.mzf_ok && s_fl.lo.by_address) return cg_file_mzf_addr_offset(&s_fl.mzf, s_fl.lo.pos, off);
    *off = s_fl.lo.pos;
    return true;
}

/**
 * @brief Výchozí volby modálu Load Characters podle souboru a cíle.
 *
 * Read as MZF body jen u přípony obrazu pásky s platnou hlavičkou; pořadí bitů z volby
 * `file_bit7`; By display code, když cíl má kód prvního znaku nenulový a data ho umožňují;
 * cílový znak = první znak výběru, když data nesou méně znaků než cíl, jinak 0.
 *
 * @param snap Snímek.
 */
static void cv_files_load_defaults(const st_CG_SNAPSHOT *snap)
{
    memset(&s_fl.lo, 0, sizeof(s_fl.lo));
    s_fl.lo.bit7 = cv_ui()->opts.file_bit7 != 0;
    s_fl.lo.mzf = s_fl.mzf_ok && cv_files_tape_ext(s_fl.name);
    s_fl.lo.map = CG_FILE_MAP_LINEAR;
    s_fl.count_auto = true;
    st_CG_FILE_LAYOUT t;
    if (!cv_files_layout(snap, &t, NULL) || s_fl.png) return;
    const unsigned chars = t.sets * t.per_set;
    size_t blen = 0;
    (void)cv_files_bin_area(&blen);
    const unsigned avail = cg_file_bin_avail(blen, 0);
    if (t.first_code != 0) {
        st_CV_LOAD by = s_fl.lo;
        by.map = CG_FILE_MAP_BY_CODE;
        const uint8_t *base;
        size_t bl;
        st_CG_FILE_BIN o;
        unsigned n;
        if (cv_files_bin_resolve(s_fl.data, s_fl.len, &by, &t, &base, &bl, &o, &n) == CG_FILE_OK) s_fl.lo.map = CG_FILE_MAP_BY_CODE;
    }
    if (avail < chars) {
        st_CG_FONT f;
        st_CG_SHEET s;
        const int first = cv_layout(snap, &f, &s) ? cv_sel_first(&s) : -1;
        s_fl.lo.to = first > 0 ? (unsigned)first : 0u;
    }
}

/**
 * @brief Srovná volby modálu s daty a cílem: Read as, Take, počet znaků (sleduje největší možný, dokud ho uživatel nezmění).
 * @param t Tvar cíle.
 */
static void cv_files_load_sanitize(const st_CG_FILE_LAYOUT *t)
{
    const unsigned chars = t->sets * t->per_set;
    if (!s_fl.mzf_ok) s_fl.lo.mzf = false;
    if (!s_fl.lo.mzf) s_fl.lo.by_address = false;
    if (s_fl.lo.to >= chars) s_fl.lo.to = chars - 1u;
    size_t blen = 0, off = 0;
    (void)cv_files_bin_area(&blen);
    const unsigned avail = cv_files_bin_offset(&off) ? cg_file_bin_avail(blen, off) : 0u;
    const bool by_code_ok = t->first_code != 0 || avail >= t->sets * 256u;
    if (!by_code_ok) s_fl.lo.map = CG_FILE_MAP_LINEAR;
    unsigned max = chars - s_fl.lo.to;
    if (avail < max) max = avail;
    if (max == 0) max = 1;
    if (s_fl.count_auto || s_fl.lo.count > max || s_fl.lo.count == 0) s_fl.lo.count = max;
}

/**
 * @brief Zkušební načtení do pomocných dat ve tvaru cíle: náhled a výsledek kontroly voleb.
 * @param snap Snímek.
 * @param[out] pf  Sada znaků náhledu (platí při OK).
 * @param[out] n   Počet znaků k načtení.
 * @param[out] info Vadný bod PNG.
 * @return Výsledek kontroly (u nečitelného PNG -1).
 */
static int cv_files_preview(const st_CG_SNAPSHOT *snap, st_CG_FONT *pf, unsigned *n, st_CG_FILE_PNG_INFO *info)
{
    *n = 0;
    st_CG_FILE_LAYOUT t;
    en_CG_BITORDER order;
    if (!cv_files_layout(snap, &t, &order)) return (int)CG_FILE_ERR_RANGE;
    const unsigned chars = t.sets * t.per_set;
    memset(s_prev_data, 0, (size_t)chars * CG_CHAR_BYTES);
    st_CG_DATA d = {s_prev_data, chars, order};
    en_CG_FILE_ERR e;
    unsigned first = 0;
    if (s_fl.png) {
        if (s_fl.png_state != CG_FILE_OK) return s_fl.png_state;
        e = cg_file_png_load(s_fl.png_rgba, s_fl.png_w, s_fl.png_h, (size_t)s_fl.png_w * 4u, s_fl.lo.to, &d, NULL, n, info);
        first = s_fl.lo.to;
    } else {
        const uint8_t *base = NULL;
        size_t blen = 0;
        st_CG_FILE_BIN o;
        e = cv_files_bin_resolve(s_fl.data, s_fl.len, &s_fl.lo, &t, &base, &blen, &o, n);
        if (e == CG_FILE_OK) e = cg_file_bin_load(base, blen, &o, &t, &d, NULL, n);
        first = s_fl.lo.map == CG_FILE_MAP_BY_CODE ? 0u : s_fl.lo.to;
    }
    if (e != CG_FILE_OK) {
        *n = 0;
        return (int)e;
    }
    pf->data = s_prev_data + (size_t)first * CG_CHAR_BYTES;
    pf->chars = *n;
    pf->order = order;
    return (int)CG_FILE_OK;
}

/**
 * @brief Nahraje obraz náhledu do textury (vytvoří ji, při změně rozměru zruší a vytvoří znovu); v testech nic.
 * @param rgba Body. @param w Šířka. @param h Výška.
 */
static void cv_files_tex_upload(const uint8_t *rgba, unsigned w, unsigned h)
{
#ifdef MZTEST_HEADLESS
    (void)rgba;
    (void)w;
    (void)h;
#else
    st_CV_TEX *t = &s_fl.tex;
    if (t->failed) return;
    if (t->tex && (t->w != w || t->h != h)) cv_tex_release(t);
    GLuint tex = (GLuint)t->tex;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (!tex) {
        glGenTextures(1, &tex);
        if (!tex) {
            t->failed = true;
            return;
        }
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        glBindTexture(GL_TEXTURE_2D, 0);
        t->tex = (unsigned)tex;
        t->w = w;
        t->h = h;
    } else {
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
#endif
}

/**
 * @brief Náhled znaků, které se načtou: arch 32 znaků v řádku, bílá na černé, zvětšení 2x (při nedostatku místa 1x).
 * @param pf Sada náhledu.
 */
static void cv_files_preview_draw(const st_CG_FONT *pf)
{
    unsigned w = 0, h = 0;
    if (!cg_file_png_size(pf->chars, &w, &h)) return;
    if (!s_fl.tex_valid || memcmp(&s_fl.tex_key, &s_fl.lo, sizeof(s_fl.lo)) != 0) {
        if (cg_file_png_compose(pf, s_prev_rgba, sizeof(s_prev_rgba))) cv_files_tex_upload(s_prev_rgba, w, h);
        s_fl.tex_key = s_fl.lo;
        s_fl.tex_valid = true;
    }
    const float avail_h = ImGui::GetMainViewport()->Size.y * 0.45f;
    const float us = ui_scale_get();
    const float scale = ((float)h * 2.0f * us <= avail_h) ? 2.0f : 1.0f;
    const ImVec2 size(floorf((float)w * scale * us), floorf((float)h * scale * us));
#ifndef MZTEST_HEADLESS
    if (s_fl.tex.tex) {
        ui_draw_sampler_nearest_begin(ImGui::GetWindowDrawList());
        ImGui::Image((ImTextureID)(intptr_t)s_fl.tex.tex, size);
        ui_draw_sampler_nearest_end(ImGui::GetWindowDrawList());
        return;
    }
#endif
    ImGui::Dummy(size);
}

/**
 * @brief Modál Load Characters: soubor, volby (binární data nebo PNG), náhled, souhrn; Cancel a Load.
 * @param snap Snímek.
 */
static void cv_files_load_modal(const st_CG_SNAPSHOT *snap)
{
    char name[128];
    snprintf(name, sizeof(name), "%s###cg_chars_load_dlg", _("Load Characters"));
    if (s_fl.load_req) {
        s_fl.load_req = false;
        if (s_fl.data) ImGui::OpenPopup(name);
    }
    s_fl.load_open = false;
#ifdef MZTEST_HEADLESS
    st_CG_VIEW_UI_TEST *tt = cv_test();
    tt->load_err = 0;
    tt->load_n = 0;
    tt->load_preview_chars = 0;
    tt->load_preview_dot00 = -1;
    tt->load_rest = 0;
#endif
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        if (s_fl.data && !s_fl.load_req) cv_files_load_drop(); /* modál zavřený jinak než tlačítky */
        return;
    }
    s_fl.load_open = true;
    if (s_fl.defaults) {
        s_fl.defaults = false;
        cv_files_load_defaults(snap);
    }
    ui_layout_push();
    bool close = false;
    st_CG_FILE_LAYOUT t;
    const bool have = cv_files_layout(snap, &t, NULL);
    const unsigned chars = have ? t.sets * t.per_set : 0u;
    if (have) cv_files_load_sanitize(&t);

    char line[400];
    snprintf(line, sizeof(line), "%s", s_fl.name);
    ImGui::TextUnformatted(line);
    ImGui::SameLine();
    snprintf(line, sizeof(line), _("%u B"), (unsigned)s_fl.len);
    ImGui::TextDisabled("%s", line);
    if (s_fl.png && s_fl.png_state == CG_FILE_OK) {
        snprintf(line, sizeof(line), _("%u x %u dots = %u characters"), s_fl.png_w, s_fl.png_h, s_fl.png_h / 8u * CG_FILE_SHEET_COLS);
        ImGui::TextUnformatted(line);
    }
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP)));

    if (have) {
        const char *labels[6] = {_("Read as"), _("Position"), _("Bit order"), _("Take"), _("Count"), _("To")};
        if (ui_form_begin("cg_chars_load_form", labels, 6)) {
            if (!s_fl.png) {
                ui_form_row(labels[0]);
                int read_as = s_fl.lo.mzf ? 1 : 0;
                const char *rl[2] = {_("Raw file"), _("MZF body")};
                if (s_fl.mzf_ok) {
                    if (ui_segmented("##cg_load_read_as", rl, 2, &read_as)) {
                        s_fl.lo.mzf = read_as == 1;
                        s_fl.lo.pos = 0;
                        s_fl.lo.by_address = false;
                    }
                } else {
                    ImGui::BeginDisabled(true);
                    (void)ui_segmented("##cg_load_read_as", rl, 2, &read_as);
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        char why[256];
                        cv_files_err_text(s_fl.mzf_err, NULL, 0, 0, true, why, sizeof(why));
                        ui_tooltip_show(why);
                    }
                }
                if (s_fl.lo.mzf) {
                    ui_form_row_wide();
                    snprintf(line, sizeof(line), _("Load address 0x%04X, size 0x%04X, start 0x%04X"), s_fl.mzf.fstrt, s_fl.mzf.fsize, s_fl.mzf.fexec);
                    ImGui::TextDisabled("%s", line);
                }
                ui_form_row(labels[1]);
                if (s_fl.lo.mzf) {
                    int pm = s_fl.lo.by_address ? 1 : 0;
                    const char *pl[2] = {_("Offset in body"), _("Address")};
                    ImGui::SetNextItemWidth(ui_segmented_fit_width(pl, 2)); /* za přepínačem je pole a tlačítka posunu */
                    if (ui_segmented("##cg_load_pos_mode", pl, 2, &pm)) {
                        s_fl.lo.by_address = pm == 1;
                        s_fl.lo.pos = s_fl.lo.by_address ? s_fl.mzf.fstrt : 0u;
                    }
                    ImGui::SameLine();
                }
                unsigned pos = s_fl.lo.pos;
                if (ui_hex_field_prefixed("##cg_load_pos", &pos, s_fl.lo.by_address ? 4 : 6)) s_fl.lo.pos = pos;
                ui_test_mark("cg.load_offset");
                static const int k_steps[4] = {-8, -1, 1, 8};
                static const char *const k_step_lbl[4] = {"-8##cg_load_m8", "-1##cg_load_m1", "+1##cg_load_p1", "+8##cg_load_p8"};
                static const char *const k_step_mark[4] = {"cg.load_m8", "cg.load_m1", "cg.load_p1", "cg.load_p8"};
                size_t blen = 0;
                (void)cv_files_bin_area(&blen);
                for (int i = 0; i < 4; i++) {
                    ImGui::SameLine();
                    if (ui_button(k_step_lbl[i], UI_BUTTON_DEFAULT)) {
                        long lo_lim = 0, hi_lim = blen > 0 ? (long)blen - 1 : 0;
                        if (s_fl.lo.by_address) {
                            lo_lim = s_fl.mzf.fstrt;
                            hi_lim = (long)s_fl.mzf.fstrt + (long)s_fl.mzf.fsize - 1;
                        }
                        long v = (long)s_fl.lo.pos + k_steps[i];
                        if (v < lo_lim) v = lo_lim;
                        if (v > hi_lim) v = hi_lim;
                        s_fl.lo.pos = (uint32_t)v;
                    }
                    ui_test_mark(k_step_mark[i]);
                }
                ui_form_row(labels[2]);
                int bit = s_fl.lo.bit7 ? 1 : 0;
                const char *bl[2] = {_("Bit 0 left"), _("Bit 7 left")};
                if (ui_segmented("##cg_load_bit", bl, 2, &bit)) s_fl.lo.bit7 = bit == 1;
                ui_test_mark("cg.load_bit");
                cv_files_load_sanitize(&t);
                size_t off = 0;
                const unsigned avail = cv_files_bin_offset(&off) ? cg_file_bin_avail(blen, off) : 0u;
                if (t.first_code != 0 || avail >= t.sets * 256u) {
                    ui_form_row(labels[3]);
                    const char *tl[2] = {_("In file order"), _("By display code")};
                    (void)ui_segmented("##cg_load_take", tl, 2, &s_fl.lo.map);
                }
                if (s_fl.lo.map == CG_FILE_MAP_LINEAR) {
                    ui_form_row(labels[4]);
                    unsigned max = chars - s_fl.lo.to;
                    if (avail < max) max = avail;
                    if (max == 0) max = 1;
                    int cnt = (int)s_fl.lo.count;
                    char range[32];
                    snprintf(range, sizeof(range), "1 - %u", max);
                    if (ui_stepper_int("##cg_load_count", &cnt, 1, (int)max, 1, range)) {
                        s_fl.lo.count = (unsigned)cnt;
                        s_fl.count_auto = false;
                    }
                    ui_form_row(labels[5]);
                    if (cv_files_char_field("cg_load_to", &s_fl.lo.to, &t)) cv_files_load_sanitize(&t);
                }
            } else {
                ui_form_row(labels[5]);
                (void)cv_files_char_field("cg_load_to", &s_fl.lo.to, &t);
            }
            ui_form_end();
        }
    }

    /* náhled a souhrn, nebo chyba voleb */
    st_CG_FONT pf;
    memset(&pf, 0, sizeof(pf));
    unsigned n = 0;
    st_CG_FILE_PNG_INFO info;
    memset(&info, 0, sizeof(info));
    const int err = have ? cv_files_preview(snap, &pf, &n, &info) : (int)CG_FILE_ERR_RANGE;
    unsigned rest = 0;
    if (!s_fl.png && err == CG_FILE_OK) {
        size_t blen = 0, off = 0;
        (void)cv_files_bin_area(&blen);
        if (cv_files_bin_offset(&off) && off < blen) rest = (unsigned)((blen - off) % CG_CHAR_BYTES);
    }
    if (err == CG_FILE_OK) {
        ImGui::TextUnformatted(_("Preview: if the characters look mirrored, switch the bit order."));
        cv_files_preview_draw(&pf);
        char d0[16], d1[16];
        const unsigned first = (!s_fl.png && s_fl.lo.map == CG_FILE_MAP_BY_CODE) ? 0u : s_fl.lo.to;
        cv_files_desc(snap, &t, first, d0, sizeof(d0));
        cv_files_desc(snap, &t, first + n - 1u, d1, sizeof(d1));
        snprintf(line, sizeof(line), ngettext("%u character will be loaded into %s - %s.", "%u characters will be loaded into %s - %s.", n), n, d0, d1);
        ImGui::TextUnformatted(line);
        if (rest) {
            snprintf(line, sizeof(line),
                     ngettext("The data do not end on a character boundary; the last %u byte is not used.",
                              "The data do not end on a character boundary; the last %u bytes are not used.", rest),
                     rest);
            ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_AMBER));
            ImGui::TextUnformatted(line);
            ImGui::PopStyleColor();
        }
#ifdef MZTEST_HEADLESS
        tt->load_msg[0] = '\0';
#endif
    } else {
        if (!have) {
            /* zdroj během otevřeného modálu zmizel (odpojená karta, neplatný snímek): skutečný důvod,
             * ne chyba voleb, ke které by se kontrola bez cíle dostala */
            snprintf(line, sizeof(line), "%s", snap->valid ? cv_unavailable_text(cv_ui()->opts.source) : _("Character data is not available."));
        } else if (err == -1) {
            snprintf(line, sizeof(line), _("The file is not a PNG image that can be read (%s)."), s_fl.png_msg);
        } else {
            cv_files_err_text(err, &info, s_fl.png_w, s_fl.png_h, true, line, sizeof(line));
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_RED_TEXT));
        ImGui::TextUnformatted(line);
        ImGui::PopStyleColor();
#ifdef MZTEST_HEADLESS
        snprintf(tt->load_msg, sizeof(tt->load_msg), "%s", line);
#endif
    }
    const int blocked = cv_edit_blocked(snap);
    if (blocked != CG_EDIT_OK && have) {
        /* bez cíle už důvod řekl řádek výše (zákaz by jen opakoval "data nejsou") */
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_AMBER));
        ImGui::TextUnformatted(cv_edit_blocked_text(blocked));
        ImGui::PopStyleColor();
    }
#ifdef MZTEST_HEADLESS
    tt->load_err = err;
    tt->load_n = n;
    tt->load_mzf_ok = s_fl.mzf_ok;
    tt->load_mzf = s_fl.lo.mzf;
    tt->load_rest = rest;
    tt->load_preview_chars = err == CG_FILE_OK ? pf.chars : 0u;
    tt->load_preview_dot00 = (err == CG_FILE_OK && pf.chars > 0) ? (cg_glyph_dot(&pf, 0, 0, 0) ? 1 : 0) : -1;
#endif
    const bool can_load = err == CG_FILE_OK && blocked == CG_EDIT_OK;
    const char *cancel_lbl = _L("Cancel##cg_chars_load_cancel");
    const char *load_lbl = _L("Load##cg_chars_load_ok");
    const char *buttons[2] = {cancel_lbl, load_lbl};
    ui_dialog_footer_begin(NULL, buttons, 2);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    ImGui::BeginDisabled(!can_load);
    const bool load = ui_dialog_footer_button(load_lbl, UI_BUTTON_PRIMARY);
    ImGui::EndDisabled();
    ui_test_mark("cg.load_go");
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;
    if (load && !close && can_load) {
        /* selže-li zápis do stroje (-2) nebo editace mezitím nejde (-3; důvod ve stavovém řádku),
         * modál zůstane otevřený */
        const int rc = cv_files_load_apply(snap, s_fl.data, s_fl.len, s_fl.png, &s_fl.lo);
        if (rc != -2 && rc != CV_LOAD_BLOCKED) close = true;
    }
    ui_layout_pop();
    if (close) {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
        s_fl.load_open = false;
        cv_files_load_drop();
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

/**
 * @brief Přečte nejvýš @ref CG_CHARS_FILE_MAX + 1 bajtů souboru (víc není potřeba k poznání příliš velkého souboru).
 *
 * Čte po blocích přes g_fopen() (cesty UTF-8), takže ani soubor, jehož velikost g_stat() nezjistí
 * (nebo který mezitím narostl), nenačte celý do paměti.
 *
 * @param path Cesta (UTF-8).
 * @param[out] out Obsah (uvolnit g_free()); při chybě NULL.
 * @param[out] len Přečtených bajtů (nejvýš @ref CG_CHARS_FILE_MAX + 1).
 * @param[out] err_no errno chyby otevření nebo čtení (0 = bez chyby).
 * @return true = přečteno (i prázdný soubor); false = soubor nejde otevřít nebo číst.
 */
static bool cv_files_read_limited(const char *path, uint8_t **out, size_t *len, int *err_no)
{
    *out = NULL;
    *len = 0;
    *err_no = 0;
    errno = 0;
    FILE *fp = g_fopen(path, "rb");
    if (!fp) {
        *err_no = errno;
        return false;
    }
    const size_t cap = (size_t)CG_CHARS_FILE_MAX + 1u;
    size_t size = 64u * 1024u;
    uint8_t *buf = (uint8_t *)g_malloc(size);
    size_t n = 0;
    for (;;) {
        if (n == size) {
            size = size * 2u < cap ? size * 2u : cap;
            buf = (uint8_t *)g_realloc(buf, size);
        }
        errno = 0;
        const size_t rd = fread(buf + n, 1, size - n, fp);
        n += rd;
        if (n >= cap) break;
        if (rd == 0) {
            if (ferror(fp)) {
                *err_no = errno ? errno : EIO;
                fclose(fp);
                g_free(buf);
                return false;
            }
            break; /* konec souboru */
        }
    }
    fclose(fp);
    *out = buf;
    *len = n;
    return true;
}

/*
 * cv_files_read_path() (kontrakt v cg_view_internal.h): velikost se nejdřív zkusí zjistit
 * g_stat() (rychlé odmítnutí velkého souboru); obsah se čte vždy s mezí
 * (cv_files_read_limited()), i když g_stat() selže.
 */
int cv_files_read_path(const char *path, uint8_t **out, size_t *len, int *err_no)
{
    *out = NULL;
    *len = 0;
    *err_no = 0;
    GStatBuf st;
    if (g_stat(path, &st) == 0 && (guint64)st.st_size > CG_CHARS_FILE_MAX) return 2;
    uint8_t *contents = NULL;
    size_t n = 0;
    if (!cv_files_read_limited(path, &contents, &n, err_no)) return 1;
    if (n > CG_CHARS_FILE_MAX) {
        g_free(contents);
        return 2;
    }
    *out = contents;
    *len = n;
    return 0;
}

bool cv_files_is_png_data(const uint8_t *data, size_t len)
{
    return cv_files_is_png(data, len);
}

/**
 * @brief Přečte vybraný soubor (nejvýš 4 MB, cv_files_read_path()) a připraví modál Load Characters.
 *
 * Předchozí načtená data zahodí (cv_files_load_drop()). Soubor větší než 4 MB, chybu čtení
 * a prázdný soubor ukáže modálem Load Failed (cv_files_fail()); jinak data předá
 * cv_files_load_prepare() se jménem souboru bez adresáře.
 *
 * @param path Cesta (UTF-8).
 * @pre Vlákno UI.
 */
static void cv_files_open_path(const char *path)
{
    cv_files_load_drop();
    uint8_t *contents = NULL;
    size_t n = 0;
    int err_no = 0;
    const int rd = cv_files_read_path(path, &contents, &n, &err_no);
    if (rd == 2) {
        cv_files_fail(_("The file is larger than 4 MB."));
        return;
    }
    if (rd != 0) {
        char reason[400];
        snprintf(reason, sizeof(reason), "%s %s", _("Cannot read the file."), err_no ? g_strerror(err_no) : "");
        cv_files_fail(reason);
        return;
    }
    if (n == 0) {
        g_free(contents);
        cv_files_fail(_("The file is empty."));
        return;
    }
    gchar *base = g_path_get_basename(path);
    cv_files_load_prepare((uint8_t *)contents, n, base);
    g_free(base);
}

/** @brief Otevře souborový dialog Load characters (v testech nic). */
static void cv_files_load_dialog(void)
{
#ifndef MZTEST_HEADLESS
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_MEMORY, config);
    ImGuiFileDialog::Instance()->OpenDialog(CG_CHARS_LOAD_FD_KEY, _("Load characters"), ".bin,.rom,.dat,.mzf,.m12,.png,.*", config);
#endif
}

/* ================================================================
 * Rozhraní těla okna
 * ================================================================ */

void cv_files_buttons(const st_CG_SNAPSHOT *snap)
{
    const int blocked = cv_edit_blocked(snap);
    const char *load_tip = blocked == CG_EDIT_OK ? _("Load characters") : cv_edit_blocked_text(blocked);
    if (ui_toolbar_icon_button("##cg_chars_load", ICON_LC_FILE_INPUT, _("Load characters"), blocked == CG_EDIT_OK, load_tip)) s_fl.load_dialog_req = true;
    ui_test_mark("cg.chars_load");
    st_CG_FILE_LAYOUT t;
    if (ui_toolbar_icon_button("##cg_chars_save", ICON_LC_FILE_OUTPUT, _("Save characters"), cv_files_layout(snap, &t, NULL), _("Save characters")))
        s_fl.save_req = true;
    ui_test_mark("cg.chars_save");
}

void cv_files_dialogs(const st_CG_SNAPSHOT *snap)
{
#ifdef MZTEST_HEADLESS
    s_last_snap = snap;
#endif
    if (s_fl.load_dialog_req) {
        s_fl.load_dialog_req = false;
        cv_files_load_dialog();
    }
    cv_files_save_modal(snap);
    if (s_fl.save_dialog) {
        s_fl.save_dialog = false;
        cv_files_save_dialog();
    }
    cv_files_load_modal(snap);
#ifndef MZTEST_HEADLESS
    if (ui_file_dialog_display(CG_CHARS_SAVE_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk() && snap->valid) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            size_t len = 0;
            uint8_t *data = cv_files_encode(snap, s_fl.save_fmt, s_fl.save_from, (unsigned)s_fl.save_count, s_fl.save_bit7 != 0, &len);
            if (data) (void)cv_export_write_file(N_("Save Failed"), path.c_str(), data, len);
            else cv_export_error(N_("Save Failed"), _("The character set could not be created."), path.c_str(), 0);
            g_free(data);
        }
        ImGuiFileDialog::Instance()->Close();
    }
    if (ui_file_dialog_display(CG_CHARS_LOAD_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            cv_files_open_path(path.c_str());
        }
        ImGuiFileDialog::Instance()->Close();
    }
#endif
    (void)ui_message_modal("cg_chars_error", &s_fl.error_open, _("Load Failed"), s_fl.error_text);
#ifdef MZTEST_HEADLESS
    st_CG_VIEW_UI_TEST *t = cv_test();
    t->chars_save_open = s_fl.save_open;
    t->chars_load_open = s_fl.load_open;
    t->chars_error_open = s_fl.error_open;
    snprintf(t->chars_error, sizeof(t->chars_error), "%s", s_fl.error_text);
#endif
}

int cv_files_dialog(void)
{
    if (s_fl.save_req || s_fl.save_open) return 1;
    if (s_fl.load_req || s_fl.load_open) return 2;
    if (s_fl.error_open) return 3;
    if (s_fl.save_dialog || s_fl.load_dialog_req) return 4;
    return 0;
}

void cv_files_reset(void)
{
    cv_files_load_drop();
    cv_tex_release(&s_fl.tex);
    s_fl.save_req = s_fl.save_open = s_fl.save_dialog = false;
    s_fl.load_dialog_req = s_fl.load_req = s_fl.load_open = false;
    s_fl.error_open = false;
    s_fl.error_text[0] = '\0';
}

#ifdef MZTEST_HEADLESS
extern "C" int cg_view_ui_test_chars_load(const uint8_t *data, size_t len, const st_CG_TEST_LOAD *o)
{
    if (!s_last_snap) return -1;
    st_CV_LOAD lo;
    memset(&lo, 0, sizeof(lo));
    lo.mzf = o->mzf;
    lo.by_address = o->by_address;
    lo.pos = o->pos;
    lo.count = o->count;
    lo.to = o->to;
    lo.map = o->map;
    lo.bit7 = o->bit7;
    return cv_files_load_apply(s_last_snap, data, len, cv_files_is_png(data, len), &lo);
}

extern "C" uint8_t *cg_view_ui_test_chars_save(int format, unsigned from, unsigned count, bool bit7, size_t *len)
{
    *len = 0;
    if (!s_last_snap) return NULL;
    return cv_files_encode(s_last_snap, format, from, count, bit7, len);
}

extern "C" void cg_view_ui_test_load_open(const uint8_t *data, size_t len, const char *name)
{
    cv_files_load_prepare((uint8_t *)g_memdup2(data, len), len, name);
}

extern "C" void cg_view_ui_test_open_path(const char *path)
{
    cv_files_open_path(path);
}
#endif

#endif /* defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS) */
