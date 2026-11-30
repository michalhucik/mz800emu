/**
 * @file dbg_iconbar.cpp
 * @brief Lišta ikon okna Debugger (nahoře pod nabídkovou lištou) a klávesy krokování.
 *
 * Jedna řada ikonových tlačítek sdílené nástrojové lišty (ui_toolbar_*,
 * ikony Lucide, zkratka v bublině), skupiny oddělené svislou linkou:
 *
 * 1. Řízení emulace: Continue (F5), Pause (Ctrl+F5).
 * 2. Krokování: Step Over (F8), Step Into (F7), Run to Cursor (F4).
 * 3. Okna: Breakpoints (Alt+B), Memory Browser (Alt+E), Disassembler
 *    (Alt+Shift+D); přepínače, zapnutý stav = okno je otevřené.
 *
 * Řízení emulace jde frontou dbgapi (helpery dbg_ui_* z dbgapi_helpers.h):
 * UI vlákno jen odešle příkaz, vlastní logika je v dispatcheru emu vlákna
 * (src/emulator/debugger/dbgapi.c). Step Over rozpoznání CALL/RST/blokových
 * instrukcí a dočasný breakpoint řeší dispatcher (DBGAPI_CMD_STEP_OVER),
 * Run to Cursor běží na vybraný řádek výpisu (g_dbg_ui.selected_addr).
 *
 * Klávesy F4, F5, Ctrl+F5, F7 a F8 obsluhuje dbg_iconbar_step_keys(), kterou
 * volá okno Debugger po výpisu a okna Disassembly #2 až #5.
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "i18n.h"
#include "emulator/emulator.h"
#include "debugger/debugger.h"
#include "mzarch/mzarch.h"
#include "libs/cpu-z80/z80.h"

#include "dbg_iconbar.h"
#include "../debugger_state.h"
#include "../dbgapi_helpers.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "debugger/timetravel/timetravel.h"

#include <stdint.h>
#include <stdio.h>


/**
 * @brief Run to Cursor (F4 a tlačítko) přes dbgapi DBGAPI_CMD_RUN_TO.
 *
 * Cíl je adresa VYBRANÉHO řádku výpisu (g_dbg_ui.selected_addr), ne adresa
 * pohledu. Leží-li výběr na PC, nedělá nic (tlačítko je pak zakázané a F4
 * se přeskočí; kontrola tu je pro jistotu). Za běhu emulace ji dispatcher
 * pozastaví.
 */
static void dbg_do_run_to_cursor(void)
{
    if (g_dbg_ui.selected_addr == g_mzarch_main.cpu->pc)
        return;

    dbg_ui_run_to(g_dbg_ui.selected_addr);
}


/**
 * @brief Smí lišta ikon v tomto snímku vzít své klávesy (F4, F5, Ctrl+F5, F7, F8)?
 *
 * Ano jen tehdy, když má fokus okno Debugger nebo jeho vnořené okno (bez
 * hierarchie popupů), nad oknem není otevřený popup (nabídka lišty,
 * kontextová nabídka výpisu, modál) a není držený Alt. Alt+F4 zavírá okno
 * systému a Alt+F7 / Alt+F8 jsou globální zkratky Load Snapshot a Quick
 * Save (global_shortcuts.cpp), které okno vykoná ve stejném snímku; lišta
 * je proto s Alt nesmí brát za krok.
 *
 * @return true = klávesy lišty platí.
 * @pre UI vlákno, uvnitř okna Debugger.
 */
static bool dbg_iconbar_keys_allowed(void)
{
    if (ImGui::GetIO().KeyAlt)
        return false;
    if (ImGui::IsPopupOpen((const char *) NULL, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        return false;
    return ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
}


void dbg_iconbar_step_keys(uint16_t cursor_addr)
{
    if (!dbg_iconbar_keys_allowed())
        return;
    /* Během kroku zpět (dojíždění) žádné krokovací klávesy: stav PC
     * a pauzy se mění, další příkaz by šel do rozpracované operace. */
    if (timetravel_busy())
        return;
    const bool is_paused = EMULATOR_TEST_PAUSED;
    const bool ctrl = ImGui::GetIO().KeyCtrl;
    /* Shift + krokovací klávesa = zpětná varianta (krokování zpět). Dopředná
     * akce se se Shiftem nikdy neprovede; zatím je jen Shift+F7 (Step Back),
     * ostatní kombinace se Shiftem nedělají nic. */
    const bool shift = ImGui::GetIO().KeyShift;

    /* F5 = Continue, Ctrl+F5 = Pause (jako dřív bez testu stavu emulace) */
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false) && !shift)
    {
        if (ctrl)
            dbg_ui_pause();
        else
            dbg_ui_run();
    };
    if (!is_paused)
        return;
    if (shift)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_F7, false) && dbg_ui_step_back_available(NULL))
            dbg_ui_step_back();
        return;
    };
    if (ImGui::IsKeyPressed(ImGuiKey_F8, false))
        dbg_ui_step_over();
    if (ImGui::IsKeyPressed(ImGuiKey_F7, false))
        dbg_ui_step_into();
    /* Run to Cursor: ne, když kurzor leží přímo na PC */
    if (ImGui::IsKeyPressed(ImGuiKey_F4, false) && cursor_addr != g_mzarch_main.cpu->pc)
        dbg_ui_run_to(cursor_addr);
}


/**
 * @brief Složí text bubliny tlačítka: popis akce a zkratka v závorce.
 * @param buf      Výstupní buffer.
 * @param size     Velikost bufferu v bajtech.
 * @param text     Přeložený popis akce.
 * @param shortcut Zkratka (nepřekládá se), např. "F5".
 * @return @p buf
 */
static const char *dbg_iconbar_tip(char *buf, size_t size, const char *text, const char *shortcut)
{
    snprintf(buf, size, "%s (%s)", text, shortcut);
    return buf;
}


void dbg_iconbar_render(void)
{
    const bool is_paused = EMULATOR_TEST_PAUSED;
    char tip[256];

    ui_toolbar_begin("dbg_toolbar");

    /* Tlačítka lišty nejsou kandidáti výchozího fokusu navigace klávesnicí
     * (ImGuiItemFlags_NoNavDefaultFocus, jako tlačítka titulku okna). Lišta je
     * od 12e první řada okna: po zavření nabídky nebo dialogu (Inline
     * Assembler, Esc) ImGui hledá výchozí položku okna a navigační rámeček
     * skončil na Continue; Space (aktivace navigace) pak rozběhl emulaci
     * (K13 ze zkoušek po 12e, S9 Z4). Sám příznak nestačí: bez jiného
     * kandidáta je ImGui bere jako náhradu, tu zahodí okno voláním
     * dbg_iconbar_drop_nav_fallback() na konci obsahu (V4, S10 Z1). Myší,
     * F-klávesami a Tabem tlačítka fungují dál. */
    ImGui::PushItemFlag(ImGuiItemFlags_NoNavDefaultFocus, true);

    /* Skupina 1: řízení emulace. Continue jen v pauze, Pause jen za běhu.
     * step_call je v pauze už 0 (smyčka pauzy v mzarch.c ho při vstupu
     * nuluje), takže DBGAPI_CMD_RUN -> emulator_pause(false) stačí. */
    if (ui_toolbar_icon_button("##dbg_continue", ICON_LC_PLAY, _("Continue"), is_paused,
                               dbg_iconbar_tip(tip, sizeof(tip), _("Continue emulation"), "F5")))
    {
        dbg_ui_run();
    };
    ui_test_mark("dbg.tb_continue");

    if (ui_toolbar_icon_button("##dbg_pause", ICON_LC_PAUSE, _("Pause"), !is_paused,
                               dbg_iconbar_tip(tip, sizeof(tip), _("Pause emulation"), "Ctrl+F5")))
    {
        dbg_ui_pause();
    };
    ui_test_mark("dbg.tb_pause");

    ui_toolbar_separator();

    /* Skupina 2: krokování, jen v pauze. Run to Cursor navíc ne, když
     * vybraný řádek leží na PC (cíl by byl aktuální PC). */
    if (ui_toolbar_icon_button("##dbg_step_over", ICON_LC_REDO_DOT, _("Step Over"), is_paused,
                               dbg_iconbar_tip(tip, sizeof(tip), _("Step over CALL/RST/block instructions"), "F8")))
    {
        dbg_ui_step_over();
    };
    ui_test_mark("dbg.tb_step_over");

    if (ui_toolbar_icon_button("##dbg_step_into", ICON_LC_ARROW_DOWN_TO_DOT, _("Step Into"), is_paused,
                               dbg_iconbar_tip(tip, sizeof(tip), _("Execute single instruction"), "F7")))
    {
        dbg_ui_step_into();
    };
    ui_test_mark("dbg.tb_step_into");

    /* Step Back: inverze Step Into (krokování zpět, timetravel.h). Jen
     * v pauze, s běžící osou historie nebo při přehrávání záznamu vstupů
     * (dbg_ui_step_back_available()); důvod zákazu do bubliny jako
     * u Run to Cursor. */
    const char *back_why = "";
    const bool back_ok = dbg_ui_step_back_available(&back_why);
    if (back_ok || !is_paused)
        dbg_iconbar_tip(tip, sizeof(tip), _("Undo the last instruction step"), "Shift+F7");
    else
        snprintf(tip, sizeof(tip), "%s (Shift+F7) - %s", _("Undo the last instruction step"), _(back_why));
    if (ui_toolbar_icon_button("##dbg_step_back", ICON_LC_ARROW_UP_FROM_DOT, _("Step Back"), is_paused && back_ok,
                               tip))
    {
        dbg_ui_step_back();
    };
    ui_test_mark("dbg.tb_step_back");

    const bool cursor_at_pc = (g_dbg_ui.selected_addr == g_mzarch_main.cpu->pc);
    if (cursor_at_pc)
        snprintf(tip, sizeof(tip), "%s (F4) - %s", _("Run to cursor address"), _("disabled: cursor is at current PC"));
    else
        dbg_iconbar_tip(tip, sizeof(tip), _("Run to cursor address"), "F4");
    if (ui_toolbar_icon_button("##dbg_run_to_cursor", ICON_LC_ARROW_RIGHT_TO_LINE, _("Run to Cursor"),
                               is_paused && !cursor_at_pc, tip))
    {
        dbg_do_run_to_cursor();
    };
    ui_test_mark("dbg.tb_run_to");

    ui_toolbar_separator();

    /* Skupina 3: okna. Přepínač ukazuje, zda je okno otevřené; stisk ho
     * otevře nebo zavře stejně jako dřív (příznak g_gui->show*). */
    (void)ui_toolbar_icon_toggle("##dbg_breakpoints", ICON_LC_CIRCLE_DOT, "BP", &g_gui->showBreakpointsWindow,
                                 dbg_iconbar_tip(tip, sizeof(tip), _("Breakpoints window"), "Alt+B"));
    ui_test_mark("dbg.tb_breakpoints");

    (void)ui_toolbar_icon_toggle("##dbg_memory", ICON_LC_GRID_2X2, "MEM", &g_gui->showMemoryBrowserWindow,
                                 dbg_iconbar_tip(tip, sizeof(tip), _("Memory Browser window"), "Alt+E"));
    ui_test_mark("dbg.tb_membrowser");

    (void)ui_toolbar_icon_toggle("##dbg_disasm", ICON_LC_FILE_CODE, "DASM", &g_gui->showDisassemblerWindow,
                                 dbg_iconbar_tip(tip, sizeof(tip), _("Disassembler window"), "Alt+Shift+D"));
    ui_test_mark("dbg.tb_disassembler");

    ImGui::PopItemFlag();
    ui_toolbar_end();
}

void dbg_iconbar_drop_nav_fallback(void)
{
    /*
     * ImGui při výchozím fokusu okna (NavInitWindow(): otevření s fokusem,
     * klik na titulek) bere první položku i s NoNavDefaultFocus jako náhradu,
     * když jiného kandidáta nenajde (imgui.cpp NavProcessItem(), "record the
     * first ResultId so they can be used as a fallback"). Výpis je celý ve
     * vnořeném okně (##dbg_section), jehož položka v okně Debugger je při
     * prvním snímku bez navigace; jediný kandidát je tak Continue. Náhrada
     * se uloží do NavLastIds okna a po zavření nabídky nebo modálu klávesnicí
     * na ní ImGui ukáže rámeček; Space pak rozběhl emulaci (V4, S10 Z1).
     * Požadavek ještě čeká (NavInitRequest) = skutečného kandidáta nenašel:
     * náhradu zahodíme, navigace zůstane bez položky (NavId 0). Požadavek
     * z pohybu (Tab, šipka bez položky) se nechá být: tam je náhrada cílem
     * pohybu, který uživatel chtěl.
     */
    ImGuiContext &g = *GImGui;
    if (g.NavInitRequest && !g.NavInitRequestFromMove && g.NavInitResult.ID != 0 && g.NavLayer == ImGuiNavLayer_Main
        && g.NavWindow == ImGui::GetCurrentWindow())
    {
        g.NavInitResult.ID = 0;
    };
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
