/**
 * @file   bpt_edit_panel.h
 * @brief  Editor breakpointu a skupiny breakpointů: samostatné nemodální okno `###bpt_edit_panel`.
 *
 * Jedna instance: okno ukazuje jednu položku. Otevření jiné položky při
 * neuložených změnách se zeptá ("Discard changes?"); otevření téže položky
 * okno jen vynese do popředí. Stav drží g_bpt_ui.edit_panel (bpt_state.h).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef BPT_EDIT_PANEL_H
#define BPT_EDIT_PANEL_H

#include <stdint.h>
#include <stdbool.h>
#include "bpt_state.h"


#ifdef __cplusplus
extern "C" {
#endif


/**
 * @brief Vykreslí okno editoru, je-li otevřené (g_bpt_ui.edit_panel.visible).
 *
 * Volá se každý snímek z imgui_breakpoints_window() nezávisle na tom, zda
 * je otevřené okno Breakpoints.
 *
 * @pre UI vlákno, uvnitř snímku ImGui, mimo jiné okno; bpt_state_init() už proběhla.
 * @post Stisk OK může zapsat do jádra jedním synchronním příkazem dbgapi (blokuje do vyřízení).
 */
void bpt_edit_panel_render(void);


/**
 * @brief Otevře editor pro breakpoint nebo skupinu.
 *
 * Je-li táž položka už otevřená, okno se jen vynese do popředí a pracovní
 * kopie se nemění. Má-li editor neuložené změny jiné položky, otevře se
 * dotaz "Discard changes?" a položka se otevře až po potvrzení.
 *
 * @param type Skupina, nebo breakpoint.
 * @param id   ID položky; -1 = nová položka s výchozími hodnotami.
 * @pre UI vlákno; bpt_state_init() už proběhla.
 */
void bpt_edit_panel_open(BptItemType type, int id);


/**
 * @brief Zavře editor; při neuložených změnách se nejdřív zeptá ("Discard and close?").
 * @pre UI vlákno.
 * @post Bez neuložených změn je okno zavřené; jinak zůstává otevřené s dotazem.
 */
void bpt_edit_panel_close(void);


/**
 * @brief Otevře editor nového breakpointu typu IORQ_R nebo IORQ_W s předvyplněným portem.
 *
 * Používají okna I/O Ports a Bus Map. Port nad 0xFF přepne šířku portu na
 * 16 bitů. Má-li editor neuložené změny, otevře se dotaz "Discard
 * changes?" a předvyplněný breakpoint se otevře po potvrzení.
 *
 * @param port_addr Adresa portu.
 * @param is_write  true = IORQ_W, false = IORQ_R.
 * @pre UI vlákno; bpt_state_init() už proběhla.
 */
void bpt_edit_panel_open_new_iorq(uint16_t port_addr, bool is_write);


/**
 * @brief Otevře editor nového breakpointu typu MEM_R nebo MEM_W s předvyplněnou adresou.
 *
 * Používá okno I/O Ports u portů mapovaných do paměti. Režim porovnání je
 * Single; konec rozsahu je předvyplněný stejnou adresou. Neuložené změny
 * řeší stejně jako bpt_edit_panel_open_new_iorq().
 *
 * @param mem_addr Adresa.
 * @param is_write true = MEM_W, false = MEM_R.
 * @pre UI vlákno; bpt_state_init() už proběhla.
 */
void bpt_edit_panel_open_new_mem(uint16_t mem_addr, bool is_write);


#ifdef __cplusplus
}
#endif

#endif /* BPT_EDIT_PANEL_H */
