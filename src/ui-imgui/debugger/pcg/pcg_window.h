/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file pcg_window.h
 * @brief Okno PCG Editor (prohlížeč znaků PCG MZ-1500) - vstupní body volané ze společných souborů UI.
 *
 * Funkce existují ve všech binárkách; mimo MZ-1500 (a v sestavě bez debuggeru) mají
 * prázdná těla. Na MZ-1500 lepidlo (`pcg_window.cpp`) jednou za snímek UI naplní snímek
 * stavu stroje a předá ho tělu okna (`pcg_view_ui.cpp`).
 *
 * Viditelnost okna drží `g_gui->showPcgEditorWindow`; neukládá se. Volby okna se ukládají
 * do INI sekce [PCG_EDITOR_UI] (imgui_pcg_window_cfg_init()).
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#ifndef PCG_WINDOW_H
#define PCG_WINDOW_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Nakreslí okno PCG Editor; mimo MZ-1500 nic nedělá.
 *
 * Při zavření okna (křížek, Esc) uvolní texturu archu.
 *
 * @param p_open Příznak otevření (typicky `&g_gui->showPcgEditorWindow`); nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui, *p_open == true.
 */
void pcg_window_render(bool *p_open);

/**
 * @brief Otevře okno, vybere znak, zajistí jeho viditelnost v archu a při příštím kreslení
 *        přenese okno do popředí s fokusem; mimo MZ-1500 nic nedělá.
 * @param code Kód znaku 0 až 1023 (větší se ořízne).
 * @post Na MZ-1500 `g_gui->showPcgEditorWindow == true`.
 */
void pcg_window_focus_char(unsigned code);

/**
 * @brief Zaregistruje modul konfigurace [PCG_EDITOR_UI] s volbami okna; mimo MZ-1500 nic nedělá.
 *
 * Volá se jednou při startu UI (i v bezhlavém režimu, aby uložení INI sekci nepřepsalo).
 * Opakované volání nic nedělá.
 *
 * @pre g_cfgmain existuje; UI vlákno.
 */
void imgui_pcg_window_cfg_init(void);

#ifdef __cplusplus
}
#endif

#endif /* PCG_WINDOW_H */
