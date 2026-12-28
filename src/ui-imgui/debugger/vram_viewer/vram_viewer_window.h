/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_window.h
 * @brief Okno VRAM Viewer (prohlížeč VRAM MZ-800) - vstupní body volané ze společných souborů UI.
 *
 * Funkce existují ve všech binárkách; mimo MZ-800 a v sestavě bez debuggeru mají prázdná těla.
 * Lepidlo (`vram_viewer_window.cpp`) jednou za snímek UI naplní snímek stavu stroje
 * (@ref st_VRAM_VIEW_SNAP) a předá ho tělu okna (`vram_viewer_view.cpp`). Stroj mění jen
 * vram_viewer_window_write_palette() (paleta a border), vram_viewer_window_write_planes() (roviny ze
 * souboru nebo z otevřeného obrázku) a vram_viewer_window_write_mode() (režim otevřeného obrázku).
 *
 * Viditelnost okna drží `g_gui->showVramViewerWindow`; neukládá se. Volby okna se ukládají do
 * INI sekce [VRAM_VIEWER_UI]; přepsání hodnot stroje (režim, scroll, roviny) se neukládá.
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#ifndef VRAM_VIEWER_WINDOW_H
#define VRAM_VIEWER_WINDOW_H

#include <stdbool.h>

#include "emulator/debugger/vram_view/vram_view.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Naplní snímek stavu stroje a nakreslí okno VRAM Viewer.
 *
 * Při zmrazení se snímek neplní. Při zavření okna (křížek, Esc) uvolní texturu a zmrazení zruší.
 *
 * @param p_open Příznak otevření (typicky `&g_gui->showVramViewerWindow`); nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui, `*p_open == true`.
 */
void vram_viewer_window_render(bool *p_open);

/**
 * @brief Otevře nebo zavře okno (zkratka Alt+Shift+K a položka nabídky); zavření = zavření křížkem.
 * @pre UI vlákno.
 */
void vram_viewer_window_toggle(void);

/**
 * @brief Zaregistruje modul konfigurace [VRAM_VIEWER_UI] s volbami okna; opakované volání nic nedělá.
 * @pre g_cfgmain existuje; UI vlákno.
 */
void imgui_vram_viewer_window_cfg_init(void);

/** @brief Barevné registry GDG ve stroji. */
typedef struct st_VRAM_VIEWER_REGS {
    st_VRAM_SIM_PALETTE palette; /**< PLT0 až PLT3 a PALGRP */
    uint8_t border;              /**< border, barva IGRB 0..15 */
    uint8_t dmd;                 /**< režim DMD 0..15 */
} st_VRAM_VIEWER_REGS;

/** @brief Výsledek zápisu do stroje. */
typedef enum en_VRAM_VIEWER_WRITE {
    VRAM_VIEWER_WRITE_OK = 0,       /**< zapsáno (nebo nebylo co) */
    VRAM_VIEWER_WRITE_FAILED,       /**< obecné selhání (fronta plná, časový limit, chyba obsluhy); část zápisů mohla projít */
    VRAM_VIEWER_WRITE_HISTORY_PAST, /**< stroj je v minulosti historie kroku zpět, nic se neodeslalo */
    VRAM_VIEWER_WRITE_REPLAY_PAUSE  /**< záznam vstupů odmítl zápis v pauze mezi hranicemi snímků */
} en_VRAM_VIEWER_WRITE;

/**
 * @brief Přečte barevné registry přímo ze stroje, i když je pohled zmrazený.
 * @param[out] regs Registry; nesmí být NULL.
 * @pre UI vlákno, sestava MZ-800 s debuggerem.
 */
void vram_viewer_window_read_regs(st_VRAM_VIEWER_REGS *regs);

/**
 * @brief Zapíše paletu a border do stroje přes porty 0F0h a 06CFh, jako by je zapsal program.
 *
 * Zapíše jen hodnoty, které se od registrů stroje v okamžiku volání liší
 * (vram_view_palette_diff()). Pořadí je PLT0, PLT3, PLT1, PLT2: v DMD 07h stroje přepíše zápis
 * PLT0 i PLT1 a zápis PLT3 i PLT2, takže položky, které pohled používá, skončí správně. Zápisy nejsou jeden celek; za běhu může program mezi nimi kreslit.
 * Po zápisu se vyžádá překreslení obrazu stroje (v pauze se jinak nezmění).
 *
 * @param pal    Paleta pohledu, NULL = paletu nezapisovat.
 * @param dmd    Grafický režim pohledu 0..7 (určuje použité položky).
 * @param border Border 0..15, záporné = nezapisovat.
 * @return Výsledek; při chybě se další zápisy neodešlou.
 * @pre UI vlákno, bez device_state_lock(). Čeká na vlákno emulace.
 */
en_VRAM_VIEWER_WRITE vram_viewer_window_write_palette(const st_VRAM_SIM_PALETTE *pal, int dmd, int border);

/** @brief Otevře okno Events (nebo ho přenese dopředu), kde jsou zápisy do registrů po řádcích rastru. */
void vram_viewer_window_show_events(void);

/**
 * @brief Přepne režim zobrazení stroje zápisem na port 0CEh, jako by ho zapsal program.
 *
 * Shodný režim se nezapisuje. Po zápisu se vyžádá překreslení obrazu stroje.
 *
 * @param dmd Režim DMD 0..15.
 * @return Výsledek; VRAM_VIEWER_WRITE_FAILED i tehdy, když stroj režim po zápisu nemá.
 * @pre UI vlákno, bez device_state_lock(). Čeká na vlákno emulace.
 */
en_VRAM_VIEWER_WRITE vram_viewer_window_write_mode(int dmd);

/** @brief Je ve stroji právě osazené rozšíření VRAM (i když je pohled zmrazený)? */
bool vram_viewer_window_live_exvram(void);

/**
 * @brief Zapíše celé roviny do VRAM stroje jedním příkazem (vše, nebo nic) a vyžádá překreslení obrazu.
 *
 * Zápis jde přímo do rovin, mimo registr WF.
 *
 * @param first První rovina 0..3.
 * @param count Počet po sobě jdoucích rovin; `first + count <= 4`.
 * @param data  `count * 8192` bajtů, roviny za sebou; nesmí být NULL.
 * @return Výsledek; při jiném než VRAM_VIEWER_WRITE_OK je VRAM beze změny.
 * @pre UI vlákno, bez device_state_lock(). Čeká na vlákno emulace.
 */
en_VRAM_VIEWER_WRITE vram_viewer_window_write_planes(int first, int count, const uint8_t *data);

#ifdef MZTEST_HEADLESS
/** @brief [test] Zápis skončí tímto výsledkem a nic neodešle; VRAM_VIEWER_WRITE_OK = skutečný zápis. */
void vram_viewer_window_test_write_result(en_VRAM_VIEWER_WRITE res);
#endif

#ifdef __cplusplus
}
#endif

#endif /* VRAM_VIEWER_WINDOW_H */
