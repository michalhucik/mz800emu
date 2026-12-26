/**
 * @file   fuzz_mzf.c
 * @brief  Fuzzovací cíl: čtení souboru MZF knihovnou mzf.
 *
 * Vstup je obsah souboru MZF (hlavička 128 B a tělo). Cíl ho otevře jako
 * kazetová část emulátoru (paměťový driver s pevnou velikostí) a projde
 * čtecí cesty: test terminátoru jména, validaci, čtení hlavičky a těla,
 * převody jména, načtení celého souboru (mzf_load()), řetěz souborů za
 * sebou (jako MZT) a uložení načteného souboru do druhého obrazu v paměti
 * s novým načtením.
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování a zacyklení.
 * Návratové kódy knihovny se nekontrolují, poškozený soubor smí odmítnout.
 * Buffery mají přesně velikost, kterou žádá dokumentace knihovny, aby
 * sanitizér zachytil každý přesah.
 *
 * Vynechané funkce: mzf_tools_dump_header() a mzf_tools_hex_dump() (píšou
 * do FILE*, cíl nemá nic vypisovat) a mzf_tools_parse_dump_charset()
 * (rozebírá text z příkazové řádky, ne soubor).
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "fuzz_util.h"
#include "libs/mzf/mzf.h"
#include "libs/mzf/mzf_tools.h"

/** Největší zpracovaný vstup; MZF má nejvýš 128 + 65 535 B, zbytek je rezerva pro řetěz souborů. */
#define FUZZ_MZF_MAX_SIZE       ( 1024u * 1024u )

/** Nejvíc souborů řetězu za sebou (MZT), které cíl projde. */
#define FUZZ_MZF_CHAIN_MAX      16

/** Velikost záměrně malého bufferu pro jméno (zkouška oříznutí). */
#define FUZZ_MZF_SMALL_NAME     3

/** Odkladiště délek výstupních řetězců; čtení řetězce po koncovou nulu se tak neodstraní optimalizací. */
static volatile size_t g_fuzz_mzf_sink = 0;


/**
 * @brief Převede jméno z hlavičky všemi kódováními do bufferů přesné velikosti.
 *
 * @param hdr Hlavička v pořadí hostitele; ne NULL. Jméno nemusí mít
 *            terminátor (hlavička převzatá z paměti počítače ho mít nemusí).
 *
 * Buffery: mzf_tools_get_fname() žádá aspoň MZF_FILE_NAME_LENGTH + 1,
 * mzf_tools_get_fname_ex() bere velikost parametrem (pro UTF-8 doporučuje
 * MZF_FNAME_UTF8_BUF_SIZE); zkouší se i malý buffer, výstup se má oříznout.
 */
static void fuzz_mzf_names ( const st_MZF_HEADER *hdr ) {
    static const en_MZF_NAME_ENCODING encodings[] = {
        MZF_NAME_ASCII_EU, MZF_NAME_ASCII_JP, MZF_NAME_UTF8_EU, MZF_NAME_UTF8_JP
    };

    (void) mzf_tools_get_fname_length ( hdr );

    char *ascii = (char*) malloc ( MZF_FILE_NAME_LENGTH + 1 );
    char *utf8 = (char*) malloc ( MZF_FNAME_UTF8_BUF_SIZE );
    char *small = (char*) malloc ( FUZZ_MZF_SMALL_NAME );
    if ( ascii && utf8 && small ) {
        mzf_tools_get_fname ( hdr, ascii );
        g_fuzz_mzf_sink += strlen ( ascii );

        for ( unsigned i = 0; i < sizeof ( encodings ) / sizeof ( encodings[0] ); i++ ) {
            int is_utf8 = ( encodings[i] == MZF_NAME_UTF8_EU ) || ( encodings[i] == MZF_NAME_UTF8_JP );
            if ( is_utf8 ) {
                mzf_tools_get_fname_ex ( hdr, utf8, MZF_FNAME_UTF8_BUF_SIZE, encodings[i] );
                g_fuzz_mzf_sink += strlen ( utf8 );
            } else {
                mzf_tools_get_fname_ex ( hdr, ascii, MZF_FILE_NAME_LENGTH + 1, encodings[i] );
                g_fuzz_mzf_sink += strlen ( ascii );
            };
            mzf_tools_get_fname_ex ( hdr, small, FUZZ_MZF_SMALL_NAME, encodings[i] );
            g_fuzz_mzf_sink += strlen ( small );
        };

        /* jméno zpět do hlavičky, jak ho nastavuje emulátor při ukládání */
        mzf_tools_get_fname ( hdr, ascii );
        st_MZF_HEADER copy = *hdr;
        mzf_tools_set_fname ( &copy, ascii );
        (void) mzf_header_validate ( &copy );
    };
    free ( ascii );
    free ( utf8 );
    free ( small );

    /* textový sloupec výpisu: každý bajt jména ve všech znakových sadách */
    static const en_MZF_DUMP_CHARSET charsets[] = {
        MZF_DUMP_RAW, MZF_DUMP_ASCII_EU, MZF_DUMP_ASCII_JP, MZF_DUMP_UTF8_EU, MZF_DUMP_UTF8_JP
    };
    for ( unsigned i = 0; i < MZF_FILE_NAME_LENGTH; i++ ) {
        for ( unsigned c = 0; c < sizeof ( charsets ) / sizeof ( charsets[0] ); c++ ) {
            const char *txt = mzf_tools_dump_char ( hdr->fname.name[i], charsets[c] );
            if ( txt ) g_fuzz_mzf_sink += strlen ( txt );
        };
    };
}


/**
 * @brief Projde hlavičku přečtenou knihovnou: validace, jména, kopie hlavičky.
 *
 * @param hdr Hlavička z mzf_read_header() nebo mzf_read_header_on_offset()
 *            (pole v pořadí hostitele, bajt 11h nastavený na 0Dh).
 */
static void fuzz_mzf_header ( const st_MZF_HEADER *hdr ) {
    (void) mzf_error_string ( mzf_header_validate ( hdr ) );
    fuzz_mzf_names ( hdr );

    /* nová hlavička ze stejných hodnot, jak ji skládají nástroje */
    st_MZF_HEADER *created = mzf_tools_create_mzfhdr ( hdr->ftype, hdr->fsize, hdr->fstrt, hdr->fexec,
                                                      hdr->fname.name, mzf_tools_get_fname_length ( hdr ), hdr->cmnt );
    if ( created ) {
        (void) mzf_header_validate ( created );
        free ( created );
    };

    /* převod pořadí bajtů je symetrický: dvakrát = beze změny */
    st_MZF_HEADER swapped = *hdr;
    mzf_header_swap_endianity ( &swapped );
    mzf_header_swap_endianity ( &swapped );
}


/**
 * @brief Hlavička převzatá bajt po bajtu (jako z paměti počítače nebo z bloku pásky).
 *
 * Emulátor takovou hlavičku jen převede mzf_header_swap_endianity(); bajt
 * 11h zůstane, jaký je, takže jméno nemusí mít terminátor.
 *
 * @param data Vstup.
 * @param size Délka vstupu.
 */
static void fuzz_mzf_raw_header ( const uint8_t *data, size_t size ) {
    if ( size < MZF_HEADER_SIZE ) return;
    st_MZF_HEADER raw;
    memcpy ( &raw, data, sizeof ( raw ) );
    mzf_header_swap_endianity ( &raw );
    (void) mzf_header_validate ( &raw );
    fuzz_mzf_names ( &raw );
}


/**
 * @brief Projde soubory uložené za sebou (hlavička, tělo, hlavička, ...).
 *
 * @param h Otevřený handler se vstupem.
 *
 * Tak čtou nástroje soubor MZT: další hlavička leží za tělem předchozí.
 * Tělo se čte do bufferu přesně fsize bajtů.
 */
static void fuzz_mzf_chain ( st_HANDLER *h ) {
    uint32_t offset = 0;
    for ( unsigned n = 0; n < FUZZ_MZF_CHAIN_MAX; n++ ) {
        st_MZF_HEADER hdr;
        (void) mzf_header_test_fname_terminator_on_offset ( h, offset );
        if ( EXIT_SUCCESS != mzf_read_header_on_offset ( h, offset, &hdr ) ) break;
        if ( n > 0 ) fuzz_mzf_header ( &hdr );
        offset += MZF_HEADER_SIZE;
        if ( hdr.fsize ) {
            uint8_t *body = (uint8_t*) malloc ( hdr.fsize );
            if ( !body ) break;
            int ret = mzf_read_body_on_offset ( h, offset, body, hdr.fsize );
            free ( body );
            if ( EXIT_SUCCESS != ret ) break;
        };
        offset += hdr.fsize;
    };
}


/**
 * @brief Uloží načtený soubor do nového obrazu v paměti a načte ho znovu.
 *
 * @param mzf Soubor z mzf_load(); ne NULL.
 *
 * Cílový obraz má přesně MZF_HEADER_SIZE + fsize bajtů (paměťový driver
 * s pevnou velikostí), zápis za něj musí knihovna odmítnout.
 */
static void fuzz_mzf_resave ( const st_MZF *mzf ) {
    size_t out_size = (size_t) MZF_HEADER_SIZE + mzf->header.fsize;
    uint8_t *zeros = (uint8_t*) calloc ( out_size, 1 );
    if ( !zeros ) return;

    st_HANDLER out;
    if ( fuzz_open_memory ( &out, zeros, out_size ) ) {
        (void) mzf_error_string ( mzf_save ( &out, mzf ) );
        (void) mzf_file_validate ( &out );
        en_MZF_ERROR err = MZF_OK;
        st_MZF *again = mzf_load ( &out, &err );
        mzf_free ( again );
        generic_driver_close ( &out );
    };
    free ( zeros );
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru MZF.
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    st_HANDLER h;
    if ( size > FUZZ_MZF_MAX_SIZE ) return 0;

    fuzz_mzf_raw_header ( data, size );

    if ( !fuzz_open_memory ( &h, data, size ) ) return 0;

    /* pořadí jako při otevření souboru v emulátoru: terminátor, hlavička, tělo */
    (void) mzf_header_test_fname_terminator ( &h );
    (void) mzf_error_string ( mzf_file_validate ( &h ) );
    (void) mzf_error_message ( &h, &g_memory_driver_static );

    st_MZF_HEADER hdr;
    if ( EXIT_SUCCESS == mzf_read_header ( &h, &hdr ) ) {
        fuzz_mzf_header ( &hdr );
        if ( hdr.fsize ) {
            /* buffer přesně pro tělo podle hlavičky */
            uint8_t *body = (uint8_t*) malloc ( hdr.fsize );
            if ( body ) {
                (void) mzf_read_body ( &h, body, hdr.fsize );
                free ( body );
            };
        };
    };

    en_MZF_ERROR err = MZF_OK;
    st_MZF *mzf = mzf_load ( &h, &err );
    (void) mzf_error_string ( err );
    if ( mzf ) {
        fuzz_mzf_resave ( mzf );
        mzf_free ( mzf );
    };

    fuzz_mzf_chain ( &h );

    generic_driver_close ( &h );
    return 0;
}
