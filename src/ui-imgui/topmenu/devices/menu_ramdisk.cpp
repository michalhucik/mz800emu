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

void imgui_menu_ramdisk(void)
{
    if (ImGui::BeginMenu(_L("Memory Disk")))
    {
        if (MenuRadioItem(_("Not Connected"), RAMDISK_TEST_NOT_CONNECTED))
        {
            ramdisk_request_disconnect_all();
        };

        bool std_is_dissabled = (RAMDISK_TEST_PEZIK_E8_CONNECTED);

        if (std_is_dissabled)
        {
            ImGui::BeginDisabled();
        };

        if (MenuRadioItem(_("MZ-1R18 Compatible"), RAMDISK_TEST_USER_CONNECTED))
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
        if (MenuRadioItem(_("Pezik 0xE8 - 0xEF"), RAMDISK_TEST_PEZIK_E8_CONNECTED))
        {
            ramdisk_request_pezik_connect(RAMDISK_PEZIK_E8);
        };
#endif

        if (pezik_is_dissabled)
        {
            ImGui::EndDisabled();
        };

        if (MenuRadioItem(_("Pezik 0x68 - 0x6F"), RAMDISK_TEST_PEZIK_68_CONNECTED))
        {
            ramdisk_request_pezik_connect(RAMDISK_PEZIK_68);
        };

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
