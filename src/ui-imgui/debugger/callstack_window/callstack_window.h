/**
 * @file   callstack_window.h
 * @brief  Okno Callstack (experimental): rám okna kolem obsahu dbg_callstack_render().
 *
 * Rám okna nástroje (ui_window_begin()) se stálým ID `###callstack_window`,
 * nabídkovou lištou, výchozí a nejmenší velikostí a prvním umístěním podél
 * boků hlavního okna. Obsah (nabídka View, lišta, tabulka, stavový řádek)
 * kreslí dbg_callstack_render() ze sections/dbg_callstack.cpp.
 *
 * Viditelnost drží g_gui->showCallstackWindow.
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GPL-3.0-or-later, viz licence v callstack_window.cpp.
 */

#ifndef CALLSTACK_WINDOW_H
#define CALLSTACK_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Výchozí šířka okna Callstack v logických px. */
#define CALLSTACK_WIN_W 860.0f
/** @brief Výchozí výška okna Callstack v logických px. */
#define CALLSTACK_WIN_H 440.0f
/** @brief Nejmenší šířka okna Callstack v logických px. */
#define CALLSTACK_WIN_MIN_W 600.0f
/** @brief Nejmenší výška okna Callstack v logických px. */
#define CALLSTACK_WIN_MIN_H 260.0f

/**
 * @brief Vykreslí okno Callstack, je-li otevřené.
 *
 * Volá se z hlavního okna každý snímek. Před oknem zavolá
 * dbg_disassembled_frame_init(), aby takt obnovy debuggeru běžel i bez
 * hlavního okna Debugger. Křížek v titulku vynuluje *p_open.
 *
 * @param p_open Viditelnost okna (typicky &g_gui->showCallstackWindow); NULL nebo false = nic se nekreslí.
 * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
 */
extern void callstack_window_render(bool *p_open);

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* CALLSTACK_WINDOW_H */
