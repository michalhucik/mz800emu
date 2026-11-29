/**
 * @file   stack_history_window.h
 * @brief  Okno Stack History: graf historie SP přes celé okno.
 *
 * Nabídka View (Stack Monitor), lišta s přepínači History (záznam historie
 * SP, táž volba jako ve Stack Monitoru) a Events (značky změn nad grafem),
 * řádky údajů (první a poslední SP, vybraný vzorek), graf přes zbytek okna
 * a stavový řádek se stavem záznamu, počtem vzorků a sklonem. Při vypnutém
 * záznamu prázdný stav s tlačítkem, které ho zapne. Graf a údaje dává
 * sections/dbg_stack_panel.cpp. ID okna "###stack_history_window",
 * viditelnost g_gui->showStackHistoryWindow (Debugger > Stack History,
 * Alt+Shift+H).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3), viz stack_history_window.cpp.
 */

#ifndef STACK_HISTORY_WINDOW_H
#define STACK_HISTORY_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>

/** @brief Výchozí šířka okna Stack History (logické px). */
#define STACK_HISTORY_WIN_W 760.0f
/** @brief Výchozí výška okna Stack History (logické px). */
#define STACK_HISTORY_WIN_H 420.0f
/** @brief Nejmenší šířka okna Stack History (logické px). */
#define STACK_HISTORY_WIN_MIN_W 480.0f
/** @brief Nejmenší výška okna Stack History (logické px). */
#define STACK_HISTORY_WIN_MIN_H 260.0f

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vykreslí okno Stack History, je-li otevřené.
 *
 * Spustí takt obnovy debuggeru (dbg_disassembled_frame_init()), obnoví
 * regiony a historii (dbg_stack_panel_frame_refresh()) a vyřídí žádost
 * o přenesení do popředí.
 *
 * @param p_open Viditelnost (&g_gui->showStackHistoryWindow). NULL nebo false = nic.
 * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
 * @note [test] Značky ui_test_mark(): "history.menu_view", "history.record", "history.events", "history.empty_action".
 */
void stack_history_window_render(bool *p_open);

/**
 * @brief Požádá, aby se okno Stack History v příštím snímku přeneslo do popředí (i okno systému).
 * @pre UI vlákno.
 */
void stack_history_window_request_focus(void);

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* STACK_HISTORY_WINDOW_H */
