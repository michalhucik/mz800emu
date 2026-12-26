/*
 * File:   uc3_037_repo.h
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
 * @file uc3_037_repo.h
 * @brief Firmware 0.37: repozitář karty (porty 50h až 53h), přenos `emu_MZFREPO.c` ze `2feaff1`.
 *
 * Vlákna: jen emulátorové vlákno.
 */

#ifndef UC3_037_REPO_H
#define UC3_037_REPO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#include "unicard/unicard_fw.h"
#include "unicard/unicard_state.h"
#include "unicard/unicard_ff.h"

    /**
     * @brief Zapnutí karty: svazek SD (a jeho stav pro uc3_037_repo_sd_ready()), síť, repozitář (main.c init_periferii, emu_MZFREPO_init).
     *
     * Zavře, co zůstalo otevřené z dřívějšího připojení (bez zápisu).
     * @pre Kořen SD je nastavený (unicard_get_sd_root_dirpath()).
     */
    extern void uc3_037_repo_power_on ( void );

    /**
     * @brief Byla SD při posledním zapnutí karty v pořádku?
     *
     * Jako firmware (`main.c:695-697`): svazek se připojil a "/" šel otevřít.
     * Jinak karta hlásí chybu SD (zavaděč SDERR, uc3_037_srom.h).
     * @return 1 ano, 0 chyba SD (nebo karta ještě nebyla zapnutá).
     */
    extern int uc3_037_repo_sd_ready ( void );

    /**
     * @brief Jde soubor na SD karty otevřít pro čtení? (`f_open` s FA_READ a hned `f_close`)
     * @param path Cesta na kartě (FatFs, např. "/unicard/fd0disabled.cfg").
     * @return 1 ano, 0 ne.
     * @pre Karta zapnutá (uc3_037_repo_power_on()).
     */
    extern int uc3_037_repo_sd_file_opens ( const char *path );

    /**
     * @brief Odpojení karty (i ukončení emulátoru): cache otevřeného souboru se zapíše a soubor zavře.
     *
     * Vědomá odchylka od vypnutí skutečné karty (tam se nezapsaná stránka
     * ztratí). Rozpracovaná kopie COPY se zavře a zůstane na SD nedokončená.
     * Smí se volat opakovaně.
     */
    extern void uc3_037_repo_power_off ( void );

    /**
     * @brief Stav po zapnutí karty bez zápisu na SD (načtení snapshotu bez bloku nebo s chybou).
     *
     * Otevřené soubory a adresáře zavře bez zápisu (uc3_037_repo_state_drop()),
     * pak jako uc3_037_repo_power_on() připojí svazek a nastaví stav po zapnutí.
     * Posun hodin karty (RTCSET) se nemění.
     */
    extern void uc3_037_repo_power_on_nowrite ( void );

    /**
     * @brief Připojení jednotek podle cfg při zapnutí karty (emu_FDC_Init, emu_QD_init, emu_RAMDISC_init).
     *
     * `fd0.cfg` až `fd3.cfg`: obraz do mechaniky řadiče spravovaného kartou
     * (mechanika bez cfg zůstane uživateli); `qd.cfg`: Quick Disk karty, jinak
     * Quick Disk uživatele; `ramdisc.cfg`: MZ-1R18 s obrazem karty, jinak
     * MZ-1R18 uživatele. EMM a SASI emulátor nemá.
     * @pre uc3_037_repo_power_on() (svazek připojený).
     */
    extern void uc3_037_repo_units_power_on ( void );

    /**
     * @brief Reset MZ (emu_FS_reset): změny RAM disku karty hned na SD, Quick Disk karty znovu podle `qd.cfg`.
     */
    extern void uc3_037_repo_units_mz_reset ( void );

    /**
     * @brief Odpojení karty: zařízení emulátoru obsazená kartou se vrátí nastavení uživatele.
     *
     * Mechaniky FDC dostanou obraz z INI (nebo zůstanou prázdné), Quick Disk se
     * vrátí na MZ-1F11 podle nastavení, MZ-1R18 podle nastavení (obraz karty se
     * předtím uloží). Při ukončení emulátoru zařízení už skončila a nic se
     * nevrací (INI drží nastavení uživatele).
     */
    extern void uc3_037_repo_units_release ( void );

    /**
     * @brief Zápis WR5 kanálu B do Quick Disku karty (st_UNICARD_FW_DESC.qd_wr5b, E9d).
     *
     * emu_QD.c `2feaff1` ř. 478-490: změna bitu 7 proti kopii registru karty;
     * zapnutí motoru zastaví odpočet výměny obrazu, vypnutí ho nastaví na
     * `CHANGE_TIME` s (snímky MZ za 1 s).
     * @param wr5 Zapsaná hodnota.
     */
    extern void uc3_037_repo_qd_wr5b ( uint8_t wr5 );

    /**
     * @brief Konec snímku (st_UNICARD_FW_DESC.frame): odpočet výměny obrazu Quick Disku karty (emu_QD_timeout) a časovače sítě.
     *
     * Po uplynutí odpočtu se se zapnutou volbou uživatele
     * (unicard_get_qd_auto_change()) otevře další strana obrazu (emu_QD_reopen).
     * Síť se dorovná na emulovaný čas (uc3_037_net_frame()).
     */
    extern void uc3_037_repo_frame ( void );

    /**
     * @brief Hodiny karty nenastavené (emu_DNS.c ntp_rtc_unset: rok 2000)?
     *
     * Čte hodiny karty (čas hostitele a posun nastavený programem, RTCSET).
     * @return 1 = rok 2000, 0 = jiný rok (nebo čas nejde sestavit).
     */
    extern int uc3_037_repo_rtc_unset ( void );

    /**
     * @brief Nastaví hodiny karty (RTC_SetDate a RTC_SetTime z NTP, emu_DNS.c ntp_set_rtc).
     *
     * Jako RTCSET: emulátor hodiny karty nedrží, mění posun proti hodinám
     * hostitele (odchylka). Rozsah hodnot kontroluje volající.
     * @param y Rok. @param mo Měsíc 1 až 12. @param d Den. @param h Hodina. @param mi Minuta. @param s Sekunda.
     */
    extern void uc3_037_repo_rtc_set ( int y, int mo, int d, int h, int mi, int s );

    /**
     * @brief Zavře vše otevřené (soubor, adresář, COPY) bez zápisu a odpojí svazek.
     *
     * Neuložená stránka cache a rozpracovaná kopie se zahodí.
     * @post Nic není otevřené; svazek je odpojený.
     */
    extern void uc3_037_repo_state_drop ( void );

    /**
     * @brief Zapíše stav repozitáře do bloku stavu modulu.
     *
     * MZFrepo (i ukazatele jako posuny), cache REPODISK s neuloženou stránkou,
     * pracovní adresář svazku, otevřený soubor a adresář (cesta a pozice),
     * COPY, proud GETCONFIG, GDGSYNC, RKEY, SRAM3 (jen nenulová), adresa
     * OpenCPU, posun hodin, stav SD po zapnutí.
     * @param out Výstup.
     */
    extern void uc3_037_repo_state_save ( GByteArray *out );

    /**
     * @brief Načte stav repozitáře z bloku (uc3_037_repo_state_save()).
     * @param r Kurzor bloku.
     * @return 0 obnoveno; 1 obnoveno, ale soubor nebo adresář na hostiteli chybí
     *         (zůstal zavřený); -1 poškozený blok.
     * @pre uc3_037_repo_power_on_nowrite() (svazek připojený, nic otevřené).
     * @note Hodnoty mimo rozsah nastaví `r->err` (volající pak kartu vrátí do
     *       stavu po zapnutí): stav cloudu, délka kusu COPY nad COPY_CHUNK,
     *       poloha a délka obsahu GETCONFIG mimo REPODISK a běžící proud
     *       GETCONFIG bez platného ukazatele a počtu.
     */
    extern int uc3_037_repo_state_load ( st_UNICARD_STATE_R *r );

    /**
     * @brief Reset MZ (interrupt.c EXTI9_5_IRQHandler, main.c emu_FS_reset).
     *
     * Fronta RKEY se vyprázdní, stav NET se vynuluje; repozitář (soubor,
     * adresář, pracovní adresář, rozpracovaný příkaz, COPY) se nemění.
     */
    extern void uc3_037_repo_mz_reset ( void );

    /**
     * @brief Příkaz `KEY` shellu karty (USARTshell.c rkey_shell(), st_UNICARD_FW_DESC.rkey_shell).
     *
     * Na kartě frontu vzdálených kláves plní shell (sériová linka, telnet):
     * `KEY CLR` ji vyprázdní, `KEY hh ...` přidá kódy, dokud je ve frontě
     * místo (64 kódů, interrupt.h RKEY_N); kódy, které se nevejdou, se
     * nepřijmou. Program na MZ je čte příkazem RKEY 9Ch (zápis 9Ch na 50h,
     * čtení 51h; prázdná fronta = 00h), reset MZ frontu vyprázdní.
     * S `clear` a kódy zároveň se chová jako `KEY CLR` a hned za ním `KEY hh ...`.
     * @param clear 1 = nejdřív vyprázdnit frontu.
     * @param codes Kódy (smí být NULL při `count` 0).
     * @param count Počet kódů.
     * @param added Výstup (smí být NULL): kolik kódů fronta přijala.
     * @param capacity Výstup (smí být NULL): délka fronty (64).
     * @return Počet čekajících kódů po operaci (`queued` v odpovědi shellu).
     */
    extern unsigned uc3_037_repo_rkey_shell ( int clear, const uint8_t *codes, size_t count, size_t *added, unsigned *capacity );

    /**
     * @brief Zápis Z80 na port karty (interrupt.c iowrEMU + emu_MZFREPO_write).
     * @param addr Port 50h až 53h.
     * @param data Bajt.
     */
    extern void uc3_037_repo_write ( en_UNICARD_FW_ADDR addr, uint8_t data );

    /**
     * @brief Zápis Z80 na port karty i s A8-A15 (interrupt.c iowrEMU: EMU_high pro GDGSYNC).
     * @param addr Port 50h až 53h.
     * @param data Bajt.
     * @param addr_hi Horní bajt adresy portu.
     */
    extern void uc3_037_repo_write_ex ( en_UNICARD_FW_ADDR addr, uint8_t data, uint8_t addr_hi );

    /**
     * @brief Čtení Z80 z portu karty (interrupt.c iordEMU + emu_MZFREPO_read).
     * @param addr Port 50h až 53h.
     * @return Bajt.
     */
    extern uint8_t uc3_037_repo_read ( en_UNICARD_FW_ADDR addr );

    /**
     * @brief Soubor, do kterého cloud stahuje (`g_copy_out`: OPEN do `/unicard/cloud.tmp` i COPY).
     * @return Ukazatel na statický soubor repozitáře (platí po celou dobu běhu).
     */
    extern st_UNICARD_FF_FIL* uc3_037_repo_cloud_fil ( void );

#ifdef __cplusplus
}
#endif

#endif /* UC3_037_REPO_H */
