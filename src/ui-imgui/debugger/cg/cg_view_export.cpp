/**
 * @file   cg_view_export.cpp
 * @brief  Tělo okna Character Generator: dialog Export (PNG, ASM, hex), souborové dialogy a zápis souboru.
 *
 * Obraz skládá cg_export_compose() (rozvržení, pořadí bitů, Ink a Paper jako na obrazovce),
 * kóduje png_encode_rgba(). Text ASM a hex skládá cg_file_export_text() (znaky výběru, sada
 * nebo celý zdroj; pořadí bitů výstupu podle volby); Copy ho dá do schránky systému. Dialog
 * každý snímek zjišťuje jen počet vyvážených znaků; text se skládá až při Copy a po potvrzení
 * souborového dialogu. Soubor se zapisuje přes g_fopen() (cesty UTF-8 i s diakritikou ve
 * Windows); chyba otevření, zápisu nebo zavření se ukáže modálem Export Failed, úspěch ve
 * stavovém řádku. Zápis souboru a modál chyby (cv_export_write_file(), cv_export_error())
 * používá i Save characters (cg_view_files.cpp) s titulkem Save Failed. V testech se souborový
 * dialog neotevírá (MZTEST_HEADLESS); skládání a kódování zkoušejí háčky cg_view_ui_test_export_png()
 * a cg_view_ui_test_export_text().
 *
 * Celý obsah souboru je pod `#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)`.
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

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include <glib.h>
#include <glib/gstdio.h>

#ifndef MZTEST_HEADLESS
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#endif

#include "emulator/debugger/cg/cg_file.h"
#include "emulator/debugger/png_encode.h"

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "ui-imgui/debugger/cg/cg_view_internal.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Klíč souborového dialogu exportu PNG (v aplikaci jedinečný). */
#define CG_EXPORT_FD_KEY "CgExportFch"
/** @brief Klíč souborového dialogu textového exportu (v aplikaci jedinečný). */
#define CG_TEXT_EXPORT_FD_KEY "CgTextExportFch"

#ifdef MZTEST_HEADLESS
/** @brief Snímek posledního kreslení dialogů (pro háček textového exportu). */
static const st_CG_SNAPSHOT *s_exp_last_snap;
#endif

/**
 * @brief Znaky textového exportu podle volby What (bez skládání textu).
 * @param snap Snímek.
 * @param what en_CV_EXPORT_TEXT_WHAT.
 * @param[out] f    Sada zobrazeného zdroje (platí při návratu > 0).
 * @param[out] s    Rozvržení (platí při návratu > 0).
 * @param[out] list Indexy znaků; místo pro @ref CG_CHARS_MAX položek.
 * @return Počet znaků; 0 = zdroj bez znaků nebo žádný znak k exportu.
 */
static unsigned cv_export_list(const st_CG_SNAPSHOT *snap, int what, st_CG_FONT *f, st_CG_SHEET *s, uint16_t list[CG_CHARS_MAX])
{
    if (!cv_layout(snap, f, s)) return 0;
    unsigned n = 0;
    if (what == CV_EXPORT_TEXT_SELECTION) {
        n = cv_edit_sel_list(s, f->chars, list);
    } else if (what == CV_EXPORT_TEXT_SET && s->sets == 2u) {
        const int first = cv_sel_first(s);
        if (first >= 0) {
            const unsigned set = (unsigned)first / s->per_set;
            for (unsigned i = 0; i < s->per_set; i++) list[n++] = (uint16_t)(set * s->per_set + i);
        }
    } else {
        for (unsigned i = 0; i < f->chars; i++) list[n++] = (uint16_t)i;
    }
    return n;
}

/**
 * @brief Kolik znaků by textový export vyvezl (rozhoduje, zda jsou Copy a Save... povolené); text neskládá.
 * @param snap Snímek.
 * @param what en_CV_EXPORT_TEXT_WHAT.
 * @return Počet znaků; 0 = nic k exportu.
 */
static unsigned cv_export_text_count(const st_CG_SNAPSHOT *snap, int what)
{
    st_CG_FONT f;
    st_CG_SHEET s;
    static uint16_t list[CG_CHARS_MAX];
    return cv_export_list(snap, what, &f, &s, list);
}

char *cv_export_text(const st_CG_SNAPSHOT *snap, int fmt, int what, bool bit7, const char *label, size_t *len)
{
    if (len) *len = 0;
#ifdef MZTEST_HEADLESS
    cv_test()->export_text_calls++;
#endif
    st_CG_FONT f;
    st_CG_SHEET s;
    static uint16_t list[CG_CHARS_MAX];
    const unsigned n = cv_export_list(snap, what, &f, &s, list);
    if (n == 0) return NULL;
    st_CG_TEXT_OPTS o;
    memset(&o, 0, sizeof(o));
    o.fmt = (fmt == CG_TEXT_HEX) ? CG_TEXT_HEX : CG_TEXT_ASM;
    o.order = bit7 ? CG_BIT7_LEFT : CG_BIT0_LEFT;
    o.layout.sets = s.sets;
    o.layout.per_set = s.per_set;
    o.layout.first_code = cv_source(snap)->first_code;
    o.label = label;
    const size_t need = cg_file_export_text(&f, list, n, &o, NULL, 0);
    if (need == 0) return NULL;
    char *text = (char *)g_malloc(need + 1u);
    (void)cg_file_export_text(&f, list, n, &o, text, need + 1u);
    if (len) *len = need;
    return text;
}

uint8_t *cv_export_encode(const st_CG_SNAPSHOT *snap, bool selection, unsigned scale, bool grid, size_t *len)
{
    *len = 0;
    st_CG_FONT f;
    st_CG_SHEET s;
    if (!cv_layout(snap, &f, &s)) return NULL;
    unsigned c0 = 0, r0 = 0, c1 = cg_sheet_cols(&s) - 1u, r1 = cg_sheet_rows(&s) - 1u;
    if (selection) {
        cv_sel_rect(&c0, &r0, &c1, &r1);
        if (c1 >= cg_sheet_cols(&s) || r1 >= cg_sheet_rows(&s)) return NULL;
    }
    const unsigned w = c1 - c0 + 1u, h = r1 - r0 + 1u;
    unsigned wp = 0, hp = 0;
    if (!cg_export_size(&s, c0, r0, w, h, scale, grid, &wp, &hp)) return NULL;
    uint8_t ink[4], paper[4];
    cv_colors(snap, ink, paper);
    const size_t size = (size_t)wp * hp * 4u;
    uint8_t *rgba = (uint8_t *)g_malloc(size);
    if (!cg_export_compose(&f, &s, c0, r0, w, h, ink, paper, scale, grid, rgba, size)) {
        g_free(rgba);
        return NULL;
    }
    uint8_t *png = png_encode_rgba(rgba, wp, hp, len);
    g_free(rgba);
    return png;
}

void cv_export_error(const char *title, const char *cause, const char *path, int err_no)
{
    st_CG_VIEW_UI *v = cv_ui();
    v->error_title = title;
    char file_line[400];
    snprintf(file_line, sizeof(file_line), _("File: %s"), path);
    char sys_line[200];
    snprintf(sys_line, sizeof(sys_line), _("System error: %s"), err_no ? g_strerror(err_no) : "-");
    snprintf(v->error_text, sizeof(v->error_text), "%s\n\n%s\n%s", cause, file_line, sys_line);
    v->error_open = true;
}

bool cv_write_file_raw(const char *path, const void *data, size_t len, int *stage, int *err_no)
{
    errno = 0;
    FILE *fp = g_fopen(path, "wb");
    if (!fp) {
        if (stage) *stage = 0;
        if (err_no) *err_no = errno;
        return false;
    }
    errno = 0;
    const size_t wr = fwrite(data, 1, len, fp);
    const int e_write = errno;
    if (wr != len) {
        fclose(fp);
        if (stage) *stage = 1;
        if (err_no) *err_no = e_write;
        return false;
    }
    errno = 0;
    if (fclose(fp) != 0) {
        if (stage) *stage = 2;
        if (err_no) *err_no = errno;
        return false;
    }
    return true;
}

void cv_saved_message(const char *path)
{
    gchar *base = g_path_get_basename(path);
    char msg[160];
    snprintf(msg, sizeof(msg), _("Saved to %s"), base);
    g_free(base);
    cv_status_message(msg, UI_STATUS_OK);
}

bool cv_export_write_file(const char *title, const char *path, const void *data, size_t len)
{
    int stage = 0, e = 0;
    if (!cv_write_file_raw(path, data, len, &stage, &e)) {
        if (stage == 0) cv_export_error(title, _("Cannot open the file for writing."), path, e);
        else if (stage == 1) cv_export_error(title, _("Writing to the file failed; the file may be incomplete."), path, e);
        else cv_export_error(title, _("Closing the file failed; the data may not be complete on the disk."), path, e);
        return false;
    }
    cv_saved_message(path);
    return true;
}

/**
 * @brief Složí export podle voleb dialogu a zapíše ho do souboru.
 * @param snap Snímek.
 * @param path Cílová cesta (UTF-8); NULL nebo prázdná = nic.
 */
static void cv_export_save(const st_CG_SNAPSHOT *snap, const char *path)
{
    if (!path || !path[0]) return;
    const st_CG_VIEW_UI *v = cv_ui();
    size_t len = 0;
    uint8_t *png = cv_export_encode(snap, v->exp_what == 1, (unsigned)v->exp_scale, v->exp_grid, &len);
    if (!png || len == 0) {
        if (png) g_free(png);
        cv_export_error(N_("Export Failed"), _("The PNG image could not be created."), path, 0);
        return;
    }
    (void)cv_export_write_file(N_("Export Failed"), path, png, len);
    g_free(png);
}

/** @brief Otevře souborový dialog pro uložení exportu (v testech nic). */
static void cv_export_open_file_dialog(void)
{
#ifndef MZTEST_HEADLESS
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.fileName = "chargen.png"; /* jméno souboru se nepřekládá */
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton |
                   ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_EXPORT, config);
    ImGuiFileDialog::Instance()->OpenDialog(CG_EXPORT_FD_KEY, _("Export characters"), ".png", config);
#endif
}

/**
 * @brief Otevře souborový dialog textového exportu (v testech nic); výchozí jméno = návěští + ".asm", u hex "chargen.txt".
 * @param asm_fmt true = ASM, false = hex.
 * @param label   Návěští ASM, jak ho uživatel napsal.
 */
static void cv_export_open_text_dialog(bool asm_fmt, const char *label)
{
#ifndef MZTEST_HEADLESS
    char lbl[32];
    cg_file_asm_label(label, lbl, sizeof(lbl));
    std::string file = asm_fmt ? std::string(lbl) + ".asm" : std::string("chargen.txt"); /* jméno souboru se nepřekládá */
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.fileName = file;
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton |
                   ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_EXPORT, config);
    ImGuiFileDialog::Instance()->OpenDialog(CG_TEXT_EXPORT_FD_KEY, _("Export characters"), asm_fmt ? ".asm" : ".txt", config);
#else
    (void)asm_fmt;
    (void)label;
#endif
}

/**
 * @brief Volby textového exportu ve formuláři: What, Bit order a u ASM Label (pod polem upravené návěští, když se liší).
 * @param snap    Snímek.
 * @param v       Stav těla.
 * @param asm_fmt true = ASM.
 * @param labels  Popisky řádků formuláře (Format, What, Bit order, Label), už přeložené.
 * @pre Uvnitř ui_form_begin() / ui_form_end().
 */
static void cv_export_text_rows(const st_CG_SNAPSHOT *snap, st_CG_VIEW_UI *v, bool asm_fmt, const char *const *labels)
{
    st_CG_FONT f;
    st_CG_SHEET s;
    const bool two = cv_layout(snap, &f, &s) && s.sets == 2u;
    ui_form_row(labels[1]);
    if (two) {
        const char *wl[3] = {_("Selection"), _("This set"), _("Everything")};
        (void)ui_segmented("##cg_exp_twhat", wl, 3, &v->exp_twhat);
        ui_test_mark("cg.export_twhat");
    } else {
        /* u jedné sady volba This set není: segment 1 = Everything */
        if (v->exp_twhat == CV_EXPORT_TEXT_SET) v->exp_twhat = CV_EXPORT_TEXT_ALL;
        const char *wl[2] = {_("Selection"), _("Everything")};
        int i = v->exp_twhat == CV_EXPORT_TEXT_ALL ? 1 : 0;
        if (ui_segmented("##cg_exp_twhat", wl, 2, &i)) v->exp_twhat = i ? CV_EXPORT_TEXT_ALL : CV_EXPORT_TEXT_SELECTION;
    }
    ui_form_row(labels[2]);
    const char *bl[2] = {_("Bit 0 left"), _("Bit 7 left")};
    (void)ui_segmented("##cg_exp_bit", bl, 2, &v->exp_bit7);
    if (asm_fmt) {
        ui_form_row(labels[3]);
        (void)ImGui::InputText("##cg_exp_label", v->exp_label, sizeof(v->exp_label));
        char lbl[32];
        cg_file_asm_label(v->exp_label, lbl, sizeof(lbl));
        if (strcmp(lbl, v->exp_label) != 0) {
            char hint[96];
            snprintf(hint, sizeof(hint), _("Label in the file: %s"), lbl);
            ui_form_hint(hint);
        }
    }
}

/**
 * @brief Modál Export: Format (PNG image, ASM source, Hex text); u PNG What, Scale a Grid, u textu What, Bit order a Label; Cancel, Copy a Save...
 *
 * Save... modál zavře a otevře souborový dialog; zápis proběhne po jeho potvrzení. Copy (jen
 * text) dá text do schránky systému a modál zavře. Esc a Cancel modál zavřou bez exportu
 * (okno zůstane otevřené).
 *
 * @param snap Snímek.
 */
static void cv_export_modal(const st_CG_SNAPSHOT *snap)
{
    st_CG_VIEW_UI *v = cv_ui();
    char name[128];
    snprintf(name, sizeof(name), "%s###cg_export_dlg", _("Export Characters"));
    if (v->export_req) {
        ImGui::OpenPopup(name);
        v->export_req = false;
        v->exp_bit7 = v->opts.file_bit7 ? 1 : 0;
        if (!v->exp_label[0]) snprintf(v->exp_label, sizeof(v->exp_label), "%s", "cg_chars");
    }
    v->export_open = false;
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        return;
    }
    v->export_open = true;
    ui_layout_push();
    bool close = false;
    const bool text_fmt = v->exp_format != CV_EXPORT_PNG;
    const char *labels[4] = {_("Format"), _("What"), text_fmt ? _("Bit order") : _("Scale"), text_fmt ? _("Label") : _("Options")};
    const int nlabels = (v->exp_format == CV_EXPORT_HEX) ? 3 : 4;
    if (ui_form_begin("cg_export_form", labels, nlabels)) {
        ui_form_row(labels[0]);
        const char *fl[3] = {_("PNG image"), _("ASM source"), _("Hex text")};
        (void)ui_segmented("##cg_exp_format", fl, 3, &v->exp_format);
        ui_test_mark("cg.export_format");
        if (v->exp_format == CV_EXPORT_PNG) {
            ui_form_row(labels[1]);
            const char *what[2] = {_("Whole sheet"), _("Selection")};
            (void)ui_segmented("##cg_exp_what", what, 2, &v->exp_what);
            ui_form_row(_("Scale"));
            const char *scales[CG_EXPORT_SCALE_MAX] = {"1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
            int si = v->exp_scale - 1;
            ImGui::SetNextItemWidth(ui_combo_fit_width(scales, (int)CG_EXPORT_SCALE_MAX));
            if (ui_combo("##cg_exp_scale", &si, scales, (int)CG_EXPORT_SCALE_MAX)) v->exp_scale = si + 1;
            ui_form_row(_("Options"));
            (void)ui_checkbox(_L("Grid##cg_exp_grid"), &v->exp_grid);
        } else {
            const char *tl[4] = {labels[0], labels[1], _("Bit order"), _("Label")};
            cv_export_text_rows(snap, v, v->exp_format == CV_EXPORT_ASM, tl);
        }
        ui_form_end();
    }
    /* textový export: je co exportovat? (výběr jen z prázdných míst = ne). Jen počet znaků; text
     * (u Everything tisíce řádků) se skládá až při Copy a po souborovém dialogu, ne každý snímek */
    const bool have_text = v->exp_format != CV_EXPORT_PNG && cv_export_text_count(snap, v->exp_twhat) > 0;
    const bool can_save = v->exp_format == CV_EXPORT_PNG || have_text;
    const bool can_copy = have_text;
    const char *cancel_lbl = _L("Cancel##cg_exp_cancel");
    const char *copy_lbl = _L("Copy##cg_exp_copy");
    const char *save_lbl = _L("Save...##cg_exp_save");
    const char *buttons[3] = {cancel_lbl, copy_lbl, save_lbl};
    ui_dialog_footer_begin(NULL, buttons, 3);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    ImGui::BeginDisabled(!can_copy);
    const bool copy = ui_dialog_footer_button(copy_lbl, UI_BUTTON_DEFAULT);
    ImGui::EndDisabled();
    ui_test_mark("cg.export_copy");
    ImGui::BeginDisabled(!can_save);
    const bool save = ui_dialog_footer_button(save_lbl, UI_BUTTON_PRIMARY);
    ImGui::EndDisabled();
    ui_test_mark("cg.export_save");
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;
    if (copy && !close && can_copy) {
        close = true;
        char *text = cv_export_text(snap, v->exp_format == CV_EXPORT_HEX ? CG_TEXT_HEX : CG_TEXT_ASM, v->exp_twhat, v->exp_bit7 != 0, v->exp_label, NULL);
        if (text) {
            ImGui::SetClipboardText(text);
            v->opts.file_bit7 = v->exp_bit7;
            cv_status_message(_("Copied to the clipboard."), UI_STATUS_OK);
        } else {
            cv_status_message(_("There are no characters to export."), UI_STATUS_WARN);
        }
        g_free(text);
    }
    if (save && !close && can_save) {
        close = true;
        if (v->exp_format == CV_EXPORT_PNG) {
            cv_export_open_file_dialog();
        } else {
            v->opts.file_bit7 = v->exp_bit7;
            cv_export_open_text_dialog(v->exp_format == CV_EXPORT_ASM, v->exp_label);
        }
    }
    ui_layout_pop();
    if (close) {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
        v->export_open = false;
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void cv_export_dialogs(const st_CG_SNAPSHOT *snap)
{
    st_CG_VIEW_UI *v = cv_ui();
    cv_export_modal(snap);
#ifndef MZTEST_HEADLESS
    if (ui_file_dialog_display(CG_EXPORT_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk() && snap->valid) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            cv_export_save(snap, path.c_str());
        }
        ImGuiFileDialog::Instance()->Close();
    }
    if (ui_file_dialog_display(CG_TEXT_EXPORT_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk() && snap->valid) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            size_t len = 0;
            char *text = cv_export_text(snap, v->exp_format == CV_EXPORT_HEX ? CG_TEXT_HEX : CG_TEXT_ASM, v->exp_twhat, v->exp_bit7 != 0, v->exp_label, &len);
            if (text) (void)cv_export_write_file(N_("Export Failed"), path.c_str(), text, len);
            else cv_export_error(N_("Export Failed"), _("There are no characters to export."), path.c_str(), 0);
            g_free(text);
        }
        ImGuiFileDialog::Instance()->Close();
    }
#else
    s_exp_last_snap = snap;
    (void)cv_export_save;
#endif
    (void)ui_message_modal("cg_export_error", &v->error_open, _(v->error_title ? v->error_title : N_("Export Failed")), v->error_text);
}

#ifdef MZTEST_HEADLESS
extern "C" char *cg_view_ui_test_export_text(int fmt, int what, bool bit7, const char *label)
{
    if (!s_exp_last_snap) return NULL;
    return cv_export_text(s_exp_last_snap, fmt, what, bit7, label, NULL);
}
#endif

#endif /* defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS) */
