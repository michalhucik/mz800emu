/**
 * @file memext_load_dialog.cpp
 * @brief Dialog pro nahrání souboru do MemExt RAM nebo FLASH paměti
 *
 * Samotné čtení souboru do paměti MemExt provede emu vlákno
 * (memext_request_load()); dialog jen ověří, že soubor jde otevřít,
 * a zásah zařadí. Chybu čtení pak ohlásí okno zpráv. Otevření a délku
 * souboru zjišťuje memext_file_probe() (memext_file.h, cesta v UTF-8),
 * kterou volají i testy bez souborového dialogu.
 *
 * Okno skládá sdílené prvky formuláře (ui-imgui/uikit): oddíly Input file,
 * File offset a Memory range, patička Cancel a Load.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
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
#include "memext_content.h"
#include "memext_file.h"
#include "memext_range.h"

// Lokalizace
#include "i18n.h"

extern "C"
{
#include "emulator/hw-generic/memory/memext.h"
#include "emulator/hw-generic/memory/memext_request.h"
#include "baseui/baseui.h"
}

/** @brief Výchozí šířka okna v logických px (delší překlad ji zvětší). */
#define MEMEXT_LOAD_WIN_W 520.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define MEMEXT_LOAD_WIN_H 400.0f

/** @brief Dialog je otevřený. */
static bool s_load_open = false;
/** @brief Cílová paměť: RAM, nebo FLASH. */
static en_MemextContentType s_load_type = MEMEXT_CONTENT_RAM;
/** @brief Cesta vstupního souboru (nastavuje jen výběr souboru). */
static char s_load_filepath[1024] = "";
/** @brief Velikost vstupního souboru v bajtech; 0 = soubor není vybraný. */
static uint32_t s_load_file_size = 0;
/** @brief Posun v souboru, od kterého se čte. */
static uint32_t s_load_file_offset = 0;
/** @brief Adresa v paměti MemExt, od které se zapisuje. */
static uint32_t s_load_mem_from = 0;
/** @brief Počet nahrávaných bajtů. */
static uint32_t s_load_mem_size = MEMEXT_RAM_SIZE;
/** @brief Je otevřený výběr souboru. */
static bool s_load_fch_open = false;
/** @brief Chybová hláška v patičce; prázdná = žádná. */
static char s_load_error[256] = "";

/**
 * @brief Vykreslí za polem velikosti její hodnotu v kB vedlejší barvou.
 * @param size Velikost v bajtech.
 * @pre Uvnitř okna, na řádku za polem (volá ImGui::SameLine()).
 */
static void load_size_kb(uint32_t size) {
    char text[32];
    if ((size % 1024u) == 0) snprintf(text, sizeof(text), "%u kB", size / 1024u);
    else snprintf(text, sizeof(text), "%.2f kB", (double)size / 1024.0);
    ImGui::SameLine(0.0f, ui_px(UI_STEPPER_HINT_GAP));
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    /* malé písmo svisle na střed pole výšky UI_CONTROL_H */
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float off = floorf((ui_px(UI_CONTROL_H) - ImGui::GetFontSize()) * 0.5f);
    ImGui::GetWindowDrawList()->AddText(ImVec2(floorf(pos.x), pos.y + off), ui_col(UI_COL_TEXT_SECONDARY), text);
    ImGui::Dummy(ImVec2(ceilf(ImGui::CalcTextSize(text).x), ui_px(UI_CONTROL_H)));
    ImGui::PopFont();
}

/**
 * @brief Otevře dialog Load MemExt pro RAM nebo FLASH s výchozími hodnotami.
 * @param type Cílová paměť.
 * @post Dialog je otevřený, bez souboru, rozsah = celá paměť, bez chybové hlášky.
 */
extern "C" void imgui_memext_open_load(en_MemextContentType type) {
    s_load_type = type;
    s_load_open = true;
    s_load_filepath[0] = '\0';
    s_load_file_size = 0;
    s_load_file_offset = 0;
    s_load_mem_from = 0;
    s_load_mem_size = (type == MEMEXT_CONTENT_RAM) ? MEMEXT_RAM_SIZE : MEMEXT_FLASH_SIZE;
    s_load_error[0] = '\0';
}

/**
 * @brief Vykreslí dialog Load MemExt a případný výběr souboru.
 *
 * Browse... otevře výběr souboru; po výběru se zjistí velikost souboru
 * a velikost nahrávaného rozsahu se nastaví na menší z velikosti souboru
 * a paměti. Load (i Enter; jen se souborem a nenulovou velikostí) ověří, že
 * soubor jde otevřít a že rozsah leží v paměti a v souboru
 * (memext_range_valid(); velikost souboru se přitom zjistí znovu), a zařadí
 * nahrání přes memext_request_load(); při úspěchu okno zavře, jinak nic
 * nezařadí a ukáže hlášku v patičce. Cancel, Esc a křížek okno zavřou bez
 * akce.
 *
 * Meze polí: posun 0 až velikost souboru - 1; počátek 0 až velikost paměti
 * - 1; velikost 0 až zbytek paměti od počátku, nejvýš zbytek souboru od
 * posunu. Velikost se ořízne v každém snímku (memext_range_clamp_load()),
 * tedy i po změně počátku nebo posunu, ne jen při zápisu do pole velikosti.
 *
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
extern "C" void imgui_memext_load_dialog(void) {
    if (!s_load_open) return;

    uint32_t max_mem = (s_load_type == MEMEXT_CONTENT_RAM) ? MEMEXT_RAM_SIZE : MEMEXT_FLASH_SIZE;
    const char *title = (s_load_type == MEMEXT_CONTENT_RAM) ?
        _("Load MemExt RAM from File") : _("Load MemExt FLASH from File");
    /* ID okna = dřívější anglické jméno okna (záznam v souboru rozvržení platí dál) */
    const char *win_id = (s_load_type == MEMEXT_CONTENT_RAM) ?
        "Load MemExt RAM From File" : "Load MemExt FLASH From File";

    const char *labels[] = { _("File"), _("File size"), _("Offset"), _("From"), _("Size (bytes)") };
    enum { L_FILE, L_FILE_SIZE, L_OFFSET, L_FROM, L_SIZE, L_COUNT };
    const float win_w = ui_form_fit_window_width(MEMEXT_LOAD_WIN_W, labels, L_COUNT, ui_hexdec_field_width(max_mem));

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;

    const st_UI_WINDOW_SPEC win_spec = { title, win_id, win_w, MEMEXT_LOAD_WIN_H, win_w, 0.0f, flags, UI_WINDOW_PLACE_NEAR_MOUSE, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, &s_load_open)) {
        bool do_load = false;
        bool do_cancel = ui_window_escape_pressed();

        if (ui_form_begin("memext_load", labels, L_COUNT)) {
            /* Oddíl: vstupní soubor */
            ui_form_section(_("Input file"));

            ui_form_row(labels[L_FILE]);
            bool browse = false;
            ui_path_field_readonly("path", s_load_filepath, NULL, &browse);
            if (browse) {
                IGFD::FileDialogConfig config;
                config.path = ".";
                config.countSelectionMax = 1;
                config.flags = ImGuiFileDialogFlags_Modal |
                               ImGuiFileDialogFlags_DontShowHiddenFiles |
                               ImGuiFileDialogFlags_ShowDevicesButton;
                imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_MEMEXT, config);
                ImGuiFileDialog::Instance()->OpenDialog("MemextLoadFch", _("Select file"), ".*", config);
                s_load_fch_open = true;
            }

            /* velikost souboru: řádek je vidět vždy, bez souboru s pomlčkou */
            ui_form_row(labels[L_FILE_SIZE]);
            {
                char text[64];
                if (s_load_file_size > 0) snprintf(text, sizeof(text), _("0x%08X (%u bytes)"), s_load_file_size, s_load_file_size);
                else snprintf(text, sizeof(text), "-");
                UiMonoFontScope mono;
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(text);
            }

            /* všechna tři pole mají šířku podle větší z velikostí paměti a souboru (společné hrany) */
            const uint32_t layout_max = (s_load_file_size > max_mem) ? s_load_file_size : max_mem;

            /* Oddíl: posun v souboru */
            ui_form_section(_("File offset"));
            ui_form_row(labels[L_OFFSET]);
            ui_hexdec_set_next_layout_max(layout_max);
            ui_hexdec_field("foffset", &s_load_file_offset, s_load_file_size > 0 ? s_load_file_size - 1 : 0);

            /* Oddíl: rozsah paměti */
            ui_form_section(_("Memory range"));

            ui_form_row(labels[L_FROM]);
            ui_hexdec_set_next_layout_max(layout_max);
            ui_hexdec_field("mfrom", &s_load_mem_from, max_mem - 1);

            ui_form_row(labels[L_SIZE]);
            /* velikost se ořízne i po změně počátku nebo posunu, ne jen při zápisu do pole velikosti */
            memext_range_clamp_load(max_mem, s_load_file_size, &s_load_file_offset, &s_load_mem_from, &s_load_mem_size);
            uint32_t max_size = memext_range_max_size(max_mem, s_load_mem_from);
            if (s_load_file_size > 0 && (s_load_file_size - s_load_file_offset) < max_size) {
                max_size = s_load_file_size - s_load_file_offset;
            }
            ui_hexdec_set_next_layout_max(layout_max);
            ui_hexdec_field("msize", &s_load_mem_size, max_size);
            load_size_kb(s_load_mem_size);

            ui_form_end();
        }

        /* Patička: chybová hláška vlevo, tlačítka vpravo */
        const char *buttons[] = { _L("Cancel"), _L("Load") };
        ui_dialog_footer_begin_error(s_load_error, buttons, 2);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        bool can_load = memext_range_can_load(s_load_filepath[0] != '\0', s_load_file_size, s_load_mem_size);
        ImGui::BeginDisabled(!can_load);
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY)) do_load = true;
        ImGui::EndDisabled();
        ui_dialog_footer_end();

        if (do_load && can_load) {
            /* Otevření a rozsah ověří dialog (chyba zůstane v dialogu), čtení
             * do paměti MemExt provede emu vlákno. Kontrola rozsahu nezávisí
             * na polích dialogu; velikost souboru se zjišťuje znovu, protože
             * se od výběru mohl změnit. */
            long file_end = -1;
            const bool opened = memext_file_probe(s_load_filepath, &file_end);
            if (!memext_range_valid(max_mem, s_load_mem_from, s_load_mem_size)) {
                snprintf(s_load_error, sizeof(s_load_error), "%s", _("Range is outside the memory"));
            } else if (opened && file_end >= 0 && !memext_range_valid((uint32_t)file_end, s_load_file_offset, s_load_mem_size)) {
                snprintf(s_load_error, sizeof(s_load_error), "%s", _("Range is outside the file"));
            } else if (opened) {
                if (memext_request_load(s_load_type == MEMEXT_CONTENT_FLASH, s_load_filepath,
                                        s_load_file_offset, s_load_mem_from, s_load_mem_size)) {
                    s_load_open = false;
                } else {
                    snprintf(s_load_error, sizeof(s_load_error), "%s", _("Cannot open file"));
                }
            } else {
                snprintf(s_load_error, sizeof(s_load_error), "%s", _("Cannot open file"));
            }
        } else if (do_cancel) {
            s_load_open = false;
        }
    }
    ui_window_end();

    /* File chooser */
    if (s_load_fch_open) {
        ImGui::SetNextWindowSize(ui_px2(457, 286), ImGuiCond_FirstUseEver);
        if (ImGuiFileDialog::Instance()->Display("MemextLoadFch")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
                snprintf(s_load_filepath, sizeof(s_load_filepath), "%s", path.c_str());
                /* Zjistit velikost souboru. Délka -1 = přesun na konec selhal;
                 * dřív se pak brala poloha z ftell() u právě otevřeného souboru,
                 * tedy 0 (předpoklad: neúspěšný fseek() polohu nemění, [neověřeno]) */
                long file_end = -1;
                if (memext_file_probe(s_load_filepath, &file_end)) {
                    s_load_file_size = (file_end >= 0) ? (uint32_t)file_end : 0;
                    /* Výchozí velikost = minimum z file_size a max_mem */
                    uint32_t max_mem_local = (s_load_type == MEMEXT_CONTENT_RAM) ? MEMEXT_RAM_SIZE : MEMEXT_FLASH_SIZE;
                    s_load_mem_size = (s_load_file_size < max_mem_local) ? s_load_file_size : max_mem_local;
                }
            }
            ImGuiFileDialog::Instance()->Close();
            s_load_fch_open = false;
        }
    }
}
