/**
 * @file pezik_settings_window.cpp
 * @brief Konfigurační dialog pro dva PEZIK ramdisk moduly
 *
 * Standard PEZIK (porty 0xE8-0xEF) a Experimental PEZIK (porty 0x68-0x6F).
 * Každý PEZIK má 8 banků po 64 KB (celkem 512 KB), přičemž jednotlivé
 * banky lze individuálně zapínat/vypínat přes port masku.
 *
 * Na MZ-1500 je Standard PEZIK skrytý (port 0xE9 je obsazen PSG).
 *
 * Okno skládá sdílené prvky formuláře (ui-imgui/uikit): oddíl na modul,
 * porty jako přepínací štítky, patička Cancel a OK.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "main.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "libs/imgui/imgui.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"

// Lokalizace
#include "i18n.h"

extern "C"
{
#include "emulator/hw-generic/ramdisk/ramdisk.h"
#include "emulator/hw-generic/ramdisk/ramdisk_request.h"
}

/** @brief Výchozí šířka okna v logických px (delší překlad ji zvětší). */
#define PEZIK_SETUP_WIN_W 560.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define PEZIK_SETUP_WIN_H 400.0f
/** @brief Počet portů (banků po 64 kB) jednoho modulu PEZIK. */
#define PEZIK_SETUP_PORTS 8
/** @brief Počet voleb rozsahu portů (položek s_combo_items). */
#define PEZIK_SETUP_MODES 4
/** @brief Index volby "Custom": jen u ní jdou porty přepínat jednotlivě. */
#define PEZIK_SETUP_MODE_CUSTOM 3

/**
 * @brief Rozepsané nastavení jednoho modulu PEZIK.
 *
 * Invariant: portmask není 0 (aspoň jeden port zůstává zapnutý).
 */
struct PezikSettingsUI {
    bool connected;         /**< modul je připojený */
    int combo_idx;          /**< volba rozsahu: 0 = celý, 1 = horní polovina, 2 = dolní polovina, 3 = vlastní */
    uint8_t portmask;       /**< bit n = port (banka) n je zapnutý */
    bool backuped;          /**< obsah se zálohuje do souboru */
    char filepath[1024];    /**< cesta souboru zálohy */
};

/** @brief Rozepsané nastavení obou modulů (do jádra ho předá OK). */
struct PezikDialogState {
    PezikSettingsUI e8;     /**< Standard PEZIK (0xE8-0xEF) */
    PezikSettingsUI p68;    /**< Experimental PEZIK (0x68-0x6F) */
};

/** @brief Rozepsané nastavení. */
static PezikDialogState s_state;
/** @brief Rozepsané nastavení je načtené z g_ramdisk (do zavření okna). */
static bool s_initialized = false;

/** @brief ID výběru souboru zálohy modulu E8. */
static const char *s_fch_id_e8 = "PezikFchE8";
/** @brief ID výběru souboru zálohy modulu 68. */
static const char *s_fch_id_68 = "PezikFch68";
/** @brief Je otevřený výběr souboru zálohy modulu E8. */
static bool s_fch_open_e8 = false;
/** @brief Je otevřený výběr souboru zálohy modulu 68. */
static bool s_fch_open_68 = false;

/** @brief Volby rozsahu portů (klíče překladu), index = PezikSettingsUI::combo_idx. */
static const char *s_combo_items[PEZIK_SETUP_MODES] = {
    N_("Full size (default)"),
    N_("Upper Half"),
    N_("Lower Half"),
    N_("Custom")
};

/**
 * @brief Volba rozsahu odpovídající masce portů.
 * @param mask Maska portů.
 * @return 0 pro 0xFF, 1 pro 0xF0, 2 pro 0x0F, jinak 3 (vlastní).
 */
static int portmask_to_combo(uint8_t mask) {
    if (mask == 0xFF) return 0;
    if (mask == 0xF0) return 1;
    if (mask == 0x0F) return 2;
    return PEZIK_SETUP_MODE_CUSTOM;
}

/**
 * @brief Velikost modulu podle počtu zapnutých banků.
 * @param portmask Maska portů.
 * @return Velikost v kB (64 kB na zapnutý port).
 */
static int calc_size_kb(uint8_t portmask) {
    int count = 0;
    for (int i = 0; i < PEZIK_SETUP_PORTS; i++) {
        if (portmask & (1 << i)) count++;
    }
    return count * 64;
}

/**
 * @brief Načte rozepsané nastavení jednoho modulu z g_ramdisk.
 * @param ui         Cíl.
 * @param pezik_type Index modulu (RAMDISK_PEZIK_E8, RAMDISK_PEZIK_68).
 */
static void load_pezik_state(PezikSettingsUI *ui, int pezik_type) {
    st_RAMDISKPEZIK *p = &g_ramdisk.pezik[pezik_type];
    ui->connected = (p->connected == RAMDISK_CONNECTED);
    ui->portmask = (uint8_t)(p->portmask & 0xFF);
    ui->combo_idx = portmask_to_combo(ui->portmask);
    ui->backuped = (p->backuped == PEZIK_BACKUPED_YES);
    if (p->filepath) {
        snprintf(ui->filepath, sizeof(ui->filepath), "%s", p->filepath);
    } else {
        ui->filepath[0] = '\0';
    }
}

/**
 * @brief Vykreslí oddíl formuláře pro jeden modul PEZIK.
 *
 * Řádky: Connected (zaškrtávátko a volba rozsahu), Ports (hex) (přepínací
 * štítky; přepínat jdou jen při volbě "Custom" a aspoň jeden port zůstává
 * zapnutý), Backup file (zaškrtávátko a pole cesty s Browse...). Vše kromě
 * zaškrtávátka Connected je u nepřipojeného modulu zakázané.
 *
 * @param caption     Přeložený nadpis oddílu.
 * @param ui          Rozepsané nastavení modulu.
 * @param port_labels Popisky osmi portů (hex bez předpony).
 * @param labels      Přeložené popisky řádků: Connected, Ports (hex), Backup file.
 * @param items       Přeložené volby rozsahu (PEZIK_SETUP_MODES položek).
 * @param id          ID oddílu (ImGui::PushID()).
 * @param fch_open    Příznak otevřeného výběru souboru zálohy; nastaví se po stisku Browse...
 * @param fch_id      ID výběru souboru.
 * @param writer      Médium živého Peziku (RAMDISK_WRITER_PEZIK_E8 nebo _68): když
 *                    ustoupil druhému zapisovateli souboru zálohy, ukáže to
 *                    nápověda pod řádkem Backup file (E25c K2).
 * @pre Uvnitř otevřeného formuláře, pod device_state_lock().
 */
static void DrawPezikSection(const char *caption, PezikSettingsUI *ui, const char *const *port_labels, const char *const *labels,
                             const char *const *items, const char *id, bool *fch_open, const char *fch_id,
                             en_RAMDISK_WRITER writer) {
    ImGui::PushID(id);
    char size_text[32];
    snprintf(size_text, sizeof(size_text), "%d kB", calc_size_kb(ui->portmask));
    ui_form_section_value(caption, size_text);

    const float control_w = ui_form_control_width();
    const float gap = ui_px(UI_ROW_GAP);

    /* Připojení a volba rozsahu portů */
    ui_form_row(labels[0]);
    const ImVec2 row_pos = ImGui::GetCursorScreenPos();
    ui_checkbox("##connected", &ui->connected);
    const float check_w = ImGui::GetItemRectSize().x;

    ui_form_disabled_begin(!ui->connected);

    float combo_w = floorf(control_w * 0.5f);
    const float combo_fit = ui_combo_fit_width(items, PEZIK_SETUP_MODES);
    if (combo_w < combo_fit) combo_w = combo_fit;
    if (combo_w > control_w - check_w - gap) combo_w = control_w - check_w - gap;
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorScreenPos(ImVec2(row_pos.x + control_w - combo_w, row_pos.y));
    ImGui::SetNextItemWidth(combo_w);
    if (ui_combo("##mode", &ui->combo_idx, items, PEZIK_SETUP_MODES)) {
        switch (ui->combo_idx) {
            case 0: ui->portmask = 0xFF; break;
            case 1: ui->portmask = 0xF0; break;
            case 2: ui->portmask = 0x0F; break;
            /* vlastní: maska zůstává */
        }
    }

    /* Porty: přepínat jdou jen při vlastní volbě */
    ui_form_row(labels[1]);
    ui_form_disabled_begin(ui->combo_idx != PEZIK_SETUP_MODE_CUSTOM);
    bool port_on[PEZIK_SETUP_PORTS];
    for (int i = 0; i < PEZIK_SETUP_PORTS; i++) port_on[i] = (ui->portmask & (1 << i)) != 0;
    if (ui_toggle_chips("##ports", port_labels, port_on, PEZIK_SETUP_PORTS)) {
        uint8_t new_mask = 0;
        for (int i = 0; i < PEZIK_SETUP_PORTS; i++) {
            if (port_on[i]) new_mask |= (uint8_t)(1 << i);
        }
        /* nelze vypnout všechny: aspoň jeden port musí zůstat zapnutý */
        if (new_mask != 0) ui->portmask = new_mask;
    }
    ui_form_disabled_end();

    /* Záloha do souboru */
    ui_form_row(labels[2]);
    ui_checkbox("##backup", &ui->backuped);
    ui_form_disabled_begin(!ui->backuped);
    ImGui::SameLine(0.0f, gap);
    ImGui::SetNextItemWidth(control_w - check_w - gap);
    bool browse = false;
    ui_path_field("path", ui->filepath, (int)sizeof(ui->filepath), NULL, &browse);
    if (browse) {
        IGFD::FileDialogConfig config;
        config.path = (ui->filepath[0] != '\0') ? ui->filepath : ".";
        config.countSelectionMax = 1;
        config.flags = ImGuiFileDialogFlags_Modal |
                       ImGuiFileDialogFlags_DontShowHiddenFiles |
                       ImGuiFileDialogFlags_ShowDevicesButton;
        imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_RAMDISK, config);
        ImGuiFileDialog::Instance()->OpenDialog(fch_id, _("Select backup file"), ".dat,.*", config);
        *fch_open = true;
    }
    ui_form_disabled_end();

    ui_form_disabled_end();

    /* soubor zálohy zapisuje jiné médium a živý Pezik ustoupil (E25b);
     * stav nesmí být tichý (E25c K2). Platí, dokud uživatel nastavení
     * výslovně nezmění (OK v tomto okně). */
    if (ramdisk_writer_file_state(writer, NULL) == RAMDISK_FILE_SHARED)
        ui_form_hint(_("Backup file not written: another medium writes to the file. Changes are kept in memory only until you change the Pezik settings."));
    ImGui::PopID();
}

/**
 * @brief Vykreslí okno PEZIK RAM Disk Settings a případný výběr souboru zálohy.
 *
 * Při otevření zkopíruje nastavení obou modulů z g_ramdisk do rozepsané
 * kopie. OK (i Enter) předá kopii emu vláknu přes
 * ramdisk_request_pezik_init() (nejdřív E8, pak 68) a okno zavře; Cancel,
 * Esc a křížek okno zavřou beze změny. Na MZ-1500 má okno jen oddíl
 * Experimental PEZIK.
 *
 * @param p_open Příznak otevření okna; při zavření se nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
extern "C" void imgui_pezik_settings_window(bool *p_open) {
    if (!*p_open)
        return;

    /* Při prvním otevření zkopírovat aktuální hodnoty z g_ramdisk */
    if (!s_initialized) {
#if MZARCH != 1500
        load_pezik_state(&s_state.e8, RAMDISK_PEZIK_E8);
#endif
        load_pezik_state(&s_state.p68, RAMDISK_PEZIK_68);
        s_initialized = true;
    }

    /* popisky portů (hex bez předpony: popisek řádku říká hex) */
    static const char *const ports_e8[PEZIK_SETUP_PORTS] = { "E8", "E9", "EA", "EB", "EC", "ED", "EE", "EF" };
    static const char *const ports_68[PEZIK_SETUP_PORTS] = { "68", "69", "6A", "6B", "6C", "6D", "6E", "6F" };

    const char *labels[] = { _("Connected"), _("Ports (hex)"), _("Backup file") };
    const int label_count = (int)(sizeof(labels) / sizeof(labels[0]));
    const char *items[PEZIK_SETUP_MODES];
    for (int i = 0; i < PEZIK_SETUP_MODES; i++) items[i] = _(s_combo_items[i]);

    /* nejširší řádek: zaškrtávátko a kombo, nebo řada štítků */
    float control_px = ui_px(UI_CHECKBOX_SIZE) + ui_px(UI_GROUP_GAP) + ui_combo_fit_width(items, PEZIK_SETUP_MODES);
    const float chips_px = ui_toggle_chips_fit_width(ports_e8, PEZIK_SETUP_PORTS);
    if (chips_px > control_px) control_px = chips_px;
    const float win_w = ui_form_fit_window_width(PEZIK_SETUP_WIN_W, labels, label_count, control_px);

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse;

    /* ID okna = dřívější anglické jméno okna (záznam v souboru rozvržení platí dál) */
    const st_UI_WINDOW_SPEC win_spec = { _("PEZIK RAM Disk Settings"), "Settings for PEZIK Ramdisks##Settings for PEZIK Ramdisks", win_w, PEZIK_SETUP_WIN_H,
                                         win_w, 0.0f, flags, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open)) {
        bool do_ok = false;
        bool do_cancel = ui_window_escape_pressed();

        if (ui_form_begin("pezik_setup", labels, label_count)) {
#if MZARCH != 1500
            /* Standard PEZIK (E8) - na MZ-1500 není */
            DrawPezikSection(_("Standard PEZIK"), &s_state.e8, ports_e8, labels, items, "e8",
                             &s_fch_open_e8, s_fch_id_e8, RAMDISK_WRITER_PEZIK_E8);
#endif
            /* Experimental PEZIK (68) */
            DrawPezikSection(_("Experimental PEZIK"), &s_state.p68, ports_68, labels, items, "68",
                             &s_fch_open_68, s_fch_id_68, RAMDISK_WRITER_PEZIK_68);
            ui_form_end();
        }

        const char *buttons[] = { _L("Cancel"), _L("OK") };
        ui_dialog_footer_begin(NULL, buttons, 2);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY)) do_ok = true;
        ui_dialog_footer_end();

        if (do_ok) {
            /* Konfiguraci provede emu vlákno (ramdisk_request.h), v pořadí
             * E8 a pak 68. */
#if MZARCH != 1500
            /* Při zapínání E8 PEZIK - odpojit MZ-1R18 (sdílí porty 0xE8-0xEF) */
            ramdisk_request_pezik_init(RAMDISK_PEZIK_E8,
                                       s_state.e8.connected ? RAMDISK_CONNECTED : RAMDISK_DISCONNECTED,
                                       s_state.e8.portmask,
                                       s_state.e8.backuped ? PEZIK_BACKUPED_YES : PEZIK_BACKUPED_NO,
                                       s_state.e8.filepath, true);
#endif
            ramdisk_request_pezik_init(RAMDISK_PEZIK_68,
                                       s_state.p68.connected ? RAMDISK_CONNECTED : RAMDISK_DISCONNECTED,
                                       s_state.p68.portmask,
                                       s_state.p68.backuped ? PEZIK_BACKUPED_YES : PEZIK_BACKUPED_NO,
                                       s_state.p68.filepath, false);

            s_initialized = false;
            *p_open = false;
        } else if (do_cancel) {
            s_initialized = false;
            *p_open = false;
        }
    }
    ui_window_end();

    /* Zavření křížkem - zahodit dočasný stav */
    if (!*p_open) {
        s_initialized = false;
    }

    /* File chooser dialogy */
#if MZARCH != 1500
    if (s_fch_open_e8) {
        ImGui::SetNextWindowSize(ui_px2(457, 286), ImGuiCond_FirstUseEver);
        if (ImGuiFileDialog::Instance()->Display(s_fch_id_e8)) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
                snprintf(s_state.e8.filepath, sizeof(s_state.e8.filepath), "%s", path.c_str());
            }
            ImGuiFileDialog::Instance()->Close();
            s_fch_open_e8 = false;
        }
    }
#endif

    if (s_fch_open_68) {
        ImGui::SetNextWindowSize(ui_px2(457, 286), ImGuiCond_FirstUseEver);
        if (ImGuiFileDialog::Instance()->Display(s_fch_id_68)) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
                snprintf(s_state.p68.filepath, sizeof(s_state.p68.filepath), "%s", path.c_str());
            }
            ImGuiFileDialog::Instance()->Close();
            s_fch_open_68 = false;
        }
    }
}
