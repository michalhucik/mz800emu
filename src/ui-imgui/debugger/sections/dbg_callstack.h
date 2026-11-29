/**
 * @file   dbg_callstack.h
 * @brief  Obsah okna Callstack (experimental): stínový zásobník volání jádra jako tabulka rámců.
 *
 * Okno (callstack_window.cpp, `###callstack_window`) otevře rám s nabídkovou
 * lištou a obsah kreslí dbg_callstack_render(): nabídka View (sloupce Frame
 * a Pxclk), nástrojová lišta (Record, štítky Interrupts a Synthetic,
 * nápověda, vpravo Divergences s počtem a Reset), tabulka rámců (nejmladší
 * nahoře; sloupce #, Return, Call, Target, Symbol, Kind, Frame, Line, Px,
 * Pxclk, Cycles In) a stavový řádek (stav záznamu, hloubka a čítače).
 *
 * Řádky: klik vybere rámec a skočí v hlavním disassembleru na adresu
 * volání, Shift+klik na cíl, dvojklik otevře Disassembly #2 na adrese
 * volání; pravý klik otevře nabídku (skoky, záložky, breakpointy, kopie
 * adres).
 *
 * Data se obnovují při taktu obnovy debuggeru přes DBGAPI_CMD_GET_CALLSTACK
 * (viz dbg_callstack.cpp); mezi tiky panel kreslí z vlastní kopie.
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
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
 */

#ifndef DBG_CALLSTACK_H
#define DBG_CALLSTACK_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "emulator/debugger/callstack.h"

/**
 * @brief Vykreslí obsah okna Callstack do právě otevřeného okna.
 *
 * Při taktu obnovy (g_dbg_ui.refresh.should_refresh) nejdřív obnoví kopii
 * zásobníku z jádra (synchronní příkaz s limitem 50 ms; při plné frontě
 * zůstane stará kopie). Pak kreslí nabídku View, lištu, tabulku nebo
 * prázdný stav, stavový řádek, dotaz před nulováním a dialog Divergences.
 *
 * Vedlejší efekty: příkazy dbgapi (zapnutí záznamu, nulování, breakpoint),
 * skoky do disassembleru, bookmarks_add(), schránka.
 *
 * @pre UI vlákno, uvnitř okna otevřeného s ImGuiWindowFlags_MenuBar
 *      (ui_window_begin()); obsah zabere celou zbylou plochu okna.
 */
void dbg_callstack_render(void);

/**
 * @brief Registruje sekci [CALLSTACK_PANEL] konfigurace (volby zobrazení okna).
 *
 * Klíče: `hide_irq` (štítek Interrupts vypnutý), `hide_synth` (štítek
 * Synthetic vypnutý). Zapnutí záznamu samo je v sekci [CALLSTACK] jádra.
 * Po registraci načte hodnoty z INI a uplatní je.
 *
 * @pre g_cfgmain je inicializovaný; volá se z debugger_init() na hlavním vlákně.
 * @post Idempotentní: další volání nic nedělá.
 */
void dbg_callstack_cfg_init(void);

/**
 * @brief [test] Vloží do panelu kopii zásobníku místo odpovědi jádra a vypne obnovu z jádra.
 *
 * @param entries     Rámce od nejstaršího po nejmladší; smí být NULL při count 0. Kopírují se.
 * @param count       Počet rámců (0 až CALLSTACK_MAX_DEPTH).
 * @param active      Stav záznamu (přepínač Record).
 * @param divergences Počet divergencí (tlačítko Divergences a stavový řádek); jako rozpis se uvede trampolína.
 * @post Panel kreslí z vložené kopie, dokud nezavoláš dbg_callstack_test_release().
 */
void dbg_callstack_test_inject(const st_CALLSTACK_ENTRY *entries, int count, bool active, uint32_t divergences);

/**
 * @brief [test] Vrátí panel do výchozího stavu (bez kopie, bez výběru, štítky zapnuté) a zapne obnovu z jádra.
 */
void dbg_callstack_test_release(void);

/**
 * @brief [test] Stav přepínače Record v panelu.
 * @return true = záznam běží.
 */
bool dbg_callstack_test_record_active(void);

/**
 * @brief [test] Zobrazuje panel daný druh rámců?
 * @param which 0 = Interrupts, 1 = Synthetic.
 * @return true = štítek je zapnutý.
 */
bool dbg_callstack_test_kind_shown(int which);

/**
 * @brief [test] Pozice vybraného rámce od vrcholu zásobníku.
 * @return 0 = nejmladší rámec; -1 = nic vybráno.
 */
int dbg_callstack_test_selected_depth(void);

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* DBG_CALLSTACK_H */
