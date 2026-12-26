/* 
 * File:   ramdisk.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 10. srpna 2015, 11:05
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

/*
 *
 *	Standardni ramdisk (max. velikost 256 bank * 64 KB = 16 MB)
 *
 *
 *	Rezim RD:
 *			-w 0xe9 - nastaveni stranky 0x00 - 0xff
 *			rw 0xea - R/W data + increment adresy v RD
 *			-w 0xeb - nastaveni dolnich 16 bitu adresy RD
 *			r- 0xf8 - reset adresy a stranky
 *
 *
 *	Rezim SRAM:
 *			r- 0xf8 - reset adresy
 *			r- 0xf9 - cteni dat + increment adresy
 *			-w 0xfa - zapis dat + increment adresy
 *
 *
 *
 *
 *
 *	Standartni PEZIK:
 *
 *
 *		Pouziva porty 0xe8 - 0xef
 *
 *		Cislo portu vzdy urcuje banku se kterou pracujeme.
 *
 *		Pri IORQ RD se vzdy do latch registru prenese horni cast sbernice.
 *		Po dokonceni RD operace je obsah tohoto latche vystaven jako spodni adresa offsetu.
 *
 */

#ifdef WINDOWS
#include<windows.h>
#endif

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

#include "mzarch/mzarch_config.h"
#include "emulator.h"
#include "mzarch/mzarch.h"
#include "ramdisk.h"
#include "../mediafile/mediafile_writer.h"
#include "cfgmain.h"
#include "baseui/baseui.h"
#include "main.h"   /* g_sdlapp */
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_paths.h"

#include <glib.h>
#include <glib/gstdio.h>

//#define DBGLEVEL        ( DBGNON /* | DBGERR | DBGWAR | DBGINF */ )
//#define DBGLEVEL        ( DBGNON | DBGERR | DBGWAR | DBGINF )
#include "debug.h"
#include "replay.h"
#include "device_request.h"   /* device_state_lock(): dokončení odloženého odpojení */
#include "media_unsaved.h"

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) && defined(MZ800EMU_CFG_MCP_SERVER_ENABLED)
#include "mcp/event_bus.h"
/** @brief 1 = sestavení s MCP: odpojení zálohy se hlásí událostí `ramdisk.backup_detached`. */
#define RAMDISK_HAVE_EVENT_BUS 1
#endif

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/trace/hwlog.h"
#endif

#define DEF_BANK_SIZE  0x10000

st_RAMDISK g_ramdisk;


/**
 * @brief Předčtená záloha (fáze 1 zásahu, ramdisk_backup_preload(), E27 N19).
 *
 * Invariant: `path` != NULL právě když je předčtení platné; pak `data`
 * drží `len` bajtů souboru (0 a NULL u chybějícího souboru, `exists` 0).
 * Vlastní ho tento modul; spotřebuje ho ramdisk_load_backup_file() se
 * stejnou cestou a délkou, jinak ramdisk_backup_preload_drop().
 */
static struct {
    char *path;         /**< cesta, jak ji dostal ramdisk_backup_preload() (kopie) */
    unsigned size;      /**< délka paměti RAM disku, pro kterou se četlo */
    int exists;         /**< 1 = soubor existoval */
    unsigned len;       /**< přečtených bajtů (nejvýš `size`) */
    uint8_t *data;      /**< přečtený obsah (g_malloc), NULL u chybějícího souboru */
} s_preload;


void ramdisk_backup_preload_drop ( void ) {
    g_free ( s_preload.path );
    g_free ( s_preload.data );
    memset ( &s_preload, 0x00, sizeof ( s_preload ) );
}


/**
 * @brief Přečte záložní soubor do nové paměti (společné jádro načtení).
 *
 * @param filepath Cesta (relativní vůči cfg_dir nebo absolutní).
 * @param ramdisk_size Nejvýš kolik bajtů číst.
 * @param[out] exists 1 = soubor existuje.
 * @param[out] len Přečtených bajtů.
 * @param[out] data Přečtený obsah (g_malloc, uvolní volající), NULL když soubor chybí.
 * @return 1 = přečteno nebo soubor chybí (otevření selže s ENOENT nebo
 *         ENOTDIR); 0 = soubor nejde otevřít z jiného důvodu (EACCES na
 *         souboru i na adresáři, zámek) nebo přečíst (chyba přes
 *         baseui_error(), výstupy prázdné).
 */
static int ramdisk_backup_read ( const char *filepath, unsigned ramdisk_size, int *exists, unsigned *len, uint8_t **data ) {
    char *resolved = sdlapp_paths_resolve_cfg ( g_sdlapp->paths, filepath );
    *exists = 0;
    *len = 0;
    *data = NULL;
    int ok = 1;
    /* O chybějící záloze rozhoduje skutečné otevření a jen ENOENT nebo
     * ENOTDIR (E28 N24): g_access(F_OK) selže i při EACCES na adresáři
     * a nepřístupná záloha by se vzala jako nová (FFh, příští uložení ji
     * celou přepíše). */
    FILE *fp = g_fopen ( resolved, "rb" );
    const int open_errno = errno;
    if ( fp || ( ( open_errno != ENOENT ) && ( open_errno != ENOTDIR ) ) ) {
        if ( fp ) {
            uint8_t *buf = g_malloc ( ramdisk_size ? ramdisk_size : 1 );
            unsigned filesize = baseui_tools_file_read ( buf, 1, ramdisk_size, fp );
            if ( ferror ( fp ) ) {
                baseui_error ( "Can't read file '%s': %s", resolved, strerror ( errno ) );
                g_free ( buf );
                ok = 0;
            } else {
                if ( filesize != ramdisk_size ) {
                    baseui_show_message (0, "Your RD file has only %d bytes of requested %d bytes. Relax, this is not problem ... this is only warning :)", filesize, ramdisk_size );
                };
                *exists = 1;
                *len = filesize;
                *data = buf;
            };
            fclose ( fp );
        } else {
            baseui_error ( "Can't open file '%s': %s", resolved, strerror ( open_errno ) );
            ok = 0;
        };
    };
    g_free ( resolved );
    return ok;
}


int ramdisk_backup_preload ( const char *filepath, unsigned ramdisk_size ) {
    ramdisk_backup_preload_drop ( );
    if ( !filepath ) return 1;
    int exists;
    unsigned len;
    uint8_t *data;
    if ( !ramdisk_backup_read ( filepath, ramdisk_size, &exists, &len, &data ) ) return 0;
    s_preload.path = g_strdup ( filepath );
    s_preload.size = ramdisk_size;
    s_preload.exists = exists;
    s_preload.len = len;
    s_preload.data = data;
    return 1;
}


/**
 * @brief Načte záložní soubor RAM disku do paměti disku.
 *
 * Relativní @p filepath (výchozí `rd-<platforma>.dat`, `pezik_e8.dat`,
 * `pezik_68.dat`) se převádí vůči konfiguračnímu adresáři (`--cfg-dir`,
 * výchozí adresář binárky), stejně jako breakpointy nebo obrazy IDE8;
 * absolutní cesta (z dialogu) se použije beze změny. Na aktuálním adresáři
 * procesu tedy nezáleží.
 *
 * Neexistující soubor (otevření selže s ENOENT nebo ENOTDIR, E28 N24) není
 * chyba (buffer zůstane beze změny). Kratší soubor
 * načte jen svou délku a ohlásí varování (zbytek bufferu beze změny,
 * volající ho předem vyplní FFh). Soubor, který existuje, ale nejde otevřít
 * nebo přečíst (i nepřístupný adresář), ohlásí chybu přes baseui_error()
 * a buffer nezmění (E27 N19:
 * volající pak paměť se souborem nesváže, jinak by ji příští uložení
 * zapsalo přes nepřečtenou zálohu). Obsah předčtený v rámci zásahu
 * (ramdisk_backup_preload() se stejnou cestou a délkou) se vezme z paměti
 * a předčtení se spotřebuje. Cesta je v UTF-8 (g_access(), g_fopen(): na
 * Windows převod do UTF-16, na locale CRT nezáleží).
 *
 * @param memory Buffer RAM disku, aspoň @p ramdisk_size bajtů.
 * @param filepath Cesta k souboru (relativní vůči cfg_dir nebo absolutní).
 * @param ramdisk_size Počet bajtů k načtení.
 * @return 1 = načteno (i chybějící nebo kratší soubor), 0 = chyba čtení.
 */
int ramdisk_load_backup_file ( uint8_t *memory, char *filepath, unsigned ramdisk_size ) {
    int exists;
    unsigned len;
    uint8_t *data;
    if ( s_preload.path && filepath && ( s_preload.size == ramdisk_size ) && ( 0 == strcmp ( s_preload.path, filepath ) ) ) {
        exists = s_preload.exists;
        len = s_preload.len;
        data = s_preload.data;
        s_preload.data = NULL;
        ramdisk_backup_preload_drop ( );
    } else if ( !ramdisk_backup_read ( filepath, ramdisk_size, &exists, &len, &data ) ) {
        return 0;
    };
    if ( exists && data ) memcpy ( memory, data, len );
    g_free ( data );
    return 1;
}


/**
 * @brief Uloží paměť RAM disku do záložního souboru.
 *
 * Cestu převádí stejně jako ramdisk_load_backup_file(): relativní vůči
 * konfiguračnímu adresáři, absolutní beze změny. Soubor se přepíše celý.
 * Cesta je v UTF-8 (g_fopen()).
 *
 * @param memory Buffer RAM disku, aspoň @p ramdisk_size bajtů.
 * @param filepath Cesta k souboru (relativní vůči cfg_dir nebo absolutní).
 * @param ramdisk_size Počet bajtů k zápisu.
 *
 * Selhání otevření, neúplný zápis nebo chyba zavření ohlásí přes
 * baseui_error() (při výslovném zahození, media_unsaved_discarding(), jen
 * na stderr) a vrátí 0 (E26b R2): volající, který by po uložení paměť
 * zahodil, ji při neúspěchu nechá a výslovný zásah odmítne. Selhání se
 * zapíše jako poslední selhání uložení (media_unsaved_note(), médium
 * neznámé; doplní ho volající přes media_unsaved_note_kind()).
 *
 * @return 1 = uloženo celé, 0 = chyba (soubor může být zkrácený nebo neúplný).
 */
int ramdisk_save_backup_file ( uint8_t *memory, char *filepath, unsigned ramdisk_size ) {

    FILE *fp;
    char *resolved = sdlapp_paths_resolve_cfg ( g_sdlapp->paths, filepath );
    int ok = 0;

    /* výslovné zahození: uživatel o chybě ví, jen stderr (media_unsaved.h) */
    const int quiet = media_unsaved_discarding ( ) ? 1 : 0;
    if ( ( fp = g_fopen ( resolved, "wb" ) ) ) {
        unsigned filesize = baseui_tools_file_write ( memory, 1, ramdisk_size, fp );
        ok = ( filesize == ramdisk_size ) ? 1 : 0;
        if ( !ok ) {
            const int err = errno;
            media_unsaved_note ( MEDIA_UNSAVED_KIND_NONE, 0, resolved, "saved only %u bytes of %u: %s",
                                 filesize, ramdisk_size, g_strerror ( err ) );
            if ( quiet ) fprintf ( stderr, "RAM disk: saved only %u bytes of %u - file '%s': %s\n", filesize, ramdisk_size, resolved, g_strerror ( err ) );
            else baseui_error ( "Saved only %d bytes of %d - file '%s': %s", filesize, ramdisk_size, resolved, strerror ( err ) );
        };
        if ( fclose ( fp ) != 0 ) {
            if ( ok ) {
                const int err = errno;
                media_unsaved_note ( MEDIA_UNSAVED_KIND_NONE, 0, resolved, "can't write the file: %s", g_strerror ( err ) );
                if ( quiet ) fprintf ( stderr, "RAM disk: can't write file '%s': %s\n", resolved, g_strerror ( err ) );
                else baseui_error ( "Can't write file '%s': %s", resolved, strerror ( err ) );
            };
            ok = 0;
        };

    } else {
        const int err = errno;
        media_unsaved_note ( MEDIA_UNSAVED_KIND_NONE, 0, resolved, "can't open the file: %s", g_strerror ( err ) );
        if ( quiet ) fprintf ( stderr, "RAM disk: can't open file '%s': %s\n", resolved, g_strerror ( err ) );
        else baseui_error ( "Can't open file '%s': %s", resolved, strerror ( err ) );
    };
    g_free ( resolved );
    return ok;
}


/** @brief Blok obrazu zvenku pro odložený zápis (rdcache_int.h RDC_BLK karty Unicard 0.37). */
#define RAMDISK_EXT_BLK 512

/**
 * @brief Snímků klidu do zápisu obrazu zvenku (FRAMES_PER_SECOND karty 0.37 pro PAL: 15720 / 312).
 *
 * Firmware (rdcache_int.h `rdc_put`) nastaví čekání při každém zápisu, který
 * bajt změní; `rdc_timeout` (rdcache.c:226-239) ho jednou za snímek sníží a po
 * vypršení zapíše na SD jeden změněný blok za snímek.
 */
#define RAMDISK_EXT_TIMEOUT_FRAMES 50

/** @brief Změněné bloky overlay (bit = blok 512 B), NULL bez overlay. */
static uint8_t *s_ext_dirty = NULL;
/** @brief Délka bitmapy změněných bloků v bajtech. */
static size_t s_ext_dirty_len = 0;
/** @brief Snímků do začátku zápisu (0 = neběží), rdc `RAMdisc.timeout`. */
static unsigned s_ext_timeout = 0;
/** @brief Zapisuje se po jednom bloku za snímek (rdc `rdc_flushing`). */
static int s_ext_flushing = 0;
/** @brief Snímků klidu do zápisu (ramdisk_std_set_external_writeback(), výchozí RAMDISK_EXT_TIMEOUT_FRAMES). */
static unsigned s_ext_timeout_frames = RAMDISK_EXT_TIMEOUT_FRAMES;
/** @brief Režim jedné stránky (karta 0.26): změněná stránka se zapíše hned při přístupu na jinou. */
static int s_ext_single_page = 0;
/** @brief Režim jedné stránky: blok, který je "v bufferu karty" (RAMdisc.addr / 512). */
static size_t s_ext_page = 0;
/** @brief Overlay se nezapisuje zpět (ramdisk_std_set_external_discard()). */
static int s_ext_discard = 0;
/** @brief 1 = poslední zápis bloku selhal a byl ohlášený (další chyba se nehlásí do úspěchu). */
static int s_ext_error_reported = 0;
/**
 * @brief 1 = odpojení overlay čeká na odložený zápis (E21 R07).
 *
 * Nastaví ho ramdisk_std_detach_external(), když změněné bloky nejde
 * uložit; ramdisk_on_screen_done() odpojení dokončí, jakmile odložený zápis
 * všechny bloky zapíše. Smaže ho každé uvolnění bitmapy (ramdisk_ext_free():
 * odpojení, nový overlay). Načtení snapshotu ho nastaví podle snapshotu
 * (ramdisk_std_load_pending_detach(), E22, E23 N09); snapshot ho ukládá.
 * Invariant: 1 jen s připojeným overlay (g_ramdisk.std.ext_filepath).
 */
static int s_ext_detach_pending = 0;



/**
 * @brief Identita souboru, který médium drží se zápisem (prázdná = soubor nedrží).
 *
 * Index en_RAMDISK_WRITER. Invariant (po ramdisk_writers_sync()):
 * neprázdná právě u média, které soubor drží (ramdisk_writer_holds());
 * zjišťuje se jednou, když médium soubor dostane (připojení, nová cesta,
 * nový obraz), ne při každém zápisu; identita souboru, který ještě
 * neexistoval, se doplní při porovnání (fdc_fileid_refresh(), E25b H1).
 */
static st_FDC_FILEID s_wid[RAMDISK_WRITER_COUNT];
/**
 * @brief 1 = overlay karty je druhým zapisovatelem svého souboru: obsah mění jen v paměti.
 *
 * Jen po načtení snapshotu nebo při startu (ramdisk_writers_yield_begin()),
 * když soubor obrazu karty už zapisuje Quick Disk nebo FDD; ohlásí se
 * (konzole, událost MCP). Jinak připojení obrazu karty odmítne
 * unicard_host_ramdisk_attach() (E25b). Platí, dokud overlay obraz drží.
 * Invariant: 1 jen s neprázdnou s_wid[RAMDISK_WRITER_EXT].
 */
static int s_ext_shared = 0;
/**
 * @brief Hloubka režimu ustoupení (načtení snapshotu, start z INI; E25b).
 *
 * V režimu ustoupení karta obraz RAM disku při kolizi souboru neodmítne
 * a kolizi vyřeší ramdisk_writers_sync() (médium uživatele ustoupí). Mimo
 * něj odmítají kolizi vstupní body (menu, MCP, MOUNT 4) předem přes
 * ramdisk_writer_conflict().
 */
static int s_wyield = 0;


/** @brief Overlay se nezapisuje: Read-only SD karty, nebo druhý zapisovatel souboru (E25 P2). */
#define RAMDISK_EXT_NO_WRITE ( s_ext_discard || s_ext_shared )


static int ramdisk_ext_write_block ( size_t blk );
static void ramdisk_ext_finish_detach ( void );
/**
 * @brief Zapomene identitu souboru média (E25 P2).
 * @param w Médium (en_RAMDISK_WRITER).
 * @post s_wid[w] prázdná; u overlay i s_ext_shared = 0.
 */
static void ramdisk_writer_forget ( int w );
static void ramdisk_writers_sync ( void );


/**
 * @brief MZ-1R18 uživatele: nová generace média (media_unsaved.h).
 *
 * Předmětem souhlasu se zahozením je paměť uživatelského MZ-1R18 vůči jeho
 * záloze. Generace se mění při každém odpojení, připojení, nahrazení obsahu
 * (záloha, snapshot) a změně cílové zálohy nebo jejího svázání; zápis
 * emulovaného stroje do paměti ji nemění. Overlay karty Unicard dialog
 * neužívá a generaci nemá.
 */
static void ramdisk_std_note_medium_change ( void ) {
    media_unsaved_generation_bump ( MEDIA_UNSAVED_KIND_MZ1R18, 0 );
}


/**
 * @brief Pezik: nová generace média (media_unsaved.h), pravidla jako ramdisk_std_note_medium_change().
 * @param pezik_type RAMDISK_PEZIK_68 nebo RAMDISK_PEZIK_E8 (= číslo média).
 */
static void ramdisk_pezik_note_medium_change ( int pezik_type ) {
    media_unsaved_generation_bump ( MEDIA_UNSAVED_KIND_PEZIK, pezik_type );
}


/** @brief Délka paměti média v bajtech. @param m Médium. @return (size + 1) x 64 KB. */
static size_t ramdisk_medium_len ( const st_RAMDISKMEDIUM *m ) {
    return ( (size_t) m->size + 1 ) * DEF_BANK_SIZE;
}


/**
 * @brief Omezí banku na rozsah aktivního média (jako zápis portu 0E9h).
 *
 * Volá se po každé změně aktivního média nebo jeho velikosti: banka
 * z většího média by jinak adresovala mimo paměť menšího.
 */
static void ramdisk_std_clamp_bank ( void ) {
    g_ramdisk.std.bank &= (uint8_t) ramdisk_std_active ( )->size;
}


/**
 * @brief Je některý blok overlay změněný (ještě není na hostiteli)?
 * @return 1 ano, 0 ne (i bez overlay).
 */
static int ramdisk_ext_any_dirty ( void ) {
    for ( size_t i = 0; i < s_ext_dirty_len; i++ ) {
        if ( s_ext_dirty[i] ) return 1;
    };
    return 0;
}


/**
 * @brief Režim jedné stránky: přístup na blok `blk` (čtení i zápis).
 *
 * Karta 0.26 (emu_RAMDISC.c `0b8374c` emu_RAMDISC_seek) drží v bufferu jednu
 * stránku 512 B; přístup na jinou stránku změněnou stránku hned zapíše na SD
 * a zruší odpočet. Když zápis selže, stránka zůstane změněná a odpočet se
 * naplánuje znovu (R07): po něm ji zkusí zapsat ramdisk_on_screen_done(),
 * i když MZ už nic dalšího nezapíše. Odpočet běží dál i tehdy, když po
 * úspěšném zápisu zůstal změněný jiný blok z dřívější chyby. Bez overlay
 * nic (bitmapa je jen s overlay).
 * @param blk Blok obrazu.
 */
static void ramdisk_ext_page_access ( size_t blk ) {
    if ( !s_ext_single_page || !s_ext_dirty || blk == s_ext_page ) return;
    size_t old = s_ext_page;
    s_ext_page = blk;
    if ( ( old / 8 ) < s_ext_dirty_len && ( s_ext_dirty[old / 8] & ( 1u << ( old % 8 ) ) ) ) {
        /* příznak změny až po úspěšném zápisu (chyba: blok zůstane změněný) */
        if ( ramdisk_ext_write_block ( old ) ) s_ext_dirty[old / 8] &= (uint8_t) ~( 1u << ( old % 8 ) );
    }
    s_ext_flushing = 0;
    s_ext_timeout = ramdisk_ext_any_dirty ( ) ? s_ext_timeout_frames : 0;
}


/** @brief Zahodí bitmapu změněných bloků a odpočet (overlay uložen celý nebo bez zápisu). */
static void ramdisk_ext_dirty_clear ( void ) {
    if ( s_ext_dirty ) memset ( s_ext_dirty, 0, s_ext_dirty_len );
    s_ext_timeout = 0;
    s_ext_flushing = 0;
}


/** @brief Uvolní stav zápisu overlay: bitmapu, odpočet, režim zápisu a čekající odpojení. */
static void ramdisk_ext_dirty_free ( void ) {
    s_ext_detach_pending = 0;
    g_free ( s_ext_dirty );
    s_ext_dirty = NULL;
    s_ext_dirty_len = 0;
    s_ext_timeout = 0;
    s_ext_flushing = 0;
    s_ext_timeout_frames = RAMDISK_EXT_TIMEOUT_FRAMES;
    s_ext_single_page = 0;
    s_ext_page = 0;
    s_ext_discard = 0;
}


/**
 * @brief Uvolní overlay i s pamětí a stavem zápisu (bez uložení).
 *
 * Volající overlay předem uloží (ramdisk_std_save_external()), pokud
 * se má zapsat. Uživatelské médium se nemění.
 * @post `ext_filepath` NULL, `ext` vynulované; `bank` v rozsahu uživatelského média.
 */
static void ramdisk_ext_free ( void ) {
    g_free ( g_ramdisk.std.ext_filepath );
    g_ramdisk.std.ext_filepath = NULL;
    free ( g_ramdisk.std.ext.memory );
    memset ( &g_ramdisk.std.ext, 0, sizeof ( g_ramdisk.std.ext ) );
    ramdisk_ext_dirty_free ( );
    ramdisk_writer_forget ( RAMDISK_WRITER_EXT );
    ramdisk_std_clamp_bank ( );
}


/** @brief Anglické popisy médií RAM disku pro hlášení (index en_RAMDISK_WRITER). */
static const char *const s_writer_name[RAMDISK_WRITER_COUNT] = {
    "the MZ-1R18 RAM disk", "the RAM disk of the Unicard card", "Pezik 68h", "Pezik E8h"
};

/** @brief Hodnota pole `device` události `ramdisk.backup_detached` (index en_RAMDISK_WRITER). */
static const char *const s_writer_device[RAMDISK_WRITER_COUNT] = {
    "mz1r18", "unicard", "pezik_68", "pezik_e8"
};


/**
 * @brief Drží médium soubor se zápisem? (E25 P2, E25b H2: kdo nezapisuje, zapisovatelem není)
 * @param w Médium (en_RAMDISK_WRITER).
 * @return 1 = drží: MZ-1R18 uživatele připojené typu SRAM s cestou a se
 *         svázanou zálohou; overlay typu SRAM bez Read-only SD; Pezik
 *         připojený se zálohou, cestou a svázanou zálohou. Záloha odpojená
 *         (`backup_detached`, snapshot nebo ustoupení) soubor nedrží.
 */
static int ramdisk_writer_holds ( int w ) {
    switch ( w ) {
        case RAMDISK_WRITER_USER:
            return ( g_ramdisk.std.user.connected && g_ramdisk.std.user.type == RAMDISK_TYPE_SRAM
                     && g_ramdisk.std.filepath && g_ramdisk.std.filepath[0] && !g_ramdisk.std.backup_detached ) ? 1 : 0;
        case RAMDISK_WRITER_EXT:
            return ( g_ramdisk.std.ext_filepath && g_ramdisk.std.ext.type == RAMDISK_TYPE_SRAM && !s_ext_discard ) ? 1 : 0;
        default: {
            const st_RAMDISKPEZIK *p = &g_ramdisk.pezik[w - RAMDISK_WRITER_PEZIK_68];
            return ( p->connected && p->backuped == PEZIK_BACKUPED_YES && p->filepath && p->filepath[0]
                     && !p->backup_detached ) ? 1 : 0;
        }
    };
}


/**
 * @brief Zapisuje médium do svého souboru? (drží ho a není druhým zapisovatelem)
 * @param w Médium (en_RAMDISK_WRITER).
 * @return 1 = ano; identita v s_wid[w] je platná.
 */
static int ramdisk_writer_writes ( int w ) {
    if ( !s_wid[w].path_key || !ramdisk_writer_holds ( w ) ) return 0;
    return ( w == RAMDISK_WRITER_EXT && s_ext_shared ) ? 0 : 1;
}


/**
 * @brief Převede cestu média na cestu na hostiteli (zálohy relativně vůči cfg_dir).
 * @param w Médium (en_RAMDISK_WRITER).
 * @param path Cesta z nastavení nebo obraz karty (absolutní).
 * @return Nový řetězec (g_free).
 */
static char *ramdisk_writer_resolve ( int w, const char *path ) {
    if ( w == RAMDISK_WRITER_EXT ) return g_strdup ( path );
    return sdlapp_paths_resolve_cfg ( g_sdlapp->paths, path );
}


/**
 * @brief Cesta souboru média na hostiteli (relativní zálohy vůči cfg_dir).
 * @param w Médium (en_RAMDISK_WRITER), které soubor drží.
 * @return Nový řetězec (g_free).
 */
static char *ramdisk_writer_path ( int w ) {
    if ( w == RAMDISK_WRITER_EXT ) return ramdisk_writer_resolve ( w, g_ramdisk.std.ext_filepath );
    const char *rel = ( w == RAMDISK_WRITER_USER ) ? g_ramdisk.std.filepath : g_ramdisk.pezik[w - RAMDISK_WRITER_PEZIK_68].filepath;
    return ramdisk_writer_resolve ( w, rel );
}


static void ramdisk_writer_forget ( int w ) {
    fdc_fileid_clear ( &s_wid[w] );
    if ( w == RAMDISK_WRITER_EXT ) s_ext_shared = 0;
}


/**
 * @brief Jiný RAM disk, který soubor s identitou @p id zapisuje.
 * @param id Identita (soubor, který ještě neexistoval, se doplní, E25b H1).
 * @param ignore_mask Bity (1 << en_RAMDISK_WRITER) médií, která se nepočítají
 *        (sám tazatel, média, která zásah stejně odpojí).
 * @return Popis zapisovatele, NULL = žádný.
 */
static const char *ramdisk_writer_find_other ( st_FDC_FILEID *id, unsigned ignore_mask ) {
    fdc_fileid_refresh ( id );
    for ( int o = 0; o < RAMDISK_WRITER_COUNT; o++ ) {
        if ( ignore_mask & ( 1u << o ) ) continue;
        if ( !ramdisk_writer_writes ( o ) ) continue;
        fdc_fileid_refresh ( &s_wid[o] );
        if ( fdc_fileid_same ( &s_wid[o], id ) ) return s_writer_name[o];
    };
    return NULL;
}


/**
 * @brief Ohlásí, že médium uživatele ustoupilo jinému zapisovateli souboru (E25b).
 * @param w Médium (en_RAMDISK_WRITER).
 * @param path Soubor na hostiteli.
 * @param who Popis zapisovatele, který soubor zapisuje dál.
 */
static void ramdisk_writer_yield_report ( int w, const char *path, const char *who ) {
    if ( w == RAMDISK_WRITER_EXT ) {
        g_warning ( "RAM disk: the image '%s' of %s is already written by %s; changes of the card's RAM disk "
                    "stay in memory only", path, s_writer_name[w], who );
    } else {
        g_warning ( "RAM disk: the backup file '%s' of %s is already written by %s; the backup file is not written "
                    "until the settings change", path, s_writer_name[w], who );
    };
#ifdef RAMDISK_HAVE_EVENT_BUS
    if ( !event_bus_has_subscriber ( "ramdisk.backup_detached" ) ) return;
    JsonObject *o = json_object_new ( );
    json_object_set_string_member ( o, "device", s_writer_device[w] );
    json_object_set_boolean_member ( o, "detached", TRUE );
    json_object_set_string_member ( o, "reason", "shared_file" );
    json_object_set_string_member ( o, "writer", who );
    event_bus_emit ( "ramdisk.backup_detached", o );
#endif
}


/**
 * @brief Obnoví identity souborů médií RAM disku a vyřeší kolize (E25 P2, E25b).
 *
 * Médium, které soubor přestalo držet, identitu zapomene. Médium, které
 * soubor právě dostalo (drží ho a identitu ještě nemá), ji zjistí a
 * kolizi vyřeší tak, aby soubor měl nejvýš jednoho zapisovatele a nic se
 * neztratilo bez ohlášení:
 *  - MZ-1R18 uživatele a Pezik ustoupí každému jinému zapisovateli
 *    (overlay karty, jiný RAM disk, Quick Disk, FDD): záloha se odpojí
 *    (`backup_detached` = RAMDISK_BACKUP_DETACHED_SHARED, jako B1) a ohlásí;
 *    nový overlay karty vytlačí médium uživatele, které soubor drželo dřív;
 *  - overlay karty ustoupí jen Quick Disku nebo FDD (s_ext_shared), s ohlášením.
 * Pořadí: overlay první, pak MZ-1R18, Pezik 68h, Pezik 0E8h. Mimo režim
 * ustoupení (ramdisk_writers_yield_begin()) kolizi odmítají vstupní body
 * předem (ramdisk_writer_conflict()), takže sem dojde jen start a snapshot.
 * Médium, které identitu už má, se nemění.
 * @pre Emu vlákno pod device_state_lock(), nebo inicializace.
 * @post Žádný soubor nemají dvě média, pro která ramdisk_writer_writes() vrací 1.
 */
static void ramdisk_writers_sync ( void ) {
    static const int order[RAMDISK_WRITER_COUNT] = {
        RAMDISK_WRITER_EXT, RAMDISK_WRITER_USER, RAMDISK_WRITER_PEZIK_68, RAMDISK_WRITER_PEZIK_E8
    };
    for ( int i = 0; i < RAMDISK_WRITER_COUNT; i++ ) {
        int w = order[i];
        if ( !ramdisk_writer_holds ( w ) ) {
            ramdisk_writer_forget ( w );
            continue;
        };
        if ( s_wid[w].path_key ) continue;
        char *path = ramdisk_writer_path ( w );
        fdc_fileid_init ( &s_wid[w], path );
        if ( w == RAMDISK_WRITER_EXT ) {
            /* média uživatele na témže souboru ustoupí obrazu karty */
            for ( int o = 0; o < RAMDISK_WRITER_COUNT; o++ ) {
                if ( o == RAMDISK_WRITER_EXT || !ramdisk_writer_writes ( o ) ) continue;
                fdc_fileid_refresh ( &s_wid[o] );
                if ( !fdc_fileid_same ( &s_wid[o], &s_wid[w] ) ) continue;
                char *opath = ramdisk_writer_path ( o );
                ramdisk_writer_yield_report ( o, opath, s_writer_name[w] );
                g_free ( opath );
                /* záloha odpojená: souhlas se zahozením vydaný dřív neplatí */
                if ( o == RAMDISK_WRITER_USER ) {
                    g_ramdisk.std.backup_detached = RAMDISK_BACKUP_DETACHED_SHARED;
                    ramdisk_std_note_medium_change ( );
                } else {
                    g_ramdisk.pezik[o - RAMDISK_WRITER_PEZIK_68].backup_detached = RAMDISK_BACKUP_DETACHED_SHARED;
                    ramdisk_pezik_note_medium_change ( o - RAMDISK_WRITER_PEZIK_68 );
                };
                ramdisk_writer_forget ( o );
            };
            const char *who = mediafile_writer_find ( &s_wid[w], MEDIAFILE_SUBSYS_RAMDISK );
            if ( who ) {
                s_ext_shared = 1;
                ramdisk_ext_dirty_clear ( );
                ramdisk_writer_yield_report ( w, path, who );
            };
        } else {
            const char *who = ramdisk_writer_find_other ( &s_wid[w], 1u << w );
            if ( !who ) who = mediafile_writer_find ( &s_wid[w], MEDIAFILE_SUBSYS_RAMDISK );
            if ( who ) {
                ramdisk_writer_yield_report ( w, path, who );
                if ( w == RAMDISK_WRITER_USER ) {
                    g_ramdisk.std.backup_detached = RAMDISK_BACKUP_DETACHED_SHARED;
                    ramdisk_std_note_medium_change ( );
                } else {
                    g_ramdisk.pezik[w - RAMDISK_WRITER_PEZIK_68].backup_detached = RAMDISK_BACKUP_DETACHED_SHARED;
                    ramdisk_pezik_note_medium_change ( w - RAMDISK_WRITER_PEZIK_68 );
                };
                ramdisk_writer_forget ( w );
            };
        };
        g_free ( path );
    };
}


const char *ramdisk_file_writer ( const st_FDC_FILEID *id ) {
    if ( !id || !id->path_key ) return NULL;
    for ( int w = 0; w < RAMDISK_WRITER_COUNT; w++ ) {
        if ( !ramdisk_writer_writes ( w ) ) continue;
        fdc_fileid_refresh ( &s_wid[w] );
        if ( fdc_fileid_same ( &s_wid[w], id ) ) return s_writer_name[w];
    };
    return NULL;
}


const char *ramdisk_writer_conflict ( en_RAMDISK_WRITER w, const char *path, unsigned ignore_mask ) {
    if ( !path || !path[0] ) return NULL;
    char *host = ramdisk_writer_resolve ( w, path );
    st_FDC_FILEID id;
    fdc_fileid_init ( &id, host );
    const char *who = ramdisk_writer_find_other ( &id, ignore_mask | ( 1u << w ) );
    if ( !who ) who = mediafile_writer_find ( &id, MEDIAFILE_SUBSYS_RAMDISK );
    if ( who ) g_warning ( "RAM disk: the file '%s' is already written by %s; %s does not use it", host, who, s_writer_name[w] );
    fdc_fileid_clear ( &id );
    g_free ( host );
    return who;
}


void ramdisk_writers_yield_begin ( void ) {
    s_wyield++;
}


void ramdisk_writers_yield_end ( void ) {
    if ( s_wyield > 0 ) s_wyield--;
}


int ramdisk_writers_yielding ( void ) {
    return s_wyield > 0;
}


en_RAMDISK_FILE_STATE ramdisk_writer_file_state ( en_RAMDISK_WRITER w, char **path ) {
    if ( path ) *path = NULL;
    if ( (int) w < 0 || w >= RAMDISK_WRITER_COUNT ) return RAMDISK_FILE_NONE;
    en_RAMDISK_FILE_STATE st;
    int detached = 0;
    switch ( w ) {
        case RAMDISK_WRITER_USER:
            if ( !g_ramdisk.std.user.connected || g_ramdisk.std.user.type != RAMDISK_TYPE_SRAM
                 || !g_ramdisk.std.filepath || !g_ramdisk.std.filepath[0] ) return RAMDISK_FILE_NONE;
            detached = g_ramdisk.std.backup_detached;
            break;
        case RAMDISK_WRITER_EXT:
            if ( !g_ramdisk.std.ext_filepath ) return RAMDISK_FILE_NONE;
            break;
        default: {
            const st_RAMDISKPEZIK *p = &g_ramdisk.pezik[w - RAMDISK_WRITER_PEZIK_68];
            if ( !p->connected || p->backuped != PEZIK_BACKUPED_YES || !p->filepath || !p->filepath[0] ) return RAMDISK_FILE_NONE;
            detached = p->backup_detached;
            break;
        }
    };
    if ( w == RAMDISK_WRITER_EXT ) {
        if ( g_ramdisk.std.ext.type != RAMDISK_TYPE_SRAM || s_ext_discard ) st = RAMDISK_FILE_READ_ONLY;
        else if ( s_ext_shared ) st = RAMDISK_FILE_SHARED;
        else st = RAMDISK_FILE_WRITTEN;
    } else if ( detached == RAMDISK_BACKUP_DETACHED_SHARED ) {
        st = RAMDISK_FILE_SHARED;
    } else if ( detached ) {
        st = RAMDISK_FILE_SNAPSHOT;
    } else {
        st = RAMDISK_FILE_WRITTEN;
    };
    if ( path ) *path = ramdisk_writer_path ( w );
    return st;
}


void ramdisk_std_set_external_discard ( int discard ) {
    if ( !g_ramdisk.std.ext_filepath ) return;
    s_ext_discard = discard ? 1 : 0;
    /* co se změnilo za ochrany, se zahodí (bloky by se jinak zapsaly po vypnutí) */
    if ( s_ext_discard ) ramdisk_ext_dirty_clear ( );
    /* overlay bez zápisu soubor nedrží (E25 P2) */
    ramdisk_writers_sync ( );
}


void ramdisk_std_set_external_writeback ( int single_page, unsigned timeout_frames ) {
    s_ext_single_page = single_page ? 1 : 0;
    s_ext_timeout_frames = timeout_frames ? timeout_frames : RAMDISK_EXT_TIMEOUT_FRAMES;
    s_ext_page = ( (size_t) g_ramdisk.std.bank << 16 | g_ramdisk.std.offset ) / RAMDISK_EXT_BLK;
}


/**
 * @brief Zapíše jeden blok overlay do jeho obrazu (zápis na SD karty: ukončí osu historie).
 *
 * Chybu (otevření, posun, zápis i zavření) ohlásí jednou do dalšího
 * úspěšného zápisu (g_warning).
 * @param blk Číslo bloku.
 * @return 1 zapsáno (nebo Read-only SD karty), 0 chyba.
 * @pre Overlay připojený (volá se jen s bitmapou změněných bloků).
 */
static int ramdisk_ext_write_block ( size_t blk ) {
    if ( RAMDISK_EXT_NO_WRITE ) return 1;  /* Read-only SD karty, druhý zapisovatel: nic na hostitele */
    replay_hist_note_cut ( "unicard_sd" );
    FILE *fp = g_fopen ( g_ramdisk.std.ext_filepath, "r+b" );
    int ok = 0;
    if ( fp ) {
        ok = ( 0 == fseek ( fp, (long) ( blk * RAMDISK_EXT_BLK ), SEEK_SET ) )
            && ( RAMDISK_EXT_BLK == fwrite ( &g_ramdisk.std.ext.memory[blk * RAMDISK_EXT_BLK], 1, RAMDISK_EXT_BLK, fp ) );
        if ( fclose ( fp ) != 0 ) ok = 0;
    };
    if ( !ok && !s_ext_error_reported ) {
        g_warning ( "RAM disk: cannot write block %u of '%s' (it stays changed and is written later)",
                    (unsigned) blk, g_ramdisk.std.ext_filepath );
    };
    s_ext_error_reported = !ok;
    return ok;
}


/**
 * @brief Zapíše první změněný blok overlay.
 *
 * Příznak změny se smaže až po úspěšném zápisu; při chybě blok zůstane
 * změněný (zapíše se při dalším pokusu nebo uložení celého obrazu).
 * @return 1 = blok zapsán, 0 = žádný změněný blok nebyl, -1 = zápis selhal.
 */
static int ramdisk_ext_flush_one ( void ) {
    for ( size_t i = 0; i < s_ext_dirty_len; i++ ) {
        if ( !s_ext_dirty[i] ) continue;
        for ( unsigned b = 0; b < 8; b++ ) {
            if ( s_ext_dirty[i] & ( 1u << b ) ) {
                if ( !ramdisk_ext_write_block ( i * 8 + b ) ) return -1;
                s_ext_dirty[i] &= (uint8_t) ~( 1u << b );
                return 1;
            }
        }
    }
    return 0;
}


void ramdisk_on_screen_done ( void ) {
    if ( s_ext_detach_pending ) ramdisk_ext_finish_detach ( );
    if ( !s_ext_timeout && !s_ext_flushing ) return;
    /* rdc_timeout: odpočet, po vypršení jeden změněný blok za snímek */
    if ( s_ext_timeout && --s_ext_timeout == 0 ) s_ext_flushing = 1;
    if ( !s_ext_flushing || !g_ramdisk.std.ext_filepath || !g_ramdisk.std.ext.memory ) return;
    int r = ramdisk_ext_flush_one ( );
    if ( r == 0 ) {
        s_ext_flushing = 0;
    } else if ( r < 0 ) {
        /* chyba: další pokus po novém odpočtu (ne v každém snímku) */
        s_ext_flushing = 0;
        s_ext_timeout = s_ext_timeout_frames;
    };
}


const uint8_t* ramdisk_std_ext_state ( size_t *mem_len, size_t *dirty_len, unsigned *timeout, int *flushing,
                                      size_t *page ) {
    if ( !g_ramdisk.std.ext_filepath || !g_ramdisk.std.ext.memory || !s_ext_dirty
         || ( g_ramdisk.std.ext.type & RAMDISK_IS_READONLY ) ) return NULL;
    *mem_len = ramdisk_medium_len ( &g_ramdisk.std.ext );
    *dirty_len = s_ext_dirty_len;
    *timeout = s_ext_timeout;
    *flushing = s_ext_flushing;
    *page = s_ext_page;
    return s_ext_dirty;
}


int ramdisk_std_ext_restore ( const char *host_path, const uint8_t *mem, size_t mem_len,
                              const uint8_t *dirty, size_t dirty_len, unsigned timeout, int flushing, long page ) {
    if ( !g_ramdisk.std.ext_filepath || !g_ramdisk.std.ext.memory || !s_ext_dirty
         || ( g_ramdisk.std.ext.type & RAMDISK_IS_READONLY ) ) return 0;
    if ( g_strcmp0 ( host_path, g_ramdisk.std.ext_filepath ) != 0 ) return 0;
    size_t cur_len = ramdisk_medium_len ( &g_ramdisk.std.ext );
    if ( !mem || mem_len != cur_len || dirty_len != s_ext_dirty_len ) return 0;
    /* blok ke zpětnému zápisu: změněný při uložení, změněný teď (obraz na
     * hostiteli ho nemá) nebo s jiným obsahem než teď (obraz má mezitím
     * zapsaný pozdější obsah); obraz pak po odpočtu dorovná paměť */
    int any = 0;
    for ( size_t blk = 0; blk < dirty_len * 8; blk++ ) {
        uint8_t bit = (uint8_t) ( 1u << ( blk % 8 ) );
        size_t off = blk * RAMDISK_EXT_BLK;
        int d = ( dirty && ( dirty[blk / 8] & bit ) ) || ( s_ext_dirty[blk / 8] & bit )
            || memcmp ( &g_ramdisk.std.ext.memory[off], &mem[off], RAMDISK_EXT_BLK ) != 0;
        if ( d ) {
            s_ext_dirty[blk / 8] |= bit;
            any = 1;
        } else {
            s_ext_dirty[blk / 8] &= (uint8_t) ~bit;
        };
    };
    memcpy ( g_ramdisk.std.ext.memory, mem, cur_len );
    /* stránka "v bufferu karty" (režim jedné stránky, 0.26; R03b): ze
     * snapshotu, starší snapshot ji nemá - pak podle obnovené adresy RAM
     * disku jako po ramdisk_std_set_external_writeback() */
    if ( page >= 0 && (size_t) page < dirty_len * 8 ) {
        s_ext_page = (size_t) page;
    } else {
        s_ext_page = ( ( (size_t) g_ramdisk.std.bank << 16 | g_ramdisk.std.offset ) / RAMDISK_EXT_BLK ) % ( dirty_len * 8 );
    };
    s_ext_timeout = timeout;
    s_ext_flushing = flushing ? 1 : 0;
    if ( any && !s_ext_timeout && !s_ext_flushing ) s_ext_timeout = s_ext_timeout_frames;
    if ( !any ) {
        s_ext_timeout = 0;
        s_ext_flushing = 0;
    };
    return 1;
}


void ramdisk_std_flush_external ( void ) {
    if ( !g_ramdisk.std.ext_filepath || !g_ramdisk.std.ext.memory || !s_ext_dirty ) return;
    int r;
    /* chyba ukončí smyčku (žádné nekonečné opakování); změněné bloky zůstanou */
    while ( ( r = ramdisk_ext_flush_one ( ) ) > 0 ) {
    };
    s_ext_timeout = ( r < 0 ) ? s_ext_timeout_frames : 0;
    s_ext_flushing = 0;
}


/**
 * @brief Zapíše paměť overlay zpět do jeho obrazu bez zkrácení souboru.
 *
 * Zapisuje jen `g_ramdisk.std.ext.memory` s geometrií `ext` do
 * `ext_filepath`; záložní soubor uživatele odsud zapsat nejde (E23).
 * Obraz karty může být delší než (maska + 1) x 64 KB: zapíše se jen začátek,
 * zbytek souboru zůstane. Změněné bloky se zahodí jen po úplném úspěchu
 * (otevření, celý zápis i fclose, R07); při chybě zůstanou, chyba se ohlásí
 * (g_warning, jednou do dalšího úspěšného zápisu) a naplánuje se nový
 * odpočet (další pokus po blocích). Overlay jen pro čtení (ROM) a overlay
 * bez paměti se nezapisují. Každý pokus o zápis na SD karty ukončí osu
 * historie (replay_hist_note_cut() `unicard_sd`, E23c C2) jako zápis bloku
 * (ramdisk_ext_write_block()): platí pro všechny volající (výměna obrazu,
 * odpojení, uvolnění portů Peziku, ukončení) bez ohledu na to, zda řez
 * ohlásil už zásah, který zápis vyvolal.
 * @return 1 uloženo (nebo není co ukládat, nebo Read-only SD karty, obsah
 *         jen v paměti), 0 chyba.
 */
static int ramdisk_std_save_external ( void ) {
    if ( !g_ramdisk.std.ext_filepath || !g_ramdisk.std.ext.memory || g_ramdisk.std.ext.type != RAMDISK_TYPE_SRAM ) {
        return 1;
    };
    if ( RAMDISK_EXT_NO_WRITE ) {
        /* Read-only SD karty, druhý zapisovatel souboru (E25 P2): obsah
         * zůstane jen v paměti */
        ramdisk_ext_dirty_clear ( );
        return 1;
    };
    size_t ramdisk_size = ramdisk_medium_len ( &g_ramdisk.std.ext );
    /* zápis na SD karty: krok zpět přes něj by přepsal novější obsah SD */
    replay_hist_note_cut ( "unicard_sd" );
    FILE *fp = g_fopen ( g_ramdisk.std.ext_filepath, "r+b" );
    int ok = 0;
    if ( fp ) {
        ok = ( fwrite ( g_ramdisk.std.ext.memory, 1, ramdisk_size, fp ) == ramdisk_size );
        if ( fclose ( fp ) != 0 ) ok = 0;
    };
    if ( !ok ) {
        /* jednou do dalšího úspěšného zápisu (opakované odpojení zkouší po odpočtu) */
        if ( !s_ext_error_reported ) {
            g_warning ( "RAM disk: cannot save image '%s' (changed blocks stay in memory and are written later)",
                        g_ramdisk.std.ext_filepath );
        };
        s_ext_error_reported = 1;
        s_ext_flushing = 0;
        if ( ramdisk_ext_any_dirty ( ) ) s_ext_timeout = s_ext_timeout_frames;
        return 0;
    };
    s_ext_error_reported = 0;
    ramdisk_ext_dirty_clear ( );
    return 1;
}


/**
 * @brief Uloží uživatelské médium (SRAM) do záložního souboru uživatele.
 *
 * Jediná cesta k záložnímu souboru uživatele: paměť `user.memory`,
 * geometrie `user.size`, soubor `filepath`. Bez parametrů, aby se do
 * souboru uživatele nedala předat paměť nebo geometrie overlay (E23).
 * Odpojené médium, médium bez paměti a typy STD a ROM se neukládají.
 * Při výslovném zahození (media_unsaved_discarding()) se paměť, kterou
 * uložit nejde, zahodí: funkce vrátí 1 (řádek na stderr) a v témže zásahu
 * už médium znovu neukládá (media_unsaved_discarded()).
 * @return 1 = uloženo, nebo není co ukládat, nebo zahozeno; 0 = zápis
 *         selhal (ohlášeno přes baseui_error(), E26b R2; poslední selhání
 *         v media_unsaved_last()).
 */
static int ramdisk_std_user_save ( void ) {
    const st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
    if ( !u->connected || !u->memory || u->type != RAMDISK_TYPE_SRAM ) return 1;
    /* stav ze snapshotu se liší od svázaného nastavení (E23b B1), nebo
     * soubor zapisuje jiné médium (E25b): nezapisovat */
    if ( g_ramdisk.std.backup_detached ) return 1;
    /* prázdná cesta = bez zálohy, jako u zapisovatelů souboru
     * (ramdisk_writer_file_state(); E26c S5): cesta "" by vedla na
     * konfigurační adresář a uložení by selhalo vždy */
    if ( !g_ramdisk.std.filepath || !g_ramdisk.std.filepath[0] ) return 1;
    if ( media_unsaved_discarded ( MEDIA_UNSAVED_KIND_MZ1R18, 0 ) ) return 1;
    if ( ramdisk_save_backup_file ( u->memory, g_ramdisk.std.filepath, (unsigned) ramdisk_medium_len ( u ) ) ) return 1;
    media_unsaved_note_kind ( MEDIA_UNSAVED_KIND_MZ1R18, 0 );
    return media_unsaved_discard_failed ( MEDIA_UNSAVED_KIND_MZ1R18, 0, g_ramdisk.std.filepath ) ? 1 : 0;
}


int ramdisk_std_user_flush ( void ) {
    return ramdisk_std_user_save ( );
}


void ramdisk_std_user_config ( int *connected, en_RAMDISK_TYPE *type, en_RAMDISK_BANKMASK *size ) {
    if ( connected ) *connected = (int) g_ramdisk.std.user.connected;
    if ( type ) *type = g_ramdisk.std.user.type;
    if ( size ) *size = g_ramdisk.std.user.size;
}


void ramdisk_std_save ( void ) {
    /* konec programu: chybu ohlásil zápis, odmítnout nejde */
    ( void ) ramdisk_std_user_save ( );
    ( void ) ramdisk_std_save_external ( );
}


/**
 * @brief Zapisuje Pezik do své zálohy? (se zálohou a se svázanou zálohou)
 * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 * @return 1 = ano; 0 bez zálohy nebo se zálohou odpojenou snapshotem
 *         (E25 P-M) či ustoupením jinému zapisovateli souboru (E25b).
 */
static int ramdisk_pezik_writes_backup ( unsigned pezik_type ) {
    const st_RAMDISKPEZIK *p = &g_ramdisk.pezik[pezik_type];
    return ( p->backuped == PEZIK_BACKUPED_YES && !p->backup_detached ) ? 1 : 0;
}


/**
 * @brief Uloží paměť připojeného Peziku do zálohy, pokud do ní zapisuje.
 * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 * Při výslovném zahození (media_unsaved_discarding()) se paměť, kterou
 * uložit nejde, zahodí: funkce vrátí 1 (řádek na stderr) a v témže zásahu
 * už Pezik znovu neukládá (media_unsaved_discarded()).
 * @return 1 = uloženo, nebo není co ukládat (odpojený, bez paměti, bez
 *         zálohy, záloha odpojená), nebo zahozeno; 0 = zápis selhal
 *         (ohlášeno, E26b R2; poslední selhání v media_unsaved_last()).
 * @note Stav Peziku nemění.
 */
static int ramdisk_pezik_flush ( unsigned pezik_type ) {
    const st_RAMDISKPEZIK *p = &g_ramdisk.pezik[pezik_type];
    if ( !p->connected || !p->memory || !ramdisk_pezik_writes_backup ( pezik_type ) ) return 1;
    if ( !p->filepath || !p->filepath[0] ) return 1;    /* bez zálohy (E26c S5) */
    if ( media_unsaved_discarded ( MEDIA_UNSAVED_KIND_PEZIK, (int) pezik_type ) ) return 1;
    if ( ramdisk_save_backup_file ( p->memory, p->filepath, 8 * DEF_BANK_SIZE ) ) return 1;
    media_unsaved_note_kind ( MEDIA_UNSAVED_KIND_PEZIK, (int) pezik_type );
    return media_unsaved_discard_failed ( MEDIA_UNSAVED_KIND_PEZIK, (int) pezik_type, p->filepath ) ? 1 : 0;
}


void ramdisk_pezik_save ( unsigned pezik_type ) {
    /* konec programu: chybu ohlásil zápis, odmítnout nejde */
    ( void ) ramdisk_pezik_flush ( pezik_type );
}


/**
 * @brief Sváže zálohu s nynějším nastavením uživatele (výslovná volba, E23b B1).
 *
 * Volá se po každé výslovné změně (ramdisk_std_init(), ramdisk_std_disconnect()):
 * `bound` = připojení, typ a velikost `user`, `backup_detached` = 0.
 */
static void ramdisk_std_bind_backup ( void ) {
    g_ramdisk.std.bound.connected = g_ramdisk.std.user.connected;
    g_ramdisk.std.bound.type = g_ramdisk.std.user.type;
    g_ramdisk.std.bound.size = g_ramdisk.std.user.size;
    g_ramdisk.std.bound.memory = NULL;
    g_ramdisk.std.backup_detached = 0;
}


/* definice níž (odpojení bez ukládání) */
static void ramdisk_std_user_drop ( void );


int ramdisk_std_disconnect ( void ) {
    /* neuložená SRAM se nezahodí: výslovný zásah se odmítne (E26b R2) */
    if ( !ramdisk_std_user_save ( ) ) return 0;
    ramdisk_std_user_drop ( );
    return 1;
}


/**
 * @brief Ohlásí změnu svázání zálohy do logu a událostí MCP `ramdisk.backup_detached`.
 * @param detached Nový stav `backup_detached`.
 */
static void ramdisk_backup_binding_report ( int detached ) {
    const st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
    const st_RAMDISKMEDIUM *b = &g_ramdisk.std.bound;
    if ( detached ) {
        g_message ( "RAM disk: the snapshot set MZ-1R18 to connected=%u type=%d size=%uK, the settings have "
                    "connected=%u type=%d size=%uK; the backup file '%s' is not written until the settings change",
                    u->connected, (int) u->type, ( (unsigned) u->size + 1 ) * 64,
                    b->connected, (int) b->type, ( (unsigned) b->size + 1 ) * 64, g_ramdisk.std.filepath );
    } else {
        g_message ( "RAM disk: MZ-1R18 matches the settings again, reloaded from the backup file '%s'",
                    g_ramdisk.std.filepath );
    };
#ifdef RAMDISK_HAVE_EVENT_BUS
    if ( !event_bus_has_subscriber ( "ramdisk.backup_detached" ) ) return;
    JsonObject *o = json_object_new ( );
    json_object_set_boolean_member ( o, "detached", detached ? TRUE : FALSE );
    json_object_set_boolean_member ( o, "connected", u->connected ? TRUE : FALSE );
    json_object_set_int_member ( o, "type", (gint64) u->type );
    json_object_set_int_member ( o, "size_kb", ( (gint64) u->size + 1 ) * 64 );
    json_object_set_boolean_member ( o, "settings_connected", b->connected ? TRUE : FALSE );
    json_object_set_int_member ( o, "settings_type", (gint64) b->type );
    json_object_set_int_member ( o, "settings_size_kb", ( (gint64) b->size + 1 ) * 64 );
    event_bus_emit ( "ramdisk.backup_detached", o );
#endif
}


void ramdisk_std_load_backup_binding ( int snap_detached ) {
    /* záloha ustoupila jinému zapisovateli souboru (E25b): platí do
     * výslovné volby uživatele, snapshot ji nesváže */
    if ( g_ramdisk.std.backup_detached == RAMDISK_BACKUP_DETACHED_SHARED ) return;
    const st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
    const st_RAMDISKMEDIUM *b = &g_ramdisk.std.bound;
    int differs = ( u->connected != b->connected );
    if ( !differs && u->connected ) differs = ( u->type != b->type ) || ( u->size != b->size );
    int detached = ( snap_detached == 1 ) || differs;
    int was = g_ramdisk.std.backup_detached;
    if ( !detached && was && u->connected && u->memory && ( u->type & RAMDISK_IS_IN_FILE ) ) {
        /* paměť mezitím se souborem nesouhlasila: znovu ze zálohy; když ji
         * nejde přečíst, záloha zůstane odpojená (E27 N19) */
        if ( !ramdisk_load_backup_file ( u->memory, g_ramdisk.std.filepath, (unsigned) ramdisk_medium_len ( u ) ) ) {
            detached = RAMDISK_BACKUP_DETACHED_SNAPSHOT;
        };
    };
    g_ramdisk.std.backup_detached = detached;
    if ( detached != was ) {
        ramdisk_backup_binding_report ( detached );
        /* obsah znovu ze zálohy nebo záloha odpojená: nový předmět souhlasu */
        ramdisk_std_note_medium_change ( );
    };
}


/**
 * @brief Nastaví cestu záložního souboru uživatele (kopie řetězce).
 * @param path Nová cesta; smí být nezávislá kopie (ne g_ramdisk.std.filepath samotné).
 * @post g_ramdisk.std.filepath je nová alokace s obsahem `path`; identita
 *       souboru uživatele je zapomenutá (zjistí ji ramdisk_writers_sync()).
 */
static void ramdisk_std_set_filepath ( const char *path ) {
    char *copy = baseui_tools_mem_alloc0 ( strlen ( path ) + 1 );
    memcpy ( copy, path, strlen ( path ) + 1 );
    baseui_tools_mem_free ( g_ramdisk.std.filepath );
    g_ramdisk.std.filepath = copy;
    /* jiný soubor: zapisovatele určí ramdisk_writers_sync() znovu (E25 P2) */
    ramdisk_writer_forget ( RAMDISK_WRITER_USER );
    /* jiná cílová záloha: souhlas se zahozením vydaný dřív neplatí */
    ramdisk_std_note_medium_change ( );
}


int ramdisk_std_init ( int connect, en_RAMDISK_TYPE type, en_RAMDISK_BANKMASK size, char *filepath ) {

    DBGPRINTF ( DBGINF, "connect = %d, type = %d, bank_mask = 0x%02x, file = %s\n", connect, type, size, filepath );

    /* N10: vstup smí být g_ramdisk.std.filepath, který se níž nahradí;
     * proto nejdřív nezávislá kopie */
    char *path = g_strdup ( filepath ? filepath : "" );
    st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
    int load_failed = 0;

    if ( connect ) {
        /* nepovolena kombinace */
        if ( g_ramdisk.pezik [ RAMDISK_PEZIK_E8 ].connected ) {
            u->connected = RAMDISK_DISCONNECTED;
            ramdisk_std_note_medium_change ( );
            /* i odmítnutí je výsledkem výslovné volby: záloha svázaná
             * s odpojeným médiem (E23c C4), jinak by další snapshot
             * nastavil backup_detached podle staré volby */
            ramdisk_std_bind_backup ( );
            ramdisk_writers_sync ( );
            g_free ( path );
            return 1;
        };

        /* dosavadní SRAM do dosavadního souboru s dosavadní geometrií;
         * když to nejde, nic se nemění (E26b R2) */
        if ( !ramdisk_std_user_save ( ) ) {
            g_free ( path );
            return 0;
        };
        /* výslovná volba: zapisovatele souboru určit znovu (E25 P2) */
        ramdisk_writer_forget ( RAMDISK_WRITER_USER );

        size_t need = ( (size_t) size + 1 ) * DEF_BANK_SIZE;
        size_t have = u->memory ? ramdisk_medium_len ( u ) : 0;
        uint8_t *mem = realloc ( u->memory, need );
        if ( mem == NULL ) {
            fprintf ( stderr, "%s():%d - Could not allocate memory: %s\n", __func__, __LINE__, strerror ( errno ) );
            emulator_quit ( EXIT_FAILURE );
        };
        /* implicitni obsah nesmi byt 0x00 - jinak se pri bootu zacne nacitat program :) */
        /* TODO: radeji to jeste proverime */
        if ( need > have ) memset ( mem + have, 0xff, need - have );
        u->memory = mem;
        u->size = size;
        u->type = type;

        if ( u->type & RAMDISK_IS_IN_FILE ) {
            ramdisk_std_set_filepath ( path[0] ? path : RAMDISK_DEFAULT_FILENAME );
            /* Paměť patří dosavadnímu médiu (uložené výš): nový obsah je jen
             * záloha (E26 P-M2). Krátká nebo chybějící záloha dá zbytek FFh,
             * jinak by v něm zůstala data dosavadního souboru a příští
             * uložení by je zapsalo do nové zálohy. */
            memset ( u->memory, 0xff, need );
            load_failed = !ramdisk_load_backup_file ( u->memory, g_ramdisk.std.filepath, (unsigned) need );
        };

    } else {
        if ( !ramdisk_std_disconnect ( ) ) {
            g_free ( path );
            return 0;
        };
        u->size = size;
        u->type = type;
        ramdisk_std_set_filepath ( path );
    };
    u->connected = connect ? RAMDISK_CONNECTED : RAMDISK_DISCONNECTED;
    ramdisk_std_clamp_bank ( );
    /* výslovná volba uživatele: záloha je zase svázaná (E23b B1) */
    ramdisk_std_bind_backup ( );
    if ( load_failed ) {
        /* Zálohu nešlo přečíst (E27 N19; start z INI, zásah ji předčte
         * a odmítne se dřív): paměť se souborem nesouhlasí, do souboru se
         * nezapisuje až do výslovné volby, jinak by uložení přepsalo
         * nepřečtenou zálohu. */
        g_message ( "RAM disk: the MZ-1R18 backup file '%s' cannot be read; it is not written until the settings change",
                    g_ramdisk.std.filepath );
        g_ramdisk.std.backup_detached = RAMDISK_BACKUP_DETACHED_SNAPSHOT;
        ramdisk_backup_binding_report ( 1 );
    };
    /* jeden zapisovatel na soubor (E25 P2) */
    ramdisk_writers_sync ( );
    /* výslovná volba provedená (obsah ze zálohy, typ, velikost, připojení):
     * souhlas se zahozením vydaný dřív neplatí */
    ramdisk_std_note_medium_change ( );
    g_free ( path );
    return 1;
}


int ramdisk_std_attach_external ( const char *host_path, unsigned mask, int readonly ) {
    if ( !host_path || !host_path[0] ) return 0;
    if ( g_ramdisk.pezik [ RAMDISK_PEZIK_E8 ].connected ) return 0;
    mask &= 0xff;
    size_t need = ( (size_t) mask + 1 ) * DEF_BANK_SIZE;
    /* Dosavadní overlay se uloží (celý) dřív, než se nový přečte (N04;
     * 0.37 emu_RAMDISC_init volá rdc_flush_all před novou inicializací):
     * MOUNT 4 téhož obrazu tak přečte aktuální data. Když uložení selže,
     * dosavadní overlay zůstane aktivní beze změny (R07, invariant 4). */
    if ( !ramdisk_std_save_external ( ) ) return 0;
    uint8_t *mem = malloc ( need );
    if ( !mem ) return 0;
    memset ( mem, 0xff, need );
    FILE *fp = g_fopen ( host_path, "rb" );
    if ( !fp ) {
        free ( mem );
        return 0;
    };
    /* N11: krátký obraz je platný (zbytek FFh), chyba I/O ne: dosavadní
     * médium zůstane */
    size_t got = fread ( mem, 1, need, fp );
    ( void ) got;   /* počet nerozhoduje; chybu čtení pozná ferror() */
    int read_err = ferror ( fp );
    if ( fclose ( fp ) != 0 ) read_err = 1;
    if ( read_err ) {
        free ( mem );
        return 0;
    };

    /* dosavadní overlay (uložený výše) se zahodí; uživatelské médium zůstane */
    if ( g_ramdisk.std.ext_filepath ) ramdisk_ext_free ( );
    g_ramdisk.std.ext.memory = mem;
    g_ramdisk.std.ext.size = (en_RAMDISK_BANKMASK) mask;
    g_ramdisk.std.ext.type = ( readonly == 1 ) ? RAMDISK_TYPE_ROM : RAMDISK_TYPE_SRAM;
    g_ramdisk.std.ext.connected = RAMDISK_CONNECTED;
    g_ramdisk.std.ext_filepath = g_strdup ( host_path );
    g_ramdisk.std.bank = 0;
    g_ramdisk.std.offset = 0;
    ramdisk_ext_dirty_free ( );
    s_ext_dirty_len = need / RAMDISK_EXT_BLK / 8;
    s_ext_dirty = g_malloc0 ( s_ext_dirty_len );
    /* Read-only SD: overlay bez zápisu už od připojení, soubor nedrží (E25b) */
    s_ext_discard = ( readonly == RAMDISK_EXT_ATTACH_DISCARD ) ? 1 : 0;
    /* nový obraz: kolizi souboru vyřeší ramdisk_writers_sync() (E25 P2, E25b) */
    ramdisk_writer_forget ( RAMDISK_WRITER_EXT );
    ramdisk_writers_sync ( );
    return 1;
}


int ramdisk_std_detach_external ( void ) {
    if ( !g_ramdisk.std.ext_filepath ) return 1;
    if ( !ramdisk_std_save_external ( ) ) {
        /* změny nejde uložit: overlay zůstane aktivní se změněnými bloky
         * (další pokus po odpočtu, chyba ohlášená); odpojení dokončí
         * ramdisk_on_screen_done() po zápisu (R07) */
        s_ext_detach_pending = 1;
        return 0;
    };
    /* aktivním médiem je zase uživatelské, beze změny (E23 invariant 3) */
    ramdisk_ext_free ( );
    return 1;
}


/**
 * @brief Dokončí odpojení overlay, které čeká na odložený zápis (E21 R07).
 *
 * Volá se na konci snímku s nastaveným s_ext_detach_pending. Dokud zůstává
 * změněný blok nebo běží odpočet či zápis po blocích, nedělá nic (odložený
 * zápis v ramdisk_on_screen_done() běží dál). Pak zkusí odpojení znovu
 * (ramdisk_std_detach_external(): uložení celého obrazu a uvolnění overlay)
 * pod device_state_lock() (UI čte RAM disk pod týmž zámkem); když uložení
 * znovu selže, další pokus až po novém odpočtu. Pokus ukončí osu historie
 * (`unicard_sd`, jako zápis obrazu).
 * @pre Emu vlákno, konec snímku (mimo instrukci CPU).
 */
static void ramdisk_ext_finish_detach ( void ) {
    if ( !g_ramdisk.std.ext_filepath ) {
        s_ext_detach_pending = 0;
        return;
    };
    if ( s_ext_timeout || s_ext_flushing || ramdisk_ext_any_dirty ( ) ) return;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    replay_hist_note_cut ( "unicard_sd" );
    if ( !ramdisk_std_detach_external ( ) ) s_ext_timeout = s_ext_timeout_frames;
    if ( took_lock ) device_state_unlock ( );
}


int ramdisk_std_yield_external ( void ) {
    if ( !g_ramdisk.std.ext_filepath ) return 1;
    if ( !ramdisk_std_save_external ( ) ) return 0;
    ramdisk_ext_free ( );
    return 1;
}


int ramdisk_std_presave_external ( void ) {
    return ramdisk_std_save_external ( );
}


void ramdisk_std_yield_external_presaved ( void ) {
    if ( g_ramdisk.std.ext_filepath ) ramdisk_ext_free ( );
}


int ramdisk_std_detach_pending ( void ) {
    return s_ext_detach_pending;
}


void ramdisk_std_load_pending_detach ( int pending, const char *host_path ) {
    s_ext_detach_pending = ( pending && host_path && g_ramdisk.std.ext_filepath
                             && g_strcmp0 ( host_path, g_ramdisk.std.ext_filepath ) == 0 ) ? 1 : 0;
}


void ramdisk_fit_buffers_after_load ( en_RAMDISK_BANKMASK std_alloc_size ) {

    /* snapshot přepsal připojení, geometrii a (u MZ-1R18) obsah: souhlas se
     * zahozením vydaný před načtením neplatí pro žádný RAM disk */
    ramdisk_std_note_medium_change ( );
    ramdisk_pezik_note_medium_change ( RAMDISK_PEZIK_68 );
    ramdisk_pezik_note_medium_change ( RAMDISK_PEZIK_E8 );

    st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
    size_t need = ramdisk_medium_len ( u );

    if ( u->memory == NULL ) {
        if ( u->connected ) {
            u->memory = malloc ( need );
            if ( u->memory == NULL ) {
                fprintf ( stderr, "%s():%d - Could not allocate memory: %s\n", __func__, __LINE__, strerror ( errno ) );
                emulator_quit ( EXIT_FAILURE );
            };
            memset ( u->memory, 0xff, need );
        };
    } else {
        size_t have = ( (size_t) std_alloc_size + 1 ) * DEF_BANK_SIZE;
        if ( need != have ) {
            uint8_t *mem = realloc ( u->memory, need );
            if ( mem == NULL ) {
                fprintf ( stderr, "%s():%d - Could not allocate memory: %s\n", __func__, __LINE__, strerror ( errno ) );
                emulator_quit ( EXIT_FAILURE );
            };
            if ( need > have ) {
                memset ( mem + have, 0xff, need - have );
            };
            u->memory = mem;
        };
    };
    ramdisk_std_clamp_bank ( );

    for ( int i = 0; i < 2; i++ ) {
        if ( ( g_ramdisk.pezik [ i ].connected ) && ( g_ramdisk.pezik [ i ].memory == NULL ) ) {
            unsigned ramdisk_size = 8 * DEF_BANK_SIZE;
            g_ramdisk.pezik [ i ].memory = malloc ( ramdisk_size );
            if ( g_ramdisk.pezik [ i ].memory == NULL ) {
                fprintf ( stderr, "%s():%d - Could not allocate memory: %s\n", __func__, __LINE__, strerror ( errno ) );
                emulator_quit ( EXIT_FAILURE );
            };
            memset ( g_ramdisk.pezik [ i ].memory, 0xff, ramdisk_size );
        };
    };
}


/**
 * @brief Odpojí Pezik a uvolní paměť bez ukládání.
 *
 * Pro cesty, které odmítnout nejde (smíření po snapshotu; uložení před
 * tím zkouší ramdisk_pezik_flush() a chybu jen ohlásí), pro
 * ramdisk_pezik_release() po úspěšném uložení a pro druhou fázi zásahu,
 * který média uložil předem (ramdisk_disconnect_all_presaved(),
 * ramdisk_pezik_init_presaved(), E26c).
 * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 * @post Pezik odpojený bez paměti.
 */
static void ramdisk_pezik_drop ( int pezik_type ) {
    free ( g_ramdisk.pezik [ pezik_type ].memory );
    g_ramdisk.pezik [ pezik_type ].memory = NULL;
    g_ramdisk.pezik [ pezik_type ].connected = RAMDISK_DISCONNECTED;
    ramdisk_pezik_note_medium_change ( pezik_type );
}


/**
 * @brief Odpojí Pezik bez svázání zálohy (výslovná volba i smíření po snapshotu).
 *
 * Paměť se zapíše do zálohy jen tehdy, když do ní Pezik zapisuje
 * (ramdisk_pezik_writes_backup(): ne se zálohou odpojenou snapshotem,
 * E25 P-M, ne jako druhý zapisovatel souboru, E25 P2); pak se uvolní.
 * Když zápis selže, Pezik zůstane připojený i s pamětí (E26b R2).
 * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 * @return 1 = odpojený (nebo už byl); 0 = zápis zálohy selhal, nic se nezměnilo.
 * @post Při 1 Pezik odpojený bez paměti.
 */
static int ramdisk_pezik_release ( int pezik_type ) {

    if ( RAMDISK_DISCONNECTED == g_ramdisk.pezik [ pezik_type ].connected ) return 1;
    if ( !ramdisk_pezik_flush ( (unsigned) pezik_type ) ) return 0;
    ramdisk_pezik_drop ( pezik_type );
    return 1;
}


/**
 * @brief Sváže zálohu Peziku s nynějším připojením (výslovná volba, E25 P-M).
 * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 * @post `bound_connected` = `connected`, `backup_detached` = 0.
 */
static void ramdisk_pezik_bind_backup ( int pezik_type ) {
    st_RAMDISKPEZIK *p = &g_ramdisk.pezik[pezik_type];
    p->bound_connected = p->connected;
    p->backup_detached = 0;
}


int ramdisk_pezik_disconnect ( int pezik_type ) {
    /* neuložená paměť se nezahodí: výslovný zásah se odmítne (E26b R2) */
    if ( !ramdisk_pezik_release ( pezik_type ) ) return 0;
    ramdisk_pezik_bind_backup ( pezik_type );
    ramdisk_writers_sync ( );
    return 1;
}


/**
 * @brief Odpojí uživatelské MZ-1R18 bez ukládání (paměť uložená předem).
 * @post `user.connected` = 0, `user.memory` NULL, záloha svázaná, zapisovatelé určení znovu.
 */
static void ramdisk_std_user_drop ( void ) {
    st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
    free ( u->memory );
    u->memory = NULL;
    u->connected = RAMDISK_DISCONNECTED;
    ramdisk_std_note_medium_change ( );
    ramdisk_std_bind_backup ( );
    ramdisk_writers_sync ( );
}


void ramdisk_std_disconnect_presaved ( void ) {
    ramdisk_std_user_drop ( );
}


void ramdisk_disconnect_all_presaved ( void ) {
    ramdisk_pezik_drop ( RAMDISK_PEZIK_E8 );
    ramdisk_pezik_bind_backup ( RAMDISK_PEZIK_E8 );
    ramdisk_pezik_drop ( RAMDISK_PEZIK_68 );
    ramdisk_pezik_bind_backup ( RAMDISK_PEZIK_68 );
    ramdisk_std_user_drop ( );
}


int ramdisk_flush_user_media ( void ) {
    int ok = ramdisk_pezik_flush ( RAMDISK_PEZIK_E8 );
    if ( ok ) ok = ramdisk_pezik_flush ( RAMDISK_PEZIK_68 );
    if ( ok ) ok = ramdisk_std_user_save ( );
    return ok;
}


int ramdisk_disconnect_all ( void ) {
    /* uložení předem, odpojení bez dalšího ukládání: když některé uložení
     * selže, nic se neodpojí (E26b R2, E26c) */
    if ( !ramdisk_flush_user_media ( ) ) return 0;
    ramdisk_disconnect_all_presaved ( );
    return 1;
}


/**
 * @brief Záloha Peziku při posledním připojení nešla přečíst (E27 N19).
 *
 * Nastaví ji ramdisk_pezik_attach() nebo nové načtení v ramdisk_pezik_connect();
 * ramdisk_pezik_connect() podle ní zálohu po svázání odpojí a vynuluje ji.
 */
static int s_pezik_load_failed[2];

/**
 * @brief Připojí Pezik bez svázání zálohy (paměť FFh, se zálohou ze souboru).
 *
 * Pezik 0E8h odmítne s uživatelským MZ-1R18 a s overlay, který nejde
 * uvolnit (ramdisk_std_yield_external(), E23b B4). Připojený Pezik nemění.
 * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 */

static void ramdisk_pezik_attach ( int pezik_type ) {

    if ( RAMDISK_CONNECTED == g_ramdisk.pezik [ pezik_type ].connected ) return;

    if ( pezik_type == RAMDISK_PEZIK_E8 ) {
        /* nepovolena kombinace s uživatelským MZ-1R18; overlay karty porty
         * uvolní (E23b B4), jinak Pezik zůstane odpojený */
        if ( RAMDISK_TEST_USER_CONNECTED || !ramdisk_std_yield_external ( ) ) {
            g_ramdisk.pezik [ RAMDISK_PEZIK_E8 ]. connected = RAMDISK_DISCONNECTED;
            return;
        };
    };

    unsigned ramdisk_size = 8 * DEF_BANK_SIZE;

    if ( g_ramdisk.pezik [ pezik_type ].memory == NULL ) {
        g_ramdisk.pezik [ pezik_type ].memory = malloc ( ramdisk_size );

        if ( g_ramdisk.pezik [ pezik_type ].memory == NULL ) {
            fprintf ( stderr, "%s():%d - Could not allocate memory: %s\n", __func__, __LINE__, strerror ( errno ) );
            emulator_quit ( EXIT_FAILURE );
        };
    };

    memset ( g_ramdisk.pezik [ pezik_type ].memory, 0xff, ramdisk_size );

    if ( PEZIK_BACKUPED_YES == g_ramdisk.pezik [ pezik_type ].backuped ) {
        if ( !ramdisk_load_backup_file ( g_ramdisk.pezik [ pezik_type ].memory, g_ramdisk.pezik [ pezik_type ].filepath, ramdisk_size ) ) {
            s_pezik_load_failed[pezik_type] = 1;
        };
    };

    g_ramdisk.pezik [ pezik_type ].connected = RAMDISK_CONNECTED;
    ramdisk_pezik_note_medium_change ( pezik_type );
}


/* definice níž (hlášení svázání zálohy) */
static void ramdisk_pezik_binding_report ( int pezik_type, int detached );

void ramdisk_pezik_connect ( int pezik_type ) {
    st_RAMDISKPEZIK *p = &g_ramdisk.pezik[pezik_type];
    s_pezik_load_failed[pezik_type] = 0;
    if ( p->connected && p->backup_detached && p->memory && p->backuped == PEZIK_BACKUPED_YES ) {
        /* připojený snapshotem: paměť se souborem nesouhlasí, výslovná
         * volba ji načte ze zálohy (jako ramdisk_std_init(), E25 P-M);
         * nečitelná záloha paměť nezmění a zůstane odpojená (E27 N19) */
        unsigned ramdisk_size = 8 * DEF_BANK_SIZE;
        uint8_t *tmp = g_malloc ( ramdisk_size );
        memset ( tmp, 0xff, ramdisk_size );
        if ( ramdisk_load_backup_file ( tmp, p->filepath, ramdisk_size ) ) {
            memcpy ( p->memory, tmp, ramdisk_size );
        } else {
            s_pezik_load_failed[pezik_type] = 1;
        };
        g_free ( tmp );
    };
    ramdisk_pezik_attach ( pezik_type );
    ramdisk_pezik_bind_backup ( pezik_type );
    if ( s_pezik_load_failed[pezik_type] ) {
        /* Zálohu nešlo přečíst (E27 N19; start z INI, zásah z menu ji
         * předčte a odmítne se dřív): do souboru se nezapisuje až do
         * výslovné volby, jinak by uložení přepsalo nepřečtenou zálohu. */
        s_pezik_load_failed[pezik_type] = 0;
        g_message ( "RAM disk: the Pezik backup file '%s' cannot be read; it is not written until the settings change",
                    p->filepath );
        p->backup_detached = RAMDISK_BACKUP_DETACHED_SNAPSHOT;
        ramdisk_pezik_binding_report ( pezik_type, 1 );
    };
    ramdisk_writers_sync ( );
    /* výslovné připojení (i znovu ze zálohy): souhlas se zahozením vydaný dřív neplatí */
    ramdisk_pezik_note_medium_change ( pezik_type );
}


int ramdisk_pezik_init_saves ( int pezik_type, int connect, int backuped, const char *filepath ) {
    const st_RAMDISKPEZIK *p = &g_ramdisk.pezik[pezik_type];
    if ( !p->connected ) return 0;
    if ( !connect ) return 1;
    int new_backuped = ( filepath && filepath[0] ) ? backuped : PEZIK_BACKUPED_NO;
    /* Připojený Pezik dostává jinou zálohu (E26 P-M2, chyba i ve 2.0.7):
     * paměť patří dosavadní záloze A a odpojí se (uložená do A podle
     * pravidel zálohy); nové připojení načte data zálohy B. */
    return ( new_backuped == PEZIK_BACKUPED_YES )
           && ( ( p->backuped != PEZIK_BACKUPED_YES ) || !p->filepath || strcmp ( p->filepath, filepath ) != 0 );
}


int ramdisk_pezik_init_flushes ( int pezik_type, int connect, int backuped, const char *filepath ) {
    if ( ramdisk_pezik_init_saves ( pezik_type, connect, backuped, filepath ) ) return 1;
    /* Připojený Pezik, který zapisuje do zálohy, po změně zálohu
     * nepoužívá (se zálohou -> bez zálohy, prázdná cesta): paměť zůstane,
     * ale do dosavadní zálohy se už neuloží. Uloží se proto předem. Dřív
     * (i 2.0.7) se poslední změny ztratily. */
    const st_RAMDISKPEZIK *p = &g_ramdisk.pezik[pezik_type];
    if ( !p->connected || !connect || !ramdisk_pezik_writes_backup ( (unsigned) pezik_type ) ) return 0;
    const int new_backuped = ( filepath && filepath[0] ) ? backuped : PEZIK_BACKUPED_NO;
    return ( new_backuped != PEZIK_BACKUPED_YES ) ? 1 : 0;
}


int ramdisk_pezik_flush_backup ( int pezik_type ) {
    return ramdisk_pezik_flush ( (unsigned) pezik_type );
}


int ramdisk_pezik_init ( int pezik_type, int connect, int portmask, int backuped, char *filepath ) {
    /* uložení předem: když selže, nic se nemění (E26b R2, E26c) */
    if ( ramdisk_pezik_init_flushes ( pezik_type, connect, backuped, filepath ) && !ramdisk_pezik_flush ( (unsigned) pezik_type ) ) {
        return 0;
    };
    ramdisk_pezik_init_presaved ( pezik_type, connect, portmask, backuped, filepath );
    return 1;
}


void ramdisk_pezik_init_presaved ( int pezik_type, int connect, int portmask, int backuped, char *filepath ) {

    /* Odpojení bez ukládání: paměť uložil volající předem (E26c). Bez toho
     * by se paměť dosavadní zálohy A při příštím uložení zapsala do B. */
    if ( ramdisk_pezik_init_saves ( pezik_type, connect, backuped, filepath ) ) {
        ramdisk_pezik_drop ( pezik_type );
    };

    g_ramdisk.pezik [ pezik_type ].portmask = portmask;

    unsigned len = strlen ( filepath );

    if ( len ) {
        g_ramdisk.pezik [ pezik_type ].backuped = backuped;
    } else {
        g_ramdisk.pezik [ pezik_type ].backuped = PEZIK_BACKUPED_NO;
    };

    len++;

    g_ramdisk.pezik[pezik_type].filepath = (char*) baseui_tools_mem_realloc ( g_ramdisk.pezik[pezik_type].filepath, len );

    strncpy ( g_ramdisk.pezik[pezik_type].filepath, filepath, len );

    /* záloha nebo cesta se mohla změnit: zapisovatele určit znovu (E25 P2) */
    ramdisk_writer_forget ( RAMDISK_WRITER_PEZIK_68 + pezik_type );

    if ( connect ) {
        ramdisk_pezik_connect ( pezik_type );
    } else {
        ramdisk_pezik_bind_backup ( pezik_type );
        ramdisk_writers_sync ( );
    };
    /* nastavení zálohy (cesta, se zálohou / bez) provedené: souhlas se
     * zahozením vydaný dřív neplatí */
    ramdisk_pezik_note_medium_change ( pezik_type );
}


/**
 * @brief Ohlásí změnu svázání zálohy Peziku (log, událost MCP `ramdisk.backup_detached`).
 * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 * @param detached Nový stav `backup_detached`.
 */
static void ramdisk_pezik_binding_report ( int pezik_type, int detached ) {
    const st_RAMDISKPEZIK *p = &g_ramdisk.pezik[pezik_type];
    const char *name = ( pezik_type == RAMDISK_PEZIK_E8 ) ? "E8h" : "68h";
    if ( detached ) {
        g_message ( "RAM disk: the snapshot set Pezik %s to connected=%u, the settings have connected=%u; "
                    "the backup file '%s' is not written until the settings change",
                    name, p->connected, p->bound_connected, p->filepath );
    } else {
        g_message ( "RAM disk: Pezik %s matches the settings again (backup file '%s')", name, p->filepath );
    };
#ifdef RAMDISK_HAVE_EVENT_BUS
    if ( !event_bus_has_subscriber ( "ramdisk.backup_detached" ) ) return;
    JsonObject *o = json_object_new ( );
    json_object_set_string_member ( o, "device", ( pezik_type == RAMDISK_PEZIK_E8 ) ? "pezik_e8" : "pezik_68" );
    json_object_set_boolean_member ( o, "detached", detached ? TRUE : FALSE );
    json_object_set_boolean_member ( o, "connected", p->connected ? TRUE : FALSE );
    json_object_set_boolean_member ( o, "settings_connected", p->bound_connected ? TRUE : FALSE );
    event_bus_emit ( "ramdisk.backup_detached", o );
#endif
}


void ramdisk_pezik_load_backup_binding ( int pezik_type, int snap_detached ) {
    st_RAMDISKPEZIK *p = &g_ramdisk.pezik[pezik_type];
    /* záloha ustoupila jinému zapisovateli souboru (E25b): do výslovné volby */
    if ( p->backup_detached == RAMDISK_BACKUP_DETACHED_SHARED ) return;
    int detached = ( snap_detached == 1 ) || ( p->connected != p->bound_connected );
    int was = p->backup_detached;
    if ( !detached && was && p->connected && p->memory && p->backuped == PEZIK_BACKUPED_YES ) {
        /* paměť mezitím se souborem nesouhlasila: znovu ze zálohy;
         * nečitelná záloha paměť ze snapshotu nezmění a zůstane odpojená
         * (E27 N19) */
        unsigned ramdisk_size = 8 * DEF_BANK_SIZE;
        uint8_t *tmp = g_malloc ( ramdisk_size );
        memset ( tmp, 0xff, ramdisk_size );
        if ( ramdisk_load_backup_file ( tmp, p->filepath, ramdisk_size ) ) {
            memcpy ( p->memory, tmp, ramdisk_size );
        } else {
            detached = RAMDISK_BACKUP_DETACHED_SNAPSHOT;
        };
        g_free ( tmp );
    };
    p->backup_detached = detached;
    if ( detached != was ) {
        ramdisk_pezik_binding_report ( pezik_type, detached );
        /* obsah znovu ze zálohy nebo záloha odpojená: nový předmět souhlasu */
        ramdisk_pezik_note_medium_change ( pezik_type );
    };
}


void ramdisk_after_snapshot_load ( void ) {
    st_RAMDISKPEZIK *e8 = &g_ramdisk.pezik[RAMDISK_PEZIK_E8];
    if ( e8->connected ) {
        /* Pezik 0E8h a MZ-1R18 na stejných portech: pravidla přechodu
         * ramdisk_pezik_connect() (E25 N14) */
        int keep = 1;
        if ( RAMDISK_TEST_USER_CONNECTED ) {
            g_warning ( "RAM disk: the snapshot connects Pezik E8h together with the MZ-1R18 RAM disk; "
                        "Pezik E8h stays disconnected" );
            keep = 0;
        } else if ( g_ramdisk.std.ext_filepath ) {
            /* overlay karty porty uvolní a uloží neuložené bloky (E23b B4) */
            if ( ramdisk_std_yield_external ( ) ) {
                g_warning ( "RAM disk: the snapshot connects Pezik E8h; the RAM disk of the Unicard card "
                            "is saved and disconnected" );
            } else {
                g_warning ( "RAM disk: the snapshot connects Pezik E8h, but the RAM disk of the Unicard card "
                            "cannot be saved; Pezik E8h stays disconnected" );
                keep = 0;
            };
        };
        if ( !keep ) {
            /* záloha se nezapíše, je-li odpojená snapshotem (svázání
             * spočítal handler snapshotu) */
            /* snapshot odmítnout nejde: když uložení selže (ohlášeno),
             * Pezik se odpojí i tak (E26b R2) */
            ( void ) ramdisk_pezik_flush ( RAMDISK_PEZIK_E8 );
            ramdisk_pezik_drop ( RAMDISK_PEZIK_E8 );
            ramdisk_pezik_load_backup_binding ( RAMDISK_PEZIK_E8, -1 );
        };
    };
    ramdisk_std_clamp_bank ( );
    ramdisk_writers_sync ( );
}


/** @brief Soubor MZ-1R18 typu ROM ze staršího INI čekající na ROM Disk (ramdisk_take_legacy_rom_path()), NULL = žádný. */
static char *s_legacy_rom_path;


char *ramdisk_take_legacy_rom_path ( void ) {
    char *p = s_legacy_rom_path;
    s_legacy_rom_path = NULL;
    return p;
}


void ramdisk_propagatecfg ( void *m, void *data ) {
    (void) data;
    
    unsigned pezik_pluged;
    unsigned pezik_portmask;
    unsigned pezik_backuped;
    char *pezik_filepath;

    pezik_pluged = cfgmodule_get_element_bool_value_by_name ( (CFGMOD *) m, "pezik_e8_pluged" );
    pezik_portmask = cfgmodule_get_element_unsigned_value_by_name ( (CFGMOD *) m, "pezik_e8_portmask" );
    pezik_backuped = cfgmodule_get_element_bool_value_by_name ( (CFGMOD *) m, "pezik_e8_backuped" );
    pezik_filepath = cfgmodule_get_element_text_value_by_name ( (CFGMOD *) m, "pezik_e8_filepath" );

    ramdisk_pezik_init ( RAMDISK_PEZIK_E8, pezik_pluged, pezik_portmask, pezik_backuped, pezik_filepath );

    pezik_pluged = cfgmodule_get_element_bool_value_by_name ( (CFGMOD *) m, "pezik_68_pluged" );
    pezik_portmask = cfgmodule_get_element_unsigned_value_by_name ( (CFGMOD *) m, "pezik_68_portmask" );
    pezik_backuped = cfgmodule_get_element_bool_value_by_name ( (CFGMOD *) m, "pezik_68_backuped" );
    pezik_filepath = cfgmodule_get_element_text_value_by_name ( (CFGMOD *) m, "pezik_68_filepath" );

    ramdisk_pezik_init ( RAMDISK_PEZIK_68, pezik_pluged, pezik_portmask, pezik_backuped, pezik_filepath );

    int mr1r18_pluged = cfgmodule_get_element_bool_value_by_name ( (CFGMOD *) m, "mr1r18_pluged" );
    en_RAMDISK_TYPE mr1r18_type = cfgmodule_get_element_keyword_value_by_name ( (CFGMOD *) m, "mr1r18_type" );
    en_RAMDISK_BANKMASK mr1r18_size = cfgmodule_get_element_keyword_value_by_name ( (CFGMOD *) m, "mr1r18_size" );
    char *mr1r18_filepath = cfgmodule_get_element_text_value_by_name ( (CFGMOD *) m, "mr1r18_filepath" );

#if CFG_HWEXT_HAVE_ROMDISK
    /* Typ ROM zrušen jen na stroji s ROM diskem (plán R1, R1b): MZ-1R18 =
     * STD, soubor dostane ROM Disk (ramdisk_take_legacy_rom_path()); do INI
     * se uloží STANDARD. Ostatní stroje typ ROM mají dál. */
    if ( mr1r18_type == RAMDISK_TYPE_ROM ) {
        g_free ( s_legacy_rom_path );
        s_legacy_rom_path = NULL;
        if ( mr1r18_pluged ) s_legacy_rom_path = g_strdup ( ( mr1r18_filepath && mr1r18_filepath[0] ) ? mr1r18_filepath : RAMDISK_DEFAULT_FILENAME );
        g_message ( "RAM disk: MZ-1R18 type ROM is no longer supported, using an unbacked RAM disk%s",
                    s_legacy_rom_path ? " (the file goes to the ROM Disk)" : "" );
        mr1r18_type = RAMDISK_TYPE_STD;
        cfgelement_set_keyword_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, "mr1r18_type" ), RAMDISK_TYPE_STD );
    };
#endif

    ramdisk_std_init ( mr1r18_pluged, mr1r18_type, mr1r18_size, mr1r18_filepath );
}


void ramdisk_init ( void ) {

    memset ( &g_ramdisk, 0x00, sizeof ( g_ramdisk ) );
    g_ramdisk.pezik[RAMDISK_PEZIK_E8].portmask = 0xff;
    g_ramdisk.pezik[RAMDISK_PEZIK_68].portmask = 0xff;
    g_ramdisk.std.filepath = baseui_tools_mem_alloc0 ( 1 );
    g_ramdisk.pezik[RAMDISK_PEZIK_E8].filepath = (char*) baseui_tools_mem_alloc0 ( 1 );
    g_ramdisk.pezik[RAMDISK_PEZIK_68].filepath = (char*) baseui_tools_mem_alloc0 ( 1 );

    CFGMOD *cmod = cfgroot_register_new_module ( g_cfgmain, "RAMDISK" );

    CFGELM *elm;

    /* MZ-1R18 */
    elm = cfgmodule_register_new_element ( cmod, "mr1r18_pluged", CFGENTYPE_BOOL, RAMDISK_CONNECTED );
    cfgelement_set_handlers ( elm, NULL, (void*) &g_ramdisk.std.user.connected );

    elm = cfgmodule_register_new_element ( cmod, "mr1r18_type", CFGENTYPE_KEYWORD, RAMDISK_TYPE_SRAM,
                                           RAMDISK_TYPE_STD, "STANDARD",
                                           RAMDISK_TYPE_SRAM, "SRAM",
                                           RAMDISK_TYPE_ROM, "ROM",
                                           -1 );
    cfgelement_set_handlers ( elm, NULL, (void*) &g_ramdisk.std.user.type );


    elm = cfgmodule_register_new_element ( cmod, "mr1r18_size", CFGENTYPE_KEYWORD, RAMDISK_SIZE_1M,
                                           RAMDISK_SIZE_64, "64K",
                                           RAMDISK_SIZE_256, "256K",
                                           RAMDISK_SIZE_512, "512K",
                                           RAMDISK_SIZE_1M, "1M",
                                           RAMDISK_SIZE_16M, "16M",
                                           -1 );
    cfgelement_set_handlers ( elm, NULL, (void*) &g_ramdisk.std.user.size );

    elm = cfgmodule_register_new_element ( cmod, "mr1r18_filepath", CFGENTYPE_TEXT, RAMDISK_DEFAULT_FILENAME );
    cfgelement_set_pointers ( elm, NULL, (void*) &g_ramdisk.std.filepath );

    /* pezik e8 */
    elm = cfgmodule_register_new_element ( cmod, "pezik_e8_pluged", CFGENTYPE_BOOL, RAMDISK_DISCONNECTED );
    cfgelement_set_handlers ( elm, NULL, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected );

    elm = cfgmodule_register_new_element ( cmod, "pezik_e8_portmask", CFGENTYPE_UNSIGNED, 0xff, 0x01, 0xff );
    cfgelement_set_handlers ( elm, (void*) NULL, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_E8].portmask );

    elm = cfgmodule_register_new_element ( cmod, "pezik_e8_backuped", CFGENTYPE_BOOL, PEZIK_BACKUPED_NO );
    cfgelement_set_handlers ( elm, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_E8].backuped, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_E8].backuped );

    elm = cfgmodule_register_new_element ( cmod, "pezik_e8_filepath", CFGENTYPE_TEXT, RAMDISK_PEZIK_E8_DEFAULT_FILENAME );
    cfgelement_set_pointers ( elm, NULL, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_E8].filepath );

    /* pezik 68 */
    elm = cfgmodule_register_new_element ( cmod, "pezik_68_pluged", CFGENTYPE_BOOL, RAMDISK_DISCONNECTED );
    cfgelement_set_handlers ( elm, NULL, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_68].connected );

    elm = cfgmodule_register_new_element ( cmod, "pezik_68_portmask", CFGENTYPE_UNSIGNED, 0xff, 0x01, 0xff );
    cfgelement_set_handlers ( elm, (void*) NULL, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_68].portmask );

    elm = cfgmodule_register_new_element ( cmod, "pezik_68_backuped", CFGENTYPE_BOOL, PEZIK_BACKUPED_NO );
    cfgelement_set_handlers ( elm, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_68].backuped, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_68].backuped );

    elm = cfgmodule_register_new_element ( cmod, "pezik_68_filepath", CFGENTYPE_TEXT, RAMDISK_PEZIK_68_DEFAULT_FILENAME );
    cfgelement_set_pointers ( elm, NULL, (void*) &g_ramdisk.pezik[RAMDISK_PEZIK_68].filepath );

    cfgmodule_set_propagate_cb ( cmod, ramdisk_propagatecfg, NULL );

    cfgmodule_parse ( cmod );
    cfgmodule_propagate ( cmod );
}


void ramdisc_exit ( void ) {
    int i;

    ramdisk_std_save ( );
    ramdisk_pezik_save ( RAMDISK_PEZIK_E8 );
    ramdisk_pezik_save ( RAMDISK_PEZIK_68 );
    /* obě média uložená výše (každé do svého souboru) */
    ramdisk_ext_free ( );
    free ( g_ramdisk.std.user.memory );
    g_ramdisk.std.user.memory = NULL;
    baseui_tools_mem_free ( g_ramdisk.std.filepath );
    g_ramdisk.std.filepath = NULL;

    for ( i = 0; i < 2; i++ ) {
        if ( ( g_ramdisk.pezik[i].connected ) && ( g_ramdisk.pezik[i].memory != NULL ) ) {
            free ( g_ramdisk.pezik[i].memory );
            baseui_tools_mem_free ( g_ramdisk.pezik[i].filepath );
        };
    };
    for ( i = 0; i < RAMDISK_WRITER_COUNT; i++ ) ramdisk_writer_forget ( i );
    /* média uvolněná: souhlas se zahozením neplatí pro nic dalšího */
    ramdisk_std_note_medium_change ( );
    ramdisk_pezik_note_medium_change ( RAMDISK_PEZIK_68 );
    ramdisk_pezik_note_medium_change ( RAMDISK_PEZIK_E8 );
    /* převedený soubor typu ROM, který ROM Disk nevyzvedl */
    g_free ( s_legacy_rom_path );
    s_legacy_rom_path = NULL;
}


uint8_t ramdisk_std_read_byte ( unsigned addr ) {

    int ramdisc_addr;

    DBGPRINTF ( DBGINF, "addr = 0x%02x\n", addr );

    switch ( addr ) {

        case 0xf8:
            g_ramdisk.std.bank = 0x00;
            g_ramdisk.std.offset = 0x0000;
            return g_mzarch_main.regDBUS_latch;

        case 0xea:
        case 0xf9:
            ramdisc_addr = ( g_ramdisk.std.bank << 16 ) | g_ramdisk.std.offset++;
            ramdisk_ext_page_access ( (size_t) ramdisc_addr / RAMDISK_EXT_BLK );
            return ramdisk_std_active ( )->memory [ ramdisc_addr ];
    };
    return 0;
}


void ramdisk_std_write_byte ( unsigned addr, uint8_t value ) {

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* trace-suite hwlog: zaznamenat std ramdisk write.
     *
     * Payload:
     *   [0] = port low byte (0xE9, 0xEA, 0xEB, 0xFA)
     *   [1] = value
     *   [2] = port high byte (může nést offset_high pro 0xEB)
     *   [3..5] = rezervováno
     */
    if ( TEST_TRACE_HWLOG_DISPATCH ) {
        uint8_t payload[ 6 ] = {
            (uint8_t)( addr & 0xff ),
            value,
            (uint8_t)( ( addr >> 8 ) & 0xff ),
            0, 0, 0
        };
        hwlog_record ( HWLOG_CHIP_RD, HWLOG_RD_STD_WRITE, payload );
    }
#endif

    unsigned ramdisc_addr;
    /* aktivní médium: overlay karty, jinak uživatelské (E23) */
    st_RAMDISKMEDIUM *m = ramdisk_std_active ( );

    switch ( addr & 0xff ) {

        case 0xe9:
            g_ramdisk.std.bank = value & m->size;
            break;

        case 0xea:
        case 0xfa:
            ramdisc_addr = ( g_ramdisk.std.bank << 16 ) | g_ramdisk.std.offset++;
            ramdisk_ext_page_access ( ramdisc_addr / RAMDISK_EXT_BLK );
            if ( !( m->type & RAMDISK_IS_READONLY ) ) {
                /* overlay karty (jen s ním je bitmapa): změna bajtu = blok ke zpětnému zápisu, odpočet znovu (rdc_put) */
                if ( s_ext_dirty && ( m->memory [ ramdisc_addr ] != value ) ) {
                    size_t blk = ramdisc_addr / RAMDISK_EXT_BLK;
                    if ( ( blk / 8 ) < s_ext_dirty_len ) s_ext_dirty[blk / 8] |= (uint8_t) ( 1u << ( blk % 8 ) );
                    s_ext_timeout = s_ext_timeout_frames;
                    s_ext_flushing = 0;
                }
                m->memory [ ramdisc_addr ] = value;
            }
            break;

        case 0xeb:
            g_ramdisk.std.offset = ( addr & 0xff00 ) | value;
            break;
    };
}


uint8_t ramdisk_pezik_read_byte ( unsigned addr ) {

    unsigned pezik_addr;
    unsigned pezik_type;
    unsigned pezik_bank;

    pezik_type = ( addr & 0x80 ) >> 7;
    pezik_bank = 1 << ( addr & 0x07 );

    if ( !( pezik_bank & g_ramdisk.pezik [ pezik_type ].portmask ) ) return g_mzarch_main.regDBUS_latch;

    pezik_addr = ( ( addr & 0x07 ) << 16 ) | g_ramdisk.pezik [ pezik_type ] . latch | ( ( addr >> 8 ) & 0x00ff );
    g_ramdisk.pezik [ pezik_type ] . latch = addr & 0xff00;

    return g_ramdisk.pezik [ pezik_type ] . memory [ pezik_addr ];
}


void ramdisk_pezik_write_byte ( unsigned addr, uint8_t value ) {

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* trace-suite hwlog: zaznamenat Pezik ramdisk write.
     *
     * Payload:
     *   [0] = port low byte (0xE8, 0xEC..0xEF)
     *   [1] = value
     *   [2] = port high byte (latch upper)
     *   [3..5] = rezervováno
     */
    if ( TEST_TRACE_HWLOG_DISPATCH ) {
        uint8_t payload[ 6 ] = {
            (uint8_t)( addr & 0xff ),
            value,
            (uint8_t)( ( addr >> 8 ) & 0xff ),
            0, 0, 0
        };
        hwlog_record ( HWLOG_CHIP_RD, HWLOG_RD_PEZIK_WRITE, payload );
    }
#endif

    unsigned pezik_addr;
    unsigned pezik_type;
    unsigned pezik_bank;

    pezik_type = ( addr & 0x80 ) >> 7;
    pezik_bank = 1 << ( addr & 0x07 );

    if ( !( pezik_bank & g_ramdisk.pezik [ pezik_type ].portmask ) ) return;

    pezik_addr = ( ( addr & 0x07 ) << 16 ) | g_ramdisk.pezik [ pezik_type ] . latch | ( ( addr >> 8 ) & 0x00ff );

    g_ramdisk.pezik [ pezik_type ] . memory [ pezik_addr ] = value;
}
