/**
 * @file   fuzz_wav.c
 * @brief  Fuzzovací cíl: čtení zvukového souboru WAV knihovnou wav.
 *
 * Vstup je obsah souboru WAV. Cíl ho otevře nad paměťovým driverem s pevnou
 * velikostí a projde čtecí cesty knihovny tak, jak je volá emulátor:
 *  - rozbor hlavičky RIFF/WAVE (wav_simple_header_new_from_handler(), i starší
 *    varianta bez chybového kódu),
 *  - čtení vzorků přes handler (wav_get_sample_float() pro všechny kanály,
 *    wav_get_bit_value_of_sample() v obou polaritách; tak čte WAV knihovna
 *    cmt_stream),
 *  - převod vzorků přímo z bufferu (wav_decode_sample()); tak čte WAV import
 *    kazety v src/emulator/hw-generic/cmt/cmt_tmz_import.c, včetně jeho
 *    kontrol hlavičky před čtením.
 *
 * Hledá se čtení mimo paměť, nedefinované chování a zacyklení. Návratové
 * kódy knihovny se nekontrolují, poškozený soubor smí odmítnout.
 *
 * Zápis (wav_write()) cíl nevolá, nezpracovává data ze souboru.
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

#include "fuzz_util.h"
#include "libs/wav/wav.h"


/** @brief Největší vstup v bajtech; krátké nahrávky stačí, větší jen zpomalují. */
#define FUZZ_WAV_MAX_INPUT          ( 256u * 1024u )

/** @brief Nejvyšší počet rámců čtených přes handler od začátku dat. */
#define FUZZ_WAV_MAX_FRAMES         65536u

/** @brief Nejvyšší počet kanálů čtených v každém rámci (soubor jich smí hlásit až 65535). */
#define FUZZ_WAV_MAX_CHANNELS       8u


/**
 * @brief Přečte jeden rámec všemi čtecími funkcemi nad handlerem.
 *
 * @param h Otevřený handler se souborem.
 * @param sh Hlavička z wav_simple_header_new_from_handler().
 * @param pos Index rámce.
 * @param[in,out] sink Střadač přečtených hodnot (aby čtení nešlo odstranit optimalizací).
 *
 * @pre pos < sh->blocks (kontrakt wav_get_sample_float()); kanály se berou
 *      jen do sh->channels.
 */
static void fuzz_wav_read_frame ( st_HANDLER *h, st_WAV_SIMPLE_HEADER *sh, uint32_t pos, double *sink ) {
    unsigned channels = sh->channels;
    if ( channels > FUZZ_WAV_MAX_CHANNELS ) channels = FUZZ_WAV_MAX_CHANNELS;

    for ( unsigned ch = 0; ch < channels; ch++ ) {
        double v = 0.0;
        if ( WAV_OK == wav_get_sample_float ( h, sh, pos, (uint16_t) ch, &v ) ) *sink += v;
    }
    /* poslední kanál, pokud jich soubor hlásí víc, než se čte výše */
    if ( sh->channels > FUZZ_WAV_MAX_CHANNELS ) {
        double v = 0.0;
        if ( WAV_OK == wav_get_sample_float ( h, sh, pos, (uint16_t) ( sh->channels - 1 ), &v ) ) *sink += v;
    }

    /* prahování na 1 bit čte vždy kanál 0; při 0 kanálech vrátí chybu */
    int bit = 0;
    if ( WAV_OK == wav_get_bit_value_of_sample ( h, sh, pos, WAV_POLARITY_NORMAL, &bit ) ) *sink += bit;
    if ( WAV_OK == wav_get_bit_value_of_sample ( h, sh, pos, WAV_POLARITY_INVERTED, &bit ) ) *sink += bit;
    if ( EXIT_SUCCESS == wav_get_bit_value_of_sample_compat ( h, sh, pos, WAV_POLARITY_NORMAL, &bit ) ) *sink += bit;
}


/**
 * @brief Čtení vzorků přes handler: začátek dat, konec dat a okolí konce souboru.
 *
 * @param h Otevřený handler se souborem.
 * @param sh Hlavička z wav_simple_header_new_from_handler().
 * @param size Velikost souboru v bajtech.
 * @param[in,out] sink Střadač přečtených hodnot.
 *
 * Počet rámců v hlavičce (sh->blocks) pochází z velikosti chunku "data"
 * a smí být větší, než kolik dat soubor má; čtení za koncem souboru musí
 * knihovna odmítnout sama. Proto se čtou i rámce těsně za posledním
 * rámcem, který se do souboru vejde, a poslední rámec podle hlavičky.
 */
static void fuzz_wav_read_via_handler ( st_HANDLER *h, st_WAV_SIMPLE_HEADER *sh, size_t size, double *sink ) {
    if ( sh->blocks == 0 ) return;

    uint32_t head = ( sh->blocks < FUZZ_WAV_MAX_FRAMES ) ? sh->blocks : FUZZ_WAV_MAX_FRAMES;
    for ( uint32_t i = 0; i < head; i++ ) fuzz_wav_read_frame ( h, sh, i, sink );

    /* rámce kolem místa, kde soubor skutečně končí (block_size > 0 zaručuje rozbor hlavičky) */
    uint32_t fit = 0;
    if ( sh->block_size != 0 && sh->real_data_offset < size ) {
        fit = (uint32_t) ( ( size - sh->real_data_offset ) / sh->block_size );
    }
    for ( uint32_t k = 0; k < 4; k++ ) {
        uint32_t pos = fit + k;
        if ( pos >= 2 ) pos -= 2;
        if ( pos >= head && pos < sh->blocks ) fuzz_wav_read_frame ( h, sh, pos, sink );
    }

    /* poslední rámec podle hlavičky (velký index, výpočet offsetu v knihovně) */
    if ( sh->blocks - 1 >= head ) fuzz_wav_read_frame ( h, sh, sh->blocks - 1, sink );
}


/**
 * @brief Převod vzorků přímo z bufferu, stejně jako import WAV v emulátoru.
 *
 * @param data Obsah souboru (přesně size bajtů).
 * @param size Velikost souboru v bajtech.
 * @param sh Hlavička z wav_simple_header_new_from_handler().
 * @param[in,out] sink Střadač přečtených hodnot.
 *
 * Napodobuje cmttmz_import_wav() (cmt_tmz_import.c): odmítne 0 kanálů
 * a rámec kratší než jeden vzorek, počet rámců omezí na ty, které se do
 * souboru vejdou celé, a první kanál každého rámce převede
 * wav_decode_sample(). Kontroly jsou podmínkou volajícího (funkce čte
 * bits_per_sample / 8 bajtů z předaného ukazatele), bez nich by čtení za
 * buffer byla chyba cíle, ne knihovny.
 */
static void fuzz_wav_decode_from_buffer ( const uint8_t *data, size_t size, const st_WAV_SIMPLE_HEADER *sh, double *sink ) {
    if ( sh->channels == 0 ) return;
    if ( sh->block_size < sh->bits_per_sample / 8 ) return;

    uint32_t frames = sh->blocks;
    uint32_t offset = sh->real_data_offset;
    uint32_t fit = ( offset < size ) ? (uint32_t) ( ( size - offset ) / sh->block_size ) : 0;
    if ( fit < frames ) frames = fit;

    for ( uint32_t i = 0; i < frames; i++ ) {
        double v = 0.0;
        if ( WAV_OK != wav_decode_sample ( sh, data + offset + (size_t) i * sh->block_size, &v ) ) break;
        *sink += v;
    }
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru WAV.
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    st_HANDLER h;
    if ( size > FUZZ_WAV_MAX_INPUT ) return 0;
    if ( !fuzz_open_memory ( &h, data, size ) ) return 0;

    volatile double result = 0.0;
    double sink = 0.0;

    en_WAV_ERROR err = WAV_OK;
    st_WAV_SIMPLE_HEADER *sh = wav_simple_header_new_from_handler ( &h, &err );
    (void) wav_error_string ( err );

    if ( sh ) {
        fuzz_wav_read_via_handler ( &h, sh, size, &sink );
        fuzz_wav_decode_from_buffer ( data, size, sh, &sink );
        wav_simple_header_destroy ( sh );
    }

    /* starší varianta rozboru hlavičky a volání bez výstupního chybového kódu */
    st_WAV_SIMPLE_HEADER *sh2 = wav_simple_header_new_from_handler_compat ( &h );
    if ( sh2 ) {
        sink += sh2->count_sec > 0.0 ? 1.0 : 0.0;
        wav_simple_header_destroy ( sh2 );
    }
    st_WAV_SIMPLE_HEADER *sh3 = wav_simple_header_new_from_handler ( &h, NULL );
    wav_simple_header_destroy ( sh3 );

    result = sink;
    (void) result;

    generic_driver_close ( &h );
    return 0;
}
