/**
 * @file   generic_driver.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 2.3.0
 * @brief  Jádrová implementace univerzální I/O abstrakce a volitelné zabudované callbacky.
 *
 * Tato knihovna slouží jako univerzální prostředek pro přístup k datovým blokům.
 * Virtualizuje datovou vrstvu, pod kterou se může skrývat např. image uložený
 * v souboru na disku, image umístěný v paměti nebo image v bankovaném ramdisku.
 *
 * Nadřazená vrstva používá vždy stejné API — rozdíly v přístupu k datům jsou
 * určeny jen použitým driverem a handlerem.
 *
 * Driver obsahuje callbacky pro operace čtení/zápisu z konkrétního offsetu.
 * Handler existuje ve dvou základních variantách — souborový a paměťový.
 * Pro paměťové handlery je k dispozici dvoustupňový přístup s optimalizací
 * (prepare + ppread/ppwrite), který se vyhne kopírování dat.
 *
 * @par Changelog:
 * - 2026-03-14: Proběhla kompletní kontrola kódu a refaktorizace. Vytvořeny unit testy.
 * - 2026-11-26 (2.0.3): s baseui otevírá soubory g_fopen() (cesta v UTF-8 i na
 *   Windows, nezávisle na locale CRT); zabudovaný souborový driver otevírá
 *   soubor stejným makrem jako zbytek knihovny.
 * - 2026-12-07 (2.0.4): generic_driver_save_memory_safe() - existující obraz
 *   média se ukládá přes úplnou obnovovací kopii a přepis bez zkrácení;
 *   generic_driver_save_memory() zůstává pro export do nového souboru.
 * - 2026-12-09 (2.2.0): spojení s větví mzdisk 2.1.5 - generic_driver_get_size(),
 *   kontroly přetečení offset + count, výsledků ftell/fread v
 *   open_memory_from_file a fclose v zabudovaném close_file_cb, NULL po
 *   alokaci driveru, truncate ve větvi WINDOWS přes _chsize_s(); úplný přehled
 *   v generic_driver.h.
 * - 2026-12-18 (2.3.0): GENERIC_DRIVER_SAVE_RESCUE_ONLY - uložení, které zapíše
 *   jen obnovovací kopii a originál neotevře.
 * - 2026-12-17 (2.2.1): generic_driver_read() a generic_driver_direct_read()
 *   ověří rozsah paměťového obrazu dřív, než zavolají prepare_cb; čtení za
 *   koncem už obraz nezvětší a skončí chybou. Část přidaná v zabudovaných
 *   paměťových callbackách je vynulovaná.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2017-2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <windows.h>
#else
/* POSIX (Linux, MSYS2/MinGW, ...) */
#include <unistd.h>
#endif

#ifdef _WIN32
#include <io.h>         /* _commit(), _chsize_s(), _fstat64(), _close() */
#include <direct.h>     /* _mkdir() (fallback bez baseui) */
#endif

#ifndef O_BINARY
/** @brief Binární režim otevření (jen Windows; jinde nemá význam). */
#define O_BINARY 0
#endif

#include "generic_driver.h"

/** @brief Příznak použití baseui_tools jako podkladové vrstvy pro alokaci a souborové operace.
 *  Pro standalone build (bez mz800emu) definovat GENERIC_DRIVER_NO_BASEUI. */
#ifndef GENERIC_DRIVER_NO_BASEUI
#define HAVE_BASEUI_TOOLS
#endif

#ifdef HAVE_BASEUI_TOOLS
#include "../baseui_compat.h"
#include <glib/gstdio.h>

/** @brief Alokace paměti s vynulováním (přes baseui_tools) */
#define generic_driver_utils_mem_alloc0( size ) baseui_tools_mem_alloc ( size )
/** @brief Uvolnění paměti (přes baseui_tools) */
#define generic_driver_utils_mem_free( ptr ) baseui_tools_mem_free ( ptr )
/**
 * @brief Otevření souboru s cestou v UTF-8 (g_fopen() z GLib).
 *
 * Cesty z UI, příkazové řádky a INI jsou v UTF-8. Na Windows g_fopen()
 * převede cestu do UTF-16 a otevře ji _wfopen(), takže na kódové stránce
 * ANSI ani na locale CRT nezáleží; jinde je to fopen(). Dřívější
 * baseui_tools_file_open() převáděla cestu do kódové stránky ANSI
 * (g_locale_from_utf8()) a volala fopen(): po setlocale(LC_ALL, "")
 * z libintl (i18n_init()) má ale CRT locale UTF-8 a cesta s diakritikou
 * se neotevřela.
 *
 * @param filename Cesta v UTF-8.
 * @param mode Režim jako u fopen().
 * @return FILE*, nebo NULL při chybě (errno nastaví CRT).
 */
#define generic_driver_utils_file_open( filename, mode ) g_fopen ( filename, mode )
/** @brief Čtení ze souboru (přes baseui_tools) */
#define generic_driver_utils_file_read( buffer, size, count_bytes, fh ) baseui_tools_file_read ( buffer, size, count_bytes, fh )
/** @brief Zápis do souboru (přes baseui_tools) */
#define generic_driver_utils_file_write( buffer, size, count_bytes, fh ) baseui_tools_file_write ( buffer, size, count_bytes, fh )
/** @brief Zavření souboru (přes baseui_tools) */
#define generic_driver_utils_file_close( fh ) baseui_tools_file_close ( fh )
/**
 * @brief Vytvoření nového souboru výhradně (O_CREAT | O_EXCL) s cestou v UTF-8 (g_open() z GLib).
 * @param filename Cesta v UTF-8 (na Windows ji GLib převede do UTF-16 a otevře _wopen()).
 * @return Deskriptor CRT, nebo -1 (errno nastaví CRT; EEXIST = jméno je obsazené).
 */
#define generic_driver_utils_file_create_excl( filename ) g_open ( filename, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, 0666 )
/** @brief Smazání souboru s cestou v UTF-8 (g_remove()); 0 = OK, jinak -1 a errno. */
#define generic_driver_utils_file_remove( filename ) g_remove ( filename )
/**
 * @brief Vytvoření adresáře i s rodiči (g_mkdir_with_parents(), cesta v UTF-8).
 * @return 0 = adresář existuje nebo vznikl, -1 = chyba (errno).
 */
#define generic_driver_utils_mkdir_p( dir ) g_mkdir_with_parents ( dir, 0755 )

#else

/** @name Fallback implementace utilit — pro použití knihovny bez baseui
 *  @{ */

/**
 * @brief Alokace paměti s vynulováním (fallback bez baseui).
 * @param size požadovaná velikost v bajtech
 * @return ukazatel na alokovanou paměť, nebo NULL při selhání
 */
static inline void* generic_driver_utils_mem_alloc0 ( uint32_t size ) {
    void *ptr = malloc ( size );
    if ( !ptr ) return NULL;
    memset ( ptr, 0x00, size );
    return ptr;
}

/** @brief Uvolnění paměti (fallback bez baseui) */
#define generic_driver_utils_mem_free( ptr ) free ( ptr )
/**
 * @brief Otevření souboru (fallback bez baseui): fopen().
 *
 * Bez GLib se cesta předá CRT beze změny: na Windows ji fopen() vykládá
 * podle locale CRT (kódová stránka ANSI, po setlocale s UTF-8 jako UTF-8),
 * cesta v UTF-8 s jinými než ASCII znaky se tedy nemusí otevřít.
 */
#define generic_driver_utils_file_open( filename, mode ) fopen ( filename, mode )


/**
 * @brief Čtení ze souboru s workaroundem pro Windows stdio bug (fallback bez baseui).
 * @param buffer cílový buffer
 * @param size velikost jednoho prvku
 * @param count_bytes počet prvků ke čtení
 * @param fh file pointer
 * @return počet skutečně přečtených prvků
 */
static inline unsigned int generic_driver_utils_file_read ( void *buffer, unsigned int size, unsigned int count_bytes, FILE *fh ) {
#ifdef WINDOWS
    /* stdio bug projevující se při "RW" mode */
    fseek ( fh, ftell ( fh ), SEEK_SET );
#endif
    return fread ( buffer, size, count_bytes, fh );
}


/**
 * @brief Zápis do souboru s workaroundem pro Windows stdio bug (fallback bez baseui).
 * @param buffer zdrojový buffer
 * @param size velikost jednoho prvku
 * @param count_bytes počet prvků k zápisu
 * @param fh file pointer
 * @return počet skutečně zapsaných prvků
 */
static inline unsigned int generic_driver_utils_file_write ( void *buffer, unsigned int size, unsigned int count_bytes, FILE *fh ) {
#ifdef WINDOWS
    /* stdio bug projevující se při "RW" mode */
    fseek ( fh, ftell ( fh ), SEEK_SET );
#endif
    return fwrite ( buffer, size, count_bytes, fh );
}

/** @brief Zavření souboru (fallback bez baseui) */
#define generic_driver_utils_file_close( fh ) fclose ( fh )
/** @brief Vytvoření nového souboru výhradně (fallback bez baseui: open(), cesta jako u fopen()). */
#define generic_driver_utils_file_create_excl( filename ) open ( filename, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, 0666 )
/** @brief Smazání souboru (fallback bez baseui: remove()). */
#define generic_driver_utils_file_remove( filename ) remove ( filename )
/**
 * @brief Vytvoření adresáře (fallback bez baseui: jen poslední úroveň, existující = OK).
 * @return 0 = adresář existuje nebo vznikl, -1 = chyba (errno).
 */
static inline int generic_driver_utils_mkdir_p ( const char *dir ) {
#ifdef _WIN32
    int rc = _mkdir ( dir );
#else
    int rc = mkdir ( dir, 0755 );
#endif
    return ( ( rc == 0 ) || ( errno == EEXIST ) ) ? 0 : -1;
}

/** @} */

#endif


/**
 * @brief Vrátí textovou chybovou zprávu pro aktuální stav handleru/driveru.
 *
 * Nejprve zkontroluje chybu driveru (d->err), pak handleru (h->err).
 * Pokud není žádná chyba, vrátí "no error".
 *
 * @param h ukazatel na handler (může být NULL)
 * @param d ukazatel na driver (může být NULL)
 * @return textová chybová zpráva (statický řetězec — neuvolňovat)
 */
const char* generic_driver_error_message ( st_HANDLER *h, st_DRIVER *d ) {

    static const char *no_err_msg = "no error";
    static const char *unknown_err_msg = "unknown error";

    static const char *handler_err_msg[] = {
                                     "handler not ready",
                                     "handler is write protected",
    };

    static const char *driver_err_msg[] = {
                                    "driver not ready",
                                    "seek error",
                                    "read error",
                                    "write error",
                                    "size error",
                                    "malloc error",
                                    "realloc error",
                                    "truncate error",
                                    "bad handler type",
                                    "handler is busy",
                                    "fopen error",
                                    "callback not exist",
    };

    if ( d == NULL ) {
        return unknown_err_msg;
    }

    if ( d->err != GENERIC_DRIVER_ERROR_NONE ) {
        if ( d->err >= GENERIC_DRIVER_ERROR_UNKNOWN ) return unknown_err_msg;
        return driver_err_msg [ d->err - 1 ];
    }

    if ( h == NULL ) return unknown_err_msg;

    if ( h->err == HANDLER_ERROR_NONE ) return no_err_msg;
    if ( h->err >= HANDLER_ERROR_USER ) return unknown_err_msg;
    return handler_err_msg [ h->err - 1 ];
}


/**
 * @brief Nastaví callbacky driveru.
 *
 * @param d      ukazatel na driver
 * @param opcb   callback volaný pro otevření média
 * @param clcb   callback volaný pro ukončení práce s médiem
 * @param rdcb   callback volaný při operaci READ
 * @param wrcb   callback volaný při operaci WRITE
 * @param prepcb callback volaný před každou operací READ/WRITE
 * @param trucb  callback volaný při truncate (změna velikosti média)
 */
void generic_driver_setup ( st_DRIVER *d, generic_driver_open_cb opcb, generic_driver_close_cb clcb, generic_driver_read_cb rdcb, generic_driver_write_cb wrcb, generic_driver_prepare_cb prepcb, generic_driver_truncate_cb trucb ) {
    d->open_cb = opcb;
    d->close_cb = clcb;
    d->read_cb = rdcb;
    d->write_cb = wrcb;
    d->prepare_cb = prepcb;
    d->truncate_cb = trucb;
    d->err = GENERIC_DRIVER_ERROR_NONE;
}


/**
 * @brief Vynuluje nastavení handleru a přidělí mu požadovaný typ.
 *
 * @param h    ukazatel na handler
 * @param type typ handleru (HANDLER_TYPE_FILE / HANDLER_TYPE_MEMORY)
 */
void generic_driver_register_handler ( st_HANDLER *h, en_HANDLER_TYPE type ) {
    memset ( h, 0x00, sizeof ( st_HANDLER ) );
    h->type = type;
    h->err = HANDLER_ERROR_NONE;
    h->status = HANDLER_STATUS_NOT_READY;
    h->driver = NULL;
}


/**
 * @brief Otevře souborové médium.
 *
 * @param handler   pokud je NULL, bude alokován nový; jinak bude přepsán
 * @param d         driver — musí obsahovat open_cb
 * @param filename  jméno souboru
 * @param open_mode režim otevření (RO / RW / W)
 * @return ukazatel na handler, nebo NULL při chybě
 */
st_HANDLER* generic_driver_open_file ( st_HANDLER *handler, st_DRIVER *d, char *filename, en_FILE_DRIVER_OPEN_MODE open_mode ) {

    if ( d == NULL ) {
        return NULL;
    }

    st_HANDLER *h;
    if ( handler == NULL ) {
        h = generic_driver_utils_mem_alloc0 ( sizeof ( st_HANDLER ) );
    } else {
        h = handler;
    }

    if ( !d->open_cb ) {
        d->err = GENERIC_DRIVER_ERROR_CB_NOT_EXIST;
        return NULL;
    }

    generic_driver_register_handler ( h, HANDLER_TYPE_FILE );

    h->spec.filespec.filename = filename;
    h->spec.filespec.open_mode = open_mode;
    h->driver = d;

    if ( EXIT_FAILURE == d->open_cb ( h ) ) {
        if ( handler == NULL ) {
            generic_driver_utils_mem_free ( h );
        }
        return NULL;
    }

    return h;
}


/**
 * @brief Otevře paměťové médium.
 *
 * @param handler pokud je NULL, bude alokován nový; jinak bude přepsán
 * @param d       driver — musí obsahovat open_cb
 * @param size    požadovaná velikost bufferu (musí být >= 1)
 * @return ukazatel na handler, nebo NULL při chybě
 */
st_HANDLER* generic_driver_open_memory ( st_HANDLER *handler, st_DRIVER *d, uint32_t size ) {

    if ( d == NULL ) {
        return NULL;
    }

    st_HANDLER *h;
    if ( handler == NULL ) {
        h = generic_driver_utils_mem_alloc0 ( sizeof ( st_HANDLER ) );
    } else {
        h = handler;
    }

    /* Vždy inicializovat handler — konzistentní chování s open_file */
    generic_driver_register_handler ( h, HANDLER_TYPE_MEMORY );

    if ( !d->open_cb ) {
        d->err = GENERIC_DRIVER_ERROR_CB_NOT_EXIST;
        if ( handler == NULL ) {
            generic_driver_utils_mem_free ( h );
        }
        return NULL;
    }

    h->spec.memspec.open_size = size;
    h->driver = d;

    if ( EXIT_FAILURE == d->open_cb ( h ) ) {
        if ( handler == NULL ) {
            generic_driver_utils_mem_free ( h );
        }
        return NULL;
    }

    return h;
}


/**
 * @brief Otevře paměťové médium a inicializuje ho obsahem souboru.
 *
 * @param handler  pokud je NULL, bude alokován nový; jinak bude přepsán
 * @param d        driver — musí obsahovat open_cb
 * @param filename cesta k souboru
 * @return ukazatel na handler, nebo NULL při chybě
 */
st_HANDLER* generic_driver_open_memory_from_file ( st_HANDLER *handler, st_DRIVER *d, const char *filename ) {

    if ( d == NULL ) {
        return NULL;
    }

    FILE *fh = generic_driver_utils_file_open ( filename, "rb" );

    if ( !fh ) {
        return NULL;
    }

    /* Zjištění velikosti souboru přes ftell(). Pokud ftell selže,
     * vrací -1 (long); bez kontroly by se -1 přetypovalo na uint32_t
     * jako obrovská hodnota (~4 GB) a následovala masivní alokace
     * s nespolehlivým fread. */
    fseek ( fh, 0, SEEK_END );
    long fsize = ftell ( fh );
    fseek ( fh, 0, SEEK_SET );
    if ( fsize < 0 ) {
        generic_driver_utils_file_close ( fh );
        return NULL;
    }
    uint32_t size = (uint32_t) fsize;

    st_HANDLER *h = generic_driver_open_memory ( handler, d, size );

    if ( !( ( !h ) || ( d->err ) || ( h->err ) ) ) {

        /* Kontrola skutečně přečteného počtu bajtů: fread může vrátit
         * méně, než se žádalo, bez nastavení ferror (EOF). Bez této
         * kontroly by zbytek bufferu obsahoval neinicializovaná data. */
        unsigned int read_bytes = generic_driver_utils_file_read ( h->spec.memspec.ptr, 1, size, fh );

        if ( ferror ( fh ) || read_bytes != size ) {
            /* Chyba čtení — korektně uzavřít paměťový handler, pak uvolnit */
            generic_driver_close ( h );
            if ( handler == NULL ) {
                generic_driver_utils_mem_free ( h );
            }
            generic_driver_utils_file_close ( fh );
            return NULL;
        }
    }

    generic_driver_utils_file_close ( fh );

    return h;
}


int generic_driver_flush_file ( st_HANDLER *h ) {
    if ( !h || ( h->type != HANDLER_TYPE_FILE ) || ( h->spec.filespec.fh == NULL ) ) return EXIT_SUCCESS;
    return ( fflush ( h->spec.filespec.fh ) == 0 ) ? EXIT_SUCCESS : EXIT_FAILURE;
}


/**
 * @brief Zapíše paměťový blok do nového nebo přepsaného souboru ("wb").
 *
 * Soubor se otevře "wb": existující soubor se zkrátí dřív, než se zapíše
 * první bajt. Proto se hodí jen pro export do nového souboru (WAV z kazety,
 * cmt_stream); existující obraz média se ukládá přes
 * generic_driver_save_memory_safe(), která originál nezkracuje předem
 * a před zásahem do něj zapíše úplnou obnovovací kopii.
 * Úspěch jen tehdy, když se zapsal celý blok a fflush() i fclose()
 * proběhly bez chyby: krátký zápis (plný disk, limit velikosti)
 * nebo chyba při dokončení vrátí EXIT_FAILURE. Soubor pak může být
 * zkrácený nebo neúplný.
 *
 * @param h        paměťový handler (musí být HANDLER_TYPE_MEMORY a READY)
 * @param filename cesta k výstupnímu souboru
 * @return EXIT_SUCCESS = celý obsah je v souboru; EXIT_FAILURE = chyba
 *         otevření, zápisu, fflush() nebo fclose() (errno podle CRT).
 * @note Kopii v paměti ani `memspec.updated` nemění (to dělá volající).
 */
int generic_driver_save_memory ( st_HANDLER *h, char *filename ) {

    st_HANDLER_MEMSPC *memspec = &h->spec.memspec;

    if ( EXIT_SUCCESS != generic_driver_memory_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

    FILE *fh = generic_driver_utils_file_open ( filename, "wb" );

    if ( !fh ) return EXIT_FAILURE;

    int ok = ( 0 == fseek ( fh, 0, SEEK_SET ) );
    if ( ok && memspec->size ) {
        ok = ( generic_driver_utils_file_write ( memspec->ptr, 1, memspec->size, fh ) == memspec->size );
    };
    if ( fflush ( fh ) != 0 ) ok = 0;
    if ( fclose ( fh ) != 0 ) ok = 0;

    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}


/* ------------------------------------------------------------------------
 * Bezpečné uložení existujícího obrazu: obnovovací kopie, pak přepis
 * originálu bez počátečního zkrácení (generic_driver_save_memory_safe()).
 * ------------------------------------------------------------------------ */

#ifdef _WIN32
/** @brief FILE* nad deskriptorem CRT (Windows: _fdopen()). */
#define generic_driver_fd_fdopen( fd, mode ) _fdopen ( fd, mode )
/** @brief Deskriptor CRT souboru FILE* (Windows: _fileno()). */
#define generic_driver_fd_fileno( fh ) _fileno ( fh )
/** @brief Zavření deskriptoru CRT (Windows: _close()). */
#define generic_driver_fd_close( fd ) _close ( fd )
#else
/** @brief FILE* nad deskriptorem (POSIX fdopen()). */
#define generic_driver_fd_fdopen( fd, mode ) fdopen ( fd, mode )
/** @brief Deskriptor souboru FILE* (POSIX fileno()). */
#define generic_driver_fd_fileno( fh ) fileno ( fh )
/** @brief Zavření deskriptoru (POSIX close()). */
#define generic_driver_fd_close( fd ) close ( fd )
#endif

/** @brief Velikost bloku při porovnání obnovovací kopie s obrazem (B). */
#define GENERIC_DRIVER_RESCUE_CMP_CHUNK 65536u
/** @brief Nejvyšší pořadové číslo `-N` jména kopie v téže sekundě. */
#define GENERIC_DRIVER_RESCUE_MAX_SEQ 999
#ifdef MZ800EMU_TEST_HOOKS
/** @brief Proměnná prostředí testovacího vložení chyby (generic_driver_test_save_fault()); jen s MZ800EMU_TEST_HOOKS. */
#define GENERIC_DRIVER_SAVE_FAULT_ENV "MZ800EMU_TEST_SAVE_FAULT"

/**
 * @brief Názvy fází pro proměnnou prostředí `MZ800EMU_TEST_SAVE_FAULT` (index = en_GENERIC_DRIVER_SAVE_PHASE).
 */
static const char *const s_save_fault_env_names[GENERIC_DRIVER_SAVE_PHASE_COUNT] = {
    "",
    "rescue_open", "rescue_write", "rescue_flush", "rescue_sync", "rescue_size", "rescue_close",
    "orig_open", "orig_write", "orig_flush", "orig_sync", "orig_truncate", "orig_close",
};
#endif

/**
 * @brief Anglické názvy fází pro stderr a důvod selhání (index = en_GENERIC_DRIVER_SAVE_PHASE).
 */
static const char *const s_save_phase_names[GENERIC_DRIVER_SAVE_PHASE_COUNT] = {
    "none",
    "creating the rescue copy", "writing the rescue copy", "flushing the rescue copy",
    "syncing the rescue copy to storage", "checking the rescue copy size", "closing the rescue copy",
    "opening the image file for writing", "writing the image file", "flushing the image file",
    "syncing the image file to storage", "truncating the image file", "closing the image file",
};

/** @brief Fáze, ve které má uložení testovacím vložením selhat (NONE = vypnuto). */
static en_GENERIC_DRIVER_SAVE_PHASE s_save_fault_phase = GENERIC_DRIVER_SAVE_PHASE_NONE;
/** @brief Zbývající počet selhání (> 0), záporné = pokaždé, 0 = vypnuto. */
static int s_save_fault_count = 0;
/** @brief 1 = nastavení vložení chyby je načtené (z prostředí nebo z testu). */
static int s_save_fault_ready = 0;
/** @brief errno vložené chyby místo výchozího pro fázi (0 = výchozí; generic_driver_test_save_fault_errno()). */
static int s_save_fault_errno = 0;


const char* generic_driver_save_phase_name ( en_GENERIC_DRIVER_SAVE_PHASE phase ) {
    if ( ( phase < GENERIC_DRIVER_SAVE_PHASE_NONE ) || ( phase >= GENERIC_DRIVER_SAVE_PHASE_COUNT ) ) return "unknown";
    return s_save_phase_names[phase];
}


void generic_driver_test_save_fault ( en_GENERIC_DRIVER_SAVE_PHASE phase, int count ) {
    s_save_fault_ready = 1;
    s_save_fault_errno = 0;
    if ( ( count == 0 ) || ( phase <= GENERIC_DRIVER_SAVE_PHASE_NONE ) || ( phase >= GENERIC_DRIVER_SAVE_PHASE_COUNT ) ) {
        s_save_fault_phase = GENERIC_DRIVER_SAVE_PHASE_NONE;
        s_save_fault_count = 0;
        return;
    };
    s_save_fault_phase = phase;
    s_save_fault_count = count;
}


void generic_driver_test_save_fault_errno ( int err ) {
    s_save_fault_errno = ( err > 0 ) ? err : 0;
}


/**
 * @brief errno vložené chyby: nastavené testem (generic_driver_test_save_fault_errno()), jinak výchozí pro fázi.
 * @param def Výchozí errno fáze (ENOSPC, EACCES, EIO).
 * @return errno, které vložená chyba ohlásí.
 */
static int generic_driver_fault_errno ( int def ) {
    return s_save_fault_errno ? s_save_fault_errno : def;
}


/**
 * @brief Jednou načte testovací vložení chyby z proměnné prostředí.
 *
 * Hodnota `<fáze>[:<počet>]` (generic_driver_test_save_fault()). Aktivní
 * vložení ohlásí na stderr, neznámou hodnotu také (a ignoruje ji).
 * Proměnnou čte jen build s definicí `MZ800EMU_TEST_HOOKS` (volba CMake
 * `MZ_TEST_HOOKS`); bez ní funkce jen označí nastavení za načtené a vložení
 * chyby zůstane vypnuté (pokud ho nenastavil test přes
 * generic_driver_test_save_fault()).
 * @note Volá ho jen generic_driver_save_memory_safe(): běžný běh mimo
 *       ukládání proměnnou nečte. Bez zámku: první uložení neběží souběžně
 *       ve dvou vláknech (ukládá emu vlákno, při ukončení vlákno ukončení).
 */
static void generic_driver_save_fault_init ( void ) {
    if ( s_save_fault_ready ) return;
    s_save_fault_ready = 1;
#ifdef MZ800EMU_TEST_HOOKS
    const char *v = getenv ( GENERIC_DRIVER_SAVE_FAULT_ENV );
    if ( !v || !v[0] ) return;
    size_t n = strcspn ( v, ":" );
    for ( int p = GENERIC_DRIVER_SAVE_PHASE_NONE + 1; p < GENERIC_DRIVER_SAVE_PHASE_COUNT; p++ ) {
        if ( ( strlen ( s_save_fault_env_names[p] ) == n ) && ( 0 == strncmp ( v, s_save_fault_env_names[p], n ) ) ) {
            int count = ( v[n] == ':' ) ? atoi ( &v[n + 1] ) : -1;
            generic_driver_test_save_fault ( (en_GENERIC_DRIVER_SAVE_PHASE) p, count );
            fprintf ( stderr, "generic_driver: test fault injection active: %s, count %d\n", s_save_fault_env_names[p], count );
            return;
        };
    };
    fprintf ( stderr, "generic_driver: unknown %s value '%s', ignored\n", GENERIC_DRIVER_SAVE_FAULT_ENV, v );
#endif
}


/**
 * @brief Má fáze testovacím vložením selhat? Započte jedno selhání.
 * @param phase Právě prováděná fáze.
 * @return 1 = selhat (vložená chyba), 0 = provést skutečnou operaci.
 */
static int generic_driver_save_fault_hit ( en_GENERIC_DRIVER_SAVE_PHASE phase ) {
    if ( ( phase != s_save_fault_phase ) || ( phase == GENERIC_DRIVER_SAVE_PHASE_NONE ) || ( s_save_fault_count == 0 ) ) return 0;
    if ( s_save_fault_count > 0 ) s_save_fault_count--;
    return 1;
}


/**
 * @brief Délka otevřeného souboru podle deskriptoru.
 * @param fd   Deskriptor CRT.
 * @param size Výstup: délka v bajtech.
 * @return 0 = OK, -1 = chyba (errno podle CRT).
 */
static int generic_driver_fd_size ( int fd, uint64_t *size ) {
#ifdef _WIN32
    struct _stat64 st;
    if ( _fstat64 ( fd, &st ) != 0 ) return -1;
#else
    struct stat st;
    if ( fstat ( fd, &st ) != 0 ) return -1;
#endif
    *size = (uint64_t) st.st_size;
    return 0;
}


/**
 * @brief Znamená chyba synchronizace jen to, že ji souborový systém nepodporuje?
 *
 * EINVAL, ENOTSUP a EOPNOTSUPP vrací fsync() (a _commit()) tam, kde
 * synchronizace pro daný soubor nejde (FUSE, sdílené složky virtuálních
 * strojů, některé síťové svazky); data jsou v té chvíli zapsaná (fflush()
 * uspěl), jen nejde vynutit jejich zápis na médium.
 * @param e errno po selhání synchronizace.
 * @return 1 = nepodporovaná synchronizace (není chyba uložení), 0 = skutečná chyba.
 */
static int generic_driver_sync_unsupported ( int e ) {
    if ( e == EINVAL ) return 1;
#ifdef ENOTSUP
    if ( e == ENOTSUP ) return 1;
#endif
#ifdef EOPNOTSUPP
    if ( e == EOPNOTSUPP ) return 1;
#endif
    return 0;
}


/**
 * @brief Synchronizuje obsah souboru s úložištěm (POSIX fsync(), Windows _commit() = FlushFileBuffers()).
 *
 * Nepodporovaná synchronizace (generic_driver_sync_unsupported(): EINVAL,
 * ENOTSUP, EOPNOTSUPP) se počítá za úspěch; ostatní chyby ne.
 * @param fd Deskriptor CRT (vyrovnávací paměť stdio musí být už vyprázdněná).
 * @return 0 = OK nebo nepodporováno, -1 = chyba (errno).
 */
static int generic_driver_fd_sync ( int fd ) {
#ifdef _WIN32
    int rc = _commit ( fd );
#else
    int rc = fsync ( fd );
#endif
    if ( ( rc != 0 ) && generic_driver_sync_unsupported ( errno ) ) return 0;
    return rc;
}


/**
 * @brief Synchronizace ve fázi @p phase (RESCUE_SYNC, ORIG_SYNC) včetně vložené chyby.
 *
 * Vložená chyba projde stejným pravidlem jako skutečná: vložená EINVAL,
 * ENOTSUP nebo EOPNOTSUPP (generic_driver_test_save_fault_errno()) se
 * počítá za nepodporovanou synchronizaci, tedy za úspěch.
 * @param fd    Deskriptor CRT.
 * @param phase Fáze pro vložení chyby.
 * @return 0 = OK nebo nepodporováno, -1 = chyba (errno).
 */
static int generic_driver_sync_phase ( int fd, en_GENERIC_DRIVER_SAVE_PHASE phase ) {
    if ( generic_driver_save_fault_hit ( phase ) ) {
        errno = generic_driver_fault_errno ( EIO );
        return generic_driver_sync_unsupported ( errno ) ? 0 : -1;
    };
    return generic_driver_fd_sync ( fd );
}


/**
 * @brief Best effort synchronizace adresáře, ve kterém právě vznikl soubor @p path (jen POSIX).
 *
 * Na POSIX zapíše na médium i položku adresáře nového souboru (kopie,
 * vytvořený originál), aby po výpadku napájení soubor nezmizel. Chyba se
 * ignoruje a výsledek uložení nemění; errno volajícího zůstane. Na Windows
 * nic nedělá (NTFS položku adresáře zapisuje s metadaty sám a adresář nejde
 * otevřít přes CRT).
 * @param path Cesta k souboru (UTF-8; na POSIX se předá open() beze změny).
 */
static void generic_driver_dir_sync ( const char *path ) {
#ifdef _WIN32
    ( void ) path;
#else
    int saved = errno;
    const char *slash = strrchr ( path, '/' );
    char *dir = NULL;
    if ( !slash ) dir = strdup ( "." );
    else if ( slash == path ) dir = strdup ( "/" );
    else {
        dir = malloc ( (size_t) ( slash - path ) + 1 );
        if ( dir ) {
            memcpy ( dir, path, (size_t) ( slash - path ) );
            dir[slash - path] = '\0';
        };
    };
    if ( dir ) {
        int flags = O_RDONLY;
#ifdef O_DIRECTORY
        flags |= O_DIRECTORY;
#endif
        int fd = open ( dir, flags );
        if ( fd >= 0 ) {
            ( void ) fsync ( fd );
            ( void ) close ( fd );
        };
        free ( dir );
    };
    errno = saved;
#endif
}


/**
 * @brief Zkrátí soubor na zadanou délku (POSIX ftruncate(), Windows _chsize_s()).
 * @param fd   Deskriptor CRT otevřený pro zápis.
 * @param size Nová délka.
 * @return 0 = OK, -1 = chyba (errno).
 */
static int generic_driver_fd_truncate ( int fd, uint64_t size ) {
#ifdef _WIN32
    errno_t e = _chsize_s ( fd, (__int64) size );
    if ( e != 0 ) {
        errno = e;
        return -1;
    };
    return 0;
#else
    return ftruncate ( fd, (off_t) size );
#endif
}


/**
 * @brief Zapíše celý blok do souboru (fáze zápisu kopie nebo originálu).
 *
 * Vložená chyba zapíše polovinu bloku a skončí ENOSPC (krátký zápis
 * uprostřed, jako plný disk).
 * @param fh    Soubor otevřený pro zápis.
 * @param ptr   Data.
 * @param size  Délka (0 = nic).
 * @param phase Fáze pro vložení chyby (RESCUE_WRITE nebo ORIG_WRITE).
 * @return 0 = zapsáno celé, -1 = chyba (errno; neznámá chyba stdio = EIO).
 */
static int generic_driver_write_all ( FILE *fh, const uint8_t *ptr, size_t size, en_GENERIC_DRIVER_SAVE_PHASE phase ) {
    if ( generic_driver_save_fault_hit ( phase ) ) {
        if ( size / 2 ) ( void ) generic_driver_utils_file_write ( (void *) ptr, 1, (unsigned int) ( size / 2 ), fh );
        errno = generic_driver_fault_errno ( ENOSPC );
        return -1;
    };
    if ( size == 0 ) return 0;
    errno = 0;
    if ( generic_driver_utils_file_write ( (void *) ptr, 1, (unsigned int) size, fh ) != size ) {
        if ( errno == 0 ) errno = EIO;
        return -1;
    };
    return 0;
}


/**
 * @brief Je znak oddělovačem adresářů ('/', na Windows i '\')?
 * @param c Znak.
 * @return 1 = oddělovač, 0 = ne.
 */
static int generic_driver_is_dir_sep ( char c ) {
#ifdef _WIN32
    return ( ( c == '/' ) || ( c == '\\' ) ) ? 1 : 0;
#else
    return ( c == '/' ) ? 1 : 0;
#endif
}


/**
 * @brief Jméno obnovovací kopie vedle originálu nebo v náhradním adresáři.
 *
 * `<cesta bez přípony>.rescue-<stamp>[-<seq>].<přípona>`; přípona je část
 * jména souboru od poslední tečky (tečka na začátku jména příponu nezačíná,
 * bez přípony se nic nepřidá). Oddělovač adresářů je '/', na Windows i '\'.
 * S @p dir se místo adresáře originálu použije @p dir (stejné jméno souboru).
 * @param filename Originál (UTF-8).
 * @param dir      Náhradní adresář (UTF-8), NULL = adresář originálu.
 * @param stamp    Čas "YYYYMMDD-HHMMSS".
 * @param seq      Pořadí jména (0 = bez `-N`).
 * @return Nový řetězec (malloc(), uvolní volající free()), NULL = nedostatek paměti.
 */
static char* generic_driver_rescue_name ( const char *filename, const char *dir, const char *stamp, int seq ) {
    const char *base = filename;
    for ( const char *p = filename; *p; p++ ) {
        if ( generic_driver_is_dir_sep ( *p ) ) base = p + 1;
    };
    const char *dot = strrchr ( base, '.' );
    if ( dot == base ) dot = NULL;
    /* kmen = cesta (vedle originálu) nebo jen jméno (v náhradním adresáři) až po příponu */
    const char *stem = dir ? base : filename;
    size_t stem_len = dot ? (size_t) ( dot - stem ) : strlen ( stem );
    const char *ext = dot ? dot : "";
    size_t dir_len = dir ? strlen ( dir ) : 0;
#ifdef _WIN32
    const char *sep = ( dir_len && !generic_driver_is_dir_sep ( dir[dir_len - 1] ) ) ? "\\" : "";
#else
    const char *sep = ( dir_len && !generic_driver_is_dir_sep ( dir[dir_len - 1] ) ) ? "/" : "";
#endif
    char seqbuf[16] = "";
    if ( seq > 0 ) snprintf ( seqbuf, sizeof ( seqbuf ), "-%d", seq );
    size_t prefix_len = dir_len + strlen ( sep ) + stem_len;
    size_t len = prefix_len + strlen ( ".rescue-" ) + strlen ( stamp ) + strlen ( seqbuf ) + strlen ( ext ) + 1;
    char *out = malloc ( len );
    if ( !out ) return NULL;
    if ( dir_len ) memcpy ( out, dir, dir_len );
    memcpy ( &out[dir_len], sep, strlen ( sep ) );
    memcpy ( &out[dir_len + strlen ( sep )], stem, stem_len );
    snprintf ( &out[prefix_len], len - prefix_len, ".rescue-%s%s%s", stamp, seqbuf, ext );
    return out;
}


/**
 * @brief Shoduje se soubor délkou i obsahem s obrazem?
 * @param path Soubor (UTF-8).
 * @param ptr  Obraz.
 * @param size Délka obrazu.
 * @return 1 = shoda bajt po bajtu, 0 = jiný obsah, jiná délka nebo nejde přečíst.
 */
static int generic_driver_file_matches ( const char *path, const uint8_t *ptr, size_t size ) {
    FILE *fh = generic_driver_utils_file_open ( path, "rb" );
    if ( !fh ) return 0;
    uint64_t fsize = 0;
    int same = ( generic_driver_fd_size ( generic_driver_fd_fileno ( fh ), &fsize ) == 0 ) && ( fsize == (uint64_t) size );
    uint8_t *buf = same ? malloc ( GENERIC_DRIVER_RESCUE_CMP_CHUNK ) : NULL;
    if ( same && !buf ) same = 0;
    size_t off = 0;
    while ( same && ( off < size ) ) {
        size_t n = size - off;
        if ( n > GENERIC_DRIVER_RESCUE_CMP_CHUNK ) n = GENERIC_DRIVER_RESCUE_CMP_CHUNK;
        if ( fread ( buf, 1, n, fh ) != n ) same = 0;
        else if ( memcmp ( buf, &ptr[off], n ) != 0 ) same = 0;
        off += n;
    };
    free ( buf );
    fclose ( fh );
    return same;
}


/**
 * @brief Vytvoří úplnou obnovovací kopii obrazu vedle originálu nebo v náhradním adresáři.
 *
 * Nový soubor (O_CREAT | O_EXCL), zápis, fflush(), synchronizace, kontrola
 * délky, fclose(), pak best effort synchronizace adresáře (POSIX,
 * generic_driver_dir_sync()). Při chybě se nedokončený soubor smaže.
 * Adresář @p dir musí existovat.
 * @param filename Originál (UTF-8), podle něj jméno kopie.
 * @param dir      Náhradní adresář (UTF-8), NULL = vedle originálu.
 * @param ptr      Obraz.
 * @param size     Délka obrazu.
 * @param out_path Výstup: cesta k úplné kopii (malloc(), vlastní volající), NULL při chybě.
 * @param phase    Výstup: fáze chyby (při úspěchu beze změny).
 * @return 0 = kopie je úplná a zavřená, -1 = chyba (errno = první chyba).
 */
static int generic_driver_rescue_create ( const char *filename, const char *dir, const uint8_t *ptr, size_t size,
                                          char **out_path, en_GENERIC_DRIVER_SAVE_PHASE *phase ) {
    *out_path = NULL;

    char stamp[32];
    time_t now = time ( NULL );
    struct tm tmv;
    memset ( &tmv, 0, sizeof ( tmv ) );
#ifdef _WIN32
    ( void ) localtime_s ( &tmv, &now );
#else
    ( void ) localtime_r ( &now, &tmv );
#endif
    if ( 0 == strftime ( stamp, sizeof ( stamp ), "%Y%m%d-%H%M%S", &tmv ) ) strcpy ( stamp, "00000000-000000" );

    if ( generic_driver_save_fault_hit ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN ) ) {
        *phase = GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN;
        errno = generic_driver_fault_errno ( EACCES );
        return -1;
    };
    char *path = NULL;
    int fd = -1;
    for ( int seq = 0; seq <= GENERIC_DRIVER_RESCUE_MAX_SEQ; seq++ ) {
        path = generic_driver_rescue_name ( filename, dir, stamp, seq );
        if ( !path ) {
            *phase = GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN;
            errno = ENOMEM;
            return -1;
        };
        fd = generic_driver_utils_file_create_excl ( path );
        if ( fd >= 0 ) break;
        int e = errno;
        free ( path );
        path = NULL;
        if ( e != EEXIST ) {
            *phase = GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN;
            errno = e;
            return -1;
        };
    };
    if ( fd < 0 ) {
        *phase = GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN;
        errno = EEXIST;
        return -1;
    };

    FILE *fh = generic_driver_fd_fdopen ( fd, "wb" );
    if ( !fh ) {
        int e = errno;
        generic_driver_fd_close ( fd );
        generic_driver_utils_file_remove ( path );
        free ( path );
        *phase = GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN;
        errno = e ? e : EIO;
        return -1;
    };

    en_GENERIC_DRIVER_SAVE_PHASE ph = GENERIC_DRIVER_SAVE_PHASE_NONE;
    int err = 0;
    if ( generic_driver_write_all ( fh, ptr, size, GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE ) != 0 ) {
        ph = GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE;
        err = errno;
    };
    if ( !ph ) {
        if ( generic_driver_save_fault_hit ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_FLUSH ) ) err = generic_driver_fault_errno ( ENOSPC );
        else if ( fflush ( fh ) != 0 ) err = errno ? errno : EIO;
        if ( err ) ph = GENERIC_DRIVER_SAVE_PHASE_RESCUE_FLUSH;
    };
    if ( !ph ) {
        if ( generic_driver_sync_phase ( generic_driver_fd_fileno ( fh ), GENERIC_DRIVER_SAVE_PHASE_RESCUE_SYNC ) != 0 ) err = errno ? errno : EIO;
        if ( err ) ph = GENERIC_DRIVER_SAVE_PHASE_RESCUE_SYNC;
    };
    if ( !ph ) {
        uint64_t got = 0;
        if ( generic_driver_save_fault_hit ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_SIZE ) ) err = generic_driver_fault_errno ( EIO );
        else if ( generic_driver_fd_size ( generic_driver_fd_fileno ( fh ), &got ) != 0 ) err = errno ? errno : EIO;
        else if ( got != (uint64_t) size ) err = EIO;
        if ( err ) ph = GENERIC_DRIVER_SAVE_PHASE_RESCUE_SIZE;
    };
    errno = 0;
    int close_rc = fclose ( fh );
    int close_err = errno;
    if ( !ph ) {
        if ( generic_driver_save_fault_hit ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_CLOSE ) ) err = generic_driver_fault_errno ( EIO );
        else if ( close_rc != 0 ) err = close_err ? close_err : EIO;
        if ( err ) ph = GENERIC_DRIVER_SAVE_PHASE_RESCUE_CLOSE;
    };
    if ( ph ) {
        /* nedokončenou kopii nikdy nenabízet */
        generic_driver_utils_file_remove ( path );
        free ( path );
        *phase = ph;
        errno = err ? err : EIO;
        return -1;
    };
    generic_driver_dir_sync ( path );
    *out_path = path;
    return 0;
}


/**
 * @brief Přepíše originál obrazem bez počátečního zkrácení (chybějící případně vytvoří).
 *
 * "r+b" (existující soubor se otevřením nezkrátí), zápis od začátku,
 * fflush(), synchronizace, zkrácení na délku obrazu jen u delšího souboru
 * (a znovu synchronizace), fclose(). Soubor se zavře i po chybě.
 *
 * Chybí-li originál (ENOENT) a @p flags obsahuje
 * GENERIC_DRIVER_SAVE_CREATE_MISSING, vytvoří se výhradně jako nový
 * (O_CREAT | O_EXCL): soubor, který mezitím vznikl, se nepřepíše (ORIG_OPEN,
 * EEXIST). Nový soubor, který se nepodařilo otevřít přes stdio, se smaže;
 * po úspěšném zavření se best effort synchronizuje jeho adresář (POSIX).
 * @param filename Originál (UTF-8).
 * @param ptr      Obraz.
 * @param size     Délka obrazu.
 * @param flags    en_GENERIC_DRIVER_SAVE_FLAGS.
 * @param phase    Výstup: fáze první chyby (při úspěchu beze změny).
 * @return 0 = originál zapsaný a zavřený, -1 = chyba (errno = první chyba).
 */
static int generic_driver_orig_overwrite ( const char *filename, const uint8_t *ptr, size_t size, unsigned flags,
                                           en_GENERIC_DRIVER_SAVE_PHASE *phase ) {
    FILE *fh = NULL;
    int created = 0;
    errno = 0;
    if ( generic_driver_save_fault_hit ( GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN ) ) errno = generic_driver_fault_errno ( EACCES );
    else {
        fh = generic_driver_utils_file_open ( filename, "r+b" );
        if ( !fh && ( errno == ENOENT ) && ( flags & GENERIC_DRIVER_SAVE_CREATE_MISSING ) ) {
            /* originál smazaný za běhu: obnovit jen jako nový soubor */
            int fd = generic_driver_utils_file_create_excl ( filename );
            if ( fd >= 0 ) {
                errno = 0;
                fh = generic_driver_fd_fdopen ( fd, "wb" );
                if ( !fh ) {
                    int e = errno;
                    generic_driver_fd_close ( fd );
                    generic_driver_utils_file_remove ( filename );
                    errno = e ? e : EIO;
                } else {
                    created = 1;
                };
            };
        };
    };
    if ( !fh ) {
        *phase = GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN;
        if ( errno == 0 ) errno = EIO;
        return -1;
    };

    en_GENERIC_DRIVER_SAVE_PHASE ph = GENERIC_DRIVER_SAVE_PHASE_NONE;
    int err = 0;
    if ( fseek ( fh, 0, SEEK_SET ) != 0 ) {
        ph = GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE;
        err = errno ? errno : EIO;
    } else if ( generic_driver_write_all ( fh, ptr, size, GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE ) != 0 ) {
        ph = GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE;
        err = errno;
    };
    if ( !ph ) {
        if ( generic_driver_save_fault_hit ( GENERIC_DRIVER_SAVE_PHASE_ORIG_FLUSH ) ) err = generic_driver_fault_errno ( ENOSPC );
        else if ( fflush ( fh ) != 0 ) err = errno ? errno : EIO;
        if ( err ) ph = GENERIC_DRIVER_SAVE_PHASE_ORIG_FLUSH;
    };
    if ( !ph ) {
        if ( generic_driver_sync_phase ( generic_driver_fd_fileno ( fh ), GENERIC_DRIVER_SAVE_PHASE_ORIG_SYNC ) != 0 ) err = errno ? errno : EIO;
        if ( err ) ph = GENERIC_DRIVER_SAVE_PHASE_ORIG_SYNC;
    };
    if ( !ph ) {
        int fd = generic_driver_fd_fileno ( fh );
        uint64_t cur = 0;
        if ( generic_driver_fd_size ( fd, &cur ) != 0 ) err = errno ? errno : EIO;
        else if ( cur > (uint64_t) size ) {
            if ( generic_driver_save_fault_hit ( GENERIC_DRIVER_SAVE_PHASE_ORIG_TRUNCATE ) ) err = generic_driver_fault_errno ( EIO );
            else if ( generic_driver_fd_truncate ( fd, (uint64_t) size ) != 0 ) err = errno ? errno : EIO;
            else if ( generic_driver_fd_sync ( fd ) != 0 ) err = errno ? errno : EIO;
        };
        if ( err ) ph = GENERIC_DRIVER_SAVE_PHASE_ORIG_TRUNCATE;
    };
    errno = 0;
    int close_rc = fclose ( fh );
    int close_err = errno;
    if ( !ph ) {
        if ( generic_driver_save_fault_hit ( GENERIC_DRIVER_SAVE_PHASE_ORIG_CLOSE ) ) err = generic_driver_fault_errno ( EIO );
        else if ( close_rc != 0 ) err = close_err ? close_err : EIO;
        if ( err ) ph = GENERIC_DRIVER_SAVE_PHASE_ORIG_CLOSE;
    };
    if ( ph ) {
        *phase = ph;
        errno = err ? err : EIO;
        return -1;
    };
    if ( created ) generic_driver_dir_sync ( filename );
    return 0;
}


/**
 * @brief Zapíše selhání do @p rescue a vrátí EXIT_FAILURE.
 * @param rescue Kopie média.
 * @param phase  Fáze chyby.
 * @param err    errno chyby (0 = neznámé, zapíše se EIO).
 * @return EXIT_FAILURE (errno = @p err nebo EIO).
 */
static int generic_driver_save_failed ( st_GENERIC_DRIVER_RESCUE *rescue, en_GENERIC_DRIVER_SAVE_PHASE phase, int err ) {
    rescue->fail_phase = phase;
    rescue->fail_errno = err ? err : EIO;
    errno = rescue->fail_errno;
    return EXIT_FAILURE;
}


static int generic_driver_replace_complete ( const char *filename, const uint8_t *ptr, size_t size, unsigned flags,
                                             en_GENERIC_DRIVER_SAVE_PHASE *phase ) {
    char *staging = NULL;
    if ( generic_driver_rescue_create ( filename, NULL, ptr, size, &staging, phase ) != 0 ) return -1;
    int rc = -1;
    if ( generic_driver_save_fault_hit ( GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN ) ) {
        errno = generic_driver_fault_errno ( EACCES );
    } else {
#ifdef _WIN32
        int src_len = MultiByteToWideChar ( CP_UTF8, MB_ERR_INVALID_CHARS, staging, -1, NULL, 0 );
        int dst_len = MultiByteToWideChar ( CP_UTF8, MB_ERR_INVALID_CHARS, filename, -1, NULL, 0 );
        wchar_t *src = src_len > 0 ? malloc ( (size_t)src_len * sizeof ( *src ) ) : NULL;
        wchar_t *dst = dst_len > 0 ? malloc ( (size_t)dst_len * sizeof ( *dst ) ) : NULL;
        if ( src && dst && MultiByteToWideChar ( CP_UTF8, MB_ERR_INVALID_CHARS, staging, -1, src, src_len )
             && MultiByteToWideChar ( CP_UTF8, MB_ERR_INVALID_CHARS, filename, -1, dst, dst_len ) ) {
            DWORD mode = MOVEFILE_WRITE_THROUGH;
            HANDLE file = CreateFileW ( dst, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL );
            if ( file != INVALID_HANDLE_VALUE ) {
                BY_HANDLE_FILE_INFORMATION info;
                if ( GetFileInformationByHandle ( file, &info ) && info.nNumberOfLinks == 1
                     && !( info.dwFileAttributes & ( FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY ) ) ) {
                    mode |= MOVEFILE_REPLACE_EXISTING;
                } else mode = 0;
                CloseHandle ( file );
            } else if ( GetLastError ( ) != ERROR_FILE_NOT_FOUND || !( flags & GENERIC_DRIVER_SAVE_CREATE_MISSING ) ) mode = 0;
            if ( mode && MoveFileExW ( src, dst, mode ) ) rc = 0;
            else errno = EACCES;
        } else errno = src_len && dst_len ? ENOMEM : EINVAL;
        free ( src );
        free ( dst );
#else
        struct stat original;
        if ( lstat ( filename, &original ) == 0 ) {
            if ( !S_ISREG ( original.st_mode ) || original.st_nlink != 1 ) errno = EACCES;
            else if ( chmod ( staging, original.st_mode & 0777 ) == 0 ) rc = rename ( staging, filename );
        } else if ( errno == ENOENT && ( flags & GENERIC_DRIVER_SAVE_CREATE_MISSING ) ) {
            /* Link without replacing a file that has appeared since the check. */
            rc = link ( staging, filename );
        }
#endif
    }
    int err = errno;
    generic_driver_utils_file_remove ( staging );
    free ( staging );
    if ( rc != 0 ) {
        *phase = GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN;
        errno = err;
    }
    return rc;
}

int generic_driver_save_memory_safe ( st_HANDLER *h, const char *filename, const char *fallback_dir,
                                      unsigned flags, st_GENERIC_DRIVER_RESCUE *rescue ) {
    if ( !rescue ) {
        errno = EINVAL;
        return EXIT_FAILURE;
    };
    rescue->fail_phase = GENERIC_DRIVER_SAVE_PHASE_NONE;
    rescue->fail_errno = 0;
    rescue->fallback_phase = GENERIC_DRIVER_SAVE_PHASE_NONE;
    rescue->fallback_errno = 0;
    if ( !h || !h->driver || !filename || !filename[0]
         || ( EXIT_SUCCESS != generic_driver_memory_operation_internal_bootstrap ( h ) ) ) {
        return generic_driver_save_failed ( rescue, GENERIC_DRIVER_SAVE_PHASE_NONE, EINVAL );
    };
    generic_driver_save_fault_init ( );

    const uint8_t *ptr = h->spec.memspec.ptr;
    const size_t size = h->spec.memspec.size;
    en_GENERIC_DRIVER_SAVE_PHASE ph = GENERIC_DRIVER_SAVE_PHASE_NONE;

    /* 1. úplná obnovovací kopie (nebo dřívější, pokud se bajtově shoduje) */
    if ( !( rescue->path && generic_driver_file_matches ( rescue->path, ptr, size ) ) ) {
        char *fresh = NULL;
        if ( generic_driver_rescue_create ( filename, NULL, ptr, size, &fresh, &ph ) != 0 ) {
            const int err = errno;
            /* 1b. vedle originálu nejde: náhradní adresář */
            if ( fallback_dir && fallback_dir[0] ) {
                en_GENERIC_DRIVER_SAVE_PHASE fph = GENERIC_DRIVER_SAVE_PHASE_NONE;
                int ferr = 0;
                if ( generic_driver_utils_mkdir_p ( fallback_dir ) != 0 ) {
                    fph = GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN;
                    ferr = errno;
                } else if ( generic_driver_rescue_create ( filename, fallback_dir, ptr, size, &fresh, &fph ) != 0 ) {
                    ferr = errno;
                };
                if ( !fresh ) {
                    rescue->fallback_phase = fph ? fph : GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN;
                    rescue->fallback_errno = ferr ? ferr : EIO;
                };
            };
            if ( !fresh ) {
                /* originál netknutý; dřívější úplná kopie (je-li) zůstává */
                return generic_driver_save_failed ( rescue, ph, err );
            };
        };
        if ( rescue->path ) {
            /* starší kopie téhož média: nahradila ji úplná novější */
            if ( ( generic_driver_utils_file_remove ( rescue->path ) != 0 ) && ( errno != ENOENT ) ) {
                fprintf ( stderr, "generic_driver: the older rescue copy '%s' could not be removed: %s\n",
                          rescue->path, strerror ( errno ) );
            };
            free ( rescue->path );
        };
        rescue->path = fresh;
    };

    /* 2. volající originál přepsat nesmí: data jsou v úplné kopii */
    if ( flags & GENERIC_DRIVER_SAVE_RESCUE_ONLY ) {
        return generic_driver_save_failed ( rescue, GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, ECANCELED );
    };

    /* 2. přepis originálu; při chybě kopie zůstává pro obnovu */
    const int result = ( flags & GENERIC_DRIVER_SAVE_ATOMIC_REPLACE )
        ? generic_driver_replace_complete ( filename, ptr, size, flags, &ph )
        : generic_driver_orig_overwrite ( filename, ptr, size, flags, &ph );
    if ( result != 0 ) {
        return generic_driver_save_failed ( rescue, ph, errno );
    };

    /* 3. originál je celý a zavřený: kopie už není potřeba */
    if ( ( generic_driver_utils_file_remove ( rescue->path ) != 0 ) && ( errno != ENOENT ) ) {
        fprintf ( stderr, "generic_driver: the rescue copy '%s' could not be removed: %s\n",
                  rescue->path, strerror ( errno ) );
    };
    free ( rescue->path );
    rescue->path = NULL;
    return EXIT_SUCCESS;
}


const char* generic_driver_rescue_path ( const st_GENERIC_DRIVER_RESCUE *rescue ) {
    return rescue ? rescue->path : NULL;
}


void generic_driver_rescue_forget ( st_GENERIC_DRIVER_RESCUE *rescue ) {
    if ( !rescue ) return;
    free ( rescue->path );
    rescue->path = NULL;
    rescue->fail_phase = GENERIC_DRIVER_SAVE_PHASE_NONE;
    rescue->fail_errno = 0;
    rescue->fallback_phase = GENERIC_DRIVER_SAVE_PHASE_NONE;
    rescue->fallback_errno = 0;
}


/**
 * @brief Uzavře handler — zavolá close_cb driveru.
 *
 * @param h handler k uzavření
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_close ( st_HANDLER *h ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;

    if ( d == NULL ) {
        return EXIT_FAILURE;
    }

    if ( !d->close_cb ) {
        d->err = GENERIC_DRIVER_ERROR_CB_NOT_EXIST;
        return EXIT_FAILURE;
    }
    return d->close_cb ( h );
}


/**
 * @brief Nastaví nebo zruší read-only příznak handleru.
 *
 * @param h        handler
 * @param readonly 0 = zrušit ochranu, nenulová = nastavit ochranu
 */
void generic_driver_set_handler_readonly_status ( st_HANDLER *h, int readonly ) {
    if ( readonly == 0 ) {
        h->status &= ~HANDLER_STATUS_READ_ONLY;
    } else {
        h->status |= HANDLER_STATUS_READ_ONLY;
    }
}


/**
 * @brief Připraví driver na následující I/O operaci.
 *
 * Pokud driver má prepare_cb, zavolá ho. Prepare callback může nastavit
 * *buffer na přímý ukazatel do interních dat (optimalizace pro paměťový
 * handler). Pokud po prepare_cb zůstane *buffer == NULL, nastaví se
 * na work_buffer (záložní buffer dodaný volajícím).
 *
 * @param h           handler
 * @param offset      offset v datech
 * @param buffer      [out] ukazatel na buffer pro I/O
 * @param work_buffer záložní buffer (použije se pokud prepare_cb nenastaví *buffer)
 * @param buffer_size požadovaná velikost
 * @return EXIT_SUCCESS / EXIT_FAILURE
 *
 * @note Neví, zda bude následovat čtení, nebo zápis: driver s realokací obraz
 *       zvětší vždy (přidaná část je vynulovaná). Kdo jen čte, použije
 *       generic_driver_read() nebo generic_driver_direct_read().
 */
int generic_driver_prepare ( st_HANDLER *h, uint32_t offset, void **buffer, void *work_buffer, uint32_t buffer_size ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;

    if ( d == NULL ) {
        return EXIT_FAILURE;
    }

    if ( d->prepare_cb != NULL ) {
        if ( EXIT_SUCCESS != d->prepare_cb ( h, offset, buffer, buffer_size ) ) return EXIT_FAILURE;
    }
    if ( *buffer == NULL ) {
        *buffer = work_buffer;
    }
    return EXIT_SUCCESS;
}


/**
 * @brief Čtení z již připraveného driveru (po zavolání generic_driver_prepare).
 *
 * @param h           handler
 * @param offset      offset v datech
 * @param buffer      cílový buffer
 * @param buffer_size počet bajtů ke čtení
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_ppread ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t buffer_size ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;

    if ( d == NULL ) {
        return EXIT_FAILURE;
    }

    if ( d->read_cb == NULL ) {
        d->err = GENERIC_DRIVER_ERROR_CB_NOT_EXIST;
        return EXIT_FAILURE;
    }

    uint32_t result_len;
    int result = d->read_cb ( h, offset, buffer, buffer_size, &result_len );
    if ( ( result != EXIT_SUCCESS ) || ( result_len != buffer_size ) ) {
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}


/**
 * @brief Zápis do již připraveného driveru (po zavolání generic_driver_prepare).
 *
 * @param h           handler
 * @param offset      offset v datech
 * @param buffer      zdrojový buffer
 * @param buffer_size počet bajtů k zápisu
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_ppwrite ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t buffer_size ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;

    if ( d == NULL ) {
        return EXIT_FAILURE;
    }

    if ( d->write_cb == NULL ) {
        d->err = GENERIC_DRIVER_ERROR_CB_NOT_EXIST;
        return EXIT_FAILURE;
    }

    uint32_t result_len;
    int result = d->write_cb ( h, offset, buffer, buffer_size, &result_len );
    if ( ( result != EXIT_SUCCESS ) || ( result_len != buffer_size ) ) {
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}


/**
 * @brief Ověří, že čtený rozsah leží celý v paměťovém obrazu.
 *
 * Volá se před prepare_cb, protože ten o směru operace neví a driver
 * s realokací by obraz kvůli čtení zvětšil. Jiný než otevřený paměťový
 * handler neposuzuje; jeho stav a rozsah ohlásí callbacky.
 *
 * @param h           handler
 * @param offset      offset v datech
 * @param buffer_size počet bajtů ke čtení
 * @return EXIT_SUCCESS, nebo EXIT_FAILURE: offset > size
 *         (GENERIC_DRIVER_ERROR_SEEK), offset + buffer_size > size
 *         (GENERIC_DRIVER_ERROR_SIZE)
 *
 * @post Při chybě je h->err == HANDLER_ERROR_NONE a chyba je v d->err,
 *       stejně jako ji hlásí read_cb. Obraz se nemění.
 */
static int generic_driver_check_read_range ( st_HANDLER *h, uint32_t offset, uint32_t buffer_size ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;

    if ( ( d == NULL ) || ( h->type != HANDLER_TYPE_MEMORY ) ) return EXIT_SUCCESS;
    if ( !( h->status & HANDLER_STATUS_READY ) || ( h->spec.memspec.ptr == NULL ) ) return EXIT_SUCCESS;

    uint32_t size = h->spec.memspec.size;
    if ( ( offset <= size ) && ( buffer_size <= size - offset ) ) return EXIT_SUCCESS;

    h->err = HANDLER_ERROR_NONE;
    d->err = ( offset > size ) ? GENERIC_DRIVER_ERROR_SEEK : GENERIC_DRIVER_ERROR_SIZE;
    return EXIT_FAILURE;
}


/**
 * @brief Jednokrokové čtení (interně volá prepare + ppread).
 *
 * Čtení za koncem paměťového obrazu skončí chybou a obraz nezvětší,
 * ani když to driver umí (od 2.2.1).
 *
 * @param h           handler
 * @param offset      offset v datech
 * @param buffer      cílový buffer
 * @param buffer_size počet bajtů ke čtení
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_read ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t buffer_size ) {
    if ( EXIT_SUCCESS != generic_driver_check_read_range ( h, offset, buffer_size ) ) return EXIT_FAILURE;
    void *work_buffer = NULL;
    if ( EXIT_SUCCESS != generic_driver_prepare ( h, offset, &work_buffer, NULL, buffer_size ) ) return EXIT_FAILURE;
    return generic_driver_ppread ( h, offset, buffer, buffer_size );
}


/**
 * @brief Přímé čtení s optimalizací pro paměťový handler.
 *
 * Po prepare může *buffer ukazovat přímo do interních dat paměťového
 * handleru (vyhnutí se kopírování). Pro souborový handler se data
 * přečtou do work_buffer. Čtení za koncem paměťového obrazu skončí chybou
 * a obraz nezvětší, ani když to driver umí (od 2.2.1); *buffer je pak NULL.
 *
 * @param h           handler
 * @param offset      offset v datech
 * @param buffer      [in/out] ukazatel na buffer — po návratu ukazuje na data
 * @param work_buffer záložní buffer
 * @param buffer_size počet bajtů ke čtení
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_direct_read ( st_HANDLER *h, uint32_t offset, void **buffer, void *work_buffer, uint32_t buffer_size ) {
    if ( EXIT_SUCCESS != generic_driver_check_read_range ( h, offset, buffer_size ) ) {
        *buffer = NULL;
        return EXIT_FAILURE;
    }
    if ( EXIT_SUCCESS != generic_driver_prepare ( h, offset, buffer, work_buffer, buffer_size ) ) return EXIT_FAILURE;
    return generic_driver_ppread ( h, offset, *buffer, buffer_size );
}


/**
 * @brief Jednokrokový zápis (interně volá prepare + ppwrite).
 *
 * @param h           handler
 * @param offset      offset v datech
 * @param buffer      zdrojový buffer
 * @param buffer_size počet bajtů k zápisu
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_write ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t buffer_size ) {
    void *work_buffer = NULL;
    if ( EXIT_SUCCESS != generic_driver_prepare ( h, offset, &work_buffer, NULL, buffer_size ) ) return EXIT_FAILURE;
    return generic_driver_ppwrite ( h, offset, buffer, buffer_size );
}


/**
 * @brief Změní velikost média (truncate).
 *
 * @param h    handler
 * @param size nová velikost
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_truncate ( st_HANDLER *h, uint32_t size ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;

    if ( d == NULL ) {
        return EXIT_FAILURE;
    }

    if ( d->truncate_cb != NULL ) {
        if ( EXIT_SUCCESS != d->truncate_cb ( h, size ) ) return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}


/**
 * @name Zabudované callbacky
 *
 * Níže jsou předdefinované sady callbacků pro souborový a paměťový driver.
 * Aktivují se předvolbami GENERIC_DRIVER_FILE_CB a GENERIC_DRIVER_MEMORY_CB
 * v headeru. Jsou určeny pro projekty, které nepotřebují vlastní
 * implementaci driverů (v tomto projektu se místo nich používají
 * src/generic_driver/file_driver.c a memory_driver.c).
 * @{
 */


/**
 * @name Zabudovaný souborový driver (GENERIC_DRIVER_FILE_CB)
 *
 * Aktivace: #define GENERIC_DRIVER_FILE_CB před #include "generic_driver.h"
 *
 * Poskytuje kompletní sadu callbacků pro práci se soubory přes stdio:
 * open/close/read/write/truncate. Truncate je platformově podmíněný
 * (WINDOWS: SetEndOfFile, LINUX: ftruncate).
 *
 * Inicializace: generic_driver_file_init(&driver) nebo
 *               generic_driver_file_init(NULL) pro dynamickou alokaci.
 * @{
 */
#ifdef GENERIC_DRIVER_FILE_CB


/**
 * @brief Callback pro čtení ze souboru.
 *
 * @param h           handler (typ HANDLER_TYPE_FILE)
 * @param offset      offset v souboru
 * @param buffer      cílový buffer
 * @param count_bytes počet bajtů ke čtení
 * @param readlen     [out] skutečně přečtený počet bajtů
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_read_file_cb ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t count_bytes, uint32_t *readlen ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_FILESPC *filespec = &h->spec.filespec;

    *readlen = 0;

    if ( EXIT_SUCCESS != generic_driver_file_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

    FILE *fh = filespec->fh;

    if ( EXIT_SUCCESS != fseek ( fh, offset, SEEK_SET ) ) {
        d->err = GENERIC_DRIVER_ERROR_SEEK;
        return EXIT_FAILURE;
    }

#ifdef WINDOWS
    /* stdio bug projevující se při "RW" mode */
    fseek ( fh, ftell ( fh ), SEEK_SET );
#endif

    *readlen = fread ( buffer, 1, count_bytes, fh );
    if ( *readlen != count_bytes ) {
        d->err = GENERIC_DRIVER_ERROR_READ;
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}


/**
 * @brief Callback pro zápis do souboru.
 *
 * @param h           handler (typ HANDLER_TYPE_FILE)
 * @param offset      offset v souboru
 * @param buffer      zdrojový buffer
 * @param count_bytes počet bajtů k zápisu
 * @param writelen    [out] skutečně zapsaný počet bajtů
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_write_file_cb ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t count_bytes, uint32_t *writelen ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_FILESPC *filespec = &h->spec.filespec;

    *writelen = 0;

    if ( EXIT_SUCCESS != generic_driver_file_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

    if ( h->status & HANDLER_STATUS_READ_ONLY ) {
        h->err = HANDLER_ERROR_WRITE_PROTECTED;
        return EXIT_FAILURE;
    }

    FILE *fh = filespec->fh;

    if ( EXIT_SUCCESS != fseek ( fh, offset, SEEK_SET ) ) {
        d->err = GENERIC_DRIVER_ERROR_SEEK;
        return EXIT_FAILURE;
    }

#ifdef WINDOWS
    /* stdio bug projevující se při "RW" mode */
    fseek ( fh, ftell ( fh ), SEEK_SET );
#endif

    *writelen = fwrite ( buffer, 1, count_bytes, fh );
    if ( *writelen != count_bytes ) {
        d->err = GENERIC_DRIVER_ERROR_WRITE;
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}


/**
 * @brief Callback pro zkrácení souboru na požadovanou délku.
 *
 * Platformově podmíněný (WINDOWS: SetEndOfFile, LINUX: ftruncate).
 *
 * @param h    handler (typ HANDLER_TYPE_FILE)
 * @param size nová velikost souboru
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_truncate_file_cb ( st_HANDLER *h, uint32_t size ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;

    if ( EXIT_SUCCESS != generic_driver_file_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

    if ( h->status & HANDLER_STATUS_READ_ONLY ) {
        h->err = HANDLER_ERROR_WRITE_PROTECTED;
        return EXIT_FAILURE;
    }

    FILE *fh = h->spec.filespec.fh;

    if ( fh == NULL ) {
        d->err = GENERIC_DRIVER_ERROR_NOT_READY;
        return EXIT_FAILURE;
    }

#if defined(WINDOWS)
    /* Audit M-13: `SetEndOfFile()` očekává `HANDLE`, ne `FILE*`.
     * Správná cesta je `_get_osfhandle(_fileno(fh))` nebo použít
     * `_chsize_s()` (MSVC CRT) pracující přímo s file descriptorem.
     * Celá větev je aktivní jen při `#define WINDOWS` který není
     * v aktuálním buildu používán (MSYS2/MinGW používá POSIX fallback
     * níže). */
    fflush ( fh );
    if ( EXIT_SUCCESS != _chsize_s ( _fileno ( fh ), size ) ) {
        d->err = GENERIC_DRIVER_ERROR_TRUNCATE;
        return EXIT_FAILURE;
    }
#elif defined(LINUX)
    if ( EXIT_SUCCESS != ftruncate ( fileno ( fh ), size ) ) {
        d->err = GENERIC_DRIVER_ERROR_TRUNCATE;
        return EXIT_FAILURE;
    }
#else
    /* POSIX fallback (MSYS2/MinGW) */
    if ( EXIT_SUCCESS != ftruncate ( fileno ( fh ), size ) ) {
        d->err = GENERIC_DRIVER_ERROR_TRUNCATE;
        return EXIT_FAILURE;
    }
#endif

    return EXIT_SUCCESS;
}


/**
 * @brief Callback pro otevření souborového handleru.
 *
 * @param h handler (typ HANDLER_TYPE_FILE, spec.filespec musí mít nastavený
 *                   filename a open_mode)
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_open_file_cb ( st_HANDLER *h ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_FILESPC *filespec = &h->spec.filespec;

    int fl_readonly = 1;
    char *txt_mode = "rb";

    h->err = HANDLER_ERROR_NONE;
    d->err = GENERIC_DRIVER_ERROR_NONE;

    if ( h->status & HANDLER_STATUS_READY ) {
        d->err = GENERIC_DRIVER_ERROR_HANDLER_IS_BUSY;
        return EXIT_FAILURE;
    }

    if ( h->type != HANDLER_TYPE_FILE ) {
        d->err = GENERIC_DRIVER_ERROR_HANDLER_TYPE;
        return EXIT_FAILURE;
    }

    if ( filespec->fh != NULL ) {
        d->err = GENERIC_DRIVER_ERROR_HANDLER_IS_BUSY;
        return EXIT_FAILURE;
    }

    d->err = GENERIC_DRIVER_ERROR_NONE;
    h->status = HANDLER_STATUS_NOT_READY;

    switch ( filespec->open_mode ) {
        case FILE_DRIVER_OPMODE_RO:
            txt_mode = "rb";
            fl_readonly = 1;
            break;

        case FILE_DRIVER_OPMODE_RW:
            txt_mode = "r+b";
            fl_readonly = 0;
            break;

        case FILE_DRIVER_OPMODE_W:
            txt_mode = "w+b";
            fl_readonly = 0;
            break;
    }

    filespec->fh = generic_driver_utils_file_open ( filespec->filename, txt_mode );

    if ( !filespec->fh ) {
        d->err = GENERIC_DRIVER_ERROR_FOPEN;
        return EXIT_FAILURE;
    }

    h->status = HANDLER_STATUS_READY;

    if ( fl_readonly ) {
        h->status |= HANDLER_STATUS_READ_ONLY;
    }

    return EXIT_SUCCESS;
}


/**
 * @brief Callback pro zavření souborového handleru.
 *
 * @param h handler (typ HANDLER_TYPE_FILE)
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_close_file_cb ( st_HANDLER *h ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_FILESPC *filespec = &h->spec.filespec;

    if ( EXIT_SUCCESS != generic_driver_file_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

    /* Kontrola fclose (audit M-14): na buffered I/O může selhat při
     * flush (plný disk, I/O chyba). Doplňuje H-3 fix ve save_memory.
     * Výsledek propagujeme, ale filespec->fh vždy zneplatníme, aby
     * se předešlo double-close. */
    int fclose_ret = fclose ( filespec->fh );

    filespec->fh = NULL;

    if ( fclose_ret != 0 ) {
        d->err = GENERIC_DRIVER_ERROR_WRITE;
        h->status = HANDLER_STATUS_NOT_READY;
        return EXIT_FAILURE;
    }

    h->err = HANDLER_ERROR_NONE;
    d->err = GENERIC_DRIVER_ERROR_NONE;
    h->status = HANDLER_STATUS_NOT_READY;

    return EXIT_SUCCESS;
}


/**
 * @brief Inicializuje souborový driver se zabudovanými callbacky.
 *
 * @param d ukazatel na driver; pokud je NULL, bude dynamicky alokován
 * @return ukazatel na inicializovaný driver
 */
st_DRIVER* generic_driver_file_init ( st_DRIVER *d ) {

    if ( d == NULL ) {
        d = generic_driver_utils_mem_alloc0 ( sizeof ( st_DRIVER ) );
        /* Pokud alokace selhala, nelze pokračovat k setupu (generic_driver_setup
         * dereferencuje d). */
        if ( d == NULL ) return NULL;
    }

    generic_driver_setup (
                           d,
                           generic_driver_open_file_cb,
                           generic_driver_close_file_cb,
                           generic_driver_read_file_cb,
                           generic_driver_write_file_cb,
                           NULL,
                           generic_driver_truncate_file_cb );

    return d;
}


/** @} */

#endif /* GENERIC_DRIVER_FILE_CB */


/**
 * @name Zabudovaný paměťový driver (GENERIC_DRIVER_MEMORY_CB)
 *
 * Aktivace: #define GENERIC_DRIVER_MEMORY_CB před #include "generic_driver.h"
 *
 * Volitelně: #define GENERIC_DRIVER_MEMORY_CB_USE_REALLOC
 *   — povolí automatické zvětšování bufferu v prepare_cb, pokud má handler
 *     nastaven memspec.swelling_enabled != 0.
 *
 * Poskytuje kompletní sadu callbacků pro práci s paměťovým bufferem:
 * open/close/read/write/prepare/truncate.
 *
 * Optimalizace: read/write callbacky detekují případ, kdy buffer ukazuje
 * přímo do interních dat (výsledek prepare_cb), a v takovém případě
 * neprovádí kopírování.
 *
 * Inicializace: generic_driver_memory_init(&driver) nebo
 *               generic_driver_memory_init(NULL) pro dynamickou alokaci.
 * @{
 */
#ifdef GENERIC_DRIVER_MEMORY_CB


/**
 * Callback pro přípravu požadované části obrazu v paměti.
 *
 * Nastaví *buffer na přímý ukazatel do interního bufferu handleru.
 * Při GENERIC_DRIVER_MEMORY_CB_USE_REALLOC a swelling_enabled může
 * automaticky zvětšit buffer pokud je požadovaná oblast větší; přidaná
 * část je vynulovaná.
 *
 * @param h           handler (typ HANDLER_TYPE_MEMORY)
 * @param offset      offset v datech
 * @param buffer      [out] ukazatel na přímý přístup do interních dat
 * @param count_bytes požadovaný počet bajtů
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_prepare_memory_cb ( st_HANDLER *h, uint32_t offset, void **buffer, uint32_t count_bytes ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_MEMSPC *memspec = &h->spec.memspec;

    if ( EXIT_SUCCESS != generic_driver_memory_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

#ifndef GENERIC_DRIVER_MEMORY_CB_USE_REALLOC
    if ( memspec->ptr == NULL ) {
        d->err = GENERIC_DRIVER_ERROR_NOT_READY;
        return EXIT_FAILURE;
    }
#endif

    *buffer = NULL;

    /* Kontrola přetečení uint32_t v součtu offset + count_bytes. */
    if ( count_bytes > UINT32_MAX - offset ) {
        d->err = GENERIC_DRIVER_ERROR_SIZE;
        return EXIT_FAILURE;
    }

    uint32_t need_size = offset + count_bytes;

#ifdef GENERIC_DRIVER_MEMORY_CB_USE_REALLOC

    if ( memspec->swelling_enabled ) {
        if ( ( offset > memspec->size ) || ( need_size > memspec->size ) ) {
            if ( h->status & HANDLER_STATUS_READ_ONLY ) {
                h->err = HANDLER_ERROR_WRITE_PROTECTED;
                return EXIT_FAILURE;
            }

            memspec->updated = 1;

            uint8_t *new_ptr = realloc ( memspec->ptr, need_size );

            if ( new_ptr == NULL ) {
                d->err = GENERIC_DRIVER_ERROR_REALLOC;
                return EXIT_FAILURE;
            }

            memset ( &new_ptr[memspec->size], 0x00, need_size - memspec->size );
            memspec->ptr = new_ptr;
            memspec->size = need_size;
        }
    } else {
        if ( offset > memspec->size ) {
            d->err = GENERIC_DRIVER_ERROR_SEEK;
            return EXIT_FAILURE;
        }

        if ( need_size > memspec->size ) {
            d->err = GENERIC_DRIVER_ERROR_SIZE;
            return EXIT_FAILURE;
        }
    }

#else

    if ( offset > memspec->size ) {
        d->err = GENERIC_DRIVER_ERROR_SEEK;
        return EXIT_FAILURE;
    }

    if ( need_size > memspec->size ) {
        d->err = GENERIC_DRIVER_ERROR_SIZE;
        return EXIT_FAILURE;
    }

#endif

    *buffer = &memspec->ptr[offset];

    return EXIT_SUCCESS;
}


/**
 * Callback pro čtení z paměti.
 *
 * Optimalizace: pokud buffer ukazuje přímo na &memspec->ptr[offset]
 * (výsledek prepare_cb), neprovádí se kopírování.
 *
 * @param h           handler (typ HANDLER_TYPE_MEMORY)
 * @param offset      offset v datech
 * @param buffer      cílový buffer
 * @param count_bytes počet bajtů ke čtení
 * @param readlen     [out] skutečně přečtený počet bajtů
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_read_memory_cb ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t count_bytes, uint32_t *readlen ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_MEMSPC *memspec = &h->spec.memspec;

    *readlen = 0;

    if ( EXIT_SUCCESS != generic_driver_memory_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

    if ( offset > memspec->size ) {
        d->err = GENERIC_DRIVER_ERROR_SEEK;
        return EXIT_FAILURE;
    }

    /* Kontrola přetečení uint32_t: count_bytes nesmí být větší než zbytek paměti od offsetu. */
    if ( count_bytes > memspec->size - offset ) {
        d->err = GENERIC_DRIVER_ERROR_SIZE;
        return EXIT_FAILURE;
    }

    *readlen = count_bytes;
    if ( &memspec->ptr[offset] != buffer ) {
        memmove ( buffer, &memspec->ptr[offset], count_bytes );
    }

    return EXIT_SUCCESS;
}


/**
 * Callback pro zápis do paměti.
 *
 * Optimalizace: pokud buffer ukazuje přímo na &memspec->ptr[offset]
 * (výsledek prepare_cb), neprovádí se kopírování.
 * Nastaví memspec->updated = 1 při skutečném zápisu.
 *
 * @param h           handler (typ HANDLER_TYPE_MEMORY)
 * @param offset      offset v datech
 * @param buffer      zdrojový buffer
 * @param count_bytes počet bajtů k zápisu
 * @param writelen    [out] skutečně zapsaný počet bajtů
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_write_memory_cb ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t count_bytes, uint32_t *writelen ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_MEMSPC *memspec = &h->spec.memspec;

    *writelen = 0;

    if ( EXIT_SUCCESS != generic_driver_memory_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

    if ( h->status & HANDLER_STATUS_READ_ONLY ) {
        h->err = HANDLER_ERROR_WRITE_PROTECTED;
        return EXIT_FAILURE;
    }

    if ( offset > memspec->size ) {
        d->err = GENERIC_DRIVER_ERROR_SEEK;
        return EXIT_FAILURE;
    }

    /* Kontrola přetečení uint32_t: count_bytes nesmí být větší než zbytek paměti od offsetu. */
    if ( count_bytes > memspec->size - offset ) {
        d->err = GENERIC_DRIVER_ERROR_SIZE;
        return EXIT_FAILURE;
    }

    *writelen = count_bytes;
    if ( &memspec->ptr[offset] != buffer ) {
        memspec->updated = 1;
        memmove ( &memspec->ptr[offset], buffer, count_bytes );
    }

    return EXIT_SUCCESS;
}


/**
 * Callback pro zkrácení/změnu velikosti paměťového bufferu.
 *
 * Část přidaná při prodloužení je vynulovaná.
 *
 * @param h    handler (typ HANDLER_TYPE_MEMORY)
 * @param size nová velikost (musí být >= 1)
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_truncate_memory_cb ( st_HANDLER *h, uint32_t size ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_MEMSPC *memspec = &h->spec.memspec;

    if ( EXIT_SUCCESS != generic_driver_memory_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

    if ( h->status & HANDLER_STATUS_READ_ONLY ) {
        h->err = HANDLER_ERROR_WRITE_PROTECTED;
        return EXIT_FAILURE;
    }

    if ( size < 1 ) {
        d->err = GENERIC_DRIVER_ERROR_SIZE;
        return EXIT_FAILURE;
    }

    memspec->updated = 1;

    uint8_t *new_ptr = realloc ( memspec->ptr, size );

    if ( new_ptr == NULL ) {
        d->err = GENERIC_DRIVER_ERROR_REALLOC;
        return EXIT_FAILURE;
    }

    if ( size > memspec->size ) memset ( &new_ptr[memspec->size], 0x00, size - memspec->size );
    memspec->ptr = new_ptr;
    memspec->size = size;

    return EXIT_SUCCESS;
}


/**
 * Callback pro otevření nového paměťového handleru.
 *
 * Alokuje paměťový buffer o velikosti memspec->open_size.
 *
 * @param h handler (typ HANDLER_TYPE_MEMORY, memspec.open_size musí být >= 1)
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_open_memory_cb ( st_HANDLER *h ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_MEMSPC *memspec = &h->spec.memspec;

    h->err = HANDLER_ERROR_NONE;
    d->err = GENERIC_DRIVER_ERROR_NONE;

    if ( h->status & HANDLER_STATUS_READY ) {
        d->err = GENERIC_DRIVER_ERROR_HANDLER_IS_BUSY;
        return EXIT_FAILURE;
    }

    if ( h->type != HANDLER_TYPE_MEMORY ) {
        d->err = GENERIC_DRIVER_ERROR_HANDLER_TYPE;
        return EXIT_FAILURE;
    }

    if ( memspec->ptr != NULL ) {
        d->err = GENERIC_DRIVER_ERROR_HANDLER_IS_BUSY;
        return EXIT_FAILURE;
    }

    if ( memspec->open_size < 1 ) {
        d->err = GENERIC_DRIVER_ERROR_SIZE;
        return EXIT_FAILURE;
    }

    d->err = GENERIC_DRIVER_ERROR_NONE;
    h->status = HANDLER_STATUS_NOT_READY;

    uint8_t *new_ptr = malloc ( memspec->open_size );

    if ( new_ptr == NULL ) {
        d->err = GENERIC_DRIVER_ERROR_MALLOC;
        return EXIT_FAILURE;
    }

    memspec->ptr = new_ptr;
    memspec->size = memspec->open_size;

    memspec->updated = 0;
    h->status = HANDLER_STATUS_READY;

    return EXIT_SUCCESS;
}


/**
 * Callback pro uzavření paměťového handleru.
 * Uvolní alokovaný buffer.
 *
 * @param h handler (typ HANDLER_TYPE_MEMORY)
 * @return EXIT_SUCCESS / EXIT_FAILURE
 */
int generic_driver_close_memory_cb ( st_HANDLER *h ) {

    st_DRIVER *d = (st_DRIVER *) h->driver;
    st_HANDLER_MEMSPC *memspec = &h->spec.memspec;

    if ( EXIT_SUCCESS != generic_driver_memory_operation_internal_bootstrap ( h ) ) return EXIT_FAILURE;

    free ( memspec->ptr );

    memspec->ptr = NULL;
    memspec->size = 0;

    memspec->updated = 0;
    h->err = HANDLER_ERROR_NONE;
    d->err = GENERIC_DRIVER_ERROR_NONE;
    h->status = HANDLER_STATUS_NOT_READY;

    return EXIT_SUCCESS;
}


/**
 * Inicializuje paměťový driver se zabudovanými callbacky.
 *
 * @param d ukazatel na driver; pokud je NULL, bude dynamicky alokován
 * @return ukazatel na inicializovaný driver
 */
st_DRIVER* generic_driver_memory_init ( st_DRIVER *d ) {

    if ( d == NULL ) {
        d = generic_driver_utils_mem_alloc0 ( sizeof ( st_DRIVER ) );
        /* Pokud alokace selhala, nelze pokračovat k setupu. */
        if ( d == NULL ) return NULL;
    }

    generic_driver_setup (
                           d,
                           generic_driver_open_memory_cb,
                           generic_driver_close_memory_cb,
                           generic_driver_read_memory_cb,
                           generic_driver_write_memory_cb,
                           generic_driver_prepare_memory_cb,
                           generic_driver_truncate_memory_cb );

    return d;
}


#endif /* GENERIC_DRIVER_MEMORY_CB */


/** @copydoc generic_driver_get_size */
int generic_driver_get_size ( st_HANDLER *h, uint32_t *size ) {

    if ( h == NULL || size == NULL ) return EXIT_FAILURE;

    if ( !( h->status & HANDLER_STATUS_READY ) ) return EXIT_FAILURE;

    switch ( h->type ) {

#ifdef GENERIC_DRIVER_FILE
        case HANDLER_TYPE_FILE: {
            st_HANDLER_FILESPC *filespec = &h->spec.filespec;
            if ( filespec->fh == NULL ) return EXIT_FAILURE;

            long current_pos = ftell ( filespec->fh );
            if ( current_pos < 0 ) return EXIT_FAILURE;

            if ( fseek ( filespec->fh, 0, SEEK_END ) != 0 ) return EXIT_FAILURE;

            long end_pos = ftell ( filespec->fh );
            if ( end_pos < 0 ) {
                fseek ( filespec->fh, current_pos, SEEK_SET );
                return EXIT_FAILURE;
            }

            /* Obnovení původní pozice */
            fseek ( filespec->fh, current_pos, SEEK_SET );

            *size = (uint32_t) end_pos;
            return EXIT_SUCCESS;
        }
#endif

#ifdef GENERIC_DRIVER_MEMORY
        case HANDLER_TYPE_MEMORY: {
            st_HANDLER_MEMSPC *memspec = &h->spec.memspec;
            if ( memspec->ptr == NULL ) return EXIT_FAILURE;
            *size = (uint32_t) memspec->size;
            return EXIT_SUCCESS;
        }
#endif

        default:
            break;
    }

    return EXIT_FAILURE;
}


const char* generic_driver_version ( void ) {
    return GENERIC_DRIVER_VERSION;
}
