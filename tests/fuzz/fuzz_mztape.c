/**
 * @file   fuzz_mztape.c
 * @brief  Fuzzovací cíl: načtení MZF knihovnou mztape a generování záznamu.
 *
 * Vstup je obsah souboru MZF (hlavička 128 B a tělo) nebo MZT. Cíl načte
 * soubor funkcí mztape_create_mztapemzf(), která délku těla bere z hlavičky
 * a čte ho z handleru (délka v hlavičce proti skutečné délce dat), a z načtené
 * struktury vygeneruje záznam všemi formáty knihovny: veřejným API
 * mztape_create_stream_from_mztapemzf() a mztape_create_stream_from_mztapemzf_ex(),
 * kterým bloky v1.0 hraje tmz_player, a vstream API s poměrem rychlosti
 * i s vlastními délkami pulzů (hlavička CMTSPEED).
 *
 * Emulátor sám mztape_create_mztapemzf() nevolá (MZF čte přes knihovnu tmz,
 * viz fuzz_mzt.c); funkce je veřejné čtecí API knihovny pro nástroje.
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování, úniky paměti
 * a zacyklení. Návratové kódy knihovny se nekontrolují.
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
#include "libs/cmt_stream/cmt_stream.h"
#include "libs/cmtspeed/cmtspeed.h"
#include "libs/mzf/mzf.h"
#include "libs/mztape/mztape.h"


/** @brief Největší zpracovaný vstup v bajtech (hlavička a tělo 64 KB s rezervou pro druhý soubor). */
#define FUZZ_MZTAPE_MAX_INPUT        ( 256u * 1024u )

/** @brief Vzorkovací frekvence přehrávání v emulátoru MZ-800 (Hz), viz fuzz_tmz.c. */
#define FUZZ_MZTAPE_PLAY_RATE        17734475u

/** @brief Vzorkovací frekvence exportu do WAV (Hz). */
#define FUZZ_MZTAPE_WAV_RATE         44100u

/** @brief Nejvýš bajtů vygenerovaných streamů na jeden vstup. */
#define FUZZ_MZTAPE_MAX_STREAM_BYTES ( 8u * 1024u * 1024u )

/** @brief Nejvýš pulzů přečtených zpět z jednoho vstreamu. */
#define FUZZ_MZTAPE_MAX_READ_PULSES  65536u

/** @brief Nejvýš souborů MZF načtených z jednoho vstupu (řetěz MZT). */
#define FUZZ_MZTAPE_MAX_FILES        4u


/**
 * @brief Tichý error callback: knihovna nic nevypisuje.
 * @param func Jméno funkce (nepoužito).
 * @param line Řádek (nepoužito).
 * @param fmt Formátovací řetězec (nepoužito).
 */
static void fuzz_mztape_quiet_cb ( const char *func, int line, const char *fmt, ... ) {
    (void) func; (void) line; (void) fmt;
}


/**
 * @brief Přečte pulzy vstreamu od začátku a odečte jeho velikost z rozpočtu.
 *
 * @param vs Vstream, nebo NULL (pak funkce nic nedělá).
 * @param bytes Zbývající rozpočet bajtů vygenerovaných streamů.
 *
 * @post Vstream zůstává platný, uvolní ho volající.
 */
static void fuzz_mztape_read ( st_CMT_VSTREAM *vs, uint64_t *bytes ) {
    if ( !vs ) return;

    uint32_t size = cmt_vstream_get_size ( vs );
    *bytes = ( *bytes > size ) ? *bytes - size : 0;

    (void) cmt_vstream_get_length ( vs );
    (void) cmt_vstream_get_count_scans ( vs );

    cmt_vstream_read_reset ( vs );
    uint64_t samples = 0;
    int value = 0;
    for ( uint32_t i = 0; i < FUZZ_MZTAPE_MAX_READ_PULSES; i++ ) {
        if ( EXIT_SUCCESS != cmt_vstream_read_pulse ( vs, &samples, &value ) ) break;
    }
}


/**
 * @brief Přečte a uvolní vstream.
 * @param vs Vstream, nebo NULL.
 * @param bytes Zbývající rozpočet bajtů.
 * @post vs je uvolněný (cmt_vstream_destroy()).
 */
static void fuzz_mztape_consume_vstream ( st_CMT_VSTREAM *vs, uint64_t *bytes ) {
    if ( !vs ) return;
    fuzz_mztape_read ( vs, bytes );
    cmt_vstream_destroy ( vs );
}


/**
 * @brief Přečte a uvolní stream z jednotného API.
 * @param stream Stream, nebo NULL.
 * @param bytes Zbývající rozpočet bajtů.
 * @post stream je uvolněný (cmt_stream_destroy()).
 */
static void fuzz_mztape_consume_stream ( st_CMT_STREAM *stream, uint64_t *bytes ) {
    if ( !stream ) return;
    if ( stream->stream_type == CMT_STREAM_TYPE_VSTREAM ) fuzz_mztape_read ( stream->str.vstream, bytes );
    cmt_stream_destroy ( stream );
}


/**
 * @brief Vygeneruje z načteného MZF záznam všemi formáty a způsoby zadání rychlosti.
 *
 * Generuje se jen vstream (bitstream má při frekvenci emulátoru stovky MB).
 * Po vyčerpání rozpočtu bajtů se další streamy negenerují.
 *
 * @param mztmzf Načtený MZF (nemění se).
 * @param bytes Zbývající rozpočet bajtů vygenerovaných streamů.
 */
static void fuzz_mztape_generate ( st_MZTAPE_MZF *mztmzf, uint64_t *bytes ) {
    static const en_CMTSPEED speeds[] = { CMTSPEED_1_1, CMTSPEED_2_1_CPM };

    for ( int f = 0; f < MZTAPE_FORMATSET_COUNT; f++ ) {
        en_MZTAPE_FORMATSET fset = (en_MZTAPE_FORMATSET) f;

        uint64_t long_pulses = 0, short_pulses = 0;
        mztape_compute_pulses ( mztmzf, fset, &long_pulses, &short_pulses );

        for ( size_t s = 0; s < sizeof ( speeds ) / sizeof ( speeds[0] ); s++ ) {
            if ( *bytes == 0 ) return;
            fuzz_mztape_consume_vstream (
                mztape_create_cmt_vstream_from_mztmzf ( mztmzf, fset, speeds[s], FUZZ_MZTAPE_WAV_RATE ), bytes );
        }
    }

    /* cesty, kterými bloky v1.0 hraje tmz_player (tmz_player.c): poměr rychlosti
     * a vlastní délky pulzů v 0,1 µs (zde sada MZ-800 ze servisního manuálu) */
    if ( *bytes == 0 ) return;
    fuzz_mztape_consume_stream (
        mztape_create_stream_from_mztapemzf ( mztmzf, CMTSPEED_2_1, CMT_STREAM_TYPE_VSTREAM,
                                              MZTAPE_FORMATSET_MZ800_SANE, FUZZ_MZTAPE_PLAY_RATE ), bytes );
    if ( *bytes == 0 ) return;
    fuzz_mztape_consume_stream (
        mztape_create_stream_from_mztapemzf_ex ( mztmzf, CMTSPEED_1_1, CMT_STREAM_TYPE_VSTREAM,
                                                 MZTAPE_FORMATSET_MZ800_SANE, FUZZ_MZTAPE_PLAY_RATE,
                                                 4700, 4940, 2400, 2780 ), bytes );

    /* hlavička CMTSPEED: délky pulzů ze vstupu */
    st_MZTAPE_PULSES_LENGTH pulses;
    if ( MZTAPE_UNICMT_MARKER_VALID == mztape_unicmt_speed_marker ( mztmzf->header, &pulses ) ) {
        if ( *bytes == 0 ) return;
        fuzz_mztape_consume_vstream (
            mztape_create_cmt_vstream_from_mztmzf_pulses ( mztmzf, MZTAPE_FORMATSET_MZ800_SANE, &pulses,
                                                           FUZZ_MZTAPE_PLAY_RATE ), bytes );
        if ( *bytes == 0 ) return;
        fuzz_mztape_consume_stream (
            mztape_create_stream_from_mztapemzf_pulses ( mztmzf, &pulses, CMT_STREAM_TYPE_VSTREAM,
                                                         MZTAPE_FORMATSET_MZ800, FUZZ_MZTAPE_WAV_RATE ), bytes );
    }
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru MZF nebo MZT.
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    st_HANDLER h;
    if ( size > FUZZ_MZTAPE_MAX_INPUT ) return 0;

    mztape_set_error_callback ( fuzz_mztape_quiet_cb );

    if ( !fuzz_open_memory ( &h, data, size ) ) return 0;

    uint64_t bytes = FUZZ_MZTAPE_MAX_STREAM_BYTES;
    uint32_t offset = 0;
    /* soubory za sebou jako v MZT; první soubor, který nejde načíst, průchod ukončí */
    for ( uint32_t n = 0; n < FUZZ_MZTAPE_MAX_FILES && offset < size; n++ ) {
        st_MZTAPE_MZF *mztmzf = mztape_create_mztapemzf ( &h, offset );
        if ( !mztmzf ) break;
        uint32_t next = offset + (uint32_t) sizeof ( st_MZF_HEADER ) + mztmzf->size;
        fuzz_mztape_generate ( mztmzf, &bytes );
        mztape_mztmzf_destroy ( mztmzf );
        offset = next;
        if ( bytes == 0 ) break;
    }

    generic_driver_close ( &h );
    return 0;
}
