/**
 * @file   dbg_profiler.h
 * @brief  Záložka "Functions" okna CPU Profiler (profiler funkcí přes stínový zásobník volání).
 *
 * Volá ji profiler_window.cpp pod lištou záložek.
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

#ifndef DBG_PROFILER_H
#define DBG_PROFILER_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif


/**
 * @brief Vykreslí obsah záložky Functions okna CPU Profiler.
 *
 * Volá se uvnitř otevřeného okna (pod lištou záložek); funkce okno
 * nevytváří. Obsah vyplní zbytek okna:
 *
 *   - lišta: hlavní tlačítko Start / Stop, filtr podle jména nebo adresy
 *     s počtem "zobrazeno / celkem", štítky druhů vstupu CALL, RST, IRQ,
 *     NMI, nápověda; vpravo Export... (viditelné řádky do CSV) a Reset
 *     (s dotazem, když jsou data);
 *   - tabulka 11 sloupců (Function, Address, Kind, Calls, Excl %, proužek
 *     podílu, Excl, Incl, Avg, Min, Max) s řazením podle prvního klíče,
 *     nebo prázdný stav;
 *   - stavový řádek: kontrolka a stav profileru, vpravo Total cycles,
 *     Calls, IRQ, Unmatched, Buckets.
 *
 * Obnova: každých 250 ms přes DBGAPI_CMD_GET_PROFILER (dbg_ui_profiler_get());
 * mezi obnovami se kreslí poslední kopie. Seznam viditelných řádků se
 * sestavuje jen při změně dat, filtru, štítků, řazení nebo databáze symbolů.
 *
 * @pre UI vlákno, uvnitř okna.
 */
void dbg_profiler_render ( void );


struct st_PROF_ENTRY;

/**
 * @brief [test] Vloží do záložky Functions agregát místo odpovědi jádra a vypne obnovu z jádra.
 *
 * Součty stavového řádku se dopočtou z řádků (Total cycles = součet Excl,
 * Calls = součet volání, IRQ = volání přerušení a NMI).
 *
 * @param entries Řádky agregátu (kopírují se); NULL = žádné.
 * @param count   Počet řádků.
 * @param active  Stav profileru (true = běží).
 * @post Do dbg_profiler_test_release() se jádro nedotazuje.
 */
void dbg_profiler_test_inject ( const struct st_PROF_ENTRY *entries, int count, bool active );

/**
 * @brief [test] Nastaví text filtru záložky Functions.
 * @param text Text (UTF-8); NULL = prázdný.
 */
void dbg_profiler_test_set_filter ( const char *text );

/**
 * @brief [test] Nastaví stav profileru, který záložka ukazuje (bez příkazu jádru).
 * @param active true = běží.
 */
void dbg_profiler_test_set_active ( bool active );

/**
 * @brief [test] Počet viditelných řádků (po filtru a štítcích) při posledním sestavení seznamu.
 * @return Počet řádků.
 */
int dbg_profiler_test_view_count ( void );

/**
 * @brief [test] Cílová adresa viditelného řádku v pořadí tabulky.
 * @param index Pozice v tabulce od 0.
 * @return Adresa, nebo -1 mimo rozsah.
 */
int dbg_profiler_test_view_addr ( int index );

/**
 * @brief [test] Kolikrát se seznam viditelných řádků sestavil (filtr, štítky, řazení).
 * @return Počet sestavení od dbg_profiler_test_release().
 */
unsigned dbg_profiler_test_view_rebuilds ( void );

/**
 * @brief [test] Je štítek druhu vstupu zapnutý?
 * @param chip 0 = CALL, 1 = RST, 2 = IRQ, 3 = NMI.
 * @return true = řádky toho druhu se ukazují.
 */
bool dbg_profiler_test_kind_shown ( int chip );

/**
 * @brief [test] Vrátí záložku Functions do výchozího stavu (prázdná data, obnova z jádra).
 */
void dbg_profiler_test_release ( void );


#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* DBG_PROFILER_H */
