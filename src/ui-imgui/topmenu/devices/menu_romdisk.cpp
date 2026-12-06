/**
 * @file menu_romdisk.cpp
 * @brief Menu HW & Devices > ROM Disk: stav (Disconnected / Connected / Unicard), báze portů, soubor obrazu a rozbor obrazu.
 *
 * ROM Disk je kazeta SRAM/ROM na portech 0F8h až 0FAh nebo 0A8h až 0AAh
 * (romdisk.h, jen MZ-800; plán R1). Connected jde jen se souborem: bez
 * zvoleného souboru volba Connected otevře výběr souboru (plán R2). Ve stavu
 * Connected menu ukazuje, zda IPL obraz po resetu zavede, a proč ne
 * (romdisk_diagnose()), u MZF jméno, adresy a výplň; rozbor sleduje pořadí
 * IPL, takže řadič FDC, který IPL uvidí, má přednost (plán R3). Volba Boot
 * MZF as from tape přidá k MZF náš zavaděč a rozbor ho ukáže (plán R4). Menu jen zařazuje zásahy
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
#include "ui-imgui/uikit/ui_scale.h"   /* ui_px2(): šířka zalomení textu rozboru */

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
 * @brief Otevře výběr souboru obrazu ROM disku (jen pro čtení; obraz nebo MZF).
 * @pre UI vlákno pod device_state_lock() (čte `g_romdisk.filepath`).
 * @post Po potvrzení výběru se soubor zvolí a ROM Disk připojí
 *       (imgui_romdisk_open_file_cb()); zrušení nic nemění.
 */
static void imgui_romdisk_open_file(void)
{
    baseui_fchooser_t *fch = baseui_filechooser_open_file(BASEUI_FCHOOSER_CAT_RAMDISK, _("Select ROM disk image file to open"),
                                                          ".bin, .rom, .dat, .mzf, .mzt, .*", NULL, NULL, g_romdisk.filepath,
                                                          imgui_romdisk_open_file_cb, NULL);
    if (!fch)
    {
        fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
    };
}


/**
 * @brief Text rozboru obrazu: zavede ho IPL po resetu, a proč ne (en_ROMDISK_IPL).
 * @param ipl Důvod: `d->ipl`, nebo `d->image_ipl` pro rozbor jen podle obrazu (plán R3).
 * @param d Rozbor (romdisk_diagnose()), z něj hodnoty do textu.
 * @param buf Výstup (přeložený text, vždy ukončený).
 * @param size Velikost @p buf.
 */
static void imgui_romdisk_ipl_text(en_ROMDISK_IPL ipl, const st_ROMDISK_DIAG *d, char *buf, size_t size)
{
    buf[0] = '\0';
    switch (ipl)
    {
        case ROMDISK_IPL_BOOTS:
            g_snprintf(buf, size, "%s", _("The IPL loads and starts this image after a reset."));
            break;
        case ROMDISK_IPL_NO_IMAGE:
            g_snprintf(buf, size, "%s", _("No image: the IPL reads FFh, skips the ROM disk and goes on with the Quick Disk."));
            break;
        case ROMDISK_IPL_BASE_A8:
            g_snprintf(buf, size, "%s", _("Port base 0A8h: the IPL tries only 0F8h. Load the program with the monitor command EB."));
            break;
        case ROMDISK_IPL_BYTE0:
            g_snprintf(buf, size, _("Byte 0 is %02Xh, not 0A5h: the IPL does not find the ROM disk and goes on with the Quick Disk."),
                       (unsigned)(d->fsize & 0xFF));
            break;
        case ROMDISK_IPL_HEADER_SUM:
            g_snprintf(buf, size, _("Header checksum %02Xh does not match %02Xh: the IPL stops with SRAM:Check sum err."),
                       (unsigned)d->head_sum, (unsigned)d->head_sum_calc);
            break;
        case ROMDISK_IPL_TOO_LONG:
            g_snprintf(buf, size, _("Length %04Xh is above 80FFh: the IPL does not load all data and the checksum most likely fails."),
                       (unsigned)d->fsize);
            break;
        case ROMDISK_IPL_DATA_SUM:
            g_snprintf(buf, size, _("Data checksum %04Xh does not match %04Xh: the IPL stops with SRAM:Check sum err."),
                       (unsigned)d->data_sum, (unsigned)d->data_sum_calc);
            break;
        case ROMDISK_IPL_FDC_FIRST:
            /* plán R3: IPL volá @???FD před IPLRD; u "unknown" rozhodne soubor na SD karty */
            if (d->fdc == ROMDISK_FDC_UNKNOWN)
            {
                g_snprintf(buf, size, "%s", _("Drive A holds a disk: the IPL finds the floppy controller before the ROM "
                                              "disk and tries to boot the disk, unless unicard/fd0disabled.cfg is on "
                                              "the SD card (the card has not checked the file yet)."));
            }
            else
            {
                g_snprintf(buf, size, "%s", _("The IPL finds the floppy controller before the ROM disk: it tries to "
                                              "boot the disk in drive A, or without a disk shows Make ready FD and its "
                                              "menu. It does not get to the ROM disk."));
            };
            break;
    };
}


/**
 * @brief Rozbor obrazu ve stavu Connected: zavede ho IPL, proč ne, údaje MZF nebo hlavičky obrazu.
 * @pre UI vlákno pod device_state_lock() (čte g_romdisk), stav Connected.
 */
static void imgui_romdisk_diag(void)
{
    st_ROMDISK_DIAG d;
    romdisk_diagnose(&d);
    ImGui::SeparatorText(_("IPL Boot"));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_px2(380, 0).x);
    char line[512];
    imgui_romdisk_ipl_text(d.ipl, &d, line, sizeof(line));
    ImGui::TextDisabled("%s", line);
    if (ImGui::IsItemHovered())
    {
        ui_tooltipf("%s", _("Without an image the IPL can load, the IPL skips the ROM disk and goes on with the Quick "
                            "Disk. With a Unicard card the Quick Disk holds the card's loader, so a ROM disk without "
                            "a valid image starts the Unicard manager just like the Unicard state. The IPL tries "
                            "the floppy controller before the ROM disk."));
    };
    if (d.ipl == ROMDISK_IPL_FDC_FIRST)
    {
        /* jak řadič před IPL obejít a co by IPL udělal s obrazem bez něj (plán R3) */
        ImGui::TextDisabled("%s", _("To boot the ROM disk, disconnect the floppy controller (FD Controller > Not "
                                    "Connected), or with a Unicard card with firmware 0.37 turn on Unicard > Hide "
                                    "empty floppy drive A from IPL and leave drive A empty."));
        imgui_romdisk_ipl_text(d.image_ipl, &d, line, sizeof(line));
        ImGui::TextDisabled(_("Without the floppy controller: %s"), line);
    }
    else if (d.fdc == ROMDISK_FDC_HIDDEN)
    {
        ImGui::TextDisabled("%s", _("The Unicard card hides the floppy controller from the IPL (Hide empty floppy "
                                    "drive A from IPL)."));
    };
    const st_ROMDISK_MZF_INFO *m = &g_romdisk.mzf;
    if (m->valid && m->loader)
    {
        /* plán R4: IPL zavede jen zavaděč, ten MZF jako z kazety */
        ImGui::TextDisabled(_("MZF \"%s\", type %02Xh, load %04Xh, start %04Xh, %u bytes"), m->name, (unsigned)m->ftype,
                            (unsigned)m->fstrt, (unsigned)m->fexec, (unsigned)m->size);
        ImGui::TextDisabled(_("Loaded through the emulator's loader at %04Xh: the IPL loads only the loader, the loader "
                              "reads the MZF header to 10F0h and the program to %04Xh and starts it at %04Xh as after "
                              "loading from tape."), (unsigned)m->loader_addr, (unsigned)m->fstrt, (unsigned)m->fexec);
        if (ImGui::IsItemHovered())
        {
            ui_tooltipf("%s", _("Limits with the loader: load address from 1000h (or load and start address both "
                                "0000h), program end at most 0D000h, and the program must leave room for the loader "
                                "at 1200h-12A4h or 0CF5Bh-0CFFFh. The 80A5h limit of the IPL applies only to the "
                                "loader. A plain ROM disk cartridge has no such loader; it is code the emulator adds "
                                "to the image."));
        };
        if (m->ftype != 0x01)
        {
            ImGui::TextDisabled(_("File type %02Xh is not 01h (machine code): the IPL starts it as machine code anyway."),
                                (unsigned)m->ftype);
        };
    }
    else if (m->valid)
    {
        ImGui::TextDisabled(_("MZF \"%s\", type %02Xh, load %04Xh, start %04Xh"), m->name, (unsigned)m->ftype,
                            (unsigned)m->fstrt, (unsigned)m->fexec);
        ImGui::TextDisabled(_("%u bytes and %u padding bytes (00h), ROM disk length %04Xh"), (unsigned)m->size,
                            (unsigned)m->padding, (unsigned)m->fsize);
        if (m->ftype != 0x01)
        {
            ImGui::TextDisabled(_("File type %02Xh is not 01h (machine code): the IPL starts it as machine code anyway."),
                                (unsigned)m->ftype);
        };
    }
    else if (d.ipl != ROMDISK_IPL_NO_IMAGE)
    {
        ImGui::TextDisabled(_("Image header: length %04Xh, load %04Xh, start %04Xh"), (unsigned)d.fsize, (unsigned)d.fstrt,
                            (unsigned)d.fexec);
    };
    ImGui::PopTextWrapPos();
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
        /* Connected jen se souborem (plán R2): bez souboru nejdřív výběr, zrušení nic nemění */
        if (g_romdisk.filepath && g_romdisk.filepath[0])
        {
            romdisk_request_set_state(ROMDISK_STATE_CONNECTED);
        }
        else
        {
            imgui_romdisk_open_file();
        };
    };
    if (ImGui::IsItemHovered())
    {
        ui_tooltipf("%s", _("A ROM disk cartridge with your image file (read only); without a file you choose one "
                            "first. An MZF file is converted to a ROM disk image the IPL loads. The IPL loads it by "
                            "itself only on base 0F8h and only when byte 0 of the image is 0A5h; on base 0A8h use the "
                            "monitor command EB. The IPL tries the floppy first: when it finds a floppy controller, "
                            "it tries to boot the disk in drive A or stops in the IPL menu."));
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

    /* plán R4: MZF s naším zavaděčem; výchozí vypnuto (chování R2) */
    const bool mzf_loader = g_romdisk.mzf_loader ? true : false;
    if (ImGui::MenuItem(_L("Boot MZF as from tape (adds a loader)###romdisk_mzf_loader"), NULL, mzf_loader))
    {
        romdisk_request_set_mzf_loader(mzf_loader ? 0 : 1);
    };
    if (ImGui::IsItemHovered())
    {
        ui_tooltipf("%s", _("For an MZF file: the emulator adds a short loader to the ROM disk image. The IPL loads "
                            "the loader, and the loader loads the MZF like the IPL from tape: the header to 10F0h, "
                            "the program to its load address, and starts it. Programs with code in the MZF header "
                            "and programs longer than 80A5h then run too. A plain ROM disk cannot do this. Without "
                            "this option the MZF is converted as before."));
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

    if (conn)
    {
        imgui_romdisk_diag();
    };

    ImGui::EndMenu();
}

#else

void imgui_menu_romdisk(void)
{
}

#endif
