/**
 * @file dbg_topmenu.h
 * @brief Nabídková lišta okna Debugger: File, Windows, Emulation, Settings.
 *
 * Windows je nabídka Debugger hlavního okna bez první položky (dřív se
 * jmenovala DbgTool). Souborové dialogy nabídky Settings (adresář exportu
 * CDL a výstupu Trace Suite) se kreslí uvnitř okna Debugger.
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

#ifndef DBG_TOPMENU_H
#define DBG_TOPMENU_H

/**
 * @brief Nakreslí nabídkovou lištu okna Debugger a souborové dialogy jejích položek.
 *
 * @param p_open Viditelnost okna (nepoužívá se; Hide jde přes
 *               debugger_hide_main_window_request()).
 * @pre UI vlákno, uvnitř okna Debugger otevřeného s ImGuiWindowFlags_MenuBar.
 * @note [test] Nabídky nesou značky ui_test_mark() "dbg.menu_file", "dbg.menu_windows"
 *       (menu_debugger.cpp), "dbg.menu_emulation" a "dbg.menu_settings"; dále
 *       "dbg.file_load_mzf", "dbg.file_hide", "dbg.set_trace", "dbg.set_cputrack",
 *       "dbg.trace_max_size", "dbg.trace_chunk", "dbg.cputrack_lo" a "dbg.cputrack_hi".
 */
void dbg_topmenu_render(bool *p_open);

/**
 * @brief Drží otevřenou nabídku lišty okna Debugger (prohlídka oken, testy); -1 žádost zruší.
 *
 * Nabídka se otevře jako po kliku na její popisek a dbg_topmenu_render() ji
 * otevírá znovu každý snímek, kdy je zavřená (fokus okna Debugger, který
 * prohlídka oken vyvolá, by ji jinak zavřel). Pro běžné zavření (Esc, klik
 * jinam) je třeba žádost nejdřív zrušit.
 *
 * @param index 0 = File, 1 = Windows, 2 = Emulation, 3 = Settings; -1 (nebo jiné číslo) = nedržet žádnou.
 * @post Dokud žádost platí, je nabídka otevřená, kdykoli se okno Debugger kreslí.
 * @pre UI vlákno.
 */
void dbg_topmenu_request_open(int index);

/**
 * @brief Zavře souborové dialogy okna Debugger (při zavření okna).
 *
 * Dialogy se kreslí jen uvnitř otevřeného okna; bez zavření by dialog
 * otevřený v okamžiku zavření okna zůstal viset a ukázal se až s dalším
 * otevřením okna. Zavírá dialogy výběru adresáře CDL, Trace Suite a dialog
 * Load MZF into RAM; zruší i nevyřízenou žádost dbg_topmenu_request_open().
 *
 * @pre UI vlákno.
 */
void dbg_topmenu_close_dialogs(void);

#endif /* DBG_TOPMENU_H */
