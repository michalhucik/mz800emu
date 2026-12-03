/**
 * @file   cg_view_rom.cpp
 * @brief  Tělo okna Character Generator: nabídka CG-ROM (návrat úprav, kopie do CG-RAM, uložení, uživatelská ROM).
 *
 * Tlačítko `CG-ROM` v řadě 1 lišty otevírá nabídku:
 * - `Revert selection` a `Revert everything` vrátí znaky CG-ROM stroje na data nainstalované
 *   ROM (`cgrom_orig` snímku); jdou jen se zobrazeným zdrojem CG-ROM (krok undo patří cíli
 *   CG-ROM a editor dovoluje vracet jen kroky zobrazeného zdroje);
 * - `Copy to CG-RAM` (jen MZ-800) zkopíruje znaky CG-ROM do CG-RAM; cílem je jiný zdroj, než
 *   může být zobrazený, proto jde přes cv_edit_op_start_to() a krok undo dostane značku CG-RAM;
 * - `Save as ROM...` uloží CG-ROM stroje jako soubor 4096 bajtů v pořadí emulátoru (levý bod
 *   v bitu 0);
 * - `Use as user-defined ROM...` uloží dolní ROM, CG-ROM a horní ROM jako jeden soubor 16 KB
 *   (cg_window_rom_image()) a nastaví ho jako uživatelskou ROM (cg_window_use_as_user_rom());
 *   zakázané ve Freeze (obraz by spojil zmrazenou CG-ROM s živým monitorem; Save as ROM ve Freeze
 *   jde a bere zmrazená data) a s ROM z CMT hacku (cg_window_user_rom_plan()); potvrzení řekne,
 *   když akce změní uloženou variantu patche CMT hacku z Custom.
 *
 * Všechny zápisy do stroje jdou cestou jednorázové úpravy editoru: jeden zápis přes lepidlo,
 * jeden krok undo; selhání zápisu nechá stroj i zásobník undo beze změny (důvod ve stavovém řádku).
 *
 * V testech (MZTEST_HEADLESS) se souborové dialogy neotevírají; cestu bez dialogů zkoušejí
 * háčky cg_view_ui_test_rom_save(), cg_view_ui_test_rom_image() a cg_view_ui_test_use_as_user_rom().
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

#include <stdio.h>
#include <string.h>
#include <string>

#include <glib.h>

#ifndef MZTEST_HEADLESS
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#endif

#include "emulator/debugger/cg/cg_file.h"

#include "libs/imgui/imgui.h"

#include "i18n.h"
#include "ui-imgui/debugger/cg/cg_view_internal.h"
#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Klíč souborového dialogu Save as ROM (v aplikaci jedinečný). */
#define CG_ROM_SAVE_FD_KEY "CgRomSaveFch"
/** @brief Klíč souborového dialogu Use as user-defined ROM (v aplikaci jedinečný). */
#define CG_ROM_USER_FD_KEY "CgRomUserFch"
/** @brief Velikost CG-ROM v bajtech (512 znaků po 8 bajtech). */
#define CG_ROM_BYTES 4096u

/**
 * @brief Které potvrzení nabídky CG-ROM je otevřené (háček `rom_confirm_open`).
 */
typedef enum en_CV_ROM_CONFIRM {
    CV_ROM_CONFIRM_NONE = 0,   /**< žádné */
    CV_ROM_CONFIRM_REVERT_ALL, /**< Revert everything */
    CV_ROM_CONFIRM_COPY_ALL,   /**< Copy to CG-RAM > Everything (i akce pruhu upozornění) */
    CV_ROM_CONFIRM_USE,        /**< Use as user-defined ROM */
} en_CV_ROM_CONFIRM;

/**
 * @brief Stav nabídky CG-ROM (jediná instance).
 * Invarianty: `confirm_open == false` <=> žádné potvrzení není otevřené (`confirm` pak nemá význam).
 */
static struct {
    bool confirm_open;     /**< potvrzovací modál je otevřený */
    int confirm;           /**< en_CV_ROM_CONFIRM otevřeného potvrzení */
    bool save_dialog_req;  /**< v tomto snímku otevřít souborový dialog Save as ROM */
    bool user_dialog_req;  /**< v tomto snímku otevřít souborový dialog Use as user-defined ROM */
} s_rom;

#ifdef MZTEST_HEADLESS
/** @brief [test] Snímek posledního kreslení (pro háčky bez dialogů). */
static const st_CG_SNAPSHOT *s_last_snap = NULL;
#endif

/* ================================================================
 * Podmínky položek
 * ================================================================ */

/**
 * @brief Důvod, proč nejde Revert (NULL = jde).
 * @param snap Snímek.
 * @return Přeložený text bubliny, NULL = položka povolená.
 */
static const char *cv_rom_revert_blocked(const st_CG_SNAPSHOT *snap)
{
    if (cv_ui()->opts.source != CG_SOURCE_CGROM) return _("Switch the source to CG-ROM.");
    const int reason = cv_edit_blocked_for(snap, CG_SOURCE_CGROM);
    if (reason != CG_EDIT_OK) return cv_edit_blocked_text(reason);
    if (!snap->cgrom_orig_valid || !snap->cgrom_modified) return _("The CG-ROM is not modified.");
    return NULL;
}

/** @brief Má stroj CG-RAM (položka Copy to CG-RAM se kreslí jen na MZ-800)? */
static bool cv_rom_has_cgram(const st_CG_SNAPSHOT *snap)
{
    return snap->valid && snap->src[CG_SOURCE_CGRAM].present;
}

/**
 * @brief Důvod, proč nejde Copy to CG-RAM (NULL = jde).
 * @param snap      Snímek.
 * @param selection true = rozsah Selection (jen se zobrazeným zdrojem CG-ROM).
 * @return Přeložený text bubliny, NULL = položka povolená.
 */
static const char *cv_rom_copy_blocked(const st_CG_SNAPSHOT *snap, bool selection)
{
    if (!snap->src[CG_SOURCE_CGROM].available) return cv_unavailable_text(CG_SOURCE_CGROM);
    const int reason = cv_edit_blocked_for(snap, CG_SOURCE_CGRAM);
    if (reason != CG_EDIT_OK) return cv_edit_blocked_text(reason);
    if (selection && cv_ui()->opts.source != CG_SOURCE_CGROM) return _("Switch the source to CG-ROM.");
    return NULL;
}

/** @brief Důvod zákazu Use as user-defined ROM (háček `rom_use_blocked`). */
typedef enum en_CV_ROM_USE_BLOCK {
    CV_ROM_USE_OK = 0,      /**< povolené */
    CV_ROM_USE_NO_DATA,     /**< zdroj CG-ROM nemá data nebo sestava nemá uživatelskou ROM */
    CV_ROM_USE_FROZEN,      /**< Freeze: zmrazená CG-ROM by se složila s živým monitorem */
    CV_ROM_USE_CMTHACK,     /**< nainstalovaná ROM pochází z CMT hacku */
} en_CV_ROM_USE_BLOCK;

/**
 * @brief Důvod, proč nejde Use as user-defined ROM.
 * @param snap     Snímek.
 * @param[out] why Přeložený text bubliny; NULL = položka povolená. Nesmí být NULL.
 * @return en_CV_ROM_USE_BLOCK.
 */
static int cv_rom_use_blocked(const st_CG_SNAPSHOT *snap, const char **why)
{
    *why = NULL;
    if (!snap->valid || !snap->src[CG_SOURCE_CGROM].available) {
        *why = cv_unavailable_text(CG_SOURCE_CGROM);
        return CV_ROM_USE_NO_DATA;
    }
    if (!cg_window_has_user_rom()) {
        *why = _("This build has no user-defined ROM.");
        return CV_ROM_USE_NO_DATA;
    }
    if (cv_ui()->frozen) {
        /* obraz by spojil zmrazenou CG-ROM s monitorem nainstalovaným teď */
        *why = _("Turn Freeze off first: the ROM would combine the frozen CG-ROM with the current monitor ROM. Save as ROM works in Freeze.");
        return CV_ROM_USE_FROZEN;
    }
    st_CG_USER_ROM_PLAN plan;
    if (cg_window_user_rom_plan(&plan) && plan.from_cmthack) {
        *why = _("The installed ROM comes from the CMT hack. Turn the CMT hack off, or use Save as ROM.");
        return CV_ROM_USE_CMTHACK;
    }
    return CV_ROM_USE_OK;
}

/* ================================================================
 * Operace
 * ================================================================ */

/**
 * @brief Revert: znaky CG-ROM stroje zpět z `cgrom_orig` (výběr nebo všech 512), jeden krok undo.
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje (CG-ROM); NULL = zdroj nemá znaky.
 * @param all  true = Revert everything, false = Revert selection.
 */
static void cv_rom_revert(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, bool all)
{
    (void)cv_act_rom_revert(snap, s, all, NULL);
}

int cv_act_rom_revert(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, bool all, unsigned *changed)
{
    if (changed) *changed = 0;
    const char *why = cv_rom_revert_blocked(snap);
    if (why != NULL || s == NULL) {
        if (why) cv_status_message(why, UI_STATUS_WARN);
        if (cv_ui()->opts.source != CG_SOURCE_CGROM) return CV_ACT_WRONG_SOURCE;
        if (cv_edit_blocked_for(snap, CG_SOURCE_CGROM) != CG_EDIT_OK || s == NULL) return CV_ACT_BLOCKED;
        /* CG-ROM není upravená (nic k vrácení), nebo původní CG-ROM není známá */
        return snap->cgrom_orig_valid ? CV_ACT_OK : CV_ACT_NO_CGROM;
    }
    st_CG_DATA d;
    const int r = cv_edit_op_start_to(snap, CG_SOURCE_CGROM, &d);
    if (r != CG_EDIT_OK) {
        cv_status_message(cv_edit_blocked_text(r), UI_STATUS_WARN);
        return CV_ACT_BLOCKED;
    }
    static uint16_t list[CG_CHARS_MAX];
    unsigned n = 0;
    if (all) {
        for (unsigned c = 0; c < d.chars; c++) list[n++] = (uint16_t)c;
    } else {
        n = cv_edit_sel_list(s, d.chars, list);
    }
    if (n == 0) {
        cv_status_message(_("The selection has no characters."), UI_STATUS_WARN);
        return CV_ACT_NO_CHARS;
    }
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    /* cgrom_orig je v pořadí emulátoru, stejně jako data zdroje CG-ROM */
    if (cg_edit_copy_from(&d, list, n, snap->cgrom_orig, CG_ROM_BYTES, CG_BIT0_LEFT, NULL, &ch) == 0) {
        cv_status_message(_("The characters already match the installed ROM."), UI_STATUS_OK);
        return CV_ACT_OK;
    }
    if (!cv_edit_op_finish_to(snap, CG_SOURCE_CGROM, &ch, N_("Revert CG-ROM"))) return CV_ACT_WRITE_FAILED;
    if (changed) *changed = cg_charset_count(&ch);
    return CV_ACT_OK;
}

/**
 * @brief Copy to CG-RAM: znaky CG-ROM stroje do CG-RAM (výběr zobrazené CG-ROM nebo všech 512), jeden krok undo se značkou CG-RAM (cv_act_rom_copy()).
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje (u rozsahu Selection CG-ROM); smí být NULL u Everything.
 * @param all  true = Everything, false = Selection.
 */
static void cv_rom_copy(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, bool all)
{
    (void)cv_act_rom_copy(snap, s, all, NULL);
}

int cv_act_rom_copy(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, bool all, unsigned *changed)
{
    if (changed) *changed = 0;
    const char *why = cv_rom_copy_blocked(snap, !all);
    if (why != NULL || (!all && s == NULL)) {
        if (why) cv_status_message(why, UI_STATUS_WARN);
        if (!snap->src[CG_SOURCE_CGROM].available) return CV_ACT_NO_CGROM;
        if (cv_edit_blocked_for(snap, CG_SOURCE_CGRAM) != CG_EDIT_OK) return CV_ACT_BLOCKED;
        return CV_ACT_WRONG_SOURCE;
    }
    const st_CG_SOURCE_INFO *rom = &snap->src[CG_SOURCE_CGROM];
    st_CG_DATA d;
    const int r = cv_edit_op_start_to(snap, CG_SOURCE_CGRAM, &d);
    if (r != CG_EDIT_OK) {
        cv_status_message(cv_edit_blocked_text(r), UI_STATUS_WARN);
        return CV_ACT_BLOCKED;
    }
    static uint16_t list[CG_CHARS_MAX];
    unsigned n = 0;
    if (all) {
        for (unsigned c = 0; c < d.chars; c++) list[n++] = (uint16_t)c;
    } else {
        /* výběr je v archu CG-ROM; znak c CG-ROM má v CG-RAM protějšek na tomtéž offsetu c * 8 */
        n = cv_edit_sel_list(s, rom->bytes / CG_CHAR_BYTES, list);
    }
    if (n == 0) {
        cv_status_message(_("The selection has no characters."), UI_STATUS_WARN);
        return CV_ACT_NO_CHARS;
    }
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    if (cg_edit_copy_from(&d, list, n, rom->data, rom->bytes, rom->order, NULL, &ch) == 0) {
        cv_status_message(_("The CG-RAM already matches the CG-ROM."), UI_STATUS_OK);
        return CV_ACT_OK;
    }
    if (!cv_edit_op_finish_to(snap, CG_SOURCE_CGRAM, &ch, N_("Copy to CG-RAM"))) return CV_ACT_WRITE_FAILED;
    if (changed) *changed = cg_charset_count(&ch);
    return CV_ACT_OK;
}

/**
 * @brief Složí obsah souboru Save as ROM (cv_rom_save_data()).
 * @param snap Snímek.
 * @param[out] len Délka.
 * @return Data (uvolnit g_free()); NULL = zdroj CG-ROM nemá data.
 */
static uint8_t *cv_rom_save_encode(const st_CG_SNAPSHOT *snap, size_t *len)
{
    return cv_rom_save_data(snap, len);
}

uint8_t *cv_rom_save_data(const st_CG_SNAPSHOT *snap, size_t *len)
{
    const st_CG_SOURCE_INFO *rom = &snap->src[CG_SOURCE_CGROM];
    if (!snap->valid || !rom->available || rom->bytes != CG_ROM_BYTES) return NULL;
    st_CG_FONT f;
    f.data = rom->data;
    f.chars = rom->bytes / CG_CHAR_BYTES;
    f.order = rom->order;
    uint8_t *out = (uint8_t *)g_malloc(CG_ROM_BYTES);
    if (!cg_file_bin_save(&f, 0, f.chars, CG_BIT0_LEFT, out, CG_ROM_BYTES)) {
        g_free(out);
        return NULL;
    }
    *len = CG_ROM_BYTES;
    return out;
}

/**
 * @brief Složí obraz uživatelské ROM 16 KB: dolní ROM, CG-ROM z dat zdroje CG-ROM snímku, horní ROM.
 * @param snap Snímek.
 * @param[out] len Délka.
 * @return Data (uvolnit g_free()); NULL = zdroj CG-ROM nemá data nebo ROM není nainstalovaná.
 */
static uint8_t *cv_rom_image_encode(const st_CG_SNAPSHOT *snap, size_t *len)
{
    const st_CG_SOURCE_INFO *rom = &snap->src[CG_SOURCE_CGROM];
    if (!snap->valid || !rom->available || rom->bytes != CG_ROM_BYTES) return NULL;
    uint8_t cg[CG_ROM_BYTES];
    st_CG_FONT f;
    f.data = rom->data;
    f.chars = rom->bytes / CG_CHAR_BYTES;
    f.order = rom->order;
    if (!cg_file_bin_save(&f, 0, f.chars, CG_BIT0_LEFT, cg, sizeof(cg))) return NULL;
    uint8_t *out = (uint8_t *)g_malloc(CG_WINDOW_ROM_IMAGE_SIZE);
    if (!cg_window_rom_image(cg, out, CG_WINDOW_ROM_IMAGE_SIZE)) {
        g_free(out);
        return NULL;
    }
    *len = CG_WINDOW_ROM_IMAGE_SIZE;
    return out;
}

/**
 * @brief Use as user-defined ROM bez dialogů: zapíše obraz 16 KB do souboru a zařadí zásahy výběru uživatelské ROM.
 * @param snap Snímek.
 * @param path Cesta (UTF-8).
 * Ve Freeze a s ROM z CMT hacku se nic nezapíše (důvod ve stavovém řádku, cv_rom_use_blocked()).
 *
 * @return true = soubor zapsán a zásahy zařazeny; false = chyba (modál Save Failed, nebo zpráva ve stavovém řádku).
 */
static bool cv_rom_use_as_user(const st_CG_SNAPSHOT *snap, const char *path)
{
    const char *why = NULL;
    if (cv_rom_use_blocked(snap, &why) != CV_ROM_USE_OK) {
        cv_status_message(why, UI_STATUS_WARN);
        return false;
    }
    size_t len = 0;
    uint8_t *img = cv_rom_image_encode(snap, &len);
    if (img == NULL) {
        cv_export_error(N_("Save Failed"), _("The ROM image could not be created."), path, 0);
        return false;
    }
    const bool written = cv_export_write_file(N_("Save Failed"), path, img, len);
    g_free(img);
    if (!written) return false;
    gchar *base = g_path_get_basename(path);
    char msg[320];
    if (cg_window_use_as_user_rom(path)) {
        snprintf(msg, sizeof(msg), _("Saved to %s; selecting it as the user-defined ROM."), base);
        cv_status_message(msg, UI_STATUS_OK);
    } else {
        snprintf(msg, sizeof(msg), _("Saved to %s, but the user-defined ROM could not be selected."), base);
        cv_status_message(msg, UI_STATUS_WARN);
    }
    g_free(base);
    return true;
}

/**
 * @brief Otevře souborový dialog uložení ROM.
 * @param key   Klíč dialogu.
 * @param title Přeložený titulek.
 * @param name  Výchozí jméno souboru (nepřekládá se).
 */
static void cv_rom_file_dialog(const char *key, const char *title, const char *name)
{
#ifndef MZTEST_HEADLESS
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.countSelectionMax = 1;
    config.fileName = name;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton |
                   ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_ROM, config);
    ImGuiFileDialog::Instance()->OpenDialog(key, title, ".rom", config);
#else
    (void)key;
    (void)title;
    (void)name;
#endif
}

/* ================================================================
 * Nabídka
 * ================================================================ */

/**
 * @brief Položka nabídky; zakázaná s bublinou důvodu.
 * @param label Popisek (tvar z _L()).
 * @param why   Důvod zákazu (přeložený); NULL = povolená.
 * @param mark  Značka testů.
 * @return true = položka vybrána (jen povolená).
 */
static bool cv_rom_item(const char *label, const char *why, const char *mark)
{
    ImGui::BeginDisabled(why != NULL);
    const bool hit = ImGui::Selectable(label);
    ImGui::EndDisabled();
    if (why != NULL && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui_tooltip_show(why);
    ui_test_mark(mark);
    return hit && why == NULL;
}

void cv_rom_button(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
#ifdef MZTEST_HEADLESS
    s_last_snap = snap;
#endif
    const bool have = snap->valid && snap->src[CG_SOURCE_CGROM].available;
    if (ui_toolbar_button(_L("CG-ROM##cg_rom"), ICON_LC_CPU, have, have ? _("Revert, copy or save the CG-ROM") : cv_unavailable_text(CG_SOURCE_CGROM)))
        ImGui::OpenPopup("##cg_rom_menu");
    ui_test_mark("cg.rom_menu");
    if (!ImGui::BeginPopup("##cg_rom_menu")) return;

    const char *rv = cv_rom_revert_blocked(snap);
    const char *rv_sel = rv;
    if (rv_sel == NULL && (s == NULL || cv_sel_first(s) < 0)) rv_sel = _("The selection has no characters.");
    if (cv_rom_item(_L("Revert selection##cg_rom_rv_sel"), rv_sel, "cg.rom_revert_sel")) cv_rom_revert(snap, s, false);
    if (cv_rom_item(_L("Revert everything##cg_rom_rv_all"), rv, "cg.rom_revert_all")) {
        s_rom.confirm = CV_ROM_CONFIRM_REVERT_ALL;
        s_rom.confirm_open = true;
    }

#ifdef MZTEST_HEADLESS
    cv_test()->rom_copy_item = cv_rom_has_cgram(snap);
#endif
    if (cv_rom_has_cgram(snap)) {
        const bool menu = ImGui::BeginMenu(_L("Copy to CG-RAM##cg_rom_copy"));
        ui_test_mark("cg.rom_copy");
        if (menu) {
            const char *why_sel = cv_rom_copy_blocked(snap, true);
            if (why_sel == NULL && (s == NULL || cv_sel_first(s) < 0)) why_sel = _("The selection has no characters.");
            if (cv_rom_item(_L("Selection##cg_rom_cp_sel"), why_sel, "cg.rom_copy_sel")) cv_rom_copy(snap, s, false);
            if (cv_rom_item(_L("Everything##cg_rom_cp_all"), cv_rom_copy_blocked(snap, false), "cg.rom_copy_all")) cv_rom_copy_all_request();
            ImGui::EndMenu();
        }
    }

    ImGui::Separator();
    const char *why_save = have ? NULL : cv_unavailable_text(CG_SOURCE_CGROM);
    if (cv_rom_item(_L("Save as ROM...##cg_rom_save"), why_save, "cg.rom_save")) s_rom.save_dialog_req = true;
    const char *why_use = NULL;
    const int use_block = cv_rom_use_blocked(snap, &why_use);
#ifdef MZTEST_HEADLESS
    cv_test()->rom_use_blocked = use_block;
#else
    (void)use_block;
#endif
    if (cv_rom_item(_L("Use as user-defined ROM...##cg_rom_use"), why_use, "cg.rom_use")) {
        s_rom.confirm = CV_ROM_CONFIRM_USE;
        s_rom.confirm_open = true;
    }
    ImGui::EndPopup();
}

void cv_rom_copy_all_request(void)
{
    s_rom.confirm = CV_ROM_CONFIRM_COPY_ALL;
    s_rom.confirm_open = true;
}

void cv_rom_dialogs(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
#ifdef MZTEST_HEADLESS
    s_last_snap = snap;
#endif
    if (s_rom.confirm_open) {
        char text[768];
        const char *title = _("CG-ROM");
        const char *ok = _L("Revert##cg_rom_confirm_ok");
        bool destructive = true;
        switch (s_rom.confirm) {
        case CV_ROM_CONFIRM_REVERT_ALL:
            snprintf(text, sizeof(text), _("Return the whole CG-ROM to the installed ROM (%s)?"), snap->rom_name[0] ? _(snap->rom_name) : "?");
            break;
        case CV_ROM_CONFIRM_COPY_ALL:
            snprintf(text, sizeof(text), "%s", _("Replace the whole CG-RAM with the CG-ROM patterns?"));
            ok = _L("Copy##cg_rom_confirm_ok");
            break;
        default: {
            /* věta o variantě patche CMT hacku, když akce změní uloženou variantu Custom */
            st_CG_USER_ROM_PLAN plan;
            const char *note = "";
            int note_kind = 0;
            if (cg_window_user_rom_plan(&plan)) {
                note_kind = plan.cmthack_change;
                if (note_kind == CG_USER_ROM_CUSTOM_TO_DEFAULT) {
                    note = _("The CMT hack ROM setting of the user-defined ROM changes from Custom to Default.");
                } else if (note_kind == CG_USER_ROM_CUSTOM_TO_DISABLED) {
                    note = _("The CMT hack ROM setting of the user-defined ROM changes from Custom to Disabled.");
                }
            }
#ifdef MZTEST_HEADLESS
            cv_test()->rom_use_cmthack = note_kind;
#else
            (void)note_kind;
#endif
            snprintf(text, sizeof(text), "%s%s%s",
                     _("Save the installed monitor ROM together with this CG-ROM as one 16 KB ROM file and select it as the user-defined ROM? "
                       "The user-defined ROM settings will point to the new file."),
                     note[0] ? " " : "", note);
            ok = _L("Save and use...##cg_rom_confirm_ok");
            destructive = false;
            break;
        }
        }
        const int kind = s_rom.confirm;
        const int r = ui_confirm_modal("cg_rom_confirm", &s_rom.confirm_open, title, text, ok, destructive);
        if (r == 1) {
            if (kind == CV_ROM_CONFIRM_REVERT_ALL) cv_rom_revert(snap, s, true);
            else if (kind == CV_ROM_CONFIRM_COPY_ALL) cv_rom_copy(snap, s, true);
            else s_rom.user_dialog_req = true;
        }
        if (!s_rom.confirm_open) s_rom.confirm = CV_ROM_CONFIRM_NONE;
    }
    if (s_rom.save_dialog_req) {
        s_rom.save_dialog_req = false;
        cv_rom_file_dialog(CG_ROM_SAVE_FD_KEY, _("Save as ROM"), "cgrom.rom"); /* jméno souboru se nepřekládá */
    }
    if (s_rom.user_dialog_req) {
        s_rom.user_dialog_req = false;
        cv_rom_file_dialog(CG_ROM_USER_FD_KEY, _("Use as user-defined ROM"), "user-rom.rom");
    }
#ifndef MZTEST_HEADLESS
    if (ui_file_dialog_display(CG_ROM_SAVE_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            size_t len = 0;
            uint8_t *data = cv_rom_save_encode(snap, &len);
            if (data) (void)cv_export_write_file(N_("Save Failed"), path.c_str(), data, len);
            else cv_export_error(N_("Save Failed"), _("The CG-ROM is not available."), path.c_str(), 0);
            g_free(data);
        }
        ImGuiFileDialog::Instance()->Close();
    }
    if (ui_file_dialog_display(CG_ROM_USER_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            (void)cv_rom_use_as_user(snap, path.c_str());
        }
        ImGuiFileDialog::Instance()->Close();
    }
#endif
}

int cv_rom_confirm_kind(void)
{
    return s_rom.confirm_open ? s_rom.confirm : CV_ROM_CONFIRM_NONE;
}

bool cv_rom_dialog_req(void)
{
    return s_rom.save_dialog_req || s_rom.user_dialog_req;
}

void cv_rom_reset(void)
{
    memset(&s_rom, 0, sizeof(s_rom));
}

#ifdef MZTEST_HEADLESS
extern "C" uint8_t *cg_view_ui_test_rom_image(size_t *len)
{
    if (len == NULL || s_last_snap == NULL) return NULL;
    return cv_rom_image_encode(s_last_snap, len);
}

extern "C" uint8_t *cg_view_ui_test_rom_save(size_t *len)
{
    if (len == NULL || s_last_snap == NULL) return NULL;
    return cv_rom_save_encode(s_last_snap, len);
}

extern "C" bool cg_view_ui_test_use_as_user_rom(const char *path)
{
    if (path == NULL || s_last_snap == NULL) return false;
    return cv_rom_use_as_user(s_last_snap, path);
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED || MZTEST_HEADLESS */
