/*
 * File:   uc3_037_repo.c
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
 * Přenos zdrojáku firmwaru Unicard mk3b 0.37 (repozitář unicard-mk3b, commit
 * 2feaff1, soubory src/emu_MZFREPO.c, src/interrupt.c, src/opencpu.c, src/utils.c,
 * src/USARTshell.c;
 * Copyright (c) 2009 Michal Hucik, (c) 2012 Bohumil Novacek, úpravy Martin
 * Lukasek; GPL). Přepis do emulátoru: rozhodnutí R8 plánu unicard-fw037.
 */

/**
 * @file uc3_037_repo.c
 * @brief Firmware 0.37: repozitář karty (kontrakt v uc3_037_repo.h).
 *
 * Věrný přenos `emu_MZFREPO.c` (`2feaff1`) nad modelem FatFs unicard_ff:
 * stejné proměnné (MZFrepo, REPODISK 2 x 4 KB, fáze příkazu, ukazatel stavu),
 * stejné funkce a stejné pořadí kroků, včetně chyb vydané verze (převod
 * SharpASCII jedním směrem, MOUNT neexistujícího obrazu ERROR 0/0, STORNO
 * nezavírá proud GETCONFIG, neznámý příkaz nemění fázi...). Obsluha sběrnice
 * z `interrupt.c` (RKEY, rychlé čtení souboru jen na 51h, zrcadla 52h a 53h
 * pomalou cestou) je ve funkcích uc3_037_repo_write() a uc3_037_repo_read().
 * Příkaz `KEY` shellu karty, který frontu RKEY plní, je uc3_037_repo_rkey_shell()
 * (v emulátoru ho volá nástroj MCP `emu_unicard_rkey`).
 *
 * Co hlavní smyčka karty dělá "na pozadí":
 * - předčtení další stránky (EVENT_REPO_PREREAD) se provede hned po
 *   dokončení přístupu na port, který ho vyžádal (na kartě v příštím
 *   průchodu hlavní smyčky; rozdíl je jen v délce WAIT),
 * - COPY (EVENT_REPO_COPY) postupuje podle emulovaného času: jeden krok
 *   (čtení, nebo zápis kusu 4 KB) za UC3_037_COPY_STEP_MS; zpoždění se
 *   dohání při každém přístupu na porty karty a při resetu MZ.
 *
 * Vědomé odchylky od `2feaff1` jsou v kódu označené "Odchylka" a vypsané
 * v devdoc/unicard/firmware-moduly.md; co zdroják nerozhodne, nese
 * `[neověřeno]` a je mezi otevřenými otázkami tamtéž.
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
#include "uc3_037_repo.h"
#include "uc3_037_net.h"
#include "uc3_037_srom.h"


/* ------------------------------------------------------------------------
 * Konstanty emu_MZFREPO.c
 * ------------------------------------------------------------------------ */

#define RETURN_EMU_OK  0                /**< Návratová hodnota obsluhy: úspěch (odvozeno z použití). */
#define RETURN_EMU_ERR 1                /**< Návratová hodnota obsluhy: chyba (odvozeno z použití). */

/** @brief Velikost stránky cache souboru. */
#define REPO_BUF_SIZE       0x1000
/** @brief Ofset ve stránce. */
#define REPODISK_MASK_LOW   ( (uint32_t) ( REPO_BUF_SIZE - 1 ) )
/** @brief Začátek stránky. */
#define REPODISK_MASK_HI    ( (uint32_t) ( ~REPODISK_MASK_LOW ) )

/**
 * @name Kódy příkazů repozitáře (2feaff1 src/emu_MZFREPO.c, ř. 281 až 527)
 * Texty podle komentářů zdroje. OpenCPU (CAh až CEh) je ve zdroji za `#ifdef OPEN_CPU`,
 * GDGSYNC za `#ifndef MZX`.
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
#define cmdLISTVOL      0x90            /**< Svazky jako MZPico: "sd:" 0x0d, s funkční sítí i "cloud:" 0x0d. */
#define cmdGETCONFIG    0x92            /**< UC API rev 2: str sekce - proud záznamů 80 B (klíč 16 + hodnota 64). */
#define cmdINFO         0x95            /**< Informace o zařízení a podporovaných rozšířeních.
                                         *   Výstup: 16B - UC API rev 2 (UC-UniMgr docs/api.md): [0] revize rozšíření 2, [1] deska,
                                         *   [3] příznaky MZPico (bit 3 = NET), [8-9] příznaky UC, ostatní 0. Revize 1 (fw 0.26 s NET)
                                         *   měla v [1] typ počítače. (Ve zdroji je popis výstupu zapsaný až za řádkem cmdLISTVOL.) */
#define cmdMOUNTS       0x98            /**< UC API rev 2: připojené obrazy jednotek, řádky "j:cesta" 0x0d. */
#define cmdSETCONFIG    0x99            /**< UC API rev 2: str sekce, str klíč, str hodnota (prázdná = smazat). */
#define cmdCOPY         0x9A            /**< UC API rev 2: str zdroj, str cíl - kopie souboru, cíl přepíše. */
#define cmdRESTART      0x9B            /**< UC API rev 2: repozitář jako po zapnutí, znovu načíst síť. */
#define cmdCPUADDR      0xCA            /**< OpenCPU: nastavení adresy pro čtení a zápis. */
#define cmdCPUWRITE     0xCB            /**< OpenCPU: zápis bajtu s inkrementací adresy. */
#define cmdCPUREAD      0xCC            /**< OpenCPU: čtení bajtu s inkrementací adresy. */
#define cmdCPUCALL      0xCD            /**< OpenCPU: spuštění od adresy. */
#define cmdCPUREAD16    0xCE            /**< OpenCPU: čtení 16 bajtů s inkrementací adresy. */
#define cmdINTGETC      0xF0            /**< Getchar - přečtení 1B na datovém portu z otevřeného souboru.
                                         *   Interní příkaz, provádí se jinak než přes CMD port. */
#define cmdINTPUTC      0xF1            /**< Putchar - zápis 1B na datový port do otevřeného souboru.
                                         *   Interní příkaz, provádí se jinak než přes CMD port. */
/** @} */

/** @brief RKEY (interrupt.c UC_RKEY): zápis na 50h ohlásí čtení klávesy z 51h. */
#define UC_RKEY         0x9C
/** @brief Délka fronty RKEY (interrupt.c RKEY_N). */
#define RKEY_N          64

/**
 * @name Příznaky INFO (2feaff1 src/emu_MZFREPO.c, ř. 482 až 495)
 * INFO [8-9]: příznaky UC (WORD LE), co karta z UC API rev 2 umí; UC_INFO_BOARD_MK3B je INFO [1].
 */
/** @{ */
#define UC_INFO_CONFIG      0x0001      /**< GETCONFIG 92h, SETCONFIG 99h. */
#define UC_INFO_MOUNTS      0x0002      /**< MOUNTS 98h. */
#define UC_INFO_COPY        0x0004      /**< COPY 9Ah. */
#define UC_INFO_SEEK        0x0008      /**< SEEK a TELL podle logické pozice. */
#define UC_INFO_LFN         0x0010      /**< Dlouhé jméno ve FILINFO. */
#define UC_INFO_EJECT_OK    0x0020      /**< MOUNT s prázdnou cestou hlásí OK. */
#define UC_INFO_RESTART     0x0040      /**< RESTART 9Bh. */
#define UC_INFO_CLOUD       0x0080      /**< Svazek cloud: (FILELIST, READDIR, OPEN, COPY), LISTVOL 90h. */
#define UC_INFO_RKEY        0x0100      /**< Vzdálené klávesy RKEY 9Ch (interrupt.c, příkaz shellu KEY; fw 0.37). */
/** @brief Příznaky, které karta hlásí v INFO bajtech 8 a 9 (odvozeno z použití; zdroj bez komentáře). */
#define UC_INFO_FLAGS       ( UC_INFO_SEEK | UC_INFO_LFN | UC_INFO_EJECT_OK | UC_INFO_MOUNTS | UC_INFO_COPY | UC_INFO_CONFIG | \
                              UC_INFO_RESTART | UC_INFO_CLOUD | UC_INFO_RKEY )
#define UC_INFO_BOARD_MK3B  0x01        /**< INFO [1]: Unicard mk3b. */
/** @} */

/**
 * @name Kódy chyb (2feaff1 src/emu_MZFREPO.c, ř. 497 až 505)
 * Chybový kód ve stavu bajt 2 při ERROR (UC API rev 2, podle MZPico).
 * NET příkazy mají vlastní kódy 6 až 11.
 */
/** @{ */
#define UC_ERR_NONE             0       /**< Neuvedeno. */
#define UC_ERR_NOT_IMPLEMENTED  1       /**< Neznámý příkaz. */
#define UC_ERR_BAD_PARAM        2       /**< Neplatný parametr. */
#define UC_ERR_OVERFLOW         3       /**< Přetečení bufferu parametrů. */
#define UC_ERR_NO_FILE          4       /**< Není otevřený soubor (nebo není pro zápis). */
#define UC_ERR_BUSY             5       /**< Operace na pozadí, otevřený soubor. */
#define UC_ERR_FATFS            6       /**< Chyba FatFs, FRESULT ve stavu bajt 3. */
#define UC_ERR_CLOUD            7       /**< Chyba cloudu, CLOUD_ERR_* ve stavu bajt 3 (jako MZPico). */
/** @} */

/**
 * @name Fáze vykonávání příkazu (2feaff1 src/emu_MZFREPO.c, ř. 529 až 539)
 * DONE, PARAMRQ a DOUTRQ jsou stavy viditelné zvenku, ostatní interní; NETWAIT čeká
 * NETCREATE / NETJOIN na odpověď relay, CLOUDWAIT výpis nebo stažení z cloud: (obojí
 * stav IN_PROGRESS).
 */
/** @{ */
#define phsDONE     0x00                /**< Hotovo. */
#define phsPARAMRQ  0x01                /**< Čekáme na parametry. */
#define phsDOUTRQ   0x02                /**< Čekáme na vyzvednutí výstupních dat. */
#define phsSTART    0x03                /**< Interní stav: příkaz byl právě vložen. */
#define phsPARAM    0x04                /**< Interní stav: přijali jsme 1B parametru. */
#define phsPARAMOK  0x05                /**< Interní stav: všechny parametry byly vloženy, GO! */
#define phsWORK     0x06                /**< Interní stav: pracovní cyklus (načtení další položky adresáře :-). */
#define phsNETWAIT  0x07                /**< Interní stav: NET příkaz čeká na odpověď relay (status IN_PROGRESS). */
#define phsCLOUDWAIT 0x08               /**< Interní stav: cloud: výpis nebo stažení běží na pozadí (status IN_PROGRESS). */
/** @} */

/** @brief cloud: FILELIST / READDIR (výpis na pozadí). */
#define CLOUD_OP_DIR        1
/** @brief cloud: OPEN (stažení do CLOUD_CACHE, pak otevření). */
#define CLOUD_OP_OPEN       2
/** @brief cloud: COPY z cloudu na SD (stažení rovnou do cíle). */
#define CLOUD_OP_COPY       3
/** @brief Soubor, do kterého OPEN z cloudu stahuje. */
#define CLOUD_CACHE         "/unicard/cloud.tmp"

#define PARAM_BUFFER_SIZE   255         /**< Velikost bufferu parametrů a výstupu příkazu (odvozeno z použití: buf_byte[]). */
#define FILE_BUFFER_SIZE    55          /**< Velikost bufferu souboru (význam odvozený ze jména): FILINFO 23 + _MAX_LFN = 55, FILELIST 32 + 20 = 52. */
/** @brief FF_MAX_LFN firmwaru 0.37 (ffconf.h). */
#define FF_MAX_LFN          32

/** @brief version.h: APP_VER_MAJOR. */
#define APP_VERSION         0
/** @brief version.h: APP_VER_MINOR. */
#define APP_REVISION        37
/** @brief version.h: APP_VER_PCTYPE (PCTYPE_MZ800). */
#define APP_PC_TYPE         0
/** @brief version.h: APP_VER_SUBTYPE. */
#define APP_PC_SUBTYPE      3
/** @brief version.c: app_text_description (build pro MZ-800). */
#define APP_TEXT            "MZ800"

/** @brief COPY: kus (COPY_CHUNK = REPO_BUF_SIZE). */
#define COPY_CHUNK          REPO_BUF_SIZE
/**
 * @brief COPY: emulovaný čas jednoho kroku (čtení, nebo zápis kusu) v ms.
 *
 * Komentář firmwaru u COPY_CHUNK: "kus trva asi 8 ms" (čtení i zápis);
 * krok je polovina. [neověřeno měřením na kartě]
 */
#define UC3_037_COPY_STEP_MS 4

/** @brief OpenCPU: začátek SRAM3 (opencpu.c OPENCPU_BASE). */
#define OPENCPU_BASE        0x20020000u
/** @brief OpenCPU: konec SRAM3. */
#define OPENCPU_END         0x20030000u

#define true    1                       /**< Pravdivá hodnota (ve zdroji oddíl "definice bool"). */
#define false   0                       /**< Nepravdivá hodnota (ve zdroji oddíl "definice bool"). */
typedef int bool_t;


/* ------------------------------------------------------------------------
 * Stav (emu_MZFREPO.c, interrupt.c, opencpu.c)
 * ------------------------------------------------------------------------ */

/**
 * @brief Stav repozitáře (MZFrepo v emu_MZFREPO.c).
 *
 * Invariant: `buf` ukazuje do `buf_byte`, na `offset` nebo `size` (TELL, SIZE);
 * `filebuf` do `filebuf_byte`. Soubor je otevřený, když `fh.fs` != NULL,
 * adresář, když `dh.fs` != NULL.
 */
static struct {
    uint8_t cmd;                    /**< Poslední příkaz (stav bajt 1; F0h/F1h po čtení/zápisu souboru). */
    uint8_t cmd_phase;              /**< Fáze příkazu phs*. */
    bool_t cnv_cmd;                 /**< Převod SharpASCII parametrů a textových výstupů (SHASCII). */
    uint8_t ff_res;                 /**< FRESULT poslední operace (stav bajt 3). */
    uint8_t sts_pos;                /**< Ukazatel čtení stavu (255 = zaparkováno). */
    bool_t sts_err;                 /**< Stav hlásí ERROR (bit 7). */
    uint8_t err_code;               /**< Kód chyby UC_ERR_* (stav bajt 2 při ERROR). */
    uint8_t *buf;                   /**< Ukazatel parametrů nebo výstupu. */
    uint8_t buf_count;              /**< Zbývající bajty parametrů nebo výstupu. */
    uint8_t buf_byte[PARAM_BUFFER_SIZE]; /**< Buffer parametrů a výstupu (255 B). */
    uint8_t *filebuf;               /**< Ukazatel do záznamu adresáře. */
    uint8_t filebuf_count;          /**< Zbývající bajty záznamu adresáře. */
    uint8_t filebuf_byte[FILE_BUFFER_SIZE]; /**< Záznam READDIR (55 B) nebo FILELIST. */
    st_UNICARD_FF_FIL fh;           /**< Otevřený soubor repozitáře. */
    uint8_t file_mode;              /**< Režim OPEN, jak ho chtěl klient (bity 3 a 4 stavu, převod 20h). */
    uint32_t offset;                /**< Pozice klienta v souboru. */
    uint32_t size;                  /**< Velikost pro klienta (i s neuloženou cache). */
    uint8_t dirty;                  /**< Stránka cache změněná. */
    uint32_t buff_id;               /**< Polovina REPODISK s aktuální stránkou (0 nebo 1000h). */
    uint32_t addr;                  /**< Adresa stránky v aktuální polovině. */
    uint32_t preread_addr;          /**< Adresa předčítané stránky. */
    uint32_t preread_ready;         /**< Předčteno bajtů (0 = nepředčteno). */
    st_UNICARD_FF_DIR dh;           /**< Otevřený adresář (READDIR, FILELIST). */
} MZFrepo;

/** @brief Cache stránek souboru (a buffer COPY, GETCONFIG, SETCONFIG). */
static uint8_t REPODISK[REPO_BUF_SIZE * 2];

/** @brief Svazek SD karty. */
static st_UNICARD_FF g_vol;

/** @brief Čeká předčtení (EVENT_REPO_PREREAD). */
static int s_preread_pending;

/**
 * @brief Horní bajt adresy posledního zápisu rychlou cestou (interrupt.c EMU_high).
 *
 * Firmware ho nastaví jen v přerušení pro zápis 03h nebo 0Bh na 50h
 * (iowrEMU); GDGSYNC na zrcadle 52h jde pomalou cestou a čte tedy hodnotu
 * z posledního takového zápisu.
 */
static uint8_t s_emu_high;
/** @brief GDGSYNC: krok sekvence 55h, AAh, n, ~n (emu_MZFREPO.c gdgsync_state). */
static int gdgsync_state;
/** @brief GDGSYNC: hodnota n (gdgsync_value). */
static int gdgsync_value;

static uint8_t g_cfg_active;
static const char *g_param_format;
static bool_t g_dir_filelist_mode;
static bool_t g_rtc_set_date;
static uint8_t g_mounts_unit;

/* COPY */
static st_UNICARD_FF_FIL g_copy_in;
static st_UNICARD_FF_FIL g_copy_out;
static uint8_t g_copy_active;
static char *g_copy_dst;
static uint32_t g_copy_len;
/** @brief Emulovaný čas příštího kroku COPY (ms). */
static uint64_t g_copy_due_ms;

/* cloud: (emu_MZFREPO.c "Svazek cloud:") */
/** @brief CLOUD_OP_*, běží ve fázi phsCLOUDWAIT; 0 = nic. */
static uint8_t g_cloud_op;
/** @brief Proud záznamů výpisu cloudu (stav bit 2). */
static uint8_t g_cloud_dir;
/** @brief Cíl stahování: CLOUD_CACHE, nebo cíl COPY v MZFrepo.buf_byte. */
static const char *g_cloud_dst;
/** @brief Režim OPEN (FA_READ a převod 20h). */
static uint8_t g_cloud_mode;
/** @brief Další záznam ve výpisu (posun v textu uc3_037_cloud_list_text()). */
static uint16_t g_cloud_pos;

/* GETCONFIG */
#define CFG_FILE_MAX    REPO_BUF_SIZE   /**< Největší konfigurační soubor: 4 KB, větší = FR_DENIED (komentář nad GETCONFIG ve zdroji). */
#define CFG_KEY_SIZE    16              /**< Délka klíče v záznamu GETCONFIG (klíč 16 + hodnota 64, komentář cmdGETCONFIG). */
#define CFG_VALUE_SIZE  64              /**< Délka hodnoty v záznamu GETCONFIG (klíč 16 + hodnota 64, komentář cmdGETCONFIG). */
#define CFG_REC_SIZE    ( CFG_KEY_SIZE + CFG_VALUE_SIZE ) /**< Délka záznamu GETCONFIG, 80 B (komentář cmdGETCONFIG). */
static uint16_t g_cfg_pos;  /**< GETCONFIG: pozice čtení obsahu v REPODISK (emu_MZFREPO.c 2feaff1). */
static uint16_t g_cfg_len;  /**< GETCONFIG: délka obsahu v REPODISK (emu_MZFREPO.c 2feaff1). */
static char g_cfg_sec[16];
static char g_cfg_cur[16];
static uint8_t g_cfg_count;
static uint8_t *g_cfg_ptr;

/* RKEY (interrupt.c) */
static uint8_t rkey_buf[RKEY_N];
static uint8_t rkey_r;      /**< Čtení z fronty rkey_buf (interrupt.c 2feaff1; odvozeno z použití). */
static uint8_t rkey_w;      /**< Zápis do fronty rkey_buf, fronta prázdná při rkey_r == rkey_w (interrupt.c 2feaff1; odvozeno z použití). */
static uint8_t rkey_req;    /**< RKEY zapsán: příští čtení dat (51h) je další klávesa, 0 = žádná (komentář interrupt.c 2feaff1). */

/**
 * @brief Poslední bajt, který repozitář vrátil pomalou cestou (E2-1, varianta b).
 *
 * Ve vydané binárce 0.37 překladač vložil všech sedm obsluh `RUN_*_read`
 * (`main.c`) do `main()` a jejich proměnná `data` je jedno sdílené místo
 * `[sp,#12]` rámce `main()`; `emu_MZFREPO_read` ve větvi neznámého příkazu
 * ve fázi výstupu do `*io_data` nic nezapíše, takže na sběrnici jde, co tam
 * zůstalo z posledního pomalého čtení (`plans/E7b-sit.md` oddíl 8; závěr
 * z disassembly, [neověřeno na kartě]). Emulátor si drží jen čtení
 * repozitáře (každé čtení 50h a každé čtení 51h mimo rychlou cestu
 * přerušení); RAM disk, Quick Disk, FDD a další zařízení karty, která sdílí
 * totéž místo, obsluhují zařízení emulátoru a hodnotu nemění (odchylka).
 * Po zapnutí karty 0 (na kartě obsah po inicializaci knihovny Keil,
 * neznámý); reset MZ ji nemění (rámec `main()` trvá).
 */
static uint8_t s_slow_last;

/* OpenCPU (opencpu.c) na F429: SRAM3 jako paměť, kód ARM se nespouští. */
static uint8_t s_sram3[OPENCPU_END - OPENCPU_BASE];
static uint32_t s_cpu_rw_addr;

/**
 * @brief Posun hodin karty proti hodinám hostitele v sekundách (RTCSETD, RTCSETT).
 *
 * Odchylka: skutečná karta má RTC zálohované baterií; emulátor drží posun jen
 * v rámci běhu programu (přežije odpojení karty, ne restart emulátoru).
 */
static gint64 s_rtc_offset_s;


/* ------------------------------------------------------------------------
 * Čas a hodiny
 * ------------------------------------------------------------------------ */

/** @brief Emulovaný čas v ms (takty GDG od startu). @return ms. */
static uint64_t now_ms ( void ) {
    return ( (uint64_t) gdg_get_total_ticks ( ) * 1000ULL ) / (uint64_t) GDGCLK_BASE;
}


/**
 * @brief Hodiny karty: čas hostitele (unicard_read_rtc, i při záznamu vstupů) + posun.
 * @return Místní čas (g_date_time_unref).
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


/** @brief GET_FATTIME karty (diskio.c get_fattime z RTC). @param fd Datum. @param ft Čas. */
static void rtc_fattime ( uint16_t *fd, uint16_t *ft ) {
    GDateTime *dt = rtc_now ( );
    if ( !dt ) {
        *fd = ( 1 << 5 ) | 1;
        *ft = 0;
        return;
    }
    int y = g_date_time_get_year ( dt );
    *fd = (uint16_t) ( ( ( ( y - 1980 ) & 0x7F ) << 9 ) | ( g_date_time_get_month ( dt ) << 5 ) | g_date_time_get_day_of_month ( dt ) );
    *ft = (uint16_t) ( ( g_date_time_get_hour ( dt ) << 11 ) | ( g_date_time_get_minute ( dt ) << 5 ) | ( g_date_time_get_second ( dt ) >> 1 ) );
    g_date_time_unref ( dt );
}


/* ------------------------------------------------------------------------
 * Cache souboru (emu_MZFREPO.c)
 * ------------------------------------------------------------------------ */

/** @brief set_event(EVENT_REPO_PREREAD). */
static void set_event_preread ( void ) {
    s_preread_pending = 1;
}


/** @brief emu_MZFREPO_preread. */
static void emu_MZFREPO_preread ( void ) {
    uint32_t s1;
    if ( ( MZFrepo.preread_ready == 0 ) && ( MZFrepo.addr != MZFrepo.preread_addr ) && ( MZFrepo.preread_addr <= MZFrepo.fh.objsize ) ) {
        if ( FR_OK != unicard_ff_lseek ( &MZFrepo.fh, MZFrepo.preread_addr ) ) return;
        if ( FR_OK != unicard_ff_read ( &MZFrepo.fh, &REPODISK[MZFrepo.buff_id ^ REPO_BUF_SIZE], REPO_BUF_SIZE, &s1 ) ) return;
        if ( ( s1 > 0 ) && ( s1 <= REPO_BUF_SIZE ) ) {
            memset ( &REPODISK[( MZFrepo.buff_id ^ REPO_BUF_SIZE ) + s1], 0, REPO_BUF_SIZE - s1 );
            MZFrepo.preread_ready = s1;
        }
    }
}


/** @brief emu_RAMDISC_fsync: změněnou stránku cache do souboru. @return FRESULT. */
static uint8_t emu_RAMDISC_fsync ( void ) {
    uint32_t s1, len = 0;
    FRESULT res = FR_OK;
    if ( MZFrepo.dirty ) {
        if ( MZFrepo.offset >= MZFrepo.addr + REPO_BUF_SIZE )
            len = REPO_BUF_SIZE;
        else if ( MZFrepo.offset > MZFrepo.addr )
            len = MZFrepo.offset - MZFrepo.addr;
        res = unicard_ff_lseek ( &MZFrepo.fh, MZFrepo.addr );
        if ( ( FR_OK == res ) && len ) {
            res = unicard_ff_write ( &MZFrepo.fh, &REPODISK[MZFrepo.buff_id], len, &s1 );
            if ( ( FR_OK == res ) && ( s1 != len ) ) res = FR_DENIED;
        }
        MZFrepo.dirty = 0;
    }
    return (uint8_t) res;
}


/** @brief emu_REPODISC_seek: přesun na stránku `addr`. @param addr Pozice. @return FRESULT. */
static uint8_t emu_REPODISC_seek ( uint32_t addr ) {
    uint32_t s1;
    uint8_t wres = FR_OK;
    if ( MZFrepo.dirty ) {
        wres = emu_RAMDISC_fsync ( );
        if ( MZFrepo.preread_addr == ( addr & REPODISK_MASK_HI ) ) {
            MZFrepo.preread_ready = 0;
        }
    }
    if ( ( MZFrepo.preread_ready >= 1 ) && ( MZFrepo.preread_addr == ( addr & REPODISK_MASK_HI ) ) ) {
        MZFrepo.buff_id ^= REPO_BUF_SIZE;
        MZFrepo.preread_ready = 0;
        MZFrepo.addr = ( addr & REPODISK_MASK_HI );
        MZFrepo.offset = addr;
        return wres;
    } else if ( FR_OK != unicard_ff_lseek ( &MZFrepo.fh, addr & REPODISK_MASK_HI ) ) {
        unicard_ff_close ( &MZFrepo.fh );
        return FR_INVALID_PARAMETER;
    }
    if ( FR_OK != unicard_ff_read ( &MZFrepo.fh, &REPODISK[MZFrepo.buff_id], REPO_BUF_SIZE, &s1 ) ) {
        unicard_ff_close ( &MZFrepo.fh );
        return FR_DISK_ERR;
    }
    if ( s1 < REPO_BUF_SIZE ) memset ( &REPODISK[MZFrepo.buff_id + s1], 0, REPO_BUF_SIZE - s1 );
    if ( MZFrepo.fh.objsize > MZFrepo.size ) MZFrepo.size = MZFrepo.fh.objsize;
    MZFrepo.addr = ( addr & REPODISK_MASK_HI );
    MZFrepo.offset = addr;
    return wres;
}


/** @brief Požadavek na předčtení další stránky (repo_read1, repo_write1). */
static void request_preread ( void ) {
    if ( ( !s_preread_pending ) &&
         ( ( MZFrepo.preread_ready == 0 ) || ( MZFrepo.preread_addr != ( MZFrepo.offset & REPODISK_MASK_HI ) + REPO_BUF_SIZE ) ) ) {
        MZFrepo.preread_ready = 0;
        MZFrepo.preread_addr = ( MZFrepo.offset & REPODISK_MASK_HI ) + REPO_BUF_SIZE;
        set_event_preread ( );
    }
}


/** @brief repo_read1. @param sync1 Bajt. @return FRESULT přesunu stránky. */
static uint8_t repo_read1 ( uint8_t *sync1 ) {
    uint8_t res = FR_OK;
    if ( ( MZFrepo.offset & REPODISK_MASK_HI ) != MZFrepo.addr ) {
        res = emu_REPODISC_seek ( MZFrepo.offset );
    } else {
        request_preread ( );
    }
    if ( MZFrepo.offset >= MZFrepo.size ) *sync1 = 0;
    else {
        *sync1 = REPODISK[( MZFrepo.offset & REPODISK_MASK_LOW ) | MZFrepo.buff_id];
        MZFrepo.offset++;
    }
    return res;
}


/** @brief repo_write1. @param sync1 Bajt. @return FRESULT přesunu stránky. */
static uint8_t repo_write1 ( uint8_t sync1 ) {
    uint8_t res = FR_OK;
    if ( ( MZFrepo.offset & REPODISK_MASK_HI ) != MZFrepo.addr ) {
        res = emu_REPODISC_seek ( MZFrepo.offset );
    } else {
        request_preread ( );
    }
    REPODISK[( MZFrepo.offset & REPODISK_MASK_LOW ) | MZFrepo.buff_id] = sync1;
    MZFrepo.dirty = 1;
    MZFrepo.offset++;
    if ( MZFrepo.offset > MZFrepo.size ) MZFrepo.size = MZFrepo.offset;
    return res;
}


/**
 * @brief emu_MZFREPO_read_interrupt: rychlé čtení souboru z 51h v přerušení.
 *
 * Na kartě volí rychlou nebo pomalou cestu i časování SD (je-li předčtená
 * stránka hotová); v modelu je předčtení vždy hotové před dalším přístupem
 * [neověřeno: rozdíl je vidět jen v bajtu 3 stavu, rychlá cesta ho nenuluje].
 * @param io_data Bajt.
 * @return 1 = obslouženo.
 */
static int emu_MZFREPO_read_interrupt ( uint8_t *io_data ) {
    if ( phsDOUTRQ == MZFrepo.cmd_phase ) return 0;
    if ( MZFrepo.dh.fs ) return 0;
    if ( !( MZFrepo.fh.fs ) ) return 0;
    if ( MZFrepo.file_mode & 0x20 ) return 0;

    if ( ( ( MZFrepo.offset & REPODISK_MASK_HI ) ) != MZFrepo.addr ) {
        if ( ( MZFrepo.preread_ready ) && ( !MZFrepo.dirty ) && ( ( ( MZFrepo.offset & REPODISK_MASK_HI ) ) == MZFrepo.preread_addr ) ) {
            MZFrepo.buff_id ^= REPO_BUF_SIZE;
            MZFrepo.preread_ready = 0;
            MZFrepo.addr = MZFrepo.preread_addr;
        } else return 0;
    } else {
        request_preread ( );
    }
    if ( MZFrepo.offset >= MZFrepo.size )
        *io_data = 0;
    else {
        *io_data = REPODISK[( MZFrepo.offset & REPODISK_MASK_LOW ) | MZFrepo.buff_id];
        MZFrepo.offset++;
    }
    MZFrepo.sts_pos = 0x00;
    MZFrepo.sts_err = false;
    MZFrepo.cmd = cmdINTGETC;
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


/** @brief long2dec: desítkový zápis uint32. @param l Číslo. @param dec Výstup. @return dec. */
static char* long2dec ( uint32_t l, char *dec ) {
    uint32_t num = 1000000000;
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
    MZFrepo.buf_count--;
    if ( MZFrepo.buf_count ) {
        MZFrepo.cmd_phase = phsDOUTRQ;
    } else {
        MZFrepo.cmd_phase = phsDONE;
    }
    return ret_val;
}


/**
 * @brief InputParams: příjem parametru podle g_param_format (B, S, X).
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
            if ( len > sizeof ( MZFrepo.buf_byte ) - 3 ) return -1;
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
                 * (parametry po neznámém příkazu, který fázi nezměnil;
                 * emu_MZFREPO.c InputParams); čte pak paměť za řetězcem. Tady ukazatel
                 * zůstane na konci formátu. [neověřeno, co karta pak dělá] */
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
 * z parametru (bity 0 až 14) bez ohledu na velikost bufferu parametrů. Verze 0.37 délku nad 252 B odmítne už v InputParams (`emu_MZFREPO.c` ř. 911), takže tady je omezení jen obranné.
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
        uc3_037_tcp_send ( &MZFrepo.buf_byte[2], len, now );
        return;
    }
    memcpy ( s_tcpsend_tmp, &MZFrepo.buf_byte[2], avail );
    memset ( &s_tcpsend_tmp[avail], 0x00, len - avail );
    uc3_037_tcp_send ( s_tcpsend_tmp, len, now );
}


/** @brief CloseDir: zavře adresář a proud výpisu cloudu. */
static void CloseDir ( void ) {
    unicard_ff_closedir ( &MZFrepo.dh );
    g_cloud_dir = 0;
}


/** @brief emuCLOUD_is_path: cesta "cloud:". @param path Cesta. @return 1 ano. */
static int cloud_is_path ( const char *path ) {
    return uc3_037_cloud_is_path ( path );
}


static void pack_lfn ( uint8_t *dst, const char *name );
static void open_file ( const char *path );


/**
 * @brief cloud_error: chyba požadavku do stavu.
 *
 * CLOUD_ERR_FS = kód 6 (FatFs) s FRESULT v bajtu 3, ostatní kód 7 (cloud)
 * a CLOUD_ERR_* v bajtu 3 (jako MZPico).
 * @param r Kód UC3_037_CLOUD_ERR_*.
 * @param fr FRESULT při UC3_037_CLOUD_ERR_FS.
 */
static void cloud_error ( int r, uint8_t fr ) {
    MZFrepo.sts_err = true;
    if ( UC3_037_CLOUD_ERR_FS == r ) {
        MZFrepo.err_code = UC_ERR_NONE;     /* = 6 FATFS s FRESULT v bajtu 3 */
        MZFrepo.ff_res = fr;
    } else {
        MZFrepo.err_code = UC_ERR_CLOUD;
        MZFrepo.ff_res = (uint8_t) r;
    }
}


/** @brief cloud_wait: požadavek běží na pozadí (stav bit 6). @param op CLOUD_OP_*. */
static void cloud_wait ( uint8_t op ) {
    g_cloud_op = op;
    MZFrepo.cmd_phase = phsCLOUDWAIT;
    MZFrepo.sts_err = false;
}


/** @brief cloud_start_dir: výpis na pozadí, pak záznamy z cloud_dir_next(). @param path Cesta `cloud:/...`. */
static void cloud_start_dir ( const char *path ) {
    int r = uc3_037_cloud_list ( path );
    if ( r ) {
        cloud_error ( r, FR_OK );
        return;
    }
    cloud_wait ( CLOUD_OP_DIR );
}


/**
 * @brief cloud_get: otevře cíl stahování (u CLOUD_CACHE založí chybějící `/unicard`) a spustí stažení.
 *
 * Read-only SD: otevření pro zápis vrátí FR_WRITE_PROTECTED (unicard_ff_open()),
 * stažení se nespustí a SD se nezmění.
 * @param src Cesta v cloudu.
 * @param dst Cíl na SD (CLOUD_CACHE nebo cíl COPY v MZFrepo.buf_byte; musí platit do výsledku).
 * @param op CLOUD_OP_OPEN nebo CLOUD_OP_COPY.
 */
static void cloud_get ( const char *src, const char *dst, uint8_t op ) {
    int r;
    MZFrepo.ff_res = (uint8_t) unicard_ff_open ( &g_vol, &g_copy_out, dst, FA_WRITE | FA_CREATE_ALWAYS );
    if ( ( FR_NO_PATH == MZFrepo.ff_res ) && ( dst == (const char *) CLOUD_CACHE ) ) {
        unicard_ff_mkdir ( &g_vol, "/unicard" );
        MZFrepo.ff_res = (uint8_t) unicard_ff_open ( &g_vol, &g_copy_out, dst, FA_WRITE | FA_CREATE_ALWAYS );
    }
    if ( FR_OK != MZFrepo.ff_res ) return;
    r = uc3_037_cloud_get ( src, &g_copy_out );
    if ( r ) {
        unicard_ff_close ( &g_copy_out );
        unicard_ff_fil_forget ( &g_copy_out );
        unicard_ff_unlink ( &g_vol, dst );
        cloud_error ( r, FR_OK );
        return;
    }
    g_cloud_dst = dst;
    cloud_wait ( op );
}


/** @brief cloud_start_open: OPEN jen pro čtení (zápis = FR_WRITE_PROTECTED), stažení do CLOUD_CACHE. @param path Cesta. */
static void cloud_start_open ( const char *path ) {
    if ( MZFrepo.file_mode & FA_WRITE ) {
        /* cloud je jen ke čtení */
        MZFrepo.ff_res = FR_WRITE_PROTECTED;
        return;
    }
    g_cloud_mode = (uint8_t) ( ( MZFrepo.file_mode & 0x20 ) | FA_READ );
    cloud_get ( path, CLOUD_CACHE, CLOUD_OP_OPEN );
}


/** @brief cloud_dir_next: další záznam výpisu do filebuf; na konci proud končí (stav bit 2). */
static void cloud_dir_next ( void ) {
    uint16_t len, e, n = 0;
    const char *t = uc3_037_cloud_list_text ( &len );
    const char *name = &t[g_cloud_pos];

    MZFrepo.cmd = g_dir_filelist_mode ? cmdFILELIST : cmdREADDIR;
    MZFrepo.sts_err = false;
    /* "jméno[/]" 0Dh "velikost" 0Dh */
    for ( e = g_cloud_pos; e < len && n < 2; e++ ) if ( 0x0d == t[e] ) n++;
    if ( n < 2 ) {
        g_cloud_dir = 0;
        MZFrepo.filebuf_count = 0;
        return;
    }
    if ( g_dir_filelist_mode ) {
        MZFrepo.filebuf = (uint8_t *) name;
        MZFrepo.filebuf_count = (uint8_t) ( ( e - g_cloud_pos > 255 ) ? 255 : e - g_cloud_pos );
    } else {
        uint8_t nl = 0;
        uint32_t size;
        char lfn[FF_MAX_LFN];
        while ( name[nl] != 0x0d ) nl++;
        size = (uint32_t) strtoul ( &name[nl + 1], NULL, 10 );
        memset ( MZFrepo.filebuf_byte, 0, 22 );
        /* fsize (little endian jako memcpy na Cortex-M4), fdate a ftime 0 */
        MZFrepo.filebuf_byte[0] = (uint8_t) size;
        MZFrepo.filebuf_byte[1] = (uint8_t) ( size >> 8 );
        MZFrepo.filebuf_byte[2] = (uint8_t) ( size >> 16 );
        MZFrepo.filebuf_byte[3] = (uint8_t) ( size >> 24 );
        if ( nl && '/' == name[nl - 1] ) {
            MZFrepo.filebuf_byte[8] = 0x10;     /* AM_DIR */
            nl--;
        } else {
            MZFrepo.filebuf_byte[8] = 0x20;     /* AM_ARC */
        }
        memcpy ( &MZFrepo.filebuf_byte[9], name, ( nl > 12 ) ? 12 : nl );   /* 8.3: začátek jména */
        if ( nl > FF_MAX_LFN - 1 ) nl = FF_MAX_LFN - 1;
        memcpy ( lfn, name, nl );
        lfn[nl] = 0;
        pack_lfn ( &MZFrepo.filebuf_byte[22], lfn );
        MZFrepo.filebuf = MZFrepo.filebuf_byte;
        MZFrepo.filebuf_count = 23 + FF_MAX_LFN;
    }
    g_cloud_pos = e;
    g_cloud_dir = 1;
}


/**
 * @brief cloud_async: při čtení stavu bajt 0 ve fázi phsCLOUDWAIT; je požadavek hotový?
 *
 * Výpis: záznamy od začátku. Stažení: soubor se zavře, při chybě smaže;
 * COPY hotovo, OPEN otevře CLOUD_CACHE v režimu z příkazu.
 */
static void cloud_async ( void ) {
    int r = uc3_037_cloud_result ( );
    uint8_t op = g_cloud_op;
    uint8_t fr;

    if ( UC3_037_CLOUD_RUNNING == r ) return;
    MZFrepo.cmd_phase = phsDONE;
    g_cloud_op = 0;
    if ( CLOUD_OP_DIR == op ) {
        if ( r ) {
            cloud_error ( r, FR_OK );
            return;
        }
        g_cloud_pos = 0;
        cloud_dir_next ( );
        return;
    }
    fr = (uint8_t) unicard_ff_close ( &g_copy_out );
    unicard_ff_fil_forget ( &g_copy_out );
    if ( UC3_037_CLOUD_ERR_FS == r ) fr = uc3_037_cloud_fresult ( );
    else if ( !r && ( FR_OK != fr ) ) r = UC3_037_CLOUD_ERR_FS;
    if ( r ) {
        unicard_ff_unlink ( &g_vol, g_cloud_dst );
        cloud_error ( r, fr );
        return;
    }
    if ( CLOUD_OP_COPY == op ) {
        MZFrepo.cmd = cmdCOPY;
        MZFrepo.ff_res = FR_OK;
        MZFrepo.sts_err = false;
        return;
    }
    MZFrepo.cmd = cmdOPEN;
    MZFrepo.file_mode = g_cloud_mode;
    MZFrepo.err_code = UC_ERR_NONE;
    MZFrepo.sts_err = true;     /* open_file() při úspěchu nuluje */
    open_file ( CLOUD_CACHE );
}


/** @brief cloud_cancel: STORNO nebo RESET během požadavku; nedokončený soubor se smaže. */
static void cloud_cancel ( void ) {
    if ( phsCLOUDWAIT != MZFrepo.cmd_phase ) return;
    uc3_037_cloud_cancel ( );
    if ( ( CLOUD_OP_OPEN == g_cloud_op ) || ( CLOUD_OP_COPY == g_cloud_op ) ) {
        unicard_ff_close ( &g_copy_out );
        unicard_ff_fil_forget ( &g_copy_out );
        unicard_ff_unlink ( &g_vol, g_cloud_dst );
    }
    g_cloud_op = 0;
    MZFrepo.cmd_phase = phsDONE;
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
 * @brief rtc_values_ok: platné datum (2000 až 2099) nebo čas.
 * @param date 1 = datum (den, měsíc, rok - 1980), 0 = čas.
 * @param b 3 bajty.
 * @return 1 platné.
 */
static int rtc_values_ok ( bool_t date, const uint8_t *b ) {
    static const uint8_t mdays[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if ( !date ) return ( b[0] < 24 ) && ( b[1] < 60 ) && ( b[2] < 60 );
    {
        uint16_t year = (uint16_t) ( 1980 + b[2] );
        if ( ( year < 2000 ) || ( year > 2099 ) || ( b[1] < 1 ) || ( b[1] > 12 ) || ( b[0] < 1 ) ) return 0;
        if ( b[0] > mdays[b[1] - 1] ) return 0;
        if ( ( b[1] == 2 ) && ( b[0] == 29 ) && ( year % 4 ) ) return 0;
        return 1;
    }
}


/**
 * @brief Nastaví hodiny karty na zadané datum a čas (RTC_SetDate / RTC_SetTime).
 *
 * Odchylka: emulátor hodiny karty nedrží, mění posun proti hostiteli.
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


/** @brief do_cmdRTCSET (RTCSETD, RTCSETT). @param cmd_phase Fáze. */
static void do_cmdRTCSET ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "BBB";
        InputParams ( cmd_phase, 0 );
    } else {
        MZFrepo.cmd_phase = phsDONE;
        if ( !rtc_values_ok ( g_rtc_set_date, MZFrepo.buf_byte ) ) {
            MZFrepo.err_code = UC_ERR_BAD_PARAM;
            return;
        }
        GDateTime *now = rtc_now ( );
        if ( now ) {
            if ( g_rtc_set_date ) {
                rtc_set ( MZFrepo.buf_byte[2] + 1980, MZFrepo.buf_byte[1], MZFrepo.buf_byte[0],
                          g_date_time_get_hour ( now ), g_date_time_get_minute ( now ), g_date_time_get_second ( now ) );
            } else {
                rtc_set ( g_date_time_get_year ( now ), g_date_time_get_month ( now ), g_date_time_get_day_of_month ( now ),
                          MZFrepo.buf_byte[0], MZFrepo.buf_byte[1], MZFrepo.buf_byte[2] );
            }
            g_date_time_unref ( now );
        }
        MZFrepo.sts_err = false;
    }
}


/** @brief do_cmdCLOSE: zápis cache, f_close, konec proudu GETCONFIG. @return RETURN_EMU_OK / ERR. */
static uint8_t do_cmdCLOSE ( void ) {
    uint8_t res = FR_OK;
    if ( MZFrepo.fh.fs ) {
        res = emu_RAMDISC_fsync ( );
        MZFrepo.ff_res = (uint8_t) unicard_ff_close ( &MZFrepo.fh );
        if ( FR_OK != MZFrepo.ff_res ) res = MZFrepo.ff_res;
        MZFrepo.ff_res = res;
    }
    /* memset(&MZFrepo.fh, 0, sizeof(FIL)) */
    unicard_ff_fil_forget ( &MZFrepo.fh );
    MZFrepo.file_mode = 0x00;
    MZFrepo.size = 0;
    MZFrepo.sts_err = false;
    g_cfg_active = 0;
    return ( FR_OK == res ) ? RETURN_EMU_OK : RETURN_EMU_ERR;
}


/** @brief do_cmdSEEK. @param cmd_phase Fáze. */
static void do_cmdSEEK ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "BBBBB";
        InputParams ( cmd_phase, 0 );
    } else {
        uint32_t offset;
        MZFrepo.cmd_phase = phsDONE;
        if ( !MZFrepo.fh.fs ) {
            MZFrepo.err_code = UC_ERR_NO_FILE;
            return;
        }
        if ( 3 < MZFrepo.buf_byte[0] ) {
            MZFrepo.err_code = UC_ERR_BAD_PARAM;
            return;
        }
        offset = (uint32_t) MZFrepo.buf_byte[1] | ( (uint32_t) MZFrepo.buf_byte[2] << 8 ) | ( (uint32_t) MZFrepo.buf_byte[3] << 16 ) | ( (uint32_t) MZFrepo.buf_byte[4] << 24 );
        switch ( MZFrepo.buf_byte[0] ) {
            case 1: offset = MZFrepo.size - offset; break;
            case 2: offset = MZFrepo.offset + offset; break;
            case 3: offset = MZFrepo.offset - offset; break;
        }
        MZFrepo.ff_res = emu_REPODISC_seek ( offset );
        if ( FR_OK != MZFrepo.ff_res ) return;
        MZFrepo.sts_err = false;
    }
}


/** @brief open_file: otevře soubor v MZFrepo.file_mode a načte stránku 0. @param path Cesta. */
static void open_file ( const char *path ) {
    MZFrepo.ff_res = (uint8_t) unicard_ff_open ( &g_vol, &MZFrepo.fh, path,
                                                 ( MZFrepo.file_mode & 0xdf ) | ( ( MZFrepo.file_mode & FA_WRITE ) ? FA_READ : 0 ) );
    if ( FR_OK != MZFrepo.ff_res ) return;
    MZFrepo.dirty = 0;
    MZFrepo.offset = 0;
    MZFrepo.size = MZFrepo.fh.objsize;
    MZFrepo.buff_id = 0;
    MZFrepo.addr = 0;
    MZFrepo.preread_ready = 0;
    {
        uint32_t s1 = 0;
        if ( MZFrepo.fh.objsize > 0 ) {
            MZFrepo.ff_res = (uint8_t) unicard_ff_read ( &MZFrepo.fh, &REPODISK[MZFrepo.buff_id], REPO_BUF_SIZE, &s1 );
            if ( FR_OK != MZFrepo.ff_res ) return;
        }
        if ( s1 < REPO_BUF_SIZE ) memset ( &REPODISK[MZFrepo.buff_id + s1], 0, REPO_BUF_SIZE - s1 );
    }
    MZFrepo.sts_err = false;
}


/** @brief do_cmdOPEN. @param cmd_phase Fáze. */
static void do_cmdOPEN ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        CloseDir ( );
        do_cmdCLOSE ( );
        g_param_format = "BS";
        InputParams ( cmd_phase, 0 );
    } else {
        MZFrepo.cmd_phase = phsDONE;
        MZFrepo.buf = MZFrepo.buf_byte + 1;
        MZFrepo.file_mode = MZFrepo.buf_byte[0];
        if ( cloud_is_path ( (char*) MZFrepo.buf ) ) {
            cloud_start_open ( (char*) MZFrepo.buf );   /* stažení na pozadí, pak open_file(CLOUD_CACHE) */
            return;
        }
        open_file ( (char*) MZFrepo.buf );
    }
}


/** @brief pack_lfn: hlavní jméno do záznamu FILINFO od bajtu 22. @param dst Cíl. @param name Jméno. */
static void pack_lfn ( uint8_t *dst, const char *name ) {
    size_t len = strlen ( name );
    if ( len > FF_MAX_LFN - 1 ) len = FF_MAX_LFN - 1;
    dst[0] = (uint8_t) len;
    memset ( &dst[1], 0x00, FF_MAX_LFN );
    memcpy ( &dst[1], name, len );
}


/** @brief do_cmdREADDIR (READDIR, FILELIST, NEXT). @param cmd_phase Fáze. */
static void do_cmdREADDIR ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        do_cmdCLOSE ( );
        g_cloud_dir = 0;    /* a proud výpisu cloudu */
        g_param_format = "S";
        InputParams ( cmd_phase, 0 );
    } else if ( phsPARAMOK == cmd_phase ) {
        MZFrepo.cmd_phase = phsDONE;
        g_cloud_dir = 0;
        if ( cloud_is_path ( (char*) MZFrepo.buf_byte ) ) {
            cloud_start_dir ( (char*) MZFrepo.buf_byte );  /* výpis na pozadí, pak záznamy z cloud_dir_next() */
            return;
        }
        MZFrepo.ff_res = (uint8_t) unicard_ff_opendir ( &g_vol, &MZFrepo.dh, (char*) MZFrepo.buf_byte );
        if ( FR_OK != MZFrepo.ff_res ) return;
        do_cmdREADDIR ( phsWORK );
    } else {
        st_UNICARD_FF_FILINFO finfo;
        MZFrepo.cmd = g_dir_filelist_mode ? cmdFILELIST : cmdREADDIR;
        MZFrepo.cmd_phase = phsDONE;

        for (;; ) {
            MZFrepo.ff_res = (uint8_t) unicard_ff_readdir ( &MZFrepo.dh, &finfo );
            if ( FR_OK != MZFrepo.ff_res ) {
                CloseDir ( );
                MZFrepo.filebuf_count = 0;
                return;
            }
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
            pack_lfn ( &MZFrepo.filebuf_byte[22], finfo.fname );
            MZFrepo.filebuf_count = 23 + FF_MAX_LFN;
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
 * @brief Jednoduchý příkaz s jedním řetězcem: START přijme parametr, PARAMOK zavolá `fn`.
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


/** @brief do_cmdSTAT. @param cmd_phase Fáze. */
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
        pack_lfn ( &MZFrepo.buf_byte[22], finfo.fname );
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
 * MOUNT a zařízení za kartou
 * ------------------------------------------------------------------------ */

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


static int reload_unit ( uint8_t unit );
static void units_qd_set_rel ( const char *host );


/**
 * @brief Jednotky karty napojené na zařízení emulátoru (R4, E4b).
 *
 * `fdc_owned`: mechaniky řadiče FDC, které karta obsadila (cfg při zapnutí
 * nebo MOUNT); při odpojení karty se vrátí obrazu uživatele
 * (unicard_host_fdc_release()). `qd`: obraz Quick Disku karty relativně ke
 * kořeni SD ("" = bez obrazu, Quick Disk má uživatel); `qd_card`: jeho cesta
 * na kartě pro výměnu strany (qd_reopen()). `ramdisk`: MZ-1R18
 * nese obraz karty. Vše je ve stavu karty ve snapshotu.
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
 * karty ve snapshotu (od verze bloku 3, `nomedia`, `last_pos` a obsah
 * média od verze 4).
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
 * @brief emu_QD_init (emu_QD.c:194-280): Quick Disk karty podle `qd.cfg`.
 *
 * Obraz se otevře pro čtení i zápis (jinak jednotka bez obrazu) a vloží do
 * Quick Disku emulátoru (unicard_host_qd_attach()). Bez obrazu karta porty
 * F4h až F7h nemá: Quick Disk se vrátí uživateli (MZ-1F11 podle nastavení).
 * Odchylka: firmware soubor kratší než QDISK_SIZE prodlouží zápisem na SD,
 * emulátor obraz nemění (formát MZQ řeší Quick Disk emulátoru).
 * @return 1 = obraz vložený, -1 = bez obrazu.
 */
static int units_qd_init ( void ) {
    char path[100];
    st_UNICARD_FF_FIL img;
    memset ( &img, 0, sizeof ( img ) );
    char *host = NULL;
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
            host = unit_host ( path );
        }
    }
    units_qd_set_rel ( host );
    int ok = unicard_host_qd_attach ( host );
    g_free ( host );
    if ( !ok ) s_units.qd[0] = 0;
    return ok ? 1 : -1;
}


/**
 * @brief emu_RAMDISC_init (emu_RAMDISC.c:318-411): RAM disk karty podle `ramdisc.cfg`.
 *
 * Obraz pro čtení i zápis, jinak jen pro čtení; aspoň 64 KB; maska bank podle
 * velikosti (`emu_RAMDISC.c:367-376`). Připojí se jako MZ-1R18 emulátoru
 * (unicard_host_ramdisk_attach()); bez `ramdisc.cfg` se MZ-1R18 vrátí
 * uživateli. Když nový obraz připojit nejde, zůstane dosavadní obraz karty
 * aktivní (E23 N04; FW by RAM disk z portů odebral).
 * Stav zavaděče SROM nastaví jako firmware (uc3_037_srom_ramdisc_init()).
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
    uc3_037_srom_ramdisc_init ( );
    return ok ? 1 : -1;
}


/* ------------------------------------------------------------------------
 * Výměna obrazu Quick Disku karty (emu_QD.c `2feaff1` emu_QD_reopen,
 * emu_QD_timeout, motor ve WR5 kanálu B; main.c INI_init, QD_CHANGE; E9d)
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
 * @brief main.c INI_section: `[MZ]` nebo jméno sestavení (`app_text_description`, "MZ800") = sekce MZ.
 * @param s Jméno sekce (velkými písmeny).
 * @param section Výstup.
 */
static void qdc_ini_section ( const char *s, char *section ) {
    const char *app = "MZ800";  /* modul je jen pro MZ-800 (version.c sestavení MZ-800) */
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
 * karty, který program na MZ nevidí, nebo je modul čte jinde. `QD_CHANGE`:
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
 * CR nebo LF. Verze 0.37 zpracuje i poslední řádek bez CR/LF (oprava ve
 * `2feaff1`). Karta konfiguraci čte jen při zapnutí (init_periferii).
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
        if ( i > 0 ) {
            line[i] = 0;
            qdc_ini_line ( line, &section );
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
 * Firmware (emu_QD.c `2feaff1` ř. 318-327) při neúspěchu soubor zavře,
 * `QDisc.ready` = 0, ale porty F4h až F7h nechá a stav SIO nezmění: motor
 * a hledání pak hlásí chybu, čtení vrací stránku bufferu (512 B), ve které
 * byla hlava naposledy (opakovaně, i za koncem do `QDiscFileSize`), za
 * velikostí starého obrazu 0FFh; zápis jde jen do bufferu. Emulátor to
 * modeluje médiem v paměti (unicard_host_qd_no_medium()): stránka
 * starého média, ve které leží poslední přístup (`QDisc.offset` - 1 při
 * vypnutí motoru, `s_qdc.last_pos`), se opakuje přes celou velikost starého
 * média. Bylo-li médium už bez souboru,
 * zůstane, jak je.
 *
 * Odchylky: předčtená stránka (`preread_addr`) se nemodeluje; zápis
 * v emulátoru zůstane na své poloze, kdežto karta ho zapíše do jediné
 * stránky bufferu (projeví se na stejném místě každé stránky); bajty stránky
 * za koncem starého souboru (poslední neúplná stránka) jsou v emulátoru 0FFh,
 * karta tam má zbytek bufferu (hypotéza, neověřeno).
 * @param old Kopie média před pokusem o výměnu (unicard_host_qd_medium_copy()), NULL = žádné.
 * @param size Velikost kopie.
 * @param pos `QDisc.offset` karty po posledním přístupu (poloha hlavy při vypnutí motoru).
 * @return 1 = mechanika drží médium bez souboru, 0 = nejde (pak se Quick Disk
 *         vrátí uživateli jako bez obrazu).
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
    int ok = unicard_host_qd_no_medium ( 0, data, size );
    g_free ( data );
    s_qdc.nomedia = ok ? 1 : 0;
    return ok;
}


/**
 * @brief emu_QD_reopen (emu_QD.c `2feaff1` ř. 287-331): další strana obrazu Quick Disku karty.
 *
 * V cestě z `qd.cfg` (`QDisc.path`, i s adresáři) se najde PRVNÍ tečka; je-li
 * aspoň na indexu 3 a znak o dva před ní je `_` nebo `-`, zvýší se znak
 * těsně před tečkou o 1 (`A` -> `B`, `1` -> `2`, `Z` -> `[`; bez přetečení
 * a bez návratu na začátek). Jde-li nový soubor otevřít pro čtení i zápis,
 * karta dál používá ten, jinak znovu otevře tentýž soubor. Cesta bez
 * vzoru: nic. Buffer nové cesty má ve 0.37 velikost celé cesty (99 B).
 * Neuložená stránka se nezapisuje (`dirty = 0`); emulátor zapisuje obraz
 * hned (DIRECT, s Read-only SD do paměti), takže žádná není. Nový obraz se
 * vloží do Quick Disku emulátoru (unicard_host_qd_swap()). Když obraz nejde
 * otevřít ani znovu, karta porty drží bez souboru (qd_no_medium()); další
 * vypnutí motoru zkusí výměnu znovu (od jména, které selhalo), oživí ji
 * i emu_QD_init (MOUNT 5, reset MZ, zapnutí karty).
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
    uint32_t size = 0;
    uint8_t *old = unicard_host_qd_medium_copy ( 0, &size, NULL );
    int ok = host ? unicard_host_qd_swap ( host ) : 0;
    if ( ok ) {
        units_qd_set_rel ( host );
        s_qdc.nomedia = 0;
    } else if ( !qd_no_medium ( old, size, s_qdc.last_pos ) ) {
        units_qd_set_rel ( NULL );
        unicard_host_qd_attach ( NULL );
    }
    /* bez souboru zůstává `s_units.qd` (cesta starého obrazu pro snapshot) */
    g_free ( old );
    g_free ( host );
    return ok;
}


void uc3_037_repo_qd_wr5b ( uint8_t wr5 ) {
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
        s_qdc.last_pos = unicard_host_qd_head_pos ( 0 );
    }
    s_qdc.wr5b = wr5;
}


void uc3_037_repo_frame ( void ) {
    /* emu_QD_timeout (jednou za snímek, main.c ř. 1061): vypnutá volba
     * uživatele (unicard_get_qd_auto_change()) obraz nemění */
    if ( s_qdc.timeout ) {
        s_qdc.timeout--;
        if ( ( s_qdc.timeout == 0 ) && unicard_get_qd_auto_change ( ) ) qd_reopen ( );
    }
    /* LwIP_Periodic_Handle a kontrola linky z hlavní smyčky karty */
    uc3_037_net_frame ( );
}


void uc3_037_repo_rtc_set ( int y, int mo, int d, int h, int mi, int s ) {
    rtc_set ( y, mo, d, h, mi, s );
}


int uc3_037_repo_rtc_unset ( void ) {
    GDateTime *dt = rtc_now ( );
    if ( !dt ) return 0;
    int unset = ( g_date_time_get_year ( dt ) == 2000 );
    g_date_time_unref ( dt );
    return unset;
}


void uc3_037_repo_units_power_on ( void ) {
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


void uc3_037_repo_units_mz_reset ( void ) {
    /* emu_FS_reset (main.c:1101-1107): emu_RAMDISC_reset (změny RAM disku hned
     * na SD, emu_RAMDISC.c:664-668), pak emu_QD_init při každém resetu MZ */
    unicard_host_ramdisk_flush ( );   /* bez overlay nic (E23: ne podle příznaku) */
    units_qd_init ( );
}


void uc3_037_repo_units_release ( void ) {
    for ( uint8_t unit = 0; unit < 4; unit++ ) {
        if ( s_units.fdc_owned & ( 1u << unit ) ) unicard_host_fdc_release ( unit );
    }
    s_units.fdc_owned = 0;
    if ( s_units.qd[0] ) unicard_host_qd_attach ( NULL );
    s_units.qd[0] = 0;
    /* overlay odpojit vždy: příznak může po snapshotu nesouhlasit (E23) */
    unicard_host_ramdisk_attach ( NULL, 0, 0 );
    s_units.ramdisk = 0;
}


/**
 * @brief reload_FDD (FDC_setFDfromCFG): připojí jednotku podle její konfigurace.
 *
 * Jednotky 0 až 3: mechanika řadiče spravovaného kartou se vysune, cesta
 * z `fdN.cfg` (bez `/` na začátku se doplní) se otevře pro čtení i zápis
 * a obraz se vloží do řadiče FDC emulátoru (odchylka R4: řadič karty emu_FDC.c
 * se neemuluje); mechanika je od té doby obsazená kartou. Když se obraz
 * otevřít nepodaří (chybí `fdN.cfg` nebo soubor), stav jednotky zůstane jako
 * ve firmwaru (`fdc_owned`, výsledek -1), ale mechaniku dostane zpět
 * uživatel (unicard_host_fdc_release(), E24b G2): prázdnou ji karta držet
 * nemá, firmware na ni nic nevložil. Totéž platí, když se soubor na SD otevře,
 * ale emulátor obraz vložit nedokáže (neplatný DSK, cesta hostitele, E24c D):
 * výsledek je 1 jako ve firmwaru, mechaniku má uživatel. Jednotka 4: RAM
 * disk (units_ramdisk_init()), 5: Quick Disk (units_qd_init()). Jednotky 6
 * (EMM) a 7 (SASI) emulátor nemá: zjistí se jen, jestli se obraz otevře
 * (odchylka, OTAZKY E4b-2).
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

    if ( !unit_cfg_path ( cfg, path ) ) return -1;
    if ( FR_OK != unicard_ff_open_unit ( &g_vol, &img, path ) ) return -1;
    unicard_ff_fil_forget ( &img );
    return 1;
}


/** @brief do_cmdMOUNT. @param cmd_phase Fáze. */
static void do_cmdMOUNT ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "BS";
        InputParams ( cmd_phase, 0 );
    } else {
        char filename[18];
        st_UNICARD_FF_DIR ff_dir;
        memset ( &ff_dir, 0, sizeof ( ff_dir ) );
        MZFrepo.buf = MZFrepo.buf_byte + 1;
        MZFrepo.cmd_phase = phsDONE;

        if ( 7 < MZFrepo.buf_byte[0] ) {
            MZFrepo.sts_err = true;
            MZFrepo.err_code = UC_ERR_BAD_PARAM;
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
        char cfgname[24];
        snprintf ( cfgname, sizeof ( cfgname ), "%s.cfg", filename );

        if ( MZFrepo.buf[0] == '\0' ) {
            MZFrepo.ff_res = (uint8_t) unicard_ff_unlink ( &g_vol, cfgname );
            if ( FR_NO_FILE == MZFrepo.ff_res ) MZFrepo.ff_res = FR_OK;
            if ( FR_OK != MZFrepo.ff_res ) {
                MZFrepo.sts_err = true;
                return;
            }
        } else {
            st_UNICARD_FF_FIL ff_file;
            uint32_t ff_readlen;
            memset ( &ff_file, 0, sizeof ( ff_file ) );
            MZFrepo.ff_res = (uint8_t) unicard_ff_open ( &g_vol, &ff_file, cfgname, FA_WRITE | FA_CREATE_ALWAYS );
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

        const int reloaded = reload_unit ( MZFrepo.buf_byte[0] );
        /* Mechanika uživatele, jejíž změny nejde uložit (-2): chyba i při
         * vysunutí prázdnou cestou (M1b; dřív to MOUNT hlásil jako úspěch). */
        if ( -2 == reloaded ) {
            MZFrepo.sts_err = true;
            return;
        }
        if ( -1 == reloaded ) {
            if ( MZFrepo.buf[0] == '\0' ) {
                MZFrepo.sts_err = false;
                return;
            }
            MZFrepo.sts_err = true;
            return;
        }
        MZFrepo.sts_err = false;
    }
}


/* ------------------------------------------------------------------------
 * COPY na pozadí
 * ------------------------------------------------------------------------ */

/** @brief copy_finish: konec kopie, při chybě se cíl smaže. @param res Výsledek. */
static void copy_finish ( FRESULT res ) {
    FRESULT r;
    g_copy_len = 0;
    unicard_ff_close ( &g_copy_in );
    unicard_ff_fil_forget ( &g_copy_in );
    r = unicard_ff_close ( &g_copy_out );
    unicard_ff_fil_forget ( &g_copy_out );
    if ( FR_OK == res ) res = r;
    if ( FR_OK != res ) unicard_ff_unlink ( &g_vol, g_copy_dst );
    g_copy_active = 0;
    MZFrepo.cmd = cmdCOPY;
    MZFrepo.err_code = UC_ERR_NONE;
    MZFrepo.ff_res = (uint8_t) res;
    MZFrepo.sts_err = ( FR_OK != res );
}


/** @brief copy_cancel: STORNO nebo RESET během kopie; cíl se smaže. */
static void copy_cancel ( void ) {
    if ( !g_copy_active ) return;
    g_copy_len = 0;
    unicard_ff_close ( &g_copy_in );
    unicard_ff_fil_forget ( &g_copy_in );
    unicard_ff_close ( &g_copy_out );
    unicard_ff_fil_forget ( &g_copy_out );
    unicard_ff_unlink ( &g_vol, g_copy_dst );
    g_copy_active = 0;
}


/** @brief copy_percent: průběh 0 až 99 % podle pozice čtení zdroje. @return Procenta. */
static uint8_t copy_percent ( void ) {
    uint32_t size = unicard_ff_size ( &g_copy_in );
    uint32_t p;
    if ( 0 == size ) return 0;
    p = (uint32_t) ( ( (uint64_t) unicard_ff_tell ( &g_copy_in ) * 100 ) / size );
    return ( p > 99 ) ? 99 : (uint8_t) p;
}


/** @brief emu_MZFREPO_copy_step: přečíst další kus, nebo zapsat přečtený. */
static void emu_MZFREPO_copy_step ( void ) {
    uint32_t len, bw;
    FRESULT res;
    if ( !g_copy_active ) return;
    if ( 0 == g_copy_len ) {
        res = unicard_ff_read ( &g_copy_in, REPODISK, COPY_CHUNK, &g_copy_len );
        if ( ( FR_OK == res ) && g_copy_len ) return;
        copy_finish ( res );
        return;
    }
    len = g_copy_len;
    g_copy_len = 0;
    res = unicard_ff_write ( &g_copy_out, REPODISK, len, &bw );
    if ( ( FR_OK == res ) && ( bw != len ) ) res = FR_DENIED;
    if ( ( FR_OK == res ) && ( COPY_CHUNK == len ) ) return;
    copy_finish ( res );
}


/**
 * @brief Dožene kroky COPY podle emulovaného času (EVENT_REPO_COPY v hlavní smyčce).
 *
 * Volá se na začátku každého přístupu na porty karty a při resetu MZ.
 * Termín dalšího kroku je v absolutním emulovaném čase a je ve stavu
 * karty ve snapshotu (uc3_037_repo_state_save()), takže po načtení
 * snapshotu nebo kroku zpět kopie pokračuje stejně jako při běhu vpřed.
 */
static void copy_catch_up ( void ) {
    if ( !g_copy_active ) return;
    uint64_t now = now_ms ( );
    while ( g_copy_active && now >= g_copy_due_ms ) {
        emu_MZFREPO_copy_step ( );
        g_copy_due_ms += UC3_037_COPY_STEP_MS;
    }
}


/** @brief do_cmdCOPY. @param cmd_phase Fáze. */
static void do_cmdCOPY ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "SS";
        InputParams ( cmd_phase, 0 );
    } else {
        char *src = (char*) MZFrepo.buf_byte;
        char *dst = src + strlen ( src ) + 1;

        MZFrepo.cmd_phase = phsDONE;
        if ( ( src[0] == 0x00 ) || ( dst[0] == 0x00 ) ) {
            MZFrepo.err_code = UC_ERR_BAD_PARAM;
            return;
        }
        if ( MZFrepo.fh.fs ) {
            MZFrepo.err_code = UC_ERR_BUSY;
            return;
        }
        if ( 0 == strcasecmp ( src, dst ) ) {
            MZFrepo.ff_res = FR_DENIED;
            return;
        }
        if ( cloud_is_path ( dst ) ) {
            MZFrepo.ff_res = FR_WRITE_PROTECTED;
            return;
        }
        if ( cloud_is_path ( src ) ) {
            /* stažení rovnou do cíle, na pozadí */
            cloud_get ( src, dst, CLOUD_OP_COPY );
            return;
        }
        MZFrepo.ff_res = (uint8_t) unicard_ff_open ( &g_vol, &g_copy_in, src, FA_READ );
        if ( FR_OK != MZFrepo.ff_res ) return;
        MZFrepo.ff_res = (uint8_t) unicard_ff_open ( &g_vol, &g_copy_out, dst, FA_WRITE | FA_CREATE_ALWAYS );
        if ( FR_OK != MZFrepo.ff_res ) {
            unicard_ff_close ( &g_copy_in );
            unicard_ff_fil_forget ( &g_copy_in );
            return;
        }
        g_copy_dst = dst;
        g_copy_len = 0;
        g_copy_active = 1;
        g_copy_due_ms = now_ms ( ) + UC3_037_COPY_STEP_MS;
        MZFrepo.sts_err = false;
    }
}


/* ------------------------------------------------------------------------
 * GETCONFIG a SETCONFIG
 * ------------------------------------------------------------------------ */

enum { CFG_OTHER, CFG_SECTION, CFG_BAD_SECTION, CFG_KEY };

/** @brief cfg_alnum. @param c Znak. @return 1 ano. */
static int cfg_alnum ( char c ) {
    return ( ( c >= 'A' ) && ( c <= 'Z' ) ) || ( ( c >= 'a' ) && ( c <= 'z' ) ) || ( ( c >= '0' ) && ( c <= '9' ) ) || ( c == '_' );
}

/** @brief cfg_comment. @param c Znak. @return 1 ano. */
static int cfg_comment ( char c ) {
    return ( c == '#' ) || ( c == ';' );
}

#define CFG_SPACE(c) ( (unsigned char) ( c ) <= ' ' ) /**< Znak je mezera nebo řídicí znak, tedy nejvýš 20h (odvozeno z definice; zdroj bez komentáře). */

/**
 * @brief cfg_parse_line: řádek [s, end) jako sekce, klíč, nebo jiné.
 * @param s Začátek. @param end Konec. @param name Jméno (velká písmena). @param name_size Velikost.
 * @param value Hodnota. @param value_size Velikost.
 * @return CFG_*.
 */
static int cfg_parse_line ( const char *s, const char *end, char *name, int name_size, char *value, int value_size ) {
    int n = 0;
    const char *v, *ve;
    name[0] = 0;
    value[0] = 0;
    while ( ( s < end ) && CFG_SPACE ( *s ) ) s++;
    if ( ( s < end ) && ( *s == '[' ) ) {
        s++;
        while ( ( s < end ) && CFG_SPACE ( *s ) ) s++;
        if ( !( ( s < end ) && cfg_alnum ( *s ) ) ) return CFG_BAD_SECTION;
        while ( ( s < end ) && cfg_alnum ( *s ) ) {
            if ( n + 1 < name_size ) name[n++] = (char) toupper ( (unsigned char) *s );
            s++;
        }
        name[n] = 0;
        while ( ( s < end ) && CFG_SPACE ( *s ) ) s++;
        return ( ( s < end ) && ( *s == ']' ) ) ? CFG_SECTION : CFG_BAD_SECTION;
    }
    if ( ( s >= end ) || cfg_comment ( *s ) ) return CFG_OTHER;
    while ( ( s < end ) && cfg_alnum ( *s ) ) {
        if ( n + 1 < name_size ) name[n++] = (char) toupper ( (unsigned char) *s );
        s++;
    }
    name[n] = 0;
    if ( n == 0 ) return CFG_OTHER;
    while ( ( s < end ) && CFG_SPACE ( *s ) ) s++;
    if ( ( s >= end ) || cfg_comment ( *s ) ) return CFG_KEY;
    if ( *s != '=' ) return CFG_OTHER;
    s++;
    while ( ( s < end ) && CFG_SPACE ( *s ) ) s++;
    v = s;
    while ( ( s < end ) && !cfg_comment ( *s ) ) s++;
    ve = s;
    while ( ( ve > v ) && CFG_SPACE ( ve[-1] ) ) ve--;
    n = (int) ( ve - v );
    if ( n >= value_size ) n = value_size - 1;
    memcpy ( value, v, n );
    value[n] = 0;
    return CFG_KEY;
}

/** @brief cfg_line: konec řádku od pos. @return Začátek dalšího řádku. */
static uint16_t cfg_line ( const char *data, uint16_t len, uint16_t pos, uint16_t *lend ) {
    uint16_t e = pos;
    while ( ( e < len ) && ( data[e] != '\r' ) && ( data[e] != '\n' ) ) e++;
    *lend = e;
    return ( e < len ) ? (uint16_t) ( e + 1 ) : len;
}

/** @brief cfg_file: soubor sekce a sekce řádků před první hlavičkou. */
static const char* cfg_file ( const char *sec, const char **initial ) {
    *initial = "";
    if ( 0 == strcmp ( sec, "NETWORK" ) ) {
        *initial = "NETWORK";
        return "/unicard/network.cfg";
    }
    if ( ( 0 == strcmp ( sec, "MZ" ) ) || ( 0 == strcmp ( sec, "MZ800" ) ) || ( 0 == strcmp ( sec, "MZ700" ) ) || ( 0 == strcmp ( sec, "MZ1500" ) ) )
        return "/unicard/unicard.cfg";
    return NULL;
}

/** @brief cfg_load: obsah souboru do REPODISK[0..]; chybějící soubor = prázdný. @return FRESULT. */
static FRESULT cfg_load ( const char *file, uint32_t *len ) {
    st_UNICARD_FF_FIL fh;
    FRESULT r;
    memset ( &fh, 0, sizeof ( fh ) );
    *len = 0;
    r = unicard_ff_open ( &g_vol, &fh, file, FA_READ );
    if ( ( FR_NO_FILE == r ) || ( FR_NO_PATH == r ) ) return FR_OK;
    if ( FR_OK != r ) return r;
    if ( unicard_ff_size ( &fh ) > CFG_FILE_MAX ) {
        unicard_ff_close ( &fh );
        return FR_DENIED;
    }
    r = unicard_ff_read ( &fh, REPODISK, CFG_FILE_MAX, len );
    unicard_ff_close ( &fh );
    return r;
}

/** @brief cfg_status: sekce STATUS jako text do REPODISK. @return Délka. */
static uint32_t cfg_status ( void ) {
    char *p = (char*) REPODISK;
    p += uc3_037_net_status_lines ( p );
    p += sprintf ( p, "VERSION=%s v%d.%d\n", APP_TEXT, APP_VERSION, APP_REVISION );
    p += sprintf ( p, "NTP=%s\n", uc3_037_net_ntp_state ( ) );
    p += sprintf ( p, "CLOUD=%s\n", uc3_037_net_cloud_health ( ) );
    p += sprintf ( p, "OPENCPU=%d\n", 1 );     /* F429 (R2) */
    return (uint32_t) ( p - (char*) REPODISK );
}

/** @brief cfg_close: konec proudu GETCONFIG. */
static void cfg_close ( void ) {
    g_cfg_active = 0;
    g_cfg_count = 0;
}

/** @brief cfg_next: další záznam GETCONFIG do REPODISK[4096..], nebo konec proudu. */
static void cfg_next ( void ) {
    char name[CFG_KEY_SIZE], value[CFG_VALUE_SIZE];
    const char *data = (const char*) REPODISK;
    uint8_t *rec = &REPODISK[REPO_BUF_SIZE];
    while ( g_cfg_pos < g_cfg_len ) {
        uint16_t lend;
        uint16_t next = cfg_line ( data, g_cfg_len, g_cfg_pos, &lend );
        int t = cfg_parse_line ( &data[g_cfg_pos], &data[lend], name, sizeof ( name ), value, sizeof ( value ) );
        g_cfg_pos = next;
        if ( CFG_SECTION == t ) {
            strcpy ( g_cfg_cur, name );
        } else if ( CFG_BAD_SECTION == t ) {
            g_cfg_cur[0] = 0;
        } else if ( ( CFG_KEY == t ) && ( 0 == strcmp ( g_cfg_cur, g_cfg_sec ) ) ) {
            memset ( rec, 0x00, CFG_REC_SIZE );
            strcpy ( (char*) rec, name );
            strcpy ( (char*) &rec[CFG_KEY_SIZE], value );
            g_cfg_ptr = rec;
            g_cfg_count = CFG_REC_SIZE;
            return;
        }
    }
    cfg_close ( );
}

/** @brief do_cmdGETCONFIG. @param cmd_phase Fáze. */
static void do_cmdGETCONFIG ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        CloseDir ( );
        cfg_close ( );
        g_param_format = "S";
        InputParams ( cmd_phase, 0 );
    } else {
        const char *initial = "";
        const char *file;
        uint32_t len = 0;
        int i;
        MZFrepo.cmd_phase = phsDONE;
        if ( MZFrepo.fh.fs ) {
            MZFrepo.err_code = UC_ERR_BUSY;
            return;
        }
        for ( i = 0; ( i < (int) sizeof ( g_cfg_sec ) - 1 ) && MZFrepo.buf_byte[i]; i++ ) g_cfg_sec[i] = (char) toupper ( MZFrepo.buf_byte[i] );
        g_cfg_sec[i] = 0;
        if ( 0 == strcmp ( g_cfg_sec, "STATUS" ) ) {
            len = cfg_status ( );
            initial = "STATUS";
        } else {
            file = cfg_file ( g_cfg_sec, &initial );
            if ( file ) {
                MZFrepo.ff_res = (uint8_t) cfg_load ( file, &len );
                if ( FR_OK != MZFrepo.ff_res ) return;
            }
        }
        g_cfg_len = (uint16_t) len;
        g_cfg_pos = 0;
        strcpy ( g_cfg_cur, initial );
        g_cfg_active = 1;
        cfg_next ( );
        MZFrepo.sts_err = false;
    }
}

/** @brief cfg_set: nový obsah konfigurace do REPODISK[4096..]. @return Délka, -1 = nad 4 KB. */
static int cfg_set ( uint32_t len, const char *sec, const char *initial, const char *key, const char *val ) {
    const char *data = (const char*) REPODISK;
    char *out = (char*) &REPODISK[REPO_BUF_SIZE];
    const char *nl = memchr ( data, '\r', len ) ? "\r\n" : "\n";
    char cur[16], name[32], value[CFG_VALUE_SIZE];
    int n = 0, in_sec, seen, done = 0;
    uint16_t pos = 0;
    int add = (int) ( strlen ( key ) + strlen ( val ) + strlen ( sec ) + 8 );

    strcpy ( cur, initial );
    in_sec = seen = ( 0 == strcmp ( cur, sec ) );
    while ( pos < len ) {
        uint16_t lend, next = cfg_line ( data, (uint16_t) len, pos, &lend ), e = lend;
        int t = cfg_parse_line ( &data[pos], &data[lend], name, sizeof ( name ), value, sizeof ( value ) );
        while ( ( e < next ) && ( e < len ) ) e++;
        if ( ( n + ( e - pos ) + add ) > CFG_FILE_MAX ) return -1;
        if ( ( CFG_SECTION == t ) || ( CFG_BAD_SECTION == t ) ) {
            if ( in_sec && !done && val[0] ) {
                if ( ( n > 0 ) && ( out[n - 1] != '\n' ) ) n += sprintf ( &out[n], "%s", nl );
                n += sprintf ( &out[n], "%s=%s%s", key, val, nl );
                done = 1;
            }
            /* Pozn.: firmware kopíruje jméno sekce (až 31 znaků) do cur[16]. */
            g_strlcpy ( cur, ( CFG_SECTION == t ) ? name : "", sizeof ( cur ) );
            in_sec = ( 0 == strcmp ( cur, sec ) );
            if ( in_sec ) seen = 1;
        } else if ( ( CFG_KEY == t ) && in_sec && !done && ( 0 == strcmp ( name, key ) ) ) {
            if ( val[0] ) n += sprintf ( &out[n], "%s=%s%s", key, val, nl );
            done = 1;
            pos = next;
            if ( ( pos < len ) && ( data[pos - 1] == '\r' ) && ( data[pos] == '\n' ) ) pos++;
            continue;
        }
        memcpy ( &out[n], &data[pos], e - pos );
        n += e - pos;
        pos = next;
    }
    if ( !done && val[0] ) {
        if ( ( n > 0 ) && ( out[n - 1] != '\n' ) ) n += sprintf ( &out[n], "%s", nl );
        if ( !seen ) n += sprintf ( &out[n], "[%s]%s", sec, nl );
        n += sprintf ( &out[n], "%s=%s%s", key, val, nl );
    }
    return n;
}

/** @brief cfg_write: nový obsah přes .tmp a přejmenování. @return FRESULT. */
static FRESULT cfg_write ( const char *file, const uint8_t *data, uint32_t len ) {
    char tmp[32];
    st_UNICARD_FF_FIL fh;
    uint32_t bw;
    FRESULT r, rc;
    memset ( &fh, 0, sizeof ( fh ) );
    strcpy ( tmp, file );
    strcpy ( &tmp[strlen ( tmp ) - 3], "tmp" );
    r = unicard_ff_open ( &g_vol, &fh, tmp, FA_WRITE | FA_CREATE_ALWAYS );
    if ( FR_NO_PATH == r ) {
        unicard_ff_mkdir ( &g_vol, "/unicard" );
        r = unicard_ff_open ( &g_vol, &fh, tmp, FA_WRITE | FA_CREATE_ALWAYS );
    }
    if ( FR_OK != r ) return r;
    r = unicard_ff_write ( &fh, data, len, &bw );
    if ( ( FR_OK == r ) && ( bw != len ) ) r = FR_DENIED;
    rc = unicard_ff_close ( &fh );
    unicard_ff_fil_forget ( &fh );
    if ( FR_OK == r ) r = rc;
    if ( FR_OK != r ) {
        unicard_ff_unlink ( &g_vol, tmp );
        return r;
    }
    r = unicard_ff_unlink ( &g_vol, file );
    if ( ( FR_OK != r ) && ( FR_NO_FILE != r ) ) return r;
    return unicard_ff_rename ( &g_vol, tmp, file );
}

/** @brief do_cmdSETCONFIG. @param cmd_phase Fáze. */
static void do_cmdSETCONFIG ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = "SSS";
        InputParams ( cmd_phase, 0 );
    } else {
        char *sec = (char*) MZFrepo.buf_byte;
        char *key = sec + strlen ( sec ) + 1;
        char *val = key + strlen ( key ) + 1;
        const char *initial, *file;
        uint32_t len;
        int n;
        char *p;

        MZFrepo.cmd_phase = phsDONE;
        if ( ( sec[0] == 0 ) || ( key[0] == 0 ) || strchr ( sec, ']' ) || strchr ( key, '=' ) ) {
            MZFrepo.err_code = UC_ERR_BAD_PARAM;
            return;
        }
        if ( MZFrepo.fh.fs ) {
            MZFrepo.err_code = UC_ERR_BUSY;
            return;
        }
        for ( p = sec; *p; p++ ) *p = (char) toupper ( (unsigned char) *p );
        for ( p = key; *p; p++ ) *p = (char) toupper ( (unsigned char) *p );
        file = cfg_file ( sec, &initial );
        if ( ( NULL == file ) || ( strlen ( sec ) >= sizeof ( g_cfg_sec ) ) ) {
            MZFrepo.err_code = UC_ERR_BAD_PARAM;
            return;
        }
        cfg_close ( );
        MZFrepo.ff_res = (uint8_t) cfg_load ( file, &len );
        if ( FR_OK != MZFrepo.ff_res ) return;
        n = cfg_set ( len, sec, initial, key, val );
        if ( n < 0 ) {
            MZFrepo.ff_res = FR_DENIED;
            return;
        }
        MZFrepo.ff_res = (uint8_t) cfg_write ( file, &REPODISK[REPO_BUF_SIZE], (uint32_t) n );
        if ( FR_OK != MZFrepo.ff_res ) return;
        if ( 0 == strcmp ( sec, "NETWORK" ) ) uc3_037_net_reload ( &g_vol );
        MZFrepo.sts_err = false;
    }
}


/** @brief mounts_line: řádek MOUNTS "j:cesta" 0Dh z konfigurace jednotky g_mounts_unit. */
static void mounts_line ( void ) {
    static const char unit[8] = { '1', '2', '3', '4', 'R', 'Q', 'E', 'S' };
    static const char *name[8] = { "fd0", "fd1", "fd2", "fd3", "ramdisc", "qd", "emm", "sasi" };
    char filename[24];
    st_UNICARD_FF_FIL fh;
    uint32_t n = 0;
    memset ( &fh, 0, sizeof ( fh ) );
    snprintf ( filename, sizeof ( filename ), "/unicard/%s.cfg", name[g_mounts_unit & 7] );
    MZFrepo.buf_byte[0] = (uint8_t) unit[g_mounts_unit & 7];
    MZFrepo.buf_byte[1] = ':';
    if ( FR_OK == unicard_ff_open ( &g_vol, &fh, filename, FA_READ ) ) {
        if ( FR_OK != unicard_ff_read ( &fh, &MZFrepo.buf_byte[2], PARAM_BUFFER_SIZE - 3, &n ) ) n = 0;
        unicard_ff_close ( &fh );
    }
    while ( ( n > 0 ) && ( MZFrepo.buf_byte[2 + n - 1] < 0x20 ) ) n--;
    MZFrepo.buf_byte[2 + n] = 0x0d;
    MZFrepo.buf = MZFrepo.buf_byte;
    MZFrepo.buf_count = (uint8_t) ( 3 + n );
    g_mounts_unit++;
}


/** @brief do_cmdRESET: konec příkazu, COPY a požadavku cloudu, CWD "/", zavřít adresář a soubor. @return RETURN_EMU_*. */
static uint8_t do_cmdRESET ( void ) {
    copy_cancel ( );
    cloud_cancel ( );
    MZFrepo.cmd_phase = phsDONE;
    MZFrepo.cnv_cmd = false;
    MZFrepo.ff_res = (uint8_t) unicard_ff_chdir ( &g_vol, "/" );
    if ( FR_OK != MZFrepo.ff_res ) return RETURN_EMU_ERR;
    CloseDir ( );
    if ( RETURN_EMU_ERR == do_cmdCLOSE ( ) ) return RETURN_EMU_ERR;
    MZFrepo.sts_err = false;
    return RETURN_EMU_OK;
}


/* ------------------------------------------------------------------------
 * OpenCPU (opencpu.c) na F429
 * ------------------------------------------------------------------------ */

/** @brief Adresa v SRAM3. @param a Adresa. @return 1 ano. */
static int opencpu_addr_ok ( uint32_t a ) {
    return a >= OPENCPU_BASE && a < OPENCPU_END;
}

/** @brief opencpu_done: OK, nebo chyba 2 (adresa mimo SRAM3; na F429 je OpenCPU vždy). @param ok Výsledek. */
static void opencpu_done ( int ok ) {
    MZFrepo.cmd_phase = phsDONE;
    if ( ok ) MZFrepo.sts_err = false;
    else MZFrepo.err_code = UC_ERR_BAD_PARAM;
}

/** @brief OpenCPU_read: bajt a další adresa (za koncem SRAM3 od začátku). @return Bajt, 0 mimo SRAM3. */
static uint8_t opencpu_read ( void ) {
    if ( !opencpu_addr_ok ( s_cpu_rw_addr ) ) return 0;
    uint8_t d = s_sram3[s_cpu_rw_addr - OPENCPU_BASE];
    if ( ++s_cpu_rw_addr >= OPENCPU_END ) s_cpu_rw_addr = OPENCPU_BASE;
    return d;
}

/** @brief Příkazy CAh, CBh, CDh (parametry). @param cmd_phase Fáze. */
static void do_cmdCPU ( uint8_t cmd_phase ) {
    if ( phsSTART == cmd_phase ) {
        g_param_format = ( cmdCPUWRITE == MZFrepo.cmd ) ? "B" : "BBBB";
        InputParams ( cmd_phase, 0 );
        return;
    }
    uint32_t a = (uint32_t) MZFrepo.buf_byte[0] | ( (uint32_t) MZFrepo.buf_byte[1] << 8 ) | ( (uint32_t) MZFrepo.buf_byte[2] << 16 ) | ( (uint32_t) MZFrepo.buf_byte[3] << 24 );
    if ( cmdCPUADDR == MZFrepo.cmd ) {
        int ok = opencpu_addr_ok ( a );
        if ( ok ) s_cpu_rw_addr = a;
        opencpu_done ( ok );
    } else if ( cmdCPUWRITE == MZFrepo.cmd ) {
        int ok = opencpu_addr_ok ( s_cpu_rw_addr );
        if ( ok ) {
            s_sram3[s_cpu_rw_addr - OPENCPU_BASE] = MZFrepo.buf_byte[0];
            if ( ++s_cpu_rw_addr >= OPENCPU_END ) s_cpu_rw_addr = OPENCPU_BASE;
        }
        opencpu_done ( ok );
    } else {
        /* CPUCALL. Odchylka (R2): kód ARM v SRAM3 se nespouští; příkaz je hned
         * hotový (na kartě čtení 51h vrací CDh, dokud kód běží). */
        opencpu_done ( opencpu_addr_ok ( a ) );
    }
}


/* ------------------------------------------------------------------------
 * Zápis na port (emu_MZFREPO_write)
 * ------------------------------------------------------------------------ */

/**
 * @brief do_cmdNET_finish: výsledek příkazu NET, chyba do stavu bajt 2, nebo data na výstup.
 * @param res 0 = OK, jinak kód chyby NET.
 * @param len Délka výstupu.
 * @param out Výstup.
 */
static void do_cmdNET_finish ( int res, int len, const uint8_t *out ) {
    MZFrepo.cmd_phase = phsDONE;
    if ( res ) {
        MZFrepo.err_code = (uint8_t) res;
        MZFrepo.sts_err = true;
        return;
    }
    MZFrepo.sts_err = false;
    if ( len ) {
        memcpy ( MZFrepo.buf_byte, out, len );
        MZFrepo.buf = MZFrepo.buf_byte;
        MZFrepo.buf_count = (uint8_t) len;
        MZFrepo.cmd_phase = phsDOUTRQ;
    }
}

/** @brief Příkaz NET (do_cmdNET); CREATE a JOIN čekají na relay ve fázi phsNETWAIT. @param cmd_phase Fáze. */
static void do_cmdNET ( uint8_t cmd_phase ) {
    uint8_t out[UC3_037_NET_OUT_MAX];
    int len = 0, res;
    if ( phsSTART == cmd_phase ) {
        g_param_format = uc3_037_net_param_format ( MZFrepo.cmd );
        if ( g_param_format[0] ) {
            InputParams ( cmd_phase, 0 );
            return;
        }
    }
    res = uc3_037_net_exec ( MZFrepo.cmd, MZFrepo.buf_byte, out, &len );
    if ( -1 == res ) {      /* CREATE / JOIN: odpověď přijde od relay */
        MZFrepo.cmd_phase = phsNETWAIT;
        MZFrepo.sts_err = false;
        return;
    }
    do_cmdNET_finish ( res, len, out );
}

/** @brief do_cmdNET_async: při čtení stavu dokončení CREATE / JOIN, pokud už relay odpověděla. */
static void do_cmdNET_async ( void ) {
    uint8_t out[UC3_037_NET_OUT_MAX];
    int len = 0;
    int res = uc3_037_net_async_poll ( out, &len );
    if ( 0 == res ) return;
    do_cmdNET_finish ( ( 1 == res ) ? 0 : res, len, out );
}

/** @brief Je kód příkaz NET (emuNET_is_cmd). @param c Kód. @return 1 ano. */
static int net_is_cmd ( uint8_t c ) {
    return c >= UC3_037_NET_CMD_FIRST && c <= UC3_037_NET_CMD_LAST;
}


/** @brief Spuštění příkazu po přijetí všech parametrů (switch v emu_MZFREPO_write). */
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
            uc3_037_tcp_set_addr ( MZFrepo.buf_byte );
            MZFrepo.sts_err = false;
            break;
        case cmdTCPPORT:
            MZFrepo.cmd_phase = phsDONE;
            uc3_037_tcp_set_port ( (uint16_t) ( MZFrepo.buf_byte[0] | ( MZFrepo.buf_byte[1] << 8 ) ) );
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
            unsigned short len = (unsigned short) ( MZFrepo.buf_byte[0] | ( MZFrepo.buf_byte[1] << 8 ) );
            if ( len > sizeof ( MZFrepo.buf_byte ) - 2 ) len = sizeof ( MZFrepo.buf_byte ) - 2;
            len = (unsigned short) uc3_037_tcp_recv ( &MZFrepo.buf_byte[2], len );
            MZFrepo.buf_byte[0] = (uint8_t) len;
            MZFrepo.buf_byte[1] = (uint8_t) ( len >> 8 );
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = (uint8_t) ( len + 2 );
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        }
        case cmdDNSREQ:
            uc3_037_dns_req ( (char*) MZFrepo.buf_byte );
            MZFrepo.cmd_phase = phsDONE;
            MZFrepo.sts_err = false;
            break;
        case cmdCOPY: do_cmdCOPY ( phsPARAMOK ); break;
        case cmdGETCONFIG: do_cmdGETCONFIG ( phsPARAMOK ); break;
        case cmdSETCONFIG: do_cmdSETCONFIG ( phsPARAMOK ); break;
        case cmdCPUADDR:
        case cmdCPUWRITE:
        case cmdCPUCALL: do_cmdCPU ( phsPARAMOK ); break;
        default:
            if ( net_is_cmd ( MZFrepo.cmd ) ) do_cmdNET ( phsPARAMOK );
            break;
    }
}


/**
 * @brief emu_MZFREPO_write.
 * @param i_addroffset Bit 0: 0 = příkaz, 1 = data.
 * @param io_data Bajt.
 */
static void emu_MZFREPO_write ( int i_addroffset, uint8_t io_data ) {
    MZFrepo.sts_pos = 0x00;

    if ( i_addroffset & 0x01 ) {
        if ( g_copy_active || ( phsCLOUDWAIT == MZFrepo.cmd_phase ) ) {   /* COPY nebo cloud na pozadí: data až po něm */
            MZFrepo.sts_err = true;
            MZFrepo.err_code = UC_ERR_BUSY;
            MZFrepo.ff_res = FR_OK;
            return;
        }
        MZFrepo.sts_err = true;
        MZFrepo.err_code = UC_ERR_NONE;
        MZFrepo.ff_res = FR_OK;

        if ( phsPARAMRQ == MZFrepo.cmd_phase ) {
            int res = InputParams ( phsPARAM, io_data );
            if ( -1 == res ) {
                MZFrepo.cmd_phase = phsDONE;
                MZFrepo.err_code = UC_ERR_OVERFLOW;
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
            if ( !( MZFrepo.file_mode & FA_WRITE ) ) {
                MZFrepo.err_code = UC_ERR_NO_FILE;
                return;
            }
            if ( MZFrepo.file_mode & 0x20 ) put_val = ToSHASCII ( put_val );
            MZFrepo.ff_res = repo_write1 ( put_val );
            if ( FR_OK != MZFrepo.ff_res ) return;
            MZFrepo.sts_err = false;
        } else {
            MZFrepo.err_code = UC_ERR_NO_FILE;
        }
        return;
    }

    /* příkazový port */
    if ( cmdSTSR == io_data ) return;
    if ( cmdGDGSYNC == io_data ) {
        /* Sekvence v horním bajtu adresy (registr B u OUT (C),A): 55h, AAh,
         * n, ~n. n < 50 přepne výstup VGA karty (init_display, program na MZ
         * ho nevidí); n = FFh: EXRESET_ON() = karta stáhne /RESET (polarita:
         * devdoc/unicard/firmware-moduly.md, [neověřeno schématem]). Blok
         * `#ifndef MZ800` za sekvencí build pro MZ-800 nemá. */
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

    if ( g_copy_active ) {
        if ( ( cmdSTORNO == io_data ) || ( cmdRESET == io_data ) ) {
            copy_cancel ( );
        } else {
            MZFrepo.sts_err = true;
            MZFrepo.err_code = UC_ERR_BUSY;
            MZFrepo.ff_res = FR_OK;
            return;
        }
    }

    /* cloud na pozadí: STORNO a RESET požadavek zruší, ostatní příkazy chyba 5 a požadavek běží dál */
    if ( phsCLOUDWAIT == MZFrepo.cmd_phase ) {
        if ( ( cmdSTORNO == io_data ) || ( cmdRESET == io_data ) ) {
            cloud_cancel ( );
        } else {
            MZFrepo.sts_err = true;
            MZFrepo.err_code = UC_ERR_BUSY;
            MZFrepo.ff_res = FR_OK;
            return;
        }
    }

    /* nový příkaz ruší čekající NETCREATE / NETJOIN */
    if ( phsNETWAIT == MZFrepo.cmd_phase ) {
        uc3_037_net_cancel ( );
        MZFrepo.cmd_phase = phsDONE;
    }

    MZFrepo.sts_err = true;
    MZFrepo.err_code = UC_ERR_NONE;
    MZFrepo.ff_res = FR_OK;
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
            sprintf ( (char*) MZFrepo.buf_byte, "%s v%d.%d", APP_TEXT, APP_VERSION, APP_REVISION );
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = (uint8_t) ( strlen ( (char*) MZFrepo.buf_byte ) + 1 );
            MZFrepo.cmd_phase = phsDOUTRQ;
            break;
        case cmdREVD:
            MZFrepo.sts_err = false;
            MZFrepo.buf_byte[0] = APP_VERSION;
            MZFrepo.buf_byte[1] = APP_REVISION;
            MZFrepo.buf_byte[2] = APP_PC_SUBTYPE;
            MZFrepo.buf_byte[3] = APP_PC_TYPE;
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = 4;
            MZFrepo.cmd_phase = phsDOUTRQ;
            break;
        case cmdBOOT:
            /* SHARP_reset_sync(): karta počká na konec případného resetu,
             * 25 x 10 ms (Delay) drží Z80 ve WAIT, pak stáhne /RESET; zápis
             * OUT se na kartě nedokončí. Stav zůstane ERROR 0/0 (sts_err
             * z doby před switch). Odchylka (R7, WAIT se nemodeluje): reset
             * proběhne hned před další instrukcí, bez prodlevy 250 ms. */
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
            MZFrepo.cmd_phase = phsDONE;
            if ( !MZFrepo.fh.fs ) {
                MZFrepo.err_code = UC_ERR_NO_FILE;
                break;
            }
            MZFrepo.ff_res = emu_RAMDISC_fsync ( );
            if ( FR_OK == MZFrepo.ff_res ) MZFrepo.ff_res = (uint8_t) unicard_ff_lseek ( &MZFrepo.fh, MZFrepo.offset );
            if ( FR_OK == MZFrepo.ff_res ) MZFrepo.ff_res = (uint8_t) unicard_ff_truncate ( &MZFrepo.fh );
            MZFrepo.size = MZFrepo.fh.objsize;
            MZFrepo.preread_ready = 0;
            if ( FR_OK != MZFrepo.ff_res ) break;
            MZFrepo.sts_err = false;
            break;
        case cmdSYNC:
            MZFrepo.cmd_phase = phsDONE;
            if ( !MZFrepo.fh.fs ) {
                MZFrepo.err_code = UC_ERR_NO_FILE;
                break;
            }
            MZFrepo.ff_res = emu_RAMDISC_fsync ( );
            if ( FR_OK == MZFrepo.ff_res ) MZFrepo.ff_res = (uint8_t) unicard_ff_sync ( &MZFrepo.fh );
            if ( FR_OK != MZFrepo.ff_res ) break;
            MZFrepo.sts_err = false;
            break;
        case cmdCLOSE:
            if ( RETURN_EMU_OK == do_cmdCLOSE ( ) ) MZFrepo.sts_err = false;
            MZFrepo.cmd_phase = phsDONE;
            break;
        case cmdTELL:
            if ( !MZFrepo.fh.fs ) {
                MZFrepo.err_code = UC_ERR_NO_FILE;
                MZFrepo.cmd_phase = phsDONE;
                break;
            }
            MZFrepo.buf = (uint8_t*) &MZFrepo.offset;   /* little endian jako ARM */
            MZFrepo.buf_count = 4;
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        case cmdSIZE:
            if ( !MZFrepo.fh.fs ) {
                MZFrepo.err_code = UC_ERR_NO_FILE;
                MZFrepo.cmd_phase = phsDONE;
                break;
            }
            MZFrepo.buf = (uint8_t*) &MZFrepo.size;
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
            GDateTime *dt = rtc_now ( );
            int y = 2000, mo = 1, d = 1, h = 0, mi = 0, s = 0;
            if ( dt ) {
                y = g_date_time_get_year ( dt );
                mo = g_date_time_get_month ( dt );
                d = g_date_time_get_day_of_month ( dt );
                h = g_date_time_get_hour ( dt );
                mi = g_date_time_get_minute ( dt );
                s = g_date_time_get_second ( dt );
                g_date_time_unref ( dt );
            }
            if ( MZFrepo.cmd == cmdRTCGETD ) {
                /* RTC_Year = rok - 2000 (0-99); výstup RTC_Year - 1980 + 2000 */
                MZFrepo.buf_byte[0] = (uint8_t) d;
                MZFrepo.buf_byte[1] = (uint8_t) mo;
                MZFrepo.buf_byte[2] = (uint8_t) ( ( y - 2000 ) - 1980 + 2000 );
            } else {
                MZFrepo.buf_byte[0] = (uint8_t) h;
                MZFrepo.buf_byte[1] = (uint8_t) mi;
                MZFrepo.buf_byte[2] = (uint8_t) s;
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
            uc3_037_tcp_open ( );
            break;
        case cmdTCPCLOSE:
            MZFrepo.cnv_cmd = false;
            MZFrepo.cmd_phase = phsDONE;
            MZFrepo.sts_err = false;
            uc3_037_tcp_close ( );
            break;
        case cmdTCPSEND:
            g_param_format = "BBX";
            InputParams ( phsSTART, 0 );
            break;
        case cmdTCPSTATUS:
            uc3_037_tcp_status ( MZFrepo.buf_byte );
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
            MZFrepo.buf_byte[0] = uc3_037_dns_res ( &MZFrepo.buf_byte[1] );
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = 5;
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        case cmdINFO:
            memset ( MZFrepo.buf_byte, 0, 16 );
            MZFrepo.buf_byte[0] = 2;
            MZFrepo.buf_byte[1] = UC_INFO_BOARD_MK3B;
            MZFrepo.buf_byte[3] = uc3_037_net_info_byte3 ( );
            MZFrepo.buf_byte[8] = (uint8_t) ( UC_INFO_FLAGS & 0xff );
            MZFrepo.buf_byte[9] = (uint8_t) ( UC_INFO_FLAGS >> 8 );
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = 16;
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        case cmdCOPY:
            do_cmdCOPY ( phsSTART );
            break;
        case cmdRESTART:
            do_cmdRESET ( );
            /* emu_MZFREPO_init */
            MZFrepo.dirty = 0;
            MZFrepo.offset = 0;
            MZFrepo.buff_id = 0;
            MZFrepo.preread_ready = 0;
            MZFrepo.sts_pos = 0x00;
            MZFrepo.sts_err = true;
            MZFrepo.cmd = cmdRESET;
            do_cmdRESET ( );
            uc3_037_net_reload ( &g_vol );
            MZFrepo.cmd = cmdRESTART;
            break;
        case cmdGETCONFIG:
            do_cmdGETCONFIG ( phsSTART );
            break;
        case cmdSETCONFIG:
            do_cmdSETCONFIG ( phsSTART );
            break;
        case cmdMOUNTS:
            g_mounts_unit = 0;
            mounts_line ( );
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        case cmdLISTVOL:
            strcpy ( (char*) MZFrepo.buf_byte, uc3_037_net_cloud_available ( ) ? "sd:\rcloud:\r" : "sd:\r" );
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.buf_count = (uint8_t) strlen ( (char*) MZFrepo.buf_byte );
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        case cmdCPUREAD:
        case cmdCPUREAD16: {
            int i = 0, n = ( cmdCPUREAD16 == io_data ) ? 16 : 1;
            while ( i < n ) MZFrepo.buf_byte[i++] = opencpu_read ( );
            MZFrepo.buf_count = (uint8_t) n;
            MZFrepo.buf = MZFrepo.buf_byte;
            MZFrepo.cmd_phase = phsDOUTRQ;
            MZFrepo.sts_err = false;
            break;
        }
        case cmdCPUADDR:
        case cmdCPUWRITE:
        case cmdCPUCALL:
            do_cmdCPU ( phsSTART );
            break;
        default:
            if ( net_is_cmd ( MZFrepo.cmd ) ) {
                do_cmdNET ( phsSTART );
                break;
            }
            MZFrepo.err_code = UC_ERR_NOT_IMPLEMENTED;
            break;
    }
}


/* ------------------------------------------------------------------------
 * Čtení z portu (emu_MZFREPO_read)
 * ------------------------------------------------------------------------ */

/**
 * @brief emu_MZFREPO_read.
 * @param i_addroffset Bit 0: 0 = stav, 1 = data.
 * @return Bajt.
 */
static uint8_t emu_MZFREPO_read ( int i_addroffset ) {
    /* RUN_MZFREPO_read: `unsigned int data` bez počáteční hodnoty; větev, která
     * data nenastaví, vrátí obsah sdíleného místa v rámci main() = poslední
     * bajt pomalé cesty (s_slow_last). Výstup neznámého příkazu to dělá podle
     * binárky; chyba čtení souboru (INTGETC) podle zdroje taky, ale emulátor
     * tam vrací 00h (v binárce neověřeno, odchylka). */
    uint8_t io_data = 0x00;

    if ( i_addroffset & 0x01 ) {
        MZFrepo.sts_pos = 0x00;
        if ( g_copy_active || ( phsCLOUDWAIT == MZFrepo.cmd_phase ) ) {   /* COPY nebo cloud na pozadí: data až po něm */
            MZFrepo.sts_err = true;
            MZFrepo.err_code = UC_ERR_BUSY;
            MZFrepo.ff_res = FR_OK;
            return 0x00;
        }
        MZFrepo.sts_err = true;
        MZFrepo.err_code = UC_ERR_NONE;
        MZFrepo.ff_res = FR_OK;

        if ( phsDOUTRQ == MZFrepo.cmd_phase ) {
            switch ( MZFrepo.cmd ) {
                case cmdREV:
                case cmdGETCWD:
                case cmdLISTVOL:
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
                case cmdINFO:
                case cmdCPUREAD:
                case cmdCPUREAD16:
                    io_data = OutputData ( false );
                    break;
                case cmdMOUNTS:
                    io_data = OutputData ( false );
                    if ( ( phsDONE == MZFrepo.cmd_phase ) && ( g_mounts_unit < 8 ) ) {
                        mounts_line ( );
                        MZFrepo.cmd_phase = phsDOUTRQ;
                    }
                    break;
                default:
                    if ( net_is_cmd ( MZFrepo.cmd ) ) {
                        io_data = OutputData ( false );
                    } else {
                        /* *io_data se nezapíše: sdílené místo RUN_*_read (E2-1) */
                        io_data = s_slow_last;
                    }
                    break;
            }
        } else if ( g_cfg_active ) {
            io_data = *g_cfg_ptr++;
            if ( 0 == --g_cfg_count ) cfg_next ( );
            MZFrepo.sts_err = false;
        } else if ( g_cloud_dir ) {
            /* čtení záznamů výpisu cloudu */
            uint8_t ret_val = MZFrepo.filebuf[0];
            if ( MZFrepo.cnv_cmd && g_dir_filelist_mode ) ret_val = ToSHASCII ( ret_val );
            io_data = ret_val;
            MZFrepo.filebuf++;
            MZFrepo.filebuf_count--;
            MZFrepo.sts_err = false;
            if ( !MZFrepo.filebuf_count ) cloud_dir_next ( );
        } else if ( MZFrepo.dh.fs ) {
            uint8_t ret_val = MZFrepo.filebuf[0];
            if ( MZFrepo.cnv_cmd && g_dir_filelist_mode ) ret_val = ToSHASCII ( ret_val );
            io_data = ret_val;
            MZFrepo.filebuf++;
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
            MZFrepo.err_code = UC_ERR_NO_FILE;
            io_data = 0x00;
        }
        return io_data;
    }

    switch ( MZFrepo.sts_pos ) {
        case 0:
            if ( phsNETWAIT == MZFrepo.cmd_phase ) do_cmdNET_async ( );    /* odpověděla už relay? */
            if ( phsCLOUDWAIT == MZFrepo.cmd_phase ) cloud_async ( );      /* hotový výpis nebo stažení? */
            io_data = 0x00;
            if ( phsPARAMRQ == MZFrepo.cmd_phase ) io_data |= 0x01;
            if ( phsDOUTRQ == MZFrepo.cmd_phase ) io_data |= 0x02;
            if ( MZFrepo.dh.fs || g_cfg_active || g_cloud_dir ) io_data |= 0x04;
            if ( MZFrepo.fh.fs ) {
                if ( MZFrepo.file_mode & FA_READ ) io_data |= 0x08;
                if ( MZFrepo.file_mode & FA_WRITE ) io_data |= 0x10;
                if ( MZFrepo.size <= MZFrepo.offset ) io_data |= 0x20;
            }
            if ( phsNETWAIT == MZFrepo.cmd_phase ) io_data |= 0x40;
            if ( g_copy_active ) io_data |= 0x40;
            if ( phsCLOUDWAIT == MZFrepo.cmd_phase ) io_data |= 0x40;
            if ( true == MZFrepo.sts_err ) io_data |= 0x80;
            break;
        case 1:
            io_data = MZFrepo.cmd;
            break;
        case 2:
            if ( true == MZFrepo.sts_err ) {
                io_data = MZFrepo.err_code ? MZFrepo.err_code : ( ( FR_OK != MZFrepo.ff_res ) ? UC_ERR_FATFS : UC_ERR_NONE );
            } else if ( g_copy_active ) {
                io_data = copy_percent ( );
            } else if ( phsCLOUDWAIT == MZFrepo.cmd_phase ) {
                io_data = uc3_037_cloud_percent ( );    /* průběh stahování z cloudu */
            } else if ( ( phsDOUTRQ == MZFrepo.cmd_phase ) || ( phsPARAMRQ == MZFrepo.cmd_phase ) ) {
                io_data = MZFrepo.buf_count;
            } else if ( g_cfg_active ) {
                io_data = g_cfg_count;
            } else if ( MZFrepo.dh.fs || MZFrepo.fh.fs || g_cloud_dir ) {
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

void uc3_037_repo_write_ex ( en_UNICARD_FW_ADDR addr, uint8_t data, uint8_t addr_hi ) {
    copy_catch_up ( );
    /* interrupt.c iowrEMU: RKEY jen na 50h, jinak každý zápis ohlášení ruší */
    if ( ( addr == UNICARD_FW_ADDR_CMD ) && ( data == UC_RKEY ) ) {
        rkey_req = 1;
        return;
    }
    rkey_req = 0;
    /* STSR a GDGSYNC na 50h rovnou v přerušení: tam se čte A8-A15 (EMU_high) */
    if ( ( addr == UNICARD_FW_ADDR_CMD ) && ( ( data & 0xF7 ) == 0x03 ) ) s_emu_high = addr_hi;
    emu_MZFREPO_write ( (int) addr, data );
    after_access ( );
}


void uc3_037_repo_write ( en_UNICARD_FW_ADDR addr, uint8_t data ) {
    uc3_037_repo_write_ex ( addr, data, 0x00 );
}


uint8_t uc3_037_repo_read ( en_UNICARD_FW_ADDR addr ) {
    uint8_t v;
    copy_catch_up ( );
    if ( addr == UNICARD_FW_ADDR_DATA ) {
        /* interrupt.c iordEMU: RKEY a rychlé čtení souboru jen na 51h */
        if ( rkey_req ) {
            uint8_t r = rkey_r;
            rkey_req = 0;
            v = 0;
            if ( r != rkey_w ) {
                v = rkey_buf[r & ( RKEY_N - 1 )];
                rkey_r = (uint8_t) ( r + 1 );
            }
            return v;
        }
        if ( emu_MZFREPO_read_interrupt ( &v ) ) {
            after_access ( );
            return v;
        }
    }
    v = emu_MZFREPO_read ( (int) addr );
    s_slow_last = v;
    after_access ( );
    return v;
}


void uc3_037_repo_power_off ( void ) {
    /* Odchylka od vypnutí karty (na kartě se nezapsaná stránka cache ztratí):
     * program na MZ odpojení nepozná (karta už v počítači není), uživatel
     * ale nemá přijít o data. Cache otevřeného souboru se zapíše a soubor
     * se zavře (f_sync: velikost a čas), rozpracovaná kopie COPY i stahování
     * z cloudu se zavře tak, jak je (cíl zůstane nedokončený, nesmaže se). */
    copy_catch_up ( );
    if ( MZFrepo.fh.fs ) {
        emu_RAMDISC_fsync ( );
        unicard_ff_close ( &MZFrepo.fh );
    }
    unicard_ff_fil_forget ( &MZFrepo.fh );
    unicard_ff_closedir ( &MZFrepo.dh );
    if ( g_copy_active ) {
        unicard_ff_close ( &g_copy_in );
        unicard_ff_close ( &g_copy_out );
    } else if ( ( CLOUD_OP_OPEN == g_cloud_op ) || ( CLOUD_OP_COPY == g_cloud_op ) ) {
        unicard_ff_close ( &g_copy_out );   /* stahování z cloudu */
    }
    unicard_ff_fil_forget ( &g_copy_in );
    unicard_ff_fil_forget ( &g_copy_out );
    g_copy_active = 0;
    g_cloud_op = 0;
    g_cloud_dir = 0;
    g_cloud_dst = NULL;
    g_cfg_active = 0;
    s_preread_pending = 0;
    unicard_ff_unmount ( &g_vol );
}


st_UNICARD_FF_FIL* uc3_037_repo_cloud_fil ( void ) {
    return &g_copy_out;
}


/** @brief SD šla při zapnutí karty připojit a otevřít "/" (main.c:695-697). */
static int s_sd_ready = 0;


int uc3_037_repo_sd_ready ( void ) {
    return s_sd_ready;
}


int uc3_037_repo_sd_file_opens ( const char *path ) {
    st_UNICARD_FF_FIL fh;
    memset ( &fh, 0, sizeof ( fh ) );
    if ( FR_OK != unicard_ff_open ( &g_vol, &fh, path, FA_READ ) ) return 0;
    unicard_ff_close ( &fh );
    return 1;
}


/**
 * @brief Stav repozitáře po zapnutí karty (main.c init_periferii, emu_MZFREPO_init).
 * @pre Nic není otevřené a svazek je odpojený (power_off nebo state_drop).
 */
static void repo_power_on_init ( void ) {
    memset ( &MZFrepo, 0, sizeof ( MZFrepo ) );
    memset ( &s_units, 0, sizeof ( s_units ) );
    memset ( &s_qdc, 0, sizeof ( s_qdc ) );
    s_qdc.change_time = 3;      /* INI_init; soubor čte uc3_037_repo_units_power_on() */
    memset ( REPODISK, 0, sizeof ( REPODISK ) );
    rkey_r = rkey_w = rkey_req = 0;
    s_slow_last = 0;
    s_cpu_rw_addr = 0;
    /* [neověřeno] obsah SRAM3 po zapnutí: nuly */
    memset ( s_sram3, 0, sizeof ( s_sram3 ) );
    g_copy_len = 0;
    g_cloud_op = 0;
    g_cloud_dir = 0;
    g_cloud_dst = NULL;
    g_cloud_mode = 0;
    g_cloud_pos = 0;
    g_cfg_count = 0;
    g_mounts_unit = 0;
    g_param_format = "";
    s_emu_high = 0;
    gdgsync_state = 0;
    gdgsync_value = 0;

    st_UNICARD_FF_PARAMS par = { FF_MAX_LFN, 852 };
    /* main.c init_periferii: f_mount, f_opendir("/"); neúspěch = chyba SD (SDERR) */
    s_sd_ready = 0;
    if ( FR_OK == unicard_ff_mount ( &g_vol, unicard_get_sd_root_dirpath ( ), &par, rtc_fattime ) ) {
        st_UNICARD_FF_DIR root;
        memset ( &root, 0, sizeof ( root ) );
        if ( FR_OK == unicard_ff_opendir ( &g_vol, &root, "/" ) ) s_sd_ready = 1;
        unicard_ff_closedir ( &root );
    }
    uc3_037_net_power_on ( &g_vol );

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


void uc3_037_repo_power_on ( void ) {
    uc3_037_repo_power_off ( );
    repo_power_on_init ( );
}


void uc3_037_repo_power_on_nowrite ( void ) {
    uc3_037_repo_state_drop ( );
    repo_power_on_init ( );
}


void uc3_037_repo_mz_reset ( void ) {
    copy_catch_up ( );
    rkey_r = rkey_w;
    rkey_req = 0;
    uc3_037_net_mz_reset ( );
}


unsigned uc3_037_repo_rkey_shell ( int clear, const uint8_t *codes, size_t count, size_t *added, unsigned *capacity ) {
    size_t n = 0;
    /* USARTshell.c rkey_shell(): "KEY CLR" posune čtecí index na zápisový */
    if ( clear ) rkey_r = rkey_w;
    /* "KEY hh ...": kódy, dokud je ve frontě místo; zbytek se nepřijme */
    for ( size_t i = 0; codes && ( i < count ); i++ ) {
        uint8_t w = rkey_w;
        if ( (uint8_t) ( w - rkey_r ) >= RKEY_N ) break;
        rkey_buf[w & ( RKEY_N - 1 )] = codes[i];
        rkey_w = (uint8_t) ( w + 1 );
        n++;
    }
    if ( added ) *added = n;
    if ( capacity ) *capacity = RKEY_N;
    /* odpověď shellu "OK:KEY queued=%u added=%u" */
    return (unsigned) (uint8_t) ( rkey_w - rkey_r );
}


/* ------------------------------------------------------------------------
 * Stav pro snapshot (E8)
 * ------------------------------------------------------------------------ */

/** @brief Kopie formátu parametrů obnoveného ze snapshotu (g_param_format ukazuje sem). */
static char s_param_format_copy[64];

/** @brief Značka "ukazatel je NULL" v bloku stavu. */
#define STATE_PTR_NULL      0xFFFFFFFFu
/** @brief Cíl stahování z cloudu = CLOUD_CACHE (ne buf_byte). */
#define STATE_PTR_CACHE     0xFFFFFFFEu


/**
 * @brief Zakóduje MZFrepo.buf: oblast (0 = NULL nebo jinam, 1 = buf_byte, 2 = offset, 3 = size) a posun.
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
    } else if ( p >= (const uint8_t*) &MZFrepo.size && p <= (const uint8_t*) &MZFrepo.size + sizeof ( MZFrepo.size ) ) {
        tag = 3;
        off = (uint32_t) ( p - (const uint8_t*) &MZFrepo.size );
    }
    unicard_state_put_u8 ( out, tag );
    unicard_state_put_u32 ( out, off );
}


/**
 * @brief Obnoví MZFrepo.buf (state_put_buf_ptr()).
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
            MZFrepo.buf = (uint8_t*) &MZFrepo.size + ( ( off > 4 ) ? 4 : off );
            break;
        default:
            MZFrepo.buf = NULL;
            break;
    }
}


/**
 * @brief Posun ukazatele do pole, nebo STATE_PTR_NULL.
 * @param p Ukazatel (může být NULL).
 * @param base Začátek pole.
 * @param size Velikost pole.
 * @return Posun.
 */
static uint32_t state_off ( const void *p, const void *base, size_t size ) {
    const uint8_t *q = (const uint8_t*) p;
    const uint8_t *b = (const uint8_t*) base;
    if ( !q || q < b || q > b + size ) return STATE_PTR_NULL;
    return (uint32_t) ( q - b );
}


void uc3_037_repo_state_save ( GByteArray *out ) {
    unicard_state_put_u8 ( out, MZFrepo.cmd );
    unicard_state_put_u8 ( out, MZFrepo.cmd_phase );
    unicard_state_put_u8 ( out, (uint8_t) MZFrepo.cnv_cmd );
    unicard_state_put_u8 ( out, MZFrepo.ff_res );
    unicard_state_put_u8 ( out, MZFrepo.sts_pos );
    unicard_state_put_u8 ( out, (uint8_t) MZFrepo.sts_err );
    unicard_state_put_u8 ( out, MZFrepo.err_code );
    state_put_buf_ptr ( out );
    unicard_state_put_u8 ( out, MZFrepo.buf_count );
    unicard_state_put_bytes ( out, MZFrepo.buf_byte, sizeof ( MZFrepo.buf_byte ) );
    unicard_state_put_u32 ( out, state_off ( MZFrepo.filebuf, MZFrepo.filebuf_byte, sizeof ( MZFrepo.filebuf_byte ) ) );
    unicard_state_put_u8 ( out, MZFrepo.filebuf_count );
    unicard_state_put_bytes ( out, MZFrepo.filebuf_byte, sizeof ( MZFrepo.filebuf_byte ) );
    unicard_ff_state_save_fil ( &MZFrepo.fh, out );
    unicard_state_put_u8 ( out, MZFrepo.file_mode );
    unicard_state_put_u32 ( out, MZFrepo.offset );
    unicard_state_put_u32 ( out, MZFrepo.size );
    unicard_state_put_u8 ( out, MZFrepo.dirty );
    unicard_state_put_u32 ( out, MZFrepo.buff_id );
    unicard_state_put_u32 ( out, MZFrepo.addr );
    unicard_state_put_u32 ( out, MZFrepo.preread_addr );
    unicard_state_put_u32 ( out, MZFrepo.preread_ready );
    unicard_ff_state_save_dir ( &MZFrepo.dh, out );

    unicard_state_put_bytes ( out, REPODISK, sizeof ( REPODISK ) );
    unicard_state_put_str ( out, g_vol.cdir );
    unicard_state_put_u8 ( out, (uint8_t) s_preread_pending );
    unicard_state_put_u8 ( out, s_emu_high );
    unicard_state_put_u32 ( out, (uint32_t) gdgsync_state );
    unicard_state_put_u32 ( out, (uint32_t) gdgsync_value );
    unicard_state_put_u8 ( out, g_cfg_active );
    unicard_state_put_str ( out, g_param_format );
    unicard_state_put_u8 ( out, (uint8_t) g_dir_filelist_mode );
    unicard_state_put_u8 ( out, (uint8_t) g_rtc_set_date );
    unicard_state_put_u8 ( out, g_mounts_unit );

    unicard_ff_state_save_fil ( &g_copy_in, out );
    unicard_ff_state_save_fil ( &g_copy_out, out );
    unicard_state_put_u8 ( out, g_copy_active );
    unicard_state_put_u32 ( out, state_off ( g_copy_dst, MZFrepo.buf_byte, sizeof ( MZFrepo.buf_byte ) ) );
    unicard_state_put_u32 ( out, g_copy_len );
    unicard_state_put_u64 ( out, g_copy_due_ms );

    /* cloud: (od verze bloku 8); filebuf může ukazovat do textu výpisu cloudu */
    uint16_t cl_len;
    const char *cl_text = uc3_037_cloud_list_text ( &cl_len );
    unicard_state_put_u8 ( out, g_cloud_op );
    unicard_state_put_u8 ( out, g_cloud_dir );
    unicard_state_put_u32 ( out, ( g_cloud_dst == (const char *) CLOUD_CACHE ) ? STATE_PTR_CACHE
                            : state_off ( g_cloud_dst, MZFrepo.buf_byte, sizeof ( MZFrepo.buf_byte ) ) );
    unicard_state_put_u8 ( out, g_cloud_mode );
    unicard_state_put_u16 ( out, g_cloud_pos );
    unicard_state_put_u32 ( out, state_off ( MZFrepo.filebuf, cl_text, UC3_037_CLOUD_LIST_MAX ) );

    unicard_state_put_u16 ( out, g_cfg_pos );
    unicard_state_put_u16 ( out, g_cfg_len );
    unicard_state_put_bytes ( out, g_cfg_sec, sizeof ( g_cfg_sec ) );
    unicard_state_put_bytes ( out, g_cfg_cur, sizeof ( g_cfg_cur ) );
    unicard_state_put_u8 ( out, g_cfg_count );
    unicard_state_put_u32 ( out, state_off ( g_cfg_ptr, REPODISK, sizeof ( REPODISK ) ) );

    unicard_state_put_bytes ( out, rkey_buf, sizeof ( rkey_buf ) );
    unicard_state_put_u8 ( out, rkey_r );
    unicard_state_put_u8 ( out, rkey_w );
    unicard_state_put_u8 ( out, rkey_req );
    unicard_state_put_u8 ( out, s_slow_last );

    /* SRAM3 (64 KB) jen když není celá nulová (OpenCPU použité): menší checkpointy kroku zpět */
    int used = 0;
    for ( size_t i = 0; i < sizeof ( s_sram3 ); i++ ) {
        if ( s_sram3[i] ) {
            used = 1;
            break;
        }
    }
    unicard_state_put_u8 ( out, (uint8_t) used );
    if ( used ) unicard_state_put_bytes ( out, s_sram3, sizeof ( s_sram3 ) );
    unicard_state_put_u32 ( out, s_cpu_rw_addr );
    unicard_state_put_u64 ( out, (uint64_t) s_rtc_offset_s );
    unicard_state_put_u8 ( out, (uint8_t) s_sd_ready );
    /* jednotky karty v zařízeních emulátoru (E4b); obsah nesou snapshoty zařízení */
    unicard_state_put_u8 ( out, s_units.fdc_owned );
    unicard_state_put_str ( out, s_units.qd );
    unicard_state_put_u8 ( out, s_units.ramdisk );
    /* výměna obrazu Quick Disku karty (E9d, od verze bloku 3) */
    unicard_state_put_str ( out, s_units.qd_card );
    unicard_state_put_u8 ( out, s_qdc.wr5b );
    unicard_state_put_u32 ( out, s_qdc.change_time );
    unicard_state_put_u32 ( out, s_qdc.timeout );
    unicard_state_put_u32 ( out, s_qdc.last_pos );
    /* Quick Disk karty bez souboru (E9e, od verze bloku 4): obsah média
     * i se zápisy programu (soubor na SD žádný není) */
    uint32_t nm_size = 0;
    uint8_t *nm = s_qdc.nomedia ? unicard_host_qd_medium_copy ( 0, &nm_size, NULL ) : NULL;
    if ( nm_size > QD_NOMEDIA_MAX ) nm_size = 0;
    unicard_state_put_u8 ( out, s_qdc.nomedia );
    if ( s_qdc.nomedia ) {
        unicard_state_put_u32 ( out, nm_size );
        if ( nm_size ) unicard_state_put_bytes ( out, nm, nm_size );
    }
    g_free ( nm );
}


void uc3_037_repo_state_drop ( void ) {
    /* Jako uc3_037_repo_power_off(), ale bez zápisu: neuložená cache a
     * rozpracovaná kopie se zahodí (platí stav, který se načítá). */
    unicard_ff_fil_forget ( &MZFrepo.fh );
    unicard_ff_closedir ( &MZFrepo.dh );
    unicard_ff_fil_forget ( &g_copy_in );
    unicard_ff_fil_forget ( &g_copy_out );
    g_copy_active = 0;
    g_copy_dst = NULL;
    g_cloud_op = 0;
    g_cloud_dir = 0;
    g_cloud_dst = NULL;
    g_cfg_active = 0;
    s_preread_pending = 0;
    unicard_ff_unmount ( &g_vol );
}


int uc3_037_repo_state_load ( st_UNICARD_STATE_R *r ) {
    int missing = 0;
    FRESULT fr;
    uint32_t off;

    MZFrepo.cmd = unicard_state_get_u8 ( r );
    MZFrepo.cmd_phase = unicard_state_get_u8 ( r );
    MZFrepo.cnv_cmd = unicard_state_get_u8 ( r ) ? true : false;
    MZFrepo.ff_res = unicard_state_get_u8 ( r );
    MZFrepo.sts_pos = unicard_state_get_u8 ( r );
    MZFrepo.sts_err = unicard_state_get_u8 ( r ) ? true : false;
    MZFrepo.err_code = unicard_state_get_u8 ( r );
    state_get_buf_ptr ( r );
    MZFrepo.buf_count = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, MZFrepo.buf_byte, sizeof ( MZFrepo.buf_byte ) );
    off = unicard_state_get_u32 ( r );
    MZFrepo.filebuf = ( off == STATE_PTR_NULL ) ? NULL : MZFrepo.filebuf_byte + ( ( off > sizeof ( MZFrepo.filebuf_byte ) ) ? sizeof ( MZFrepo.filebuf_byte ) : off );
    MZFrepo.filebuf_count = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, MZFrepo.filebuf_byte, sizeof ( MZFrepo.filebuf_byte ) );
    fr = unicard_ff_state_load_fil ( &g_vol, &MZFrepo.fh, r );
    if ( fr == FR_INT_ERR ) return -1;
    if ( fr != FR_OK ) missing = 1;
    MZFrepo.file_mode = unicard_state_get_u8 ( r );
    MZFrepo.offset = unicard_state_get_u32 ( r );
    MZFrepo.size = unicard_state_get_u32 ( r );
    MZFrepo.dirty = unicard_state_get_u8 ( r );
    MZFrepo.buff_id = unicard_state_get_u32 ( r ) ? REPO_BUF_SIZE : 0;
    MZFrepo.addr = unicard_state_get_u32 ( r );
    MZFrepo.preread_addr = unicard_state_get_u32 ( r );
    MZFrepo.preread_ready = unicard_state_get_u32 ( r );
    fr = unicard_ff_state_load_dir ( &g_vol, &MZFrepo.dh, r );
    if ( fr == FR_INT_ERR ) return -1;
    if ( fr != FR_OK ) missing = 1;

    unicard_state_get_bytes ( r, REPODISK, sizeof ( REPODISK ) );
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
    g_cfg_active = unicard_state_get_u8 ( r );
    char *fmt = unicard_state_get_str ( r );
    g_strlcpy ( s_param_format_copy, fmt ? fmt : "", sizeof ( s_param_format_copy ) );
    g_param_format = s_param_format_copy;
    g_free ( fmt );
    g_dir_filelist_mode = unicard_state_get_u8 ( r ) ? true : false;
    g_rtc_set_date = unicard_state_get_u8 ( r ) ? true : false;
    g_mounts_unit = unicard_state_get_u8 ( r );

    fr = unicard_ff_state_load_fil ( &g_vol, &g_copy_in, r );
    if ( fr == FR_INT_ERR ) return -1;
    if ( fr != FR_OK ) missing = 1;
    fr = unicard_ff_state_load_fil ( &g_vol, &g_copy_out, r );
    if ( fr == FR_INT_ERR ) return -1;
    if ( fr != FR_OK ) missing = 1;
    g_copy_active = unicard_state_get_u8 ( r );
    off = unicard_state_get_u32 ( r );
    g_copy_dst = ( off == STATE_PTR_NULL || off >= sizeof ( MZFrepo.buf_byte ) ) ? NULL : (char*) &MZFrepo.buf_byte[off];
    g_copy_len = unicard_state_get_u32 ( r );
    /* kus COPY leží v REPODISK a zapisuje se odtud v délce g_copy_len:
     * větší délka z poškozeného bloku by četla za polem */
    if ( g_copy_len > COPY_CHUNK ) r->err = 1;
    g_copy_due_ms = unicard_state_get_u64 ( r );
    if ( g_copy_active && ( !g_copy_in.fs || !g_copy_out.fs ) ) g_copy_active = 0;

    g_cloud_op = unicard_state_get_u8 ( r );
    g_cloud_dir = unicard_state_get_u8 ( r ) ? 1 : 0;
    off = unicard_state_get_u32 ( r );
    g_cloud_dst = ( off == STATE_PTR_CACHE ) ? (const char *) CLOUD_CACHE
        : ( off == STATE_PTR_NULL || off >= sizeof ( MZFrepo.buf_byte ) ) ? NULL : (const char *) &MZFrepo.buf_byte[off];
    g_cloud_mode = unicard_state_get_u8 ( r );
    g_cloud_pos = unicard_state_get_u16 ( r );
    off = unicard_state_get_u32 ( r );
    if ( off != STATE_PTR_NULL ) {
        uint16_t cl_len;
        const char *cl_text = uc3_037_cloud_list_text ( &cl_len );
        MZFrepo.filebuf = (uint8_t *) cl_text + ( ( off > UC3_037_CLOUD_LIST_MAX ) ? UC3_037_CLOUD_LIST_MAX : off );
    }
    if ( g_cloud_op > CLOUD_OP_COPY || g_cloud_pos > UC3_037_CLOUD_LIST_MAX
         || ( ( phsCLOUDWAIT == MZFrepo.cmd_phase ) != ( g_cloud_op != 0 ) )
         || ( ( ( CLOUD_OP_OPEN == g_cloud_op ) || ( CLOUD_OP_COPY == g_cloud_op ) ) && !g_cloud_dst ) ) {
        r->err = 1;
    }

    g_cfg_pos = unicard_state_get_u16 ( r );
    g_cfg_len = unicard_state_get_u16 ( r );
    unicard_state_get_bytes ( r, g_cfg_sec, sizeof ( g_cfg_sec ) );
    unicard_state_get_bytes ( r, g_cfg_cur, sizeof ( g_cfg_cur ) );
    g_cfg_sec[sizeof ( g_cfg_sec ) - 1] = 0;
    g_cfg_cur[sizeof ( g_cfg_cur ) - 1] = 0;
    g_cfg_count = unicard_state_get_u8 ( r );
    off = unicard_state_get_u32 ( r );
    g_cfg_ptr = ( off == STATE_PTR_NULL || off > sizeof ( REPODISK ) ) ? NULL : &REPODISK[off];
    /* GETCONFIG: obsah je v REPODISK a cfg_next() v něm čte od g_cfg_pos do
     * g_cfg_len; běžící proud čte g_cfg_count bajtů od g_cfg_ptr. Hodnoty
     * z poškozeného bloku by četly za polem (nebo přes NULL). Mez délky je
     * celé pole (volnější než CFG_FILE_MAX, stačí pro bezpečnost paměti). */
    if ( ( g_cfg_len > sizeof ( REPODISK ) ) || ( g_cfg_pos > g_cfg_len ) ) r->err = 1;
    if ( g_cfg_active && ( !g_cfg_ptr || ( 0 == g_cfg_count ) || ( off + g_cfg_count > sizeof ( REPODISK ) ) ) ) r->err = 1;

    unicard_state_get_bytes ( r, rkey_buf, sizeof ( rkey_buf ) );
    rkey_r = unicard_state_get_u8 ( r );
    rkey_w = unicard_state_get_u8 ( r );
    rkey_req = unicard_state_get_u8 ( r );
    s_slow_last = unicard_state_get_u8 ( r );

    if ( unicard_state_get_u8 ( r ) ) {
        unicard_state_get_bytes ( r, s_sram3, sizeof ( s_sram3 ) );
    } else {
        memset ( s_sram3, 0, sizeof ( s_sram3 ) );
    }
    s_cpu_rw_addr = unicard_state_get_u32 ( r );
    s_rtc_offset_s = (gint64) unicard_state_get_u64 ( r );
    s_sd_ready = unicard_state_get_u8 ( r );
    s_units.fdc_owned = unicard_state_get_u8 ( r ) & 0x0F;
    char *qd = unicard_state_get_str ( r );
    g_strlcpy ( s_units.qd, qd ? qd : "", sizeof ( s_units.qd ) );
    g_free ( qd );
    s_units.ramdisk = unicard_state_get_u8 ( r ) ? 1 : 0;
    char *qd_card = unicard_state_get_str ( r );
    g_strlcpy ( s_units.qd_card, qd_card ? qd_card : "", sizeof ( s_units.qd_card ) );
    g_free ( qd_card );
    s_qdc.wr5b = unicard_state_get_u8 ( r );
    s_qdc.change_time = unicard_state_get_u32 ( r );
    s_qdc.timeout = unicard_state_get_u32 ( r );
    s_qdc.last_pos = unicard_state_get_u32 ( r );
    if ( !s_qdc.change_time ) s_qdc.change_time = 3;
    s_qdc.nomedia = unicard_state_get_u8 ( r ) ? 1 : 0;
    uint32_t nm_size = 0;
    uint8_t *nm = NULL;
    if ( s_qdc.nomedia ) {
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
    if ( s_qdc.nomedia ) {
        /* Quick Disk karty bez souboru: médium z bloku, cesta starého obrazu */
        char *abs = s_units.qd[0] ? unicard_ff_state_host_path ( &g_vol, s_units.qd, 0 ) : NULL;
        unicard_card_qd_path_set ( abs );
        g_free ( abs );
        if ( !nm || !unicard_host_qd_no_medium ( 0, nm, nm_size ) ) s_qdc.nomedia = 0;
        g_free ( nm );
        return missing;
    }
    /* cesta obrazu QD karty pro qdisk_open(); snapshot Quick Disku vložený
     * obraz nemění, jiná strana obrazu (E9d) se vloží znovu */
    /* cesta jen uvnitř svazku (unicard_ff_state_host_path()); odmítnutá =
     * Quick Disk karty bez obrazu */
    char *qabs = s_units.qd[0] ? unicard_ff_state_host_path ( &g_vol, s_units.qd, 0 ) : NULL;
    if ( s_units.qd[0] && !qabs ) {
        s_units.qd[0] = 0;
        missing = 1;
    }
    if ( qabs ) {
        unicard_host_qd_state_sync ( qabs );
        g_free ( qabs );
    } else {
        unicard_card_qd_path_set ( NULL );
    }
    return missing;
}
