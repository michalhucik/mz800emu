#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <glib.h>

#include "libs/imgui/imgui.h"

// Lokalizace
#include "i18n.h"

#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/uikit/ui_widgets.h" /* ui_tooltip_show() */
#include "emulator/mzarch/mzarch.h"
#include "emulator/mzarch/mzarch_request.h"
#include "emulator/hw-generic/cmt/cmt.h"
#include "emulator/hw-generic/cmt/cmt_request.h"
#if (MZARCH == 800) || (MZARCH == 1500)
#include "emulator/hw-generic/pioz80/pioz80.h"
#include "emulator/hw-generic/printer/printer_request.h"
#include "emulator/hw-generic/mz1p16/mz1p16_emu.h"
#endif

extern "C"
{
    void imgui_menu_mz800_dip_switch(void);
}

void imgui_menu_mz800_dip_switch(void)
{
    if (ImGui::BeginMenu(_L("Rear DIP Switch")))
    {
#if MZARCH != 700
        GString *str0 = g_string_new(_("Mode 700 Compat.: "));
        if (MZARCH_TEST_MODE_SW_MZ800)
        {
            g_string_append(str0, _("OFF"));
        }
        else
        {
            g_string_append(str0, _("ON (default)"));
        };

        if (ImGui::MenuItem(str0->str, NULL, !MZARCH_TEST_MODE_SW_MZ800))
        {
            mzarch_request_mode_sw_set(MZARCH_TEST_MODE_SW_MZ800 ? MZ800_MODE_SW_MZ700 : MZ800_MODE_SW_MZ800);
        };
        g_string_free(str0, TRUE);
#endif /* MZARCH != 700 */

#if MZARCH == 800
        /* SW4: polarita externího magnetofonu (hradlo XOR mezi jackem READ a PC5,
         * servisní manuál MZ-800 str. 30, 35 a 44). Účinek jen se zapnutým External
         * recorder; směr určuje CMT_SW4_INVERTS(). Jen MZ-800: pro ostatní stroje
         * není doložený. Zásah emu vlákna (při záznamu a přehrávání vstupů se odmítne). */
        {
            GString *str4 = g_string_new(_("Ext. Recorder Polarity (SW4): "));
            g_string_append(str4, g_cmt.sw4_on ? _("ON (default)") : _("OFF (inverted)"));
            g_string_append(str4, "###RearDipSw4");
            if (ImGui::MenuItem(str4->str, NULL, g_cmt.sw4_on != 0))
            {
                cmt_request_set_sw4(g_cmt.sw4_on == 0);
            };
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            {
                ui_tooltip_show(_("Rear DIP switch 4 inverts the signal read from the READ jack of an external recorder.\n"
                                  "It has an effect only with External recorder on (CMT > CMT Options);\n"
                                  "the built-in deck bypasses the switch."));
            };
            g_string_free(str4, TRUE);
        }
#endif /* MZARCH == 800 */

#if (MZARCH == 800) || (MZARCH == 1500)
        /* SW2 + SW3: standard rozhraní tiskárny = polarita řídicích signálů
         * (PA6/PA7 přes XOR). Oba spínače musí být ve stejné poloze, takže je
         * modelujeme jako jeden přepínač MZ <-> Centronics. */
        bool printer_mz = (pioz80_get_printer_std() == PIOZ80_PRINTER_STD_MZ);
        /* Dokud je plotter připojený (okno otevřené), je standard zamčený na MZ
         * (auto-přepnutí při otevření) - změna by rozhodila handshake. */
        bool std_locked = mz1p16_emu_get_active();
        GString *str2 = g_string_new(_("Printer Standard: "));
        if (printer_mz)
        {
            g_string_append(str2, _("MZ"));
        }
        else
        {
            g_string_append(str2, _("Centronics (default)"));
        };
        if (std_locked)
        {
            g_string_append(str2, _(" (locked: plotter connected)"));
        };
        g_string_append(str2, "###RearDipPrinterStandard");

        if (ImGui::MenuItem(str2->str, NULL, printer_mz, !std_locked))
        {
            printer_request_set_std(printer_mz ? PIOZ80_PRINTER_STD_CENTRONICS
                                               : PIOZ80_PRINTER_STD_MZ);
        };
        g_string_free(str2, TRUE);
#endif /* (MZARCH == 800) || (MZARCH == 1500) */

        ImGui::EndMenu();
    };
}
