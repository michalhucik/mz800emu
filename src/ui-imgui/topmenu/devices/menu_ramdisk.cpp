#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <glib.h>

#include "libs/imgui/imgui.h"

// Lokalizace
#include "i18n.h"

#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/mywidgets/mywidgets.h"
#include "ui-imgui/uikit/ui_widgets.h" /* ui_tooltipf(): bublina se zalamováním */

#include "emulator/hw-generic/ramdisk/ramdisk.h"
#include "emulator/hw-generic/ramdisk/ramdisk_request.h"
#include "baseui/baseui_filechooser.h"
#if MZARCH == 800
#include "emulator/hw-generic/ramdisk/rrd.h"
#include "ui-imgui/topmenu/menu_recent.h"
#endif

extern "C"
{
    void imgui_menu_ramdisk(void);
}

/**
 * @brief Callback výběru souboru MZ-1R18: novou konfiguraci zařadí do emu vlákna.
 * @param fch Dialog (zničí se zde).
 */
void imgui_ramdisk_std_open_file_cb(baseui_fchooser_t *fch)
{
    if (fch->state != BASEUI_FCHOOSER_STATE_CLOSED_OK)
    {
        baseui_filechooser_destroy(fch);
        return;
    };

    char *filename = fch->selected_filePathName;
    if (filename)
    {
        ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, filename, false);
    };

    baseui_filechooser_destroy(fch);
}

void imgui_ramdisk_std_open_file(void)
{
    baseui_fchooser_t *fch;

    if (RAMDISK_TEST_STD_TYPE(RAMDISK_TYPE_SRAM))
    {
        const char *title = _("Select SRAM disk image file to open");
        fch = baseui_filechooser_open_rw_file(BASEUI_FCHOOSER_CAT_RAMDISK, title, ".dat, .*", NULL, NULL, g_ramdisk.std.filepath, imgui_ramdisk_std_open_file_cb, NULL);
    }
    else
    {
        const char *title = _("Select ROM disk image file to open");
        fch = baseui_filechooser_open_file(BASEUI_FCHOOSER_CAT_RAMDISK, title, ".dat, .*", NULL, NULL, g_ramdisk.std.filepath, imgui_ramdisk_std_open_file_cb, NULL);
    };

    if (!fch)
    {
        fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
    };
}

/**
 * @brief Řádek menu o Peziku, který ustoupil druhému zapisovateli souboru zálohy (E25c K2).
 *
 * Nic nenakreslí, když Pezik do zálohy zapisuje nebo zálohu nemá
 * (ramdisk_writer_file_state() jiný než RAMDISK_FILE_SHARED). Jinak
 * zašedlý text s bublinou: kdo může být druhým zapisovatelem a jak zápis
 * obnovit (výslovná volba v okně Pezik nebo v menu).
 * @param w RAMDISK_WRITER_PEZIK_68 nebo RAMDISK_WRITER_PEZIK_E8.
 * @param text Přeložený text řádku.
 * @pre UI vlákno uvnitř otevřeného menu ImGui, pod device_state_lock().
 */
static void imgui_menu_ramdisk_pezik_shared(en_RAMDISK_WRITER w, const char *text)
{
    if (ramdisk_writer_file_state(w, NULL) != RAMDISK_FILE_SHARED)
        return;
    ImGui::TextDisabled("%s", text);
    ui_tooltipf("%s", _("Another medium (the RAM disk of the Unicard card, MZ-1R18, the other Pezik, a Quick Disk or a floppy drive) writes to the backup file of this Pezik. Changes are kept in memory only until you change the Pezik settings."));
}

#if MZARCH == 800
static void rrd_file_selected(baseui_fchooser_t *fch)
{
    const unsigned selection = GPOINTER_TO_UINT(fch->user_data);
    if (fch->state == BASEUI_FCHOOSER_STATE_CLOSED_OK && fch->selected_filePathName) {
        rrd_request(static_cast<rrd_action>(selection >> 8), fch->selected_filePathName, selection & 255);
    }
    baseui_filechooser_destroy(fch);
}

static void rrd_file_dialog(rrd_action action, const char *title, rrd_slice slice = RRD_FULL)
{
    gpointer data = GUINT_TO_POINTER((static_cast<unsigned>(action) << 8) | slice);
    if (action == RRD_CREATE || action == RRD_EXPORT) {
        baseui_filechooser_save_file(BASEUI_FCHOOSER_CAT_RAMDISK, title, ".rrd, .bin, .*",
                                     nullptr, nullptr, nullptr, rrd_file_selected, data);
    } else {
        baseui_filechooser_open_file(BASEUI_FCHOOSER_CAT_RAMDISK, title, ".rrd, .bin, .*",
                                     nullptr, nullptr, rrd_path(), rrd_file_selected, data);
    }
}

static void rrd_jumpers()
{
    if (!ImGui::BeginMenu(_L("RRD jumpers"))) return;
    rrd_config config = g_rrd.config;
    const unsigned base = (config.group << 5) | 8u;
    ImGui::Text(_("JP3 I/O range %02X-%02X"), base, base + 3);
    if (config.options & RRD_ALIAS_A4)
        ImGui::Text(_("JP1 second range %02X-%02X"), base + 16, base + 19);
    if (ImGui::BeginMenu(_L("JP3 Decoder output"))) {
        for (unsigned group = 0; group < 8; ++group) {
            char label[32];
            g_snprintf(label, sizeof(label), "Y%u  (%02X–%02X)", group, (group << 5) + 8, (group << 5) + 11);
            if (ImGui::MenuItem(label, nullptr, group == config.group)) {
                config.group = group;
                rrd_request_config(&config);
            }
        }
        ImGui::EndMenu();
    }
    const struct { unsigned bit; const char *label; } options[] = {
        {RRD_ALIAS_A4, N_("JP1 Ignore A4")},
        {RRD_PRESET_LATCH, N_("JP2 Force page latch high")},
        {RRD_INVERT_LATCH, N_("JP8 Use inverted page latch")},
        {RRD_CASCADE, N_("JP10 Cascade across 64 KiB")},
        {RRD_CLEAR_LATCH, N_("JP11 Hold page latch reset")},
        {RRD_BACKUP, N_("Retain SRAM on power cycle")},
    };
    for (const auto &option : options) {
        if (ImGui::MenuItem(_(option.label), nullptr, (config.options & option.bit) != 0)) {
            config.options ^= option.bit;
            rrd_request_config(&config);
        }
    }
    for (unsigned chip = 0; chip < 4; ++chip) {
        char name[32];
        g_snprintf(name, sizeof(name), "JP%u (IC%u)", 4 + chip, 10 + chip);
        if (!ImGui::BeginMenu(name)) continue;
        const char *labels[] = {"Y0", "Y1", "Y2", "Y3", _("Disconnected")};
        for (unsigned output = 0; output < 5; ++output) {
            rrd_config next = config;
            next.select[chip] = output;
            if (ImGui::MenuItem(labels[output], nullptr, output == config.select[chip], rrd_config_valid(&next))) {
                rrd_request_config(&next);
            }
        }
        ImGui::EndMenu();
    }
    ImGui::TextDisabled("%s", _("Changing a jumper reinitializes the RRD logic."));
    ImGui::EndMenu();
}

static void rrd_options()
{
    ImGui::SeparatorText(_("RRD 1.1 Options"));
    if (ImGui::MenuItem(rrd_path()[0] ? _L("Re-Mount...") : _L("Mount Image...")))
        rrd_file_dialog(RRD_MOUNT, _("Open RRD 1.1 image"));
    char recent[1024];
    if (imgui_menu_recent(RECENT_MEDIA_RRD, true, nullptr, nullptr, recent, sizeof(recent)))
        rrd_request(RRD_MOUNT, recent, 0);
    if (ImGui::MenuItem(_L("New Image...")))
        rrd_file_dialog(RRD_CREATE, _("Create RRD 1.1 image"));
    if (ImGui::MenuItem(_L("Save now"), nullptr, false, rrd_has_unsaved() && rrd_path()[0]))
        rrd_request(RRD_SAVE, nullptr, 0);
    if (ImGui::MenuItem(_L("Write-protected"), nullptr, g_rrd.readonly))
        rrd_request(RRD_PROTECT, nullptr, !g_rrd.readonly);
    if (ImGui::MenuItem(_L("Discard changes"), nullptr, rrd_discard_mode()))
        rrd_request(RRD_DISCARD, nullptr, !rrd_discard_mode());
    const rrd_action transfers[] = {RRD_IMPORT, RRD_EXPORT};
    for (const rrd_action action : transfers) {
        if (!ImGui::BeginMenu(action == RRD_IMPORT ? _L("Import RAW...") : _L("Save Copy As..."))) continue;
        const char *names[] = {"IC10 SRAM", "IC11 SRAM", "IC12 SRAM", "IC13 Flash",
                               _("All SRAM (1536 KiB)"), _("Complete image (2 MiB)")};
        for (unsigned i = 0; i < G_N_ELEMENTS(names); ++i) {
            if (ImGui::MenuItem(names[i])) rrd_file_dialog(action, names[i], static_cast<rrd_slice>(i));
        }
        ImGui::EndMenu();
    }
    const rrd_flash_profile &flash = rrd_flash_profiles[g_rrd.config.flash_type];
    char flash_menu[96];
    snprintf(flash_menu, sizeof(flash_menu), "%s %s %s", _("Flash device:"), flash.manufacturer, flash.model);
    if (ImGui::BeginMenu(flash_menu)) {
        ImGui::TextDisabled("%s", _("Changing Flash type keeps the image data."));
        for (unsigned i = 0; i < RRD_FLASH_TYPE_COUNT; ++i) {
            const rrd_flash_profile &entry = rrd_flash_profiles[i];
            char label[64];
            snprintf(label, sizeof(label), "%s %s", entry.manufacturer, entry.model);
            if (ImGui::MenuItem(label, nullptr, i == g_rrd.config.flash_type,
                                !rrd_erasing(&g_rrd) && !g_rrd.program_ticks))
                rrd_request(RRD_SET_FLASH_TYPE, nullptr, (int)i);
        }
        ImGui::EndMenu();
    }
    rrd_jumpers();
    {
        if (rrd_path()[0]) ImGui::TextUnformatted(rrd_path());
        const bool present = g_rrd.config.select[3] < 4;
        ImGui::Text(_("SRAM %u KiB | Flash %u KiB"), rrd_sram_capacity(&g_rrd.config) / 1024,
                    present ? RRD_CHIP_SIZE / 1024 : 0);
        if (present)
            ImGui::Text(_("%02X/%02X | erase %u KiB | %s"), flash.manufacturer_id, flash.device_id,
                        flash.sector_size / 1024, g_rrd.erase_suspended ? _("Suspended") :
                        (rrd_erasing(&g_rrd) || g_rrd.program_ticks) ? _("Busy") : _("Ready"));
        else ImGui::TextUnformatted(_("Flash not fitted"));
        const unsigned base = (g_rrd.config.group << 5) | 8;
        if (g_rrd.config.options & RRD_ALIAS_A4)
            ImGui::Text("I/O %02X–%02X, %02X–%02X", base, base + 3, base + 16, base + 19);
        else ImGui::Text("I/O %02X–%02X", base, base + 3);
        if (const char *conflict = rrd_conflicting_device())
            ImGui::TextDisabled(_("Port conflict with %s"), _(conflict));
        if (g_rrd.config.options & RRD_BACKUP) {
            if (ImGui::MenuItem(_L("Power cycle RRD"))) rrd_request(RRD_POWER_CYCLE, nullptr, 0);
        } else if (ImGui::MenuItem(_L("Power cycle RRD and clear unbacked SRAM"))) {
            rrd_request(RRD_POWER_CYCLE, nullptr, 0);
        }
    }
}
#endif

void imgui_menu_ramdisk(void)
{
    if (ImGui::BeginMenu(_L("Memory Disk")))
    {
#if MZARCH == 800
        const bool rrd_selected = g_rrd.image != nullptr;
#else
        const bool rrd_selected = false;
#endif
        if (MenuRadioItem(_("Not Connected"), RAMDISK_TEST_NOT_CONNECTED && !rrd_selected))
        {
            ramdisk_request_disconnect_all();
        };

        bool std_is_dissabled = (RAMDISK_TEST_PEZIK_E8_CONNECTED);

        if (std_is_dissabled)
        {
            ImGui::BeginDisabled();
        };

        if (MenuRadioItem(_("MZ-1R18 Compatible"), RAMDISK_TEST_USER_CONNECTED && !rrd_selected))
        {
            ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, NULL, true);
        };

        if (std_is_dissabled)
        {
            ImGui::EndDisabled();
        };

        /* pravidlo Pezik 0E8h / MZ-1R18 platí pro uživatelské médium; overlay
         * karty Peziku porty uvolní (ramdisk_std_yield_external(), E23b B4) */
        bool pezik_is_dissabled = (RAMDISK_TEST_USER_CONNECTED);

        if (pezik_is_dissabled)
        {
            ImGui::BeginDisabled();
        };

#if MZARCH != 1500
        if (MenuRadioItem(_("Pezik 0xE8 - 0xEF"), RAMDISK_TEST_PEZIK_E8_CONNECTED && !rrd_selected))
        {
            ramdisk_request_pezik_connect(RAMDISK_PEZIK_E8);
        };
#endif

        if (pezik_is_dissabled)
        {
            ImGui::EndDisabled();
        };

        if (MenuRadioItem(_("Pezik 0x68 - 0x6F"), RAMDISK_TEST_PEZIK_68_CONNECTED && !rrd_selected))
        {
            ramdisk_request_pezik_connect(RAMDISK_PEZIK_68);
        };

#if MZARCH == 800
        if (MenuRadioItem("RRD 1.1", rrd_selected) && !rrd_selected)
            rrd_request(RRD_ENABLE, nullptr, 0);
        if (rrd_selected) rrd_options();
#endif
        if (!rrd_selected) {
        ImGui::Separator();

        if (ImGui::MenuItem(_L("Pezik Settings..."), NULL, false, true))
        {
            g_gui->showPezikSettingsWindow = true;
        };

        /* soubor zálohy Peziku zapisuje jiné médium a Pezik ustoupil při
         * startu nebo načtení snapshotu (E25b); stav nesmí být tichý (E25c K2) */
        imgui_menu_ramdisk_pezik_shared(RAMDISK_WRITER_PEZIK_E8, _("Pezik 0xE8: backup file not written (another medium writes to the file)"));
        imgui_menu_ramdisk_pezik_shared(RAMDISK_WRITER_PEZIK_68, _("Pezik 0x68: backup file not written (another medium writes to the file)"));

        ImGui::SeparatorText(_("MZ-1R18 Options"));

        /* soubor zálohy zapisuje jiné médium (E25b): záloha ustoupila při
         * startu nebo načtení snapshotu, nezapisuje se do výslovné volby */
        if (g_ramdisk.std.backup_detached == RAMDISK_BACKUP_DETACHED_SHARED)
        {
            ImGui::TextDisabled("%s", _("Backup file not written (another medium writes to the file)"));
            ui_tooltipf("%s", _("Another medium (the RAM disk of the Unicard card, a Pezik, a Quick Disk or a floppy drive) writes to the backup file of MZ-1R18. Changes are kept in memory only until you change the MZ-1R18 settings."));
        }
        /* snapshot dal MZ-1R18 jiný stav než nastavení: záloha se
         * nezapisuje, dokud uživatel nastavení nezmění (E23b B1); obsah
         * SRAM snapshot nenese (E23c, dokumentace B1) */
        else if (g_ramdisk.std.backup_detached)
        {
            ImGui::TextDisabled("%s", _("Backup file not written (state from snapshot)"));
            ui_tooltipf("%s %s", _("The snapshot set a different MZ-1R18 connection, type or size than the settings. Changes are not saved to the backup file until you change the MZ-1R18 settings."),
                        _("The snapshot does not contain the SRAM content: a snapshot with a different size resizes the live memory, so the changes since the last write to the backup file are lost."));
        };

        if (ImGui::BeginMenu(_L("Size"), RAMDISK_TEST_USER_CONNECTED))
        {
            if (MenuRadioItem(_("64 KB"), RAMDISK_TEST_STD_SIZE(RAMDISK_SIZE_64)))
            {
                ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_SIZE_64, NULL, false);
            };

            if (MenuRadioItem(_("256 KB"), RAMDISK_TEST_STD_SIZE(RAMDISK_SIZE_256)))
            {
                ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_SIZE_256, NULL, false);
            };

            if (MenuRadioItem(_("512 KB"), RAMDISK_TEST_STD_SIZE(RAMDISK_SIZE_512)))
            {
                ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_SIZE_512, NULL, false);
            };

            if (MenuRadioItem(_("1 MB"), RAMDISK_TEST_STD_SIZE(RAMDISK_SIZE_1M)))
            {
                ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_SIZE_1M, NULL, false);
            };

            if (MenuRadioItem(_("16 MB"), RAMDISK_TEST_STD_SIZE(RAMDISK_SIZE_16M)))
            {
                ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_SIZE_16M, NULL, false);
            };

            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(_L("Type"), RAMDISK_TEST_USER_CONNECTED))
        {
            if (MenuRadioItem(_("Unbacked RAM Disk"), RAMDISK_TEST_STD_TYPE(RAMDISK_TYPE_STD)))
            {
                ramdisk_request_std_set(RAMDISK_TYPE_STD, RAMDISK_REQUEST_KEEP, NULL, false);
            };

            if (MenuRadioItem(_("SRAM Emulation"), RAMDISK_TEST_STD_TYPE(RAMDISK_TYPE_SRAM)))
            {
                ramdisk_request_std_set(RAMDISK_TYPE_SRAM, RAMDISK_REQUEST_KEEP, NULL, false);
            };

#if !CFG_HWEXT_HAVE_ROMDISK
            /* na MZ-800 typ ROM nahradilo zařízení ROM Disk (menu_romdisk.cpp, plán R1) */
            if (MenuRadioItem(_("ROM Disk"), RAMDISK_TEST_STD_TYPE(RAMDISK_TYPE_ROM)))
            {
                ramdisk_request_std_set(RAMDISK_TYPE_ROM, RAMDISK_REQUEST_KEEP, NULL, false);
            };
#endif

            ImGui::EndMenu();
        }

        if (ImGui::MenuItem(_L("RAM Disk File..."), NULL, false, RAMDISK_TEST_USER_CONNECTED))
        {
            imgui_ramdisk_std_open_file();
        };
        }

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
        /* memory-disk-state: debugger okno se stavem vsech ramdisku. */
        ImGui::Separator();
        if (ImGui::MenuItem(_L("Memory Disk State (debugger)..."), NULL,
                            g_gui->showRamdiskStateWindow, true))
        {
            g_gui->showRamdiskStateWindow = !g_gui->showRamdiskStateWindow;
        };
#endif

        ImGui::EndMenu();
    };
}
