/*
 * File:   unicard_hostfs.c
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
 * @file unicard_hostfs.c
 * @brief Souborové operace karty Unicard nad adresářem hostitele (viz unicard_hostfs.h).
 */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "fs_layer.h"
#include "baseui/baseui.h"
#include "replay.h"

#include "unicard.h"
#include "unicard_hostfs.h"


/**
 * Normalizace emu-supplied cesty s detekcí pokusu o escape ze SD root.
 *
 * Provádí standardní redukci cesty:
 *   - sjednocení '\\' a '/' na '/' (Windows-style backslash sanitization)
 *   - prepend work_dir pokud cesta nezačíná '/'
 *   - normalizace ".." (popne poslední komponentu)
 *   - normalizace "." a "//"
 *
 * Navíc: pokud parsování spotřebuje víc ".." segmentů, než kolik je
 * v cestě reálných komponent (= path by vedla mimo SD root), nastaví
 * *escape_detected = 1 a vrátí už normalizovaný výsledek (clamped na
 * '/' = SD root) - tj. funkce sama nedělá NULL návrat, jen příznak.
 * Vyhodnocení a logování dělá až unicard_jail_resolve_with_naked.
 *
 * @param emu_path           Vstupní cesta z emulovaného programu.
 * @param[out] escape_detected  1 pokud byla zachycena ".." escape sekvence,
 *                              0 jinak. Caller MUSÍ inicializovat na 0.
 * @return  Naked cesta (vede vždy zpod '/'), caller vlastní výsledek.
 */
static char* unicard_normalize_emu_path ( const char *emu_path, int *escape_detected ) {
    char *naked = (char*) baseui_tools_mem_alloc0 ( 2 );
    naked[0] = '/';

    if ( !emu_path || emu_path[0] == 0x00 ) return naked;

    /* Pre-sanitization: backslash -> forward slash. Reálná Unicarta
     * separátor backslash nezná, ale guest SW může omylem poslat
     * Windows-style cestu. Pro účely detekce traversal je nutné mít
     * jediný separator. */
    int in_len = strlen ( emu_path );
    char *input = (char*) baseui_tools_mem_alloc0 ( in_len + 1 );
    for ( int k = 0; k < in_len; k++ ) {
        input[k] = ( emu_path[k] == '\\' ) ? '/' : emu_path[k];
    }

    char *complete_filepath;
    int complete_len;

    if ( input[0] != '/' ) {
        complete_filepath = g_build_filename ( g_unicard.work_dir, input, NULL );
        complete_len = strlen ( complete_filepath );
    } else {
        complete_filepath = (char*) baseui_tools_mem_alloc0 ( in_len + 1 );
        memcpy ( complete_filepath, input, in_len );
        complete_len = in_len;
    }
    baseui_tools_mem_free ( input );

    int real_count_nodes = 0;
    char **real_node = (char**) baseui_tools_mem_alloc ( sizeof ( char* ) );
    int search_start = 1;
    int *path_components = (int*) baseui_tools_mem_alloc0 ( sizeof ( int ) );
    int count_path_components = 0;

    int i;
    for ( i = 0; i <= complete_len; i++ ) {
        if ( complete_filepath[i] == '/' ) {
            complete_filepath[i] = 0x00;
            search_start = 1;
        } else if ( search_start ) {
            if ( complete_filepath[i] == '.' ) {
                int j = i + 1;
                if ( ( complete_filepath[j] == '/' ) || ( complete_filepath[j] == 0x00 ) ) continue;
                if ( complete_filepath[j] == '.' ) {
                    int kk = j + 1;
                    if ( ( complete_filepath[kk] == '/' ) || ( complete_filepath[kk] == 0x00 ) ) {
                        if ( count_path_components ) {
                            count_path_components--;
                        } else {
                            /* Underflow: ".." přes kořen SD root = escape attempt. */
                            *escape_detected = 1;
                        }
                        continue;
                    }
                }
            }
            if ( strlen ( &complete_filepath[i] ) ) {
                search_start = 0;
                real_node = (char**) baseui_tools_mem_realloc ( real_node, sizeof ( char** ) * ( real_count_nodes + 1 ) );
                real_node[real_count_nodes] = &complete_filepath[i];
                path_components = (int*) baseui_tools_mem_realloc ( path_components, sizeof ( int ) * ( count_path_components + 1 ) );
                path_components[count_path_components++] = real_count_nodes;
                real_count_nodes++;
            }
        }
    }

    if ( count_path_components ) {
        /* Seed naked[0]='/' z inicializace zahodit: smyčka níže přidává
         * '/' PŘED každou komponentu, takže ponechaný seed by způsobil
         * vedoucí dvojité lomítko u nekořenové cesty (= "/foo" -> "//foo").
         * Reálná Unikarta (FatFS f_getcwd ve všech firmwarech) vrací single
         * slash, proto naked stavíme bez úvodního seedu. */
        naked[0] = 0x00;
        int naked_len = 1;
        for ( i = 0; i < count_path_components; i++ ) {
            int j = path_components[i];
            naked_len += strlen ( real_node[j] ) + 1 + 1;
            naked = (char*) baseui_tools_mem_realloc ( naked, naked_len );
            strncat ( naked, "/", naked_len );
            strncat ( naked, real_node[j], naked_len );
        }
    } else {
        /* Žádné komponenty (= SD root) - naked zůstává "/" z inicializace. */
    }

    g_free ( complete_filepath );
    g_free ( path_components );
    g_free ( real_node );

    return naked;
}


char* unicard_jail_resolve_with_naked ( const char *emu_path, char **naked_out ) {
    if ( naked_out ) *naked_out = NULL;

    int escape = 0;
    char *naked = unicard_normalize_emu_path ( emu_path, &escape );

    if ( escape ) {
        g_warning ( "Unicard SD jail violation: emu tried to access '%s' (escapes SD root '%s')",
                    emu_path ? emu_path : "(null)", unicard_get_sd_root_dirpath ( ) );
        baseui_tools_mem_free ( naked );
        return NULL;
    }

    char *full = g_build_filename ( unicard_get_sd_root_dirpath ( ), naked, NULL );

    if ( naked_out ) {
        *naked_out = naked;
    } else {
        baseui_tools_mem_free ( naked );
    }
    return full;
}


char* unicard_jail_resolve ( const char *emu_path ) {
    return unicard_jail_resolve_with_naked ( emu_path, NULL );
}


int unicard_jail_check_inside ( const char *naked_path ) {
    if ( !naked_path ) return 0;
    /* Naked path je výstup normalizace - nezačíná-li '/', je něco
     * špatně; pokud obsahuje "/.." segment, je to escape (normalizace
     * by ho měla absorbovat, tohle je pouze pojistka). */
    if ( naked_path[0] != '/' ) return 0;
    const char *p = naked_path;
    while ( ( p = strstr ( p, "/.." ) ) != NULL ) {
        char c = p[3];
        if ( c == '/' || c == 0x00 ) return 0;
        p++;
    }
    return 1;
}


FRESULT unicard_chdir ( char *dirpath ) {

    //printf ( "CHDIR: '%s'\n", dirpath );

    char *naked_dirpath = NULL;
    char *full_dirpath = unicard_jail_resolve_with_naked ( dirpath, &naked_dirpath );
    if ( !full_dirpath ) return FR_NO_PATH; /* jail escape */

    char *full_dirpath_locale = baseui_tools_file_name_locale_from_utf8 ( full_dirpath );

    if ( !g_file_test ( full_dirpath, G_FILE_TEST_IS_DIR ) ) {
        fprintf ( stderr, "%s():%d - Error: dirpath '%s'\n", __func__, __LINE__, full_dirpath_locale );
        baseui_tools_mem_free ( naked_dirpath );
        baseui_tools_mem_free ( full_dirpath );
        baseui_tools_mem_free ( full_dirpath_locale );
        return FR_NO_PATH;
    };
    baseui_tools_mem_free ( full_dirpath );
    baseui_tools_mem_free ( full_dirpath_locale );

    /* Uvolnění předchozího work_dir - alokovaný v unicard_init nebo
     * předchozím chdir. */
    if ( g_unicard.work_dir ) baseui_tools_mem_free ( g_unicard.work_dir );
    g_unicard.work_dir = naked_dirpath;

    return FR_OK;
}


int unicard_get_cwd ( FRESULT *ff_res, char *buff, int buff_size ) {
    // na skutecne unikarte je potreba z vystupu getcwd odstranit prvni 2 znaky "0:" 
    // *ff_res = f_getcwd ( (char*) buff_local, buff_size );
    *ff_res = FR_OK;
    int len = strlen ( g_unicard.work_dir );
    if ( len < buff_size ) {
        memcpy ( buff, g_unicard.work_dir, len + 1 );
        return EXIT_SUCCESS;
    };
    return EXIT_FAILURE;
}


void unicard_file_init ( st_UNICARD_FILE *file ) {
    file->fh = NULL;
    file->filepath = NULL;
    file->size_valid = 0;
}


FRESULT unicard_file_close ( st_UNICARD_FILE *file ) {
    //printf ( "%s():%d\n", __func__, __LINE__ );
    if ( file->fh == NULL ) return FR_OK;
    //printf ( "OK - close\n" );
    // na unikarte udelat sync
    fclose ( file->fh );
    file->fh = NULL;
    file->size_valid = 0;
    baseui_tools_mem_free ( file->filepath );
    file->filepath = NULL;
    return FR_OK;
}


FRESULT unicard_file_open ( st_UNICARD_FILE *file, char *filepath, uint8_t fa_mode ) {

    //printf ( "unicard_open_file: '%s', mode: 0x%02x\n", filepath, fa_mode );

    if ( file->fh != NULL ) unicard_file_close ( file );

    if ( !( fa_mode & ( FA_READ | FA_WRITE ) ) ) {
        fa_mode |= FA_READ;
    };
    if ( fa_mode & ( FA_WRITE | FA_CREATE_NEW | FA_CREATE_ALWAYS | FA_OPEN_ALWAYS ) ) {
        /* otevření pro zápis nebo vytvoření mění SD kartu (řez unicard_sd) */
        replay_hist_note_cut ( "unicard_sd" );
    };

    /* R/O gate: blokovat všechny módy, které by mohly modifikovat FS
     * (write nebo create včetně FA_OPEN_ALWAYS - ten vytvoří soubor
     * pokud neexistuje). FA_READ + FA_OPEN_EXISTING projde. */
    if ( unicard_test_readonly ( ) &&
         ( fa_mode & ( FA_WRITE | FA_CREATE_NEW | FA_CREATE_ALWAYS | FA_OPEN_ALWAYS ) ) ) {
        unicard_warn_readonly_blocked ( );
        return FR_WRITE_PROTECTED;
    }

    char *naked_filepath = NULL;
    char *full_filepath = unicard_jail_resolve_with_naked ( filepath, &naked_filepath );
    if ( !full_filepath ) return FR_NO_PATH; /* jail escape */

    char *full_filepath_locale = baseui_tools_file_name_locale_from_utf8 ( full_filepath );

    /* Mapování FatFS fa_mode bitů na fopen mode string. Reálná Unikarta
     * (firmware r61, emu_MZFREPO.c:do_cmdOPEN) předává fa_mode přímo do
     * FatFS f_open(), který má atomické cesty pro všechny módy. C stdio
     * tyto cesty atomicky nemá (zejména FA_OPEN_ALWAYS = open existing
     * NEBO create new bez truncate), proto musíme pro FA_OPEN_ALWAYS
     * rozhodovat podle existence souboru.
     *
     * FatFS sémantika módů:
     *  FA_CREATE_NEW    - create new, fail pokud existuje
     *  FA_CREATE_ALWAYS - create new nebo truncate existing (vždy 0 B)
     *  FA_OPEN_ALWAYS   - open existing nebo create new (zachovat obsah)
     *  FA_OPEN_EXISTING - open existing, fail pokud neexistuje (= default) */
    const char *mode;

    if ( fa_mode & FA_CREATE_NEW ) {
        /* "Fail pokud existuje" se řeší explicitním g_file_test níže
         * (FR_EXIST). Mode string je čistý "wb"/"w+b" bez 'x' flag -
         * legacy msvcrt.dll (proti které linkujeme i v UCRT64 buildu)
         * 'x' flag NEPODPORUJE a fopen vrací EINVAL i pro neexistující
         * soubor. Manuální existence check je race-prone, ale Unicard
         * nemá konkurenční přístup k SD. */
        if ( fa_mode & FA_READ ) {
            mode = "w+b"; // RW
        } else {
            mode = "wb"; // W
        };
#if 0 // nemame v unikarte implementovano
    } else if ( fa_mode & FA_OPEN_APPEND ) {
        if ( fa_mode & FA_READ ) {
            mode = "a+b"; // RW
        } else {
            mode = "ab"; // W
        };
#endif
    } else if ( fa_mode & FA_CREATE_ALWAYS ) {
        /* Vždy začít s prázdným obsahem - fopen "wb"/"w+b" vytvoří
         * nový nebo zkrátí existující na 0 B. */
        if ( fa_mode & FA_READ ) {
            mode = "w+b"; // RW
        } else {
            mode = "wb"; // W
        };
    } else if ( fa_mode & FA_OPEN_ALWAYS ) {
        /* Existence-aware: pokud soubor existuje, otevřít bez truncate
         * ("r+b"); pokud ne, vytvořit nový ("w+b"/"wb"). C stdio nemá
         * jediný atomický mode pro tuto sémantiku. Pro pure-W bez
         * FA_READ použijeme stejně "r+b" - dovoluje write a zachová
         * existující obsah, což je sémantika FA_OPEN_ALWAYS. */
        if ( g_file_test ( full_filepath, G_FILE_TEST_EXISTS ) ) {
            mode = "r+b"; // RW bez truncate
        } else {
            if ( fa_mode & FA_READ ) {
                mode = "w+b"; // RW (create)
            } else {
                mode = "wb"; // W (create)
            };
        };
    } else {
        /* FA_OPEN_EXISTING (= default, fa_mode bez create/open bitů). */
        if ( fa_mode & FA_WRITE ) {
            mode = "r+b"; // RW
        } else {
            mode = "rb"; // R
        };
    };

    // fdc hack
    int fdcfg1_len = strlen ( UNICARD_FDCFG_FILE1 );
    if ( ( 0 == strncmp ( naked_filepath, UNICARD_FDCFG_FILE1, fdcfg1_len ) ) &&
         ( 0 == strcmp ( &naked_filepath[( fdcfg1_len + 1 )], UNICARD_FDCFG_FILE2 ) ) &&
         ( fa_mode == FA_READ ) ) {

        int drive_id = naked_filepath[fdcfg1_len] - '0';
        if ( ( drive_id >= 0 ) && ( drive_id <= 3 ) ) {
            /* Cesta k DSK se čte z FDC spravovaného Unicard API; NONE -> NULL. */
            const char *dsk_filepath = unicard_managed_fdc_dsk_filepath ( drive_id );
            FILE *fh = g_fopen ( full_filepath, "wb" );
            if ( !fh ) {
                fprintf ( stderr, "%s():%d - Can't create file '%s'\n", __func__, __LINE__, full_filepath );
            } else if ( ( dsk_filepath ) && dsk_filepath[0] != 0x00 ) {
                int len = strlen ( unicard_get_sd_root_dirpath ( ) );
                if ( 0 == strncmp ( dsk_filepath, unicard_get_sd_root_dirpath ( ), len ) ) {
                    fprintf ( fh, "%s\n", &dsk_filepath[len] );
                } else {
                    char *basename = g_path_get_basename ( dsk_filepath );
                    fprintf ( fh, "***mz800emu path*** '%s'\n", basename );
                    baseui_tools_mem_free ( basename );
                };
            };
            if ( fh ) fclose ( fh );
        };
    };

    /* Existence kontrola - msvcrt.dll fopen nemá ekvivalent FatFS sémantiky
     * pro FA_CREATE_NEW (fail-if-exists) ani pro FA_OPEN_EXISTING (fail-if-
     * not-exists v rb/r+b módu - "rb" sice fail-if-not-exists má, ale chceme
     * vlastní FR_NO_FILE z hlediska Unikarty). FA_CREATE_ALWAYS a FA_OPEN_ALWAYS
     * akceptují obě existence stavy a mode už byl vybrán podle nich výše. */
    int file_exists = g_file_test ( full_filepath, G_FILE_TEST_EXISTS );
    if ( ( fa_mode & FA_CREATE_NEW ) && file_exists ) {
        fprintf ( stderr, "%s():%d - File already exists '%s'\n", __func__, __LINE__, full_filepath_locale );
        baseui_tools_mem_free ( full_filepath );
        baseui_tools_mem_free ( full_filepath_locale );
        baseui_tools_mem_free ( naked_filepath );
        return FR_EXIST;
    };
    int require_existing = !( fa_mode & ( FA_CREATE_NEW | FA_CREATE_ALWAYS | FA_OPEN_ALWAYS ) );
    if ( require_existing && !file_exists ) {
        fprintf ( stderr, "%s():%d - File not exists '%s'\n", __func__, __LINE__, full_filepath_locale );
        baseui_tools_mem_free ( full_filepath );
        baseui_tools_mem_free ( full_filepath_locale );
        baseui_tools_mem_free ( naked_filepath );
        return FR_NO_FILE;
    };

    file->fh = g_fopen ( full_filepath, mode );
    file->size_valid = 0;
    if ( !file->fh ) {
        fprintf ( stderr, "%s():%d - Cant open: %s, in mode '%s'\n", __func__, __LINE__, full_filepath_locale, mode );
        baseui_tools_mem_free ( full_filepath );
        baseui_tools_mem_free ( full_filepath_locale );
        baseui_tools_mem_free ( naked_filepath );
        return FR_DISK_ERR;
    };

    baseui_tools_mem_free ( full_filepath );
    baseui_tools_mem_free ( full_filepath_locale );
    file->filepath = naked_filepath;

    return FR_OK;
}


FRESULT unicard_file_read ( st_UNICARD_FILE *file, uint8_t *buff, uint32_t buff_size, uint32_t *read_len ) {
    int ret = fs_layer_fread ( &file->fh, buff, buff_size, read_len );
    if ( ( ret == FS_LAYER_FR_OK ) || ( feof ( file->fh ) ) ) return FR_OK;
    return FR_DISK_ERR;
}


/**
 * @brief Zjistí velikost otevřeného souboru do `file->size`, pokud ji ještě nezná.
 *
 * Konec souboru hledá jen poprvé (fseek vyprázdní buffer stdio, u zápisu po
 * bajtech by byl každý bajt zápisem na disk), pak velikost platí z paměti.
 * @param file Soubor s otevřeným `fh`.
 * @param pos Aktuální pozice (ftell); po návratu 0 je beze změny.
 * @return 0 = `file->size` platí, -1 = chyba hostitele.
 */
static int file_size_known ( st_UNICARD_FILE *file, long pos ) {
    if ( file->size_valid ) return 0;
    if ( fseek ( file->fh, 0, SEEK_END ) != 0 ) return -1;
    long e = ftell ( file->fh );
    if ( ( fseek ( file->fh, pos, SEEK_SET ) != 0 ) || ( e < 0 ) ) return -1;
    file->size = (uint64_t) e;
    file->size_valid = 1;
    return 0;
}


FRESULT unicard_file_write ( st_UNICARD_FILE *file, const uint8_t *buff, uint32_t buff_size, uint32_t *write_len ) {
    /* Zápis na SD kartu (adresář hostitele) se krokem zpět nevrátí: osa
     * historie končí (replay.h, řez unicard_sd). */
    replay_hist_note_cut ( "unicard_sd" );
    if ( !file || !buff || !write_len ) return FR_INVALID_PARAMETER;
    *write_len = 0;
    if ( file->fh == NULL ) return FR_INVALID_PARAMETER;

    /* R/O gate. Soubor sice byl otevřen s povoleným write (jinak by
     * file_open vrátil error), ale uživatel mohl R/O zapnout až po
     * open - zde zachytíme. */
    if ( unicard_test_readonly ( ) ) {
        unicard_warn_readonly_blocked ( );
        return FR_WRITE_PROTECTED;
    }

    /* Rezerva volného místa na disku hostitele: zvětšení souboru jen do
     * rezervy, zbytek zápisu se zkrátí (jako plná karta). Růst zahrnuje
     * i mezeru mezi koncem souboru a pozicí za ním; délka zápisu je
     * min(buff_size, nejzazší povolený konec - pozice), nejméně 0. */
    long pos = -1;
    if ( unicard_sd_reserve_bytes ( ) && buff_size ) {
        pos = ftell ( file->fh );
        if ( pos < 0 ) return FR_DISK_ERR;
        if ( file_size_known ( file, pos ) != 0 ) return FR_DISK_ERR;
        long end = (long) file->size;
        uint64_t fin = (uint64_t) pos + buff_size;
        if ( fin > (uint64_t) end ) {
            uint64_t allowed = 0;
            if ( unicard_sd_reserve_allow ( unicard_get_sd_root_dirpath ( ), fin - (uint64_t) end, &allowed ) != FR_OK ) return FR_DISK_ERR;
            uint64_t allowed_end = (uint64_t) end + allowed;
            uint64_t len = ( allowed_end > (uint64_t) pos ) ? allowed_end - (uint64_t) pos : 0;
            if ( len < buff_size ) buff_size = (uint32_t) len;
        };
        if ( buff_size == 0 ) return FR_OK;
    } else if ( file->size_valid ) {
        /* bez rezervy: velikost, kterou už zná bit EOF, se drží dál */
        pos = ftell ( file->fh );
    };

    int ret = fs_layer_fwrite ( &file->fh, (uint8_t*) buff, buff_size, write_len );
    if ( pos >= 0 && file->size_valid ) {
        /* stdio rozšíří soubor do konce zapsaných dat (i mezeru před nimi) */
        uint64_t fin = (uint64_t) pos + *write_len;
        if ( fin > file->size ) file->size = fin;
    } else {
        file->size_valid = 0;
    };
    if ( ret != FS_LAYER_FR_OK ) {
        file->size_valid = 0;
        return FR_DISK_ERR;
    };
    return FR_OK;
}


FRESULT unicard_file_sync ( st_UNICARD_FILE *file ) {
    if ( !file || file->fh == NULL ) return FR_INVALID_PARAMETER;
    if ( fflush ( file->fh ) != 0 ) return FR_DISK_ERR;
    /* OS-level sync: na Windows _commit, na POSIX fsync. Zde stačí
     * fflush - guest SW očekává konzistenci stavu file po cmdSYNC,
     * ne nutně flush kernel cache na disk. Pokud bude potřeba tvrdší
     * záruka, doplnit _commit/fsync. */
    return FR_OK;
}


#ifdef _WIN32
#include <io.h>     /* _chsize_s, _fileno */
#else
#include <unistd.h> /* ftruncate */
#endif

FRESULT unicard_file_truncate ( st_UNICARD_FILE *file ) {
    /* Zápis na SD kartu (adresář hostitele) se krokem zpět nevrátí: osa
     * historie končí (replay.h, řez unicard_sd). */
    replay_hist_note_cut ( "unicard_sd" );
    if ( !file || file->fh == NULL ) return FR_INVALID_PARAMETER;
    if ( unicard_test_readonly ( ) ) {
        unicard_warn_readonly_blocked ( );
        return FR_WRITE_PROTECTED;
    }
    /* Před truncate flush, aby pending writes neztratily konzistenci. */
    if ( fflush ( file->fh ) != 0 ) return FR_DISK_ERR;
    long pos = ftell ( file->fh );
    if ( pos < 0 ) return FR_DISK_ERR;

    /* Pozice za koncem souboru: nastavení velikosti soubor prodlouží; růst
     * jen celý v mezích rezervy, jinak FR_DENIED a soubor beze změny. */
    if ( unicard_sd_reserve_bytes ( ) ) {
        if ( fseek ( file->fh, 0, SEEK_END ) != 0 ) return FR_DISK_ERR;
        long end = ftell ( file->fh );
        if ( ( end < 0 ) || ( fseek ( file->fh, pos, SEEK_SET ) != 0 ) ) return FR_DISK_ERR;
        if ( pos > end ) {
            uint64_t grow = (uint64_t) ( pos - end ), allowed = 0;
            if ( unicard_sd_reserve_allow ( unicard_get_sd_root_dirpath ( ), grow, &allowed ) != FR_OK ) return FR_DISK_ERR;
            if ( allowed < grow ) return FR_DENIED;
        };
    };

    file->size_valid = 0;
#ifdef _WIN32
    int fd = _fileno ( file->fh );
    if ( fd < 0 ) return FR_DISK_ERR;
    if ( _chsize_s ( fd, pos ) != 0 ) return FR_DISK_ERR;
#else
    int fd = fileno ( file->fh );
    if ( fd < 0 ) return FR_DISK_ERR;
    if ( ftruncate ( fd, pos ) != 0 ) return FR_DISK_ERR;
#endif
    file->size = (uint64_t) pos;
    file->size_valid = 1;

    return FR_OK;
}


int unicard_file_is_open ( st_UNICARD_FILE *file ) {
    if ( file->fh == NULL ) return EXIT_FAILURE;
    return EXIT_SUCCESS;
}


int unicard_file_is_eof ( st_UNICARD_FILE *file ) {
    if ( file->fh == NULL ) return EXIT_FAILURE;
    long pos = ftell ( file->fh );
    if ( ( pos < 0 ) || ( file_size_known ( file, pos ) != 0 ) ) return EXIT_FAILURE;
    return ( file->size <= (uint64_t) pos ) ? EXIT_SUCCESS : EXIT_FAILURE;
}


/**
 * Aktuální pozice v otevřeném souboru.
 *
 * Pokud soubor není otevřený, nebo ftell vrátí -1, vrací 0.
 */
uint32_t unicard_file_tell ( st_UNICARD_FILE *file ) {
    if ( file->fh == NULL ) return 0;
    long pos = ftell ( file->fh );
    if ( pos < 0 ) return 0;
    return (uint32_t) pos;
}


/**
 * Změna pozice v otevřeném souboru, 4 módy z firmware do_cmdSEEK().
 *
 * V mode 1 (END) firmware počítá `f_size - offset` - tj. offset je
 * vzdálenost OD KONCE směrem k začátku. mode=1, offset=0 → konec
 * souboru.
 */
FRESULT unicard_file_seek ( st_UNICARD_FILE *file, uint8_t mode, uint32_t offset ) {
    if ( file->fh == NULL ) return FR_INVALID_PARAMETER;

    long target = 0;
    switch ( mode ) {
        case 0: /* SET */
            target = (long) offset;
            break;
        case 1: { /* END - vzdálenost od konce */
            uint32_t sz = unicard_file_size ( file );
            target = (long) sz - (long) offset;
            if ( target < 0 ) target = 0;
            break;
        }
        case 2: { /* REL_UP - relativně dopředu */
            long cur = ftell ( file->fh );
            if ( cur < 0 ) return FR_DISK_ERR;
            target = cur + (long) offset;
            break;
        }
        case 3: { /* REL_DOWN - relativně dozadu */
            long cur = ftell ( file->fh );
            if ( cur < 0 ) return FR_DISK_ERR;
            target = cur - (long) offset;
            if ( target < 0 ) target = 0;
            break;
        }
        default:
            return FR_INVALID_PARAMETER;
    }

    if ( fseek ( file->fh, target, SEEK_SET ) != 0 ) return FR_DISK_ERR;
    return FR_OK;
}


/**
 * Velikost otevřeného souboru.
 *
 * Implementováno přes fseek SEEK_END + ftell + fseek zpět na původní
 * pozici. Vrací 0 pokud soubor není otevřený nebo některá fseek/ftell
 * operace selže (i když je v praxi soubor přístupný a velikost > 0,
 * tím to nepůjde rozlišit - status err vrací volající přes ff_res).
 */
uint32_t unicard_file_size ( st_UNICARD_FILE *file ) {
    if ( file->fh == NULL ) return 0;
    long orig = ftell ( file->fh );
    if ( orig < 0 ) return 0;
    if ( fseek ( file->fh, 0, SEEK_END ) != 0 ) return 0;
    long sz = ftell ( file->fh );
    /* vrátit pointer zpět; pokud selže, dál to není fatální pro volajícího */
    fseek ( file->fh, orig, SEEK_SET );
    if ( sz < 0 ) return 0;
    return (uint32_t) sz;
}


/**
 * Konverze unix time_t na FAT date+time word páru.
 *
 * FAT date format:  (year-1980)<<9 | month<<5 | day
 * FAT time format:  hour<<11 | min<<5 | sec/2
 *
 * Při time_t < epochy 1980-01-01 nebo > 2107 vrací 1980-01-01 00:00:00.
 */
void unicard_hostfs_time_to_fat ( time_t t, uint16_t *fdate, uint16_t *ftime ) {
    struct tm tm_buf;
#ifdef _WIN32
    struct tm *tm_ptr = localtime ( &t );
    if ( !tm_ptr ) {
        *fdate = ( ( 1980 - 1980 ) << 9 ) | ( 1 << 5 ) | 1;
        *ftime = 0;
        return;
    }
    tm_buf = *tm_ptr;
#else
    if ( !localtime_r ( &t, &tm_buf ) ) {
        *fdate = ( ( 1980 - 1980 ) << 9 ) | ( 1 << 5 ) | 1;
        *ftime = 0;
        return;
    }
#endif
    int year = tm_buf.tm_year + 1900;
    if ( year < 1980 ) year = 1980;
    if ( year > 2107 ) year = 2107;

    *fdate = (uint16_t) ( ( ( year - 1980 ) << 9 ) | ( ( tm_buf.tm_mon + 1 ) << 5 ) | tm_buf.tm_mday );
    *ftime = (uint16_t) ( ( tm_buf.tm_hour << 11 ) | ( tm_buf.tm_min << 5 ) | ( tm_buf.tm_sec / 2 ) );
}


char **unicard_hostfs_dir_names ( const char *dir_full, GError **err ) {
    GDir *dh = g_dir_open ( dir_full, 0, err );
    if ( dh == NULL ) return NULL;
    GPtrArray *names = g_ptr_array_new ();
    const gchar *name;
    while ( ( name = g_dir_read_name ( dh ) ) != NULL ) g_ptr_array_add ( names, g_strdup ( name ) );
    g_dir_close ( dh );
    g_ptr_array_sort ( names, baseui_tools_name_sort );
    g_ptr_array_add ( names, NULL );
    return (char**) g_ptr_array_free ( names, FALSE );
}


/* Kontrakt (parametry, pre a post) v unicard_hostfs.h. Pořadí průchodu je
 * stejné jako u cmdREADDIR, takže číslo ~N aliasu sedí s výpisem adresáře. */
void unicard_hostfs_sfn_in_dir ( const char *dir_full, const char *basename,
                                         en_UNICARD_SFN_STYLE style, char out[13],
                                         gboolean *out_has_lfn ) {
    out[0] = '\0';
    if ( out_has_lfn ) *out_has_lfn = FALSE;

    st_UNICARD_SFN_CTX ctx;
    unicard_sfn_ctx_init ( &ctx );

    char **names = unicard_hostfs_dir_names ( dir_full, NULL );
    for ( char **name = names; name && *name; name++ ) {
        char tmp[13];
        gboolean hl = FALSE;
        unicard_sfn_make ( *name, style, &ctx, tmp, &hl );
        if ( 0 == strcmp ( *name, basename ) ) {
            memcpy ( out, tmp, sizeof ( tmp ) );
            if ( out_has_lfn ) *out_has_lfn = hl;
            g_strfreev ( names );
            unicard_sfn_ctx_clear ( &ctx );
            return;
        }
    }
    g_strfreev ( names );
    unicard_sfn_ctx_clear ( &ctx );

    /* Fallback: alias bez kolizního kontextu. */
    st_UNICARD_SFN_CTX one;
    unicard_sfn_ctx_init ( &one );
    unicard_sfn_make ( basename, style, &one, out, out_has_lfn );
    unicard_sfn_ctx_clear ( &one );
}


#ifdef _WIN32
#include <windows.h>
#else
#include <sys/statvfs.h>
#endif

/** @brief Náhrada měření místa (testy), NULL = systémové měření. */
static unicard_sd_free_fn_t s_sd_free_fn = NULL;


/**
 * @brief Systémové měření místa na disku.
 * @param root Adresář (UTF-8).
 * @param[out] avail Bajty dostupné procesu (kvóty uživatele se počítají).
 * @param[out] total Velikost disku.
 * @return 0 = změřeno, -1 = chyba.
 */
static int unicard_sd_free_host ( const char *root, uint64_t *avail, uint64_t *total ) {
#ifdef _WIN32
    ULARGE_INTEGER free_avail, total_bytes, total_free;
    /* Cesta v UTF-8 -> UTF-16 pro funkci W (funkce A bere kódovou stránku ANSI). */
    gunichar2 *w = g_utf8_to_utf16 ( root, -1, NULL, NULL, NULL );
    BOOL ok = w ? GetDiskFreeSpaceExW ( (LPCWSTR) w, &free_avail, &total_bytes, &total_free ) : FALSE;
    g_free ( w );
    if ( !ok ) return -1;
    *avail = free_avail.QuadPart;
    *total = total_bytes.QuadPart;
#else
    struct statvfs vfs;
    if ( statvfs ( root, &vfs ) != 0 ) return -1;
    *avail = (uint64_t) vfs.f_bavail * vfs.f_frsize;
    *total = (uint64_t) vfs.f_blocks * vfs.f_frsize;
#endif
    return 0;
}


/** @brief Zbývající rozpočet růstu z posledního měření (bajty, nejvýš UNICARD_SD_GROW_BUDGET). */
static uint64_t s_sd_budget = 0;
/** @brief Kořen, pro který rozpočet platí (g_strdup), NULL = žádný rozpočet. */
static char *s_sd_budget_root = NULL;
/** @brief Rezerva v bajtech, se kterou byl rozpočet přidělen (jiná rezerva = nové měření). */
static uint64_t s_sd_budget_reserve = 0;


void unicard_sd_budget_reset ( void ) {
    s_sd_budget = 0;
    g_free ( s_sd_budget_root );
    s_sd_budget_root = NULL;
}


void unicard_sd_set_free_fn ( unicard_sd_free_fn_t fn ) {
    s_sd_free_fn = fn;
    unicard_sd_budget_reset ( );
}


/**
 * @brief Změří místo na disku (náhrada testů nebo systém).
 * @param root Adresář.
 * @param[out] avail Dostupné bajty.
 * @param[out] total Celkem bajtů.
 * @return 0 = změřeno, jinak chyba.
 */
static int unicard_sd_measure ( const char *root, uint64_t *avail, uint64_t *total ) {
    *avail = 0;
    *total = 0;
    if ( !root || !root[0] ) return -1;
    return s_sd_free_fn ? s_sd_free_fn ( root, avail, total ) : unicard_sd_free_host ( root, avail, total );
}


uint64_t unicard_sd_reserve_bytes ( void ) {
    return (uint64_t) unicard_get_sd_min_free_mb ( ) * 1024u * 1024u;
}


FRESULT unicard_sd_reserve_allow ( const char *root, uint64_t grow, uint64_t *allowed ) {
    *allowed = 0;
    uint64_t reserve = unicard_sd_reserve_bytes ( );
    if ( grow == 0 || reserve == 0 ) {
        *allowed = grow;
        return FR_OK;
    };
    /* rozpočet z dřívějšího měření (stejný kořen) */
    if ( s_sd_budget_root && root && ( 0 == strcmp ( s_sd_budget_root, root ) )
         && ( s_sd_budget_reserve == reserve ) && ( s_sd_budget >= grow ) ) {
        s_sd_budget -= grow;
        *allowed = grow;
        return FR_OK;
    };
    unicard_sd_budget_reset ( );
    uint64_t avail, total;
    if ( unicard_sd_measure ( root, &avail, &total ) != 0 ) return FR_DISK_ERR;
    uint64_t room = ( avail > reserve ) ? avail - reserve : 0;
    /* přidělit nejvýš UNICARD_SD_GROW_BUDGET (nebo celý požadavek), ne víc než je nad rezervou */
    uint64_t grant = ( grow > UNICARD_SD_GROW_BUDGET ) ? grow : UNICARD_SD_GROW_BUDGET;
    if ( grant > room ) grant = room;
    *allowed = ( grow < grant ) ? grow : grant;
    s_sd_budget = grant - *allowed;
    s_sd_budget_root = g_strdup ( root );
    s_sd_budget_reserve = reserve;
    return FR_OK;
}


FRESULT unicard_sd_free_sectors ( const char *root, uint32_t *total_sect, uint32_t *free_sect ) {
    *total_sect = 0;
    *free_sect = 0;
    uint64_t avail, total;
    if ( unicard_sd_measure ( root, &avail, &total ) != 0 ) return FR_DISK_ERR;
    uint64_t reserve = unicard_sd_reserve_bytes ( );
    avail = ( avail > reserve ) ? avail - reserve : 0;
    /* 512B "sektory"; ořezat nad 2 TiB, pokud svazek přesahuje uint32_t. */
    uint64_t tot = total / 512;
    uint64_t fre = avail / 512;
    *total_sect = ( tot > 0xFFFFFFFFULL ) ? 0xFFFFFFFFu : (uint32_t) tot;
    *free_sect = ( fre > 0xFFFFFFFFULL ) ? 0xFFFFFFFFu : (uint32_t) fre;
    return FR_OK;
}


FRESULT unicard_get_volume_info ( uint32_t *total_sect, uint32_t *free_sect ) {
    if ( !total_sect || !free_sect ) return FR_INVALID_PARAMETER;
    *total_sect = 0;
    *free_sect = 0;
    char *sd_root = unicard_get_sd_root_dirpath ( );
    if ( !sd_root || sd_root[0] == 0x00 ) return FR_DISK_ERR;
    return unicard_sd_free_sectors ( sd_root, total_sect, free_sect );
}


FRESULT unicard_mkdir ( const char *path ) {
    /* Zápis na SD kartu (adresář hostitele) se krokem zpět nevrátí: osa
     * historie končí (replay.h, řez unicard_sd). */
    replay_hist_note_cut ( "unicard_sd" );
    if ( !path ) return FR_INVALID_PARAMETER;
    if ( unicard_test_readonly ( ) ) {
        unicard_warn_readonly_blocked ( );
        return FR_WRITE_PROTECTED;
    }
    char *full = unicard_jail_resolve ( path );
    if ( !full ) return FR_NO_PATH; /* jail escape */

    FRESULT ret;
    if ( g_file_test ( full, G_FILE_TEST_EXISTS ) ) {
        ret = FR_EXIST;
    } else if ( g_mkdir ( full, UNICARD_DEFAULT_DIR_MODE ) != 0 ) {
        ret = FR_DISK_ERR;
    } else {
        ret = FR_OK;
    };

    baseui_tools_mem_free ( full );
    return ret;
}


FRESULT unicard_unlink ( const char *path ) {
    /* Zápis na SD kartu (adresář hostitele) se krokem zpět nevrátí: osa
     * historie končí (replay.h, řez unicard_sd). */
    replay_hist_note_cut ( "unicard_sd" );
    if ( !path ) return FR_INVALID_PARAMETER;
    if ( unicard_test_readonly ( ) ) {
        unicard_warn_readonly_blocked ( );
        return FR_WRITE_PROTECTED;
    }
    char *full = unicard_jail_resolve ( path );
    if ( !full ) return FR_NO_FILE; /* jail escape */

    FRESULT ret;
    if ( !g_file_test ( full, G_FILE_TEST_EXISTS ) ) {
        ret = FR_NO_FILE;
    } else if ( g_remove ( full ) != 0 ) {
        /* g_remove selže např. u neprázdného adresáře. */
        ret = FR_DENIED;
    } else {
        ret = FR_OK;
    };

    baseui_tools_mem_free ( full );
    return ret;
}


FRESULT unicard_rename ( const char *old_path, const char *new_path ) {
    /* Zápis na SD kartu (adresář hostitele) se krokem zpět nevrátí: osa
     * historie končí (replay.h, řez unicard_sd). */
    replay_hist_note_cut ( "unicard_sd" );
    if ( !old_path || !new_path ) return FR_INVALID_PARAMETER;
    if ( unicard_test_readonly ( ) ) {
        unicard_warn_readonly_blocked ( );
        return FR_WRITE_PROTECTED;
    }
    char *full_old = unicard_jail_resolve ( old_path );
    if ( !full_old ) return FR_NO_FILE; /* jail escape (zdroj) */
    char *full_new = unicard_jail_resolve ( new_path );
    if ( !full_new ) {
        baseui_tools_mem_free ( full_old );
        return FR_NO_PATH; /* jail escape (cíl) */
    }

    FRESULT ret;
    if ( !g_file_test ( full_old, G_FILE_TEST_EXISTS ) ) {
        ret = FR_NO_FILE;
    } else if ( g_file_test ( full_new, G_FILE_TEST_EXISTS ) ) {
        ret = FR_EXIST;
    } else if ( g_rename ( full_old, full_new ) != 0 ) {
        ret = FR_DENIED;
    } else {
        ret = FR_OK;
    };

    baseui_tools_mem_free ( full_old );
    baseui_tools_mem_free ( full_new );
    return ret;
}


#ifndef _WIN32
#include <utime.h>     /* utime, utimbuf */
#endif

FRESULT unicard_utime ( const char *path, const uint8_t fat_dt[6] ) {
    /* Zápis na SD kartu (adresář hostitele) se krokem zpět nevrátí: osa
     * historie končí (replay.h, řez unicard_sd). */
    replay_hist_note_cut ( "unicard_sd" );
    if ( !path || !fat_dt ) return FR_INVALID_PARAMETER;
    if ( unicard_test_readonly ( ) ) {
        unicard_warn_readonly_blocked ( );
        return FR_WRITE_PROTECTED;
    }

    /* Validace datumu/času. */
    int day   = fat_dt[0];
    int month = fat_dt[1];
    int year  = fat_dt[2] + 1980;
    int hour  = fat_dt[3];
    int min   = fat_dt[4];
    int sec   = fat_dt[5];

    if ( day < 1 || day > 31 || month < 1 || month > 12 ||
         hour > 23 || min > 59 || sec > 59 ) return FR_INVALID_PARAMETER;

    char *full = unicard_jail_resolve ( path );
    if ( !full ) return FR_NO_FILE; /* jail escape */

    if ( !g_file_test ( full, G_FILE_TEST_EXISTS ) ) {
        baseui_tools_mem_free ( full );
        return FR_NO_FILE;
    };

    struct tm tm_val;
    memset ( &tm_val, 0, sizeof ( tm_val ) );
    tm_val.tm_year = year - 1900;
    tm_val.tm_mon  = month - 1;
    tm_val.tm_mday = day;
    tm_val.tm_hour = hour;
    tm_val.tm_min  = min;
    tm_val.tm_sec  = sec;
    tm_val.tm_isdst = -1;

    time_t t = mktime ( &tm_val );
    if ( t == (time_t) -1 ) {
        baseui_tools_mem_free ( full );
        return FR_INVALID_PARAMETER;
    };

    FRESULT ret = FR_OK;
#ifdef _WIN32
    /* Čas se zapisuje přes SetFileTime() přímo v UTC. _wutime() z msvcrt.dll
     * (MSYS2 MINGW64) převádí time_t přes místní čas s posunem letního času
     * platným DNES, ne v den souboru: letní datum nastavené v zimě (a naopak)
     * bylo o hodinu jinde, než ho pak vrátí g_stat() (UTC). UCRT tím netrpí,
     * SetFileTime() je správně v obou. FILETIME = 100 ns od 1601-01-01 UTC,
     * time_t = s od 1970-01-01 UTC; rozdíl 11644473600 s.
     * Cesta v UTF-8 -> UTF-16 (CreateFileA by brala kódovou stránku ANSI).
     * FILE_FLAG_BACKUP_SEMANTICS: otevře i adresář. Čas vytvoření se nemění. */
    ULARGE_INTEGER ft_val;
    ft_val.QuadPart = ( (ULONGLONG) ( (int64_t) t + 11644473600LL ) ) * 10000000ULL;
    FILETIME ft;
    ft.dwLowDateTime  = ft_val.LowPart;
    ft.dwHighDateTime = ft_val.HighPart;
    gunichar2 *full_w = g_utf8_to_utf16 ( full, -1, NULL, NULL, NULL );
    HANDLE h = INVALID_HANDLE_VALUE;
    if ( full_w ) {
        h = CreateFileW ( (LPCWSTR) full_w, FILE_WRITE_ATTRIBUTES,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                          OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL );
    };
    if ( ( h == INVALID_HANDLE_VALUE ) || ( !SetFileTime ( h, NULL, &ft, &ft ) ) ) ret = FR_DISK_ERR;
    if ( h != INVALID_HANDLE_VALUE ) CloseHandle ( h );
    g_free ( full_w );
#else
    struct utimbuf utb;
    utb.actime  = t;
    utb.modtime = t;
    if ( utime ( full, &utb ) != 0 ) ret = FR_DISK_ERR;
#endif

    baseui_tools_mem_free ( full );
    return ret;
}


FRESULT unicard_chmod ( const char *path, uint8_t attr, uint8_t mask ) {
    /* Zápis na SD kartu (adresář hostitele) se krokem zpět nevrátí: osa
     * historie končí (replay.h, řez unicard_sd). */
    replay_hist_note_cut ( "unicard_sd" );
    /* No-op (viz dokumentace v hlavičce). Validuje že cesta existuje
     * a vrací FR_OK. attr/mask se nepoužívají - hostitelský FS neumí
     * uchovat FAT atributy. */
    (void) attr;
    (void) mask;
    if ( !path ) return FR_INVALID_PARAMETER;

    char *full = unicard_jail_resolve ( path );
    if ( !full ) return FR_NO_FILE; /* jail escape */

    FRESULT ret = g_file_test ( full, G_FILE_TEST_EXISTS ) ? FR_OK : FR_NO_FILE;

    baseui_tools_mem_free ( full );
    return ret;
}


/** @brief Verze záznamu souboru v bloku stavu. */
#define HOSTFS_STATE_VER 1


void unicard_file_state_save ( st_UNICARD_FILE *file, GByteArray *out ) {
    unicard_state_put_u8 ( out, HOSTFS_STATE_VER );
    int open = ( file && file->fh && file->filepath ) ? 1 : 0;
    unicard_state_put_u8 ( out, (uint8_t) open );
    if ( !open ) return;
    unicard_state_put_str ( out, file->filepath );
    unicard_state_put_u32 ( out, unicard_file_tell ( file ) );
    unicard_state_put_u8 ( out, ( unicard_file_is_eof ( file ) == EXIT_SUCCESS ) ? 1 : 0 );
}


FRESULT unicard_file_state_load ( st_UNICARD_FILE *file, struct st_UNICARD_STATE_R *r, uint8_t fa_mode ) {
    unicard_file_close ( file );
    if ( unicard_state_get_u8 ( r ) != HOSTFS_STATE_VER ) return FR_INT_ERR;
    if ( !unicard_state_get_u8 ( r ) ) return r->err ? FR_INT_ERR : FR_OK;
    char *path = unicard_state_get_str ( r );
    uint32_t pos = unicard_state_get_u32 ( r );
    (void) unicard_state_get_u8 ( r );  /* konec souboru: plyne z pozice a velikosti */
    if ( r->err || !path ) {
        g_free ( path );
        return FR_INT_ERR;
    }
    char *full = unicard_jail_resolve ( path );
    FILE *fh = full ? g_fopen ( full, ( fa_mode & FA_WRITE ) ? "r+b" : "rb" ) : NULL;
    if ( !fh && full && ( fa_mode & FA_WRITE ) ) fh = g_fopen ( full, "rb" );
    baseui_tools_mem_free ( full );
    if ( !fh ) {
        g_free ( path );
        return FR_NO_FILE;
    }
    fseek ( fh, (long) pos, SEEK_SET );
    file->fh = fh;
    file->size_valid = 0;
    size_t plen = strlen ( path ) + 1;
    file->filepath = (char*) baseui_tools_mem_alloc ( (uint32_t) plen );
    memcpy ( file->filepath, path, plen );
    g_free ( path );
    return FR_OK;
}
