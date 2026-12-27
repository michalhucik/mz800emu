#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <glib.h>

#ifdef WINDOWS
#include <windows.h>
#endif

#include "libs/imgui/imgui.h"

#include "ui-imgui/bootstrap/myimgui.h"
#include "emulator.h"
#include "emulator_measuring.h"
#include "mzarch/mzarch_config.h"
#include "mzarch/mzarch_platform_functions.h"
#include "mzarch/mzarch_request.h"
#include "iface/iface_video.h"

#if HAVE_JOY
#include "iface/iface_joy.h"
#endif

#if CFG_HWEXT_HAVE_FDC
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/fdc/fdc_request.h"
#endif /* CFG_HWEXT_HAVE_FDC */

#include "debugger/debugger.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/breakpoints/bpt_state.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/videorec/videorec_menu.h"
#include "ui-imgui/screenshot/screenshot_ui.h"
#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/audiocap/audio_capture_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_window.h"

extern "C"
{
    void imgui_global_shortcuts(void);

    /* Snapshot request funkce (definovány v menu_snapshot.cpp) */
    void snapshot_ui_request_load(void);
    void snapshot_ui_request_save(void);
    void snapshot_ui_request_quickload(void);
    void snapshot_ui_request_quicksave(void);
}

void imgui_global_shortcuts(void)
{
    // Globalni klavesove zkratky aplikovane na cely ImGui

    ImGuiIO &io = ImGui::GetIO();

    /*
     * Reset: F12
     */

    if (ImGui::IsKeyPressed(ImGuiKey_F12, false))
    {
        mzarch_request_user_reset();
    };

    /*
     * Joy calibration: F11
     * Reset: F11 (only in Windows, if debugger is present)
     */
    if (ImGui::IsKeyPressed(ImGuiKey_F11, false))
    {
#ifdef WINDOWS
        if (IsDebuggerPresent())
        {
            printf("Debugger is present! F11 - is now remapped as RESET.\n");
            mzarch_request_user_reset();
        }
        else
        {
#if HAVE_JOY
            iface_joy_get_calibration();
#endif
        };
#else
#if HAVE_JOY
        iface_joy_get_calibration();
#endif
#endif
    };

    /*
     * Overlay menu (F10) se zde záměrně neobsluhuje: tyto zkratky volá i
     * okno debuggeru a okno nástroje (ui_window_end()) při svém fokusu, kde
     * F10 overlay otevírat nesmí (F10 je v debuggeru krok přes instrukci).
     * Otevření F10 je v hlavním okně (main_window.cpp,
     * main_window_overlay_open_key()), zavření obsluhuje overlay sám.
     */

    // Alt + xx klavesove zkratky
    if (io.KeyAlt)
    {
        /*
         * Alt + Ctrl + Enter
         * ==================
         *
         * Swith between fullscreen and windowed mode
         *
         */
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false))
        {
            if (io.KeyCtrl)
            {
                if (g_iface_video_callbacks->switch_fullscreen)
                {
                    g_iface_video_callbacks->switch_fullscreen();
                }
                else
                {
                    WARN("Switch fullscreen - callback not found!\n");
                };
            };
        };

        /*
         * Alt + C
         * ========
         *
         * Show/Hide Virtual CMT window.
         *
         * Per-chip-panels F1: Alt+Shift+C = toggle CTC 8253 State okno.
         * Shift se kontroluje pred prostym Alt+C aby combo varianta nebyla
         * "snenita" prostou variantou (pattern shoda s Alt+Shift+W / +P).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_C, false))
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (io.KeyShift)
            {
                g_gui->showCtcStateWindow = !g_gui->showCtcStateWindow;
            }
            else
#endif
            {
                g_gui->showVirtualCmtWindow = !g_gui->showVirtualCmtWindow;
            };
        };

        /*
         * Alt + M: switch between MAX and ( NORMAL or CUSTOM )
         * Alt + Shift + M : switch between CUSTOM and ( NORMAL or MAX )
         */
        if (ImGui::IsKeyPressed(ImGuiKey_M, false))
        {
            if (io.KeyShift)
            {
                // switch between CUSTOM and ( NORMAL or MAX )
                emulator_switch_to_custom_speed();
            }
            else
            {
                // switch between MAX and ( NORMAL or CUSTOM )
                emulator_max_speed(!EMULATOR_TEST_MAX_SPEED);
            };
        };

        /*
         * Alt + N: Force normal speed (100%)
         */
        if (ImGui::IsKeyPressed(ImGuiKey_N, false))
        {
            emulator_switch_to_normal_speed();
        };

        /*
         * Alt + T: MAX SPEED benchmark - výpis reportu na konzoli
         * Alt + Shift + T: reset benchmarku
         *
         * Benchmark měří efektivitu emulace pouze v MAX SPEED, nezávisle na
         * debuggeru (funguje i v NO_DEBUGGER buildu). Shift se kontroluje pred
         * prostym Alt+T aby combo varianta nebyla "snenita" prostou variantou
         * (pattern shoda s Alt+Shift+M / +C / +W).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_T, false))
        {
            if (io.KeyShift)
            {
                emulator_measuring_maxspeed_reset();
                printf("MAX SPEED benchmark: reset.\n");
            }
            else
            {
                emulator_measuring_maxspeed_print();
            };
        };

        /*
         * Alt + P: Pause/Resume emulation
         *
         * Profiler V1 F5: Alt+Shift+P = toggle CPU Profiler okno (per-function
         * CPU profilace). Shift se kontroluje pred prostym Alt+P aby combo
         * varianta nebyla "snenita" prostou variantou (pattern shoda
         * s Alt+Shift+W pro Watch okno).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_P, false))
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (io.KeyShift)
            {
                g_gui->showProfilerWindow = !g_gui->showProfilerWindow;
            }
            else
#endif
            {
                dbg_ui_pause_toggle();
            };
        };

        /*
         * Klávesa K, jedna obsluha (Shift rozhodne):
         *  - Alt + K = Virtual keyboard;
         *  - Alt + Shift + K = okno VRAM Viewer (vram_viewer_window.h); mimo
         *    MZ-800 a v sestavě bez debuggeru nedělá nic.
         */
        if (ImGui::IsKeyPressed(ImGuiKey_K, false))
        {
            if (io.KeyShift)
            {
                vram_viewer_window_toggle();
            }
            else
            {
                g_gui->showVirtualKeyboardWindow = !g_gui->showVirtualKeyboardWindow;
            }
        };

        /*
         * Fix window aspect ratio by With: Alt + W
         *
         * Watch V1 (Phase C): Alt+Shift+W = toggle Watch okno
         * (user-defined paměťové hlídky). Shift se kontroluje pred
         * prostym Alt+W aby combo varianta nebyla "snenita" prostou
         * variantou (pattern shoda s Alt+Shift+R / Alt+Shift+S / Alt+Shift+H).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_W, false))
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (io.KeyShift)
            {
                g_gui->showWatchWindow = !g_gui->showWatchWindow;
            }
            else
#endif
            {
                if (g_iface_video_callbacks->fix_window_aspect_ratio)
                {
                    g_iface_video_callbacks->fix_window_aspect_ratio('W');
                }
                else
                {
                    WARN("Fix window aspect ratio - callback not found!\n");
                };
            };
        };

        /*
         * Fix window aspect ratio by Height: Alt + H
         *
         * V9: Alt+Shift+H = toggle Stack History samostatne okno (= SP
         * history sparkline plot resize s velikosti okna). Shift se
         * kontroluje pred prostym Alt+H, aby combo varianta nebyla
         * "snenita" prostou variantou. Behavior shoda s Alt+Shift+S pro
         * Stack Regions okno.
         */
        if (ImGui::IsKeyPressed(ImGuiKey_H, false))
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (io.KeyShift)
            {
                g_gui->showStackHistoryWindow = !g_gui->showStackHistoryWindow;
            }
            else
#endif
            {
                if (g_iface_video_callbacks->fix_window_aspect_ratio)
                {
                    g_iface_video_callbacks->fix_window_aspect_ratio('H');
                }
                else
                {
                    WARN("Fix window aspect ratio - callback not found!\n");
                };
            };
        };

        /*
         * Speed up 1%: Alt + Up
         * Speed up 10%: Alt + Shift + Up
         */
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true))
        {
            int step = (io.KeyShift) ? 10 : 1;
            customspeed_step_up_request(step);
        };

        /*
         * Speed down 1%: Alt + Down
         * Speed down 10%: Alt + Shift + Down
         */
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true))
        {
            int step = (io.KeyShift) ? 10 : 1;
            customspeed_step_down_request(step);
        };

        /*
         * Speed up 100%: Alt + PgUp
         */
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true))
        {
            customspeed_step_up_request(100);
        };

        /*
         * Speed down 100%: Alt + PgDown
         */
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true))
        {
            customspeed_step_down_request(100);
        };

#if CFG_HWEXT_HAVE_FDC
        /*
         * Mount/Umount FD0 DSK image: Alt + 1
         */
        if (ImGui::IsKeyPressed(ImGuiKey_1, false))
        {
            int drive_id = 0;
            if (io.KeyShift)
            {
                printf("Eject FDC0 FD%d DSK image\n", drive_id);
                fdc_request_umount(FDC0, (unsigned)drive_id);
            }
            else
            {
                printf("Select FDC0 FD%d DSK image for mount\n", drive_id);
                fdc_ui_mount(&g_fdc[FDC0], drive_id);
            };
        };

        /*
         * Mount/Umount FD1 DSK image: Alt + 2
         */
        if (ImGui::IsKeyPressed(ImGuiKey_2, false))
        {
            int drive_id = 1;
            if (io.KeyShift)
            {
                printf("Eject FDC0 FD%d DSK image\n", drive_id);
                fdc_request_umount(FDC0, (unsigned)drive_id);
            }
            else
            {
                printf("Select FDC0 FD%d DSK image for mount\n", drive_id);
                fdc_ui_mount(&g_fdc[FDC0], drive_id);
            };
        };

        /*
         * Mount/Umount FD2 DSK image: Alt + 3
         */
        if (ImGui::IsKeyPressed(ImGuiKey_3, false))
        {
            int drive_id = 2;
            if (io.KeyShift)
            {
                printf("Eject FDC0 FD%d DSK image\n", drive_id);
                fdc_request_umount(FDC0, (unsigned)drive_id);
            }
            else
            {
                printf("Select FDC0 FD%d DSK image for mount\n", drive_id);
                fdc_ui_mount(&g_fdc[FDC0], drive_id);
            };
        };

        /*
         * Mount/Umount FD3 DSK image: Alt + 4
         */
        if (ImGui::IsKeyPressed(ImGuiKey_4, false))
        {
            int drive_id = 3;
            if (io.KeyShift)
            {
                printf("Eject FDC0 FD%d DSK image\n", drive_id);
                fdc_request_umount(FDC0, (unsigned)drive_id);
            }
            else
            {
                printf("Select FDC0 FD%d DSK image for mount\n", drive_id);
                fdc_ui_mount(&g_fdc[FDC0], drive_id);
            };
        };
#endif /* CFG_HWEXT_HAVE_FDC */

        /*
         * Snapshot hotkeys:
         * Alt + F6: Save Snapshot
         * Alt + F7: Load Snapshot
         * Alt + F8: Quick Save
         * Alt + F9: Quick Load
         */
        if (ImGui::IsKeyPressed(ImGuiKey_F6, false))
        {
            snapshot_ui_request_save();
        };

        if (ImGui::IsKeyPressed(ImGuiKey_F7, false))
        {
            snapshot_ui_request_load();
        };

        if (ImGui::IsKeyPressed(ImGuiKey_F8, false))
        {
            snapshot_ui_request_quicksave();
        };

        if (ImGui::IsKeyPressed(ImGuiKey_F9, false))
        {
            snapshot_ui_request_quickload();
        };

        /*
         * Video záznam (platí i bez debuggeru):
         * Alt + O: Start / Stop nahrávání
         * Alt + Shift + O: Pozastavit / pokračovat v nahrávání (emulace běží dál)
         * Alt + L: Marker ("Marker N")
         * Alt + Shift + L: Okno dálkového ovládání nahrávání
         * Alt + U: Přepnout časovou základnu (emulační čas / podle reality),
         *          platí hned i během nahrávání; Alt + Shift + U nic nedělá
         *
         * Klávesy a popisky jsou v jedné tabulce (videorec_menu.cpp, s_shortcuts),
         * ze které čte i menu a okno - obsluha je proto tam. O, L a U nejsou v jiných
         * Alt zkratkách použité (globální ani debuggerové; psaní do disassembleru
         * Alt ignoruje). Alt+R záměrně ne - koliduje s NVIDIA overlay. Na
         * nepodporované platformě start jen ohlásí chybu.
         */
        imgui_videorec_shortcuts();

        /*
         * Screenshot: Alt + F uloží PNG zobrazovaného obrazu do výstupního
         * adresáře, Alt + Shift + F spustí / ukončí sérii snímků, Alt + G
         * zobrazí / skryje okno Screenshot Control (Tools -> Screenshot).
         * F ani G (bez Shift) nejsou v jiných globálních Alt zkratkách použité
         * (Alt + Shift + G = okno PSG State debuggeru).
         */
        imgui_screenshot_shortcuts();

        /*
         * Zachycení zvuku: Alt + Q start / stop, Alt + Shift + Q okno Audio
         * Capture Control (Tools -> Audio Capture). Q není v žádné jiné
         * zkratce GUI použité.
         */
        imgui_audio_capture_shortcuts();

        /*
         * Záznam vstupů: Alt + J okno Replay Control, Alt + Shift + J Rewind
         * (o jeden checkpoint zpět). J není v jiných Alt zkratkách použité
         * (globálních ani debuggerových). Platí i bez debuggeru.
         */
        imgui_replay_shortcuts();

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
        /*
         * Debugger window: Alt + D
         * Toggle viditelnosti hlavního okna debuggeru (ImGui).
         * Při otevírání nastavíme flag, aby debugger window na tomto framu
         * přeskočil svůj Alt+D handler (jinak by se okno ihned zavřelo).
         *
         * Disassembler window: Alt + Shift + D
         * Combo varianta - toggle Disassembler okna V1 (mutant
         * disassembler-window-v1). Shift se kontroluje pred prostym
         * Alt+D aby combo varianta nebyla "snenita" prostou variantou
         * (pattern shoda s Alt+Shift+B / +R / +S / +H / +W / +P).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_D, false))
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (io.KeyShift)
            {
                g_gui->showDisassemblerWindow = !g_gui->showDisassemblerWindow;
            }
            else
#endif
            {
                debugger_show_hide_main_window_request();
            }
        };

        /*
         * Breakpoints window: Alt + B
         * Toggle viditelnosti okna breakpointů (ImGui).
         *
         * Bookmarks: Alt + Shift + B
         * Toggle viditelnosti Bookmarks okna (= pojmenované adresové
         * záložky). Shift se kontroluje pred prostym Alt+B aby combo
         * varianta nebyla "snenita" prostou variantou (pattern shoda
         * s Alt+Shift+R / +S / +H / +W).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_B, false))
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (io.KeyShift)
            {
                g_gui->showBookmarksWindow = !g_gui->showBookmarksWindow;
            }
            else
#endif
            {
                if (!g_gui->showBreakpointsWindow)
                    g_bpt_ui.opened_via_alt_b = true;
                g_gui->showBreakpointsWindow = !g_gui->showBreakpointsWindow;
            };
        };

        /*
         * Memory Browser window: Alt + E (membrowser mutant V0).
         * Toggle viditelnosti Memory Browser hex MVP okna.
         * Memory Search: Alt + Shift + E. Shift se kontroluje uvnitř
         * (pattern Alt+S / Alt+Shift+S).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_E, false))
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (io.KeyShift)
            {
                g_gui->showMemorySearchWindow = !g_gui->showMemorySearchWindow;
            }
            else
            {
                g_gui->showMemoryBrowserWindow = !g_gui->showMemoryBrowserWindow;
            };
#endif
        };

        /*
         * Variables window: Alt + V (V1.5.B)
         * gdg-panel F1: Alt + Shift + V = toggle GDG State okno (V = Video).
         * Shift se kontroluje uvnitř - bez Shift toggleme Variables, s Shift
         * toggleme GDG State (analogie patternu Alt+I / Alt+Shift+I).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_V, false))
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (io.KeyShift)
            {
                g_gui->showGdgStateWindow = !g_gui->showGdgStateWindow;
            }
            else
#endif
            {
                g_gui->showVarsWindow = !g_gui->showVarsWindow;
            };
        };

        /*
         * I/O Ports window: Alt + I
         * Toggle viditelnosti I/O Ports panelu (V1.5.D rework).
         *
         * Per-chip-panels F1: Alt+Shift+I = toggle PPI 8255 State okno
         * (I = Intel 8255). Shift se kontroluje pred prostym Alt+I aby
         * combo varianta nebyla "snenita" prostou variantou.
         */
        if (ImGui::IsKeyPressed(ImGuiKey_I, false))
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (io.KeyShift)
            {
                g_gui->showPpiStateWindow = !g_gui->showPpiStateWindow;
            }
            else
#endif
            {
                g_gui->showIoWindow = !g_gui->showIoWindow;
            };
        };

        /*
         * CPU Registers window: Alt + Shift + R
         * Toggle viditelnosti CPU Registers panelu (Variant B - samostatné
         * plovoucí okno s registr fileom, flagy a special sekcí).
         *
         * Alt+R bez Shift se kryje s NVIDIA Overlay zkratkou - vyžadujeme
         * Shift aby kombinace nebyla zachycena driverem.
         */
        if (ImGui::IsKeyPressed(ImGuiKey_R, false) && io.KeyShift)
        {
            g_gui->showCpuWindow = !g_gui->showCpuWindow;
        };

        /*
         * Stack Monitor window: Alt + S
         * Toggle viditelnosti Stack Monitor panelu (samostatné plovoucí
         * okno s hex dumpem paměti kolem aktuálního SP).
         *
         * V8: Alt+Shift+S = toggle Stack Regions samostatne okno
         * (= tabulka regionu 1 radek per region, oddelene od Stack
         * Monitor okna). Shift se kontroluje pred prostym Alt+S, aby
         * combo varianta nebyla "snenita" prostou variantou.
         */
        if (ImGui::IsKeyPressed(ImGuiKey_S, false))
        {
            if (io.KeyShift)
            {
                g_gui->showStackRegionsWindow = !g_gui->showStackRegionsWindow;
            }
            else
            {
                g_gui->showStackWindow = !g_gui->showStackWindow;
            };
        };

        /*
         * Disassembler window: Alt + Shift + D - obslouženo uvnitř
         * `if (Alt+D)` handleru výše (řádek ~390). Combo varianta
         * patternu Alt+D / Alt+Shift+D (= hlavní debugger / Disassembler).
         */

#if HAVE_PIOZ80
        /*
         * Per-chip-panels F1: Alt + Shift + Z = toggle Z80 PIO State okno.
         * Alt+Z bez Shift dnes není používán, ale gate na Shift zachováváme
         * pro budoucí symetrii s ostatními combo zkratkami.
         * Z80 PIO je jen na MZ-800 / MZ-1500 (HAVE_PIOZ80=1).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false) && io.KeyShift)
        {
            g_gui->showPiozStateWindow = !g_gui->showPiozStateWindow;
        };
#endif

#if HAVE_PSG >= 1
        /*
         * Per-chip-panels F1: Alt + Shift + G = toggle PSG State okno
         * (G = Generator). Alt+G bez Shift dnes není používán.
         * PSG je jen na MZ-800 / MZ-1500 (HAVE_PSG>=1).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_G, false) && io.KeyShift)
        {
            g_gui->showPsgStateWindow = !g_gui->showPsgStateWindow;
        };

        /*
         * psg-audio-scope mutant F1: Alt + Shift + A = toggle PSG Audio
         * Scope okno (A = Audio). Alt+A bez Shift dnes není používán.
         * PSG je jen na MZ-800 / MZ-1500 (HAVE_PSG>=1).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_A, false) && io.KeyShift)
        {
            g_gui->showPsgAudioScopeWindow = !g_gui->showPsgAudioScopeWindow;
        };
#endif
        /*
         * Klávesa X, jedna obsluha (Shift rozhodne):
         *  - Alt + X = toggle okna Character Generator (znaky CG-RAM, CG-ROM
         *    a PCG-700, cg_window.h; všechny stroje);
         *  - Alt + Shift + X = toggle okna PCG Editor (prohlížeč znaků PCG
         *    MZ-1500, pcg_window.h); mimo MZ-1500 nedělá nic. Alt+Shift+G je
         *    obsazené (PSG State).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_X, false))
        {
            if (io.KeyShift)
            {
#if MZARCH == 1500
                g_gui->showPcgEditorWindow = !g_gui->showPcgEditorWindow;
#endif
            }
            else
            {
                /* zavření = zavření křížkem (cg_window_toggle()) */
                cg_window_toggle();
            }
        };

        /*
         * gdg-panel F1: Alt + Shift + V = toggle GDG State okno - obslouženo
         * uvnitř `if (Alt+V)` handleru výše (analogie Alt+I / Alt+Shift+I).
         */

        /*
         * Symbols window: Alt + Y (Y = sYmbol).
         * Y bez Shift volné (klávesa Y není použita nikde jinde). Toggle
         * Symbol Browser okna (load NoICE / sdldz80 .map / sjasmplus .sym).
         */
        if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
        {
            g_gui->showSymbolsWindow = !g_gui->showSymbolsWindow;
        };
#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
    }; // Alt + xx klavesove zkratky
}
