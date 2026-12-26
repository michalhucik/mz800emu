/**
 * @file   fuzz_tzx.c
 * @brief  Fuzzovací cíl: čtení souboru TZX/CDT knihovnou tzx a generování signálu.
 *
 * Vstup je obsah souboru TZX (signatura "ZXTape!") nebo TMZ ("TapeMZ!").
 * Cíl ho načte stejně jako import pásky emulátoru (tzx_load() nad pamětí,
 * cmt_tmz_import.c), projde bloky parsery tzx_parse_*() a ze všech bloků se
 * signálem (0x10 až 0x15, 0x18, 0x19, 0x20) vygeneruje vstream:
 *
 * - tzx_generate_block() s úrovní signálu předávanou mezi bloky a vzorkovací
 *   frekvencí přehrávání emulátoru MZ-800 (tak blok hraje tmz_player),
 * - samostatné generátory tzx_generate_*() při 44 100 Hz (export do WAV).
 *
 * Vygenerovaný vstream se přečte čtecími funkcemi (pulzy, hodnota na pozici).
 * Bloky MZ (0x40 až 0x4F) a přehrávač s řídicími bloky pokrývá cíl fuzz_tmz.
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování a zacyklení.
 * Návratové kódy knihovny se nekontrolují, poškozený soubor smí odmítnout.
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
#include "libs/tzx/tzx.h"
#include "libs/cmt_stream/cmt_stream.h"


/** @brief Největší zpracovaný vstup v bajtech; větší jen zpomaluje. */
#define FUZZ_TZX_MAX_INPUT          ( 256u * 1024u )

/**
 * @brief Vzorkovací frekvence přehrávání v emulátoru MZ-800 (Hz).
 *
 * Hodnota CMT_STREAM_RATE (src/emulator/hw-generic/cmt/cmt_clock.h) pro
 * MZ-800, tedy GDGCLK_REAL_BASE 17 734 475. Hlavičky emulátoru se sem
 * nevkládají, cíl se překládá jen se sdílenými knihovnami.
 */
#define FUZZ_TZX_PLAY_RATE          17734475u

/** @brief Vzorkovací frekvence exportu do WAV (Hz). */
#define FUZZ_TZX_WAV_RATE           44100u

/** @brief Nejvýš volání generátoru signálu na jeden vstup. */
#define FUZZ_TZX_MAX_GENERATE       96u

/**
 * @brief Nejvýš bajtů vygenerovaných vstreamů na jeden vstup.
 *
 * Délku signálu jednoho bloku API omezit nedovoluje (meze
 * TZX_GENERALIZED_MAX_PULSES a CMT_VSTREAM_MAX_BLOCK_SECONDS jsou konstanty
 * překladu), cíl proto po vyčerpání rozpočtu další bloky negeneruje.
 */
#define FUZZ_TZX_MAX_STREAM_BYTES   ( 8u * 1024u * 1024u )

/** @brief Nejvýš pulzů přečtených zpět z jednoho vstreamu. */
#define FUZZ_TZX_MAX_READ_PULSES    65536u


/**
 * @brief Rozpočet generování signálu pro jeden vstup.
 *
 * @invariant calls a bytes jen klesají; generuje se, dokud jsou obě nenulové.
 */
typedef struct st_FUZZ_TZX_BUDGET {
    uint32_t calls;   /**< zbývající volání generátoru */
    uint64_t bytes;   /**< zbývající bajty vygenerovaných vstreamů */
} st_FUZZ_TZX_BUDGET;


/**
 * @brief Tichý error callback: knihovna nic nevypisuje.
 * @param func Jméno funkce (nepoužito).
 * @param line Řádek (nepoužito).
 * @param fmt Formátovací řetězec (nepoužito).
 */
static void fuzz_tzx_quiet_cb ( const char *func, int line, const char *fmt, ... ) {
    (void) func; (void) line; (void) fmt;
}


/**
 * @brief Přečte první a poslední bajt oblasti, kterou parser označil za platnou.
 *
 * Parsery jsou zero-copy: vracejí ukazatel do dat bloku a délku. Čtení obou
 * konců ověří (sanitizérem), že oblast opravdu leží v alokaci bloku.
 *
 * @param p Začátek oblasti (smí být NULL při len 0).
 * @param len Délka oblasti v bajtech.
 * @return Součet obou bajtů (jen aby čtení nešlo odstranit optimalizací).
 */
static unsigned fuzz_tzx_touch ( const uint8_t *p, uint32_t len ) {
    if ( !p || len == 0 ) return 0;
    volatile unsigned sum = p[0];
    sum += p[len - 1];
    return sum;
}


/**
 * @brief Zjistí, zda rozpočet dovoluje další generování, a započte jedno volání.
 * @param budget Rozpočet vstupu.
 * @return 1 = generovat, 0 = rozpočet je vyčerpaný.
 */
static int fuzz_tzx_budget_take ( st_FUZZ_TZX_BUDGET *budget ) {
    if ( budget->calls == 0 || budget->bytes == 0 ) return 0;
    budget->calls--;
    return 1;
}


/**
 * @brief Přečte vygenerovaný vstream čtecími funkcemi a uvolní ho.
 *
 * Volá informační funkce, přečte pulzy od začátku (nejvýš
 * FUZZ_TZX_MAX_READ_PULSES) a zeptá se na hodnotu uprostřed, na posledním
 * vzorku a za koncem. Velikost dat vstreamu odečte z rozpočtu.
 *
 * @param vs Vstream z generátoru, nebo NULL (pak funkce nic nedělá).
 * @param budget Rozpočet vstupu.
 *
 * @post vs je uvolněný (cmt_vstream_destroy()).
 */
static void fuzz_tzx_consume ( st_CMT_VSTREAM *vs, st_FUZZ_TZX_BUDGET *budget ) {
    if ( !vs ) return;

    uint32_t size = cmt_vstream_get_size ( vs );
    budget->bytes = ( budget->bytes > size ) ? budget->bytes - size : 0;

    (void) cmt_vstream_get_rate ( vs );
    (void) cmt_vstream_get_length ( vs );
    (void) cmt_vstream_get_scantime ( vs );
    (void) cmt_vstream_get_polarity ( vs );
    uint64_t scans = cmt_vstream_get_count_scans ( vs );

    cmt_vstream_read_reset ( vs );
    uint64_t samples = 0;
    int value = 0;
    for ( uint32_t i = 0; i < FUZZ_TZX_MAX_READ_PULSES; i++ ) {
        if ( EXIT_SUCCESS != cmt_vstream_read_pulse ( vs, &samples, &value ) ) break;
    }

    cmt_vstream_read_reset ( vs );
    (void) cmt_vstream_get_value ( vs, scans / 2, &value );
    if ( scans ) (void) cmt_vstream_get_value ( vs, scans - 1, &value );
    (void) cmt_vstream_get_value ( vs, scans, &value );

    cmt_vstream_destroy ( vs );
}


/**
 * @brief Projde rozsahy bloků funkcí tzx_block_span() od konce hlavičky.
 *
 * @param h Otevřený handler se vstupem.
 * @param size Velikost vstupu v bajtech.
 *
 * Každý blok má aspoň 1 bajt (ID), smyčka proto skončí nejpozději po size
 * krocích.
 */
static void fuzz_tzx_spans ( st_HANDLER *h, uint32_t size ) {
    uint32_t offset = sizeof ( st_TZX_HEADER );
    while ( offset < size ) {
        uint32_t span = 0;
        if ( TZX_OK != tzx_block_span ( h, offset, size, &span ) ) break;
        if ( span == 0 || span > size - offset ) break;
        offset += span;
    }
}


/**
 * @brief Rozparsuje blok se signálem a vygeneruje ho samostatným generátorem.
 *
 * Volá tzx_parse_*() podle ID bloku, přečte oblast dat, kterou parser
 * vrátil, a při zbylém rozpočtu zavolá odpovídající tzx_generate_*()
 * (signál od nízké úrovně). U bloku 0x18 navíc tzx_csw_recording_check(),
 * kterou emulátor volá při otevření pásky.
 *
 * @param block Blok načteného souboru.
 * @param config Konfigurace generátoru.
 * @param budget Rozpočet vstupu.
 */
static void fuzz_tzx_parse_block ( const st_TZX_BLOCK *block, const st_TZX_CONFIG *config, st_FUZZ_TZX_BUDGET *budget ) {
    en_TZX_ERROR err = TZX_OK;

    (void) tzx_block_id_name ( block->id );
    /* parsery vstup NULL odmítají s hlášením; blok bez dat sem nepatří */
    if ( !block->data ) return;

    switch ( block->id ) {
        case TZX_BLOCK_ID_STANDARD_SPEED:
        {
            st_TZX_STANDARD_SPEED p;
            if ( TZX_OK != tzx_parse_standard_speed ( block->data, block->length, &p ) ) break;
            (void) fuzz_tzx_touch ( p.data, p.data_length );
            if ( fuzz_tzx_budget_take ( budget ) ) fuzz_tzx_consume ( tzx_generate_standard_speed ( &p, config, &err ), budget );
            break;
        }
        case TZX_BLOCK_ID_TURBO_SPEED:
        {
            st_TZX_TURBO_SPEED p;
            if ( TZX_OK != tzx_parse_turbo_speed ( block->data, block->length, &p ) ) break;
            (void) fuzz_tzx_touch ( p.data, p.data_length );
            if ( fuzz_tzx_budget_take ( budget ) ) fuzz_tzx_consume ( tzx_generate_turbo_speed ( &p, config, &err ), budget );
            break;
        }
        case TZX_BLOCK_ID_PURE_TONE:
        {
            st_TZX_PURE_TONE p;
            if ( TZX_OK != tzx_parse_pure_tone ( block->data, block->length, &p ) ) break;
            if ( fuzz_tzx_budget_take ( budget ) ) fuzz_tzx_consume ( tzx_generate_pure_tone ( &p, config, &err ), budget );
            break;
        }
        case TZX_BLOCK_ID_PULSE_SEQUENCE:
        {
            st_TZX_PULSE_SEQUENCE p;
            if ( TZX_OK != tzx_parse_pulse_sequence ( block->data, block->length, &p ) ) break;
            /* pole pulzů leží na lichém offsetu bloku, čte se po bajtech */
            (void) fuzz_tzx_touch ( (const uint8_t*) p.pulses, (uint32_t) p.pulse_count * 2u );
            if ( fuzz_tzx_budget_take ( budget ) ) fuzz_tzx_consume ( tzx_generate_pulse_sequence ( &p, config, &err ), budget );
            break;
        }
        case TZX_BLOCK_ID_PURE_DATA:
        {
            st_TZX_PURE_DATA p;
            if ( TZX_OK != tzx_parse_pure_data ( block->data, block->length, &p ) ) break;
            (void) fuzz_tzx_touch ( p.data, p.data_length );
            if ( fuzz_tzx_budget_take ( budget ) ) fuzz_tzx_consume ( tzx_generate_pure_data ( &p, config, &err ), budget );
            break;
        }
        case TZX_BLOCK_ID_DIRECT_RECORDING:
        {
            st_TZX_DIRECT_RECORDING p;
            if ( TZX_OK != tzx_parse_direct_recording ( block->data, block->length, &p ) ) break;
            (void) fuzz_tzx_touch ( p.data, p.data_length );
            if ( fuzz_tzx_budget_take ( budget ) ) fuzz_tzx_consume ( tzx_generate_direct_recording ( &p, config, &err ), budget );
            break;
        }
        case TZX_BLOCK_ID_CSW_RECORDING:
        {
            st_TZX_CSW_RECORDING p;
            if ( TZX_OK != tzx_parse_csw_recording ( block->data, block->length, &p ) ) break;
            (void) fuzz_tzx_touch ( p.data, p.data_length );
            (void) tzx_csw_recording_check ( &p );
            if ( fuzz_tzx_budget_take ( budget ) ) fuzz_tzx_consume ( tzx_generate_csw_recording ( &p, config, &err ), budget );
            break;
        }
        case TZX_BLOCK_ID_PAUSE:
        {
            st_TZX_PAUSE p;
            if ( TZX_OK != tzx_parse_pause ( block->data, block->length, &p ) ) break;
            if ( fuzz_tzx_budget_take ( budget ) ) fuzz_tzx_consume ( tzx_generate_pause ( p.pause_ms, config, &err ), budget );
            break;
        }
        default:
            break;
    }
    (void) tzx_error_string ( err );
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru TZX/CDT (nebo TMZ).
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    st_HANDLER h;
    if ( size > FUZZ_TZX_MAX_INPUT ) return 0;

    /* chybová hlášení knihovny jdou jinak na stderr */
    tzx_set_error_callback ( fuzz_tzx_quiet_cb );

    if ( !fuzz_open_memory ( &h, data, size ) ) return 0;

    st_TZX_HEADER header;
    if ( TZX_OK == tzx_read_header ( &h, &header ) ) (void) tzx_header_is_tzx ( &header );
    fuzz_tzx_spans ( &h, (uint32_t) size );

    en_TZX_ERROR err = TZX_OK;
    st_TZX_FILE *file = tzx_load ( &h, &err );
    (void) tzx_error_string ( err );
    /* tzx_load() si data bloků zkopíroval, handler už není potřeba */
    generic_driver_close ( &h );
    if ( !file ) return 0;

    st_FUZZ_TZX_BUDGET budget = { FUZZ_TZX_MAX_GENERATE, FUZZ_TZX_MAX_STREAM_BYTES };

    /* přehrávání: bloky po sobě, úroveň signálu přechází z bloku do bloku
     * (tmz_player: start TZX_LEVEL_AFTER_PAUSE, takt CPU 3,5 MHz) */
    st_TZX_CONFIG play_cfg;
    tzx_config_init ( &play_cfg );
    play_cfg.sample_rate = FUZZ_TZX_PLAY_RATE;
    play_cfg.stream_type = CMT_STREAM_TYPE_VSTREAM;
    uint8_t level = TZX_LEVEL_AFTER_PAUSE;
    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        if ( !fuzz_tzx_budget_take ( &budget ) ) break;
        en_TZX_ERROR gerr = TZX_OK;
        fuzz_tzx_consume ( tzx_generate_block ( &file->blocks[i], &play_cfg, &level, &gerr ), &budget );
    }

    /* rozbor bloků a samostatné generátory při frekvenci exportu do WAV */
    st_TZX_CONFIG wav_cfg;
    tzx_config_init ( &wav_cfg );
    wav_cfg.sample_rate = FUZZ_TZX_WAV_RATE;
    wav_cfg.stream_type = CMT_STREAM_TYPE_VSTREAM;
    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        fuzz_tzx_parse_block ( &file->blocks[i], &wav_cfg, &budget );
    }

    tzx_free ( file );
    return 0;
}
