/**
 * @file rom_settings_window.cpp
 * @brief Konfigurační dialog pro uživatelem definované ROM soubory
 *
 * Nahoře volba CMT hack patch, pod ní dvě záložky: hlavní ROM binárky
 * ("ROM") a ROM s CMT hack patchem ("CMT hack patch ROM"). Každá sada
 * podporuje all-in-one (16 KB) nebo 3 samostatné soubory.
 *
 * Okno skládá sdílené prvky formuláře a lištu záložek (ui-imgui/uikit).
 * Záložka CMT hack patch ROM je dostupná vždy; mimo volbu "Custom ROM" je
 * její obsah zakázaný a nad ním je věta nápovědy. Zakázané jsou i řádky
 * nezvoleného zdroje. Okno tak s volbou ani se záložkou nemění velikost.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "main.h"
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
#include "emulator/hw-generic/memory/rom.h"
#include "emulator/hw-generic/memory/rom_request.h"
#include "emulator/hw-generic/cmt/cmthack.h"
}

/** @brief Výchozí šířka okna v logických px (delší překlad ji zvětší). */
#define ROM_SETUP_WIN_W 560.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define ROM_SETUP_WIN_H 400.0f
/** @brief Počet voleb CMT hack patch (položek s_cmthack_items). */
#define ROM_SETUP_CMTHACK_MODES 3
/** @brief Index volby CMT hack patch "Custom ROM": jen u ní platí záložka CMT hack patch ROM. */
#define ROM_SETUP_CMTHACK_CUSTOM 2

/** @brief Rozepsané cesty jedné sady ROM (hlavní, nebo s CMT hack patchem). */
struct RomPanelUI {
    bool allinone;          /**< true = jeden soubor se všemi ROM, false = samostatné soubory */
    char allinone_fp[1024]; /**< cesta souboru se všemi ROM */
    char mz700_fp[1024];    /**< cesta ROM 0x0000 */
    char cgrom_fp[1024];    /**< cesta CG-ROM */
    char mz800_fp[1024];    /**< cesta ROM 0xE000 (nepovinná) */
};

/** @brief Rozepsané nastavení dialogu (do jádra ho předá OK). */
struct RomSettingsState {
    RomPanelUI main;        /**< hlavní ROM */
    int cmthack_idx;        /**< 0 = vypnuto, 1 = výchozí patch, 2 = vlastní ROM (hodnoty en_ROM_CMTHACK) */
    RomPanelUI cmthack;     /**< ROM s CMT hack patchem */
};

/** @brief Rozepsané nastavení. */
static RomSettingsState s_state;
/** @brief Rozepsané nastavení je načtené z g_rom (do zavření okna). */
static bool s_initialized = false;

/** @brief Je otevřený výběr souboru ROM. */
static bool s_fch_open = false;
/** @brief ID otevřeného výběru souboru. */
static char s_fch_id[64] = "";
/** @brief Buffer cesty, do kterého se zapíše výsledek výběru; NULL = žádný. */
static char *s_fch_target = NULL;
/** @brief Velikost bufferu s_fch_target v bajtech. */
static int s_fch_target_size = 0;

/** @brief Volby CMT hack patch (klíče překladu), index = RomSettingsState::cmthack_idx. */
static const char *s_cmthack_items[ROM_SETUP_CMTHACK_MODES] = {
    N_("Disabled"),
    N_("Default"),
    N_("Custom ROM")
};

/** @brief Indexy popisků řádků formuláře. */
enum { ROM_L_CMTHACK, ROM_L_SOURCE, ROM_L_ALLINONE, ROM_L_MZ700, ROM_L_CGROM, ROM_L_MZ800, ROM_L_COUNT };

/**
 * @brief Zkopíruje cestu z jádra do bufferu dialogu.
 * @param dst      Cílový buffer.
 * @param dst_size Velikost bufferu v bajtech.
 * @param src      Cesta z g_rom; NULL = prázdná.
 */
static void copy_path(char *dst, size_t dst_size, const char *src) {
    if (src) snprintf(dst, dst_size, "%s", src);
    else dst[0] = '\0';
}

/**
 * @brief Načte rozepsané nastavení z g_rom.
 */
static void load_state(void) {
    /* Hlavní ROM */
    s_state.main.allinone = (g_rom.user_defined_allinone == ROM_BOOL_YES);
    copy_path(s_state.main.allinone_fp, sizeof(s_state.main.allinone_fp), g_rom.user_defined_allinone_fp);
    copy_path(s_state.main.mz700_fp, sizeof(s_state.main.mz700_fp), g_rom.user_defined_mz700_fp);
    copy_path(s_state.main.cgrom_fp, sizeof(s_state.main.cgrom_fp), g_rom.user_defined_cgrom_fp);
    copy_path(s_state.main.mz800_fp, sizeof(s_state.main.mz800_fp), g_rom.user_defined_mz800_fp);

    /* CMT Hack */
    s_state.cmthack_idx = (int)g_rom.user_defined_cmthack_type;
    s_state.cmthack.allinone = (g_rom.user_defined_cmthack_allinone == ROM_BOOL_YES);
    copy_path(s_state.cmthack.allinone_fp, sizeof(s_state.cmthack.allinone_fp), g_rom.user_defined_cmthack_allinone_fp);
    copy_path(s_state.cmthack.mz700_fp, sizeof(s_state.cmthack.mz700_fp), g_rom.user_defined_cmthack_mz700_fp);
    copy_path(s_state.cmthack.cgrom_fp, sizeof(s_state.cmthack.cgrom_fp), g_rom.user_defined_cmthack_cgrom_fp);
    copy_path(s_state.cmthack.mz800_fp, sizeof(s_state.cmthack.mz800_fp), g_rom.user_defined_cmthack_mz800_fp);
}

/**
 * @brief Otevře modální výběr souboru ROM.
 * @param id          ID výběru (jedinečné pro řádek).
 * @param target      Buffer cesty, do kterého přijde výsledek; platný do zavření výběru.
 * @param target_size Velikost bufferu v bajtech.
 * @post s_fch_open je true; výsledek zpracuje imgui_rom_settings_window().
 */
static void open_file_chooser(const char *id, char *target, int target_size) {
    snprintf(s_fch_id, sizeof(s_fch_id), "%s", id);
    s_fch_target = target;
    s_fch_target_size = target_size;

    IGFD::FileDialogConfig config;
    config.path = (target[0] != '\0') ? target : ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal |
                   ImGuiFileDialogFlags_DontShowHiddenFiles |
                   ImGuiFileDialogFlags_ShowDevicesButton;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_ROM, config);
    ImGuiFileDialog::Instance()->OpenDialog(s_fch_id, _("Select ROM file"), ".rom,.bin,.*", config);
    s_fch_open = true;
}

/**
 * @brief Řádek formuláře s cestou souboru ROM a tlačítkem Browse...
 *
 * @param label         Přeložený popisek řádku.
 * @param filepath      Buffer cesty.
 * @param filepath_size Velikost bufferu v bajtech.
 * @param browse_id     ID řádku a výběru souboru.
 * @param enabled       false = řádek je zakázaný.
 * @param optional      true = tooltip řádku říká, že soubor je nepovinný (i u zakázaného řádku).
 * @pre Uvnitř otevřeného formuláře.
 */
static void DrawFileRow(const char *label, char *filepath, int filepath_size,
                        const char *browse_id, bool enabled, bool optional = false) {
    ui_form_disabled_begin(!enabled);
    ui_form_row(label);
    bool browse = false;
    ui_path_field(browse_id, filepath, filepath_size, NULL, &browse);
    if (browse) open_file_chooser(browse_id, filepath, filepath_size);
    ui_form_disabled_end();

    if (optional && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
        ui_tooltip_show(_("optional"));
    }
}

/**
 * @brief Vykreslí tělo záložky: formulář jedné sady ROM (hlavní i s CMT hack patchem).
 *
 * Řádky: volitelná věta nápovědy, Source (jeden soubor, nebo samostatné
 * soubory), All-in-one ROM, dělicí linka, ROM 0x0000, CG-ROM, ROM 0xE000.
 * Řádky nezvoleného zdroje jsou zakázané.
 *
 * Věta nápovědy říká, proč je sada zakázaná. U povolené sady se kreslí
 * neviditelně (průhlednost 0), takže zabírá stejné místo a řádky pod ní
 * se s volbou CMT hack patch neposouvají.
 *
 * @param hint      Přeložená věta nápovědy nad řádky; NULL = sada větu nemá a místo se nevyhrazuje.
 * @param panel     Rozepsané cesty sady.
 * @param enabled   false = všechny řádky sady jsou zakázané a věta nápovědy je vidět.
 * @param id_prefix ID formuláře sady; přípona ID řádků a výběrů souborů.
 * @param labels    Přeložené popisky řádků (indexy ROM_L_*).
 * @param sources   Přeložené popisky přepínače zdroje: jeden soubor, samostatné soubory.
 * @pre Uvnitř ui_tabs_body_begin() / ui_tabs_body_end(), mimo formulář.
 */
static void DrawRomPanel(const char *hint, RomPanelUI *panel, bool enabled, const char *id_prefix,
                         const char *const *labels, const char *const *sources) {
    if (!ui_form_begin(id_prefix, labels, ROM_L_COUNT)) return;

    if (hint) {
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, enabled ? 0.0f : ImGui::GetStyle().Alpha);
        ui_form_hint(hint);
        ImGui::PopStyleVar();
    }

    ui_form_disabled_begin(!enabled);

    ui_form_row(labels[ROM_L_SOURCE]);
    int source = panel->allinone ? 0 : 1;
    if (ui_segmented("##source", sources, 2, &source)) panel->allinone = (source == 0);

    /* All-in-one file path */
    char aio_browse[64];
    snprintf(aio_browse, sizeof(aio_browse), "aio_%s", id_prefix);
    DrawFileRow(labels[ROM_L_ALLINONE], panel->allinone_fp, sizeof(panel->allinone_fp),
                aio_browse, enabled && panel->allinone);

    ui_divider();

    bool sep_enabled = enabled && !panel->allinone;

    char mz700_id[64], cgrom_id[64], mz800_id[64];
    snprintf(mz700_id, sizeof(mz700_id), "mz700_%s", id_prefix);
    snprintf(cgrom_id, sizeof(cgrom_id), "cgrom_%s", id_prefix);
    snprintf(mz800_id, sizeof(mz800_id), "mz800_%s", id_prefix);

    DrawFileRow(labels[ROM_L_MZ700], panel->mz700_fp, sizeof(panel->mz700_fp), mz700_id, sep_enabled);
    DrawFileRow(labels[ROM_L_CGROM], panel->cgrom_fp, sizeof(panel->cgrom_fp), cgrom_id, sep_enabled);
    DrawFileRow(labels[ROM_L_MZ800], panel->mz800_fp, sizeof(panel->mz800_fp), mz800_id, sep_enabled, true);

    ui_form_disabled_end();
    ui_form_end();
}

/**
 * @brief Vykreslí okno User Defined ROM Settings a případný výběr souboru ROM.
 *
 * Při otevření zkopíruje nastavení z g_rom do rozepsané kopie. Obě záložky
 * upravují tutéž kopii; přepnutí záložky nic neukládá. OK (i Enter) předá
 * kopii emu vláknu přes rom_request_set_user_defined() a okno zavře;
 * Cancel, Esc a křížek okno zavřou beze změny.
 *
 * @param p_open Příznak otevření okna; při zavření se nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
extern "C" void imgui_rom_settings_window(bool *p_open) {
    if (!*p_open)
        return;

    if (!s_initialized) {
        load_state();
        s_initialized = true;
    }

    const char *labels[ROM_L_COUNT] = {
        _("CMT hack patch"), _("Source"), _("All-in-one ROM"), _("ROM 0x0000"), _("CG-ROM"), _("ROM 0xE000")
    };
    const char *cmthack_items[ROM_SETUP_CMTHACK_MODES];
    for (int i = 0; i < ROM_SETUP_CMTHACK_MODES; i++) cmthack_items[i] = _(s_cmthack_items[i]);
    const char *sources[2] = { _("All-in-one file"), _("Separate files") };

    float control_px = ui_segmented_fit_width(sources, 2);
    const float combo_px = ui_combo_fit_width(cmthack_items, ROM_SETUP_CMTHACK_MODES);
    if (combo_px > control_px) control_px = combo_px;
    const float win_w = ui_form_fit_window_width(ROM_SETUP_WIN_W, labels, ROM_L_COUNT, control_px);

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse;

    const st_UI_WINDOW_SPEC win_spec = { _("User Defined ROM Settings"), "User Defined ROM Settings##User Defined ROM Settings", win_w, ROM_SETUP_WIN_H,
                                         win_w, 0.0f, flags, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open)) {
        bool do_ok = false;
        bool do_cancel = ui_window_escape_pressed();

        /* volba CMT hack patch nad záložkami; všechny formuláře okna mají společný sloupec popisků */
        if (ui_form_begin("rom_setup", labels, ROM_L_COUNT)) {
            ui_form_row(labels[ROM_L_CMTHACK]);
            ui_combo("##cmthack", &s_state.cmthack_idx, cmthack_items, ROM_SETUP_CMTHACK_MODES);
            ui_form_end();
        }
        ui_gap(UI_GROUP_GAP);

        if (ui_tabs_begin("rom_tabs")) {
            /* hlavní ROM */
            if (ui_tab(_L("ROM"))) {
                ui_tabs_body_begin("main");
                DrawRomPanel(NULL, &s_state.main, true, "main", labels, sources);
                ui_tabs_body_end();
            }
            /* ROM s CMT hack patchem platí jen pro volbu vlastní ROM; jinak je obsah záložky vidět zakázaný */
            if (ui_tab(_L("CMT hack patch ROM"))) {
                ui_tabs_body_begin("cmth");
                DrawRomPanel(_("Used only when CMT hack patch is set to Custom ROM."), &s_state.cmthack,
                             s_state.cmthack_idx == ROM_SETUP_CMTHACK_CUSTOM, "cmth", labels, sources);
                ui_tabs_body_end();
            }
            ui_tabs_end();
        }

        const char *buttons[] = { _L("Cancel"), _L("OK") };
        ui_dialog_footer_begin(NULL, buttons, 2);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY)) do_ok = true;
        ui_dialog_footer_end();

        if (do_ok) {
            /* Nastavení použije emu vlákno (přepis cest v g_rom, nové
             * načtení souborů a přeinstalace vybrané uživatelské ROM). */
            st_ROM_USER_DEFINED_SETTINGS s;
            s.allinone = s_state.main.allinone ? ROM_BOOL_YES : ROM_BOOL_NO;
            s.allinone_fp = s_state.main.allinone_fp;
            s.mz700_fp = s_state.main.mz700_fp;
            s.cgrom_fp = s_state.main.cgrom_fp;
            s.mz800_fp = s_state.main.mz800_fp;
            s.cmthack_type = (en_ROM_CMTHACK)s_state.cmthack_idx;
            s.cmthack_allinone = s_state.cmthack.allinone ? ROM_BOOL_YES : ROM_BOOL_NO;
            s.cmthack_allinone_fp = s_state.cmthack.allinone_fp;
            s.cmthack_mz700_fp = s_state.cmthack.mz700_fp;
            s.cmthack_cgrom_fp = s_state.cmthack.cgrom_fp;
            s.cmthack_mz800_fp = s_state.cmthack.mz800_fp;
            rom_request_set_user_defined(&s);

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

    /* File chooser dialog */
    if (s_fch_open && s_fch_target) {
        ImGui::SetNextWindowSize(ui_px2(457, 286), ImGuiCond_FirstUseEver);
        if (ImGuiFileDialog::Instance()->Display(s_fch_id)) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
                snprintf(s_fch_target, s_fch_target_size, "%s", path.c_str());
            }
            ImGuiFileDialog::Instance()->Close();
            s_fch_open = false;
            s_fch_target = NULL;
        }
    }
}
