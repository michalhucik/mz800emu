/*
 * File:   uc1_rev60_repo.h
 * Author: Michal Hucik <hucik@ordoz.com>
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

/**
 * @file uc1_rev60_repo.h
 * @brief Automat příkazů repozitáře firmwaru uc1 (rev.60) (vnitřní rozhraní modulu).
 *
 * Volá jen popisovač modulu (uc1_rev60.c). Stav repozitáře je statický
 * v uc1_rev60_repo.c; vlákna: jen emulátorové vlákno.
 */

#ifndef UC1_REV60_REPO_H
#define UC1_REV60_REPO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "unicard/unicard_fw.h"
#include "unicard/unicard_state.h"

    /**
     * @brief Stav repozitáře po zapnutí karty (cmdRESET, CWD = kořen SD).
     *
     * U odpojené karty jen nastaví stav, pracovní adresář nemění.
     * @return EXIT_SUCCESS, nebo EXIT_FAILURE, když kořen SD nejde nastavit.
     */
    extern int uc1_rev60_repo_init ( void );

    /**
     * @brief Zavře otevřený soubor a adresář.
     */
    extern void uc1_rev60_repo_exit ( void );

    /**
     * @brief Reset stroje: totéž co příkaz cmdRESET.
     */
    extern void uc1_rev60_repo_reset ( void );

    /**
     * @brief Zápis Z80 na port karty.
     * @param addr Příkazový nebo datový port.
     * @param data Bajt.
     */
    extern void uc1_rev60_repo_write_byte ( en_UNICARD_FW_ADDR addr, uint8_t data );

    /**
     * @brief Čtení Z80 z portu karty.
     * @param addr Příkazový (stav) nebo datový port.
     * @return Bajt.
     */
    extern uint8_t uc1_rev60_repo_read_byte ( en_UNICARD_FW_ADDR addr );


    /**
     * @brief Posun hodin karty proti hodinám hostitele (RTCSETD, RTCSETT).
     * @return Sekundy modulo 2^32; 0 = hodiny karty ukazují čas hostitele.
     */
    extern uint32_t uc1_rev60_repo_rtc_offset ( void );

    /**
     * @brief Nastaví posun hodin karty (obnova ze snapshotu).
     * @param offset_s Sekundy modulo 2^32.
     */
    extern void uc1_rev60_repo_set_rtc_offset ( uint32_t offset_s );

    /**
     * @brief Zapíše stav repozitáře do bloku stavu modulu.
     *
     * Rozpracovaný příkaz a fáze, převod SharpASCII, stav, buffery parametrů
     * a výstupu (ukazatele jako posuny), formát parametrů, otevřený soubor
     * (cesta, pozice, konec souboru), režim, otevřený adresář (cesta, pozice
     * výpisu), režim výpisu. Pracovní adresář je společný (g_unicard.work_dir,
     * snapshot ho nese zvlášť).
     * @param out Výstup.
     */
    extern void uc1_rev60_repo_state_save ( GByteArray *out );

    /**
     * @brief Načte stav repozitáře z bloku (uc1_rev60_repo_state_save()).
     *
     * Soubor znovu otevře bez zkrácení, adresář otevře a dojde na uloženou
     * pozici stejnými čteními (aliasy 8.3 a syntetické položky vzniknou znovu).
     * @param r Kurzor bloku.
     * @return 0 obnoveno; 1 obnoveno, ale soubor nebo adresář na hostiteli chybí;
     *         -1 poškozený blok.
     * @pre uc1_rev60_repo_power_on_nowrite().
     */
    extern int uc1_rev60_repo_state_load ( st_UNICARD_STATE_R *r );

    /**
     * @brief Stav repozitáře po zapnutí karty (zavře soubor a adresář, příkaz RESET, CWD "/").
     *
     * Na SD nic nezapisuje (kromě bufferu stdio souboru, který program už zapsal).
     */
    extern void uc1_rev60_repo_power_on_nowrite ( void );


#ifdef __cplusplus
}
#endif

#endif /* UC1_REV60_REPO_H */
