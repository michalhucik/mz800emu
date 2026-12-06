/*
 * File:   uc3_037_srom.h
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
 * @file uc3_037_srom.h
 * @brief Zavaděč karty SROM firmwaru 0.37 (MZ-800): "ROM disk" na F8h/F9h a A8h/A9h.
 *
 * Přenos části `emu_RAMDISC.c` (unicard-mk3b `2feaff1`), která podává kód Z80
 * `SROM_code` (zavede MZF podle `/unicard/mzfloader.cfg`) nebo `SDERR_code`
 * (hlášení chyby SD). IPL ROM MZ-800 ho čte jako RAM disk z F8h/F9h, příkaz
 * monitoru `E` i z A8h/A9h. RAM disk karty (`ramdisc.cfg`) zastupuje RAM disk
 * MZ-1R18 emulátoru (rozhodnutí R4, unicard_host_ramdisk_peek()). Popis a
 * odkazy na zdroják: devdoc/unicard/firmware-moduly.md, oddíl "Zavaděč karty SROM".
 */

#ifndef UC3_037_SROM_H
#define UC3_037_SROM_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#include "unicard/unicard_fw.h"
#include "unicard/unicard_state.h"


    /**
     * @brief Zapnutí karty: stav zavaděče po zapnutí (main.c init_periferii).
     *
     * Chyba SD -> stav 2 (SDERR) a porty F8h, F9h, FAh i bez RAM disku. Jinak
     * stav 1 (SROM); je-li připojený MZ-1R18 a počet jedniček jeho bajtů 0 až 7
     * se rovná bajtu 8, stav 0 (obraz RAM disku má přednost). Stav se uloží
     * jako stav po resetu MZ a provede se inicializace jako po resetu (karta po
     * zapnutí MZ resetuje, `SHARP_reset_sync`), tedy bez volby boot_srom stav 0.
     * @param sd_ready 1 = SD v pořádku (uc3_037_repo_sd_ready()), 0 = chyba SD.
     * @pre Emu vlákno nebo inicializace.
     */
    extern void uc3_037_srom_power_on ( int sd_ready );

    /**
     * @brief Reset MZ (`emu_SROM_init`): stav po zapnutí, ukazatel na začátek, první 4 bajty kódu.
     *
     * Bez volby boot_srom platné do resetu (unicard_get_boot_srom_active(), E18)
     * stav 0: karta zavaděč nepodává.
     */
    extern void uc3_037_srom_mz_reset ( void );

    /**
     * @brief Nové připojení RAM disku karty (MOUNT 4, `emu_RAMDISC_init`): stav zavaděče jako firmware.
     *
     * Stav 1; je-li připojený MZ-1R18 s platným součtem bajtů 0 až 8, stav 0.
     * Stav po resetu MZ se nemění. Při chybě SD a bez volby boot_srom (E18) nic.
     */
    extern void uc3_037_srom_ramdisc_init ( void );

    /**
     * @brief Čtení A8h, A9h, F8h, F9h (interrupt.c iordA8, iordF8; emu_RAMDISC.c).
     * @param addr Celá adresa portu.
     * @param data Výstup: bajt (jen při UNICARD_FW_PORT_DATA).
     * @return UNICARD_FW_PORT_NOT_MINE (port karta nemá, obsluhuje ho RAM disk
     *         MZ-1R18, nebo A8h, A9h bez ROM disku ve stavu Unicard:
     *         unicard_get_boot_srom() = 0), UNICARD_FW_PORT_DATA,
     *         UNICARD_FW_PORT_NO_DATA (reset ukazatele).
     */
    extern en_UNICARD_FW_PORT uc3_037_srom_port_read ( uint16_t addr, uint8_t *data );

    /**
     * @brief Zápis FAh (do prvních 4 bajtů "ROM disku") a odposlech EAh, EBh (konec stavu SROM).
     * @param addr Celá adresa portu.
     * @param data Bajt.
     * @return UNICARD_FW_PORT_NO_DATA = zápis převzala karta, jinak UNICARD_FW_PORT_NOT_MINE.
     */
    extern en_UNICARD_FW_PORT uc3_037_srom_port_write ( uint16_t addr, uint8_t data );

    /**
     * @brief Stav zavaděče pro testy: 0 = vypnutý (RAM disk), 1 = SROM, 2 = SDERR.
     * @return `SROM_status`.
     */
    extern uint8_t uc3_037_srom_status ( void );

    /**
     * @brief Zapíše stav zavaděče (stav, stav po resetu, ukazatel, ROMDISC, chyba SD) do bloku stavu.
     * @param out Výstup.
     */
    extern void uc3_037_srom_state_save ( GByteArray *out );

    /**
     * @brief Načte stav zavaděče z bloku (uc3_037_srom_state_save()).
     * @param r Kurzor bloku.
     */
    extern void uc3_037_srom_state_load ( st_UNICARD_STATE_R *r );

    /** @brief Jméno zavaděče v hlavičce MZF uvnitř `mzfloader.mzq` firmwaru 0.37 (E18). */
#define UC3_037_SROM_LOADER_NAME "UC3SROM037"

    /**
     * @brief `SROM_code` jako MZF pro Quick Disk (E18): hlavička 128 B a kód 0A5h B.
     *
     * Jméno UC3_037_SROM_LOADER_NAME, typ 01h, velikost, adresa zavedení
     * a spuštění z hlavičky `SROM_code` (00A5h, 1200h, 1200h); tělo jsou
     * bajty kódu beze změny. IPL ho z Quick Disku zavede na 1200h stejně
     * jako `@RDLOAD` z RAM disku.
     * @param out Výstupní buffer.
     * @param out_size Velikost bufferu (aspoň 128 + 0A5h).
     * @return Délka MZF, 0 = malý buffer.
     */
    extern uint32_t uc3_037_srom_loader_mzf ( uint8_t *out, uint32_t out_size );


#ifdef __cplusplus
}
#endif

#endif /* UC3_037_SROM_H */
