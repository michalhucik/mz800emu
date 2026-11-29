/**
 * @file   dbg_profiler_pc.h
 * @brief  Záložka "Per PC" okna CPU Profiler - profiler podle PC.
 *
 * Zobrazuje data profileru podle PC (emulator/debugger/profiler_pc.h):
 * pro každou adresu instrukce počet vykonání, T-stavy a WAIT. Data čte
 * přes dbgapi příkaz DBGAPI_CMD_PROFILER_PC (4x za sekundu), symboly
 * dohledává sama v UI vlákně (sym_db).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence: GPLv3
 */

#ifndef DBG_PROFILER_PC_H
#define DBG_PROFILER_PC_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vykreslí obsah záložky: lišta (Start / Stop, rozsah From a To, Export..., Reset), tabulka a stavový řádek.
 *
 * Obsah vyplní zbytek okna pod lištou záložek. Příkazy jdou přes
 * dbg_ui_profiler_pc(); Reset nad daty se zeptá.
 *
 * @pre Volat uvnitř okna CPU Profiler, UI vlákno.
 * @post Případně odeslané příkazy (start, stop, reset, export) jsou
 *       synchronně vyřízené emu vláknem nebo zahozené po timeoutu.
 */
void dbg_profiler_pc_render ( void );

/**
 * @brief [test] Počet řádků poslední kopie (po místním seřazení).
 * @return Počet řádků.
 */
int dbg_profiler_pc_test_row_count ( void );

/**
 * @brief [test] Adresa řádku v pořadí tabulky.
 * @param index Pozice od 0.
 * @return Adresa, nebo -1 mimo rozsah.
 */
int dbg_profiler_pc_test_row_addr ( int index );

struct st_PROFILER_PC_ROW;
struct st_PROFILER_PC_SUMMARY;

/**
 * @brief [test, prohlídka] Vloží do záložky řádky a souhrn místo odpovědi jádra a vypne obnovu z jádra.
 *
 * Řádky se zkopírují (nejvýš DBGAPI_PROFILER_PC_ROWS_MAX) a seřadí podle
 * řazení zvoleného v tabulce.
 *
 * @param rows    Řádky; NULL = žádné.
 * @param count   Počet řádků.
 * @param summary Souhrn (stav sběru, součty); NULL = nulový.
 * @post Do dbg_profiler_pc_test_release() se jádro nedotazuje (příkazy lišty jádru dál jdou).
 */
void dbg_profiler_pc_test_inject ( const struct st_PROFILER_PC_ROW *rows, int count, const struct st_PROFILER_PC_SUMMARY *summary );

/**
 * @brief [test] Vrátí záložku do výchozího stavu (bez dat, rozsah 0x0000 až 0xFFFF, řazení T-states, obnova z jádra).
 */
void dbg_profiler_pc_test_release ( void );

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* DBG_PROFILER_PC_H */
