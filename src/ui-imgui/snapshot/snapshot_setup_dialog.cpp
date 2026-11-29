/**
 * @file snapshot_setup_dialog.cpp
 * @brief Okno Snapshot Settings: nastavení snapshot systému.
 *
 * Formulář o dvou sloupcích ze sdílených prvků (ui_form.h, ui_widgets.h).
 * Okno upravuje pracovní kopii nastavení; do g_snapshot_settings ji zapíše
 * až tlačítko OK (nebo Enter). Cancel, Esc a křížek kopii zahodí.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "main.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"

// Lokalizace
#include "i18n.h"

extern "C"
{
#include "snapshot/snapshot.h"
}

/** @brief Výchozí šířka okna v logických px (delší překlad ji zvětší). */
#define SNAPSHOT_SETUP_WIN_W 420.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define SNAPSHOT_SETUP_WIN_H 440.0f
/** @brief Přípona souboru snapshotu zobrazená za polem jména. */
#define SNAPSHOT_SETUP_SUFFIX ".mzs"
/** @brief Počet režimů Quick Save (položek s_quicksave_modes). */
#define SNAPSHOT_SETUP_QUICKSAVE_MODES 3
/** @brief Index režimu Quick Save "Rotational" (jen u něj jde nastavit počet snapshotů; jinde je řádek zakázaný). */
#define SNAPSHOT_SETUP_QUICKSAVE_ROTATIONAL 2
/** @brief Počet voleb chování po načtení (položek s_resume_modes). */
#define SNAPSHOT_SETUP_RESUME_MODES 3

/** @brief Pracovní kopie nastavení (do g_snapshot_settings ji zapíše OK). */
static st_SNAPSHOT_SETTINGS s_settings;
/** @brief Pracovní kopie je načtená z g_snapshot_settings (do zavření okna). */
static bool s_initialized = false;

/** @brief Je otevřený výběr adresáře. */
static bool s_dir_chooser_open = false;

/** @brief Režimy Quick Save (klíče překladu), index = st_SNAPSHOT_SETTINGS::quicksave_mode. */
static const char *s_quicksave_modes[SNAPSHOT_SETUP_QUICKSAVE_MODES] = {
    N_("Basic"),
    N_("Incremental"),
    N_("Rotational")
};

/** @brief Chování po načtení (klíče překladu), index = load_resume_mode a quickload_resume_mode. */
static const char *s_resume_modes[SNAPSHOT_SETUP_RESUME_MODES] = {
    N_("Always Run"),
    N_("Always Pause"),
    N_("Previous State")
};

/**
 * @brief Otevře modální výběr výchozího adresáře snapshotů.
 * @post s_dir_chooser_open je true; výsledek zpracuje imgui_snapshot_setup_dialog().
 */
static void snapshot_setup_open_dir_chooser(void)
{
    IGFD::FileDialogConfig config;
    config.path = s_settings.default_directory[0] ? s_settings.default_directory : ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal |
                   ImGuiFileDialogFlags_DontShowHiddenFiles |
                   ImGuiFileDialogFlags_ShowDevicesButton;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_SNAPSHOT, config);
    ImGuiFileDialog::Instance()->OpenDialog(
        "SnapshotDirChooser", _("Select Directory"), nullptr, config);
    s_dir_chooser_open = true;
}

/**
 * @brief Vykreslí okno Snapshot Settings a případný výběr adresáře.
 *
 * Volá se každý snímek; kreslí jen při g_gui->showSnapshotSetupWindow.
 * Při otevření zkopíruje g_snapshot_settings do pracovní kopie. OK (i Enter)
 * zapíše pracovní kopii do g_snapshot_settings a okno zavře; Cancel, Esc
 * a křížek okno zavřou beze změny.
 *
 * @pre UI vlákno, uvnitř snímku ImGui; g_gui je platné.
 */
extern "C" void imgui_snapshot_setup_dialog(void)
{
    if (!g_gui->showSnapshotSetupWindow)
        return;

    /* Při prvním otevření zkopírovat aktuální nastavení */
    if (!s_initialized) {
        s_settings = g_snapshot_settings;
        s_initialized = true;
    }

    /* přeložené texty; popisky řádků určují šířku sloupce popisků */
    const char *labels[] = {
        _("Default directory"), _("Compression level"), _("Mode"), _("File name"),
        _("Max snapshots"), _("After Load Snapshot"), _("After Quick Load")
    };
    enum { L_DIR, L_COMPRESS, L_MODE, L_NAME, L_SLOTS, L_LOAD, L_QUICKLOAD, L_COUNT };
    const char *quicksave_items[SNAPSHOT_SETUP_QUICKSAVE_MODES];
    for (int i = 0; i < SNAPSHOT_SETUP_QUICKSAVE_MODES; i++) quicksave_items[i] = _(s_quicksave_modes[i]);
    const char *resume_items[SNAPSHOT_SETUP_RESUME_MODES];
    for (int i = 0; i < SNAPSHOT_SETUP_RESUME_MODES; i++) resume_items[i] = _(s_resume_modes[i]);

    float control_px = ui_combo_fit_width(quicksave_items, SNAPSHOT_SETUP_QUICKSAVE_MODES);
    const float resume_px = ui_combo_fit_width(resume_items, SNAPSHOT_SETUP_RESUME_MODES);
    if (resume_px > control_px) control_px = resume_px;
    const float win_w = ui_form_fit_window_width(SNAPSHOT_SETUP_WIN_W, labels, L_COUNT, control_px);

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse;

    const st_UI_WINDOW_SPEC win_spec = { _("Snapshot Settings"), "Snapshot Settings##Snapshot Settings", win_w, SNAPSHOT_SETUP_WIN_H,
                                         win_w, 0.0f, flags, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, &g_gui->showSnapshotSetupWindow)) {
        bool do_ok = false;
        bool do_cancel = ui_window_escape_pressed();

        if (ui_form_begin("snapshot_setup", labels, L_COUNT)) {
            /* Výchozí adresář */
            ui_form_row(labels[L_DIR]);
            bool browse = false;
            ui_path_field("dir", s_settings.default_directory, (int)sizeof(s_settings.default_directory), NULL, &browse);
            if (browse) snapshot_setup_open_dir_chooser();

            /* Výchozí volby uložení */
            ui_form_section(_("Default Save Options"));
            ui_form_row_nolabel();
            ui_checkbox(_L("Include RAM disk content"), &s_settings.include_ramdisk);
            ui_form_row_nolabel();
            ui_checkbox(_L("Include MEMEXT content"), &s_settings.include_memext);
            ui_form_row(labels[L_COMPRESS]);
            ui_slider_int("##compress", &s_settings.compression_level, 0, 9);

            /* Quick Save */
            ui_form_section(_("Quick Save"));
            ui_form_row(labels[L_MODE]);
            ui_combo("##mode", &s_settings.quicksave_mode, quicksave_items, SNAPSHOT_SETUP_QUICKSAVE_MODES);

            ui_form_row(labels[L_NAME]);
            {
                /* pole jména a přípona vedlejší barvou dohromady na šířku sloupce prvků */
                UiMonoFontScope mono;
                const float gap = ui_px(UI_ROW_GAP);
                const float suffix_w = ceilf(ImGui::CalcTextSize(SNAPSHOT_SETUP_SUFFIX).x);
                ImGui::SetNextItemWidth(ui_form_control_width() - suffix_w - gap);
                ImGui::InputText("##qsname", s_settings.quicksave_filename,
                                 sizeof(s_settings.quicksave_filename));
                ImGui::SameLine(0.0f, gap);
                ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
                ImGui::TextUnformatted(SNAPSHOT_SETUP_SUFFIX);
                ImGui::PopStyleColor();
            }

            /* Počet snapshotů platí jen pro režim Rotational; jinde je řádek vidět zakázaný, aby okno neměnilo výšku */
            ui_form_disabled_begin(s_settings.quicksave_mode != SNAPSHOT_SETUP_QUICKSAVE_ROTATIONAL);
            ui_form_row(labels[L_SLOTS]);
            ui_slider_int("##maxslots", &s_settings.quicksave_max_slots, 2, 20);
            ui_form_disabled_end();

            /* Chování po načtení */
            ui_form_section(_("After Load"));
            ui_form_row(labels[L_LOAD]);
            ui_combo("##resume_load", &s_settings.load_resume_mode, resume_items, SNAPSHOT_SETUP_RESUME_MODES);
            ui_form_row(labels[L_QUICKLOAD]);
            ui_combo("##resume_quickload", &s_settings.quickload_resume_mode, resume_items, SNAPSHOT_SETUP_RESUME_MODES);

            ui_form_end();
        }

        const char *buttons[] = { _L("Cancel"), _L("OK") };
        ui_dialog_footer_begin(NULL, buttons, 2);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY)) do_ok = true;
        ui_dialog_footer_end();

        if (do_ok) {
            /* Aplikovat nastavení */
            g_snapshot_settings = s_settings;
            s_initialized = false;
            g_gui->showSnapshotSetupWindow = false;
        } else if (do_cancel) {
            s_initialized = false;
            g_gui->showSnapshotSetupWindow = false;
        }
    }
    ui_window_end();

    /* Zavření křížkem - zahodit dočasný stav */
    if (!g_gui->showSnapshotSetupWindow) {
        s_initialized = false;
    }

    /* Directory chooser dialog (modální, vykresluje se nad setup oknem) */
    if (s_dir_chooser_open) {
        ImGui::SetNextWindowSize(ui_px2(457, 286), ImGuiCond_FirstUseEver);
        if (ImGuiFileDialog::Instance()->Display("SnapshotDirChooser")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string dir = ImGuiFileDialog::Instance()->GetCurrentPath();
                snprintf(s_settings.default_directory,
                         sizeof(s_settings.default_directory),
                         "%s", dir.c_str());
            }
            ImGuiFileDialog::Instance()->Close();
            s_dir_chooser_open = false;
        }
    }
}
