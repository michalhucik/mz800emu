/**
 * @file memext_save_dialog.cpp
 * @brief Dialog pro uložení obsahu MemExt RAM nebo FLASH do souboru
 *
 * Okno skládá sdílené prvky formuláře (ui-imgui/uikit): oddíly Memory
 * range a MZF header, patička Cancel a Save. Cílový soubor se volí až po
 * stisku Save ve výběru souboru; zápis proběhne po jeho potvrzení
 * funkcí memext_file_save() (memext_file.h), kterou volají i testy.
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
}

/** @brief Výchozí šířka okna v logických px (delší překlad ji zvětší). */
#define MEMEXT_SAVE_WIN_W 520.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define MEMEXT_SAVE_WIN_H 440.0f
/** @brief Výška pole komentáře hlavičky MZF v logických px. */
#define MEMEXT_SAVE_COMMENT_H 72.0f
/** @brief Délka jména souboru v hlavičce MZF ve znacích (st_MEMEXT_MZF_HEADER::filename). */
#define MEMEXT_SAVE_MZF_NAME_LEN MEMEXT_FILE_MZF_NAME_LEN
/** @brief Délka komentáře v hlavičce MZF ve znacích (st_MEMEXT_MZF_HEADER::comment). */
#define MEMEXT_SAVE_MZF_COMMENT_LEN MEMEXT_FILE_MZF_COMMENT_LEN

/** @brief Dialog je otevřený. */
static bool s_save_open = false;
/** @brief Zdrojová paměť: RAM, nebo FLASH. */
static en_MemextContentType s_save_type = MEMEXT_CONTENT_RAM;
/** @brief Adresa v paměti MemExt, od které se ukládá. */
static uint32_t s_save_mem_from = 0;
/** @brief Počet ukládaných bajtů. */
static uint32_t s_save_mem_size = MEMEXT_RAM_SIZE;
/** @brief Před data zapsat hlavičku MZF. */
static bool s_save_add_mzf = false;
/** @brief Hlavička MZF: typ souboru. */
static uint8_t s_save_mzf_type = 0x01;
/** @brief Hlavička MZF: adresa uložení. */
static uint16_t s_save_mzf_start = 0x0000;
/** @brief Hlavička MZF: adresa spuštění. */
static uint16_t s_save_mzf_exec = 0x0000;
/** @brief Hlavička MZF: jméno souboru v UTF-8 (do Sharp MZ ASCII ho převede memext_file_mzf_header_init()). */
static char s_save_mzf_filename[MEMEXT_SAVE_MZF_NAME_LEN + 1] = "FILENAME";
/** @brief Hlavička MZF: komentář. */
static char s_save_mzf_comment[MEMEXT_SAVE_MZF_COMMENT_LEN + 1] = "";
/** @brief Je otevřený výběr cílového souboru. */
static bool s_save_fch_open = false;
/** @brief Chybová hláška v patičce; prázdná = žádná. */
static char s_save_error[256] = "";

/**
 * @brief Vykreslí za polem velikosti její hodnotu v kB vedlejší barvou.
 * @param size Velikost v bajtech.
 * @pre Uvnitř okna, na řádku za polem (volá ImGui::SameLine()).
 */
static void save_size_kb(uint32_t size) {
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
 * @brief Vedlejší popisek uvnitř řádku formuláře (před dalším polem téhož řádku).
 * @param text Přeložený popisek.
 * @pre Uvnitř řádku formuláře, za předchozím polem.
 */
static void save_inline_label(const char *text) {
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
}

/**
 * @brief Otevře dialog Save MemExt pro RAM nebo FLASH s výchozím rozsahem.
 * @param type Zdrojová paměť.
 * @post Dialog je otevřený, rozsah = celá paměť, bez hlavičky MZF a bez chybové hlášky
 *       (pole hlavičky si drží hodnoty z minulého otevření).
 */
extern "C" void imgui_memext_open_save(en_MemextContentType type) {
    s_save_type = type;
    s_save_open = true;
    s_save_mem_from = 0;
    s_save_mem_size = (type == MEMEXT_CONTENT_RAM) ? MEMEXT_RAM_SIZE : MEMEXT_FLASH_SIZE;
    s_save_add_mzf = false;
    s_save_error[0] = '\0';
}

/**
 * @brief Vykreslí dialog Save MemExt a případný výběr cílového souboru.
 *
 * Save (i Enter; jen s nenulovou velikostí) otevře výběr souboru. Po jeho
 * potvrzení se ověří, že rozsah leží v paměti (memext_range_valid(); mimo
 * rozsah se soubor neotevře a patička ukáže hlášku) a memext_file_save()
 * (memext_file.h, cesta v UTF-8) otevře soubor pro zápis, při zaškrtnutém
 * "Add MZF header" zapíše hlavičku MZF (128 bajtů v rozložení formátu MZF,
 * memext_file_mzf_header_init(); jméno převedené do Sharp MZ ASCII) a za ní data
 * z g_memext.RAM nebo g_memext.FLASH v zadaném rozsahu.
 * Po úplném zápisu se okno zavře, jinak ukáže hlášku v patičce. Cancel, Esc
 * a křížek okno zavřou bez akce.
 *
 * Meze polí: počátek 0 až velikost paměti - 1; velikost 0 až zbytek paměti
 * od počátku. Velikost se ořízne v každém snímku (memext_range_clamp_save()),
 * tedy i po změně počátku, ne jen při zápisu do pole velikosti.
 *
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
extern "C" void imgui_memext_save_dialog(void) {
    if (!s_save_open) return;

    uint32_t max_mem = (s_save_type == MEMEXT_CONTENT_RAM) ? MEMEXT_RAM_SIZE : MEMEXT_FLASH_SIZE;
    const char *title = (s_save_type == MEMEXT_CONTENT_RAM) ?
        _("Save MemExt RAM to File") : _("Save MemExt FLASH to File");
    /* ID okna = dřívější anglické jméno okna (záznam v souboru rozvržení platí dál) */
    const char *win_id = (s_save_type == MEMEXT_CONTENT_RAM) ?
        "Save MemExt RAM Into File" : "Save MemExt FLASH Into File";

    const char *labels[] = { _("From"), _("Size (bytes)"), _("Type"), _("File name"), _("Comment") };
    enum { L_FROM, L_SIZE, L_TYPE, L_NAME, L_COMMENT, L_COUNT };
    const char *lbl_start = _("Start");
    const char *lbl_exec = _("Exec");
    const float win_w = ui_form_fit_window_width(MEMEXT_SAVE_WIN_W, labels, L_COUNT, ui_hexdec_field_width(max_mem));

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;

    const st_UI_WINDOW_SPEC win_spec = { title, win_id, win_w, MEMEXT_SAVE_WIN_H, win_w, 0.0f, flags, UI_WINDOW_PLACE_NEAR_MOUSE, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, &s_save_open)) {
        bool do_save = false;
        bool do_cancel = ui_window_escape_pressed();

        if (ui_form_begin("memext_save", labels, L_COUNT)) {
            /* Oddíl: rozsah paměti */
            ui_form_section(_("Memory range"));

            ui_form_row(labels[L_FROM]);
            ui_hexdec_set_next_layout_max(max_mem);
            ui_hexdec_field("sfrom", &s_save_mem_from, max_mem - 1);

            ui_form_row(labels[L_SIZE]);
            /* velikost se ořízne i po změně počátku, ne jen při zápisu do pole velikosti */
            memext_range_clamp_save(max_mem, &s_save_mem_from, &s_save_mem_size);
            ui_hexdec_set_next_layout_max(max_mem);
            ui_hexdec_field("ssize", &s_save_mem_size, memext_range_max_size(max_mem, s_save_mem_from));
            save_size_kb(s_save_mem_size);

            /* Oddíl: hlavička MZF */
            ui_form_section(_("MZF header"));

            ui_form_row_nolabel();
            ui_checkbox(_L("Add MZF header"), &s_save_add_mzf);

            /* řádky hlavičky jsou bez zaškrtnutí vidět zakázané */
            ui_form_disabled_begin(!s_save_add_mzf);

            /* typ, adresa uložení a spuštění na jednom řádku */
            ui_form_row(labels[L_TYPE]);
            unsigned int mzf_type = s_save_mzf_type;
            if (ui_hex_field_prefixed("mzf_type", &mzf_type, 2)) s_save_mzf_type = (uint8_t)mzf_type;
            save_inline_label(lbl_start);
            unsigned int mzf_start = s_save_mzf_start;
            if (ui_hex_field_prefixed("mzf_start", &mzf_start, 4)) s_save_mzf_start = (uint16_t)mzf_start;
            save_inline_label(lbl_exec);
            unsigned int mzf_exec = s_save_mzf_exec;
            if (ui_hex_field_prefixed("mzf_exec", &mzf_exec, 4)) s_save_mzf_exec = (uint16_t)mzf_exec;

            /* jméno souboru v hlavičce */
            ui_form_row(labels[L_NAME]);
            {
                UiMonoFontScope mono;
                char sample[MEMEXT_SAVE_MZF_NAME_LEN + 1];
                memset(sample, 'M', MEMEXT_SAVE_MZF_NAME_LEN);
                sample[MEMEXT_SAVE_MZF_NAME_LEN] = '\0';
                float name_w = ceilf(ImGui::CalcTextSize(sample).x) + 2.0f * ui_px(UI_CONTROL_PAD_X) + ui_px(UI_NUM_FIELD_SLACK);
                if (name_w > ui_form_control_width()) name_w = ui_form_control_width();
                ImGui::SetNextItemWidth(name_w);
                ImGui::InputText("##mzf_fname", s_save_mzf_filename, sizeof(s_save_mzf_filename));
            }

            /* komentář v hlavičce */
            ui_form_row(labels[L_COMMENT]);
            ImGui::InputTextMultiline("##mzf_comment", s_save_mzf_comment, sizeof(s_save_mzf_comment),
                                      ImVec2(ui_form_control_width(), ui_px(MEMEXT_SAVE_COMMENT_H)));

            ui_form_disabled_end();
            ui_form_end();
        }

        /* Patička: chybová hláška vlevo, tlačítka vpravo */
        const char *buttons[] = { _L("Cancel"), _L("Save") };
        ui_dialog_footer_begin_error(s_save_error, buttons, 2);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        bool can_save = memext_range_can_save(s_save_mem_size);
        ImGui::BeginDisabled(!can_save);
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY)) do_save = true;
        ImGui::EndDisabled();
        ui_dialog_footer_end();

        if (do_save && can_save) {
            /* Otevřít file chooser pro výběr cílového souboru */
            IGFD::FileDialogConfig config;
            config.path = ".";
            config.countSelectionMax = 1;
            config.flags = ImGuiFileDialogFlags_Modal |
                           ImGuiFileDialogFlags_DontShowHiddenFiles |
                           ImGuiFileDialogFlags_ShowDevicesButton |
                           ImGuiFileDialogFlags_ConfirmOverwrite;
            imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_MEMEXT, config);
            ImGuiFileDialog::Instance()->OpenDialog("MemextSaveFch", _("Save file"), ".dat,.bin,.mzf,.*", config);
            s_save_fch_open = true;
        } else if (do_cancel) {
            s_save_open = false;
        }
    }
    ui_window_end();

    /* File chooser pro Save */
    if (s_save_fch_open) {
        ImGui::SetNextWindowSize(ui_px2(457, 286), ImGuiCond_FirstUseEver);
        if (ImGuiFileDialog::Instance()->Display("MemextSaveFch")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
                /* kontrola rozsahu nezávislá na polích dialogu: mimo paměť se nečte a soubor se nezakládá */
                const bool range_ok = memext_range_valid(max_mem, s_save_mem_from, s_save_mem_size);
                if (!range_ok) {
                    snprintf(s_save_error, sizeof(s_save_error), "%s", _("Range is outside the memory"));
                } else {
                    /* Volitelně hlavička MZF */
                    st_MEMEXT_MZF_HEADER hdr;
                    if (s_save_add_mzf) {
                        memext_file_mzf_header_init(&hdr, s_save_mzf_type, s_save_mzf_filename, s_save_mem_size,
                                                    s_save_mzf_start, s_save_mzf_exec, s_save_mzf_comment);
                    }

                    /* Zapsat hlavičku a data z paměti (soubor otevře memext_file_save()) */
                    const uint8_t *src = (s_save_type == MEMEXT_CONTENT_RAM) ?
                        g_memext.RAM : g_memext.FLASH;
                    uint32_t written = 0;
                    const en_MEMEXT_FILE_SAVE res = memext_file_save(path.c_str(), s_save_add_mzf ? &hdr : NULL,
                                                                     src + s_save_mem_from, s_save_mem_size, &written);
                    if (res == MEMEXT_FILE_SAVE_OK) {
                        s_save_open = false;
                    } else if (res == MEMEXT_FILE_SAVE_SHORT_WRITE) {
                        snprintf(s_save_error, sizeof(s_save_error),
                                 _("Written only %u of %u bytes"), (unsigned)written, s_save_mem_size);
                    } else if (res == MEMEXT_FILE_SAVE_IO_ERROR) {
                        snprintf(s_save_error, sizeof(s_save_error), "%s", _("Save failed (I/O error)"));
                    } else {
                        snprintf(s_save_error, sizeof(s_save_error), "%s", _("Cannot open file for writing"));
                    }
                }
            }
            ImGuiFileDialog::Instance()->Close();
            s_save_fch_open = false;
        }
    }
}
