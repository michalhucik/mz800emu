/**
 * @file   stack_regions_window.h
 * @brief  Okno Stack Regions: tabulka regionů zásobníku (jméno, meze, zaplnění, nejnižší SP, čítače, trend).
 *
 * Lišta s tlačítkem Add Region..., tabulka regionů (Name, Base, Limit,
 * SP %, Min, Push, Pop, Trend a ikonová tlačítka Edit, Reset Watermark,
 * Delete), prázdný stav s návodem. Klik na řádek vybere region pro Stack
 * Monitor (a otevře ho, je-li zavřený). Data, výběr a modály dává
 * sections/dbg_stack_panel.cpp. ID okna "###stack_regions_window",
 * viditelnost g_gui->showStackRegionsWindow (Debugger > Stack Regions,
 * Alt+Shift+S).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3), viz stack_regions_window.cpp.
 */

#ifndef STACK_REGIONS_WINDOW_H
#define STACK_REGIONS_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>

/** @brief Výchozí šířka okna Stack Regions (logické px; posudek: 900 x 380 pro jeden řádek). */
#define STACK_REGIONS_WIN_W 900.0f
/** @brief Výchozí výška okna Stack Regions (logické px). */
#define STACK_REGIONS_WIN_H 380.0f
/** @brief Nejmenší šířka okna Stack Regions (logické px). */
#define STACK_REGIONS_WIN_MIN_W 600.0f
/** @brief Nejmenší výška okna Stack Regions (logické px). */
#define STACK_REGIONS_WIN_MIN_H 220.0f

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vykreslí okno Stack Regions, je-li otevřené.
 *
 * Spustí takt obnovy debuggeru (dbg_disassembled_frame_init()), obnoví
 * regiony a historii (dbg_stack_panel_frame_refresh()) a vyřídí žádost
 * o přenesení do popředí.
 *
 * @param p_open Viditelnost (&g_gui->showStackRegionsWindow). NULL nebo false = nic.
 * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
 * @note [test] Značky ui_test_mark(): "regions.add", "regions.row0" až "regions.row7" (řádky), "regions.edit0" až
 *       "regions.edit7", "regions.reset0" až "regions.reset7", "regions.delete0" až "regions.delete7", "regions.empty_action".
 */
void stack_regions_window_render(bool *p_open);

/**
 * @brief Požádá, aby se okno Stack Regions v příštím snímku přeneslo do popředí (i okno systému).
 * @pre UI vlákno.
 */
void stack_regions_window_request_focus(void);

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* STACK_REGIONS_WINDOW_H */
