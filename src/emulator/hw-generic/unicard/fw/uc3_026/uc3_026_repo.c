/*
 * File:   uc3_026_repo.c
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
 *
 * Přenos zdrojáku firmwaru Unicard mk3b 0.26 (repozitář unicard-mk3b, commit
 * 0b8374c, tag V0.26, soubory src/emu_MZFREPO.c, src/interrupt.c, src/utils.c,
 * src/emu_FDC.c, src/emu_TCP.c, src/emu_DNS.c, src/version.h, src/version.c;
 * Copyright (c) 2009 Michal Hucik, (c) 2012 Bohumil Novacek; GPL). Přepis do
 * emulátoru: etapa E9 plánu unicard-fw037.
 */

/**
 * @file uc3_026_repo.c
 * @brief Firmware 0.26: repozitář karty (kontrakt v uc3_026_repo.h).
 *
 * Věrný přenos `emu_MZFREPO.c` vydané 0.26 (`0b8374c`, sestavení `MZ1500`)
 * nad modelem FatFs unicard_ff: stejné proměnné (MZFrepo, REPODISK 2 x 4 KB,
 * fáze příkazu, ukazatel stavu), stejné funkce a pořadí kroků, včetně chyb
 * vydané verze, které opravily až 0.27 až 0.37:
 * - SEEK posune jen ukazatel FatFs, čtený a zapisovaný proud ne (Q1);
 *   režimy 2 a 3 počítají od f_tell();
 * - READDIR a STAT zapíší do bajtu 22 délku dlouhého jména, jméno do bajtů
 *   23 až 54 ne: zůstane předchozí obsah bufferu (Q2);
 * - rychlá cesta čtení na 51h nemění ukazatel stavu, chybu ani poslední
 *   příkaz a nepřevádí SharpASCII (Q3);
 * - OPEN nezavře předchozí soubor: neuložená cache i neuložená velikost se
 *   ztratí (Q5); soubor jen pro zápis nejde zapsat za první 4 KB (Q7);
 * - REV píše text na ukazatel `buf`, kam zrovna ukazuje (Q6);
 * - zápis do souboru jen pro čtení jde do cache bez chyby (Q7);
 * - stránka cache je změněná, jen když se bajt liší; za koncem souboru
 *   v cache zůstávají data předchozí stránky;
 * - bajt 2 stavu je při chybě vždy 0, FRESULT v bajtu 3 se mezi operacemi
 *   nenuluje; příkazy UC API rev 2 neexistují (neznámý příkaz);
 * - MOUNT s prázdnou cestou je chyba, i když jednotka už prázdná byla;
 * - long2dec od 10^7: velikost od 10^8 vypíše nesmysl (Q8); RTCSET bez kontroly;
 *   READDIR po chybě f_readdir adresář nezavře (Q10).
 *
 * Příkazy TCP (80h až 86h) a DNS (88h, 89h) vykonává síťová část modulu
 * (uc3_026_net.c, emu_TCP.c a emu_DNS.c nad vrstvou hostitele).
 *
 * Vědomé odchylky jsou v kódu označené "Odchylka" a vypsané v
 * devdoc/unicard/firmware-moduly.md; co zdroják nerozhodne, nese
 * `[neověřeno]` (research/OTAZKY.md plánu unicard-fw037).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

#include <glib.h>

#include "unicard/unicard.h"
#include "unicard/unicard_ff.h"
#include "gdg/gdg.h"
#include "gdg/gdgclk.h"
#include "emulator/mzarch/mzarch_platform.h"
#include "uc3_026_repo.h"
#include "uc3_026_net.h"


/* ------------------------------------------------------------------------
 * Konstanty emu_MZFREPO.c (0b8374c)
 * ------------------------------------------------------------------------ */

/** @brief Velikost stránky cache souboru. */
#define REPO_BUF_SIZE       0x1000
/** @brief Ofset ve stránce. */
#define REPODISK_MASK_LOW   ( (uint32_t) ( REPO_BUF_SIZE - 1 ) )
/** @brief Začátek stránky. */
#define REPODISK_MASK_HI    ( (uint32_t) ( ~REPODISK_MASK_LOW ) )

/**
 * @name Kódy příkazů repozitáře 0.26 (0b8374c src/emu_MZFREPO.c, ř. 266 až 459)
 * Texty podle komentářů zdroje. GDGSYNC je ve zdroji za `#ifndef MZX`.
 */
/** @{ */
#define cmdRESET        0x00            /**< Reset celého repozitáře. Nastavení ASCII.
                                         *   Sync a uzavření otevřených souborů.
                                         *   Uzavření otevřených adresářů. CWD se nastaví na kořenový adresář. */
#define cmdASCII        0x01            /**< I/O translátor nastavíme na ASCII. */
#define cmdSHASCII      0x02            /**< I/O translátor nastavíme na SharpASCII. */
#define cmdSTSR         0x03            /**< Ukazatel statusu se nastaví na začátek.
                                         *   Jiným způsobem se na statusu neprojeví. Aktuální příkaz nebude přerušen. */
#define cmdSTORNO       0x04            /**< Okamžité ukončení právě vkládaného nebo vykonávaného příkazu
                                         *   (takový malý reset pro uvolnění datového portu). */
#define cmdREV          0x05            /**< Sdělí revizi firmwaru v textovém tvaru.
                                         *   Výstup: string. */
#define cmdREVD         0x06            /**< Sdělí revizi firmwaru v binárním tvaru.
                                         *   Výstup: DWORD. */
#define cmdBOOT         0x07            /**< Provede HW reset počítače.
                                         *   Ve zdroji TODO: vstup 2B - 0x55, 0xAA - jako klíč pro boot. */
#define cmdGDGSYNC      0x0B            /**< Nastavení na začátek obrazu. */
#define cmdMOUNT        0x10            /**< Nastaví image soubor pro příslušnou mechaniku a uloží konfiguraci.
                                         *   Pokud už je v mechanice nějaký DSK, provede jeho sync a odpojí se.
                                         *   Vstup: 1B - číslo mechaniky, 0..3 - FDD, 4 - RAMdisc, 5 - QDisc, 6 - EMMdisc, 7 - SASIdisc;
                                         *   string - cesta a jméno DSK image (když je parametr prázdný, mechanika se odpojí a zůstane prázdná). */
#define cmdINTCALLER    0x11            /**< Sdělí, kdo je volajícím přerušení. Kódy volajících periferií jsou definované v mzint.h.
                                         *   Výstup: 1B - mzintFLAG. */
#define cmdGETFREE      0x20            /**< Sdělí celkový počet a počet volných sektorů na disku.
                                         *   Výstup: DWORD - celkový počet sektorů; DWORD - počet volných sektorů. */
#define cmdCHDIR        0x21            /**< Změna CWD.
                                         *   Vstup: string - cesta nebo jméno adresáře. */
#define cmdGETCWD       0x22            /**< Sdělí aktuální CWD.
                                         *   Výstup: string. */
#define cmdSTAT         0x30            /**< Informace o souboru nebo adresáři.
                                         *   Vstup: string. Výstup: binární struktura FILINFO. */
#define cmdUNLINK       0x31            /**< Smazat soubor nebo adresář.
                                         *   Vstup: string. */
#define cmdCHMOD        0x32            /**< Změna atributů souboru nebo adresáře.
                                         *   Vstup: 1B - atributy; 1B - maska; string - jméno souboru nebo adresáře.
                                         *   Atributy: 0x01 AM_RDO Read only, 0x02 AM_HID Hidden, 0x04 AM_SYS System, 0x20 AM_ARC Archive.
                                         *   Např. nastavit AM_RDO a smazat AM_ARC (ostatní atributy zůstanou nezměněné):
                                         *   attr = AM_RDO, mask = AM_RDO | AM_ARC. */
#define cmdUTIME        0x33            /**< Nastavení časové značky souboru.
                                         *   Vstup: 6B - D, M, Y-1980, H, M, S; string - jméno souboru nebo adresáře. */
#define cmdRENAME       0x34            /**< Přejmenování souboru nebo adresáře.
                                         *   Vstup: string - staré jméno; string - nové jméno. */
#define cmdMKDIR        0x40            /**< Vytvoří adresář.
                                         *   Vstup: string - jméno adresáře. */
#define cmdREADDIR      0x41            /**< Otevře adresář a připraví na datový port binární výstup pro čtení.
                                         *   Pokud byl otevřený nějaký soubor, provede se sync() a zavře se.
                                         *   Vstup: string - jméno adresáře. Výstup: FILINFO - binární struktura pro každou položku adresáře. */
#define cmdFILELIST     0x42            /**< Otevře adresář a připraví na datový port textový výstup pro čtení.
                                         *   Pokud byl otevřený nějaký soubor, provede se sync() a zavře se.
                                         *   Vstup: string - jméno adresáře. Výstup: string jméno[/], 0x0d, string velikost, 0x0d. */
#define cmdNEXT         0x43            /**< Provede okamžitý přesun na další položku adresáře v právě vykonávaném READDIR nebo FILELIST. */
#define cmdOPEN         0x50            /**< Otevře soubor v požadovaném režimu.
                                         *   Vstup: 1B - režim viz FatFs; string - jméno souboru.
                                         *   Režim: 0x00 FA_OPEN_EXISTING, 0x01 FA_READ, 0x02 FA_WRITE, 0x04 FA_CREATE_NEW,
                                         *   0x08 FA_CREATE_ALWAYS, 0x10 FA_OPEN_ALWAYS, 0x20 FILE_SHASCII_CNV. */
#define cmdSEEK         0x51            /**< Změna pozice v otevřeném souboru.
                                         *   Vstup: 1B - režim (0x00 - od začátku, 0x01 - od konce, 0x02 - relativně nahoru,
                                         *   0x03 - relativně dolů); DWORD - počet bajtů, o které se má ukazatel posunout. */
#define cmdTRUNC        0x52            /**< Zkrátí právě otevřený soubor na velikost odpovídající současné pozici ukazatele. */
#define cmdSYNC         0x53            /**< Provede sync() právě otevřeného souboru. */
#define cmdCLOSE        0x54            /**< Provede sync() a zavře právě otevřený soubor. */
#define cmdTELL         0x55            /**< Sdělí pozici ukazatele v právě otevřeném souboru.
                                         *   Výstup: DWORD. */
#define cmdSIZE         0x56            /**< Sdělí velikost právě otevřeného souboru.
                                         *   Výstup: DWORD. */
#define cmdRTCSETD      0x60            /**< Nastavení data.
                                         *   Vstup: 3B - D, M, Y-1980. */
#define cmdRTCSETT      0x61            /**< Nastavení času.
                                         *   Vstup: 3B - H, M, S. */
#define cmdRTCGETD      0x62            /**< Vrátí aktuální datum.
                                         *   Výstup: 3B - D, M, Y-1980. */
#define cmdRTCGETT      0x63            /**< Vrátí aktuální čas.
                                         *   Výstup: 3B - H, M, S. */
#define cmdUSHELLON     0x70            /**< Zapne USARTshell, vypne emu_SIO. */
#define cmdUSHELLOFF    0x71            /**< Vypne USARTshell, zapne emu_SIO. */
#define cmdUSARTBPS     0x72            /**< Nastavení BPS pro USART1.
                                         *   Vstup: DWORD - rychlost. */
#define cmdTCPSTATUS    0x80            /**< TCP: zjištění stavu (get TCP status). */
#define cmdTCPIP        0x81            /**< TCP: nastavení IP (set IP). */
#define cmdTCPPORT      0x82            /**< TCP: nastavení portu (set port). */
#define cmdTCPOPEN      0x83            /**< TCP: otevření (open). */
#define cmdTCPCLOSE     0x84            /**< TCP: zavření (close). */
#define cmdTCPSEND      0x85            /**< TCP: odeslání (send). */
#define cmdTCPRECV      0x86            /**< TCP: příjem (receive). */
#define cmdDNSREQ       0x88            /**< Dotaz DNS (DNS request). */
#define cmdDNSRES       0x89            /**< Odpověď DNS (DNS response). */
#define cmdINTGETC      0xF0            /**< Getchar - přečtení 1B na datovém portu z otevřeného souboru.
                                         *   Interní příkaz, provádí se jinak než přes CMD port. */
#define cmdINTPUTC      0xF1            /**< Putchar - zápis 1B na datový port do otevřeného souboru.
                                         *   Interní příkaz, provádí se jinak než přes CMD port. */
/** @} */

/**
 * @name Fáze vykonávání příkazu (0b8374c src/emu_MZFREPO.c, ř. 462 až 470)
 * DONE, PARAMRQ a DOUTRQ jsou stavy viditelné zvenku, ostatní interní.
 */
/** @{ */
#define phsDONE     0x00                /**< Hotovo. */
#define phsPARAMRQ  0x01                /**< Čekáme na parametry. */
#define phsDOUTRQ   0x02                /**< Čekáme na vyzvednutí výstupních dat. */
#define phsSTART    0x03                /**< Interní stav: příkaz byl právě vložen. */
#define phsPARAM    0x04                /**< Interní stav: přijali jsme 1B parametru. */
#define phsPARAMOK  0x05                /**< Interní stav: všechny parametry byly vloženy, GO! */
#define phsWORK     0x06                /**< Interní stav: pracovní cyklus (načtení další položky adresáře :-). */
/** @} */

#define PARAM_BUFFER_SIZE   255         /**< Velikost bufferu parametrů a výstupu příkazu (odvozeno z použití: buf_byte[]). */
#define FILE_BUFFER_SIZE    55          /**< Velikost bufferu souboru (význam odvozený ze jména): FILINFO 23 + _MAX_LFN = 55, FILELIST 32 + 20 = 52. */
/** @brief FF_MAX_LFN firmwaru 0.26 (ffconf.h, FatFs R0.13a jako v 0.37). */
#define FF_MAX_LFN          32

/** @brief version.h: APP_VER_MAJOR. */
#define APP_VERSION         0
/** @brief version.h: APP_VER_MINOR. */
#define APP_REVISION        26
/** @brief version.h: APP_VER_SUBTYPE. */
#define APP_PC_SUBTYPE      3

#define true    1                       /**< Pravdivá hodnota (ve zdroji oddíl "definice bool"). */
#define false   0                       /**< Nepravdivá hodnota (ve zdroji oddíl "definice bool"). */
typedef int bool_t;                     /**< Pravdivostní typ obsluh (jen v emulátoru, ve zdroji firmwaru není; odvozeno z použití). */

/**
 * @brief Velikost modelu paměti od adresy 0 (ukazatel `buf` po startu karty).
 *
 * Firmware ukazatel `buf` po zapnutí nenastaví (statická proměnná = NULL).
 * REV jako první příkaz po startu na něj "zapíše" text (zápis do flash na
 * adrese 0 se ignoruje) a čte odtud: na adrese 0 je vektorová tabulka
 * zavaděče karty (aplikace začíná na 08008200h), jejíž obsah ve zdrojácích není.
 * Model: nuly [neověřeno: první dva bajty jsou dolní bajty počátečního SP
 * zavaděče; 00h 00h u vrcholu zásobníku zarovnaného na 64 KB (hypotéza)].
 */
#define FLASH0_SIZE         512


/* ------------------------------------------------------------------------
 * Stav (emu_MZFREPO.c, interrupt.c)
 * ------------------------------------------------------------------------ */

/**
 * @brief Stav repozitáře (MZFrepo v emu_MZFREPO.c 0.26).
 *
 * Invariant: `buf` ukazuje do `buf_byte`, na `offset` (TELL), na `fh.objsize`
 * (SIZE), do modelu adresy 0 (s_flash0, po startu) nebo do s_rev_scratch
 * (REV na ukazatel mimo buf_byte, odchylka). `filebuf` je NULL (po startu)
 * nebo ukazuje do `filebuf_byte`. Soubor je otevřený, když `fh.fs` != NULL,
 * adresář, když `dh.fs` != NULL. Po zavření souboru chybou přesunu stránky
 * (X12) drží `fh` velikost a ukazatel FatFs i s `fs` = NULL.
 */
static struct {
    uint8_t cmd;                    /**< Poslední příkaz (stav bajt 1; F1h po zápisu souboru, F0h po čtení pomalou cestou). */
    uint8_t cmd_phase;              /**< Fáze příkazu phs*. */
    bool_t cnv_cmd;                 /**< Převod SharpASCII parametrů a textových výstupů (SHASCII). */
    uint8_t ff_res;                 /**< FRESULT poslední operace FatFs (stav bajt 3; nenuluje se). */
    uint8_t sts_pos;                /**< Ukazatel čtení stavu (255 = zaparkováno). */
    bool_t sts_err;                 /**< Stav hlásí ERROR (bit 7). */
    uint8_t *buf;                   /**< Ukazatel parametrů nebo výstupu. */
    uint8_t buf_count;              /**< Zbývající bajty parametrů nebo výstupu. */
    uint8_t buf_byte[PARAM_BUFFER_SIZE]; /**< Buffer parametrů a výstupu (255 B). */
    uint8_t *filebuf;               /**< Ukazatel do záznamu adresáře. */
    uint8_t filebuf_count;          /**< Zbývající bajty záznamu adresáře. */
    uint8_t filebuf_byte[FILE_BUFFER_SIZE]; /**< Záznam READDIR (55 B) nebo FILELIST. */
    st_UNICARD_FF_FIL fh;           /**< Otevřený soubor repozitáře (velikost pro klienta = fh.objsize). */
    uint8_t file_mode;              /**< Režim OPEN, jak ho chtěl klient (bity 3 a 4 stavu, převod 20h). */
    uint32_t offset;                /**< Pozice klienta v souboru (proud čtení a zápisu). */
    uint8_t dirty;                  /**< Stránka cache změněná. */
    uint32_t buff_id;               /**< Polovina REPODISK s aktuální stránkou (0 nebo 1000h). */
    uint32_t addr;                  /**< Adresa stránky v aktuální polovině (OPEN ji nenastaví). */
    uint32_t preread_addr;          /**< Adresa předčítané stránky. */
    uint32_t preread_ready;         /**< Předčteno bajtů (0 = nepředčteno). */
    st_UNICARD_FF_DIR dh;           /**< Otevřený adresář (READDIR, FILELIST). */
} MZFrepo;

/** @brief Cache stránek souboru. */
static uint8_t REPODISK[REPO_BUF_SIZE * 2];

/** @brief Model paměti od adresy 0 pro ukazatel `buf` po startu (FLASH0_SIZE); zápisy se ignorují. */
static uint8_t s_flash0[FLASH0_SIZE];

/**
 * @brief Text REV, když `buf` ukazuje mimo buf_byte (po TELL, SIZE, nebo text za konec buf_byte).
 *
 * Odchylka: firmware text zapíše přes proměnné za `offset`, `fh.obj.objsize`
 * nebo za konec buf_byte (přepíše stav cache, ukazatel filebuf...); emulátor
 * text vrátí stejně, ale jinou paměť nemění.
 */
static uint8_t s_rev_scratch[32];

/** @brief Svazek SD karty. */
static st_UNICARD_FF g_vol;

/** @brief Čeká předčtení (EVENT_REPO_PREREAD). */
static int s_preread_pending;

/**
 * @brief Horní bajt adresy posledního zápisu 03h nebo 0Bh na 50h (interrupt.c EMU_high).
 *
 * Firmware ho nastaví jen v přerušení iowrEMU pro příkazový port 50h
 * (`EMU_addr = Port & 3` = 0); GDGSYNC na 52h jde pomalou cestou a čte
 * hodnotu z posledního takového zápisu.
 */
static uint8_t s_emu_high;
/** @brief GDGSYNC: krok sekvence 55h, AAh, n, ~n (gdgsync_state). */
static int gdgsync_state;
/** @brief GDGSYNC: hodnota n (gdgsync_value). */
static int gdgsync_value;

static const char *g_param_format;
static bool_t g_dir_filelist_mode;
static bool_t g_rtc_set_date;

/**
 * @brief Posun hodin karty proti hodinám hostitele v sekundách (RTCSETD, RTCSETT).
 *
 * Odchylka: skutečná karta má RTC zálohované baterií; emulátor drží posun jen
 * v rámci běhu programu.
 */
static gint64 s_rtc_offset_s;


/**
 * @brief Registry kalendáře RTC STM32F4 karty (RTC_TR a RTC_DR po bajtech, BCD), když drží neplatný čas.
 *
 * Firmware 0.26 RTCSETD a RTCSETT nekontroluje (kontrola s chybou 2 je od
 * 0.27) a RTC čip vše přijme a počítá dál (měření vývojáře firmwaru, mail
 * 2026-12-08). Platné datum a čas emulátor dál drží jako posun
 * s_rtc_offset_s proti hodinám hostitele (`raw` = 0); hodnota, kterou kalendář
 * nemá (31.02., 32.01., 24:59:58, ...), se drží v registrech (`raw` = 1)
 * a počítá se po sekundách modelem rtc_tick().
 *
 * Invarianty pro `raw` = 1: `sec` a `min` jsou bajty TR & 7Fh, `hour` je bajt
 * TR & 7Fh (bit 6 = PM), `date` bajt DR & 3Fh, `month_wd` bajt 1 registru DR
 * (bity 0 až 4 měsíc MT/MU, bity 5 až 7 den v týdnu WDU), `year` bajt 2
 * registru DR; `ref` je čas unicard_read_rtc_utc(), ke kterému registry platí.
 * Pro `raw` = 0 ostatní položky nemají význam. Hodiny karty jsou zálohované
 * baterií: zapnutí karty stav nemění (jako s_rtc_offset_s). Jen emu vlákno.
 */
static struct {
    int raw;            /**< 0 = hodiny hostitele + s_rtc_offset_s, 1 = registry níže. */
    uint8_t sec;        /**< Sekundy (BCD, ST:SU). */
    uint8_t min;        /**< Minuty (BCD, MNT:MNU). */
    uint8_t hour;       /**< Hodiny (BCD, HT:HU) a bit 6 PM. */
    uint8_t date;       /**< Den (BCD, DT:DU). */
    uint8_t month_wd;   /**< Měsíc (BCD, MT:MU) a den v týdnu v bitech 5 až 7. */
    uint8_t year;       /**< Rok od 2000 (BCD, YT:YU). */
    int64_t ref;        /**< unicard_read_rtc_utc() v okamžiku platnosti registrů. */
} s_rtc;


/**
 * @brief Šel při zapnutí karty otevřít kořen SD (main.c 0.26 `f_opendir(&Dir, "/")`)?
 *
 * Kopie vzoru modulu 0.37 (moduly nesdílejí kód). Odvozeno z obsahu SD na
 * hostiteli při zapnutí karty a při načtení stavu, do bloku stavu se neukládá.
 */
static int s_sd_ready = 0;



/* ------------------------------------------------------------------------
 * Sestavení firmwaru podle stroje (version.h, version.c)
 * ------------------------------------------------------------------------ */

/**
 * @brief app_text_description sestavení (`MZ1500`, `MZ700_ONLY`).
 *
 * Vydaná 0.26 je jen pro MZ-1500 (tag `V0.26`). Odchylka: MZ-700 dostane
 * sestavení `MZ700_ONLY` ze stejného zdrojáku, vydané nebylo.
 * @return Text pro REV.
 */
static const char* app_text ( void ) {
    return ( g_mzarch_platform_numeric == 700 ) ? "MZ700" : "MZ1500";
}


/**
 * @brief APP_VER_PCTYPE sestavení (PCTYPE_MZ1500 = 3, PCTYPE_MZ700 = 4).
 * @return pc_type pro REVD.
 */
static uint8_t app_pc_type ( void ) {
    return ( g_mzarch_platform_numeric == 700 ) ? 4 : 3;
}


/* ------------------------------------------------------------------------
 * Čas a hodiny
 * ------------------------------------------------------------------------ */

/**
 * @brief Hodiny karty: čas hostitele (unicard_read_rtc) + posun.
 * @return Místní čas (g_date_time_unref), NULL při chybě.
 */
static GDateTime* rtc_now ( void ) {
    st_UNICARD_RTC r;
    unicard_read_rtc ( &r );
    GTimeZone *tz = g_time_zone_new_local ( );
    GDateTime *dt = g_date_time_new ( tz, r.year, r.month, r.day, r.hour, r.min, r.sec );
    g_time_zone_unref ( tz );
    if ( !dt ) return NULL;
    GDateTime *res = g_date_time_add_seconds ( dt, (gdouble) s_rtc_offset_s );
    g_date_time_unref ( dt );
    return res;
}


/**
 * @brief RTC_ByteToBcd2 (stm32f4xx_rtc.c 0.26): převod na BCD bez kontroly.
 *
 * Desítky se počítají odečítáním, takže hodnota nad 99 dá desítky nad 9
 * a horní bity se ztratí převodem na uint8_t (236 -> 76h, 255 -> 95h).
 * @param v Hodnota.
 * @return Bajt BCD.
 */
static uint8_t rtc_byte_to_bcd2 ( uint8_t v ) {
    uint8_t hi = 0;
    while ( v >= 10 ) {
        hi++;
        v = (uint8_t) ( v - 10 );
    }
    return (uint8_t) ( ( hi << 4 ) | v );
}


/**
 * @brief RTC_Bcd2ToByte (stm32f4xx_rtc.c 0.26): desítky * 10 + jednotky bez kontroly.
 * @param v Bajt BCD.
 * @return Hodnota.
 */
static uint8_t rtc_bcd2_to_byte ( uint8_t v ) {
    return (uint8_t) ( ( ( v & 0xF0 ) >> 4 ) * 10 + ( v & 0x0F ) );
}


/**
 * @brief Přičte 1 k poli BCD (čítač RTC bez přenosu do vyššího pole).
 *
 * Jednotky 9 (a hodnoty nad 9, které z RTC_ByteToBcd2 nevzniknou) přejdou na 0
 * s přenosem do desítek; výsledek se ořízne na šířku pole [neověřeno: chování
 * čítače, když desítky přetečou šířku pole; tabulka měření to nepokrývá].
 * @param v Pole BCD.
 * @param mask Šířka pole (např. 7Fh pro sekundy).
 * @return Nová hodnota pole.
 */
static uint8_t rtc_bcd_inc ( uint8_t v, uint8_t mask ) {
    uint8_t u = v & 0x0F;
    uint8_t t = (uint8_t) ( v >> 4 );
    if ( u >= 9 ) {
        u = 0;
        t++;
    } else {
        u++;
    }
    return (uint8_t) ( ( ( t << 4 ) | u ) & mask );
}


/**
 * @brief Jedna sekunda kalendáře RTC v registrech s_rtc (model čítače, hypotéza podle měření).
 *
 * Nejjednodušší model, který splní všech deset přechodů změřených vývojářem
 * firmwaru (mail 2026-12-08, 0.26, nastaveno ...:58, čteno o 3 s později):
 * pole přetéká jen ze své poslední platné hodnoty (sekundy a minuty 59,
 * hodiny 23, měsíc 12, rok 99), jinak se jen zvýší o 1 v BCD (60 -> 61,
 * 24 -> 25, 32 -> 33, 00 -> 01, 13 -> 14). Den přetéká na 01 s přenosem do
 * měsíce, když je 31, nebo 30 v dubnu, červnu, září a listopadu, nebo v únoru
 * 29, nebo 28 v nepřestupném roce (31.02. -> 01.03., 31.13. -> 01.14.,
 * 31.00. -> 01.01.). Den v týdnu jde o půlnoci 0 -> 1 (změřeno), 7 -> 1
 * a ostatní +1 [neověřeno]. Neověřeno je i vše, co tabulka nepokrývá: 30.02.
 * (model: 31.02.), přestupný rok s neplatnými číslicemi, bit PM ve 24hodinovém
 * režimu (model ho nechá a nepočítá s ním).
 */
static void rtc_tick ( void ) {
    if ( s_rtc.sec != 0x59 ) {
        s_rtc.sec = rtc_bcd_inc ( s_rtc.sec, 0x7F );
        return;
    }
    s_rtc.sec = 0x00;
    if ( s_rtc.min != 0x59 ) {
        s_rtc.min = rtc_bcd_inc ( s_rtc.min, 0x7F );
        return;
    }
    s_rtc.min = 0x00;
    const uint8_t pm = s_rtc.hour & 0x40;
    const uint8_t h = s_rtc.hour & 0x3F;
    if ( h != 0x23 ) {
        s_rtc.hour = (uint8_t) ( pm | rtc_bcd_inc ( h, 0x3F ) );
        return;
    }
    s_rtc.hour = pm;
    /* půlnoc: den v týdnu, den, měsíc, rok */
    uint8_t wd = (uint8_t) ( ( s_rtc.month_wd >> 5 ) & 0x07 );
    wd = ( wd >= 7 ) ? 1 : (uint8_t) ( wd + 1 );
    uint8_t mon = s_rtc.month_wd & 0x1F;
    const uint8_t d = s_rtc.date & 0x3F;
    const int leap = ( rtc_bcd2_to_byte ( s_rtc.year ) % 4 ) == 0;
    const int end = ( d == 0x31 )
        || ( ( d == 0x30 ) && ( mon == 0x04 || mon == 0x06 || mon == 0x09 || mon == 0x11 ) )
        || ( ( mon == 0x02 ) && ( ( d == 0x29 ) || ( ( d == 0x28 ) && !leap ) ) );
    if ( !end ) {
        s_rtc.date = rtc_bcd_inc ( d, 0x3F );
    } else {
        s_rtc.date = 0x01;
        if ( mon != 0x12 ) {
            mon = rtc_bcd_inc ( mon, 0x1F );
        } else {
            mon = 0x01;
            s_rtc.year = ( s_rtc.year == 0x99 ) ? 0x00 : rtc_bcd_inc ( s_rtc.year, 0xFF );
        }
    }
    s_rtc.month_wd = (uint8_t) ( ( wd << 5 ) | mon );
}


/**
 * @brief Aktuální registry RTC karty (RTC_GetTime, RTC_GetDate) do s_rtc.
 *
 * `raw` = 1: dopočítá sekundy od `ref` po jedné (rtc_tick()) a posune `ref`;
 * když čas hostitele (záznam: emulovaný čas) couvl, registry stojí.
 * `raw` = 0: registry z hodin hostitele + posun (den v týdnu 0 - u platného
 * času ho emulátor nemodeluje, žádný příkaz 0.26 ho nevrací).
 * @post Položky sec až year platí pro tuto chvíli.
 */
static void rtc_regs_now ( void ) {
    if ( s_rtc.raw ) {
        const int64_t now = unicard_read_rtc_utc ( );
        while ( s_rtc.ref < now ) {
            rtc_tick ( );
            s_rtc.ref++;
        }
        return;
    }
    GDateTime *dt = rtc_now ( );
    int y = 2000, mo = 1, d = 1, h = 0, mi = 0, se = 0;
    if ( dt ) {
        y = g_date_time_get_year ( dt );
        mo = g_date_time_get_month ( dt );
        d = g_date_time_get_day_of_month ( dt );
        h = g_date_time_get_hour ( dt );
        mi = g_date_time_get_minute ( dt );
        se = g_date_time_get_second ( dt );
        g_date_time_unref ( dt );
    }
    s_rtc.sec = rtc_byte_to_bcd2 ( (uint8_t) se );
    s_rtc.min = rtc_byte_to_bcd2 ( (uint8_t) mi );
    s_rtc.hour = rtc_byte_to_bcd2 ( (uint8_t) h );
    s_rtc.date = rtc_byte_to_bcd2 ( (uint8_t) d );
    s_rtc.month_wd = rtc_byte_to_bcd2 ( (uint8_t) mo );
    /* RTC drží jen rok 00 až 99 (2099 -> 2000); posun může dát i jiné století */
    s_rtc.year = rtc_byte_to_bcd2 ( (uint8_t) ( ( ( y - 2000 ) % 100 + 100 ) % 100 ) );
}


/**
 * @brief Hodnoty RTC_GetDate a RTC_GetTime ve formátu BIN (bez kontroly), jak je vidí firmware.
 * @param out Výstup: [0] den, [1] měsíc, [2] rok od 2000, [3] hodina, [4] minuta, [5] sekunda.
 */
static void rtc_get_bin ( uint8_t out[6] ) {
    rtc_regs_now ( );
    out[0] = rtc_bcd2_to_byte ( s_rtc.date & 0x3F );
    out[1] = rtc_bcd2_to_byte ( s_rtc.month_wd & 0x1F );
    out[2] = rtc_bcd2_to_byte ( s_rtc.year );
    out[3] = rtc_bcd2_to_byte ( s_rtc.hour & 0x3F );
    out[4] = rtc_bcd2_to_byte ( s_rtc.min & 0x7F );
    out[5] = rtc_bcd2_to_byte ( s_rtc.sec & 0x7F );
}


/**
 * @brief GET_FATTIME karty (diskio.c get_fattime 0.26 z RTC_GetDate a RTC_GetTime).
 * @param fd Datum. @param ft Čas.
 */
static void rtc_fattime ( uint16_t *fd, uint16_t *ft ) {
    uint8_t v[6];
    rtc_get_bin ( v );
    const uint8_t mo = ( v[1] & 0x10 ) ? (uint8_t) ( ( v[1] & 0x0F ) + 10 ) : v[1];
    *fd = (uint16_t) ( ( ( ( v[2] - 1980 + 2000 ) & 0x7F ) << 9 ) | ( ( mo & 0x0F ) << 5 ) | ( v[0] & 0x1F ) );
    *ft = (uint16_t) ( ( ( v[3] & 0x1F ) << 11 ) | ( ( v[4] & 0x3F ) << 5 ) | ( ( v[5] & 0x3E ) >> 1 ) );
}


/**
 * @brief Nastaví posun hodin karty proti hostiteli na zadané platné datum a čas.
 *
 * Odchylka: emulátor hodiny karty s platným časem nedrží, mění posun proti
 * hostiteli. Neplatné datum (g_date_time_new vrátí NULL) posun nemění.
 * @param y Rok. @param mo Měsíc. @param d Den. @param h Hodina. @param mi Minuta. @param s Sekunda.
 */
static void rtc_set ( int y, int mo, int d, int h, int mi, int s ) {
    st_UNICARD_RTC r;
    unicard_read_rtc ( &r );
    GTimeZone *tz = g_time_zone_new_local ( );
    GDateTime *host = g_date_time_new ( tz, r.year, r.month, r.day, r.hour, r.min, r.sec );
    GDateTime *want = g_date_time_new ( tz, y, mo, d, h, mi, s );
    if ( host && want ) s_rtc_offset_s = g_date_time_to_unix ( want ) - g_date_time_to_unix ( host );
    if ( host ) g_date_time_unref ( host );
    if ( want ) g_date_time_unref ( want );
    g_time_zone_unref ( tz );
}


/* ------------------------------------------------------------------------
 * Cache souboru (emu_MZFREPO.c 0.26)
 * ------------------------------------------------------------------------ */

/** @brief set_event(EVENT_REPO_PREREAD). */
static void set_event_preread ( void ) {
    s_preread_pending = 1;
}


/** @brief emu_MZFREPO_preread: další stránku do druhé poloviny REPODISK (bez nulování za koncem). */
static void emu_MZFREPO_preread ( void ) {
    uint32_t s1;
    if ( ( MZFrepo.preread_ready == 0 ) && ( MZFrepo.addr != MZFrepo.preread_addr ) && ( MZFrepo.preread_addr <= MZFrepo.fh.objsize ) ) {
        if ( FR_OK != unicard_ff_lseek ( &MZFrepo.fh, MZFrepo.preread_addr ) ) return;
        if ( FR_OK != unicard_ff_read ( &MZFrepo.fh, &REPODISK[MZFrepo.buff_id ^ REPO_BUF_SIZE], REPO_BUF_SIZE, &s1 ) ) return;
        if ( ( s1 > 0 ) && ( s1 <= REPO_BUF_SIZE ) ) MZFrepo.preread_ready = s1;
    }
}


/**
 * @brief Zápis změněné stránky cache (emu_RAMDISC_fsync 0.26; stejný kód má emu_REPODISC_seek).
 *
 * Chyby f_lseek a f_write se ignorují (u zavřeného souboru FR_INVALID_OBJECT,
 * u souboru bez FA_WRITE FR_DENIED: data se ztratí bez chyby).
 */
static void emu_RAMDISC_fsync ( void ) {
    uint32_t s1;
    if ( MZFrepo.dirty ) {
        unicard_ff_lseek ( &MZFrepo.fh, MZFrepo.addr );
        if ( MZFrepo.offset >= MZFrepo.addr + REPO_BUF_SIZE )
            unicard_ff_write ( &MZFrepo.fh, &REPODISK[MZFrepo.buff_id], REPO_BUF_SIZE, &s1 );
        else if ( MZFrepo.offset > MZFrepo.addr )
            unicard_ff_write ( &MZFrepo.fh, &REPODISK[MZFrepo.buff_id], MZFrepo.offset - MZFrepo.addr, &s1 );
        MZFrepo.dirty = 0;
    }
}


/**
 * @brief f_close po chybě přesunu stránky (emu_REPODISC_seek, X12).
 *
 * FatFs f_close vynuluje jen `fp->obj.fs`: velikost a ukazatel v FIL zůstanou
 * (SIZE je dál hlásí), stav ale soubor nehlásí. unicard_ff_close() objekt
 * vynuluje celý, proto se velikost a ukazatel vrátí.
 */
static void fil_close_keep ( void ) {
    uint32_t objsize = MZFrepo.fh.objsize;
    uint32_t fptr = MZFrepo.fh.fptr;
    if ( FR_OK == unicard_ff_close ( &MZFrepo.fh ) ) {
        MZFrepo.fh.objsize = objsize;
        MZFrepo.fh.fptr = fptr;
    }
}


/**
 * @brief emu_REPODISC_seek 0.26: přesun na stránku `addr`.
 *
 * Zbytek stránky za koncem souboru se nenuluje (v bufferu zůstanou data
 * předchozí stránky). Při chybě f_lseek nebo f_read se soubor zavře (X12).
 * @param addr Pozice.
 * @return FR_OK, FR_INVALID_PARAMETER (f_lseek), FR_DISK_ERR (f_read).
 */
static uint8_t emu_REPODISC_seek ( uint32_t addr ) {
    uint32_t s1;
    if ( MZFrepo.dirty ) {
        emu_RAMDISC_fsync ( );
        if ( MZFrepo.preread_addr == ( addr & REPODISK_MASK_HI ) ) {
            MZFrepo.preread_ready = 0;
        }
    }
    if ( ( MZFrepo.preread_ready >= 1 ) && ( MZFrepo.preread_addr == ( addr & REPODISK_MASK_HI ) ) ) {
        MZFrepo.buff_id ^= REPO_BUF_SIZE;
        MZFrepo.preread_ready = 0;
        MZFrepo.addr = ( addr & REPODISK_MASK_HI );
        MZFrepo.offset = addr;
        return FR_OK;
    } else if ( FR_OK != unicard_ff_lseek ( &MZFrepo.fh, addr & REPODISK_MASK_HI ) ) {
        fil_close_keep ( );
        return FR_INVALID_PARAMETER;
    }
    if ( FR_OK != unicard_ff_read ( &MZFrepo.fh, &REPODISK[MZFrepo.buff_id], REPO_BUF_SIZE, &s1 ) ) {
        fil_close_keep ( );
        return FR_DISK_ERR;
    }
    MZFrepo.addr = ( addr & REPODISK_MASK_HI );
    MZFrepo.offset = addr;
    return FR_OK;
}


/** @brief Požadavek na předčtení další stránky (repo_read1, repo_write1, rychlá cesta). */
static void request_preread ( void ) {
    if ( ( !s_preread_pending ) &&
         ( ( MZFrepo.preread_ready == 0 ) || ( MZFrepo.preread_addr != ( MZFrepo.offset & REPODISK_MASK_HI ) + REPO_BUF_SIZE ) ) ) {
        MZFrepo.preread_ready = 0;
        MZFrepo.preread_addr = ( MZFrepo.offset & REPODISK_MASK_HI ) + REPO_BUF_SIZE;
        set_event_preread ( );
    }
}


/** @brief repo_read1. @param sync1 Bajt (za koncem souboru 00h). @return FRESULT přesunu stránky. */
static uint8_t repo_read1 ( uint8_t *sync1 ) {
    uint8_t res = FR_OK;
    if ( ( MZFrepo.offset & REPODISK_MASK_HI ) != MZFrepo.addr ) {
        res = emu_REPODISC_seek ( MZFrepo.offset );
    } else {
        request_preread ( );
    }
    if ( MZFrepo.offset >= MZFrepo.fh.objsize ) *sync1 = 0;
    else {
        *sync1 = REPODISK[( MZFrepo.offset & REPODISK_MASK_LOW ) | MZFrepo.buff_id];
        MZFrepo.offset++;
    }
    return res;
}


/**
 * @brief repo_write1 0.26.
 *
 * Stránka je změněná, jen když se bajt liší od obsahu cache. Za koncem
 * souboru se zvětší přímo velikost FatFs (`fh.obj.objsize`), i u souboru bez
 * FA_WRITE a i po zavření souboru chybou přesunu stránky.
 * @param sync1 Bajt.
 * @return FRESULT přesunu stránky.
 */
static uint8_t repo_write1 ( uint8_t sync1 ) {
    uint8_t res = FR_OK;
    if ( ( MZFrepo.offset & REPODISK_MASK_HI ) != MZFrepo.addr ) {
        res = emu_REPODISC_seek ( MZFrepo.offset );
    } else {
        request_preread ( );
    }
    if ( REPODISK[( MZFrepo.offset & REPODISK_MASK_LOW ) | MZFrepo.buff_id] != sync1 ) {
        REPODISK[( MZFrepo.offset & REPODISK_MASK_LOW ) | MZFrepo.buff_id] = sync1;
        MZFrepo.dirty = 1;
    }
    MZFrepo.offset++;
    if ( MZFrepo.offset > MZFrepo.fh.objsize ) MZFrepo.fh.objsize = MZFrepo.offset;
    return res;
}


/**
 * @brief emu_MZFREPO_read_interrupt 0.26: rychlé čtení souboru z 51h v přerušení.
 *
 * Nemění ukazatel stavu, chybu ani poslední příkaz a nepřevádí SharpASCII
 * (Q3). V modelu je předčtení vždy hotové před dalším přístupem
 * [neověřeno: na kartě závisí na časování SD, které bajty jdou pomalou cestou].
 * @param io_data Bajt.
 * @return 1 = obslouženo.
 */
static int emu_MZFREPO_read_interrupt ( uint8_t *io_data ) {
    if ( phsDOUTRQ == MZFrepo.cmd_phase ) return 0;
    if ( MZFrepo.dh.fs ) return 0;
    if ( !( MZFrepo.fh.fs ) ) return 0;

    if ( ( ( MZFrepo.offset & REPODISK_MASK_HI ) ) != MZFrepo.addr ) {
        if ( ( MZFrepo.preread_ready ) && ( !MZFrepo.dirty ) && ( ( ( MZFrepo.offset & REPODISK_MASK_HI ) ) == MZFrepo.preread_addr ) ) {
            MZFrepo.buff_id ^= REPO_BUF_SIZE;
            MZFrepo.preread_ready = 0;
            MZFrepo.addr = MZFrepo.preread_addr;
        } else return 0;
    } else {
        request_preread ( );
    }
    if ( MZFrepo.offset >= MZFrepo.fh.objsize )
        *io_data = 0;
    else {
        *io_data = REPODISK[( MZFrepo.offset & REPODISK_MASK_LOW ) | MZFrepo.buff_id];
        MZFrepo.offset++;
    }
    return 1;
}


/* ------------------------------------------------------------------------
 * SharpASCII, čísla, parametry
 * ------------------------------------------------------------------------ */

/** @brief Tabulka SharpASCII (emu_MZFREPO.c). */
static const uint8_t SharpASCII[49] = {
    '_', ' ', 'e', ' ', '~', ' ', 't', 'g',
    'h', ' ', 'b', 'x', 'd', 'r', 'p', 'c',
    'q', 'a', 'z', 'w', 's', 'u', 'i', ' ',
    ' ', 'k', 'f', 'v', ' ', ' ', ' ', 'j',
    'n', ' ', ' ', 'm', ' ', ' ', ' ', 'o',
    'l', ' ', ' ', ' ', ' ', 'y', '{', ' ',
    '|'
};


/**
 * @brief ToSHASCII: ASCII na SharpASCII.
 *
 * Firmware ji volá na vstupu i na výstupu (FromSHASCII nikde): vstup se tedy
 * "převádí" špatným směrem. Emuluje se přesně tak.
 * @param c Znak.
 * @return Převedený znak.
 */
static uint8_t ToSHASCII ( uint8_t c ) {
    uint8_t i;
    if ( c <= 0x5d ) return c;
    if ( c == '}' ) return 0x80;
    for ( i = 0; i < sizeof ( SharpASCII ); i++ ) {
        if ( c == SharpASCII[i] ) return (uint8_t) ( i + 0x90 );
    }
    return ' ';
}


/**
 * @brief long2dec 0.26: desítkový zápis uint32 od řádu 10^7 (Q8).
 *
 * Číslo od 10^8 dá první "číslici" '0' + (uint8_t)(l / 10^7), tedy znak
 * za '9' (nesmysl, jako na kartě).
 * @param l Číslo. @param dec Výstup (aspoň 20 B). @return dec.
 */
static char* long2dec ( uint32_t l, char *dec ) {
    uint32_t num = 10000000;
    uint8_t started = 0;
    dec[0] = '\0';
    while ( num > 0 ) {
        uint8_t b = (uint8_t) ( l / num );
        if ( b > 0 || started || num == 1 ) {
            uint8_t i = (uint8_t) strlen ( dec );
            dec[i] = (char) ( '0' + b );
            i++;
            dec[i] = '\0';
            started = 1;
        }
        l -= b * num;
        num /= 10;
    }
    return dec;
}


/** @brief OutputData: další bajt výstupu příkazu. @param txt_data Text (00h -> 0Dh, převod). @return Bajt. */
static uint8_t OutputData ( bool_t txt_data ) {
    uint8_t ret_val;
    MZFrepo.sts_err = false;
    ret_val = MZFrepo.buf[0];
    if ( txt_data && ( ret_val == '\x00' ) ) ret_val = '\x0d';
    if ( MZFrepo.cnv_cmd && txt_data ) ret_val = ToSHASCII ( ret_val );
    MZFrepo.buf++;
    /* Odchylka: model adresy 0 a scratch REV jsou konečné; ukazatel u jejich konce se zastaví
     * (REV pak čte buf[1] uvnitř pole). */
    if ( MZFrepo.buf == s_flash0 + FLASH0_SIZE - 1 ) MZFrepo.buf = s_flash0 + FLASH0_SIZE - 2;
    if ( MZFrepo.buf == s_rev_scratch + sizeof ( s_rev_scratch ) ) MZFrepo.buf = s_rev_scratch + sizeof ( s_rev_scratch ) - 1;
    MZFrepo.buf_count--;
    if ( MZFrepo.buf_count ) {
        MZFrepo.cmd_phase = phsDOUTRQ;
    } else {
        MZFrepo.cmd_phase = phsDONE;
    }
    return ret_val;
}


/**
 * @brief InputParams 0.26: příjem parametru podle g_param_format (B, S, X).
 *
 * Formát X (TCPSEND) délku nekontroluje (mez 252 B přidala 0.33): skončí, když
 * je načtená celá, nebo když by se do bufferu nevešla. Data delší než buffer
 * předává TCP až tcpsend_data(), které za konec buf_byte nečte.
 * @param phase phsSTART (příprava) nebo phsPARAM (bajt).
 * @param inputByte Bajt.
 * @return Počet zbývajících parametrů, -1 = přetečení.
 */
static int InputParams ( uint8_t phase, uint8_t inputByte ) {
    MZFrepo.cmd_phase = phsPARAMRQ;

    if ( phase == phsSTART ) {
        unsigned i;
        MZFrepo.sts_err = false;
        MZFrepo.buf = MZFrepo.buf_byte;
        MZFrepo.buf_count = PARAM_BUFFER_SIZE;
        for ( i = 0; i < strlen ( g_param_format ); i++ ) {
            if ( 'S' == g_param_format[i] ) MZFrepo.buf_count--;
        }
    } else {
        /* Odchylka: firmware zapisuje parametry na `buf`, kamkoli ukazuje (po
         * neznámém příkazu, který fázi nezměnil, i mimo buf_byte); emulátor
         * píše jen do buf_byte. [neověřeno, co karta pak dělá] */
        if ( MZFrepo.buf < MZFrepo.buf_byte || MZFrepo.buf >= MZFrepo.buf_byte + PARAM_BUFFER_SIZE ) return -1;
        if ( 'B' == g_param_format[0] ) {
            MZFrepo.buf[0] = inputByte;
            MZFrepo.buf++;
            MZFrepo.buf_count--;
            g_param_format++;
        } else if ( 'X' == g_param_format[0] ) {
            unsigned short len;
            MZFrepo.buf[0] = inputByte;
            MZFrepo.buf_count--;
            MZFrepo.buf++;
            len = (unsigned short) ( MZFrepo.buf_byte[0] | ( MZFrepo.buf_byte[1] << 8 ) );
            len &= 0x7FFF;
            if ( ( MZFrepo.buf - MZFrepo.buf_byte >= 2 )
                 && ( ( len + 2 >= sizeof ( MZFrepo.buf_byte ) ) || ( len + 2 <= MZFrepo.buf - MZFrepo.buf_byte ) ) ) {
                g_param_format++;
            }
        } else {
            if ( MZFrepo.cnv_cmd ) inputByte = ToSHASCII ( inputByte );
            if ( inputByte >= 0x20 ) {
                MZFrepo.buf[0] = inputByte;
                MZFrepo.buf_count--;
            } else {
                MZFrepo.buf[0] = '\x00';
                /* Odchylka: firmware posune ukazatel formátu i za jeho konec
                 * (parametry po neznámém příkazu, který fázi nezměnil); čte pak
                 * paměť za řetězcem. Tady ukazatel zůstane na konci formátu.
                 * [neověřeno, co karta pak dělá] */
                if ( g_param_format[0] ) g_param_format++;
            }
            MZFrepo.buf++;
        }
    }

    if ( !MZFrepo.buf_count ) return -1;
    return (int) strlen ( g_param_format );
}


/** @brief Mezibuffer TCPSEND pro data za koncem buf_byte (nejvýš 7FFFh B). */
static uint8_t s_tcpsend_tmp[0x8000];


/**
 * @brief TCPSEND: předá vrstvě TCP `len` bajtů dat od buf_byte[2].
 *
 * Firmware (`do_cmdTCPSEND`) předá `tcp_write` ukazatel `&buf_byte[2]` a délku
 * z parametru (bity 0 až 14) bez ohledu na velikost bufferu parametrů. Verze 0.26 délku v InputParams nekontroluje (mez 252 B přidala až 0.33), takže s délkou nad 253 B karta posílá i obsah paměti za bufferem; počet bajtů omezí jen `TCP_SND_BUF` (5840 B, větší zápis lwIP odmítne a firmware chybu zahodí).
 * Emulátor počet bajtů zachová, ale nikdy nečte za konec buf_byte: bajty, které
 * by karta brala z paměti za bufferem, nahradí 00h (obsah RAM karty za
 * bufferem neznáme; odchylka [neověřeno], devdoc/unicard/firmware-moduly.md).
 *
 * @param len Počet bajtů dat (0 až 7FFFh).
 * @param now Nenulové = hned odeslat (bit 15 parametru).
 *
 * Vedlejší efekty: zápis do s_tcpsend_tmp, když data přesahují buf_byte.
 * Volá se jen z vlákna emulátoru (jako ostatní příkazy repozitáře).
 */
static void tcpsend_data ( unsigned len, int now ) {
    const unsigned avail = (unsigned) sizeof ( MZFrepo.buf_byte ) - 2u;
    if ( len > sizeof ( s_tcpsend_tmp ) ) len = (unsigned) sizeof ( s_tcpsend_tmp );
    if ( len <= avail ) {
        uc3_026_net_tcp_send ( &MZFrepo.buf_byte[2], len, now );
        return;
    }
    memcpy ( s_tcpsend_tmp, &MZFrepo.buf_byte[2], avail );
    memset ( &s_tcpsend_tmp[avail], 0x00, len - avail );
    uc3_026_net_tcp_send ( s_tcpsend_tmp, len, now );
}


/** @brief CloseDir: memset(&MZFrepo.dh, 0, sizeof(DIR)). */
static void CloseDir ( void ) {
    unicard_ff_closedir ( &MZFrepo.dh );
}


/* ------------------------------------------------------------------------
 * Příkazy
 * ------------------------------------------------------------------------ */

/** @brief do_cmdUSARTBPS (sériový port karty se neemuluje; parametry se přijmou). @param cmd_phase Fáze. */
static void do_cmdUSARTBPS ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "BBBB";
        InputParams ( cmd_phase, 0 );
    } else {
        MZFrepo.cmd_phase = phsDONE;
        MZFrepo.sts_err = false;
    }
}


/**
 * @brief Jsou registry s_rtc platné datum a čas kalendáře (BCD číslice, rozsahy, den v měsíci)?
 * @return 1 ano (lze je držet jako posun proti hostiteli), 0 ne.
 */
static int rtc_regs_valid ( void ) {
    const uint8_t f[6] = { s_rtc.sec, s_rtc.min, (uint8_t) ( s_rtc.hour & 0x3F ), (uint8_t) ( s_rtc.date & 0x3F ),
                           (uint8_t) ( s_rtc.month_wd & 0x1F ), s_rtc.year };
    for ( unsigned i = 0; i < 6; i++ ) {
        if ( ( ( f[i] & 0x0F ) > 9 ) || ( ( f[i] >> 4 ) > 9 ) ) return 0;
    }
    if ( s_rtc.hour & 0x40 ) return 0;
    const int se = rtc_bcd2_to_byte ( f[0] ), mi = rtc_bcd2_to_byte ( f[1] ), h = rtc_bcd2_to_byte ( f[2] );
    const int d = rtc_bcd2_to_byte ( f[3] ), mo = rtc_bcd2_to_byte ( f[4] ), y = 2000 + rtc_bcd2_to_byte ( f[5] );
    if ( se > 59 || mi > 59 || h > 23 || mo < 1 || mo > 12 || d < 1 ) return 0;
    return d <= g_date_get_days_in_month ( (GDateMonth) mo, (GDateYear) y );
}


/**
 * @brief do_cmdRTCSET 0.26 (RTCSETD, RTCSETT) bez kontroly hodnot, jako RTC_SetDate / RTC_SetTime ve formátu BIN.
 *
 * Datum: rok `bajt + 1980 - 2000` jako uint8_t (1980 až 1999 přeteče na 236 až
 * 255), den v týdnu 0; měsíc s bitem 4 StdPeriph upraví na `(m & ~10h) + 0Ah`;
 * hodnoty jdou přes RTC_ByteToBcd2 a do RTC_DR s maskou 00FFFF3Fh (den 6 bitů,
 * vyšší bity BCD měsíce padnou do dne v týdnu). Čas: RTC_TR s maskou 007F7F7Fh
 * (minuta 99 -> 19h). Platný výsledek se drží jako posun proti hostiteli,
 * neplatný v registrech (s_rtc, rtc_tick()). Ověřeno měřením vývojáře firmwaru
 * (mail 2026-12-08): rok 1999 -> 2095, 1980 -> 2076, den 45 -> 05, minuta 99 -> 19,
 * 31.02. čte karta jako 31.02. Výsledek je vždy OK.
 * @param cmd_phase Fáze.
 */
static void do_cmdRTCSET ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "BBB";
        InputParams ( cmd_phase, 0 );
    } else {
        MZFrepo.cmd_phase = phsDONE;
        const uint8_t *b = MZFrepo.buf_byte;
        rtc_regs_now ( );
        if ( g_rtc_set_date ) {
            uint8_t mo = b[1];
            if ( mo & 0x10 ) mo = (uint8_t) ( ( mo & (uint8_t) ~0x10 ) + 0x0A );
            s_rtc.date = rtc_byte_to_bcd2 ( b[0] ) & 0x3F;
            s_rtc.month_wd = rtc_byte_to_bcd2 ( mo );       /* RTC_WeekDay 0 */
            s_rtc.year = rtc_byte_to_bcd2 ( (uint8_t) ( b[2] + 1980 - 2000 ) );
        } else {
            s_rtc.hour = rtc_byte_to_bcd2 ( b[0] ) & 0x7F;
            s_rtc.min = rtc_byte_to_bcd2 ( b[1] ) & 0x7F;
            s_rtc.sec = rtc_byte_to_bcd2 ( b[2] ) & 0x7F;
        }
        if ( rtc_regs_valid ( ) ) {
            s_rtc.raw = 0;
            rtc_set ( 2000 + rtc_bcd2_to_byte ( s_rtc.year ), rtc_bcd2_to_byte ( s_rtc.month_wd & 0x1F ),
                      rtc_bcd2_to_byte ( s_rtc.date ), rtc_bcd2_to_byte ( s_rtc.hour ),
                      rtc_bcd2_to_byte ( s_rtc.min ), rtc_bcd2_to_byte ( s_rtc.sec ) );
        } else {
            s_rtc.raw = 1;
            s_rtc.ref = unicard_read_rtc_utc ( );
        }
        MZFrepo.sts_err = false;
    }
}


/**
 * @brief do_cmdCLOSE 0.26: cache, f_sync, f_close.
 *
 * Chyba f_sync nebo f_close vrátí chybu a soubor nechá otevřený (bez
 * vynulování FIL a režimu). Chyba zápisu cache se ignoruje.
 * @return RETURN_EMU_OK (0) / RETURN_EMU_ERR (1).
 */
static uint8_t do_cmdCLOSE ( void ) {
    if ( MZFrepo.fh.fs ) {
        emu_RAMDISC_fsync ( );
        MZFrepo.ff_res = (uint8_t) unicard_ff_sync ( &MZFrepo.fh );
        if ( FR_OK != MZFrepo.ff_res ) return 1;
        MZFrepo.ff_res = (uint8_t) unicard_ff_close ( &MZFrepo.fh );
        if ( FR_OK != MZFrepo.ff_res ) return 1;
    }
    /* memset(&MZFrepo.fh, 0, sizeof(FIL)) */
    unicard_ff_fil_forget ( &MZFrepo.fh );
    MZFrepo.file_mode = 0x00;
    MZFrepo.sts_err = false;
    return 0;
}


/**
 * @brief do_cmdSEEK 0.26: f_lseek na FIL, proud klienta (`offset`) se nemění (Q1).
 *
 * Režim 1 od f_size, režimy 2 a 3 od f_tell (ukazatel FatFs po práci cache,
 * ne pozice klienta). U souboru pro zápis f_lseek za konec soubor prodlouží
 * (SIZE, bit EOF). Bez souboru FR_INVALID_OBJECT; režim nad 3 ERROR bez kódu.
 * @param cmd_phase Fáze.
 */
static void do_cmdSEEK ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "BBBBB";
        InputParams ( cmd_phase, 0 );
    } else {
        uint32_t offset;
        MZFrepo.cmd_phase = phsDONE;
        if ( 3 < MZFrepo.buf_byte[0] ) return;
        offset = (uint32_t) MZFrepo.buf_byte[1] | ( (uint32_t) MZFrepo.buf_byte[2] << 8 ) | ( (uint32_t) MZFrepo.buf_byte[3] << 16 ) | ( (uint32_t) MZFrepo.buf_byte[4] << 24 );
        switch ( MZFrepo.buf_byte[0] ) {
            case 1: offset = MZFrepo.fh.objsize - offset; break;
            case 2: offset = MZFrepo.fh.fptr + offset; break;
            case 3: offset = MZFrepo.fh.fptr - offset; break;
        }
        MZFrepo.ff_res = (uint8_t) unicard_ff_lseek ( &MZFrepo.fh, offset );
        if ( FR_OK != MZFrepo.ff_res ) return;
        MZFrepo.sts_err = false;
    }
}


/**
 * @brief do_cmdOPEN 0.26.
 *
 * START zavře jen adresář. PARAMOK otevře soubor přes dosud otevřený FIL bez
 * f_close (Q5: neuložená cache a velikost předchozího souboru se ztratí,
 * unicard_ff_fil_abandon()), režimem `režim & DFh` bez přidaného FA_READ (Q7).
 * Adresa stránky (`addr`) a zbytek bufferu za koncem souboru zůstanou po
 * předchozím souboru. Chyba čtení první stránky (soubor jen pro zápis,
 * neprázdný) nechá soubor otevřený se stavem ERROR.
 * @param cmd_phase Fáze.
 */
static void do_cmdOPEN ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        CloseDir ( );
        g_param_format = "BS";
        InputParams ( cmd_phase, 0 );
    } else {
        MZFrepo.cmd_phase = phsDONE;
        MZFrepo.buf = MZFrepo.buf_byte + 1;
        MZFrepo.file_mode = MZFrepo.buf_byte[0];
        if ( MZFrepo.fh.fs ) unicard_ff_fil_abandon ( &MZFrepo.fh );
        MZFrepo.ff_res = (uint8_t) unicard_ff_open ( &g_vol, &MZFrepo.fh, (char*) MZFrepo.buf, MZFrepo.file_mode & 0xdf );
        if ( FR_OK != MZFrepo.ff_res ) return;
        MZFrepo.dirty = 0;
        MZFrepo.offset = 0;
        MZFrepo.buff_id = 0;
        MZFrepo.preread_ready = 0;
        {
            uint32_t s1;
            if ( MZFrepo.fh.objsize > 0 ) {
                MZFrepo.ff_res = (uint8_t) unicard_ff_read ( &MZFrepo.fh, &REPODISK[MZFrepo.buff_id], REPO_BUF_SIZE, &s1 );
                if ( FR_OK != MZFrepo.ff_res ) return;
            }
        }
        MZFrepo.sts_err = false;
    }
}


/**
 * @brief do_cmdREADDIR 0.26 (READDIR, FILELIST, NEXT).
 *
 * Záznam READDIR: 22 bajtů FILINFO, bajt 22 = strlen(fname), bajty 23 až 54
 * se nezapíší (Q2: zůstane předchozí obsah filebuf_byte, typicky zbytek
 * záznamu FILELIST nebo nuly po startu). Chyba f_readdir adresář nezavře
 * a nechá počet bajtů záznamu (Q10).
 * @param cmd_phase Fáze.
 */
static void do_cmdREADDIR ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        do_cmdCLOSE ( );
        g_param_format = "S";
        InputParams ( cmd_phase, 0 );
    } else if ( phsPARAMOK == cmd_phase ) {
        MZFrepo.cmd_phase = phsDONE;
        MZFrepo.ff_res = (uint8_t) unicard_ff_opendir ( &g_vol, &MZFrepo.dh, (char*) MZFrepo.buf_byte );
        if ( FR_OK != MZFrepo.ff_res ) return;
        do_cmdREADDIR ( phsWORK );
    } else {
        st_UNICARD_FF_FILINFO finfo;
        MZFrepo.cmd = g_dir_filelist_mode ? cmdFILELIST : cmdREADDIR;
        MZFrepo.cmd_phase = phsDONE;

        for (;; ) {
            MZFrepo.ff_res = (uint8_t) unicard_ff_readdir ( &MZFrepo.dh, &finfo );
            if ( FR_OK != MZFrepo.ff_res ) return;
            /* vynechat "." (FatFs R0.13a ho stejně nevrací) */
            if ( ( finfo.fname[0] == '.' ) && ( finfo.fname[1] == '\x00' ) ) continue;
            break;
        }
        MZFrepo.sts_err = false;
        if ( finfo.fname[0] == '\x00' ) {
            CloseDir ( );
            return;
        }
        if ( false == g_dir_filelist_mode ) {
            unicard_ff_filinfo_pack22 ( &finfo, MZFrepo.filebuf_byte );
            MZFrepo.filebuf_byte[22] = (uint8_t) strlen ( finfo.fname );
            MZFrepo.filebuf_count = 23 + FF_MAX_LFN;
            MZFrepo.filebuf = MZFrepo.filebuf_byte;
        } else {
            char s_len[20];
            long2dec ( finfo.fsize, s_len );
            strcpy ( (char*) MZFrepo.filebuf_byte, finfo.fname );
            if ( 0x10 == ( finfo.fattrib & 0x10 ) ) strcat ( (char*) MZFrepo.filebuf_byte, "/" );
            strcat ( (char*) MZFrepo.filebuf_byte, "\x0d" );
            strcat ( (char*) MZFrepo.filebuf_byte, s_len );
            strcat ( (char*) MZFrepo.filebuf_byte, "\x0d" );
            MZFrepo.filebuf_count = (uint8_t) strlen ( (char*) MZFrepo.filebuf_byte );
        }
        MZFrepo.filebuf = MZFrepo.filebuf_byte;
    }
}


/**
 * @brief Jednoduchý příkaz s jedním řetězcem (CHDIR, UNLINK, MKDIR): START přijme parametr, PARAMOK zavolá `fn`.
 * @param cmd_phase Fáze.
 * @param fn Operace FatFs nad svazkem a cestou z buf_byte.
 */
static void do_cmd_path ( uint8_t cmd_phase, FRESULT ( *fn ) ( st_UNICARD_FF*, const char* ) ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "S";
        InputParams ( cmd_phase, 0 );
    } else {
        MZFrepo.cmd_phase = phsDONE;
        MZFrepo.ff_res = (uint8_t) fn ( &g_vol, (char*) MZFrepo.buf_byte );
        if ( FR_OK != MZFrepo.ff_res ) return;
        MZFrepo.sts_err = false;
    }
}


/** @brief do_cmdRENAME. @param cmd_phase Fáze. */
static void do_cmdRENAME ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "SS";
        InputParams ( cmd_phase, 0 );
    } else {
        MZFrepo.cmd_phase = phsDONE;
        MZFrepo.buf = MZFrepo.buf_byte + strlen ( (char*) MZFrepo.buf_byte ) + 1;
        MZFrepo.ff_res = (uint8_t) unicard_ff_rename ( &g_vol, (char*) MZFrepo.buf_byte, (char*) MZFrepo.buf );
        if ( FR_OK != MZFrepo.ff_res ) return;
        MZFrepo.sts_err = false;
    }
}


/** @brief utils.c getint. @param s Text. @param i Číslo. @return Za číslem (a mezerami), NULL = není číslo. */
static char* getint ( char *s, int *i ) {
    *i = 0;
    while ( *s == ' ' ) s++;
    if ( ( *s < '0' ) || ( *s > '9' ) ) return 0;
    while ( ( *s >= '0' ) && ( *s <= '9' ) ) {
        *i = *i * 10 + ( *s ) - '0';
        s++;
    }
    while ( *s == ' ' ) s++;
    return s;
}


/**
 * @brief utils.c str2datetime: "d.m.r h:m:s" nebo "r-m-d h:m:s".
 * @param buf Text.
 * @param[out] date Den, měsíc, rok - 2000.
 * @param[out] tm Hodina, minuta, sekunda.
 * @return Za časem, NULL = chyba.
 */
static char* str2datetime ( char *buf, int date[3], int tm[3] ) {
    int n;
    char sep = '.';
    buf = getint ( buf, &n );
    if ( !buf ) return 0;
    if ( n > 0 && n <= 31 ) {
        date[0] = n;
    } else if ( n >= 2000 && n < 2100 ) {
        date[2] = n - 2000;
        sep = '-';
    } else
        return 0;
    if ( *buf++ != sep ) return 0;
    buf = getint ( buf, &n );
    if ( !buf || ( n < 1 ) || ( n > 12 ) ) return 0;
    date[1] = n;
    if ( *buf++ != sep ) return 0;
    buf = getint ( buf, &n );
    if ( !buf ) return 0;
    if ( sep == '.' ) {
        if ( n >= 2000 && n < 2100 ) date[2] = n - 2000;
        else return 0;
    } else if ( n > 0 && n <= 31 ) {
        date[0] = n;
    } else
        return 0;
    buf = getint ( buf, &n );
    if ( !buf || ( n < 0 ) || ( n > 23 ) ) return 0;
    tm[0] = n;
    if ( *buf++ != ':' ) return 0;
    buf = getint ( buf, &n );
    if ( !buf || ( n < 0 ) || ( n > 59 ) ) return 0;
    tm[1] = n;
    if ( *buf++ != ':' ) return 0;
    buf = getint ( buf, &n );
    if ( !buf || ( n < 0 ) || ( n > 59 ) ) return 0;
    tm[2] = n;
    return buf;
}


/** @brief do_cmdUTIME: 6 bajtů se ignoruje, datum z textu. @param cmd_phase Fáze. */
static void do_cmdUTIME ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "BBBBBBS";
        InputParams ( cmd_phase, 0 );
    } else {
        int d[3] = { 0, 0, 0 }, t[3] = { 0, 0, 0 };
        char *buf = str2datetime ( (char*) MZFrepo.buf_byte + 6, d, t );
        MZFrepo.cmd_phase = phsDONE;
        if ( buf ) {
            uint16_t fdate = (uint16_t) ( ( ( d[2] + 2000 - 1980 ) * 512U ) | d[1] * 32U | d[0] );
            uint16_t ftime = (uint16_t) ( t[0] * 2048U | t[1] * 32U | t[2] / 2U );
            while ( *buf == ' ' ) buf++;
            MZFrepo.ff_res = (uint8_t) unicard_ff_utime ( &g_vol, buf, fdate, ftime );
            if ( FR_OK != MZFrepo.ff_res ) return;
            MZFrepo.sts_err = false;
        }
    }
}


/** @brief do_cmdCHMOD. @param cmd_phase Fáze. */
static void do_cmdCHMOD ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "BBS";
        InputParams ( cmd_phase, 0 );
    } else {
        MZFrepo.cmd_phase = phsDONE;
        MZFrepo.buf = MZFrepo.buf_byte + 2;
        MZFrepo.ff_res = (uint8_t) unicard_ff_chmod ( &g_vol, (char*) MZFrepo.buf, MZFrepo.buf_byte[0], MZFrepo.buf_byte[1] );
        if ( FR_OK != MZFrepo.ff_res ) return;
        MZFrepo.sts_err = false;
    }
}


/**
 * @brief do_cmdSTAT 0.26: 22 bajtů FILINFO a délka jména; jméno (bajty 23 až 54) se nezapíše (Q2).
 *
 * V bajtech 23 až 54 zůstane obsah buf_byte: zbytek parametru (cesty) nebo
 * dřívějšího výstupu.
 * @param cmd_phase Fáze.
 */
static void do_cmdSTAT ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "S";
        InputParams ( cmd_phase, 0 );
    } else {
        st_UNICARD_FF_FILINFO finfo;
        MZFrepo.cmd_phase = phsDONE;
        MZFrepo.ff_res = (uint8_t) unicard_ff_stat ( &g_vol, (char*) MZFrepo.buf_byte, &finfo );
        if ( FR_OK != MZFrepo.ff_res ) return;
        unicard_ff_filinfo_pack22 ( &finfo, MZFrepo.buf_byte );
        MZFrepo.buf_byte[22] = (uint8_t) strlen ( finfo.fname );
        MZFrepo.buf_count = 23 + FF_MAX_LFN;
        MZFrepo.buf = MZFrepo.buf_byte;
        MZFrepo.cmd_phase = phsDOUTRQ;
        MZFrepo.sts_err = false;
    }
}


/** @brief do_cmdGETFREE. @param cmd_phase Fáze. */
static void do_cmdGETFREE ( uint8_t cmd_phase ) {
    uint32_t tot_sect, fre_sect;
    if ( phsSTART == cmd_phase ) {
        MZFrepo.ff_res = (uint8_t) unicard_ff_getfree ( &g_vol, &tot_sect, &fre_sect );
        if ( FR_OK != MZFrepo.ff_res ) {
            MZFrepo.cmd_phase = phsDONE;
            return;
        }
        for ( int i = 0; i < 4; i++ ) {
            MZFrepo.buf_byte[i] = (uint8_t) ( tot_sect >> ( 8 * i ) );
            MZFrepo.buf_byte[4 + i] = (uint8_t) ( fre_sect >> ( 8 * i ) );
        }
        MZFrepo.buf = MZFrepo.buf_byte;
        MZFrepo.buf_count = 8;
        MZFrepo.cmd_phase = phsDOUTRQ;
        MZFrepo.sts_err = false;
    }
}


/* ------------------------------------------------------------------------
 * MOUNT a jednotky za kartou
 * ------------------------------------------------------------------------ */

/**
 * @brief Jednotky karty napojené na zařízení emulátoru (E9b, jako E4b u 0.37).
 *
 * `fdc_owned`: mechaniky řadiče FDC obsazené kartou (cfg při zapnutí nebo
 * MOUNT); při odpojení karty se vrátí obrazu uživatele. `qd`: obraz Quick
 * Disku karty relativně ke kořeni SD ("" = bez obrazu; MZ-700 v mechanice
 * emulátoru, MZ-1500 ve druhé mechanice na 74h, viz units_qd_init());
 * `qd_card`: jeho cesta na kartě pro výměnu strany (qd_reopen()).
 * `ramdisk`: MZ-1R18 nese obraz karty. Vše je ve stavu
 * karty ve snapshotu.
 */
static struct {
    uint8_t fdc_owned;          /**< Bity 0 až 3: mechanika obsazená kartou. */
    char qd[256];               /**< Obraz QD karty relativně ke kořeni SD (jména hostitele). */
    char qd_card[100];          /**< Cesta obrazu QD na kartě z `qd.cfg` (`QDisc.path`, emu_QD_reopen() ji mění), "" = žádná. */
    uint8_t ramdisk;            /**< 1 = poslední připojení obrazu karty (`ramdisc.cfg`) uspělo. Jen informace ve stavu karty: snapshot ho obnoví i tam, kde overlay chybí nebo je jiný, proto o odpojení a zápisu rozhoduje vrstva RAM disku (overlay), ne tento příznak (E23). */
} s_units;


/**
 * @brief Odpočet výměny obrazu Quick Disku karty (emu_QD.c `QDchangeTimeout`, main.c `CHANGE_TIME`).
 *
 * `wr5b`: kopie WR5 kanálu B v kartě (`Z80SIOregsB[5]`; nuluje ji jen
 * emu_QD_init, units_qd_init()), motor je bit 7. `change_time`: sekundy
 * z `QD_CHANGE` v `/unicard/unicard.cfg` při zapnutí (výchozí 3).
 * `timeout`: zbývající snímky do emu_QD_reopen() (0 = neběží). `nomedia`:
 * výměna obrazu selhala a karta nemá otevřený soubor (`QDisc.ready` = 0), ale
 * porty drží dál (qd_no_medium()); ruší ho emu_QD_init a úspěšná výměna.
 * `last_pos`: `QDisc.offset` při posledním vypnutí motoru (firmware ho při
 * vypnutí nemění, hlava emulátoru se vrací na začátek). Vše je ve stavu
 * karty ve snapshotu (od verze bloku 5, `nomedia`, `last_pos` a obsah
 * média od verze 6).
 */
static struct {
    uint8_t wr5b;               /**< Kopie WR5 kanálu B (bit 7 = motor). */
    uint32_t change_time;       /**< CHANGE_TIME v sekundách (> 0). */
    uint32_t timeout;           /**< QDchangeTimeout ve snímcích MZ. */
    uint8_t nomedia;            /**< 1 = Quick Disk karty bez souboru po neúspěšné výměně. */
    uint32_t last_pos;          /**< `QDisc.offset` při vypnutí motoru (stránka bufferu karty). */
} s_qdc;


/** @brief Velikost stránky bufferu Quick Disku karty (emu_QD.c `QDiscBuffer`, 512 B). */
#define QD_CARD_PAGE 0x200u

/** @brief Horní mez velikosti média bez souboru ve stavu karty (ochrana proti chybnému bloku). */
#define QD_NOMEDIA_MAX 0x40000u


static void units_qd_set_rel ( const char *host );


/**
 * @brief Quick Disk karty je na portech Quick Disku emulátoru (0F4h až 0F7h)?
 *
 * emu_QD.c `0b8374c` ř. 25-27: sestavení `MZ1500` definuje `SW_EMU_QD`, karta
 * má Quick Disk na 74h až 77h (vestavěná mechanika MZ-1500 zůstává na 0F4h
 * až 0F7h, obě koexistují); porty karta registruje jen s otevřeným obrazem
 * (ř. 269-275). Emulátor: druhá mechanika (unicard_host_qd_aux_attach()).
 * MZ-700 (`MZ700_ONLY`): 0F4h až 0F7h, mechanika emulátoru.
 * @return 1 = MZ-700, 0 = MZ-1500.
 */
static int units_qd_on_f4 ( void ) {
    return ( g_mzarch_platform_numeric == 700 ) ? 1 : 0;
}


/**
 * @brief Přečte cestu z konfigurace jednotky (FDC_setFDfromCFG, emu_*_init).
 * @param cfg Cesta ke cfg.
 * @param path Výstup (aspoň 100 B), nejvýš 98 bajtů souboru.
 * @return 1 = přečteno, 0 = cfg nejde otevřít nebo číst.
 */
static int unit_cfg_path ( const char *cfg, char path[100] ) {
    st_UNICARD_FF_FIL fh;
    uint32_t n = 0;
    memset ( &fh, 0, sizeof ( fh ) );
    if ( FR_OK != unicard_ff_open ( &g_vol, &fh, cfg, FA_READ ) ) return 0;
    if ( FR_OK != unicard_ff_read ( &fh, path, 98, &n ) ) {
        unicard_ff_close ( &fh );
        return 0;
    }
    unicard_ff_close ( &fh );
    path[n] = 0;
    return 1;
}


/**
 * @brief Úplná cesta na hostiteli pro cestu na kartě.
 * @param path Cesta na kartě (FatFs).
 * @return Nová cesta (g_free), NULL = nejde.
 */
static char* unit_host ( const char *path ) {
    char *host = NULL;
    if ( FR_OK != unicard_ff_host_path ( &g_vol, path, &host ) ) {
        g_free ( host );
        return NULL;
    }
    return host;
}


/**
 * @brief emu_QD_init 0.26 (emu_QD.c `0b8374c` ř. 194-285): Quick Disk karty podle `qd.cfg`.
 *
 * Bez cfg nebo s obrazem, který nejde otevřít pro čtení i zápis, je jednotka
 * prázdná (výsledek 0, porty Quick Disku karta nemá). MZ-700: obraz se vloží
 * do Quick Disku emulátoru místo zavaděče (unicard_host_qd_attach()), bez
 * obrazu tam je zase zavaděč. MZ-1500: Quick Disk karty je na 74h až 77h
 * (units_qd_on_f4()), obraz se vloží do druhé mechaniky emulátoru
 * (unicard_host_qd_aux_attach()), bez obrazu jsou porty volné; SIO a hlava
 * jsou po každém volání ve stavu po inicializaci (emu_QD_init). Odchylka (jako 0.37): soubor kratší než QDISK_SIZE
 * firmware prodlouží zápisem, emulátor obraz nemění.
 * @return 1 = obraz připojený, -1 = bez obrazu.
 */
static int units_qd_init ( void ) {
    char path[100];
    st_UNICARD_FF_FIL img;
    memset ( &img, 0, sizeof ( img ) );
    char *host = NULL;
    int ok = 0;
    /* emu_QD_init: kopie WR5 kanálu B a odpočet výměny obrazu na nulu (E9d) */
    s_qdc.wr5b = 0;
    s_qdc.timeout = 0;
    s_qdc.nomedia = 0;
    s_qdc.last_pos = 0;
    s_units.qd_card[0] = 0;
    if ( unit_cfg_path ( "/unicard/qd.cfg", path ) ) {
        g_strlcpy ( s_units.qd_card, path, sizeof ( s_units.qd_card ) );
        if ( FR_OK == unicard_ff_open_unit ( &g_vol, &img, path ) ) {
            unicard_ff_fil_forget ( &img );
            ok = 1;
            host = unit_host ( path );
        }
    }
    char old[256];
    g_strlcpy ( old, s_units.qd, sizeof ( old ) );
    units_qd_set_rel ( host );
    if ( units_qd_on_f4 ( ) ) {
        if ( s_units.qd[0] || old[0] ) unicard_host_qd_attach ( s_units.qd[0] ? host : NULL );
    } else {
        /* emu_QD_init vždy znovu: SIO po inicializaci, porty jen s obrazem */
        if ( !unicard_host_qd_aux_attach ( s_units.qd[0] ? host : NULL ) ) s_units.qd[0] = 0;
    }
    g_free ( host );
    return ok ? 1 : -1;
}


/**
 * @brief emu_RAMDISC_init 0.26 (emu_RAMDISC.c `0b8374c`): RAM disk karty podle `ramdisc.cfg`.
 *
 * Obraz pro čtení i zápis, jinak jen pro čtení; aspoň 64 KB; maska bank podle
 * velikosti. Připojí se jako MZ-1R18 emulátoru (unicard_host_ramdisk_attach())
 * se zápisem jako karta 0.26 (bez cache 0.35+): jedna stránka 512 B, změněná
 * se zapíše při přístupu na jinou stránku a po 1 s klidu (`rd_write1`,
 * `emu_RAMDISC_seek`, `emu_RAMDISC_timeout`, FRAMES_PER_SECOND); odpočet
 * v snímcích MZ za 1 s (GDGCLK_BASE / VIDEO_SCREEN_TICKS). Bez `ramdisc.cfg`
 * se MZ-1R18 vrátí uživateli. Když nový obraz připojit nejde, zůstane
 * dosavadní obraz karty aktivní (E23 N04; FW by RAM disk z portů odebral).
 * @return 1 = obraz připojený, -1 = bez nového obrazu (chyba MOUNT).
 */
static int units_ramdisk_init ( void ) {
    char path[100];
    st_UNICARD_FF_FIL img;
    memset ( &img, 0, sizeof ( img ) );
    int ok = 0;
    int have_cfg = 0;
    if ( unit_cfg_path ( "/unicard/ramdisc.cfg", path ) ) {
        have_cfg = 1;
        int ro = 0;
        FRESULT fr = unicard_ff_open_unit ( &g_vol, &img, path );
        if ( FR_OK != fr ) {
            ro = 1;
            fr = unicard_ff_open ( &g_vol, &img, path, FA_READ );
        }
        if ( FR_OK == fr ) {
            uint32_t sz = img.objsize;
            unicard_ff_fil_forget ( &img );
            if ( sz >= 0x00010000 ) {
                unsigned mask;
                if ( sz < 0x00020000 ) mask = 0x00;
                else if ( sz < 0x00040000 ) mask = 0x01;
                else if ( sz < 0x00080000 ) mask = 0x03;
                else if ( sz < 0x00100000 ) mask = 0x07;
                else if ( sz < 0x00200000 ) mask = 0x0F;
                else if ( sz < 0x00400000 ) mask = 0x1F;
                else if ( sz < 0x00800000 ) mask = 0x3F;
                else if ( sz < 0x01000000 ) mask = 0x7F;
                else mask = 0xFF;
                char *host = unit_host ( path );
                ok = host ? unicard_host_ramdisk_attach ( host, mask, ro ) : 0;
                g_free ( host );
                if ( ok ) unicard_host_ramdisk_writeback ( 1, (unsigned) ( GDGCLK_BASE / VIDEO_SCREEN_TICKS ) );
            }
        }
    }
    if ( !ok ) {
        /* Výslovné odpojení (ramdisc.cfg chybí, MOUNT 4 s prázdnou cestou):
         * MZ-1R18 se vrátí uživateli. Neúspěšná výměna (obraz nejde otevřít,
         * je menší než 64 KB, nejde přečíst nebo dosavadní obraz nejde uložit)
         * dosavadní obraz nechá aktivní (E23 N04, invariant 4; odchylka: FW
         * po chybě otevření RAM disk z portů odebere). */
        if ( !have_cfg ) {
            unicard_host_ramdisk_attach ( NULL, 0, 0 );
            s_units.ramdisk = 0;
        }
    } else {
        s_units.ramdisk = 1;
    }
    return ok ? 1 : -1;
}


/**
 * @brief Otevře se obraz jednotky podle cfg pro čtení i zápis?
 * @param cfg Cesta ke cfg.
 * @return 1 ano, 0 ne.
 */
static int unit_image_opens ( const char *cfg ) {
    char path[100];
    st_UNICARD_FF_FIL img;
    memset ( &img, 0, sizeof ( img ) );
    if ( !unit_cfg_path ( cfg, path ) ) return 0;
    if ( FR_OK != unicard_ff_open_unit ( &g_vol, &img, path ) ) return 0;
    unicard_ff_fil_forget ( &img );
    return 1;
}


/**
 * @brief reload_FDD (FDC_setFDfromCFG 0.26, emu_FDC.c beze změny do 0.37).
 *
 * Jednotky 0 až 3: mechanika obsazená kartou se vysune, cesta z `fdN.cfg`
 * (bez `/` na začátku se doplní) se otevře pro čtení i zápis a obraz se vloží
 * do řadiče FDC emulátoru (odchylka R4: řadič karty emu_FDC.c se neemuluje).
 * Když se obraz otevřít nepodaří (chybí `fdN.cfg` nebo soubor), stav jednotky
 * zůstane jako ve firmwaru (`fdc_owned`, výsledek -1), ale mechaniku dostane
 * zpět uživatel (unicard_host_fdc_release(), E24b G2). Totéž platí, když se
 * soubor na SD otevře, ale emulátor obraz vložit nedokáže (neplatný DSK,
 * cesta hostitele, E24c D): výsledek je 1 jako ve firmwaru.
 * Jednotka 4: RAM disk (units_ramdisk_init()), 5: Quick Disk (units_qd_init()).
 * Jednotky 6 (EMM) a 7 (SASI) emulátor nemá: zjistí se jen, jestli se obraz
 * otevře (odchylka, OTAZKY E4b-2).
 * @param unit Jednotka 0 až 7.
 * @return 1 = připojeno, -1 = chyba (i prázdná jednotka), -2 = mechanika
 *         uživatele má změny, které nejde uložit (karta ji nepřevzala).
 */
static int reload_unit ( uint8_t unit ) {
    static const char *name[8] = { "fd0", "fd1", "fd2", "fd3", "ramdisc", "qd", "emm", "sasi" };
    char cfg[24], path[100];
    st_UNICARD_FF_FIL img;
    memset ( &img, 0, sizeof ( img ) );
    snprintf ( cfg, sizeof ( cfg ), "/unicard/%s.cfg", name[unit & 7] );

    if ( unit < 4 ) {
        s_units.fdc_owned |= (uint8_t) ( 1u << unit );
        /* Mechanika uživatele se změnami, které nejde uložit: karta ji
         * nepřevezme, nic se nemění a MOUNT skončí chybou i s prázdnou
         * cestou (-2; media-unsaved M1, M1b; odchylka emulátoru, firmware
         * mechaniku hostitele nezná). cfg zapsaný příkazem zůstane na SD
         * jako ve firmwaru, karta ho zkusí znovu při dalším zapnutí. */
        if ( unicard_fdc_mount_host ( unit, NULL ) < 0 ) return -2;
        /* bez obrazu karty mechaniku dostane zpět uživatel (E24b G2) */
        if ( !unit_cfg_path ( cfg, path ) ) {
            unicard_host_fdc_release ( unit );
            return -1;
        }
        if ( path[0] != '/' ) {
            memmove ( &path[1], path, strlen ( path ) + 1 );
            path[0] = '/';
        }
        if ( FR_OK != unicard_ff_open_unit ( &g_vol, &img, path ) ) {
            unicard_host_fdc_release ( unit );
            return -1;
        }
        unicard_ff_fil_forget ( &img );
        /* Obraz karty, který nejde otevřít (cesta hostitele, neplatný DSK):
         * mechaniku dostane zpět uživatel, stav firmwaru zůstává podle
         * firmwaru (E24c D; nepovedené vložení vrací unicard_fdc_mount_host()). */
        char *host = NULL;
        if ( FR_OK == unicard_ff_host_path ( &g_vol, path, &host ) ) {
            unicard_fdc_mount_host ( unit, host );
        } else {
            unicard_host_fdc_release ( unit );
        }
        g_free ( host );
        return 1;
    }
    if ( unit == 4 ) return units_ramdisk_init ( );
    if ( unit == 5 ) return units_qd_init ( );
    return unit_image_opens ( cfg ) ? 1 : -1;
}


/* ------------------------------------------------------------------------
 * Výměna obrazu Quick Disku karty (emu_QD.c `0b8374c` emu_QD_reopen,
 * emu_QD_timeout, motor ve WR5 kanálu B; main.c INI_init, QD_CHANGE; E9d).
 * Kopie kódu modulu uc3_037 s rozdíly verze 0.26 (konfigurace, buffer cesty,
 * mechanika podle stroje).
 * ------------------------------------------------------------------------ */

/** @brief main.c is_alphanum (bajty nad 7Fh nejsou: char karty je bez znaménka). @param c Znak. @return 1 ano. */
static int qdc_is_alphanum ( char c ) {
    return ( ( c >= 'A' ) && ( c <= 'Z' ) ) || ( ( c >= 'a' ) && ( c <= 'z' ) ) || ( ( c >= '0' ) && ( c <= '9' ) ) || ( c == '_' );
}


/** @brief main.c is_comment. @param c Znak. @return 1 ano. */
static int qdc_is_comment ( char c ) {
    return ( c == '#' ) || ( c == ';' );
}


/** @brief Sekce INI (main.c INI_SECTION_*). */
enum { QDC_SECTION_MZ = 1, QDC_SECTION_NONE = 2, QDC_SECTION_NET = 3 };


/**
 * @brief main.c INI_section: `[MZ]` nebo jméno sestavení (`app_text_description`, "MZ700" nebo "MZ1500") = sekce MZ.
 * @param s Jméno sekce (velkými písmeny).
 * @param section Výstup.
 */
static void qdc_ini_section ( const char *s, char *section ) {
    /* version.c: sestavení MZ700_ONLY "MZ700", MZ1500 "MZ1500" */
    const char *app = ( g_mzarch_platform_numeric == 1500 ) ? "MZ1500" : "MZ700";
    if ( *s ) {
        if ( !strcmp ( s, "MZ" ) ) *section = QDC_SECTION_MZ;
        else if ( !strcmp ( s, app ) ) *section = QDC_SECTION_MZ;
        else if ( !strcmp ( s, "NETWORK" ) ) *section = QDC_SECTION_NET;
        else *section = QDC_SECTION_NONE;
    } else {
        *section = QDC_SECTION_NONE;
    }
}


/**
 * @brief main.c INI_filecfg_radek + INI_tagval: z řádku se tu bere jen `QD_CHANGE` sekce MZ.
 *
 * Ostatní značky (BORDER, VGA, UART, RAMDISC_CACHE...) nastavují hardware
 * karty, který program na MZ nevidí, nebo je modul čte jinde; sekci
 * `[NETWORK]` (ETH_tagval) čte síťová část při zapnutí karty
 * (uc3_026_net_power_on()). `QD_CHANGE`:
 * `atoi`, jen kladná hodnota se převezme (0 a záporná nechají 3), horní mez
 * firmware nemá.
 * @param s Řádek (ukončený nulou, mění se na místě).
 * @param section Aktuální sekce.
 */
static void qdc_ini_line ( char *s, char *section ) {
    char *tag, *tagk, *val;
    while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
    if ( *s == '[' ) {
        s++;
        while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
        tag = s;
        if ( qdc_is_alphanum ( *s ) ) {
            while ( qdc_is_alphanum ( *s ) ) {
                *s = (char) toupper ( (unsigned char) *s );
                s++;
            }
            if ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) *s++ = 0;
            while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
            if ( *s == ']' ) {
                *s = 0;
                qdc_ini_section ( tag, section );
                return;
            }
        }
        *section = QDC_SECTION_NONE;
        return;
    }
    tag = s;
    if ( qdc_is_comment ( *s ) ) return;
    while ( qdc_is_alphanum ( *s ) ) {
        *s = (char) toupper ( (unsigned char) *s );
        s++;
    }
    tagk = s;
    while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
    if ( ( *s == 0 ) || ( qdc_is_comment ( *s ) ) ) return;
    if ( *s != '=' ) return;
    *tagk = 0;
    s++;
    while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
    val = s;
    while ( ( *s ) && ( !qdc_is_comment ( *s ) ) ) s++;
    *s = 0;
    if ( ( *section == QDC_SECTION_MZ ) && !strcmp ( tag, "QD_CHANGE" ) ) {
        int i = atoi ( val );
        if ( i > 0 ) s_qdc.change_time = (uint32_t) i;
    }
}


/**
 * @brief main.c INI_init (jen `CHANGE_TIME`): výchozí 3 s, pak `/unicard/unicard.cfg` po bajtech.
 *
 * Řádky do 255 znaků (delší se přepisují na posledním místě), konec řádku
 * CR nebo LF. Verze 0.26 poslední řádek bez CR/LF na konci souboru
 * nezpracuje (opravené až ve 0.37 `2feaff1`). Karta konfiguraci čte jen
 * při zapnutí (init_periferii, main.c ř. 513).
 */
static void qdc_ini_init ( void ) {
    s_qdc.change_time = 3;
    char section = QDC_SECTION_MZ;
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    char line[256];
    int i = 0;
    uint32_t j;
    if ( FR_OK != unicard_ff_open ( &g_vol, &f, "/unicard/unicard.cfg", FA_READ ) ) return;
    if ( FR_OK == unicard_ff_read ( &f, &line[i], 1, &j ) ) {
        while ( j == 1 ) {
            if ( ( line[i] == 0x0D ) || ( line[i] == 0x0A ) ) {
                line[i] = 0;
                qdc_ini_line ( line, &section );
                i = -1;
            }
            if ( i < 255 ) i++;
            if ( FR_OK != unicard_ff_read ( &f, &line[i], 1, &j ) ) break;
        }
    }
    unicard_ff_close ( &f );
}


/**
 * @brief Cesta obrazu na hostiteli relativně ke kořeni SD do `s_units.qd`.
 * @param host Úplná cesta (může být NULL: pak "").
 */
static void units_qd_set_rel ( const char *host ) {
    s_units.qd[0] = 0;
    if ( host && g_vol.root && 0 == strncmp ( host, g_vol.root, strlen ( g_vol.root ) ) ) {
        const char *rel = host + strlen ( g_vol.root );
        while ( *rel == '/' || *rel == 0x5C ) rel++;
        g_strlcpy ( s_units.qd, rel, sizeof ( s_units.qd ) );
    }
}


/**
 * @brief Quick Disk karty bez souboru po neúspěšné výměně obrazu (emu_QD_reopen, E9e).
 *
 * Firmware (emu_QD.c `0b8374c` ř. 318-327) při neúspěchu soubor zavře,
 * `QDisc.ready` = 0, ale porty (MZ-700 F4h až F7h, MZ-1500 74h až 77h) nechá
 * a stav SIO nezmění: motor a hledání pak hlásí chybu, čtení vrací stránku
 * bufferu (512 B), ve které byla hlava naposledy (opakovaně, i za koncem
 * do `QDiscFileSize`), za velikostí starého obrazu 0FFh; zápis jde jen do
 * bufferu. Emulátor to modeluje médiem v paměti (unicard_host_qd_no_medium()):
 * stránka starého média, ve které leží poslední přístup (`QDisc.offset` - 1
 * při vypnutí motoru, `s_qdc.last_pos`), se opakuje přes celou velikost
 * starého média. Bylo-li médium už bez
 * souboru, zůstane, jak je.
 *
 * Odchylky: předčtená stránka (`preread_addr`) se nemodeluje; zápis
 * v emulátoru zůstane na své poloze, kdežto karta ho zapíše do jediné
 * stránky bufferu (projeví se na stejném místě každé stránky); bajty stránky
 * za koncem starého souboru (poslední neúplná stránka) jsou v emulátoru 0FFh,
 * karta tam má zbytek bufferu (hypotéza, neověřeno).
 * @param old Kopie média před pokusem o výměnu (unicard_host_qd_medium_copy()), NULL = žádné.
 * @param size Velikost kopie.
 * @param pos `QDisc.offset` karty po posledním přístupu (poloha hlavy při vypnutí motoru).
 * @return 1 = mechanika drží médium bez souboru, 0 = nejde (pak se mechanika
 *         karty vyprázdní jako bez obrazu).
 */
static int qd_no_medium ( const uint8_t *old, uint32_t size, uint32_t pos ) {
    if ( !old || !size ) return 0;
    uint8_t *data;
    if ( s_qdc.nomedia ) {
        data = g_memdup2 ( old, size );
    } else {
        uint32_t page = ( ( pos ? pos - 1 : 0 ) & ~( QD_CARD_PAGE - 1 ) );
        data = g_malloc ( size );
        for ( uint32_t i = 0; i < size; i++ ) {
            uint32_t src = page + ( i & ( QD_CARD_PAGE - 1 ) );
            data[i] = ( src < size ) ? old[src] : 0xFF;
        }
    }
    int ok = unicard_host_qd_no_medium ( units_qd_on_f4 ( ) ? 0 : 1, data, size );
    g_free ( data );
    s_qdc.nomedia = ok ? 1 : 0;
    return ok;
}


/**
 * @brief emu_QD_reopen (emu_QD.c `0b8374c` ř. 287-331): další strana obrazu Quick Disku karty.
 *
 * V cestě z `qd.cfg` (`QDisc.path`, i s adresáři) se najde PRVNÍ tečka; je-li
 * aspoň na indexu 3 a znak o dva před ní je `_` nebo `-`, zvýší se znak
 * těsně před tečkou o 1 (`A` -> `B`, `1` -> `2`, `Z` -> `[`; bez přetečení
 * a bez návratu na začátek). Jde-li nový soubor otevřít pro čtení i zápis,
 * karta dál používá ten, jinak znovu otevře tentýž soubor. Cesta bez
 * vzoru: nic. Buffer nové cesty má ve 0.26 jen 32 B (`FILENAME_LENGTH`):
 * cesta ze 32 a více znaků ho přepíše (zásobník, chování nedefinované;
 * opravené ve 0.37). Odchylka: emulátor použije celou cestu jako 0.37.
 * Neuložená stránka se nezapisuje (`dirty = 0`); emulátor zapisuje obraz
 * hned (DIRECT, s Read-only SD do paměti), takže žádná není. Nový obraz se
 * vloží do mechaniky karty: MZ-700 Quick Disk emulátoru
 * (unicard_host_qd_swap()), MZ-1500 druhá mechanika na 74h
 * (unicard_host_qd_aux_swap(), SIO beze změny). Když obraz nejde otevřít ani
 * znovu, karta porty drží bez souboru (qd_no_medium()); další vypnutí motoru
 * zkusí výměnu znovu (od jména, které selhalo), oživí ji i emu_QD_init
 * (MOUNT 5, reset MZ, zapnutí karty).
 * @return 1 = obraz (nový nebo tentýž) vložený, 0 = vzor nesedí nebo chyba.
 */
static int qd_reopen ( void ) {
    char new_name[sizeof ( s_units.qd_card )];
    st_UNICARD_FF_FIL fh;
    memset ( &fh, 0, sizeof ( fh ) );
    int res = 0;
    g_strlcpy ( new_name, s_units.qd_card, sizeof ( new_name ) );
    char *p = strchr ( new_name, '.' );
    if ( ( p != NULL ) && ( ( p - new_name ) > 2 ) ) {
        p -= 2;
        if ( ( *p == '_' ) || ( *p == '-' ) ) {
            p++;
            ( *p )++;
            if ( FR_OK == unicard_ff_open_unit ( &g_vol, &fh, new_name ) ) {
                unicard_ff_fil_forget ( &fh );
            } else {
                g_strlcpy ( new_name, s_units.qd_card, sizeof ( new_name ) );
            }
            res = 1;
        }
    }
    if ( !res ) return 0;
    g_strlcpy ( s_units.qd_card, new_name, sizeof ( s_units.qd_card ) );
    char *host = NULL;
    if ( FR_OK == unicard_ff_open_unit ( &g_vol, &fh, s_units.qd_card ) ) {
        unicard_ff_fil_forget ( &fh );
        host = unit_host ( s_units.qd_card );
    }
    /* médium před výměnou: z něj karta bez souboru dál čte (qd_no_medium()) */
    int f4 = units_qd_on_f4 ( );
    uint32_t size = 0;
    uint8_t *old = unicard_host_qd_medium_copy ( f4 ? 0 : 1, &size, NULL );
    int ok = 0;
    if ( f4 ) {
        ok = host ? unicard_host_qd_swap ( host ) : 0;
    } else {
        ok = host ? unicard_host_qd_aux_swap ( host ) : 0;
    }
    if ( ok ) {
        units_qd_set_rel ( host );
        s_qdc.nomedia = 0;
    } else if ( !qd_no_medium ( old, size, s_qdc.last_pos ) ) {
        units_qd_set_rel ( NULL );
        if ( f4 ) unicard_host_qd_attach ( NULL );
        else unicard_host_qd_aux_attach ( NULL );
    }
    /* bez souboru zůstává `s_units.qd` (cesta starého obrazu pro snapshot) */
    g_free ( old );
    g_free ( host );
    return ok;
}


void uc3_026_repo_qd_wr5b ( uint8_t wr5 ) {
    /* emu_QD_write, port F7h, WR5 kanálu B: změna bitu 7 proti kopii karty */
    if ( !( s_qdc.wr5b & 0x80 ) && ( wr5 & 0x80 ) ) {
        s_qdc.timeout = 0;      /* motor ON */
    }
    if ( ( s_qdc.wr5b & 0x80 ) && !( wr5 & 0x80 ) ) {
        /* motor OFF: CHANGE_TIME * FRAMES_PER_SECOND (snímky MZ za 1 s;
         * firmware počítá v int, přetečení pro obří QD_CHANGE tu je mez) */
        uint64_t t = (uint64_t) s_qdc.change_time * (uint64_t) ( GDGCLK_BASE / VIDEO_SCREEN_TICKS );
        s_qdc.timeout = ( t > 0x7FFFFFFFu ) ? 0x7FFFFFFFu : (uint32_t) t;
        /* firmware offset při vypnutí motoru nemění (hlava emulátoru se vrátí
         * na začátek až po tomto háku); stránka bufferu karty pro qd_no_medium() */
        s_qdc.last_pos = unicard_host_qd_head_pos ( units_qd_on_f4 ( ) ? 0 : 1 );
    }
    s_qdc.wr5b = wr5;
}


void uc3_026_repo_frame ( void ) {
    /* emu_QD_timeout (jednou za snímek, main.c ř. 977): vypnutá volba
     * uživatele (unicard_get_qd_auto_change()) obraz nemění */
    if ( s_qdc.timeout ) {
        s_qdc.timeout--;
        if ( ( s_qdc.timeout == 0 ) && unicard_get_qd_auto_change ( ) ) qd_reopen ( );
    }
    /* kontrola linky (main.c ř. 983) a LwIP_Periodic_Handle z hlavní smyčky karty */
    uc3_026_net_frame ( );
}


void uc3_026_repo_units_power_on ( void ) {
    /* main.c init_periferii: INI_init (QD_CHANGE), emu_FDC_Init (fd0.cfg až
     * fd3.cfg), emu_QD_init, emu_RAMDISC_init; emu_EMM_init a emu_SASI_init
     * zařízení emulátoru nemají. */
    qdc_ini_init ( );
    char path[100];
    for ( uint8_t unit = 0; unit < 4; unit++ ) {
        char cfg[24];
        snprintf ( cfg, sizeof ( cfg ), "/unicard/fd%u.cfg", (unsigned) unit );
        /* Bez cfg mechanika zůstane uživateli (odchylka: na kartě by byla prázdná). */
        if ( unit_cfg_path ( cfg, path ) ) reload_unit ( unit );
    }
    units_qd_init ( );
    units_ramdisk_init ( );
}


void uc3_026_repo_units_mz_reset ( void ) {
    /* emu_FS_reset (main.c 0.26): jen emu_QD_init; RAM disk se při resetu nezapisuje */
    units_qd_init ( );
}


void uc3_026_repo_units_release ( void ) {
    for ( uint8_t unit = 0; unit < 4; unit++ ) {
        if ( s_units.fdc_owned & ( 1u << unit ) ) unicard_host_fdc_release ( unit );
    }
    s_units.fdc_owned = 0;
    if ( s_units.qd[0] ) {
        if ( units_qd_on_f4 ( ) ) unicard_host_qd_attach ( NULL );
        else unicard_host_qd_aux_attach ( NULL );
    }
    s_units.qd[0] = 0;
    /* overlay odpojit vždy: příznak může po snapshotu nesouhlasit (E23) */
    unicard_host_ramdisk_attach ( NULL, 0, 0 );
    s_units.ramdisk = 0;
}


en_UNICARD_FW_PORT uc3_026_repo_port_write ( uint16_t addr, uint8_t data ) {
    /* emu_RAMDISC_write 0.26, sestavení MZ1500: banka na 0A9h (`case 0xA9`),
     * port je v seznamu karty (main.c `IOWRPortListAdd(1, "\xA9")`). */
    if ( ( g_mzarch_platform_numeric != 1500 ) || ( ( addr & 0xFF ) != 0xA9 ) ) return UNICARD_FW_PORT_NOT_MINE;
    unicard_host_ramdisk_bank ( data );   /* bez overlay nic (E23: ne podle příznaku) */
    return UNICARD_FW_PORT_NO_DATA;
}


/**
 * @brief do_cmdMOUNT 0.26.
 *
 * Zapíše cestu do `/unicard/<jednotka>.cfg` (prázdná cesta cfg smaže;
 * chybějící cfg je chyba FR_NO_FILE) a zavolá reload_FDD. Chyba reload_FDD
 * je ERROR i u vysunutí (chybějící cfg), bajt 3 drží FRESULT posledního
 * f_close cfg (0). Jednotka nad 7: ERROR bez kódu.
 * Odchylka: firmware skládá jméno cfg do `char filename[18]`; "/unicard/ramdisc.cfg"
 * (20 znaků) zásobník přeteče [neověřeno, co přepíše]; emulátor jméno složí celé.
 * @param cmd_phase Fáze.
 */
static void do_cmdMOUNT ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "BS";
        InputParams ( cmd_phase, 0 );
    } else {
        char filename[24];
        st_UNICARD_FF_DIR ff_dir;
        memset ( &ff_dir, 0, sizeof ( ff_dir ) );
        MZFrepo.buf = MZFrepo.buf_byte + 1;
        MZFrepo.cmd_phase = phsDONE;

        if ( 7 < MZFrepo.buf_byte[0] ) {
            MZFrepo.sts_err = true;
            return;
        }
        FRESULT od = unicard_ff_opendir ( &g_vol, &ff_dir, "/unicard" );
        unicard_ff_closedir ( &ff_dir );
        if ( FR_OK != od ) {
            MZFrepo.ff_res = (uint8_t) unicard_ff_mkdir ( &g_vol, "/unicard" );
            if ( FR_OK != MZFrepo.ff_res ) {
                MZFrepo.sts_err = true;
                return;
            }
        }
        if ( MZFrepo.buf_byte[0] <= 3 ) {
            snprintf ( filename, sizeof ( filename ), "/unicard/fd%c", MZFrepo.buf_byte[0] + '0' );
        } else if ( MZFrepo.buf_byte[0] == 4 ) {
            strcpy ( filename, "/unicard/ramdisc" );
        } else if ( MZFrepo.buf_byte[0] == 5 ) {
            strcpy ( filename, "/unicard/qd" );
        } else if ( MZFrepo.buf_byte[0] == 6 ) {
            strcpy ( filename, "/unicard/emm" );
        } else {
            strcpy ( filename, "/unicard/sasi" );
        }
        strcat ( filename, ".cfg" );

        if ( MZFrepo.buf[0] == '\0' ) {
            MZFrepo.ff_res = (uint8_t) unicard_ff_unlink ( &g_vol, filename );
            if ( FR_OK != MZFrepo.ff_res ) {
                MZFrepo.sts_err = true;
                return;
            }
        } else {
            st_UNICARD_FF_FIL ff_file;
            uint32_t ff_readlen;
            memset ( &ff_file, 0, sizeof ( ff_file ) );
            MZFrepo.ff_res = (uint8_t) unicard_ff_open ( &g_vol, &ff_file, filename, FA_WRITE | FA_CREATE_ALWAYS );
            if ( FR_OK != MZFrepo.ff_res ) {
                MZFrepo.sts_err = true;
                return;
            }
            uint32_t l = (uint32_t) strlen ( (char*) MZFrepo.buf );
            MZFrepo.ff_res = (uint8_t) unicard_ff_write ( &ff_file, MZFrepo.buf, l, &ff_readlen );
            if ( FR_OK != MZFrepo.ff_res || ff_readlen != l ) {
                unicard_ff_close ( &ff_file );
                unicard_ff_fil_forget ( &ff_file );
                MZFrepo.sts_err = true;
                return;
            }
            MZFrepo.ff_res = (uint8_t) unicard_ff_sync ( &ff_file );
            if ( FR_OK != MZFrepo.ff_res ) {
                unicard_ff_close ( &ff_file );
                unicard_ff_fil_forget ( &ff_file );
                MZFrepo.sts_err = true;
                return;
            }
            MZFrepo.ff_res = (uint8_t) unicard_ff_close ( &ff_file );
            if ( FR_OK != MZFrepo.ff_res ) {
                MZFrepo.sts_err = true;
                unicard_ff_fil_forget ( &ff_file );
                return;
            }
        }

        /* -1 chyba jednotky, -2 mechanika uživatele se změnami, které nejde
         * uložit (M1b): obojí chyba MOUNT */
        if ( reload_unit ( MZFrepo.buf_byte[0] ) < 0 ) {
            MZFrepo.sts_err = true;
            return;
        }
        MZFrepo.sts_err = false;
    }
}


/**
 * @brief do_cmdRESET 0.26: CWD "/", zavře adresář a soubor, převod vypnutý.
 * @return 0 OK, 1 chyba (f_chdir nebo CLOSE).
 */
static uint8_t do_cmdRESET ( void ) {
    MZFrepo.cmd_phase = phsDONE;
    MZFrepo.cnv_cmd = false;
    MZFrepo.ff_res = (uint8_t) unicard_ff_chdir ( &g_vol, "/" );
    if ( FR_OK != MZFrepo.ff_res ) return 1;
    CloseDir ( );
    if ( 1 == do_cmdCLOSE ( ) ) return 1;
    MZFrepo.sts_err = false;
    return 0;
}


/* ------------------------------------------------------------------------
 * Zápis na port (emu_MZFREPO_write 0.26)
 * ------------------------------------------------------------------------ */

/** @brief Vykoná příkaz po posledním parametru (switch v emu_MZFREPO_write; neznámý příkaz nic). */
static void exec_paramok ( void ) {
    switch ( MZFrepo.cmd ) {
        case cmdMOUNT: do_cmdMOUNT ( phsPARAMOK ); break;
        case cmdCHDIR: do_cmd_path ( phsPARAMOK, unicard_ff_chdir ); break;
        case cmdSTAT: do_cmdSTAT ( phsPARAMOK ); break;
        case cmdUNLINK: do_cmd_path ( phsPARAMOK, unicard_ff_unlink ); break;
        case cmdCHMOD: do_cmdCHMOD ( phsPARAMOK ); break;
        case cmdUTIME: do_cmdUTIME ( phsPARAMOK ); break;
        case cmdRENAME: do_cmdRENAME ( phsPARAMOK ); break;
        case cmdMKDIR: do_cmd_path ( phsPARAMOK, unicard_ff_mkdir ); break;
        case cmdREADDIR:
        case cmdFILELIST: do_cmdREADDIR ( phsPARAMOK ); break;
        case cmdOPEN: do_cmdOPEN ( phsPARAMOK ); break;
        case cmdSEEK: do_cmdSEEK ( phsPARAMOK ); break;
        case cmdRTCSETD:
        case cmdRTCSETT: do_cmdRTCSET ( phsPARAMOK ); break;
        case cmdUSARTBPS: do_cmdUSARTBPS ( phsPARAMOK ); break;
        case cmdTCPIP:
            MZFrepo.cmd_phase = phsDONE;
            uc3_026_net_tcp_set_addr ( MZFrepo.buf_byte );
            MZFrepo.sts_err = false;
            break;
        case cmdTCPPORT:
            MZFrepo.cmd_phase = phsDONE;
            uc3_026_net_tcp_set_port ( (uint16_t) ( MZFrepo.buf_byte[0] | ( MZFrepo.buf_byte[1] << 8 ) ) );
            MZFrepo.sts_err = false;
            break;
        case cmdTCPSEND: {
            /* do_cmdTCPSEND: délka LE, bit 15 = hned odeslat, data od bajtu 2 */
            unsigned short len = (unsigned short) ( MZFrepo.buf_byte[0] | ( MZFrepo.buf_byte[1] << 8 ) );
            MZFrepo.cmd_phase = phsDONE;
            tcpsend_data ( len & 0x7FFFu, ( len & 0x8000u ) ? 1 : 0 );
            MZFrepo.sts_err = false;
            break;
        }
        case cmdTCPRECV: {
            /* do_cmdTCPRECV: výstup délka (2 B LE) + data; emuTCP_recv čte i bez spojení */
            unsigned short len = (unsigned short) ( MZFrepo.buf_byte[0] | ( MZFrepo.buf_byte[1] << 8 ) );
            if ( len > sizeof ( MZFrepo.buf_byte ) - 2 ) len = sizeof ( MZFrepo.buf_byte ) - 2;
            len = (unsigned short) uc3_026_net_tcp_recv ( &MZFrepo.buf_byte[2], len );
            MZFrepo.buf_byte[0] = (uint8_t) len;
            MZFrepo.buf_byte[1] = (uint8_t) ( len >> 8 );
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = (uint8_t) ( len + 2 );
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        }
        case cmdDNSREQ:
            uc3_026_net_dns_req ( (char*) MZFrepo.buf_byte );
            MZFrepo.cmd_phase = phsDONE;
            MZFrepo.sts_err = false;
            break;
        default:
            break;
    }
}


/**
 * @brief REV 0.26: text na ukazatel `buf`, délka strlen(&buf[1]) + 2 (Q6).
 *
 * Po příkazu, který nechal `buf` v buf_byte, je výstup `<stroj> v0.26` + 0Dh.
 * Jako první příkaz po startu (`buf` = NULL) se zápis do flash ignoruje
 * a čte se model adresy 0 (s_flash0). Odchylka: `buf` mimo buf_byte (po TELL,
 * SIZE) nebo text, který by přetekl buf_byte, se píše do s_rev_scratch.
 */
static void do_cmdREV ( void ) {
    char text[32];
    snprintf ( text, sizeof ( text ), "%s v%d.%d", app_text ( ), APP_VERSION, APP_REVISION );
    size_t len = strlen ( text );
    uint8_t *p = MZFrepo.buf;
    if ( p >= s_flash0 && p < s_flash0 + FLASH0_SIZE ) {
        /* flash: zápis bez účinku */
    } else {
        if ( !( p >= MZFrepo.buf_byte && p + len + 1 <= MZFrepo.buf_byte + PARAM_BUFFER_SIZE ) ) {
            p = s_rev_scratch;
            MZFrepo.buf = p;
        }
        memcpy ( p, text, len + 1 );
    }
    MZFrepo.buf_count = (uint8_t) ( strlen ( (char*) &MZFrepo.buf[1] ) + 2 );
    MZFrepo.cmd_phase = phsDOUTRQ;
}


/**
 * @brief emu_MZFREPO_write 0.26.
 * @param i_addroffset Bit 0: 0 = příkaz, 1 = data.
 * @param io_data Bajt.
 */
static void emu_MZFREPO_write ( int i_addroffset, uint8_t io_data ) {
    MZFrepo.sts_pos = 0x00;

    if ( i_addroffset & 0x01 ) {
        MZFrepo.sts_err = true;
        if ( phsPARAMRQ == MZFrepo.cmd_phase ) {
            int res = InputParams ( phsPARAM, io_data );
            if ( -1 == res ) {
                MZFrepo.cmd_phase = phsDONE;
                return;
            } else if ( 0 == res ) {
                exec_paramok ( );
            } else {
                MZFrepo.sts_err = false;
                return;
            }
        } else if ( MZFrepo.fh.fs ) {
            uint8_t put_val = io_data;
            MZFrepo.cmd = cmdINTPUTC;
            if ( MZFrepo.file_mode & 0x20 ) put_val = ToSHASCII ( put_val );
            MZFrepo.ff_res = repo_write1 ( put_val );
            if ( FR_OK != MZFrepo.ff_res ) return;
            MZFrepo.sts_err = false;
        }
        return;
    }

    /* příkazový port */
    if ( cmdSTSR == io_data ) return;
    if ( cmdGDGSYNC == io_data ) {
        /* Sekvence v horním bajtu adresy: 55h, AAh, n, ~n. n = FFh: EXRESET_ON()
         * = karta resetuje MZ. Ostatní n a blok `#ifndef MZ800` (časování VGA
         * podle n, MZ700_ONLY výběr CG-ROM) mění jen výstup VGA karty. */
        uint8_t hi = s_emu_high;
        switch ( gdgsync_state ) {
            case 0:
                if ( hi == 0x55 ) {
                    gdgsync_state = 1;
                    return;
                }
                gdgsync_state = 0;
                break;
            case 1:
                if ( hi == 0xAA ) {
                    gdgsync_state = 2;
                    return;
                }
                gdgsync_state = 0;
                break;
            case 2:
                if ( ( hi < 50 ) || ( hi == 0xFF ) ) {
                    gdgsync_state = 3;
                    gdgsync_value = hi;
                    return;
                }
                gdgsync_state = 0;
                break;
            case 3:
                if ( hi == ( gdgsync_value ^ 0xFF ) ) {
                    gdgsync_state = 0;
                    if ( gdgsync_value == 0xFF ) unicard_machine_reset_request ( );
                    return;
                }
                gdgsync_state = 0;
                break;
        }
        return;
    }

    MZFrepo.sts_err = true;
    MZFrepo.cmd = io_data;

    switch ( io_data ) {
        case cmdRESET:
            do_cmdRESET ( );
            break;
        case cmdASCII:
            MZFrepo.cnv_cmd = false;
            MZFrepo.cmd_phase = phsDONE;
            MZFrepo.sts_err = false;
            break;
        case cmdSHASCII:
            MZFrepo.cnv_cmd = true;
            MZFrepo.cmd_phase = phsDONE;
            MZFrepo.sts_err = false;
            break;
        case cmdSTORNO:
            MZFrepo.cmd_phase = phsDONE;
            MZFrepo.sts_err = false;
            break;
        case cmdREV:
            MZFrepo.sts_err = false;
            do_cmdREV ( );
            break;
        case cmdREVD:
            MZFrepo.sts_err = false;
            MZFrepo.buf_byte[0] = APP_VERSION;
            MZFrepo.buf_byte[1] = APP_REVISION;
            MZFrepo.buf_byte[2] = APP_PC_SUBTYPE;
            MZFrepo.buf_byte[3] = app_pc_type ( );
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = 4;
            MZFrepo.cmd_phase = phsDOUTRQ;
            break;
        case cmdBOOT:
            /* SHARP_reset_sync(): reset MZ. Stav zůstane ERROR 0. Odchylka (R7):
             * reset proběhne hned před další instrukcí, bez prodlevy 250 ms. */
            unicard_machine_reset_request ( );
            break;
        case cmdMOUNT:
            do_cmdMOUNT ( phsSTART );
            break;
        case cmdINTCALLER:
            /* mzint_getFLAG: FDC a SIO karty se neemulují (R4), příznak 0. */
            MZFrepo.sts_err = false;
            MZFrepo.buf_byte[0] = 0;
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = 1;
            MZFrepo.cmd_phase = phsDOUTRQ;
            break;
        case cmdGETFREE:
            do_cmdGETFREE ( phsSTART );
            break;
        case cmdCHDIR:
            do_cmd_path ( phsSTART, unicard_ff_chdir );
            break;
        case cmdGETCWD:
            MZFrepo.ff_res = (uint8_t) unicard_ff_getcwd ( &g_vol, (char*) MZFrepo.buf_byte, PARAM_BUFFER_SIZE );
            if ( FR_OK != MZFrepo.ff_res ) {
                MZFrepo.cmd_phase = phsDONE;
                break;
            }
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = (uint8_t) ( strlen ( (char*) MZFrepo.buf ) + 1 );
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        case cmdSTAT:
            do_cmdSTAT ( phsSTART );
            break;
        case cmdUNLINK:
            do_cmd_path ( phsSTART, unicard_ff_unlink );
            break;
        case cmdCHMOD:
            do_cmdCHMOD ( phsSTART );
            break;
        case cmdUTIME:
            do_cmdUTIME ( phsSTART );
            break;
        case cmdRENAME:
            do_cmdRENAME ( phsSTART );
            break;
        case cmdMKDIR:
            do_cmd_path ( phsSTART, unicard_ff_mkdir );
            break;
        case cmdREADDIR:
            g_dir_filelist_mode = false;
            do_cmdREADDIR ( phsSTART );
            break;
        case cmdFILELIST:
            g_dir_filelist_mode = true;
            do_cmdREADDIR ( phsSTART );
            break;
        case cmdNEXT:
            do_cmdREADDIR ( phsWORK );
            break;
        case cmdOPEN:
            do_cmdOPEN ( phsSTART );
            break;
        case cmdSEEK:
            do_cmdSEEK ( phsSTART );
            break;
        case cmdTRUNC:
            /* zkrátí na ukazateli FatFs (po zápisu cache = pozice klienta, jinak kde stojí po čtení stránek) */
            MZFrepo.cmd_phase = phsDONE;
            emu_RAMDISC_fsync ( );
            MZFrepo.ff_res = (uint8_t) unicard_ff_truncate ( &MZFrepo.fh );
            if ( FR_OK != MZFrepo.ff_res ) break;
            MZFrepo.sts_err = false;
            break;
        case cmdSYNC:
            MZFrepo.cmd_phase = phsDONE;
            emu_RAMDISC_fsync ( );
            MZFrepo.ff_res = (uint8_t) unicard_ff_sync ( &MZFrepo.fh );
            if ( FR_OK != MZFrepo.ff_res ) break;
            MZFrepo.sts_err = false;
            break;
        case cmdCLOSE:
            if ( 0 == do_cmdCLOSE ( ) ) MZFrepo.sts_err = false;
            MZFrepo.cmd_phase = phsDONE;
            break;
        case cmdTELL:
            /* i bez otevřeného souboru (pozice posledního) */
            MZFrepo.buf = (uint8_t*) &MZFrepo.offset;   /* little endian jako ARM */
            MZFrepo.buf_count = 4;
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        case cmdSIZE:
            MZFrepo.buf = (uint8_t*) &MZFrepo.fh.objsize;
            MZFrepo.buf_count = 4;
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        case cmdRTCSETD:
            g_rtc_set_date = true;
            do_cmdRTCSET ( phsSTART );
            break;
        case cmdRTCSETT:
            g_rtc_set_date = false;
            do_cmdRTCSET ( phsSTART );
            break;
        case cmdRTCGETD:
        case cmdRTCGETT: {
            uint8_t v[6];
            rtc_get_bin ( v );
            if ( MZFrepo.cmd == cmdRTCGETD ) {
                /* RTC_GetDate BIN; měsíc s bitem 4 jako firmware; výstup RTC_Year - 1980 + 2000 */
                MZFrepo.buf_byte[0] = v[0];
                MZFrepo.buf_byte[1] = ( v[1] & 0x10 ) ? (uint8_t) ( ( v[1] & 0x0F ) + 10 ) : v[1];
                MZFrepo.buf_byte[2] = (uint8_t) ( v[2] - 1980 + 2000 );
            } else {
                MZFrepo.buf_byte[0] = v[3];
                MZFrepo.buf_byte[1] = v[4];
                MZFrepo.buf_byte[2] = v[5];
            }
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = 3;
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        }
        case cmdUSHELLON:
        case cmdUSHELLOFF:
            /* shell karty na USART: program na MZ ho nevidí */
            MZFrepo.sts_err = false;
            MZFrepo.cmd_phase = phsDONE;
            break;
        case cmdUSARTBPS:
            do_cmdUSARTBPS ( phsSTART );
            break;
        case cmdTCPIP:
            g_param_format = "BBBB";
            InputParams ( phsSTART, 0 );
            break;
        case cmdTCPPORT:
        case cmdTCPRECV:
            g_param_format = "BB";
            InputParams ( phsSTART, 0 );
            break;
        case cmdTCPOPEN:
            MZFrepo.cnv_cmd = false;
            MZFrepo.cmd_phase = phsDONE;
            MZFrepo.sts_err = false;
            uc3_026_net_tcp_open ( );
            break;
        case cmdTCPCLOSE:
            MZFrepo.cnv_cmd = false;
            MZFrepo.cmd_phase = phsDONE;
            MZFrepo.sts_err = false;
            uc3_026_net_tcp_close ( );
            break;
        case cmdTCPSEND:
            g_param_format = "BBX";
            InputParams ( phsSTART, 0 );
            break;
        case cmdTCPSTATUS:
            /* připojeno, rezerva 0 (stav spojení až od 0.33), přijato, adresa, port */
            uc3_026_net_tcp_status ( MZFrepo.buf_byte );
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = 10;
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        case cmdDNSREQ:
            g_param_format = "S";
            InputParams ( phsSTART, 0 );
            break;
        case cmdDNSRES:
            MZFrepo.buf_byte[0] = uc3_026_net_dns_res ( &MZFrepo.buf_byte[1] );
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = 5;
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        default:
            /* neznámý příkaz (i příkazy UC API rev 2): ERROR 0, fáze se nemění */
            break;
    }
}


/* ------------------------------------------------------------------------
 * Čtení z portu (emu_MZFREPO_read 0.26)
 * ------------------------------------------------------------------------ */

/**
 * @brief emu_MZFREPO_read 0.26.
 * @param i_addroffset Bit 0: 0 = stav, 1 = data.
 * @return Bajt.
 */
static uint8_t emu_MZFREPO_read ( int i_addroffset ) {
    /* RUN_MZFREPO_read: `unsigned int data` bez počáteční hodnoty; větev, která
     * data nenastaví (výstup neznámého příkazu, chyba čtení souboru), vrátí
     * obsah zásobníku. Odchylka: emulátor vrací 00h [neověřeno]. */
    uint8_t io_data = 0x00;

    if ( i_addroffset & 0x01 ) {
        MZFrepo.sts_pos = 0x00;
        MZFrepo.sts_err = true;

        if ( phsDOUTRQ == MZFrepo.cmd_phase ) {
            switch ( MZFrepo.cmd ) {
                case cmdREV:
                case cmdGETCWD:
                    io_data = OutputData ( true );
                    break;
                case cmdREVD:
                case cmdINTCALLER:
                case cmdGETFREE:
                case cmdSTAT:
                case cmdTELL:
                case cmdSIZE:
                case cmdRTCGETD:
                case cmdRTCGETT:
                case cmdTCPSTATUS:
                case cmdTCPRECV:
                case cmdDNSRES:
                    io_data = OutputData ( false );
                    break;
                default:
                    break;
            }
        } else if ( MZFrepo.dh.fs ) {
            if ( !MZFrepo.filebuf ) MZFrepo.filebuf = MZFrepo.filebuf_byte;
            uint8_t ret_val = MZFrepo.filebuf[0];
            if ( MZFrepo.cnv_cmd && g_dir_filelist_mode ) ret_val = ToSHASCII ( ret_val );
            io_data = ret_val;
            /* Odchylka: po chybě f_readdir (Q10) firmware čte s počtem 0 dál za buffer; emulátor zůstane na jeho konci. */
            if ( MZFrepo.filebuf < MZFrepo.filebuf_byte + FILE_BUFFER_SIZE - 1 ) MZFrepo.filebuf++;
            MZFrepo.filebuf_count--;
            if ( MZFrepo.filebuf_count ) {
                MZFrepo.sts_err = false;
            } else {
                do_cmdREADDIR ( phsWORK );
            }
        } else if ( MZFrepo.fh.fs ) {
            uint8_t ret_val;
            MZFrepo.cmd = cmdINTGETC;
            MZFrepo.ff_res = repo_read1 ( &ret_val );
            if ( FR_OK != MZFrepo.ff_res ) return io_data;
            MZFrepo.sts_err = false;
            if ( MZFrepo.file_mode & 0x20 ) ret_val = ToSHASCII ( ret_val );
            io_data = ret_val;
        } else {
            io_data = 0x00;
        }
        return io_data;
    }

    switch ( MZFrepo.sts_pos ) {
        case 0:
            io_data = 0x00;
            if ( phsPARAMRQ == MZFrepo.cmd_phase ) io_data |= 0x01;
            if ( phsDOUTRQ == MZFrepo.cmd_phase ) io_data |= 0x02;
            if ( MZFrepo.dh.fs ) io_data |= 0x04;
            if ( MZFrepo.fh.fs ) {
                if ( MZFrepo.file_mode & FA_READ ) io_data |= 0x08;
                if ( MZFrepo.file_mode & FA_WRITE ) io_data |= 0x10;
                if ( MZFrepo.fh.objsize <= MZFrepo.offset ) io_data |= 0x20;
            }
            if ( true == MZFrepo.sts_err ) io_data |= 0x80;
            break;
        case 1:
            io_data = MZFrepo.cmd;
            break;
        case 2:
            if ( true == MZFrepo.sts_err ) {
                io_data = 0x00;     /* kód chyby karta 0.26 nemá */
            } else if ( ( phsDOUTRQ == MZFrepo.cmd_phase ) || ( phsPARAMRQ == MZFrepo.cmd_phase ) ) {
                io_data = MZFrepo.buf_count;
            } else if ( MZFrepo.dh.fs || MZFrepo.fh.fs ) {
                io_data = MZFrepo.filebuf_count;
            } else {
                io_data = 0x00;
            }
            break;
        case 3:
            io_data = MZFrepo.ff_res;
            break;
        default:
            io_data = 0x00;
    }
    if ( MZFrepo.sts_pos != 255 ) {
        MZFrepo.sts_pos++;
        if ( MZFrepo.sts_pos == 4 ) MZFrepo.sts_pos = 255;
    }
    return io_data;
}


/** @brief Konec přístupu: hlavní smyčka zpracuje předčtení (EVENT_REPO_PREREAD). */
static void after_access ( void ) {
    if ( s_preread_pending ) {
        emu_MZFREPO_preread ( );
        s_preread_pending = 0;
    }
}


/* ------------------------------------------------------------------------
 * Rozhraní modulu
 * ------------------------------------------------------------------------ */

void uc3_026_repo_write_ex ( en_UNICARD_FW_ADDR addr, uint8_t data, uint8_t addr_hi ) {
    /* interrupt.c iowrEMU: STSR a GDGSYNC na 50h rovnou v přerušení, tam se čte A8-A15 (EMU_high) */
    if ( ( addr == UNICARD_FW_ADDR_CMD ) && ( ( data & 0xF7 ) == 0x03 ) ) s_emu_high = addr_hi;
    emu_MZFREPO_write ( (int) addr, data );
    after_access ( );
}


void uc3_026_repo_write ( en_UNICARD_FW_ADDR addr, uint8_t data ) {
    uc3_026_repo_write_ex ( addr, data, 0x00 );
}


uint8_t uc3_026_repo_read ( en_UNICARD_FW_ADDR addr ) {
    uint8_t v;
    /* interrupt.c iordEMU: rychlé čtení souboru jen na 51h (Port & 3 == 1) */
    if ( addr == UNICARD_FW_ADDR_DATA ) {
        if ( emu_MZFREPO_read_interrupt ( &v ) ) {
            after_access ( );
            return v;
        }
    }
    v = emu_MZFREPO_read ( (int) addr );
    after_access ( );
    return v;
}


void uc3_026_repo_power_off ( void ) {
    /* Odchylka od vypnutí karty (na kartě se nezapsaná stránka cache ztratí):
     * cache otevřeného souboru se zapíše a soubor se zavře. */
    if ( MZFrepo.fh.fs ) {
        emu_RAMDISC_fsync ( );
        unicard_ff_close ( &MZFrepo.fh );
    }
    unicard_ff_fil_forget ( &MZFrepo.fh );
    unicard_ff_closedir ( &MZFrepo.dh );
    s_preread_pending = 0;
    unicard_ff_unmount ( &g_vol );
}


/**
 * @brief Stav repozitáře po zapnutí karty (main.c init_periferii, emu_MZFREPO_init).
 * @pre Nic není otevřené a svazek je odpojený.
 */
static void repo_power_on_init ( void ) {
    memset ( &MZFrepo, 0, sizeof ( MZFrepo ) );
    memset ( REPODISK, 0, sizeof ( REPODISK ) );
    memset ( s_flash0, 0, sizeof ( s_flash0 ) );
    memset ( s_rev_scratch, 0, sizeof ( s_rev_scratch ) );
    memset ( &s_units, 0, sizeof ( s_units ) );
    memset ( &s_qdc, 0, sizeof ( s_qdc ) );
    s_qdc.change_time = 3;      /* INI_init; soubor čte uc3_026_repo_units_power_on() */
    g_param_format = "";
    g_dir_filelist_mode = false;
    g_rtc_set_date = false;
    s_emu_high = 0;
    gdgsync_state = 0;
    gdgsync_value = 0;
    /* `buf` statická proměnná bez inicializace = NULL: model adresy 0 */
    MZFrepo.buf = s_flash0;

    st_UNICARD_FF_PARAMS par = { FF_MAX_LFN, 852 };
    /* main.c 0.26: `if (!f_opendir(&Dir, "/"))` rozhoduje o odposlechu D2h, D3h, D4h a D7h */
    s_sd_ready = 0;
    if ( FR_OK == unicard_ff_mount ( &g_vol, unicard_get_sd_root_dirpath ( ), &par, rtc_fattime ) ) {
        st_UNICARD_FF_DIR root;
        memset ( &root, 0, sizeof ( root ) );
        if ( FR_OK == unicard_ff_opendir ( &g_vol, &root, "/" ) ) s_sd_ready = 1;
        unicard_ff_closedir ( &root );
    }
    /* INI_init (sekce [NETWORK]), ETH_filecfg, LwIP_Init, emu_dns_init */
    uc3_026_net_power_on ( &g_vol );

    /* emu_MZFREPO_init */
    MZFrepo.dirty = 0;
    MZFrepo.offset = 0;
    MZFrepo.buff_id = 0;
    MZFrepo.preread_ready = 0;
    MZFrepo.sts_pos = 0x00;
    MZFrepo.sts_err = true;
    MZFrepo.cmd = cmdRESET;
    do_cmdRESET ( );
}


int uc3_026_repo_sd_ready ( void ) {
    return s_sd_ready;
}


/** @brief Zahodí otevřený soubor a adresář bez zápisu a odpojí svazek (načítání stavu). */
static void repo_state_drop ( void ) {
    unicard_ff_fil_forget ( &MZFrepo.fh );
    unicard_ff_closedir ( &MZFrepo.dh );
    s_preread_pending = 0;
    unicard_ff_unmount ( &g_vol );
}


void uc3_026_repo_power_on ( void ) {
    uc3_026_repo_power_off ( );
    repo_power_on_init ( );
}


void uc3_026_repo_power_on_nowrite ( void ) {
    repo_state_drop ( );
    repo_power_on_init ( );
}


void uc3_026_repo_mz_reset ( void ) {
    /* emu_FS_reset (main.c 0.26): jen emu_QD_init; repozitář beze změny */
}


/* ------------------------------------------------------------------------
 * Stav pro snapshot (E8, formát od E9)
 * ------------------------------------------------------------------------ */

/** @brief Kopie formátu parametrů obnoveného ze snapshotu (g_param_format ukazuje sem). */
static char s_param_format_copy[64];

/** @brief Značka "ukazatel je NULL" v bloku stavu. */
#define STATE_PTR_NULL      0xFFFFFFFFu


/**
 * @brief Zakóduje MZFrepo.buf: oblast a posun.
 *
 * Oblasti: 0 = jinam (neplatné), 1 = buf_byte, 2 = offset, 3 = fh.objsize,
 * 4 = model adresy 0, 5 = s_rev_scratch.
 * @param out Výstup.
 */
static void state_put_buf_ptr ( GByteArray *out ) {
    const uint8_t *p = MZFrepo.buf;
    uint8_t tag = 0;
    uint32_t off = 0;
    if ( p >= MZFrepo.buf_byte && p <= MZFrepo.buf_byte + sizeof ( MZFrepo.buf_byte ) ) {
        tag = 1;
        off = (uint32_t) ( p - MZFrepo.buf_byte );
    } else if ( p >= (const uint8_t*) &MZFrepo.offset && p <= (const uint8_t*) &MZFrepo.offset + sizeof ( MZFrepo.offset ) ) {
        tag = 2;
        off = (uint32_t) ( p - (const uint8_t*) &MZFrepo.offset );
    } else if ( p >= (const uint8_t*) &MZFrepo.fh.objsize && p <= (const uint8_t*) &MZFrepo.fh.objsize + sizeof ( MZFrepo.fh.objsize ) ) {
        tag = 3;
        off = (uint32_t) ( p - (const uint8_t*) &MZFrepo.fh.objsize );
    } else if ( p >= s_flash0 && p <= s_flash0 + FLASH0_SIZE ) {
        tag = 4;
        off = (uint32_t) ( p - s_flash0 );
    } else if ( p >= s_rev_scratch && p <= s_rev_scratch + sizeof ( s_rev_scratch ) ) {
        tag = 5;
        off = (uint32_t) ( p - s_rev_scratch );
    }
    unicard_state_put_u8 ( out, tag );
    unicard_state_put_u32 ( out, off );
}


/**
 * @brief Obnoví MZFrepo.buf (state_put_buf_ptr()); neplatná oblast = model adresy 0.
 * @param r Kurzor.
 */
static void state_get_buf_ptr ( st_UNICARD_STATE_R *r ) {
    uint8_t tag = unicard_state_get_u8 ( r );
    uint32_t off = unicard_state_get_u32 ( r );
    switch ( tag ) {
        case 1:
            MZFrepo.buf = MZFrepo.buf_byte + ( ( off > sizeof ( MZFrepo.buf_byte ) ) ? sizeof ( MZFrepo.buf_byte ) : off );
            break;
        case 2:
            MZFrepo.buf = (uint8_t*) &MZFrepo.offset + ( ( off > 4 ) ? 4 : off );
            break;
        case 3:
            MZFrepo.buf = (uint8_t*) &MZFrepo.fh.objsize + ( ( off > 4 ) ? 4 : off );
            break;
        case 5:
            MZFrepo.buf = s_rev_scratch + ( ( off >= sizeof ( s_rev_scratch ) ) ? sizeof ( s_rev_scratch ) - 1 : off );
            break;
        default:
            MZFrepo.buf = s_flash0 + ( ( off >= FLASH0_SIZE - 1 ) ? FLASH0_SIZE - 2 : off );
            break;
    }
}


void uc3_026_repo_state_save ( GByteArray *out ) {
    unicard_state_put_u8 ( out, MZFrepo.cmd );
    unicard_state_put_u8 ( out, MZFrepo.cmd_phase );
    unicard_state_put_u8 ( out, (uint8_t) MZFrepo.cnv_cmd );
    unicard_state_put_u8 ( out, MZFrepo.ff_res );
    unicard_state_put_u8 ( out, MZFrepo.sts_pos );
    unicard_state_put_u8 ( out, (uint8_t) MZFrepo.sts_err );
    state_put_buf_ptr ( out );
    unicard_state_put_u8 ( out, MZFrepo.buf_count );
    unicard_state_put_bytes ( out, MZFrepo.buf_byte, sizeof ( MZFrepo.buf_byte ) );
    uint32_t foff = STATE_PTR_NULL;
    if ( MZFrepo.filebuf && MZFrepo.filebuf >= MZFrepo.filebuf_byte && MZFrepo.filebuf <= MZFrepo.filebuf_byte + sizeof ( MZFrepo.filebuf_byte ) ) {
        foff = (uint32_t) ( MZFrepo.filebuf - MZFrepo.filebuf_byte );
    }
    unicard_state_put_u32 ( out, foff );
    unicard_state_put_u8 ( out, MZFrepo.filebuf_count );
    unicard_state_put_bytes ( out, MZFrepo.filebuf_byte, sizeof ( MZFrepo.filebuf_byte ) );
    unicard_ff_state_save_fil ( &MZFrepo.fh, out );
    /* velikost a ukazatel FatFs i u souboru zavřeného chybou přesunu stránky (X12) */
    unicard_state_put_u32 ( out, MZFrepo.fh.objsize );
    unicard_state_put_u32 ( out, MZFrepo.fh.fptr );
    unicard_state_put_u8 ( out, MZFrepo.file_mode );
    unicard_state_put_u32 ( out, MZFrepo.offset );
    unicard_state_put_u8 ( out, MZFrepo.dirty );
    unicard_state_put_u32 ( out, MZFrepo.buff_id );
    unicard_state_put_u32 ( out, MZFrepo.addr );
    unicard_state_put_u32 ( out, MZFrepo.preread_addr );
    unicard_state_put_u32 ( out, MZFrepo.preread_ready );
    unicard_ff_state_save_dir ( &MZFrepo.dh, out );

    unicard_state_put_bytes ( out, REPODISK, sizeof ( REPODISK ) );
    unicard_state_put_bytes ( out, s_rev_scratch, sizeof ( s_rev_scratch ) );
    unicard_state_put_str ( out, g_vol.cdir );
    unicard_state_put_u8 ( out, (uint8_t) s_preread_pending );
    unicard_state_put_u8 ( out, s_emu_high );
    unicard_state_put_u32 ( out, (uint32_t) gdgsync_state );
    unicard_state_put_u32 ( out, (uint32_t) gdgsync_value );
    unicard_state_put_str ( out, g_param_format );
    unicard_state_put_u8 ( out, (uint8_t) g_dir_filelist_mode );
    unicard_state_put_u8 ( out, (uint8_t) g_rtc_set_date );
    unicard_state_put_u64 ( out, (uint64_t) s_rtc_offset_s );

    uc3_026_net_state_save ( out );
    /* jednotky karty v zařízeních emulátoru; obrazy nesou snapshoty zařízení */
    unicard_state_put_u8 ( out, s_units.fdc_owned );
    unicard_state_put_str ( out, s_units.qd );
    unicard_state_put_u8 ( out, s_units.ramdisk );
    /* Quick Disk karty bez souboru (E9e, od verze bloku 6): obsah média
     * i se zápisy programu (soubor na SD žádný není); před SIO druhé
     * mechaniky, aby se při obnově SIO nastavilo už na vložené médium */
    uint32_t nm_size = 0;
    uint8_t *nm = s_qdc.nomedia ? unicard_host_qd_medium_copy ( units_qd_on_f4 ( ) ? 0 : 1, &nm_size, NULL ) : NULL;
    if ( nm_size > QD_NOMEDIA_MAX ) nm_size = 0;
    unicard_state_put_u8 ( out, s_qdc.nomedia );
    if ( s_qdc.nomedia ) {
        unicard_state_put_u32 ( out, nm_size );
        if ( nm_size ) unicard_state_put_bytes ( out, nm, nm_size );
    }
    g_free ( nm );
    /* druhá mechanika Quick Disk (MZ-1500, 74h): SIO a hlava; obraz je soubor na SD */
    unicard_host_qd_aux_state_put ( out );
    /* výměna obrazu Quick Disku karty (E9d, od verze bloku 5) */
    unicard_state_put_str ( out, s_units.qd_card );
    unicard_state_put_u8 ( out, s_qdc.wr5b );
    unicard_state_put_u32 ( out, s_qdc.change_time );
    unicard_state_put_u32 ( out, s_qdc.timeout );
    unicard_state_put_u32 ( out, s_qdc.last_pos );
}


int uc3_026_repo_state_load ( st_UNICARD_STATE_R *r ) {
    int missing = 0;
    FRESULT fr;
    uint32_t off;

    MZFrepo.cmd = unicard_state_get_u8 ( r );
    MZFrepo.cmd_phase = unicard_state_get_u8 ( r );
    MZFrepo.cnv_cmd = unicard_state_get_u8 ( r ) ? true : false;
    MZFrepo.ff_res = unicard_state_get_u8 ( r );
    MZFrepo.sts_pos = unicard_state_get_u8 ( r );
    MZFrepo.sts_err = unicard_state_get_u8 ( r ) ? true : false;
    state_get_buf_ptr ( r );
    MZFrepo.buf_count = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, MZFrepo.buf_byte, sizeof ( MZFrepo.buf_byte ) );
    off = unicard_state_get_u32 ( r );
    MZFrepo.filebuf = ( off == STATE_PTR_NULL ) ? NULL : MZFrepo.filebuf_byte + ( ( off >= sizeof ( MZFrepo.filebuf_byte ) ) ? sizeof ( MZFrepo.filebuf_byte ) - 1 : off );
    MZFrepo.filebuf_count = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, MZFrepo.filebuf_byte, sizeof ( MZFrepo.filebuf_byte ) );
    fr = unicard_ff_state_load_fil ( &g_vol, &MZFrepo.fh, r );
    if ( fr == FR_INT_ERR ) return -1;
    if ( fr != FR_OK ) missing = 1;
    {
        uint32_t objsize = unicard_state_get_u32 ( r );
        uint32_t fptr = unicard_state_get_u32 ( r );
        MZFrepo.fh.objsize = objsize;
        MZFrepo.fh.fptr = fptr;
    }
    MZFrepo.file_mode = unicard_state_get_u8 ( r );
    MZFrepo.offset = unicard_state_get_u32 ( r );
    MZFrepo.dirty = unicard_state_get_u8 ( r );
    MZFrepo.buff_id = unicard_state_get_u32 ( r ) ? REPO_BUF_SIZE : 0;
    MZFrepo.addr = unicard_state_get_u32 ( r );
    MZFrepo.preread_addr = unicard_state_get_u32 ( r );
    MZFrepo.preread_ready = unicard_state_get_u32 ( r );
    fr = unicard_ff_state_load_dir ( &g_vol, &MZFrepo.dh, r );
    if ( fr == FR_INT_ERR ) return -1;
    if ( fr != FR_OK ) missing = 1;
    if ( MZFrepo.dh.fs && !MZFrepo.filebuf ) MZFrepo.filebuf = MZFrepo.filebuf_byte;

    unicard_state_get_bytes ( r, REPODISK, sizeof ( REPODISK ) );
    unicard_state_get_bytes ( r, s_rev_scratch, sizeof ( s_rev_scratch ) );
    char *cdir = unicard_state_get_str ( r );
    if ( cdir ) {
        /* pracovní adresář jen uvnitř svazku (jinak kořen) */
        char *chk = unicard_ff_state_host_path ( &g_vol, cdir, 1 );
        if ( !chk ) {
            cdir[0] = 0;
            missing = 1;
        }
        g_free ( chk );
        g_free ( g_vol.cdir );
        g_vol.cdir = cdir;
    }
    s_preread_pending = unicard_state_get_u8 ( r );
    s_emu_high = unicard_state_get_u8 ( r );
    gdgsync_state = (int) unicard_state_get_u32 ( r );
    gdgsync_value = (int) unicard_state_get_u32 ( r );
    char *fmt = unicard_state_get_str ( r );
    g_strlcpy ( s_param_format_copy, fmt ? fmt : "", sizeof ( s_param_format_copy ) );
    g_param_format = s_param_format_copy;
    g_free ( fmt );
    g_dir_filelist_mode = unicard_state_get_u8 ( r ) ? true : false;
    g_rtc_set_date = unicard_state_get_u8 ( r ) ? true : false;
    s_rtc_offset_s = (gint64) unicard_state_get_u64 ( r );

    uc3_026_net_state_load ( r );
    s_units.fdc_owned = unicard_state_get_u8 ( r ) & 0x0F;
    char *qd = unicard_state_get_str ( r );
    g_strlcpy ( s_units.qd, qd ? qd : "", sizeof ( s_units.qd ) );
    g_free ( qd );
    s_units.ramdisk = unicard_state_get_u8 ( r ) ? 1 : 0;
    uint8_t nomedia = unicard_state_get_u8 ( r ) ? 1 : 0;
    uint32_t nm_size = 0;
    uint8_t *nm = NULL;
    if ( nomedia ) {
        nm_size = unicard_state_get_u32 ( r );
        if ( nm_size > QD_NOMEDIA_MAX ) r->err = 1;
        if ( !r->err && nm_size ) {
            nm = g_malloc ( nm_size );
            unicard_state_get_bytes ( r, nm, nm_size );
        }
    }
    if ( r->err ) {
        g_free ( nm );
        return -1;
    }
    /* cesta jen uvnitř svazku (unicard_ff_state_host_path()); odmítnutá =
     * Quick Disk karty bez obrazu */
    char *abs = s_units.qd[0] ? unicard_ff_state_host_path ( &g_vol, s_units.qd, 0 ) : NULL;
    if ( s_units.qd[0] && !abs ) {
        s_units.qd[0] = 0;
        missing = 1;
    }
    if ( nomedia ) {
        /* Quick Disk karty bez souboru: médium z bloku, cesta starého obrazu;
         * SIO druhé mechaniky se nastaví níž (unicard_host_qd_aux_state_get()) */
        if ( units_qd_on_f4 ( ) ) {
            unicard_card_qd_path_set ( abs );
        } else {
            unicard_card_qd_path_set ( NULL );
        }
        if ( !nm || !unicard_host_qd_no_medium ( units_qd_on_f4 ( ) ? 0 : 1, nm, nm_size ) ) nomedia = 0;
    } else if ( units_qd_on_f4 ( ) ) {
        /* cesta obrazu QD karty pro qdisk_open(); snapshot Quick Disku vložený
         * obraz nemění, jiná strana obrazu (E9d) se vloží znovu */
        unicard_host_qd_state_sync ( abs );
    } else {
        /* MZ-1500: druhá mechanika nemá vlastní snapshot - obraz znovu
         * otevřít a pak nastavit SIO a hlavu z bloku */
        unicard_card_qd_path_set ( NULL );
        if ( !unicard_host_qd_aux_attach ( abs ) && abs ) missing = 1;
    }
    g_free ( abs );
    g_free ( nm );
    ( void ) unicard_host_qd_aux_state_get ( r );
    char *qd_card = unicard_state_get_str ( r );
    g_strlcpy ( s_units.qd_card, qd_card ? qd_card : "", sizeof ( s_units.qd_card ) );
    g_free ( qd_card );
    s_qdc.wr5b = unicard_state_get_u8 ( r );
    s_qdc.change_time = unicard_state_get_u32 ( r );
    s_qdc.timeout = unicard_state_get_u32 ( r );
    s_qdc.last_pos = unicard_state_get_u32 ( r );
    if ( !s_qdc.change_time ) s_qdc.change_time = 3;
    s_qdc.nomedia = nomedia;
    if ( r->err ) return -1;
    return missing;
}


void uc3_026_repo_rtc_state_save ( GByteArray *out ) {
    /* S platným časem (`raw` = 0) jsou registry jen pracovní kopie z posledního
     * čtení hodin hostitele: do bloku jdou nuly, aby otisk stavu na čase čtení
     * nezávisel. */
    const int raw = s_rtc.raw;
    unicard_state_put_u8 ( out, (uint8_t) raw );
    unicard_state_put_u8 ( out, raw ? s_rtc.sec : 0 );
    unicard_state_put_u8 ( out, raw ? s_rtc.min : 0 );
    unicard_state_put_u8 ( out, raw ? s_rtc.hour : 0 );
    unicard_state_put_u8 ( out, raw ? s_rtc.date : 0 );
    unicard_state_put_u8 ( out, raw ? s_rtc.month_wd : 0 );
    unicard_state_put_u8 ( out, raw ? s_rtc.year : 0 );
    unicard_state_put_u64 ( out, raw ? (uint64_t) s_rtc.ref : 0 );
}


void uc3_026_repo_rtc_state_load ( st_UNICARD_STATE_R *r ) {
    if ( !r ) {
        memset ( &s_rtc, 0, sizeof ( s_rtc ) );
        return;
    }
    s_rtc.raw = unicard_state_get_u8 ( r ) ? 1 : 0;
    s_rtc.sec = unicard_state_get_u8 ( r );
    s_rtc.min = unicard_state_get_u8 ( r );
    s_rtc.hour = unicard_state_get_u8 ( r );
    s_rtc.date = unicard_state_get_u8 ( r );
    s_rtc.month_wd = unicard_state_get_u8 ( r );
    s_rtc.year = unicard_state_get_u8 ( r );
    s_rtc.ref = (int64_t) unicard_state_get_u64 ( r );
}
