/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file menu_gide.cpp
 * @brief Menu HW & Devices > GIDE (experimental): připojení karty, základna portů a její dva disky.
 *
 * Menu jen zařazuje zásahy (gide_request.h) a stav čte pod device_state_lock(), který drží
 * volající. Řádek disku je informace o stavu, ne prvek; nad ním je v bublině celá cesta.
 *
 * New Image: zvolená cesta jde do zásahu bez svolení k přepisu. Odpoví-li emu vlákno, že
 * soubor existuje, zeptá se dialog @ref imgui_gide_replace_dialog a po potvrzení se zásah
 * zařadí znovu s přepisem. Poslední položka otevírá a zavírá okno GIDE State (build
 * s debuggerem). Vše ostatní v UI vlákně, modul nemá vlastní zámek.
 */

#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <glib.h>

#include <string>
#include <vector>

#include "libs/imgui/imgui.h"

// Lokalizace
#include "i18n.h"

#include "mzarch/mzarch_config.h"
#include "ui-imgui/devices/device_request_ui.h"
#include "ui-imgui/topmenu/topmenu.h"

#if CFG_HWEXT_HAVE_GIDE

#include "baseui/baseui_filechooser.h"
#include "emulator/hw-generic/gide/gide.h"
#include "emulator/hw-generic/gide/gide_request.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/imgui_modal.h"
#include "ui-imgui/message/message_window.h"
#include "ui-imgui/mywidgets/mywidgets.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

/** @brief ID dialogu přepisu nezávislé na překladu titulku. */
#define GIDE_REPLACE_POPUP_ID "###gide_replace"
/** @brief Šířka textu dialogu přepisu v logických px. */
#define GIDE_REPLACE_TEXT_W 440.0f
/** @brief Odsazení položek pod řádkem disku v logických px. */
#define GIDE_ITEM_INDENT 12.0f
/** @brief Nejdelší jméno souboru v řádku disku ve znacích; delší se zkrátí uprostřed. */
#define GIDE_NAME_MAX 40

/** @brief Značky pro testy (ui_test_mark()) položek jednoho disku. */
typedef struct st_GIDE_MARKS {
    const char *row;        /**< Řádek se jménem a stavem. */
    const char *select;     /**< Select Image... */
    const char *new_image;  /**< Podmenu New Image. */
    const char *size[3];    /**< Velikosti v podmenu New Image. */
    const char *readonly;   /**< Read-only. */
    const char *reconnect;  /**< Reconnect Image. */
    const char *eject;      /**< Eject. */
} st_GIDE_MARKS;

/** @brief Značky obou disků. */
static const st_GIDE_MARKS s_marks[GIDE_UNITS] = {
    { "gide.0.row", "gide.0.select", "gide.0.new", { "gide.0.new_8", "gide.0.new_32", "gide.0.new_128" },
      "gide.0.readonly", "gide.0.reconnect", "gide.0.eject" },
    { "gide.1.row", "gide.1.select", "gide.1.new", { "gide.1.new_8", "gide.1.new_32", "gide.1.new_128" },
      "gide.1.readonly", "gide.1.reconnect", "gide.1.eject" },
};

/** @brief Nabízené velikosti nového obrazu v MiB. */
static const unsigned s_sizes[3] = { 8, 32, 128 };

/** @brief Nový obraz, na který se ještě může ptát dialog přepisu. */
typedef struct st_GIDE_NEW_IMAGE {
    uint32_t seq;     /**< Pořadové číslo zásahu. */
    int unit;         /**< Disk. */
    unsigned mib;     /**< Velikost v MiB. */
    std::string path; /**< Cesta. */
} st_GIDE_NEW_IMAGE;

/** @brief Zařazené zásahy New Image bez výsledku, podle pořadí. */
static std::vector<st_GIDE_NEW_IMAGE> s_created;
/** @brief Obraz, na jehož přepis se ptá dialog. */
static st_GIDE_NEW_IMAGE s_replace;
/** @brief Dialog přepisu čeká na otevření nebo na odpověď. */
static bool s_replace_pending = false;
/** @brief Dialog přepisu je otevřený. */
static bool s_replace_open = false;


/**
 * @brief Jméno souboru do řádku disku, dlouhé zkrácené uprostřed.
 * @param path Cesta.
 * @return Jméno v platném UTF-8.
 */
static std::string display_name(const char *path)
{
    char *base = g_path_get_basename(path);
    char *name = g_utf8_make_valid(base, -1);
    const long len = g_utf8_strlen(name, -1);
    std::string out = name;
    if (len > GIDE_NAME_MAX) {
        const long head = GIDE_NAME_MAX / 2;
        out = std::string(name, g_utf8_offset_to_pointer(name, head)) + "..." +
              g_utf8_offset_to_pointer(name, len - (GIDE_NAME_MAX - 3 - head));
    }
    g_free(name);
    g_free(base);
    return out;
}

/**
 * @brief Složí z printf formátu řetězec.
 * @param fmt Přeložený formát s jedním %s.
 * @param arg Argument.
 * @return Text.
 */
static std::string format1(const char *fmt, const char *arg)
{
    char *s = g_strdup_printf(fmt, arg);
    std::string out = s;
    g_free(s);
    return out;
}

/**
 * @brief Ohlásí cestu, která se nevejde do argumentů zásahu.
 * @param path Cesta.
 */
static void report_long_path(const char *path)
{
    imgui_message_create(MESSAGE_TYPE_ERROR, format1(_("The file path is too long:\n%s"), path).c_str());
}

/** @brief Má disk v kartě být obraz, který právě není otevřený? (U odpojené karty ne, tam není otevřený žádný.) */
static bool is_detached(const st_GIDE_DRIVE *drv)
{
    return g_gide.connected && !drv->img.fp && drv->filepath && drv->filepath[0];
}

/**
 * @brief Řádek disku: jméno obrazu a v závorce, čím se stav liší od volby uživatele; v bublině cesta.
 * @param unit Disk.
 * @pre Uvnitř menu, pod device_state_lock().
 */
static void drive_row(int unit)
{
    const st_GIDE_DRIVE *drv = &g_gide.drive[unit];
    const char *path = drv->img.fp ? drv->img.path : drv->filepath;
    const bool has_path = path && path[0];
    std::string state = _("Not inserted");
    std::string tip;
    if (has_path) {
        state = display_name(path);
        tip = path;
        if (is_detached(drv) && drv->open_result != GIDE_IMG_OK) {
            state = format1(_("%s (cannot be opened)"), state.c_str());
            tip += "\n" + format1(_("The disk image cannot be used: %s"), _(gide_image_result_text(drv->open_result)));
        } else if (is_detached(drv)) {
            state = format1(_("%s (detached)"), state.c_str());
            tip += std::string("\n") + _("Detached after snapshot load to protect the image.");
        } else if (drv->temp) {
            state = format1(_("%s (temporary)"), state.c_str());
        } else if (drv->img.fp && drv->img.readonly && !drv->want_readonly) {
            state = format1(drv->img.in_use ? _("%s (read-only: file in use)")
                                            : _("%s (read-only: file not writable)"), state.c_str());
        } else if (drv->replay_protect && !drv->want_readonly) {
            state = format1(_("%s (read-only: after input replay)"), state.c_str());
        }
        if (drv->replay_protect)
            tip += std::string("\n") + _("Write-protected after input replay, until reset");
    }
    const std::string row = format1(unit == 0 ? _("Master: %s") : _("Slave: %s"), state.c_str());
    ImGui::TextUnformatted(row.c_str());
    ui_test_mark(s_marks[unit].row);
    if (!tip.empty())
        ui_tooltipf("%s", tip.c_str());
}


/**
 * @brief Callback Select Image: zařadí vložení vybraného souboru; příliš dlouhou cestu ohlásí.
 * @param fch Dialog (zničí se zde); `user_data` = disk.
 */
static void select_cb(baseui_fchooser_t *fch)
{
    if (fch->state == BASEUI_FCHOOSER_STATE_CLOSED_OK && fch->selected_filePathName &&
        !gide_request_insert(GPOINTER_TO_INT(fch->user_data), fch->selected_filePathName))
        report_long_path(fch->selected_filePathName); /* jiný důvod odmítnutí tu nastat nemůže */
    baseui_filechooser_destroy(fch);
}

/**
 * @brief Callback New Image: zařadí založení obrazu bez svolení k přepisu; příliš dlouhou cestu ohlásí.
 * @param fch Dialog (zničí se zde); `user_data` = velikost v MiB * 2 + disk.
 */
static void create_cb(baseui_fchooser_t *fch)
{
    if (fch->state == BASEUI_FCHOOSER_STATE_CLOSED_OK && fch->selected_filePathName) {
        st_GIDE_NEW_IMAGE n;
        n.unit = GPOINTER_TO_INT(fch->user_data) % GIDE_UNITS;
        n.mib = (unsigned)(GPOINTER_TO_INT(fch->user_data) / GIDE_UNITS);
        n.path = fch->selected_filePathName;
        n.seq = gide_request_create(n.unit, n.path.c_str(), n.mib, 0);
        if (n.seq)
            s_created.push_back(n);
        else
            report_long_path(n.path.c_str());
    }
    baseui_filechooser_destroy(fch);
}

/**
 * @brief Položky jednoho disku pod jeho řádkem.
 *
 * Odpojený disk má místo Eject položku Reconnect Image. Disk, jehož obraz nejde otevřít, má obě:
 * soubor může chybět natrvalo a pak ho jde jen vysunout.
 *
 * @param unit Disk.
 * @pre Uvnitř menu, pod device_state_lock().
 */
static void drive_items(int unit)
{
    const st_GIDE_DRIVE *drv = &g_gide.drive[unit];
    const st_GIDE_MARKS *m = &s_marks[unit];
    const bool has_image = drv->img.fp || (drv->filepath && drv->filepath[0]);

    if (ImGui::MenuItem(_L("Select Image...###gide_select")))
        baseui_filechooser_open_file(BASEUI_FCHOOSER_CAT_HDD,
                                     unit == 0 ? _("Select GIDE master disk image") : _("Select GIDE slave disk image"),
                                     ".img, .dat, .*", NULL, NULL, drv->filepath, select_cb, GINT_TO_POINTER(unit));
    ui_test_mark(m->select);

    const bool new_open = ImGui::BeginMenu(_L("New Image###gide_new"));
    ui_test_mark(m->new_image);
    if (new_open) {
        for (int i = 0; i < 3; i++) {
            char label[64];
            g_snprintf(label, sizeof(label), _("%u MB"), s_sizes[i]);
            g_strlcat(label, "###gide_new_size", sizeof(label));
            ImGui::PushID(i);
            if (ImGui::MenuItem(label))
                baseui_filechooser_open_rw_file(BASEUI_FCHOOSER_CAT_HDD, _("Create GIDE disk image"), ".img", NULL,
                                                NULL, NULL, create_cb,
                                                GINT_TO_POINTER((int)s_sizes[i] * GIDE_UNITS + unit));
            ui_test_mark(m->size[i]);
            ImGui::PopID();
        }
        ImGui::EndMenu();
    }

    /* volba se dočasného obrazu netýká, zaškrtnutí by o něm nic neříkalo; ochrana po přehrání
     * záznamu ano a její zrušení je odškrtnutí (gide_drive_set_readonly()) */
    const bool ro = drv->want_readonly || drv->replay_protect;
    if (ImGui::MenuItem(_L("Read-only###gide_readonly"), NULL, ro, has_image && (!drv->temp || drv->replay_protect)))
        gide_request_set_readonly(unit, ro ? 0 : 1);
    ui_test_mark(m->readonly);

    if (is_detached(drv)) {
        if (ImGui::MenuItem(_L("Reconnect Image###gide_reconnect")))
            gide_request_reopen(unit);
        ui_test_mark(m->reconnect);
    }
    if (!is_detached(drv) || drv->open_result != GIDE_IMG_OK) {
        if (ImGui::MenuItem(_L("Eject###gide_eject"), NULL, false, has_image))
            gide_request_eject(unit);
        ui_test_mark(m->eject);
    }
}

/** @brief Podmenu Base Address: všechny základny povolené na této platformě. */
static void base_menu(void)
{
    const bool open = ImGui::BeginMenu(_L("Base Address###gide_base"));
    ui_test_mark("gide.base");
    if (!open)
        return;
    static const char *const marks[16] = { "gide.base_00", "gide.base_10", "gide.base_20", "gide.base_30",
                                           "gide.base_40", "gide.base_50", "gide.base_60", "gide.base_70",
                                           "gide.base_80", "gide.base_90", "gide.base_a0", "gide.base_b0",
                                           "gide.base_c0", "gide.base_d0", "gide.base_e0", "gide.base_f0" };
    for (unsigned base = 0x00; base <= 0xF0; base += 0x10) {
        if (!gide_base_is_allowed(base))
            continue;
        char label[96];
        if (base == GIDE_BASE_DEFAULT)
            g_snprintf(label, sizeof(label), _("%02Xh (default)"), base);
        else
            g_snprintf(label, sizeof(label), "%02Xh", base);
        g_strlcat(label, "###gide_base_item", sizeof(label));
        ImGui::PushID((int)base);
        if (MenuRadioItem(label, g_gide.base == base))
            gide_request_set_base(base);
        ui_test_mark(marks[base >> 4]);
        ImGui::PopID();
    }
    ImGui::EndMenu();
}

void imgui_menu_gide(void)
{
    const bool open = ImGui::BeginMenu(_L("GIDE (experimental)###gide_menu"));
    ui_test_mark("gide.menu");
    ui_tooltipf("%s", _("Based on documentation; not verified on real hardware."));
    if (!open)
        return;

    const bool connected = (g_gide.connected != 0);
    if (ImGui::MenuItem(_L("Connected###gide_connected"), NULL, connected))
        gide_request_set_connected(connected ? 0 : 1);
    ui_test_mark("gide.connected");
    base_menu();

    for (int u = 0; u < GIDE_UNITS; u++) {
        ImGui::Separator();
        drive_row(u);
        ImGui::PushID(u);
        ImGui::Indent(ui_px(GIDE_ITEM_INDENT));
        drive_items(u);
        ImGui::Unindent(ui_px(GIDE_ITEM_INDENT));
        ImGui::PopID();
    }
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    ImGui::Separator();
    if (ImGui::MenuItem(_L("GIDE State (debugger)..."), NULL, g_gui->showGideStateWindow))
        g_gui->showGideStateWindow = !g_gui->showGideStateWindow;
    ui_test_mark("gide.state");
#endif
    ImGui::EndMenu();
}


bool imgui_gide_device_request_result(const st_DEVICE_REQ_RESULT *res)
{
    if (strcmp(res->name, GIDE_REQUEST_CREATE_NAME) != 0)
        return false;
    bool found = false;
    st_GIDE_NEW_IMAGE n;
    while (!s_created.empty() && s_created.front().seq <= res->seq) {
        n = s_created.front();
        found = (n.seq == res->seq);
        s_created.erase(s_created.begin());
    }
    /* dotaz, který čeká nebo je otevřený, se pod rukou uživatele nesmí změnit: další se zahodí (soubor zůstane) */
    if (found && !s_replace_pending && res->status == DEVICE_REQ_DONE && res->rc == GIDE_IMG_ERR_EXISTS) {
        s_replace = n;
        s_replace_pending = true;
    }
    return res->status == DEVICE_REQ_DONE; /* odmítnutí hlásí volající */
}


/**
 * @brief Zavře dialog přepisu.
 * @param replace true = zařadit založení obrazu s přepisem.
 * @pre Uvnitř BeginPopupModal() dialogu.
 */
static void replace_close(bool replace)
{
    ImGui::CloseCurrentPopup();
    ui_modal_consume_keys();
    if (replace)
        gide_request_create(s_replace.unit, s_replace.path.c_str(), s_replace.mib, 1);
    s_replace_pending = false;
    s_replace_open = false;
}

void imgui_gide_replace_dialog(void)
{
    if (!s_replace_pending)
        return;
    if (!s_replace_open) {
        if (!imgui_modal_can_open())
            return; /* OpenPopup() by jiný otevřený modál zavřel */
        ImGui::OpenPopup(GIDE_REPLACE_POPUP_ID);
        s_replace_open = true;
    }

    char title[128];
    g_snprintf(title, sizeof(title), "%s%s", _("Replace File?"), GIDE_REPLACE_POPUP_ID);
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        /* popup zavřel někdo jiný: jako Cancel */
        s_replace_pending = false;
        s_replace_open = false;
        return;
    }

    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_px(GIDE_REPLACE_TEXT_W));
    ImGui::TextUnformatted(format1(_("The file %s already exists. Replace it?"), s_replace.path.c_str()).c_str());
    ui_gap(UI_ROW_GAP);
    ImGui::Text(_("The file will be replaced with an empty disk image (%u MB), its content will be lost."), s_replace.mib);
    ui_test_mark("gide.replace_text");
    ImGui::PopTextWrapPos();

    /* Cancel vlevo a výchozí (Enter, Esc, počáteční fokus), nevratné Replace vpravo červeně bez Enteru */
    const char *l_cancel = _L("Cancel");
    const char *l_replace = _L("Replace###gide_replace_ok");
    const char *footer[2] = { l_cancel, l_replace };
    ui_dialog_footer_begin(NULL, footer, 2);
    bool cancel = ui_dialog_footer_button(l_cancel, UI_BUTTON_DEFAULT);
    ui_test_mark("gide.replace_cancel");
    ImGui::SetItemDefaultFocus();
    ImGui::SetNavCursorVisible(true);
    const bool replace = ui_dialog_footer_button_ex(l_replace, UI_BUTTON_DANGER, false);
    ui_test_mark("gide.replace_ok");
    ui_dialog_footer_end();

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        cancel = true;
    if (cancel)
        replace_close(false);
    else if (replace)
        replace_close(true);
    ImGui::EndPopup();
}

#else

void imgui_menu_gide(void)
{
}

bool imgui_gide_device_request_result(const st_DEVICE_REQ_RESULT *res)
{
    (void)res;
    return false;
}

void imgui_gide_replace_dialog(void)
{
}

#endif
