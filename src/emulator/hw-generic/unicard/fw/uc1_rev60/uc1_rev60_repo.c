/* 
 * File:   uc1_rev60_repo.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 22. června 2018, 10:01
 * 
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
 * @file uc1_rev60_repo.c
 * @brief Repozitář (automat příkazů na portech 50h/51h) firmwaru uc1 revize 60.
 *
 * Kopie automatu MZ800UKP1 rev.60 nad společnou souborovou vrstvou
 * (unicard_hostfs.h): příkazy, parametry, výstup, výpis adresáře a FILINFO
 * podle FatFS R0.09. Stav je statický (g_unimgr); vlákna: jen emulátorové.
 * Nesdílí kód s jinými moduly firmwaru (devdoc/unicard/firmware-moduly.md).
 */

/*
 * 
 * Dokumentace
 * 
 */
// <editor-fold defaultstate="collapsed" desc="Dokumentace - Status">
/*
 *
 * Prikazy prijate pres CMD port
 * =============================
 *
 * Prikazy se posilaji na CMD port. Vsechny jsou jednobajtove a pokud 
 * nevyzaduji dalsi parametr, tak jsou okamzite vykonany.
 * 
 * Pokud je kdykoliv vlozen prikaz, tak se tim automaticky zrusi vykonavani 
 * predchoziho prikazu (napr. pokud ceka na vstupni parametry,
 * nebo na odebrani vystupnich dat).
 * 
 * V pripade vlozeni prikazu STSR se pouze vynuluje ukazatel statusu (viz. nize) a 
 * nedojde k zadnemu ovlivneni predchoziho prikazu, ani obsahu statusu.
 * 
 * 
 * Vstup:
 * 
 * Pokud prikaz vyzaduje dalsi parametry, tak jsou ocekavany v 
 * predem urcenem poradi na DATA portu a prikaz bude vykonan okmzite po 
 * vlozeni vsech parametru.
 * 
 * Pokud je vstupnim parametrem string, tak za jeho konec je povazovano 
 * prijeti libovolneho znaku s hodnotou mensi nez 0x20.
 * 
 * Pokud jsou vstupnim parametrem dva retezce, tak za oddelovac je povazovan 
 * libovolny jeden znak s hodnotou mensi nez 0x20.
 * 
 * Pokud je vstupnim parametrem retezec, tak tento vstup prochazi uvnitr 
 * unikarty I/O translatorem ASCII.
 * 
 * Pokud je parametrem soubor, nebo adresar (string), tak je mozne pouzit
 * absolutni cestu, ktera zacina od korene "/". Nebo relativni, ktera zacne od CWD.
 * Pouziti relativni cesty neni vhodne u prikazu FDDMOUNT, protoze se pak v teto podobe
 * ulozi do konfigurace. Pri startu unikarty se nastavi CWD=/ a relativni cesta k DSK nemusi
 * byt platna.
 * 
 * 
 * Vystup:
 * 
 * Pokud se ocekava, ze vystupem prikazu budou nejake data, 
 * tak jsou k dispozici na dataportu.
 * 
 * Pokud jsou vystupni hodnotou retezce, tak jsou vzdy oddeleny a ukonceny znakem 0x0d.
 * 
 * Pokud unikarta nema zadne data, ktere by mohla poslat, tak na datovem portu vraci 0x00.
 * 
 * Pokud je vystupnim parametrem retezec, tak tento vystup prochazi uvnitr 
 * unikarty I/O translatorem ASCII.
 * 
 * 
 * Pokud je pres OPEN otevren nejaky soubor, tak zapis a cteni dataportu je povazovano 
 * za pokus o getc(), nebo putc().
 * 
 * Pokud je pres OPEN otevren nejaky soubor a vlozime prikaz, ktery ocekava parametry, 
 * nebo vraci nejaka data, tak tento prikaz ziska prioritu v pristupu na dataport. 
 * To plati do doby, dokud neni prikaz kompletne vykonan, nebo stornovan prikazem STORNO.
 *
 *
 * Ciselne hodnoty WORD (2B)  a DWORD (4) jsou predavany od nejnizsiho bajtu k nejvyssimu.
 *
 * Struktura FILINFO:
 *
 *	DWORD	-	4B, File size
 *	WORD	-	2B, Last modified date
 *	WORD	-	2B, Last modified time
 *	BYTE	-	1B, Attribute
 *	TCHAR	-	13B, Short file name (8.3 format), zakonceno 0x00
 *	BYTE	-	1B, LFN strlen
 *	TCHAR	-	32B, LFN, zakonceno 0x00
 *
 *
 *
 * Status kody:
 * ============
 *
 * Status repozitare obsahuje 4 bajty a lze jej kdykoliv ziskat prectenim CMD portu.
 *
 * Prectenim jednoho bajtu ze statusu se interne zvedne pozice ukazatele na dalsi bajt
 * a jakmile jsou precteny vsechny ctyri bajty, tak zustane ukazatel "zaparkovan" a pri dalsim
 * cteni vraci unikarta misto statusu 0x00.
 * 
 * Po kazde I/O operaci DATA portu, nebo pri zapisu prikazu se vzdy v unikarte aktualizuje
 * stav, ktery je sdelovan statusem a zaroven se take vzdy resetuje ukazatel statusu 
 * na prvni bajt.
 *
 * Pozici ukazatele lze kdykoliv resetovat prikazem STSR, ktery zaroven jako jediny prikaz
 * zadnym zpusobem neovlivnije obsah statusu a ani neprerusi vykonavani jiz aktivniho prikazu.
 * Je tedy bezpecne jej kdykoliv pouzit.
 *
 *
 * Vyznam jednotlivych bajtu:
 *
 * 1. bajt - master status byte:
 *
 *	0. bit	- BUSY/READY		- pokud je bit vynulovan, tak to znamena, ze je
 *					repozitar ve stavu READY
 *
 *					- pokud je nastaven, tak to znamena, ze je repozitar
 *					ve stavu BUSY - tedy je prave aktivni nejaky prikaz, 
 *					ktery vyzaduje vlozeni dalsich parametru
 *					pres DATA port
 *  
 *					- s vlozenim posledniho parametru, nebo pretecenim
 *					vstupniho zasobniku se tento bit opet vynuluje a repozitar
 *					prejde do stavu READY (Pokud doslo k preteceni zasobniku,
 *					tak se zaroven status ERROR.)
 *
 *					- s vlozenim prikazu STORNO prejde repozitar do stavu READY
 *
 *                                      
 *
 *	1. bit 	- CMD_OUTPUT		- jestlize je nastaven, tak to znamena, ze mame v zasobniku
 *					nejaka data, ktera jsou vystupem z posledniho prikazu
 *
 *					- s prectenim posledniho bajtu, nebo vlozenim prikazu STORNO
 *					se tento bit vynuluje
 *
 *
 *
 *	2. bit	- READDIR		- pokud je nastaven, tak to znamena, ze mame otevren
 *					adresar prikazem READDIR, nebo FILELIST a pokud nejsou
 *					v zasobniku zadna data k vyzvednuti (CMD_OUTPUT), tak 
 *					v tuto chvili ctenim z DATA portu ziskame odpovidajici 
 *					data z otevreneho adresare
 *
 *					- s prectenim posledniho bajtu z posledni polozky adresare
 *					se tento status bit vynuluje
 *
 *					- pokud je vlozen prikaz NEXT a jiz neni k dispozici
 *					zadna dalsi polozka adresare, tak se tento bit vynuluje
 *
 *
 *
 *	3. bit	- READ_FILE		- pokud je nastaven, tak to znamena, ze mame otevren 
 *					nejaky soubor pro cteni a pokud nejsou v zasobniku
 * 					zasobniku zadna data k vyzvednuti (CMD_OUTPUT), 
 *					tak v tuto chvili ctenim z DATA portu provedeme 
 *					fget() - precteme bajt z otevreneho souboru
 *
 *
 *
 *	4. bit	- WRITE_FILE		- pokud je nastaven, tak to znamena, ze mame otevren 
 *                                      nejaky soubor pro zapis a poku je repozitar READY,
 *					tak zapisem na DATA port provedeme fput() - zapiseme
 *					bajt do otevreneho souboru
 *
 *
 *
 *	5. bit 	- EOF			- pokud mame otevreny nejaky soubor a pozice ukazatele 
 *					se momentalne nachazi na jeho konci, tak se nam nastavi 
 *					tento bit
 *
 *
 *	6. bit	- nepouzito
 *
 *
 *	7. bit	- ERROR			- nastaven, pokud doslo k chybe, coz muze nastat:
 *
 *					- vlozeni prikazu (pripadne vlozenim jeho posledniho 
 *                                      parametru, cimz je prikaz spusten)
 *                                        
 *                                      - pretecenim vstupniho bufferu pri vkladani parametru
 *                                      typu string
 *                                      
 *					- zapisem/ctenim otevreneho souboru
 *                  
 *                                      - prectenim posledniho bajtu polozky adresare (to interne
 *					aktivuje prikaz NEXT pro nacteni dalsi polozky z FAT 
 *					do vystupniho bufferu)
 *
 *                                      - pri neocekavane I/O operaci na DATA portu
 *
 *
 * 	Pozn.: Status bity READDIR a READ_FILE/WRITE_FILE se v tuto chvili navzajem vylucuji.
 *
 *
 * 2. bajt - hodnota posledniho aktivniho prikazu
 *
 *	Pozn.:	V pripade cteni/zapisu do souboru pres DATA port se zde jako hodnota projevi
 *		interni prikazy INTGETC, nebo INTPUTC.
 *
 *
 * 3. bajt - v pripade, ze je v prvnim master status bajtu nastaven ERROR, tak zde muze 
 *	     byt error kod z unikarty, napr. pri preteceni bufferu, spatne hodnote parametru, atd... 
 *           (v tuto chvili jeste neni implementovano a vraci 0x00)
 *
 *	   - v pripade, ze vkladame parametry k prikazu (BUSY) je zde informace o zbyvajici
 *	     velikosti volne pameti ve vstupnim bufferu
 *
 *	   - v pripade, ze cteme vystupni data z prikazu, tak je zde zbyvajici pocet
 *	     bajtu ve vystupnim bufferu
 *
 *	   - v pripade, ze cteme polozku adresare otevreneho pres READDIR, nebo FILELIST, 
 *	     tak je zde zbyvajici pocet bajtu aktualni polozky, ktera je ulozena v bufferu 
 *
 * 4. bajt - FatFS result
 *
 *	Zde je ulozen navratovy kod z posledni zavolane FatFS operace. Ma smysl se
 *	o nej zajimat jen v pripade, ze byl v prvnim master status bajtu nastaven ERROR.
 *	viz. FatFS - http://elm-chan.org/fsw/ff/en/rc.html 
 */
// </editor-fold>

/*
 * 
 * Dokumentace k prikazum je ulozena v samostatnem souboru
 * 
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/sharpmz_ascii/sharpmz_ascii.h"
#include "baseui/baseui.h"
#include "unicard/unicard.h"
#include "unicard/unicard_hostfs.h"
#include "uc1_rev60.h"
#include "uc1_rev60_repo.h"
#include "uc1_rev60_cmd.h"

static const char FIRMWARE_REVISION[] = "mz800emu/rev.01"; //"trunk/rev.60";
static const uint32_t FIRMWARE_REVISION_DWORD = 60;


typedef enum en_UNIMGR_CMDSTATE {
    // Faze vykonavani prikazu
    UNIMGR_CMDSTATE_DONE = 0x00, // hotovo
    UNIMGR_CMDSTATE_PARAMRQ = 0x01, // cekame na vstupni data
    UNIMGR_CMDSTATE_DOUTRQ = 0x02, // cekame na vyzvednuti vystupnich dat
    // interni stavy
    UNIMGR_CMDSTATE_START = 0x03, // prikaz byl prave vlozen
    UNIMGR_CMDSTATE_PARAM = 0x04, // prijali jsme 1B parametru
    UNIMGR_CMDSTATE_PARAMOK = 0x05, // vsechny parametry byly vlozeny, GO!
    UNIMGR_CMDSTATE_WORK = 0x06 // pracovni cyklus (nacteni dalsi polozky adresare :-)
} en_UNIMGR_CMDSTATE;


typedef enum en_UNIMGR_ASCII_CNV {
    UNIMGR_ASCII_CNV_OFF = 0,
    UNIMGR_ASCII_CNV_ON = 1
} en_UNIMGR_ASCII_CNV;


typedef enum en_UNIMGR_STS {
    UNIMGR_STS_OK = 0,
    UNIMGR_STS_ERROR = 1
} en_UNIMGR_STS;


typedef enum en_READDIR_MODE {
    READDIR_MODE_NORMAL = 0,
    READDIR_MODE_FILELIST,
} en_READDIR_MODE;

#define PARAM_BUFFER_SIZE 255
//#define FILE_BUFFER_SIZE	255
#define FILE_BUFFER_SIZE 55 // FILINFO 23+_MAX_LFN=55, FILELIST 32+20=52

/* Doplneni access mode k prikaziu cmdOPEN */
#define FA_UNIMGR_ASCII_CNV 0x20


/*
 * Výpis adresáře a FILINFO firmwaru rev.60 (FatFS R0.09)
 */

/**
 * @brief Otevřený adresář pro READDIR a FILELIST.
 *
 * Invariant: names == NULL <=> adresář není otevřený; pak je dirpath NULL.
 * Vlastnictví: dirpath (baseui_tools_mem), names (g_strfreev()) a sfn_ctx
 * patří struktuře, uvolní je repo_dir_close().
 */
typedef struct st_UC1_REV60_DIR {
    char *dirpath;  /**< Cesta adresáře relativně ke kořeni SD (začíná '/'). */
    char **names;   /**< Jména položek v pořadí výpisu (unicard_hostfs_dir_names()), načtená při otevření. */
    unsigned next;  /**< Index dalšího jména v names. */
    int position;   /**< Pořadí čtené položky; 0 = ještě nic (v podadresáři se vydá syntetická ".."). */

    /* Kolizní kontext pro FatFS ~N číslování 8.3 aliasů (offset 9).
     * Buduje se inkrementálně v pořadí iterace readdir; init v
     * repo_dir_open, clear v repo_dir_close. */
    st_UNICARD_SFN_CTX sfn_ctx;
} st_UC1_REV60_DIR;


/** @brief Varianta FatFs firmwaru rev.60 pro jména 8.3 (offset 9 FILINFO). */
#define UC1_REV60_SFN_STYLE UNICARD_SFN_STYLE_R009



typedef struct st_UNIMGR {
    uint8_t cmd; // posledni aktivni prikaz
    en_UNIMGR_CMDSTATE cmd_phase; // faze vykonavani prikazu
    en_UNIMGR_ASCII_CNV cnv_cmd; // budeme provadet SharpASCII konverzi?

    FRESULT ff_res; // navratovy kod z posledni FatFS operace

    uint8_t sts_pos; // pozice ukazatele cteni statusu
    en_UNIMGR_STS sts_err; // pokud je true, tak budeme ve statusu reportovat ERROR

    uint8_t *buf; // ukazatel I/O bufferu pro parametry a vystup z prikazu
    uint8_t buf_count; // pocet zbyvajicich bajtu
    uint8_t buf_byte[PARAM_BUFFER_SIZE];
    const char *param_format; // odkaz na retezec s popisem vstupnich parametru 'B' - byte, 'S' - string (ukoncen znakem mensim jak 0x20)

    uint8_t *filebuf; // ukazatel I/O bufferu pro OPEN, READDIR a FILELIST
    uint8_t filebuf_count; // pocet zbyvajicich bajtu
    uint8_t filebuf_byte[FILE_BUFFER_SIZE];

    st_UNICARD_FILE file; // filehandle pro praci se souborem (OPEN)
    uint8_t file_mode; // tady si ukladame rezim v jakem je soubor otevren

    st_UC1_REV60_DIR dir; // dirhandle pro READDIR a FILELIST
    en_READDIR_MODE readdir_mode;
} st_UNIMGR;

static st_UNIMGR g_unimgr;


/* InputParams
 *
 *
 * V g_param_format ocekava strukturu parametru:
 *	B - bajt
 *	S - string (ukoncen znakem mensim jak 0x20)
 *
 * Vraci pocet parametru, ktere zbyva nacist, nebo -1 pri preteceni bufferu. 
 */
static int8_t unimgr_input_params ( en_UNIMGR_CMDSTATE phase, uint8_t data ) {

    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_PARAMRQ;

    if ( phase == UNIMGR_CMDSTATE_START ) {
        g_unimgr.sts_err = UNIMGR_STS_OK;
        g_unimgr.buf = &g_unimgr.buf_byte[0];
        g_unimgr.buf_count = PARAM_BUFFER_SIZE;
        uint8_t i;
        for ( i = 0; i < strlen ( g_unimgr.param_format ); i++ ) {
            if ( 'S' == g_unimgr.param_format[i] ) {
                g_unimgr.buf_count--; // pro kazdy vstupni retezec musime udelat misto pro terminator (0x00)
            };
        };
    } else {
        if ( 'B' == g_unimgr.param_format[0] ) {
            //DBGPRINTF ( DBGINF, "InputParams ( BYTE ) - 0x%02lx\n", inputByte );
            g_unimgr.buf[0] = data;
            g_unimgr.buf++;
            g_unimgr.buf_count--;
            g_unimgr.param_format++;
        } else {
            if ( g_unimgr.cnv_cmd ) data = sharpmz_cnv_to ( data );

            if ( data >= 0x20 ) {
                g_unimgr.buf[0] = data;
                g_unimgr.buf_count--;
            } else {
                g_unimgr.buf[0] = '\x00';
                g_unimgr.param_format++;
            };
            g_unimgr.buf++;
        };
    };

    if ( !g_unimgr.buf_count ) {
        // TODO: unicard err code: BUFFER_SIZE_EXCEEDED
        return ( -1 );
    };
    return ( strlen ( g_unimgr.param_format ) );
}



static void repo_dir_init ( st_UC1_REV60_DIR *dir ) {
    dir->names = NULL;
    dir->next = 0;
    dir->dirpath = NULL;
    dir->sfn_ctx.assigned = NULL;  /* bezpečný clear před prvním open */
}


static FRESULT repo_dir_close ( st_UC1_REV60_DIR *dir ) {
    if ( dir->names != NULL ) {
        g_strfreev ( dir->names );
        dir->names = NULL;
        baseui_tools_mem_free ( dir->dirpath );
        dir->dirpath = NULL;
    };
    unicard_sfn_ctx_clear ( &dir->sfn_ctx );
    return FR_OK;
}


/** @brief Další jméno otevřeného adresáře; NULL = konec výpisu. */
static const char *repo_dir_next_name ( st_UC1_REV60_DIR *dir ) {
    const char *name = dir->names[dir->next];
    if ( name != NULL ) dir->next++;
    return name;
}


static FRESULT repo_dir_open ( st_UC1_REV60_DIR *dir, char *dirpath ) {

    if ( dir->names != NULL ) repo_dir_close ( dir );

    char *naked_dirpath = NULL;
    char *full_dirpath = unicard_jail_resolve_with_naked ( dirpath, &naked_dirpath );
    if ( !full_dirpath ) return FR_NO_PATH; /* jail escape */

    char *full_dirpath_locale = baseui_tools_file_name_locale_from_utf8 ( full_dirpath );

    if ( !g_file_test ( full_dirpath, G_FILE_TEST_IS_DIR ) ) {
        fprintf ( stderr, "%s():%d - This is not DIR '%s'\n", __func__, __LINE__, full_dirpath_locale );
        baseui_tools_mem_free ( full_dirpath );
        baseui_tools_mem_free ( full_dirpath_locale );
        baseui_tools_mem_free ( naked_dirpath );
        return FR_NO_PATH;
    };

    GError* err = NULL;
    dir->names = unicard_hostfs_dir_names ( full_dirpath, &err );
    dir->next = 0;

    if ( err != NULL ) {
        fprintf ( stderr, "%s():%d - Error: %s\n", __func__, __LINE__, err->message );
        g_error_free ( err );
        baseui_tools_mem_free ( full_dirpath );
        baseui_tools_mem_free ( full_dirpath_locale );
        baseui_tools_mem_free ( naked_dirpath );
        return FR_DISK_ERR;
    };

    dir->dirpath = naked_dirpath;
    dir->position = 0;

    baseui_tools_mem_free ( full_dirpath );
    baseui_tools_mem_free ( full_dirpath_locale );

    /* Kolizní kontext pro ~N SFN aliasy - čistý start pro tento listing.
     * Buduje se inkrementálně v read_filinfo v pořadí iterace. */
    unicard_sfn_ctx_init ( &dir->sfn_ctx );

    return FR_OK;
}


static FRESULT repo_dir_read_filelist ( st_UC1_REV60_DIR *dir, char *buff, int buff_size ) {

    if ( dir->names == NULL ) return FR_DISK_ERR;

    /* Synteticky pridana ".." polozka jako prvni radek non-root listu.
     *
     * Na realne unicard (FatFS) f_readdir vraci ".." automaticky.
     * Host filesystem (unicard_hostfs_dir_names) tuto polozku NEvraci -
     * kompenzujeme synteticky. Manager V2.4 ocekava ".." prislou od FW,
     * bez ni nema Back. */
    if ( ( dir->position == 0 ) &&
         ( !( ( dir->dirpath[0] == 0x00 ) || ( 0 == strcmp ( dir->dirpath, "/" ) ) ) ) ) {
        dir->position = 1;
        snprintf ( buff, buff_size, "../%c0%c", 0x0d, 0x0d );
        return FR_OK;
    };

    const gchar *filename;
    int length;

    do {
        filename = repo_dir_next_name ( dir );

        if ( filename == NULL ) {
            buff[0] = 0x00;
            return FR_OK;
        };

        length = strlen ( filename );

        if ( length >= _MAX_LFN ) {
            fprintf ( stderr, "%s():%d - Filename is too long '%s'\n", __func__, __LINE__, filename );
            continue;
        };

        break;
    } while ( 1 );

    dir->position++;

    gchar *filepath = g_build_filename ( unicard_get_sd_root_dirpath ( ), dir->dirpath, filename, NULL );

    if ( g_file_test ( filepath, G_FILE_TEST_IS_DIR ) ) {
        snprintf ( buff, buff_size, "%s/%c0%c", filename, 0x0d, 0x0d );
    } else {
        GStatBuf statbuf;
        g_stat ( filepath, &statbuf );
        snprintf ( buff, buff_size, "%s%c%d%c", filename, 0x0d, (uint32_t) statbuf.st_size, 0x0d );
    };

    g_free ( filepath );
    return FR_OK;
}


/**
 * @brief Naplní FILINFO pole na offsetu 23 (a délku na offsetu 22).
 *
 * FatFS R0.09: off 23 = `lfname` (LFN). Plněno JEN když má soubor LFN
 * directory entry (@p has_lfn = NS_LFN: lossy / smíšená velikost /
 * non-ASCII); pro čistě 8.3 jména prázdné, lfn_strlen = 0.
 *
 * @param finfo    cílová struktura (lfname/lfn_strlen)
 * @param name     jméno (UTF-8), zdroj
 * @param has_lfn  zda jméno potřebuje LFN entry (NS_LFN)
 */
static void repo_fill_lfname ( st_UNICARD_FILINFO *finfo, const char *name, gboolean has_lfn ) {
    if ( has_lfn ) {
        size_t len = strlen ( name );
        size_t lfn_copy = len < ( _MAX_LFN - 1 ) ? len : ( _MAX_LFN - 1 );
        memcpy ( finfo->lfname, name, lfn_copy );
        finfo->lfname[lfn_copy] = '\0';
        finfo->lfn_strlen = (uint8_t) lfn_copy;
    } else {
        finfo->lfname[0] = '\0';
        finfo->lfn_strlen = 0;
    }
}


/**
 * @brief Načtení další položky adresáře jako binární FILINFO.
 *
 * Soubory s délkou jména >= _MAX_LFN se přeskočí. V podadresáři je první
 * položkou syntetická ".." (manager V2.4 ji čeká od firmwaru).
 *
 * @param[out] finfo naplněno, pokud *eof == 0
 * @param[out] eof   1 pokud žádná další položka, 0 jinak
 * @retval FR_OK
 * @retval FR_DISK_ERR adresář není otevřený
 */
static FRESULT repo_dir_read_filinfo ( st_UC1_REV60_DIR *dir, st_UNICARD_FILINFO *finfo, int *eof ) {
    if ( !dir || !finfo || !eof ) return FR_INVALID_PARAMETER;
    *eof = 0;
    memset ( finfo, 0, sizeof ( *finfo ) );

    if ( dir->names == NULL ) return FR_DISK_ERR;

    const gchar *filename;
    int length;

    /* Manager V2.4 očekává ".." jako první položku v podadresáři -
     * reálný FW ji posílá. Host adresář ".." nemá, proto ji syntetizujeme. */
    int is_root = ( dir->dirpath[0] == 0x00 ) || ( 0 == strcmp ( dir->dirpath, "/" ) );
    if ( ( dir->position == 0 ) && !is_root ) {
        dir->position++;
        finfo->fsize = 0;
        finfo->fattrib = UNICARD_AM_DIR;
        strcpy ( finfo->fname, ".." );      /* offset 9 = ".." */
        repo_fill_lfname ( finfo, "..", FALSE );  /* L prázdné */
        return FR_OK;
    }

    /* Skip příliš dlouhých LFN. */
    do {
        filename = repo_dir_next_name ( dir );
        if ( filename == NULL ) {
            *eof = 1;
            return FR_OK;
        };
        length = strlen ( filename );
        if ( length >= _MAX_LFN ) {
            fprintf ( stderr, "%s():%d - Filename too long, skip '%s'\n", __func__, __LINE__, filename );
            continue;
        };
        break;
    } while ( 1 );

    dir->position++;

    char *full = g_build_filename ( unicard_get_sd_root_dirpath ( ), dir->dirpath, filename, NULL );

    GStatBuf statbuf;
    int stat_ok = ( g_stat ( full, &statbuf ) == 0 );

    finfo->fsize = stat_ok ? (uint32_t) statbuf.st_size : 0;
    if ( stat_ok ) {
        unicard_hostfs_time_to_fat ( statbuf.st_mtime, &finfo->fdate, &finfo->ftime );
    };
    finfo->fattrib = g_file_test ( full, G_FILE_TEST_IS_DIR ) ? UNICARD_AM_DIR : 0;

    /* fname (offset 9) = 8.3 alias; L/LEN (offset 23/22) jen když má LFN. */
    gboolean has_lfn = FALSE;
    unicard_sfn_make ( filename, UC1_REV60_SFN_STYLE, &dir->sfn_ctx, finfo->fname, &has_lfn );
    repo_fill_lfname ( finfo, filename, has_lfn );

    g_free ( full );
    return FR_OK;
}


static int repo_dir_is_open ( st_UC1_REV60_DIR *dir ) {
    if ( dir->names == NULL ) return EXIT_FAILURE;
    return EXIT_SUCCESS;
}


/**
 * @brief FILINFO o cestě (soubor nebo adresář) pro cmdSTAT.
 *
 * Cesta je relativní ke kořeni SD a prochází vězením. 8.3 alias je
 * konzistentní s výpisem téhož adresáře (stejné ~N číslo).
 *
 * @retval FR_OK       úspěch
 * @retval FR_NO_FILE  cesta neexistuje nebo opouští kořen SD
 * @retval FR_DISK_ERR g_stat selhal
 */
static FRESULT repo_stat ( const char *path, st_UNICARD_FILINFO *finfo ) {
    if ( !finfo ) return FR_INVALID_PARAMETER;
    memset ( finfo, 0, sizeof ( *finfo ) );

    char *naked_path = NULL;
    char *full_path = unicard_jail_resolve_with_naked ( path, &naked_path );
    if ( !full_path ) return FR_NO_FILE; /* jail escape */

    if ( !g_file_test ( full_path, G_FILE_TEST_EXISTS ) ) {
        baseui_tools_mem_free ( naked_path );
        baseui_tools_mem_free ( full_path );
        return FR_NO_FILE;
    };

    GStatBuf statbuf;
    if ( g_stat ( full_path, &statbuf ) != 0 ) {
        baseui_tools_mem_free ( naked_path );
        baseui_tools_mem_free ( full_path );
        return FR_DISK_ERR;
    };

    finfo->fsize = (uint32_t) statbuf.st_size;
    unicard_hostfs_time_to_fat ( statbuf.st_mtime, &finfo->fdate, &finfo->ftime );
    finfo->fattrib = g_file_test ( full_path, G_FILE_TEST_IS_DIR ) ? UNICARD_AM_DIR : 0;

    /* Basename pro fname (8.3 alias) a lfname. */
    char *basename = g_path_get_basename ( naked_path );

    /* fname (offset 9) = FatFS 8.3 alias konzistentní s cmdREADDIR téhož
     * adresáře. Projde parent dir kvůli správnému ~N koliznímu číslu;
     * vrací i has_lfn pro plnění pole LFN (offset 23/22). */
    char *parent_full = g_path_get_dirname ( full_path );
    gboolean has_lfn = FALSE;
    unicard_hostfs_sfn_in_dir ( parent_full, basename, UC1_REV60_SFN_STYLE, finfo->fname, &has_lfn );
    g_free ( parent_full );

    /* L/LEN (offset 23/22): jen když má jméno LFN. */
    repo_fill_lfname ( finfo, basename, has_lfn );

    g_free ( basename );
    baseui_tools_mem_free ( naked_path );
    baseui_tools_mem_free ( full_path );
    return FR_OK;
}


static void do_cmdCLOSE ( void ) {
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
    unicard_file_close ( &g_unimgr.file );
    repo_dir_close ( &g_unimgr.dir );
    g_unimgr.sts_err = UNIMGR_STS_OK;
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
}


/**
 * Serializace 32-bit DWORD do bufferu little-endian.
 *
 * Použito pro výstup cmdTELL, cmdSIZE, cmdGETFREE.
 */
static void unimgr_serialize_dword_le ( uint8_t *dst, uint32_t value ) {
    dst[0] = (uint8_t) ( value & 0xff );
    dst[1] = (uint8_t) ( ( value >> 8 ) & 0xff );
    dst[2] = (uint8_t) ( ( value >> 16 ) & 0xff );
    dst[3] = (uint8_t) ( ( value >> 24 ) & 0xff );
}


/**
 * cmdTELL - vrátí pozici ukazatele v otevřeném souboru.
 *
 * Pokud není otevřený soubor, vrací 0 a nastaví ERROR.
 * Výstup: 4B DWORD LE.
 */
static void do_cmdTELL ( void ) {
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;

    if ( EXIT_SUCCESS != unicard_file_is_open ( &g_unimgr.file ) ) {
        return; /* sts_err zůstává ERROR */
    };

    uint32_t pos = unicard_file_tell ( &g_unimgr.file );
    unimgr_serialize_dword_le ( g_unimgr.buf_byte, pos );
    g_unimgr.buf = g_unimgr.buf_byte;
    g_unimgr.buf_count = 4;
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DOUTRQ;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdSIZE - vrátí velikost otevřeného souboru.
 *
 * Pokud není otevřený soubor, vrací 0 a nastaví ERROR.
 * Výstup: 4B DWORD LE.
 */
static void do_cmdSIZE ( void ) {
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;

    if ( EXIT_SUCCESS != unicard_file_is_open ( &g_unimgr.file ) ) {
        return;
    };

    uint32_t sz = unicard_file_size ( &g_unimgr.file );
    unimgr_serialize_dword_le ( g_unimgr.buf_byte, sz );
    g_unimgr.buf = g_unimgr.buf_byte;
    g_unimgr.buf_count = 4;
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DOUTRQ;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdGETFREE - vrátí informace o volném prostoru SD root.
 *
 * Výstup: 8B = 2× DWORD LE (total_sect, free_sect).
 */
static void do_cmdGETFREE ( void ) {
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;

    uint32_t total_sect = 0, free_sect = 0;
    g_unimgr.ff_res = unicard_get_volume_info ( &total_sect, &free_sect );
    if ( FR_OK != g_unimgr.ff_res ) return;

    unimgr_serialize_dword_le ( &g_unimgr.buf_byte[0], total_sect );
    unimgr_serialize_dword_le ( &g_unimgr.buf_byte[4], free_sect );
    g_unimgr.buf = g_unimgr.buf_byte;
    g_unimgr.buf_count = 8;
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DOUTRQ;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdSYNC - flush otevřeného souboru.
 *
 * Pokud není otevřený soubor pro zápis, ERROR.
 */
static void do_cmdSYNC ( void ) {
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
    if ( EXIT_SUCCESS != unicard_file_is_open ( &g_unimgr.file ) ) return;
    g_unimgr.ff_res = unicard_file_sync ( &g_unimgr.file );
    if ( FR_OK != g_unimgr.ff_res ) return;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdTRUNC - zkrátí otevřený soubor na aktuální pozici.
 *
 * Pokud není otevřený soubor, ERROR. Mód musí dovolovat write
 * (FA_WRITE bit), jinak ftruncate selže s FR_DISK_ERR.
 */
static void do_cmdTRUNC ( void ) {
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
    if ( EXIT_SUCCESS != unicard_file_is_open ( &g_unimgr.file ) ) return;
    g_unimgr.ff_res = unicard_file_truncate ( &g_unimgr.file );
    if ( FR_OK != g_unimgr.ff_res ) return;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdCHMOD - změna FAT atributů (no-op v emulátoru).
 *
 * Vstup: BBS = attr (1B) + mask (1B) + path (string).
 *
 * Hostitelský FS neumí uchovat FAT atributy 1:1. Implementace
 * validuje vstup a vrací FR_OK. Atributy se zpětně přečtené přes
 * cmdSTAT zobrazí jako 0 (resp. AM_DIR pro adresář).
 */
static void do_cmdCHMOD ( en_UNIMGR_CMDSTATE cmd_phase ) {
    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "BBS";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    };
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;

    uint8_t attr = g_unimgr.buf_byte[0];
    uint8_t mask = g_unimgr.buf_byte[1];
    char *path = (char*) &g_unimgr.buf_byte[2];

    g_unimgr.ff_res = unicard_chmod ( path, attr, mask );
    if ( FR_OK != g_unimgr.ff_res ) return;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdUTIME - nastavení časové značky souboru.
 *
 * Vstup: BBBBBBS = D, M, Y-1980, H, M, S (6× B) + path (string).
 */
static void do_cmdUTIME ( en_UNIMGR_CMDSTATE cmd_phase ) {
    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "BBBBBBS";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    };
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;

    uint8_t fat_dt[6];
    memcpy ( fat_dt, g_unimgr.buf_byte, 6 );
    char *path = (char*) &g_unimgr.buf_byte[6];

    g_unimgr.ff_res = unicard_utime ( path, fat_dt );
    if ( FR_OK != g_unimgr.ff_res ) return;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/* ------------------------------------------------------------------------
 * Hodiny karty (hal.c: rtc_getdatetime, rtc_setdatetime, rtc_setdate, rtc_settime)
 * ------------------------------------------------------------------------ */

/**
 * @brief Posun hodin karty proti hodinám hostitele v sekundách, modulo 2^32.
 *
 * Nastavují ho RTCSETD a RTCSETT. Odchylka: skutečná karta má čítač RTC
 * zálohovaný baterií; emulátor drží posun jen za běhu programu (přežije reset
 * i odpojení karty, ne restart emulátoru).
 */
static uint32_t s_rtc_offset_s;

/** @brief Dny před začátkem měsíce v nepřestupném roce (hal.c DaysToMonth). */
static const uint32_t s_days_to_month[13] = {
    0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365
};


/**
 * @brief Převede datum a čas na čítač RTC: sekundy od 1. 1. 1980 (hal.c rtc_setdatetime).
 *
 * Hodnoty mimo rozsah se jako ve firmwaru jen sečtou (31. 2. = 3. 3. nebo 2. 3.,
 * 25 hodin = 1 hodina dalšího dne), počítá se modulo 2^32.
 * @param rtc Datum a čas, rok od 1980.
 * @return Hodnota čítače.
 * @pre rtc->month je 1 až 13.
 */
static uint32_t rtc_to_counter ( const st_UNICARD_RTC *rtc ) {
    const uint32_t year = rtc->year;
    uint32_t day = 365u * ( year - 1980u ) + s_days_to_month[rtc->month - 1] + ( (uint32_t) rtc->day - 1u );
    day += ( year - 1977u ) / 4u;
    if ( ( rtc->month > 2 ) && ( ( year % 4u ) == 0 ) ) day++;
    return rtc->sec + 60u * rtc->min + 3600u * ( rtc->hour + 24u * day );
}


/**
 * @brief Převede čítač RTC na datum a čas (hal.c rtc_getdatetime).
 *
 * Přestupný je každý čtvrtý rok (i 2100), jako ve firmwaru.
 * @param counter Sekundy od 1. 1. 1980.
 * @param rtc Výstup.
 */
static void rtc_from_counter ( uint32_t counter, st_UNICARD_RTC *rtc ) {
    const uint32_t days = counter / 86400u;
    const uint32_t secs = counter % 86400u;
    rtc->hour = (uint8_t) ( secs / 3600u );
    rtc->min = (uint8_t) ( ( secs / 60u ) % 60u );
    rtc->sec = (uint8_t) ( secs % 60u );

    /* Čtyřletí začíná přestupným rokem (1980): 366 + 3 * 365 dnů. */
    uint32_t in_cycle = days % 1461u;
    uint32_t year = 1980u + 4u * ( days / 1461u );
    if ( in_cycle >= 366u ) {
        year += 1u + ( in_cycle - 366u ) / 365u;
        in_cycle = ( in_cycle - 366u ) % 365u;
    };
    const uint32_t leap = ( ( year % 4u ) == 0 ) ? 1u : 0u;
    uint32_t month = 12;
    while ( in_cycle < s_days_to_month[month - 1] + ( ( month > 2 ) ? leap : 0u ) ) month--;
    rtc->year = (uint16_t) year;
    rtc->month = (uint8_t) month;
    rtc->day = (uint8_t) ( in_cycle - s_days_to_month[month - 1] - ( ( month > 2 ) ? leap : 0u ) + 1u );
}


/**
 * @brief Datum a čas karty: hodiny hostitele (při záznamu a přehrání vstupů
 *        emulovaný čas) posunuté o s_rtc_offset_s.
 * @param rtc Výstup.
 */
static void rtc_now ( st_UNICARD_RTC *rtc ) {
    unicard_read_rtc ( rtc );
    if ( s_rtc_offset_s != 0 ) rtc_from_counter ( rtc_to_counter ( rtc ) + s_rtc_offset_s, rtc );
}


/**
 * @brief cmdRTCSETD a cmdRTCSETT - nastavení data nebo času karty (do_cmdRTCSET).
 *
 * Vstup: 3 B = D, M, Y-1980 (RTCSETD) nebo H, M, S (RTCSETT). Druhá polovina
 * údaje (čas, resp. datum) zůstává. Hodnoty se nekontrolují a příkaz vždy
 * skončí bez chyby. Nastavení mění jen posun s_rtc_offset_s, hodiny hostitele
 * zůstávají.
 *
 * Odchylka: měsíc 0 nebo větší než 13 čte firmware mimo tabulku (výsledek není
 * daný); emulátor v tom případě hodiny nezmění.
 * @param cmd_phase UNIMGR_CMDSTATE_START nebo UNIMGR_CMDSTATE_PARAMOK.
 */
static void do_cmdRTCSET ( en_UNIMGR_CMDSTATE cmd_phase ) {
    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "BBB";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    };
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;

    const uint8_t *p = g_unimgr.buf_byte;
    /* Jedno čtení hodin hostitele: přelom sekundy nesmí posun změnit. */
    st_UNICARD_RTC host;
    unicard_read_rtc ( &host );
    const uint32_t host_counter = rtc_to_counter ( &host );
    st_UNICARD_RTC rtc;
    rtc_from_counter ( host_counter + s_rtc_offset_s, &rtc );
    if ( g_unimgr.cmd == cmdRTCSETD ) {
        rtc.day = p[0];
        rtc.month = p[1];
        rtc.year = (uint16_t) ( 1980 + p[2] );
    } else {
        rtc.hour = p[0];
        rtc.min = p[1];
        rtc.sec = p[2];
    };
    if ( ( rtc.month >= 1 ) && ( rtc.month <= 13 ) ) s_rtc_offset_s = rtc_to_counter ( &rtc ) - host_counter;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


uint32_t uc1_rev60_repo_rtc_offset ( void ) {
    return s_rtc_offset_s;
}


void uc1_rev60_repo_set_rtc_offset ( uint32_t offset_s ) {
    s_rtc_offset_s = offset_s;
}


/**
 * cmdMKDIR - vytvoří adresář.
 *
 * Vstup: string - cesta.
 */
static void do_cmdMKDIR ( en_UNIMGR_CMDSTATE cmd_phase ) {
    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "S";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    };
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
    g_unimgr.ff_res = unicard_mkdir ( (char*) g_unimgr.buf_byte );
    if ( FR_OK != g_unimgr.ff_res ) return;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdUNLINK - smaže soubor nebo prázdný adresář.
 *
 * Vstup: string - cesta.
 */
static void do_cmdUNLINK ( en_UNIMGR_CMDSTATE cmd_phase ) {
    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "S";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    };
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
    g_unimgr.ff_res = unicard_unlink ( (char*) g_unimgr.buf_byte );
    if ( FR_OK != g_unimgr.ff_res ) return;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdRENAME - přejmenuje soubor nebo adresář.
 *
 * Vstup: SS = old_path + 0x00 + new_path. Parser nativně podporuje
 * "SS" - druhý string začíná v bufferu na strlen(old_path)+1.
 */
static void do_cmdRENAME ( en_UNIMGR_CMDSTATE cmd_phase ) {
    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "SS";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    };
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;

    char *old_path = (char*) g_unimgr.buf_byte;
    char *new_path = old_path + strlen ( old_path ) + 1;

    g_unimgr.ff_res = unicard_rename ( old_path, new_path );
    if ( FR_OK != g_unimgr.ff_res ) return;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdSEEK - posune pozici v otevřeném souboru.
 *
 * Vstup: 5B = mode (1B) + offset (4B DWORD LE).
 *
 * Pokud není otevřený soubor, nastaví ERROR.
 */
static void do_cmdSEEK ( en_UNIMGR_CMDSTATE cmd_phase ) {

    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "BBBBB";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    };

    /* PARAMOK - 5 bajtů v buf_byte: [mode][offset_lo..offset_hi] */
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;

    if ( EXIT_SUCCESS != unicard_file_is_open ( &g_unimgr.file ) ) {
        return;
    };

    uint8_t mode = g_unimgr.buf_byte[0];
    uint32_t offset = (uint32_t) g_unimgr.buf_byte[1]
                    | ( (uint32_t) g_unimgr.buf_byte[2] << 8 )
                    | ( (uint32_t) g_unimgr.buf_byte[3] << 16 )
                    | ( (uint32_t) g_unimgr.buf_byte[4] << 24 );

    g_unimgr.ff_res = unicard_file_seek ( &g_unimgr.file, mode, offset );
    if ( FR_OK != g_unimgr.ff_res ) return;

    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/**
 * cmdSTAT - vrátí FILINFO o souboru/adresáři.
 *
 * Vstup: string - cesta.
 * Výstup: 23 + _MAX_LFN bytů (binární FILINFO).
 */
static void do_cmdSTAT ( en_UNIMGR_CMDSTATE cmd_phase ) {

    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "S";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    };

    /* zpracování PARAMOK */
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;

    st_UNICARD_FILINFO finfo;
    g_unimgr.ff_res = repo_stat ( (char*) g_unimgr.buf_byte, &finfo );
    if ( FR_OK != g_unimgr.ff_res ) return;

    /* Serializace do buf_byte: 23 + _MAX_LFN bytů.
     *   0-3: fsize (LE), 4-5: fdate (LE), 6-7: ftime (LE), 8: fattrib,
     *   9-21: fname[13], 22: lfn_strlen, 23..22+_MAX_LFN: lfname */
    uint8_t *p = g_unimgr.buf_byte;
    unimgr_serialize_dword_le ( p, finfo.fsize ); p += 4;
    *p++ = (uint8_t) ( finfo.fdate & 0xff );
    *p++ = (uint8_t) ( ( finfo.fdate >> 8 ) & 0xff );
    *p++ = (uint8_t) ( finfo.ftime & 0xff );
    *p++ = (uint8_t) ( ( finfo.ftime >> 8 ) & 0xff );
    *p++ = finfo.fattrib;
    memcpy ( p, finfo.fname, 13 ); p += 13;
    *p++ = finfo.lfn_strlen;
    memcpy ( p, finfo.lfname, _MAX_LFN );

    g_unimgr.buf = g_unimgr.buf_byte;
    g_unimgr.buf_count = 23 + _MAX_LFN;
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DOUTRQ;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


static void do_cmdRESET ( void ) {
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
    g_unimgr.cnv_cmd = UNIMGR_ASCII_CNV_OFF;
    unicard_file_close ( &g_unimgr.file );
    repo_dir_close ( &g_unimgr.dir );
    unicard_chdir ( "/" );
    g_unimgr.ff_res = FR_OK;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/* do_cmdCHDIR()
 *
 * Provede zmenu CWD.
 */
static void do_cmdCHDIR ( en_UNIMGR_CMDSTATE cmd_phase ) {

    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "S";
        unimgr_input_params ( cmd_phase, 0 );
    } else {
        // zpracovani prikazu
        g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
        g_unimgr.ff_res = unicard_chdir ( (char*) g_unimgr.buf_byte );
        if ( FR_OK != g_unimgr.ff_res ) return;
        g_unimgr.sts_err = UNIMGR_STS_OK;
    };
}


static void do_cmdREADDIR ( en_UNIMGR_CMDSTATE cmd_phase ) {

    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        do_cmdCLOSE ( ); // Zavreme soubor, pokud byl otevreny
        g_unimgr.param_format = "S";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    } else if ( UNIMGR_CMDSTATE_PARAMOK == cmd_phase ) {
        g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
        g_unimgr.ff_res = repo_dir_open ( &g_unimgr.dir, (char*) g_unimgr.buf_byte );
        if ( FR_OK != g_unimgr.ff_res ) return;
    };

    // nacteni polozky adresare

    if ( READDIR_MODE_FILELIST == g_unimgr.readdir_mode ) {
        g_unimgr.cmd = cmdFILELIST;
        g_unimgr.ff_res = repo_dir_read_filelist ( &g_unimgr.dir, (char*) g_unimgr.filebuf_byte, sizeof ( g_unimgr.filebuf_byte ) );
        g_unimgr.filebuf_count = strlen ( (char*) g_unimgr.filebuf_byte );
        g_unimgr.filebuf = g_unimgr.filebuf_byte;
        if ( g_unimgr.filebuf_count == 0 ) {
            /* Konec adresáře pro filelist - zavřít aby nezůstal READDIR_DATA bit. */
            repo_dir_close ( &g_unimgr.dir );
        };
    } else {
        /* READDIR_MODE_NORMAL - binární FILINFO output. */
        g_unimgr.cmd = cmdREADDIR;
        st_UNICARD_FILINFO finfo;
        int eof = 0;
        g_unimgr.ff_res = repo_dir_read_filinfo ( &g_unimgr.dir, &finfo, &eof );
        if ( FR_OK != g_unimgr.ff_res ) {
            g_unimgr.sts_err = UNIMGR_STS_ERROR;
            g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
            return;
        };
        if ( eof ) {
            /* Konec adresáře - zavřít, vyčistit filebuf. */
            repo_dir_close ( &g_unimgr.dir );
            g_unimgr.filebuf_count = 0;
            g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
            g_unimgr.sts_err = UNIMGR_STS_OK;
            return;
        };

        /* Serializace FILINFO do filebuf_byte (23 + _MAX_LFN bytů). */
        uint8_t *p = g_unimgr.filebuf_byte;
        p[0] = (uint8_t) ( finfo.fsize & 0xff );
        p[1] = (uint8_t) ( ( finfo.fsize >> 8 ) & 0xff );
        p[2] = (uint8_t) ( ( finfo.fsize >> 16 ) & 0xff );
        p[3] = (uint8_t) ( ( finfo.fsize >> 24 ) & 0xff );
        p[4] = (uint8_t) ( finfo.fdate & 0xff );
        p[5] = (uint8_t) ( ( finfo.fdate >> 8 ) & 0xff );
        p[6] = (uint8_t) ( finfo.ftime & 0xff );
        p[7] = (uint8_t) ( ( finfo.ftime >> 8 ) & 0xff );
        p[8] = finfo.fattrib;
        memcpy ( &p[9], finfo.fname, 13 );
        p[22] = finfo.lfn_strlen;
        memcpy ( &p[23], finfo.lfname, _MAX_LFN );

        g_unimgr.filebuf = g_unimgr.filebuf_byte;
        g_unimgr.filebuf_count = 23 + _MAX_LFN;
    };

    if ( g_unimgr.ff_res == FR_OK ) g_unimgr.sts_err = UNIMGR_STS_OK;
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
}


static void do_cmdOPEN ( en_UNIMGR_CMDSTATE cmd_phase ) {

    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        unicard_file_close ( &g_unimgr.file );
        repo_dir_close ( &g_unimgr.dir );
        g_unimgr.param_format = "BS";
        unimgr_input_params ( cmd_phase, 0 );
        return;
    };

    // zpracovani prikazu
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
    g_unimgr.buf = g_unimgr.buf_byte + 1;
    g_unimgr.file_mode = g_unimgr.buf_byte[0];
    g_unimgr.ff_res = unicard_file_open ( &g_unimgr.file, (char*) g_unimgr.buf, ( g_unimgr.file_mode & 0xdf ) );
    if ( FR_OK != g_unimgr.ff_res ) return;
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


/* do_cmdFDDMOUNT()
 *
 * Provede remount FDD a ulozi konfiguraci.
 */
static void do_cmdFDDMOUNT ( en_UNIMGR_CMDSTATE cmd_phase ) {

    if ( UNIMGR_CMDSTATE_START == cmd_phase ) {
        g_unimgr.param_format = "BS";
        unimgr_input_params ( cmd_phase, 0 );
    } else {
        uint8_t dev_id = g_unimgr.buf_byte[0];

        /* uc1 zná jen id 0-3 (FDD). uc3 přidává id 4-7 (RAMdisc, QDisc,
         * EMMdisc, SASIdisc), ale emulátor pro tyto typy zatím nemá
         * backend napojený přes Unicard cestu. Sentinel: id 0-3 mountuj
         * do FDC, id 4-7 ohlas warningem a tiše ignoruj. id > 7 je
         * protokolová chyba. */
        if ( dev_id <= 3 ) {
            unicard_fdc_mount ( dev_id, (char*) &g_unimgr.buf_byte[1] );
        } else if ( dev_id <= 7 ) {
            static const char *dev_name[8] = {
                NULL, NULL, NULL, NULL,
                "RAMdisc", "QDisc", "EMMdisc", "SASIdisc"
            };
            fprintf ( stderr,
                "WARNING: Unicard cmdMOUNT: device id %u (%s) ignored in emulation\n",
                dev_id, dev_name[dev_id] );
        } else {
            /* Neplatná jednotka: příkaz končí chybou (sts_err zůstává
             * ERROR z příjmu parametru) a automat přestane čekat
             * parametry. Dřív zůstala fáze PARAMRQ a další bajt na 51h
             * posunul param_format za konec řetězce formátu. */
            fprintf ( stderr,
                "WARNING: Unicard cmdMOUNT: invalid device id %u\n", dev_id );
            g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
            return;
        };

        g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
        g_unimgr.sts_err = UNIMGR_STS_OK;
    };
}

void uc1_rev60_repo_exit ( void ) {
    unicard_file_close ( &g_unimgr.file );
    repo_dir_close ( &g_unimgr.dir );
}


void uc1_rev60_repo_reset ( void ) {
    do_cmdRESET ( );
}


int uc1_rev60_repo_init ( void ) {
    unicard_file_init ( &g_unimgr.file );
    repo_dir_init ( &g_unimgr.dir );
    // cmdRESET
    g_unimgr.cmd = cmdRESET;
    g_unimgr.sts_pos = 0x00;
    g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
    g_unimgr.cnv_cmd = UNIMGR_ASCII_CNV_OFF;
    g_unimgr.sts_err = UNIMGR_STS_OK;
    if ( !UNICARD_TEST_IS_CONNECTED ) return EXIT_SUCCESS;
    g_unimgr.ff_res = unicard_chdir ( "/" );
    if ( g_unimgr.ff_res != FR_OK ) {
        g_unimgr.sts_err = UNIMGR_STS_ERROR;
        return EXIT_FAILURE;
    };
    return EXIT_SUCCESS;
}


static void unimgr_write_CMD ( uint8_t data ) {

    //printf ( "cmd: 0x%02x\n", data );

    if ( cmdSTSR == data ) {
        //DBGPRINTF ( DBGINF, "do_cmdSTSR: reset sts pointer\n" );
        return;
    };

    g_unimgr.cmd = data;
    g_unimgr.sts_err = UNIMGR_STS_ERROR;

    st_UNICARD_RTC rtc;

    switch ( g_unimgr.cmd ) {

        case cmdRESET:
            do_cmdRESET ( );
            break;

        case cmdASCII:
            g_unimgr.cnv_cmd = UNIMGR_ASCII_CNV_OFF;
            g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
            g_unimgr.sts_err = UNIMGR_STS_OK;
            break;

        case cmdSHASCII:
            //DBGPRINTF ( DBGINF, "do_cmdSHASCII: cnv/ON\n" );
            g_unimgr.cnv_cmd = UNIMGR_ASCII_CNV_ON;
            g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
            g_unimgr.sts_err = UNIMGR_STS_OK;
            break;

        case cmdSTORNO:
            //DBGPRINTF ( DBGINF, "do_cmdSTORNO\n" );
            g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
            g_unimgr.sts_err = UNIMGR_STS_OK;
            break;

        case cmdREV:
            g_unimgr.sts_err = UNIMGR_STS_OK;
            /* Stávající string konstanta (pointer do .rodata). */
            g_unimgr.buf = (uint8_t*) FIRMWARE_REVISION;
            g_unimgr.buf_count = strlen ( FIRMWARE_REVISION ) + 1; // + 0x0d
            g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DOUTRQ;
            break;

        case cmdREVD:
            g_unimgr.sts_err = UNIMGR_STS_OK;
            /* 4-byte LE = FIRMWARE_REVISION_DWORD (60). */
            g_unimgr.buf = ( uint8_t* ) & FIRMWARE_REVISION_DWORD;
            g_unimgr.buf_count = 4;
            g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DOUTRQ;
            break;

        case cmdFDDMOUNT:
            do_cmdFDDMOUNT ( UNIMGR_CMDSTATE_START );
            break;

        case cmdCHDIR:
            do_cmdCHDIR ( UNIMGR_CMDSTATE_START );
            break;

        case cmdGETCWD:
            /* unicard_get_cwd() vrací interní work_dir bez drive prefixu
             * (např. "/foo/bar"); firmware rev.60 vrací CWD také bez prefixu. */
            if ( EXIT_SUCCESS == unicard_get_cwd ( &g_unimgr.ff_res,
                                                   (char*) ( g_unimgr.buf_byte + 2 ),
                                                   sizeof ( g_unimgr.buf_byte ) - 2 ) ) {
                g_unimgr.buf = g_unimgr.buf_byte + 2;
                g_unimgr.buf_count = strlen ( (char*) g_unimgr.buf ) + 1;
                g_unimgr.sts_err = UNIMGR_STS_OK;
                g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DOUTRQ;
            } else {
                g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
            };
            break;

        case cmdFILELIST:
            g_unimgr.readdir_mode = READDIR_MODE_FILELIST;
            do_cmdREADDIR ( UNIMGR_CMDSTATE_START );
            break;

        case cmdREADDIR:
            g_unimgr.readdir_mode = READDIR_MODE_NORMAL;
            do_cmdREADDIR ( UNIMGR_CMDSTATE_START );
            break;

        case cmdNEXT:
            /* Force-skip aktuální položku, načíst další.
             * Předpoklad: dir je už otevřený z předchozího READDIR/FILELIST. */
            if ( EXIT_SUCCESS != repo_dir_is_open ( &g_unimgr.dir ) ) {
                g_unimgr.sts_err = UNIMGR_STS_ERROR;
                g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
                break;
            };
            do_cmdREADDIR ( UNIMGR_CMDSTATE_WORK );
            break;

        case cmdOPEN:
            do_cmdOPEN ( UNIMGR_CMDSTATE_START );
            break;

        case cmdCLOSE:
            do_cmdCLOSE ( );
            break;

        case cmdTELL:
            do_cmdTELL ( );
            break;

        case cmdSIZE:
            do_cmdSIZE ( );
            break;

        case cmdGETFREE:
            do_cmdGETFREE ( );
            break;

        case cmdSTAT:
            do_cmdSTAT ( UNIMGR_CMDSTATE_START );
            break;

        case cmdSEEK:
            do_cmdSEEK ( UNIMGR_CMDSTATE_START );
            break;

        case cmdMKDIR:
            do_cmdMKDIR ( UNIMGR_CMDSTATE_START );
            break;

        case cmdUNLINK:
            do_cmdUNLINK ( UNIMGR_CMDSTATE_START );
            break;

        case cmdRENAME:
            do_cmdRENAME ( UNIMGR_CMDSTATE_START );
            break;

        case cmdCHMOD:
            do_cmdCHMOD ( UNIMGR_CMDSTATE_START );
            break;

        case cmdUTIME:
            do_cmdUTIME ( UNIMGR_CMDSTATE_START );
            break;

        case cmdSYNC:
            do_cmdSYNC ( );
            break;

        case cmdTRUNC:
            do_cmdTRUNC ( );
            break;

        case cmdRTCSETD:
        case cmdRTCSETT:
            do_cmdRTCSET ( UNIMGR_CMDSTATE_START );
            break;

        case cmdRTCGETD:
        case cmdRTCGETT:

            rtc_now ( &rtc );
            if ( g_unimgr.cmd == cmdRTCGETD ) {
                g_unimgr.buf_byte[0] = rtc.day;
                g_unimgr.buf_byte[1] = rtc.month;
                g_unimgr.buf_byte[2] = rtc.year - 1980;
            } else {
                g_unimgr.buf_byte[0] = rtc.hour;
                g_unimgr.buf_byte[1] = rtc.min;
                g_unimgr.buf_byte[2] = rtc.sec;
            };
            g_unimgr.buf = g_unimgr.buf_byte;
            g_unimgr.buf_count = 3;
            g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DOUTRQ;
            g_unimgr.sts_err = UNIMGR_STS_OK;
            break;

        default:
            fprintf ( stderr, "%s():%d - Not implemented UNIMGR command 0x%02x!\n", __func__, __LINE__, g_unimgr.cmd );
    };
}


static void unimgr_write_param ( uint8_t data ) {

    int8_t params_left = unimgr_input_params ( UNIMGR_CMDSTATE_PARAM, data );

    if ( -1 == params_left ) {
        // preteceni bufferu
        g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
        return;
    }

    if ( 0 != params_left ) {
        // pokracujeme v prijimani dalsich parametru
        g_unimgr.sts_err = UNIMGR_STS_OK;
        return;
    };

    switch ( g_unimgr.cmd ) {

        case cmdCHDIR:
            do_cmdCHDIR ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdFILELIST:
        case cmdREADDIR:
            do_cmdREADDIR ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdOPEN:
            do_cmdOPEN ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdFDDMOUNT:
            do_cmdFDDMOUNT ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdSTAT:
            do_cmdSTAT ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdSEEK:
            do_cmdSEEK ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdRTCSETD:
        case cmdRTCSETT:
            do_cmdRTCSET ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdMKDIR:
            do_cmdMKDIR ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdUNLINK:
            do_cmdUNLINK ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdRENAME:
            do_cmdRENAME ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdCHMOD:
            do_cmdCHMOD ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        case cmdUTIME:
            do_cmdUTIME ( UNIMGR_CMDSTATE_PARAMOK );
            break;

        default:
            fprintf ( stderr, "%s():%d - Not implemented UNIMGR command 0x%02x!\n", __func__, __LINE__, g_unimgr.cmd );
    };
}


static void unimgr_write_DATA ( uint8_t data ) {
    g_unimgr.sts_err = UNIMGR_STS_ERROR;
    if ( UNIMGR_CMDSTATE_PARAMRQ == g_unimgr.cmd_phase ) {
        unimgr_write_param ( data );
        return;
    };

    /* cmdINTPUTC - putchar do otevřeného souboru pokud je v módu zápis. */
    if ( EXIT_SUCCESS != unicard_file_is_open ( &g_unimgr.file ) ) return;
    if ( !( g_unimgr.file_mode & FA_WRITE ) ) return;

    g_unimgr.cmd = cmdINTPUTC;
    uint32_t written = 0;
    g_unimgr.ff_res = unicard_file_write ( &g_unimgr.file, &data, 1, &written );
    if ( FR_OK != g_unimgr.ff_res ) return;
    if ( 1 != written ) {
        g_unimgr.ff_res = FR_DISK_ERR;
        return;
    };
    g_unimgr.sts_err = UNIMGR_STS_OK;
}


void uc1_rev60_repo_write_byte ( en_UNICARD_FW_ADDR addr, uint8_t data ) {

    /* po kazdem zapisu na kterykoliv unimgr port provedeme reset sts ukazatele */
    g_unimgr.sts_pos = 0;

    if ( addr == UNICARD_FW_ADDR_DATA ) {
        unimgr_write_DATA ( data );
    } else {
        unimgr_write_CMD ( data );
    };
}


/* OutputData
 *
 * Vystavi data z *MZFrepo.buf pro vystup. Pokud txt_data = 1, 
 * tak provede konverzi ASCII pokud je pozadovana a za daty prida 0x0d.
 */
static uint8_t unimgr_output_data ( int txt_data ) {
    uint8_t ret;

    g_unimgr.sts_err = UNIMGR_STS_OK;
    ret = g_unimgr.buf [0];
    if ( txt_data && ( ret == '\x00' ) ) {
        ret = '\x0d';
    };

    if ( ( g_unimgr.cnv_cmd == UNIMGR_ASCII_CNV_ON ) && ( txt_data == 1 ) ) {
        uint8_t cnv_val = sharpmz_cnv_to ( ret );
        ret = cnv_val;
    };
    g_unimgr.buf++;
    g_unimgr.buf_count--;
    if ( g_unimgr.buf_count ) {
        g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DOUTRQ;
    } else {
        g_unimgr.cmd_phase = UNIMGR_CMDSTATE_DONE;
    };

    return ret;
}


static inline uint8_t unimgr_output_data_txt ( void ) {
    return unimgr_output_data ( 1 );
}


static inline uint8_t unimgr_output_data_bin ( void ) {
    return unimgr_output_data ( 0 );
}


static uint8_t unimgr_read_DATA ( void ) {

    g_unimgr.sts_pos = 0x00;
    g_unimgr.sts_err = UNIMGR_STS_ERROR;

    uint8_t ret = 0x00;

    if ( UNIMGR_CMDSTATE_DOUTRQ == g_unimgr.cmd_phase ) {

        // cteni vystupu z prikazu            
        switch ( g_unimgr.cmd ) {

            case cmdREV:
            case cmdGETCWD:
                ret = unimgr_output_data_txt ( );
                break;

            case cmdREVD:
            case cmdRTCGETD:
            case cmdRTCGETT:
            case cmdTELL:
            case cmdSIZE:
            case cmdGETFREE:
            case cmdSTAT:
                ret = unimgr_output_data_bin ( );
                break;

            default:
                fprintf ( stderr, "%s():%d - Not implemented command 0x%02x\n", __func__, __LINE__, g_unimgr.cmd );
        };

    } else if ( EXIT_SUCCESS == repo_dir_is_open ( &g_unimgr.dir ) ) {

        // cteni polozek adresare
        uint8_t ret_val = g_unimgr.filebuf [0];
        if ( ( g_unimgr.cnv_cmd == UNIMGR_ASCII_CNV_ON ) && ( g_unimgr.readdir_mode == READDIR_MODE_FILELIST ) ) {
            uint8_t cnv_val = sharpmz_cnv_to ( ret_val );
            ret_val = cnv_val;
        };
        ret = ret_val;
        g_unimgr.filebuf++;
        g_unimgr.filebuf_count--;
        if ( g_unimgr.filebuf_count ) {
            g_unimgr.sts_err = UNIMGR_STS_OK;
        } else {
            // nacist dalsi polozku adresare
            do_cmdREADDIR ( UNIMGR_CMDSTATE_WORK );
        };

    } else if ( EXIT_SUCCESS == unicard_file_is_open ( &g_unimgr.file ) ) {

        // cmdINTGETC: cteni z otevreneho souboru (TODO: dopsat cache)
        g_unimgr.cmd = cmdINTGETC;
        unsigned int ff_readlen;
        uint8_t read_value;
        g_unimgr.ff_res = unicard_file_read ( &g_unimgr.file, &read_value, 1, &ff_readlen );
        if ( FR_OK != g_unimgr.ff_res ) return 0x00;
        g_unimgr.sts_err = UNIMGR_STS_OK;
        if ( 1 == ff_readlen ) {
            if ( g_unimgr.file_mode & FA_UNIMGR_ASCII_CNV ) {
                uint8_t cnv_val = sharpmz_cnv_to ( read_value );
                read_value = cnv_val;
            };
            ret = read_value;
            //} else {
            // EOF - neni co cist
            //*io_data = 0x00;
        };
    };

    return ret;
}


static uint8_t unimgr_read_STATUS ( void ) {

    uint8_t ret = 0x00;

    switch ( g_unimgr.sts_pos ) {

        case 0:
            if ( UNIMGR_CMDSTATE_PARAMRQ == g_unimgr.cmd_phase ) ret |= 0x01; // 0. bit - BUSY(paramRQ)=1

            if ( UNIMGR_CMDSTATE_DOUTRQ == g_unimgr.cmd_phase ) ret |= 0x02; // 1. bit - CMD_OUTPUT=1

            if ( EXIT_SUCCESS == repo_dir_is_open ( &g_unimgr.dir ) ) ret |= 0x04; // 2. bit - READDIR_DATA=1

            if ( EXIT_SUCCESS == unicard_file_is_open ( &g_unimgr.file ) ) {
                if ( g_unimgr.file_mode & FA_READ ) ret |= 0x08; // 3. bit - FA_READ=1

                if ( g_unimgr.file_mode & FA_WRITE ) ret |= 0x10; // 4. bit - FA_WRITE=1
            };

            if ( EXIT_SUCCESS == unicard_file_is_open ( &g_unimgr.file ) ) {
                if ( EXIT_SUCCESS == unicard_file_is_eof ( &g_unimgr.file ) ) ret |= 0x20; // 5. bit - EOF=1
            };

            // 6. bit - nepouzito

            if ( UNIMGR_STS_ERROR == g_unimgr.sts_err ) ret |= 0x80; // 7. bit - ERROR=1

            break;

        case 1:
            ret = g_unimgr.cmd; // kod posledniho vlozeneho prikazu
            break;


        case 2: /* err code, ani data k predani ci vyzvednuti ? */
            if ( UNIMGR_STS_ERROR == g_unimgr.sts_err ) {
                ret = 0x00; // err code unikarty - dopsat! ;)
            } else if ( ( UNIMGR_CMDSTATE_DOUTRQ == g_unimgr.cmd_phase ) || ( UNIMGR_CMDSTATE_PARAMRQ == g_unimgr.cmd_phase ) ) {
                ret = g_unimgr.buf_count; // tady je obcas zbyvajici pocet bajtu z prikazu k vyzvednuti
            } else if ( ( EXIT_SUCCESS == repo_dir_is_open ( &g_unimgr.dir ) ) || ( EXIT_SUCCESS == unicard_file_is_open ( &g_unimgr.file ) ) ) {
                ret = g_unimgr.filebuf_count; // zbyvajici miste ve filebufferu
            };
            break;

        case 3:
            ret = g_unimgr.ff_res; // navratovy kod posledni FatFS operace
            break;
    };

    if ( g_unimgr.sts_pos != PARAM_BUFFER_SIZE ) {
        //printf ( "STS(%d): 0x%02x\n", g_unimgr.sts_pos, ret );
        g_unimgr.sts_pos++;
        if ( g_unimgr.sts_pos == 4 ) g_unimgr.sts_pos = PARAM_BUFFER_SIZE;
    };

    return ret;
}


uint8_t uc1_rev60_repo_read_byte ( en_UNICARD_FW_ADDR addr ) {
    if ( addr == UNICARD_FW_ADDR_DATA ) return unimgr_read_DATA ( );
    return unimgr_read_STATUS ( );
}


/* ------------------------------------------------------------------------
 * Stav pro snapshot (E8)
 * ------------------------------------------------------------------------ */

/** @brief Kopie formátu parametrů obnoveného ze snapshotu (param_format ukazuje sem). */
static char s_param_format_copy[64];

/** @brief Značka "ukazatel je NULL" v bloku stavu. */
#define STATE_PTR_NULL      0xFFFFFFFFu


/**
 * @brief Zakóduje g_unimgr.buf: oblast a posun.
 *
 * Oblast 0 = NULL, 1 = buf_byte, 2 = text revize, 3 = číslo revize (REV, REVD).
 * @param out Výstup.
 */
static void state_put_buf_ptr ( GByteArray *out ) {
    const uint8_t *p = g_unimgr.buf;
    uint8_t tag = 0;
    uint32_t off = 0;
    if ( p >= g_unimgr.buf_byte && p <= g_unimgr.buf_byte + sizeof ( g_unimgr.buf_byte ) ) {
        tag = 1;
        off = (uint32_t) ( p - g_unimgr.buf_byte );
    }
    else if ( p >= (const uint8_t*) FIRMWARE_REVISION && p <= (const uint8_t*) FIRMWARE_REVISION + sizeof ( FIRMWARE_REVISION ) ) {
        tag = 2;
        off = (uint32_t) ( p - (const uint8_t*) FIRMWARE_REVISION );
    } else if ( p >= (const uint8_t*) &FIRMWARE_REVISION_DWORD && p <= (const uint8_t*) &FIRMWARE_REVISION_DWORD + sizeof ( FIRMWARE_REVISION_DWORD ) ) {
        tag = 3;
        off = (uint32_t) ( p - (const uint8_t*) &FIRMWARE_REVISION_DWORD );
    }
    unicard_state_put_u8 ( out, tag );
    unicard_state_put_u32 ( out, off );
}


/**
 * @brief Obnoví g_unimgr.buf (state_put_buf_ptr()).
 * @param r Kurzor.
 */
static void state_get_buf_ptr ( st_UNICARD_STATE_R *r ) {
    uint8_t tag = unicard_state_get_u8 ( r );
    uint32_t off = unicard_state_get_u32 ( r );
    switch ( tag ) {
        case 1:
            g_unimgr.buf = g_unimgr.buf_byte + ( ( off > sizeof ( g_unimgr.buf_byte ) ) ? sizeof ( g_unimgr.buf_byte ) : off );
            break;
        case 2:
            g_unimgr.buf = (uint8_t*) FIRMWARE_REVISION + ( ( off > sizeof ( FIRMWARE_REVISION ) ) ? sizeof ( FIRMWARE_REVISION ) : off );
            break;
        case 3:
            g_unimgr.buf = (uint8_t*) &FIRMWARE_REVISION_DWORD + ( ( off > 4 ) ? 4 : off );
            break;
        default:
            g_unimgr.buf = NULL;
            break;
    }
}


void uc1_rev60_repo_state_save ( GByteArray *out ) {
    unicard_state_put_u8 ( out, g_unimgr.cmd );
    unicard_state_put_u8 ( out, (uint8_t) g_unimgr.cmd_phase );
    unicard_state_put_u8 ( out, (uint8_t) g_unimgr.cnv_cmd );
    unicard_state_put_u8 ( out, (uint8_t) g_unimgr.ff_res );
    unicard_state_put_u8 ( out, g_unimgr.sts_pos );
    unicard_state_put_u8 ( out, (uint8_t) g_unimgr.sts_err );
    state_put_buf_ptr ( out );
    unicard_state_put_u8 ( out, g_unimgr.buf_count );
    unicard_state_put_bytes ( out, g_unimgr.buf_byte, sizeof ( g_unimgr.buf_byte ) );
    unicard_state_put_str ( out, g_unimgr.param_format );
    const uint8_t *fb = g_unimgr.filebuf;
    unicard_state_put_u32 ( out, ( fb && fb >= g_unimgr.filebuf_byte && fb <= g_unimgr.filebuf_byte + sizeof ( g_unimgr.filebuf_byte ) )
                            ? (uint32_t) ( fb - g_unimgr.filebuf_byte ) : STATE_PTR_NULL );
    unicard_state_put_u8 ( out, g_unimgr.filebuf_count );
    unicard_state_put_bytes ( out, g_unimgr.filebuf_byte, sizeof ( g_unimgr.filebuf_byte ) );
    unicard_file_state_save ( &g_unimgr.file, out );
    unicard_state_put_u8 ( out, g_unimgr.file_mode );
    unicard_state_put_u8 ( out, (uint8_t) g_unimgr.readdir_mode );
    int dir_open = ( g_unimgr.dir.names != NULL ) ? 1 : 0;
    unicard_state_put_u8 ( out, (uint8_t) dir_open );
    if ( dir_open ) {
        unicard_state_put_str ( out, g_unimgr.dir.dirpath );
        unicard_state_put_u32 ( out, (uint32_t) g_unimgr.dir.position );
    }
}


/**
 * @brief Znovu otevře adresář a dojde na uloženou pozici stejnými čteními jako program.
 *
 * Položky, synteticky vložené položky a aliasy 8.3 (kolizní kontext) vzniknou
 * ve stejném pořadí jako při běhu, pokud se adresář na hostiteli nezměnil.
 * @param dirpath Cesta adresáře (relativně ke kořeni SD).
 * @param position Uložená pozice.
 * @return 0 obnoveno, 1 adresář na hostiteli není (zůstane zavřený).
 */
static int state_dir_restore ( const char *dirpath, int position ) {
    char *path = g_strdup ( dirpath );
    FRESULT res = repo_dir_open ( &g_unimgr.dir, path );
    g_free ( path );
    if ( res != FR_OK ) return 1;
    while ( g_unimgr.dir.position < position ) {
        int before = g_unimgr.dir.position;
        if ( g_unimgr.readdir_mode == READDIR_MODE_FILELIST ) {
            char scratch[FILE_BUFFER_SIZE];
            repo_dir_read_filelist ( &g_unimgr.dir, scratch, sizeof ( scratch ) );
        } else {
            st_UNICARD_FILINFO finfo;
            int eof = 0;
            repo_dir_read_filinfo ( &g_unimgr.dir, &finfo, &eof );
        }
        if ( g_unimgr.dir.position == before ) break;   /* konec adresáře */
    }
    return 0;
}


int uc1_rev60_repo_state_load ( st_UNICARD_STATE_R *r ) {
    int missing = 0;
    g_unimgr.cmd = unicard_state_get_u8 ( r );
    g_unimgr.cmd_phase = (en_UNIMGR_CMDSTATE) unicard_state_get_u8 ( r );
    g_unimgr.cnv_cmd = (en_UNIMGR_ASCII_CNV) unicard_state_get_u8 ( r );
    g_unimgr.ff_res = (FRESULT) unicard_state_get_u8 ( r );
    g_unimgr.sts_pos = unicard_state_get_u8 ( r );
    g_unimgr.sts_err = (en_UNIMGR_STS) unicard_state_get_u8 ( r );
    state_get_buf_ptr ( r );
    g_unimgr.buf_count = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, g_unimgr.buf_byte, sizeof ( g_unimgr.buf_byte ) );
    char *fmt = unicard_state_get_str ( r );
    g_strlcpy ( s_param_format_copy, fmt ? fmt : "", sizeof ( s_param_format_copy ) );
    g_unimgr.param_format = fmt ? s_param_format_copy : NULL;
    g_free ( fmt );
    uint32_t off = unicard_state_get_u32 ( r );
    g_unimgr.filebuf = ( off == STATE_PTR_NULL ) ? NULL
                       : g_unimgr.filebuf_byte + ( ( off > sizeof ( g_unimgr.filebuf_byte ) ) ? sizeof ( g_unimgr.filebuf_byte ) : off );
    g_unimgr.filebuf_count = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, g_unimgr.filebuf_byte, sizeof ( g_unimgr.filebuf_byte ) );
    /* režim souboru je za záznamem souboru: přečíst dopředu kopií kurzoru */
    st_UNICARD_STATE_R peek = *r;
    unicard_state_get_u8 ( &peek );
    uint8_t open = unicard_state_get_u8 ( &peek );
    if ( open ) {
        g_free ( unicard_state_get_str ( &peek ) );
        unicard_state_get_u32 ( &peek );
        unicard_state_get_u8 ( &peek );
    }
    uint8_t file_mode = unicard_state_get_u8 ( &peek );
    FRESULT fr = unicard_file_state_load ( &g_unimgr.file, r, file_mode );
    if ( fr == FR_INT_ERR ) return -1;
    if ( fr != FR_OK ) missing = 1;
    g_unimgr.file_mode = unicard_state_get_u8 ( r );
    g_unimgr.readdir_mode = (en_READDIR_MODE) unicard_state_get_u8 ( r );
    if ( unicard_state_get_u8 ( r ) ) {
        char *dirpath = unicard_state_get_str ( r );
        int position = (int) unicard_state_get_u32 ( r );
        if ( r->err || !dirpath ) {
            g_free ( dirpath );
            return -1;
        }
        if ( state_dir_restore ( dirpath, position ) ) missing = 1;
        g_free ( dirpath );
    }
    if ( r->err ) return -1;
    return missing;
}


void uc1_rev60_repo_power_on_nowrite ( void ) {
    /* Bez cache: zavření souboru hostitele zapíše jen to, co už program zapsal (buffer stdio). */
    uc1_rev60_repo_exit ( );
    uc1_rev60_repo_init ( );
}
