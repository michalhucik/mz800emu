/*
 * dbg_cpu_panel.h - CPU registr panel v pravém sloupci debuggeru.
 *
 * Variant A (compact) layout. Renderuje hlavní registr file (AF/BC/DE/HL/
 * IX/IY/SP/PC + alternativni sada AF'/BC'/DE'/HL'), rozpis flagu F a
 * specialni sekci (I/R/IM/IFF1/IFF2/HALT).
 *
 * Pred kazdym 16-bit parem registru je tlacitko ">" (focus button,
 * pattern z Bookmarks): levy klik = focus primarni Disassembly na
 * hodnotu registru (NEpauzuje), pravy klik = popup menu.
 *
 * Auto-pauza spousti jen klik na editovatelnou hodnotu (registr, flag
 * bit) - navigacni akce zustavaji live.
 *
 * Refresh dat: pres DbgRefreshController (g_dbg_ui.refresh.should_refresh)
 * tj. interval 100 ms + force pri pauze/step. Panel ctve GET_ALL_REGS +
 * GET_CPU_FLAGS pres dbgapi.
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

#ifndef DBG_CPU_PANEL_H
#define DBG_CPU_PANEL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vykresli CPU panel do aktualniho ImGui kontejneru.
 *
 * Predpoklada se, ze caller (= debugger_window.cpp) jiz vytvoril
 * pravy sloupec/child window a panel obsadi celou dostupnou plochu
 * (Variant A compact). Panel sam si zapina monospace font (pres
 * DBG_CONTENT_FONT_SIZE_OFFSET) a obsluhuje kompletni render vcetne
 * focus tlacitek a popup menu.
 *
 * Data ctve pres dbgapi (GET_ALL_REGS + GET_CPU_FLAGS) v okamzicich
 * kdy g_dbg_ui.refresh.should_refresh == true. Mezi refreshi pouziva
 * cache (panel_state).
 *
 * Auto-pauza: klik na hodnotu registru / flag bit za běhu emulace
 * volá dbg_autopause_silent() (žádost o pauzu bez hlášky) a hodnotu
 * jde rovnou upravit.
 *
 * @pre Volat pouze z UI vlakna mezi NewFrame a EndFrame ImGui,
 *      uvnitr ImGui::Begin() okna debuggeru.
 */
void dbg_cpu_panel_render(void);

/**
 * @brief [test] Přepíše kopii dat, ze které kreslí oddíl Cycles & raster.
 *
 * Pro testy rozvržení oddílu s libovolně dlouhými čísly. Platí do příští
 * obnovy dat z emulátoru (cpu_panel_refresh() kopii přepíše).
 *
 * @param frame        Číslo snímku (Frame).
 * @param line         Řádek paprsku (Line).
 * @param col          Sloupec paprsku (Col).
 * @param total_cycles Celkový počet T-stavů (Total cyc).
 * @param frame_cycles T-stavy od začátku snímku (Frame cyc).
 * @param user_origin  Počátek uživatelského čítače (User cyc = total_cycles - user_origin).
 * @pre UI vlákno, mimo snímek ImGui nebo před kreslením panelu.
 * @post Údaje polohy paprsku, čítačů a příznaků CPU platí (raster_valid, flags_valid).
 *
 * @note [test] Oddíl nese značky ui_test_mark(): "cpu.raster_frame" (hodnota Frame), "cpu.raster_line_label"
 *       a "cpu.raster_col_label" (popisky Line a Col), "cpu.raster_col" (hodnota Col), "cpu.total" (hodnota
 *       Total cyc) a "cpu.set0" (tlačítko Set0).
 */
void dbg_cpu_panel_test_set_counters(uint32_t frame, uint16_t line, uint16_t col, uint32_t total_cycles, uint32_t frame_cycles,
                                     uint32_t user_origin);

#ifdef __cplusplus
}
#endif

#endif /* DBG_CPU_PANEL_H */
