/**
 * @file   fuzz_mzt.c
 * @brief  Fuzzovací cíl: import pásky MZT (řetěz MZF) a jednoho MZF knihovnou tmz.
 *
 * Vstup je obsah souboru MZT: soubory MZF za sebou, volitelně s hlavičkami
 * CMTSPEED zařízení UniCMT. Cíl opakuje import pásky v emulátoru
 * (src/emulator/hw-generic/cmt/cmt_tmz_import.c, cmttmz_import_mzt()
 * a cmttmz_import_mzf()) se stejnými voláními knihoven ve stejném pořadí:
 *
 * 1. tmz_mzt_parse_tail() rozdělí data na položky,
 * 2. hlavičky CMTSPEED čte mztape_unicmt_speed_marker(),
 * 3. z každého MZF vznikne blok 0x46 profilu MZ800EMU-CMT
 *    (tmz_profile_build_block()) a přidá se do souboru (tzx_file_append_block()),
 * 4. vzniklá páska se přehraje hráčem jako v emulátoru MZ-800 a vyexportuje
 *    zpět do MZT.
 *
 * Navíc: tmz_mzt_parse(), tmz_mzt_is_cmtspeed(), tmz_mzt_build_unicmt_blocks()
 * (import MZT profilem UNICMT, používají ho nástroje nad knihovnou) a import
 * vstupu jako jediného MZF (délka těla v hlavičce proti skutečné délce dat).
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování, úniky paměti
 * a zacyklení. Návratové kódy knihovny se nekontrolují.
 *
 * Výstup na stderr: tmz_player a tmz_blocks callback nastavit nedovolují;
 * fuzzer je vhodné pouštět s -close_fd_mask=2.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "libs/tzx/tzx.h"
#include "libs/cmt_stream/cmt_stream.h"
#include "libs/cmtspeed/cmtspeed.h"
#include "libs/mzf/mzf.h"
#include "libs/mztape/mztape.h"
#include "libs/zxtape/zxtape.h"
#include "libs/tmz/tmz.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_profile.h"
#include "libs/tmz/tmz_mzt.h"
#include "libs/tmz/tmz_player.h"


/** @brief Největší zpracovaný vstup v bajtech; větší jen zpomaluje. */
#define FUZZ_MZT_MAX_INPUT          ( 256u * 1024u )

/**
 * @brief Vzorkovací frekvence přehrávání v emulátoru MZ-800 (Hz).
 *
 * Hodnota CMT_STREAM_RATE (src/emulator/hw-generic/cmt/cmt_clock.h) pro
 * MZ-800, tedy GDGCLK_REAL_BASE 17 734 475.
 */
#define FUZZ_MZT_PLAY_RATE          17734475u

/**
 * @brief Pauza mezi bloky pásky v ms (v emulátoru volba importu opts->pause_ms).
 *
 * Hodnota volby v emulátoru se bere z nastavení; cíl používá pevnou 1000 ms.
 */
#define FUZZ_MZT_PAUSE_MS           1000u

/** @brief Nejvýš streamů vygenerovaných na jeden vstup. */
#define FUZZ_MZT_MAX_STREAMS        64u

/** @brief Nejvýš bajtů vygenerovaných streamů na jeden vstup. */
#define FUZZ_MZT_MAX_STREAM_BYTES   ( 8u * 1024u * 1024u )

/** @brief Nejvýš pulzů přečtených zpět z jednoho vstreamu. */
#define FUZZ_MZT_MAX_READ_PULSES    65536u

/** @brief Nejvýš volání hráče při přehrání jedné pásky. */
#define FUZZ_MZT_MAX_PLAY_CALLS     256u


/**
 * @brief Rozpočet generování signálu pro jeden vstup.
 *
 * @invariant streams a bytes jen klesají; generuje se, dokud jsou obě nenulové.
 */
typedef struct st_FUZZ_MZT_BUDGET {
    uint32_t streams;   /**< zbývající streamy */
    uint64_t bytes;     /**< zbývající bajty vygenerovaných streamů */
} st_FUZZ_MZT_BUDGET;


/**
 * @brief Tichý error callback: knihovna nic nevypisuje.
 * @param func Jméno funkce (nepoužito).
 * @param line Řádek (nepoužito).
 * @param fmt Formátovací řetězec (nepoužito).
 */
static void fuzz_mzt_quiet_cb ( const char *func, int line, const char *fmt, ... ) {
    (void) func; (void) line; (void) fmt;
}


/**
 * @brief Tichý callback varování exportu do MZT.
 * @param user Data volajícího (nepoužito).
 * @param block_index Index bloku (nepoužito).
 * @param text Text varování (nepoužito).
 */
static void fuzz_mzt_warn_cb ( void *user, uint32_t block_index, const char *text ) {
    (void) user; (void) block_index; (void) text;
}


/**
 * @brief Přečte první a poslední bajt oblasti, kterou knihovna označila za platnou.
 * @param p Začátek oblasti (smí být NULL při len 0).
 * @param len Délka oblasti v bajtech.
 * @return Součet obou bajtů (jen aby čtení nešlo odstranit optimalizací).
 */
static unsigned fuzz_mzt_touch ( const uint8_t *p, uint32_t len ) {
    if ( !p || len == 0 ) return 0;
    volatile unsigned sum = p[0];
    sum += p[len - 1];
    return sum;
}


/**
 * @brief Vytvoří prázdný soubor s hlavičkou TMZ (jako cmttmz_file_new() v emulátoru).
 * @return Nový soubor (uvolnit tzx_free()), nebo NULL při selhání alokace.
 */
static st_TZX_FILE* fuzz_mzt_file_new ( void ) {
    st_TZX_FILE *file = (st_TZX_FILE*) calloc ( 1, sizeof ( st_TZX_FILE ) );
    if ( !file ) return NULL;
    tmz_header_init ( &file->header );
    file->is_tmz = true;
    return file;
}


/**
 * @brief Převede délku pulzu v sekundách na celé µs (jako cmttmz_pulse_to_us() v emulátoru).
 * @param sec Délka v sekundách.
 * @param[out] us Délka v µs.
 * @return 1 = převedeno, 0 = výsledek není v rozsahu 1 až 65535 (i NaN).
 */
static int fuzz_mzt_pulse_to_us ( double sec, uint16_t *us ) {
    double v = sec * 1e6;
    if ( !( v >= 0.5 && v < 65535.5 ) ) return 0;
    /* pro kladné v totéž co lround ( v ), bez závislosti na libm */
    *us = (uint16_t) ( v + 0.5 );
    return 1;
}


/**
 * @brief Sestaví z MZF blok 0x46 profilu MZ800EMU-CMT a přidá ho do souboru.
 *
 * Stejný postup jako cmttmz_file_add_mzf() a cmttmz_build_mzf_block_err()
 * v emulátoru: bajty hlavičky beze změny, jen pořadí fsize/fstrt/fexec.
 *
 * @param file Soubor, do kterého blok přibude.
 * @param raw_header 128 B hlavičky v pořadí souboru.
 * @param body Tělo (NULL jen při body_size 0).
 * @param body_size Délka těla; musí se rovnat fsize hlavičky.
 * @param pulses Vlastní pulzy z hlavičky CMTSPEED, nebo NULL = rychlost 1:1.
 * @param pause_ms Pauza za blokem v ms.
 *
 * @pre raw_header ukazuje na 128 čitelných bajtů, body na body_size bajtů.
 * @post Při chybě se soubor nemění a nic neunikne.
 */
static void fuzz_mzt_add_mzf ( st_TZX_FILE *file, const uint8_t *raw_header, const uint8_t *body, uint32_t body_size,
                               const st_MZTAPE_PULSES_LENGTH *pulses, uint16_t pause_ms ) {
    st_MZF_HEADER hdr;
    memcpy ( &hdr, raw_header, sizeof ( hdr ) );
    mzf_header_swap_endianity ( &hdr );
    if ( body_size != hdr.fsize || ( !body && body_size ) ) return;

    st_TMZ_PROFILE_ARGS args;
    tmz_profile_args_init ( &args );
    args.pause_ms = pause_ms;
    if ( pulses ) {
        const double sec[4] = {
            pulses->long_pulse.high, pulses->long_pulse.low,
            pulses->short_pulse.high, pulses->short_pulse.low
        };
        for ( int i = 0; i < 4; i++ ) {
            if ( !fuzz_mzt_pulse_to_us ( sec[i], &args.cmtspeed[i] ) ) return;
        }
        args.speed = CMTSPEED_NONE;
    } else {
        args.speed = CMTSPEED_1_1;
    }

    en_TMZ_PROFILE_ERROR perr = TMZ_PROFILE_OK;
    st_TZX_BLOCK *block = tmz_profile_build_block ( TMZ_PROFILE_ID_MZ800EMU_CMT, &args, &hdr, body, body_size, &perr );
    (void) tmz_profile_error_string ( perr );
    if ( !block ) return;

    if ( TZX_OK == tzx_file_append_block ( file, block ) ) {
        block->data = NULL;   /* data převzal soubor */
    }
    tmz_block_free ( block );
}


/**
 * @brief Přečte vygenerovaný stream čtecími funkcemi a uvolní ho.
 * @param stream Stream z hráče, nebo NULL (pak funkce nic nedělá).
 * @param budget Rozpočet vstupu.
 * @post stream je uvolněný (cmt_stream_destroy()).
 */
static void fuzz_mzt_consume ( st_CMT_STREAM *stream, st_FUZZ_MZT_BUDGET *budget ) {
    if ( !stream ) return;

    uint32_t size = cmt_stream_get_size ( stream );
    budget->bytes = ( budget->bytes > size ) ? budget->bytes - size : 0;
    if ( budget->streams ) budget->streams--;

    (void) cmt_stream_get_rate ( stream );
    (void) cmt_stream_get_length ( stream );
    (void) cmt_stream_get_count_scans ( stream );

    if ( stream->stream_type == CMT_STREAM_TYPE_VSTREAM && stream->str.vstream ) {
        st_CMT_VSTREAM *vs = stream->str.vstream;
        cmt_vstream_read_reset ( vs );
        uint64_t samples = 0;
        int value = 0;
        for ( uint32_t i = 0; i < FUZZ_MZT_MAX_READ_PULSES; i++ ) {
            if ( EXIT_SUCCESS != cmt_vstream_read_pulse ( vs, &samples, &value ) ) break;
        }
    }

    cmt_stream_destroy ( stream );
}


/**
 * @brief Přehraje pásku hráčem jako emulátor MZ-800, vyexportuje ji do MZT a uvolní.
 *
 * Konfigurace hráče podle cmt_tmz.c: vstream, vzorkovací frekvence
 * emulátoru, v1_convert = 1, rozpočet iterací TMZ_PLAYER_MAX_ITERATIONS
 * společný pro všechna volání.
 *
 * @param file Páska, nebo NULL (pak funkce nic nedělá).
 * @param budget Rozpočet vstupu.
 *
 * @post file je uvolněný (tzx_free()).
 */
static void fuzz_mzt_play_and_free ( st_TZX_FILE *file, st_FUZZ_MZT_BUDGET *budget ) {
    if ( !file ) return;

    /* emulátor pásku bez bloků odmítne dřív, než ji začne hrát */
    if ( file->block_count ) {
        st_TMZ_PLAYER_CONFIG cfg;
        tmz_player_config_init ( &cfg );
        cfg.sample_rate = FUZZ_MZT_PLAY_RATE;
        cfg.stream_type = CMT_STREAM_TYPE_VSTREAM;
        cfg.v1_convert = 1;

        st_TMZ_PLAYER_STATE st;
        tmz_player_state_init ( &st, file, &cfg );

        uint32_t iterations = TMZ_PLAYER_MAX_ITERATIONS;
        for ( uint32_t call = 0; call < FUZZ_MZT_MAX_PLAY_CALLS; call++ ) {
            if ( budget->streams == 0 || budget->bytes == 0 ) break;
            en_TMZ_PLAYER_ERROR err = TMZ_PLAYER_OK;
            fuzz_mzt_consume ( tmz_player_play_next_budget ( &st, &iterations, &err ), budget );
            if ( tmz_player_state_finished ( &st ) ) break;
        }

        static const en_TMZ_MZT_MODE modes[] = { TMZ_MZT_CLASSIC, TMZ_MZT_UNICMT };
        for ( size_t i = 0; i < sizeof ( modes ) / sizeof ( modes[0] ); i++ ) {
            uint8_t *out = NULL;
            uint32_t out_size = 0;
            if ( EXIT_SUCCESS == tmz_mzt_export ( file, modes[i], &out, &out_size, fuzz_mzt_warn_cb, NULL ) ) {
                (void) fuzz_mzt_touch ( out, out_size );
            }
            free ( out );
        }
    }

    tzx_free ( file );
}


/**
 * @brief Import MZT jako v emulátoru: blok na každý MZF, rychlost z hlaviček CMTSPEED.
 *
 * @param data Obsah souboru (size bajtů, nesmí být NULL).
 * @param size Délka dat (> 0).
 * @return Nová páska (i bez bloků), nebo NULL, když data nejdou rozdělit nebo selže alokace.
 */
static st_TZX_FILE* fuzz_mzt_import_mzt ( const uint8_t *data, uint32_t size ) {
    st_TMZ_MZT mzt;
    uint32_t tail = 0;
    /* zbytek kratší než hlavička na konci (výplň po CP/M) se ignoruje */
    if ( EXIT_SUCCESS != tmz_mzt_parse_tail ( data, size, &mzt, &tail ) ) return NULL;

    st_TZX_FILE *file = fuzz_mzt_file_new ( );
    if ( !file ) {
        tmz_mzt_free ( &mzt );
        return NULL;
    }

    /* index posledního MZF (dostane pauzu 0) */
    uint32_t last_mzf = 0;
    for ( uint32_t i = 0; i < mzt.count; i++ ) {
        if ( !mzt.items[i].is_cmtspeed ) last_mzf = i;
    }

    int marker_active = 0;
    st_MZTAPE_PULSES_LENGTH marker_pulses;
    memset ( &marker_pulses, 0x00, sizeof ( marker_pulses ) );

    for ( uint32_t i = 0; i < mzt.count; i++ ) {
        const st_TMZ_MZT_ITEM *item = &mzt.items[i];
        (void) fuzz_mzt_touch ( item->header, TMZ_MZT_HEADER_SIZE );
        (void) fuzz_mzt_touch ( item->body, item->body_size );
        if ( item->is_cmtspeed ) {
            st_MZTAPE_PULSES_LENGTH pulses;
            if ( MZTAPE_UNICMT_MARKER_VALID == mztape_unicmt_speed_marker ( item->header, &pulses ) ) {
                marker_active = 1;
                marker_pulses = pulses;
            }
            continue;
        }
        uint16_t pause_ms = ( i == last_mzf ) ? 0 : FUZZ_MZT_PAUSE_MS;
        fuzz_mzt_add_mzf ( file, item->header, item->body, item->body_size,
                           marker_active ? &marker_pulses : NULL, pause_ms );
    }

    tmz_mzt_free ( &mzt );
    return file;
}


/**
 * @brief Import MZT profilem UNICMT a rozpoznání hlaviček CMTSPEED knihovnou tmz.
 *
 * tmz_mzt_parse() musí dát stejné rozdělení jako tmz_mzt_parse_tail();
 * tmz_mzt_build_unicmt_blocks() staví z položek bloky 0x46 profilu UNICMT.
 *
 * @param data Obsah souboru (size bajtů, nesmí být NULL).
 * @param size Délka dat (> 0).
 * @return Nová páska z bloků UNICMT, nebo NULL.
 */
static st_TZX_FILE* fuzz_mzt_import_unicmt ( const uint8_t *data, uint32_t size ) {
    st_TMZ_MZT mzt;
    if ( EXIT_SUCCESS != tmz_mzt_parse ( data, size, &mzt ) ) return NULL;

    for ( uint32_t i = 0; i < mzt.count; i++ ) {
        uint16_t pulses_us[4];
        uint8_t rebuilt[TMZ_MZT_HEADER_SIZE];
        if ( tmz_mzt_is_cmtspeed ( mzt.items[i].header, pulses_us ) ) {
            tmz_mzt_build_cmtspeed ( pulses_us, rebuilt );
        }
    }

    st_TZX_BLOCK **blocks = NULL;
    uint32_t count = 0;
    int leading = 0, trailing = 0;
    st_TZX_FILE *file = NULL;
    if ( EXIT_SUCCESS == tmz_mzt_build_unicmt_blocks ( &mzt, NULL, &blocks, &count, &leading, &trailing ) ) {
        file = fuzz_mzt_file_new ( );
        for ( uint32_t i = 0; i < count; i++ ) {
            if ( file && TZX_OK == tzx_file_append_block ( file, blocks[i] ) ) {
                blocks[i]->data = NULL;   /* data převzal soubor */
            }
            tmz_block_free ( blocks[i] );
        }
        free ( blocks );
    }

    tmz_mzt_free ( &mzt );
    return file;
}


/**
 * @brief Import jediného MZF jako v emulátoru (cmttmz_import_mzf()).
 *
 * Délka těla se bere z hlavičky a porovná se skutečnou délkou dat; data za
 * tělem se ignorují.
 *
 * @param data Obsah souboru (size bajtů, nesmí být NULL).
 * @param size Délka dat.
 * @return Nová páska s jedním blokem (nebo bez bloku), nebo NULL.
 */
static st_TZX_FILE* fuzz_mzt_import_mzf ( const uint8_t *data, uint32_t size ) {
    if ( size < MZF_HEADER_SIZE ) return NULL;
    uint32_t fsize = (uint32_t) ( data[0x12] | ( data[0x13] << 8 ) );
    uint32_t avail = size - MZF_HEADER_SIZE;
    if ( avail < fsize ) return NULL;

    st_TZX_FILE *file = fuzz_mzt_file_new ( );
    if ( !file ) return NULL;
    const uint8_t *body = fsize ? data + MZF_HEADER_SIZE : NULL;
    fuzz_mzt_add_mzf ( file, data, body, fsize, NULL, 0 );
    return file;
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru MZT (nebo jednoho MZF).
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size == 0 || size > FUZZ_MZT_MAX_INPUT ) return 0;

    tzx_set_error_callback ( fuzz_mzt_quiet_cb );
    mztape_set_error_callback ( fuzz_mzt_quiet_cb );
    zxtape_set_error_callback ( fuzz_mzt_quiet_cb );

    /* kopie v alokaci přesné délky: položky MZT ukazují přímo do dat a čtení
     * za jejich konec má zachytit sanitizér i v regresním přehrávači */
    uint8_t *copy = (uint8_t*) malloc ( size );
    if ( !copy ) return 0;
    memcpy ( copy, data, size );

    st_FUZZ_MZT_BUDGET budget = { FUZZ_MZT_MAX_STREAMS, FUZZ_MZT_MAX_STREAM_BYTES };

    /* každá páska se uvolní dřív než vstup, ze kterého vznikla */
    fuzz_mzt_play_and_free ( fuzz_mzt_import_mzt ( copy, (uint32_t) size ), &budget );
    fuzz_mzt_play_and_free ( fuzz_mzt_import_unicmt ( copy, (uint32_t) size ), &budget );
    fuzz_mzt_play_and_free ( fuzz_mzt_import_mzf ( copy, (uint32_t) size ), &budget );

    free ( copy );
    return 0;
}
