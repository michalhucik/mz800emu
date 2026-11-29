/**
 * @file   bpt_window.h
 * @brief  Veřejné funkce okna Breakpoints.
 *
 * @par Vlákna
 * Jen UI vlákno; bpt_state_init() volá i jádro debuggeru při inicializaci
 * (před prvním kreslením oken).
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

#ifndef BPT_WINDOW_H
#define BPT_WINDOW_H

#ifdef __cplusplus
extern "C" {
#endif

    /**
     * @brief Vykreslí okno Breakpoints (je-li otevřené) a vždy editor breakpointu.
     *
     * Volá se každý snímek bez ohledu na příznak otevření: editor
     * breakpointu a skupiny je samostatné okno a kreslí se i při zavřeném
     * okně Breakpoints.
     *
     * @param p_open Příznak otevření okna Breakpoints; křížek, Esc, Alt+B a
     *               File -> Hide ho nastaví na false. NULL = okno se nekreslí.
     * @pre UI vlákno, uvnitř snímku ImGui; debugger je inicializovaný.
     * @post Akce okna mohou blokovat do vyřízení synchronního příkazu dbgapi.
     */
    void imgui_breakpoints_window ( bool *p_open );

    /**
     * @brief Vynuluje stav okna Breakpoints a editoru (nic vybráno, pohled All, editor zavřený).
     * @post g_bpt_ui.initialized je true.
     */
    void bpt_state_init ( void );

    /** @brief Přepne viditelnost okna Breakpoints. */
    void breakpoints_show_hide_window ( void );

    /**
     * @brief Otevře okno Breakpoints, ukáže v něm breakpoint a otevře jeho editor.
     *
     * Používá okno MCP Activity (dvojklik na záznam breakpointu). Okno se
     * přepne na typový pohled, do kterého breakpoint patří, vybere ho
     * a seznam se na něj posune. Breakpoint, který mezitím zanikl, jen
     * otevře okno. Má-li editor neuložené změny jiné položky, zeptá se
     * (bpt_edit_panel_open()).
     *
     * @param bp_id ID breakpointu (st_BPT.id, >= 1); jiná hodnota = nic.
     * @pre UI vlákno.
     */
    void bpt_window_focus_id ( int bp_id );

    /**
     * @brief Zaregistruje ukládání stavu okna do konfigurace (modul [BREAKPOINTS_PANEL]).
     *
     * Klíče: `active_tab` (zvolený řádek seznamu Type: all, exec, mem, io,
     * irq, events, misc, groups), `tab_<typ>_filter` a
     * `tab_<typ>_enabled_only` pro šest typových pohledů.
     *
     * @param cmod_void Modul konfigurace (st_CFGMODULE *); NULL = nic.
     * @pre Volat při registraci modulů konfigurace, před načtením INI.
     */
    void bpt_window_register_persistence ( void *cmod_void );

    /**
     * @brief [test] Poslední přeškrtnutí řádku stromu (řádek ve vypnuté skupině).
     *
     * @param[out] line_y Svislá poloha čáry v px obrazovky; NULL = nevyplňovat.
     * @param[out] row    Obdélník položky řádku (min x, min y, max x, max y); NULL = nevyplňovat.
     * @return true = některý řádek se od startu přeškrtl.
     */
    bool bpt_window_test_last_strike ( float *line_y, float *row );

#ifdef __cplusplus
}
#endif

#endif /* BPT_WINDOW_H */
