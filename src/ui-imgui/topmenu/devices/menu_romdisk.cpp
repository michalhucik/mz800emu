/**
 * @file menu_romdisk.cpp
 * @brief Menu HW & Devices > ROM Disk: stav (Disconnected / Connected / Unicard), báze portů a soubor obrazu.
 *
 * ROM Disk je kazeta SRAM/ROM na portech 0F8h až 0FAh nebo 0A8h až 0AAh
 * (romdisk.h, jen MZ-800; plán R1). Menu jen zařazuje zásahy
 * (romdisk_request.h); stav čte pod device_state_lock(), který drží volající
 * kreslení menu (stejně jako ostatní menu zařízení). Texty anglicky v `_()`,
 * aktivní prvky se stabilním ID `###`.
 */

#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <glib.h>

#include "libs/imgui/imgui.h"

// Lokalizace
#include "i18n.h"

#include "mzarch/mzarch_config.h"
#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/mywidgets/mywidgets.h"
#include "ui-imgui/uikit/ui_widgets.h" /* ui_tooltipf(): bublina se zalamováním */

#if CFG_HWEXT_HAVE_ROMDISK
#include "emulator/hw-generic/romdisk/romdisk.h"
#include "emulator/hw-generic/romdisk/romdisk_request.h"
#include "baseui/baseui_filechooser.h"
#endif

extern "C"
{
    void imgui_menu_romdisk(void);
}

#if CFG_HWEXT_HAVE_ROMDISK

/**
 * @brief Callback výběru souboru ROM disku: soubor zařadí do emu vlákna a ROM Disk připojí.
 * @param fch Dialog (zničí se zde).
 */
static void imgui_romdisk_open_file_cb(baseui_fchooser_t *fch)
{
    if (fch->state == BASEUI_FCHOOSER_STATE_CLOSED_OK && fch->selected_filePathName)
    {
        romdisk_request_set_file(fch->selected_filePathName, 1);
    };
    baseui_filechooser_destroy(fch);
}


/**
 * @brief Otevře výběr souboru obrazu ROM disku (jen pro čtení).
 * @pre UI vlákno pod device_state_lock() (čte `g_romdisk.filepath`).
 */
static void imgui_romdisk_open_file(void)
{
    baseui_fchooser_t *fch = baseui_filechooser_open_file(BASEUI_FCHOOSER_CAT_RAMDISK, _("Select ROM disk image file to open"),
                                                          ".bin, .rom, .dat, .*", NULL, NULL, g_romdisk.filepath,
                                                          imgui_romdisk_open_file_cb, NULL);
    if (!fch)
    {
        fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
    };
}


void imgui_menu_romdisk(void)
{
    if (!ImGui::BeginMenu(_L("ROM Disk###romdisk_menu"))) return;

    if (MenuRadioItem(_L("Disconnected###romdisk_disconnected"), g_romdisk.state == ROMDISK_STATE_DISCONNECTED))
    {
        romdisk_request_set_state(ROMDISK_STATE_DISCONNECTED);
    };

    if (MenuRadioItem(_L("Connected###romdisk_connected"), g_romdisk.state == ROMDISK_STATE_CONNECTED))
    {
        romdisk_request_set_state(ROMDISK_STATE_CONNECTED);
    };
    if (ImGui::IsItemHovered())
    {
        ui_tooltipf("%s", _("A ROM disk cartridge with your image (read only). The IPL loads it by itself only "
                            "on base 0F8h and only when byte 0 of the image is 0A5h; on base 0A8h use the monitor "
                            "command EB. The IPL tries the floppy first: with a floppy controller connected it "
                            "stops in the IPL menu."));
    };

    /* Unicard: jen karta s firmwarem, který zavaděč má (uc3 0.37); jinak
     * zašedlé. Zvolený stav zůstane zaškrtnutý i po změně firmwaru. */
    const bool uc_avail = romdisk_unicard_available() ? true : false;
    const bool uc_on = (g_romdisk.state == ROMDISK_STATE_UNICARD);
    if (!uc_avail) ImGui::BeginDisabled();
    if (MenuRadioItem(_L("Unicard###romdisk_unicard"), uc_on))
    {
        romdisk_request_set_state(ROMDISK_STATE_UNICARD);
    };
    if (!uc_avail) ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ui_tooltipf("%s", _("The Unicard card with firmware 0.37 serves its manager loader on 0F8h and 0A8h, like "
                            "the real card. Applies at the next reset. For the IPL to load it by itself, the IPL "
                            "must not find a floppy controller: turn on Unicard > Hide empty floppy drive A from "
                            "IPL and leave drive A empty, or disconnect the floppy controller. Without the Unicard "
                            "state the card does not touch ports 0A8h and 0F8h; load the manager from the Quick "
                            "Disk (RESET and Q)."));
    };

    ImGui::SeparatorText(_("ROM Disk Options"));

    const bool conn = (g_romdisk.state == ROMDISK_STATE_CONNECTED);
    if (ImGui::BeginMenu(_L("Port Base###romdisk_base"), conn))
    {
        if (MenuRadioItem(_L("0F8h - 0FAh###romdisk_base_f8"), g_romdisk.base == ROMDISK_BASE_F8))
        {
            romdisk_request_set_base(ROMDISK_BASE_F8);
        };
        if (MenuRadioItem(_L("0A8h - 0AAh###romdisk_base_a8"), g_romdisk.base == ROMDISK_BASE_A8))
        {
            romdisk_request_set_base(ROMDISK_BASE_A8);
        };
        ImGui::EndMenu();
    };

    if (ImGui::MenuItem(_L("ROM Disk File...###romdisk_file")))
    {
        imgui_romdisk_open_file();
    };
    if (ImGui::IsItemHovered())
    {
        if (g_romdisk.filepath && g_romdisk.filepath[0])
        {
            ui_tooltipf(_("%s (%u bytes)"), g_romdisk.filepath, (unsigned) g_romdisk.image_size);
        }
        else
        {
            ui_tooltipf("%s", _("No file selected."));
        };
    };

    ImGui::EndMenu();
}

#else

void imgui_menu_romdisk(void)
{
}

#endif
