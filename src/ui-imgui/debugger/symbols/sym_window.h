/**
 * @file   sym_window.h
 * @brief  Okno "Symbols": prohlížeč a editor databáze symbolů debuggeru (sym_db.h).
 *
 * Okno ukazuje všechny symboly databáze v tabulce (Own, Name, Address,
 * Bank, Source, Comment) se seznamem skupin podle zdroje, textovým filtrem
 * a výběrem řádků. Umí symbol přidat, přejmenovat, přesunout na jinou
 * adresu, okomentovat a smazat (symboly všech zdrojů, i importované),
 * načíst symboly ze souboru .noi, .map, .sym nebo .lbl, uložit symboly se
 * zdrojem LBL do souboru .lbl a nastavit výchozí soubor .lbl s automatickým
 * načtením a uložením.
 *
 * Viditelnost řídí g_gui->showSymbolsWindow.
 *
 * @par Vlákna
 * Jen UI vlákno; databázi symbolů čte a mění jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3), viz hlavička v breakpoints.h.
 */

#ifndef SYM_WINDOW_H
#define SYM_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif


/**
 * @brief Vykreslí okno Symbols.
 *
 * Volá se z hlavního okna každý snímek, když je g_gui->showSymbolsWindow
 * true. Může měnit databázi symbolů (přidání, úprava, smazání, načtení
 * souboru), zapisovat soubory .lbl a měnit nastavení výchozího souboru.
 *
 * @param p_open Příznak otevření okna (typicky &g_gui->showSymbolsWindow); křížek ho nastaví na false.
 *               NULL nebo false = nic se nekreslí.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
extern void sym_window_render ( bool *p_open );


/**
 * @brief Přepne viditelnost okna (g_gui->showSymbolsWindow).
 * @pre UI vlákno.
 */
extern void sym_window_show_hide ( void );


/**
 * @brief Otevře okno a požádá o posun na symbol s danou adresou.
 *
 * Použití: dvojklik v okně Activity na řádek, který se týká symbolu.
 * Okno v příštím snímku smaže textový filtr, vrátí skupinu zdrojů na All,
 * vybere symbol, který pro adresu vrací sym_db_lookup_by_addr(addr, 0)
 * (dosavadní výběr tím nahradí), a posune tabulku na první symbol s touto
 * adresou. Když symbol s adresou neexistuje, okno se jen otevře a filtr
 * se smaže; výběr se nemění.
 *
 * @param addr Adresa CPU (16 bitů).
 * @pre UI vlákno.
 */
extern void sym_window_focus_addr ( uint16_t addr );


#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* SYM_WINDOW_H */
