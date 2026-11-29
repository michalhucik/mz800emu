/*
 * debugger_window.h — Hlavní okno debuggeru (ImGui)
 *
 * Veřejné API pro hlavní okno debuggeru MZ-800/MZ-1500.
 * Okno se zobrazuje/skrývá přes g_gui->showDebuggerWindow.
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

#ifndef DEBUGGER_WINDOW_H
#define DEBUGGER_WINDOW_H

#ifdef __cplusplus
extern "C"
{
#endif

    /* Hlavní vykreslovací funkce debugger okna.
     * Volá se každý frame z main_window.cpp.
     * p_open — ukazatel na bool řídící viditelnost okna (g_gui->showDebuggerWindow). */
    void imgui_debugger_window(bool *p_open);

    /**
     * @brief Otevře okno debuggeru a okna pracoviště (příznaky g_debugger.wp_*).
     *
     * Zapisuje g_gui->showDebuggerWindow a příznaky g_gui->show* oken
     * pracoviště. Volá ho debugger_show_main_window_request() a vyřízení
     * požadavku jádra (ui_debugger_take_show_request()).
     *
     * @pre Vlákno UI; g_gui platný.
     * @post g_gui->showDebuggerWindow == true.
     */
    void ui_debugger_show_main_window(void);

    /**
     * @brief Zavře okno debuggeru a okna pracoviště (příznaky g_debugger.wp_*).
     *
     * Volá ho debugger_hide_main_window_request().
     *
     * @pre Vlákno UI; g_gui platný.
     * @post g_gui->showDebuggerWindow == false.
     */
    void ui_debugger_hide_main_window(void);

    /**
     * @brief Požadavek jádra na otevření okna debuggeru (zásah breakpointu).
     *
     * Jen atomicky nastaví čekající požadavek; g_gui ani stav oken nečte
     * ani nezapisuje. Okno a okna pracoviště otevře vlákno UI na začátku
     * dalšího snímku (ui_debugger_take_show_request() z imgui_main_window()).
     * Víc požadavků před vyřízením = jedno otevření. Bez snímků UI
     * (headless, --mcp-pipe) požadavek jen čeká a nic nedělá.
     *
     * @note Smí se volat z libovolného vlákna (typicky vlákno emulátoru,
     *       debugger_show_main_window()).
     */
    void ui_debugger_request_show_main_window(void);

    /**
     * @brief Vyřídí čekající požadavek jádra na otevření okna debuggeru.
     *
     * Když požadavek čeká, atomicky ho shodí a zavolá
     * ui_debugger_show_main_window().
     *
     * @return true, když požadavek čekal a okno se otevřelo; jinak false.
     * @pre Vlákno UI; g_gui platný. Volá imgui_main_window() na začátku snímku.
     */
    bool ui_debugger_take_show_request(void);

    /**
     * @brief V9.3 pattern: vyžádá si bring-to-front hlavního debug okna
     *        v dalším volání renderu.
     *
     * Nastaví interní pending flag, který `imgui_debugger_window` v dalším
     * volání vyhodnotí a pokud je true:
     *
     * 1. PŘED `Begin`: zavolá `ImGui::SetNextWindowFocus()` (= ImGui-internal
     *    z-order zvedne).
     * 2. PO `Begin`: pokud je okno v separate platform viewport
     *    (multi-viewport mode), zavolá `Platform_SetWindowFocus(viewport)`
     *    = `SDL_RaiseWindow` (= OS-level bring-to-front).
     *
     * Bez tohoto dual-step patternu by samotné `SetNextWindowFocus` v
     * multi-viewport módu jen přepnulo title flash, ale OS-level window
     * z-order by zůstal beze změny (viz V9.3 commit log v stack_window.cpp).
     *
     * Idempotentní v rámci framu (násobné volání = jeden focus request).
     *
     * Side effects: nastaví modul-lokální static flag konzumovaný v
     *               `imgui_debugger_window` při dalším volání.
     *
     * @pre Volat pouze z UI vlákna.
     */
    void debugger_window_request_focus(void);

    /**
     * @brief Požádá hlavní okno debuggeru, aby v nejbližším vykresleném
     *        snímku nastavilo focus disassembleru na adresu.
     *
     * Doplňuje okamžité nastavení focusu v `dbg_disasm_show_in_slot(0, ..)`:
     * když okno v okamžiku skoku není vykreslené (zavřené, první otevření),
     * srovnání focusu se stavem CPU na začátku jeho prvního snímku by adresu
     * skoku přepsalo adresou PC. Žádost se vyřídí až po tomto srovnání
     * (dbg_focus_sync_frame()). Novější žádost nahradí starší nevyřízenou.
     *
     * Side effects: zapíše žádost do modul-lokálního stavu; při vyřízení se
     *               u běžící emulace vypne Follow PC hlavního disassembleru
     *               (dbg_disasm_view_focus_to()).
     *
     * @param addr Cílová adresa.
     * @pre Volat pouze z UI vlákna.
     */
    void debugger_window_request_disasm_focus(uint16_t addr);

#ifdef __cplusplus
}
#endif

#endif /* DEBUGGER_WINDOW_H */
