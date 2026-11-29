/*
 * File:   profiler_window.h
 *
 * CPU Profiler - samostatné plovoucí ImGui okno (mutant profiler V1, fáze F3).
 *
 * Wrapper kolem dbg_profiler_render() ze sections/dbg_profiler.cpp.
 * Otevře/zavře vlastní ImGui::Begin/End kontext s persistencí pozice
 * a velikosti (přes ImGui ini). Žádná vlastní logika - veškerý render
 * obstarává sdílená funkce dbg_profiler_render().
 *
 * Visibilita: g_gui->showProfilerWindow (toggle z Debugger menu nebo
 * Alt+Shift+P shortcut, konzistentní s ostatními debugger okny).
 * Persistence stavu mezi sezeními: INI sekce [PROFILER] klíč
 * show_window (uplatní ji první snímek profiler_window_render() po
 * inicializaci debuggeru, viz níže).
 *
 * Refresh: dbg_profiler.cpp si drží vlastní throttle (250 ms / 4 Hz)
 * pro polling dbgapi snapshot.
 *
 * Threading: jen UI vlákno.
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

#ifndef PROFILER_WINDOW_H
#define PROFILER_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>

/** @brief Výchozí šířka okna CPU Profiler v logických px (lišta záložky Coverage se při 1,0 vejde v en, cs, de). */
#define PROFILER_WIN_W 1000.0f
/** @brief Výchozí výška okna CPU Profiler v logických px. */
#define PROFILER_WIN_H 560.0f
/** @brief Nejmenší šířka okna CPU Profiler v logických px. */
#define PROFILER_WIN_MIN_W 720.0f
/** @brief Nejmenší výška okna CPU Profiler v logických px. */
#define PROFILER_WIN_MIN_H 320.0f

#ifdef __cplusplus
extern "C" {
#endif


/**
 * @brief Vykreslí okno CPU Profiler: lišta záložek Functions, Per PC, Coverage a obsah zvolené záložky.
 *
 * Okno otevírá ui_window_begin() se stabilním ID `profiler_window`
 * (titulek "CPU Profiler"), výchozí velikostí PROFILER_WIN_W x
 * PROFILER_WIN_H a minimem PROFILER_WIN_MIN_W x PROFILER_WIN_MIN_H. Lišta
 * záložek je ui_tabs_bar() (ID "profiler_tabs"); kreslí se a jádro se
 * dotazuje jen zvolená záložka (dbg_profiler_render(),
 * dbg_profiler_pc_render(), dbg_coverage_render()), která vyplní zbytek
 * okna.
 *
 * Volá se každý snímek, i se zavřeným oknem. První volání za běh programu
 * uplatní hodnotu show_window načtenou z INI: je-li 1, okno otevře
 * (nastaví @p *p_open), jinak @p *p_open nemění (okno nikdy nezavře).
 * Pak se stav otevření každý snímek, otevřeného i zavřeného okna, zapíše
 * do zálohy pro INI (klíč show_window sekce [PROFILER]), takže zavření
 * z nabídky, zkratkou nebo s oknem debuggeru se při konci uloží jako 0.
 *
 * @param p_open Příznak viditelnosti (zavření křížkem ho vynuluje); NULL = nic,
 *               false = okno se nekreslí (jen uplatnění z INI a záloha).
 * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render(); v aplikaci jen
 *      při debugger_is_initialized() != 0 (blok v main_window.cpp), aby
 *      debugger_init() hodnotu z INI už načetl (zápis před nastavením
 *      příznaku, čtení po jeho atomickém čtení).
 * @post Po prvním volání se hodnota z INI už znovu neuplatní.
 */
extern void profiler_window_render ( bool *p_open );


/**
 * @brief Registrace klíče show_window v cfgmodule sekce [PROFILER].
 *
 * Volá se z profiler_init() (C jádro) přes pomocný void* na st_CFGMODULE,
 * obdobně jako event_viewer_window_register_persistence(). Zaregistruje
 * cfgelement nad file-static cache (s_persisted_show_window), která drží
 * hodnotu načtenou z INI. Uplatní ji jednou první snímek
 * profiler_window_render() po inicializaci debuggeru; pak
 * g_gui->showProfilerWindow drží stav za běhu a sync zpět do cache
 * probíhá každý snímek v profiler_window_render() (levný zápis uint).
 *
 * @param cmod_void Cíl: st_CFGMODULE* sekce [PROFILER]. NULL = no-op.
 *
 * @pre g_cfgmain inicializovaný, sekce [PROFILER] vytvořená.
 */
extern void profiler_window_register_cfg ( void *cmod_void );


/**
 * @brief Otevře okno CPU Profiler, je-li v záloze pro INI show_window = 1.
 *
 * Aplikace ji nevolá: hodnotu z INI (načte ji ui_debugger_cfg_init() při
 * startu) uplatní první snímek profiler_window_render(). Dřív ji volalo
 * iface_init() hned po vzniku g_gui; zůstává pro testy, které tím
 * napodobují start, a pro volajícího, který chce okno otevřít podle
 * načtené hodnoty dřív než první kreslení. Jen otevírá:
 * g_gui->showProfilerWindow nikdy nenuluje.
 *
 * Bezpečné pro g_gui == NULL (= no-op, hodnota čeká v cache).
 * @pre Vlákno UI.
 */
extern void profiler_window_apply_persisted ( void );


/**
 * @brief [test] Vrátí uplatnění show_window z INI do stavu po startu programu.
 *
 * Další profiler_window_render() hodnotu z INI znovu uplatní; záloha se
 * vynuluje (jako před načtením INI).
 */
extern void profiler_window_test_reset_persisted ( void );


#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* PROFILER_WINDOW_H */
