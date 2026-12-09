/**
 * @file dbg_iconbar.h
 * @brief Lišta ikon okna Debugger a klávesy krokování (F4, F5, Ctrl+F5, F7, F8).
 *
 * Lišta leží nahoře pod nabídkovou lištou okna a má tři skupiny ikonových
 * tlačítek (sdílená nástrojová lišta, ikony Lucide, zkratka v bublině):
 *
 * 1. Řízení emulace: Continue (F5), Pause (Ctrl+F5)
 * 2. Krokování: Step Over (F8), Step Into (F7), Step Out (F6), Run to Cursor (F4)
 * 3. Krokování zpět: Step Back (Shift+F7) a nabídka ostatních zpětných příkazů
 *
 * Přepínače oken Breakpoints, Memory Browser a Disassembler jsou ve stavovém
 * řádku okna Debugger (debugger_window.cpp), ne v liště.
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

#ifndef DBG_ICONBAR_H
#define DBG_ICONBAR_H

#include <stdint.h>

/**
 * @brief Nakreslí lištu ikon okna Debugger (jedna řada nástrojové lišty).
 *
 * Tlačítka volají totéž co dřívější lišta dole: Continue dbg_ui_run(), Pause
 * dbg_ui_pause(), Step Over dbg_ui_step_over(), Step Into dbg_ui_step_into(),
 * Step Out běh do návratu z rutiny (potřebuje callstack), Run to Cursor
 * dbg_ui_run_to() na vybraný řádek (g_dbg_ui.selected_addr), Step Back
 * dbg_ui_step_back() a nabídka zpětných příkazů (Reverse Continue,
 * dbg_ui_step_back_mode()). Krokovací tlačítka jsou povolená jen v pauze,
 * Continue jen v pauze, Pause jen za běhu, Run to Cursor ne s výběrem na PC,
 * zpětné příkazy jen v pauze s dostupnou historií
 * (dbg_ui_step_back_available()). Klávesy lišta nečte (dbg_iconbar_step_keys()).
 * Tlačítka nejsou kandidáti výchozího fokusu navigace klávesnicí
 * (ImGuiItemFlags_NoNavDefaultFocus); ImGui je ale bere jako náhradu, když
 * jiného kandidáta nenajde - tu zahodí dbg_iconbar_drop_nav_fallback().
 *
 * @pre UI vlákno, uvnitř okna Debugger mimo jinou nástrojovou lištu.
 * @post Kurzor okna je pod lištou.
 * @note [test] Tlačítka nesou značky ui_test_mark() "dbg.tb_continue", "dbg.tb_pause",
 *       "dbg.tb_step_over", "dbg.tb_step_into", "dbg.tb_step_out", "dbg.tb_run_to",
 *       "dbg.tb_step_back" a "dbg.tb_back_more".
 */
void dbg_iconbar_render(void);

/**
 * @brief Zahodí náhradní výchozí fokus navigace na první tlačítko lišty ikon.
 *
 * Když okno dostane výchozí fokus navigace (otevření s fokusem, klik na
 * titulek) a ImGui v jeho hlavní vrstvě nenajde jiného kandidáta než
 * tlačítka lišty s ImGuiItemFlags_NoNavDefaultFocus, zvolí první z nich
 * (Continue) jako náhradu. Ta se uloží jako poslední položka navigace okna
 * a po zavření nabídky nebo modálu klávesnicí na ní ImGui ukáže rámeček;
 * Space by pak Continue stiskl (V4). Funkce čekající požadavek bez
 * skutečného kandidáta nechá doběhnout bez výsledku: navigace okna zůstane
 * bez položky (NavId 0), klávesy dál bere výpis.
 *
 * Požadavek vzniklý pohybem (Tab, šipka bez položky navigace) nechá být, Tab
 * tedy na lištu dál dojde. Nabídkové vrstvy se netýká.
 *
 * @pre UI vlákno, uvnitř okna s lištou ikon jako poslední prvek obsahu okna
 *      (po výpisu a stavovém řádku, před koncem okna), aby všechny položky
 *      okna už měly šanci stát se kandidátem.
 * @post Pokud čekal požadavek výchozího fokusu tohoto okna jen s náhradou,
 *       ImGui v příštím snímku žádnou položku nevybere.
 */
void dbg_iconbar_drop_nav_fallback(void);

/**
 * @brief Přirozená šířka lišty ikon (všechna tlačítka a oddělovače) v px.
 *
 * Výchozí šířka okna Debugger se řídí výpisem; kdyby lišta byla širší,
 * okno se jí přizpůsobí (imgui_debugger_window()), aby poslední tlačítka
 * nepřetekla za okraj. Při výchozím měřítku je lišta (8 tlačítek,
 * 2 oddělovače, 298 logických px) užší než výchozí šířka výpisu; přepínače
 * oken jsou proto ve stavovém řádku. Počítá ikonová tlačítka (čtverec
 * UI_CONTROL_H), mezery UI_ROW_GAP a oddělovače; bez písma ikon (testy)
 * jsou záložní texty širší.
 *
 * @return Šířka v px při aktuálním měřítku.
 * @pre UI vlákno s aktivním kontextem ImGui.
 */
float dbg_iconbar_natural_width(void);

/**
 * @brief Klávesy řízení emulace okna výpisu: F5, Ctrl+F5, F7, F8, F6, F4 a se Shiftem zpětné.
 *
 * Tytéž akce jako tlačítka lišty ikon okna Debugger: F5 = Continue,
 * Ctrl+F5 = Pause (zruší i běžící hledání kroku zpět), v pauze F8 = Step
 * Over, F7 = Step Into, F6 = Step Out (potřebuje callstack; bez něj nebo
 * na nejvyšší úrovni oznámení v hlavním okně) a F4 = Run to Cursor na
 * @p cursor_addr (ne, když je kurzor na PC). Se Shiftem zpětné varianty,
 * jen když krok zpět jde (dbg_ui_step_back_available()): Shift+F7 Step
 * Back, Shift+F8 zpětný Step Over, Shift+F6 zpětný Step Out, Shift+F4
 * zpětný Run to Cursor (ne na PC), Shift+F5 Reverse Continue (bez
 * povoleného breakpointu jen oznámení). Během operace kroku zpět
 * (timetravel_busy()) jen Ctrl+F5 (zruší ji). Platí jen při fokusu
 * okna (bez hierarchie popupů), bez otevřeného popupu a bez Alt. Volá ji
 * okno Debugger (po výpisu) a okna Disassembly #2 až #5 (rozhodnutí 5
 * dávky 12).
 *
 * @param cursor_addr Adresa vybraného řádku výpisu okna (cíl F4).
 * @pre UI vlákno, uvnitř okna (před jeho koncem).
 * @post Příkazy jdou frontou dbgapi (dbg_ui_*()).
 */
void dbg_iconbar_step_keys(uint16_t cursor_addr);

#endif /* DBG_ICONBAR_H */
