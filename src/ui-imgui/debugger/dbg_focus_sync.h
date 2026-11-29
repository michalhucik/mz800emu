/**
 * @file   dbg_focus_sync.h
 * @brief  Rozhodování o adrese focusu hlavního disassembleru na začátku snímku (bez ImGui a bez stavu emulátoru).
 *
 * Hlavní okno debuggeru na začátku každého snímku srovnává adresu focusu
 * disassembleru se stavem CPU: při prvním otevření, při přechodu z běhu do
 * pauzy, po resetu a po změně PC v pauze. Všechna tato srovnání nastaví
 * focus na PC. Táž pravidla používají okna Disassembly #2 až #5 (každé
 * s vlastním stavem, založeným dbg_focus_sync_start()); kroky provádí
 * společná dbg_disasm_view_cpu_sync(), u oken #N jen se zapnutým Follow PC.
 *
 * Skok z jiného okna (dbg_disasm_show_in_slot(0, addr)) nastaví focus hned
 * při volání. Když ale okno debuggeru v tu chvíli není vykreslené (zavřené
 * okno, první otevření), proběhne srovnání se stavem CPU až v příštím
 * snímku a adresu skoku přepíše adresou PC. Skok proto navíc podá žádost
 * (dbg_focus_sync_request()), kterou dbg_focus_sync_frame() vyřídí až po
 * všech srovnáních: adresa skoku má před nimi přednost.
 *
 * Modul nedrží žádný globální stav kromě toho, který dostane parametrem,
 * a nevolá ImGui; dá se zkoušet samostatně (tests/ui/test_dbg_focus_sync.cpp).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef DBG_FOCUS_SYNC_H
#define DBG_FOCUS_SYNC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Stav srovnávání focusu hlavního disassembleru mezi snímky.
 *
 * Invariant: `request_addr` má význam jen při `request_pending == true`.
 * Vynulovaná struktura je platný výchozí stav (žádná žádost, emulace
 * naposledy běžela, PC 0, žádný reset).
 */
typedef struct st_DBG_FOCUS_SYNC {
    bool was_paused;            /**< stav pauzy v minulém vykresleném snímku okna */
    unsigned last_reset_count;  /**< čítač resetů v minulém vykresleném snímku okna */
    uint16_t last_known_pc;     /**< PC v minulém vykresleném snímku okna */
    bool request_pending;       /**< čeká žádost o skok na adresu */
    uint16_t request_addr;      /**< adresa čekající žádosti */
} st_DBG_FOCUS_SYNC;

/** @brief Vstupy jednoho snímku hlavního okna debuggeru. */
typedef struct st_DBG_FOCUS_SYNC_IN {
    bool first_open;       /**< stav UI debuggeru se v tomto snímku teprve inicializuje (první otevření okna) */
    bool is_paused;        /**< emulace je pozastavená */
    unsigned reset_count;  /**< čítač resetů stroje */
    uint16_t pc;           /**< aktuální PC */
    bool pc_visible;       /**< PC leží mezi řádky, které disassembler naposledy vykreslil */
} st_DBG_FOCUS_SYNC_IN;

/**
 * @brief Co má okno v tomto snímku udělat; kroky se provádějí v pořadí členů.
 */
typedef struct st_DBG_FOCUS_SYNC_OUT {
    bool sync_from_cpu;     /**< nastavit focus na PC (debugger_ui_state_refresh_from_cpu()) */
    bool refresh;           /**< vyžádat okamžité obnovení dat (dbg_refresh_request()) */
    bool apply_request;     /**< nastavit focus na `request_addr` (po srovnání s CPU, má přednost) */
    uint16_t request_addr;  /**< adresa žádosti; platná jen při `apply_request` */
} st_DBG_FOCUS_SYNC_OUT;

/**
 * @brief Podá žádost o skok hlavního disassembleru na adresu.
 *
 * Žádost vyřídí nejbližší dbg_focus_sync_frame(). Novější žádost nahradí
 * starší, která ještě nebyla vyřízena.
 *
 * @param s    Stav; NULL = nic.
 * @param addr Cílová adresa.
 * @post `s->request_pending == true`, `s->request_addr == addr`.
 */
void dbg_focus_sync_request(st_DBG_FOCUS_SYNC *s, uint16_t addr);

/**
 * @brief Založí stav podle současného stavu CPU, aby první dbg_focus_sync_frame() nehlásil žádnou změnu.
 *
 * Pro okno, které se právě otevřelo a nemá skočit na PC (okna Disassembly
 * #2 až #5: první otevření ani dřívější pauza či reset nejsou změnou).
 *
 * @param s           Stav; NULL = nic.
 * @param is_paused   Emulace je pozastavená.
 * @param reset_count Čítač resetů stroje.
 * @param pc          Aktuální PC.
 * @post `was_paused`, `last_reset_count` a `last_known_pc` nesou zadané hodnoty; žádná žádost o skok nečeká.
 */
void dbg_focus_sync_start(st_DBG_FOCUS_SYNC *s, bool is_paused, unsigned reset_count, uint16_t pc);

/**
 * @brief Vyhodnotí jeden vykreslený snímek hlavního okna debuggeru.
 *
 * Pravidla (v tomto pořadí):
 * - první otevření: focus na PC;
 * - přechod z běhu do pauzy: focus na PC a obnovení dat;
 * - změna čítače resetů: focus na PC a obnovení dat;
 * - změna PC v pauze: obnovení dat, a když PC není mezi vykreslenými řádky, focus na PC;
 * - čekající žádost o skok: focus na adresu žádosti a obnovení dat, po všech předchozích krocích.
 *
 * @param s  Stav; nesmí být NULL.
 * @param in Vstupy snímku; nesmí být NULL.
 * @return Kroky, které má okno provést.
 * @pre Volá se jednou za každý snímek, ve kterém se hlavní okno debuggeru kreslí (ne při zavřeném okně).
 * @post Stav nese hodnoty tohoto snímku; žádost o skok je vyřízená (`request_pending == false`).
 */
st_DBG_FOCUS_SYNC_OUT dbg_focus_sync_frame(st_DBG_FOCUS_SYNC *s, const st_DBG_FOCUS_SYNC_IN *in);

#ifdef __cplusplus
}
#endif

#endif /* DBG_FOCUS_SYNC_H */
