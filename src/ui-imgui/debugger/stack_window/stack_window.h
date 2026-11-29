/**
 * @file   stack_window.h
 * @brief  Okno Stack Monitor: paměť kolem SP, výběr regionu zásobníku a sekce SP history.
 *
 * Obal okna (ui_window_begin(), ID "###stack_window"); obsah kreslí
 * dbg_stack_panel_render() ze sections/dbg_stack_panel.cpp. Viditelnost
 * drží g_gui->showStackWindow (Debugger > Stack Monitor, Alt+S).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3), viz stack_window.cpp.
 */

#ifndef STACK_WINDOW_H
#define STACK_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>

/** @brief Výchozí šířka okna Stack Monitor (logické px). */
#define STACK_WIN_W 720.0f
/** @brief Výchozí výška okna Stack Monitor (logické px). */
#define STACK_WIN_H 760.0f
/** @brief Nejmenší šířka okna Stack Monitor (logické px). */
#define STACK_WIN_MIN_W 440.0f
/** @brief Nejmenší výška okna Stack Monitor (logické px). */
#define STACK_WIN_MIN_H 400.0f

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vykreslí okno Stack Monitor, je-li otevřené.
 *
 * Před otevřením okna spustí takt obnovy debuggeru
 * (dbg_disassembled_frame_init()), aby okno obnovovalo data i bez hlavního
 * okna Debugger, a vyřídí žádost o přenesení do popředí
 * (stack_window_request_focus()).
 *
 * @param p_open Viditelnost (&g_gui->showStackWindow); křížek v titulku ji vynuluje. NULL nebo false = nic.
 * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
 */
void stack_window_render(bool *p_open);

/**
 * @brief Požádá, aby se okno Stack Monitor v příštím snímku přeneslo do popředí (i okno systému).
 *
 * Volá ho jiné okno zásobníku (nabídka View okna Stack History).
 * Opakované volání v jednom snímku = jedna žádost.
 *
 * @pre UI vlákno.
 */
void stack_window_request_focus(void);

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* STACK_WINDOW_H */
