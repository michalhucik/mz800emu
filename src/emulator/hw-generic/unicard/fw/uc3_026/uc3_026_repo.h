/*
 * File:   uc3_026_repo.h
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
 * @file uc3_026_repo.h
 * @brief Firmware 0.26: repozitář karty (porty 50h až 53h), jednotky FDD, stav pro snapshot.
 *
 * Věrný přenos `emu_MZFREPO.c` vydané verze 0.26 (unicard-mk3b `0b8374c`,
 * tag `V0.26`, sestavení pro MZ-1500) nad modelem FatFs unicard_ff, včetně
 * chyb vydané verze. Stav je statický, jediný; volá se jen z emulačního vlákna.
 */

#ifndef UC3_026_REPO_H
#define UC3_026_REPO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <glib.h>
#include "unicard/unicard_fw.h"
#include "unicard/unicard_state.h"

    /**
     * @brief Zapnutí karty: svazek SD, stav po startu (main.c init_periferii, emu_MZFREPO_init).
     *
     * Nejdřív zavře, co bylo otevřené (uc3_026_repo_power_off()).
     * @pre Kořen SD nastavený (unicard_get_sd_root_dirpath()).
     */
    extern void uc3_026_repo_power_on ( void );

    /**
     * @brief Stav po zapnutí bez zápisu na SD (načítání snapshotu, uc3_026_repo_state_load()).
     *
     * Otevřený soubor a adresář se zahodí bez zápisu cache.
     */
    extern void uc3_026_repo_power_on_nowrite ( void );

    /**
     * @brief Vypnutí karty (odpojení): cache otevřeného souboru na SD, zavření, odpojení svazku.
     *
     * Odchylka od karty (tam se nezapsaná stránka ztratí): uživatel nemá
     * přijít o data. Jednotky v zařízeních emulátoru neřeší
     * (uc3_026_repo_units_release()).
     */
    extern void uc3_026_repo_power_off ( void );

    /**
     * @brief Reset MZ: firmware 0.26 repozitář neresetuje (emu_FS_reset volá jen emu_QD_init).
     *
     * Quick Disk se zavaděčem obnoví společná vrstva (unicard_reset()).
     */
    extern void uc3_026_repo_mz_reset ( void );

    /**
     * @brief Zápis na port karty s horním bajtem adresy (st_UNICARD_FW_DESC.write_ex).
     * @param addr Port 50h až 53h (bit 0: 0 = příkaz, 1 = data).
     * @param data Bajt.
     * @param addr_hi A8 až A15 (GDGSYNC čte EMU_high jen při zápisu na 50h).
     */
    extern void uc3_026_repo_write_ex ( en_UNICARD_FW_ADDR addr, uint8_t data, uint8_t addr_hi );

    /**
     * @brief Zápis na port karty bez horního bajtu adresy (horní bajt 00h).
     * @param addr Port.
     * @param data Bajt.
     */
    extern void uc3_026_repo_write ( en_UNICARD_FW_ADDR addr, uint8_t data );

    /**
     * @brief Čtení z portu karty (rychlá cesta čtení souboru jen na 51h, interrupt.c iordEMU).
     * @param addr Port.
     * @return Bajt.
     */
    extern uint8_t uc3_026_repo_read ( en_UNICARD_FW_ADDR addr );

    /**
     * @brief Zapnutí karty: jednotky podle cfg (main.c init_periferii: emu_FDC_Init, emu_QD_init, emu_RAMDISC_init).
     *
     * Mechanika FDD s `fdN.cfg` dostane obraz karty (řadič FDC emulátoru); bez
     * cfg zůstane uživateli. RAM disk podle `ramdisc.cfg` jako MZ-1R18 (zápis
     * jako karta 0.26), Quick Disk podle `qd.cfg` na MZ-700 do Quick Disku
     * emulátoru, na MZ-1500 do druhé mechaniky na 74h až 77h (vestavěná
     * mechanika zůstává uživateli). EMM a SASI emulátor nemá (odchylka).
     * @pre uc3_026_repo_power_on().
     */
    extern void uc3_026_repo_units_power_on ( void );

    /**
     * @brief Reset MZ (emu_FS_reset): Quick Disk karty znovu podle `qd.cfg`.
     */
    extern void uc3_026_repo_units_mz_reset ( void );

    /**
     * @brief Odpojení karty: mechaniky, Quick Disk a MZ-1R18 se vrátí uživateli.
     */
    extern void uc3_026_repo_units_release ( void );

    /**
     * @brief Zápis WR5 kanálu B do Quick Disku karty (st_UNICARD_FW_DESC.qd_wr5b, E9d).
     *
     * emu_QD.c `0b8374c` ř. 478-490: změna bitu 7 proti kopii registru karty;
     * zapnutí motoru zastaví odpočet výměny obrazu, vypnutí ho nastaví na
     * `CHANGE_TIME` s (snímky MZ za 1 s). MZ-700 mechanika emulátoru,
     * MZ-1500 druhá mechanika na 74h.
     * @param wr5 Zapsaná hodnota.
     */
    extern void uc3_026_repo_qd_wr5b ( uint8_t wr5 );

    /**
     * @brief Konec snímku (st_UNICARD_FW_DESC.frame, emu_QD_timeout): odpočet výměny obrazu Quick Disku karty.
     *
     * Po uplynutí odpočtu se se zapnutou volbou uživatele
     * (unicard_get_qd_auto_change()) otevře další strana obrazu (emu_QD_reopen).
     */
    extern void uc3_026_repo_frame ( void );

    /**
     * @brief Zápis na port karty mimo 50h až 53h (st_UNICARD_FW_DESC.port_write).
     *
     * Sestavení pro MZ-1500 má banku RAM disku na 0A9h (0E9h je tam PSG).
     * @param addr Celá adresa portu.
     * @param data Bajt.
     * @return UNICARD_FW_PORT_NO_DATA pro 0A9h na MZ-1500, jinak UNICARD_FW_PORT_NOT_MINE.
     */
    extern en_UNICARD_FW_PORT uc3_026_repo_port_write ( uint16_t addr, uint8_t data );

    /**
     * @brief Zapíše stav repozitáře a jednotek do bloku stavu modulu.
     *
     * Na konci jednotky: mechaniky FDC obsazené kartou, obraz Quick Disku,
     * RAM disk a stav SIO druhé mechaniky Quick Disk (unicard_host_qd_aux_state_put()).
     * @param out Výstup (připojuje).
     */
    extern void uc3_026_repo_state_save ( GByteArray *out );

    /**
     * @brief Obnoví stav repozitáře z bloku (po uc3_026_repo_power_on_nowrite()).
     *
     * MZ-700: cesta obrazu Quick Disku karty pro qdisk_open() (mechaniku
     * obnoví její snapshot). MZ-1500: obraz se znovu otevře ve druhé mechanice
     * a nastaví se SIO a hlava z bloku; bez obrazu je mechanika prázdná.
     * @param r Kurzor bloku.
     * @return 0 obnoveno, 1 obnoveno bez chybějícího souboru nebo adresáře, -1 chybný blok.
     */
    extern int uc3_026_repo_state_load ( st_UNICARD_STATE_R *r );

    /**
     * @brief Šel při posledním zapnutí karty otevřít kořen SD (main.c 0.26 `f_opendir(&Dir, "/")`)?
     *
     * Firmware podle toho odposlouchává zápisy na D2h, D3h, D4h a D7h.
     * @return 1 ano, 0 ne.
     */
    extern int uc3_026_repo_sd_ready ( void );

    /**
     * @brief Připíše stav RTC karty, když drží neplatný čas (registry kalendáře, od verze bloku 9).
     * @param out Výstup (připojuje).
     */
    extern void uc3_026_repo_rtc_state_save ( GByteArray *out );

    /**
     * @brief Obnoví stav RTC z bloku (po uc3_026_repo_state_load()).
     * @param r Kurzor bloku; NULL = blok bez stavu RTC (verze 8, 2.0.8): RTC drží
     *          platný čas jako posun proti hostiteli.
     */
    extern void uc3_026_repo_rtc_state_load ( st_UNICARD_STATE_R *r );


#ifdef __cplusplus
}
#endif

#endif /* UC3_026_REPO_H */
