/**
 * @file   fuzz_tmz.c
 * @brief  Fuzzovací cíl: čtení souboru TMZ knihovnou tmz, rozbor bloků a přehrání.
 *
 * Vstup je obsah souboru TMZ (signatura "TapeMZ!") nebo TZX. Cíl dělá to, co
 * emulátor při otevření a přehrávání pásky (src/emulator/hw-generic/cmt/,
 * cmt_tmz_import.c, cmt_tmz.c, cmt_tmz_meta.c):
 *
 * 1. tzx_load() nad pamětí,
 * 2. rozbor každého bloku: parsery bloků v1.0 (0x40 až 0x45) nad kopií dat,
 *    blok 0x46 (tmz_mzfile_parse(), TLV, data částí, PROFILE_ARGS, parametry
 *    částí FM a MANCHESTER), tmz_block_to_mzf(), tmz_block_bsd_chunks(),
 *    tmz_mzt_block_info(), tmz_v1conv_block(),
 * 3. export do MZT (klasický i UniCMT),
 * 4. přehrání celé pásky hráčem (tmz_player_play_next_budget()) se stejnou
 *    konfigurací jako emulátor MZ-800, včetně řídicích bloků (smyčky, skoky,
 *    volání sekvencí),
 * 5. přehrání jednotlivých bloků cestou v1.0 (tmz_player_play_block()
 *    s v1_convert = 0) při 44 100 Hz,
 * 6. převod souboru na místě (tmz_v1conv_file()) a nový export do MZT.
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování, úniky paměti
 * a zacyklení. Návratové kódy knihovny se nekontrolují.
 *
 * Výstup na stderr: chybová hlášení tzx, mztape, zxtape a mzcmt_* cíl vypíná
 * callbackem. Moduly tmz_blocks a tmz_player callback nastavit nedovolují
 * (statická proměnná bez setteru) a u poškozeného bloku píšou na stderr;
 * fuzzer je proto vhodné pouštět s -close_fd_mask=2.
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
#include "libs/mzf/mzf.h"
#include "libs/mztape/mztape.h"
#include "libs/zxtape/zxtape.h"
#include "libs/mzcmt_turbo/mzcmt_turbo.h"
#include "libs/mzcmt_fastipl/mzcmt_fastipl.h"
#include "libs/mzcmt_bsd/mzcmt_bsd.h"
#include "libs/mzcmt_fsk/mzcmt_fsk.h"
#include "libs/mzcmt_slow/mzcmt_slow.h"
#include "libs/mzcmt_direct/mzcmt_direct.h"
#include "libs/tmz/tmz.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_tlv.h"
#include "libs/tmz/tmz_mzfile.h"
#include "libs/tmz/tmz_part_fm.h"
#include "libs/tmz/tmz_part_manchester.h"
#include "libs/tmz/tmz_profile.h"
#include "libs/tmz/tmz_v1conv.h"
#include "libs/tmz/tmz_mzt.h"
#include "libs/tmz/tmz_player.h"


/** @brief Největší zpracovaný vstup v bajtech; větší jen zpomaluje. */
#define FUZZ_TMZ_MAX_INPUT          ( 256u * 1024u )

/**
 * @brief Vzorkovací frekvence přehrávání v emulátoru MZ-800 (Hz).
 *
 * Hodnota CMT_STREAM_RATE (src/emulator/hw-generic/cmt/cmt_clock.h) pro
 * MZ-800, tedy GDGCLK_REAL_BASE 17 734 475.
 */
#define FUZZ_TMZ_PLAY_RATE          17734475u

/** @brief Vzorkovací frekvence exportu do WAV (Hz). */
#define FUZZ_TMZ_WAV_RATE           44100u

/** @brief Výchozí časová základna částí bloku 0x46 bez TIMEBASE: takt CPU MZ-800 (Hz). */
#define FUZZ_TMZ_DEFAULT_TIMEBASE   3546895u

/** @brief Nejvýš streamů vygenerovaných na jeden vstup (obě přehrání dohromady). */
#define FUZZ_TMZ_MAX_STREAMS        96u

/**
 * @brief Nejvýš bajtů vygenerovaných streamů na jeden vstup.
 *
 * Délku signálu jednoho bloku API omezit nedovoluje (TMZ_PLAYER_MAX_BLOCK_PULSES,
 * TZX_GENERALIZED_MAX_PULSES a CMT_VSTREAM_MAX_BLOCK_SECONDS jsou konstanty
 * překladu); cíl po vyčerpání rozpočtu přehrávání ukončí.
 */
#define FUZZ_TMZ_MAX_STREAM_BYTES   ( 8u * 1024u * 1024u )

/** @brief Nejvýš pulzů přečtených zpět z jednoho vstreamu. */
#define FUZZ_TMZ_MAX_READ_PULSES    65536u

/** @brief Nejvýš volání hráče při přehrání pásky (i volání bez streamu: zastavení, chyba bloku). */
#define FUZZ_TMZ_MAX_PLAY_CALLS     256u


/**
 * @brief Rozpočet generování signálu pro jeden vstup.
 *
 * @invariant streams a bytes jen klesají; generuje se, dokud jsou obě nenulové.
 */
typedef struct st_FUZZ_TMZ_BUDGET {
    uint32_t streams;   /**< zbývající streamy */
    uint64_t bytes;     /**< zbývající bajty vygenerovaných streamů */
} st_FUZZ_TMZ_BUDGET;


/**
 * @brief Tichý error callback: knihovna nic nevypisuje.
 * @param func Jméno funkce (nepoužito).
 * @param line Řádek (nepoužito).
 * @param fmt Formátovací řetězec (nepoužito).
 */
static void fuzz_tmz_quiet_cb ( const char *func, int line, const char *fmt, ... ) {
    (void) func; (void) line; (void) fmt;
}


/**
 * @brief Tichý callback varování exportu do MZT.
 * @param user Data volajícího (nepoužito).
 * @param block_index Index bloku (nepoužito).
 * @param text Text varování (nepoužito).
 */
static void fuzz_tmz_warn_cb ( void *user, uint32_t block_index, const char *text ) {
    (void) user; (void) block_index; (void) text;
}


/**
 * @brief Tichý callback zápisu programu při exportu do MZT.
 * @param user Data volajícího (nepoužito).
 * @param block_index Index zdrojového bloku (nepoužito).
 * @param speed Příznak hlavičky CMTSPEED (nepoužito).
 */
static void fuzz_tmz_emit_cb ( void *user, uint32_t block_index, int speed ) {
    (void) user; (void) block_index; (void) speed;
}


/**
 * @brief Vypne chybová hlášení všech knihoven, které to dovolují.
 *
 * @post tzx, mztape, zxtape a mzcmt_* nepíšou na stderr. Moduly tmz_blocks,
 *       tmz_player, tmz_profile a cmt_stream vypnout nejdou.
 */
static void fuzz_tmz_quiet ( void ) {
    tzx_set_error_callback ( fuzz_tmz_quiet_cb );
    mztape_set_error_callback ( fuzz_tmz_quiet_cb );
    zxtape_set_error_callback ( fuzz_tmz_quiet_cb );
    mzcmt_turbo_set_error_callback ( fuzz_tmz_quiet_cb );
    mzcmt_fastipl_set_error_callback ( fuzz_tmz_quiet_cb );
    mzcmt_bsd_set_error_callback ( fuzz_tmz_quiet_cb );
    mzcmt_fsk_set_error_callback ( fuzz_tmz_quiet_cb );
    mzcmt_slow_set_error_callback ( fuzz_tmz_quiet_cb );
    mzcmt_direct_set_error_callback ( fuzz_tmz_quiet_cb );
}


/**
 * @brief Přečte první a poslední bajt oblasti, kterou knihovna označila za platnou.
 *
 * Parsery vracejí ukazatel do dat bloku a délku. Čtení obou konců ověří
 * (sanitizérem), že oblast opravdu leží v alokaci.
 *
 * @param p Začátek oblasti (smí být NULL při len 0).
 * @param len Délka oblasti v bajtech.
 * @return Součet obou bajtů (jen aby čtení nešlo odstranit optimalizací).
 */
static unsigned fuzz_tmz_touch ( const uint8_t *p, uint32_t len ) {
    if ( !p || len == 0 ) return 0;
    volatile unsigned sum = p[0];
    sum += p[len - 1];
    return sum;
}


/**
 * @brief Přečte vygenerovaný stream čtecími funkcemi a uvolní ho.
 *
 * Volá informační funkce a u vstreamu přečte pulzy od začátku (nejvýš
 * FUZZ_TMZ_MAX_READ_PULSES). Velikost dat streamu odečte z rozpočtu.
 *
 * @param stream Stream z hráče, nebo NULL (pak funkce nic nedělá).
 * @param budget Rozpočet vstupu.
 *
 * @post stream je uvolněný (cmt_stream_destroy()).
 */
static void fuzz_tmz_consume ( st_CMT_STREAM *stream, st_FUZZ_TMZ_BUDGET *budget ) {
    if ( !stream ) return;

    uint32_t size = cmt_stream_get_size ( stream );
    budget->bytes = ( budget->bytes > size ) ? budget->bytes - size : 0;
    if ( budget->streams ) budget->streams--;

    (void) cmt_stream_get_rate ( stream );
    (void) cmt_stream_get_length ( stream );
    (void) cmt_stream_get_count_scans ( stream );
    (void) cmt_stream_get_scantime ( stream );

    if ( stream->stream_type == CMT_STREAM_TYPE_VSTREAM && stream->str.vstream ) {
        st_CMT_VSTREAM *vs = stream->str.vstream;
        cmt_vstream_read_reset ( vs );
        uint64_t samples = 0;
        int value = 0;
        for ( uint32_t i = 0; i < FUZZ_TMZ_MAX_READ_PULSES; i++ ) {
            if ( EXIT_SUCCESS != cmt_vstream_read_pulse ( vs, &samples, &value ) ) break;
        }
    }

    cmt_stream_destroy ( stream );
}


/**
 * @brief Vytvoří kopii bloku s daty v nové alokaci přesné délky.
 *
 * Parsery bloků v1.0 převádějí pořadí bajtů přímo v datech bloku a smí se
 * volat jen jednou; emulátor je proto volá nad kopií (cmt_tmz_meta.c).
 * Alokace přesné délky navíc dovolí sanitizéru zachytit čtení za blokem.
 *
 * @param block Zdrojový blok (data != NULL, length > 0).
 * @param[out] copy Kopie hlavičky bloku s vlastními daty.
 * @return 1 = kopie vznikla (uvolnit free ( copy->data )), 0 = selhala alokace.
 */
static int fuzz_tmz_block_copy ( const st_TZX_BLOCK *block, st_TZX_BLOCK *copy ) {
    *copy = *block;
    copy->data = (uint8_t*) malloc ( block->length );
    if ( !copy->data ) return 0;
    memcpy ( copy->data, block->data, block->length );
    return 1;
}


/**
 * @brief Projde oblast TLV iterátorem a přečte hodnoty položek.
 *
 * @param area Začátek oblasti (NULL = prázdná).
 * @param length Délka oblasti v bajtech.
 *
 * Položka PROFILE_ARGS se navíc přečte parserem tmz_profile_args_parse().
 */
static void fuzz_tmz_walk_tlv ( const uint8_t *area, uint32_t length ) {
    (void) tmz_tlv_area_check ( area, length );

    st_TMZ_TLV_ITER it;
    st_TMZ_TLV tlv;
    tmz_tlv_iter_init ( &it, area, length );
    /* každá položka má aspoň 4 B hlavičky, smyčka skončí nejpozději po length / 4 krocích */
    while ( 1 == tmz_tlv_iter_next ( &it, &tlv ) ) {
        (void) fuzz_tmz_touch ( tlv.value, tlv.length );
        if ( tlv.tag == TMZ_TAG_PROFILE_ARGS ) {
            st_TMZ_PROFILE_ARGS args;
            (void) tmz_profile_args_parse ( (const char*) tlv.value, tlv.length, &args );
        }
    }
}


/**
 * @brief Rozebere blok 0x46 (MZ File): hlavička, tělo, TLV bloku a všechny části.
 *
 * Data bloku se nemění (tmz_mzfile_parse()), volá se proto nad původním
 * blokem. U částí rodiny FM a MANCHESTER dekóduje parametry generátoru
 * (tmz_part_fm_decode() volá i emulátor v cmt_tmz.c).
 *
 * @param block Blok s ID 0x46.
 */
static void fuzz_tmz_parse_mzfile ( const st_TZX_BLOCK *block ) {
    /* parametry mají pole kontextů, na zásobník je dávat nechceme (jako emulátor) */
    static st_MZCMT_FM_PARAMS fm;
    static st_MZCMT_MANCH_PARAMS manch;

    st_TMZ_MZFILE mf;
    if ( TZX_OK != tmz_mzfile_parse ( block, &mf ) ) return;

    (void) tmz_profile_find ( mf.profile_id );
    (void) fuzz_tmz_touch ( mf.header, TMZ_MZFILE_HEADER_SIZE );
    (void) fuzz_tmz_touch ( mf.body, mf.body_size );
    fuzz_tmz_walk_tlv ( mf.block_tlv, mf.block_tlv_length );

    for ( uint32_t i = 0; i < mf.part_count; i++ ) {
        const st_TMZ_PART *part = &mf.parts[i];
        (void) tmz_part_role_name ( part->role );
        (void) tmz_family_name ( part->family );

        uint32_t size = 0;
        en_TMZ_PART_ERROR perr = TMZ_PART_OK;
        const uint8_t *bytes = tmz_mzfile_part_data ( &mf, part, &size, &perr );
        (void) fuzz_tmz_touch ( bytes, size );
        (void) tmz_part_error_string ( perr );

        fuzz_tmz_walk_tlv ( part->tlv, part->tlv_length );

        st_TMZ_PART_COMMON common;
        if ( part->family == TMZ_FAMILY_FM ) {
            if ( TMZ_PART_OK == tmz_part_fm_decode ( part->tlv, part->tlv_length, FUZZ_TMZ_DEFAULT_TIMEBASE, &fm, &common ) ) {
                st_TMZ_READER_MARGINS margins;
                (void) tmz_part_fm_check_reader ( &fm, &common, FUZZ_TMZ_WAV_RATE, &margins );
                (void) tmz_part_fm_check_reader ( &fm, &common, 0, &margins );
            }
        } else if ( part->family == TMZ_FAMILY_MANCHESTER ) {
            (void) tmz_part_manchester_decode ( part->tlv, part->tlv_length, FUZZ_TMZ_DEFAULT_TIMEBASE, &manch, &common );
        }
    }

    tmz_mzfile_free ( &mf );
}


/**
 * @brief Rozebere blok v1.0 (0x40 až 0x45) parserem nad kopií dat.
 *
 * @param block Blok s ID 0x40 až 0x45 a neprázdnými daty.
 *
 * Parser dostane kopii v alokaci přesné délky; po úspěchu se přečte oblast
 * dat, kterou vrátil (tělo, zavaděč, kusy BSD).
 */
static void fuzz_tmz_parse_v1 ( const st_TZX_BLOCK *block ) {
    st_TZX_BLOCK copy;
    if ( !fuzz_tmz_block_copy ( block, &copy ) ) return;

    en_TZX_ERROR err = TZX_OK;
    uint8_t *payload = NULL;

    switch ( block->id ) {
        case TMZ_BLOCK_ID_MZ_STANDARD_DATA:
        {
            st_TMZ_MZ_STANDARD_DATA *d = tmz_block_parse_mz_standard ( &copy, &payload, &err );
            if ( d ) (void) fuzz_tmz_touch ( payload, d->body_size );
            break;
        }
        case TMZ_BLOCK_ID_MZ_TURBO_DATA:
        {
            st_TMZ_MZ_TURBO_DATA *d = tmz_block_parse_mz_turbo ( &copy, &payload, &err );
            if ( d ) (void) fuzz_tmz_touch ( payload, d->body_size );
            break;
        }
        case TMZ_BLOCK_ID_MZ_EXTRA_BODY:
        {
            st_TMZ_MZ_EXTRA_BODY *d = tmz_block_parse_mz_extra_body ( &copy, &payload, &err );
            if ( d ) (void) fuzz_tmz_touch ( payload, d->body_size );
            break;
        }
        case TMZ_BLOCK_ID_MZ_MACHINE_INFO:
        {
            st_TMZ_MZ_MACHINE_INFO *d = tmz_block_parse_mz_machine_info ( &copy, &err );
            if ( d ) (void) fuzz_tmz_touch ( (const uint8_t*) d, (uint32_t) sizeof ( *d ) );
            break;
        }
        case TMZ_BLOCK_ID_MZ_LOADER:
        {
            st_TMZ_MZ_LOADER *d = tmz_block_parse_mz_loader ( &copy, &payload, &err );
            if ( d ) (void) fuzz_tmz_touch ( payload, d->loader_size );
            break;
        }
        case TMZ_BLOCK_ID_MZ_BASIC_DATA:
        {
            st_TMZ_MZ_BASIC_DATA *d = tmz_block_parse_mz_basic_data ( &copy, &payload, &err );
            if ( d ) (void) fuzz_tmz_touch ( payload, (uint32_t) d->chunk_count * TMZ_BASIC_CHUNK_SIZE );
            break;
        }
        default:
            break;
    }
    (void) tzx_error_string ( err );

    free ( copy.data );
}


/**
 * @brief Rozebere jeden blok všemi čtecími funkcemi knihovny tmz.
 *
 * @param block Blok načteného souboru (nemění se).
 * @param v1cfg Nastavení převodu v1.0 na 0x46.
 */
static void fuzz_tmz_parse_block ( const st_TZX_BLOCK *block, const st_TMZ_V1CONV_CONFIG *v1cfg ) {
    (void) tmz_block_id_name ( block->id );
    if ( !tmz_block_is_mz_extension ( block->id ) ) return;
    /* prázdný blok parsery odmítají hned na vstupu, není co zkoumat */
    if ( !block->data || block->length == 0 ) return;

    if ( block->id == TMZ_BLOCK_ID_MZ_FILE ) {
        fuzz_tmz_parse_mzfile ( block );
    } else {
        fuzz_tmz_parse_v1 ( block );
    }

    /* MZF z bloku: u 0x40 a 0x41 převádí pořadí bajtů v datech, proto kopie */
    if ( block->id == TMZ_BLOCK_ID_MZ_STANDARD_DATA || block->id == TMZ_BLOCK_ID_MZ_TURBO_DATA
         || block->id == TMZ_BLOCK_ID_MZ_FILE ) {
        st_TZX_BLOCK copy;
        if ( fuzz_tmz_block_copy ( block, &copy ) ) {
            en_TZX_ERROR err = TZX_OK;
            st_MZF *mzf = tmz_block_to_mzf ( &copy, &err );
            if ( mzf ) {
                (void) fuzz_tmz_touch ( mzf->body, mzf->body_size );
                mzf_free ( mzf );
            }
            free ( copy.data );
        }
    }

    /* kusy BSD / BRD (zdroj se nemění) */
    if ( block->id == TMZ_BLOCK_ID_MZ_BASIC_DATA || block->id == TMZ_BLOCK_ID_MZ_FILE ) {
        st_MZF_HEADER hdr;
        uint8_t *chunks = NULL;
        uint16_t count = 0;
        if ( EXIT_SUCCESS == tmz_block_bsd_chunks ( block, &hdr, &chunks, &count ) ) {
            (void) fuzz_tmz_touch ( chunks, (uint32_t) count * TMZ_BASIC_CHUNK_SIZE );
        }
        free ( chunks );
    }

    /* MZF a rychlost pro export do MZT */
    st_TMZ_MZT_BLOCK_INFO info;
    if ( 1 == tmz_mzt_block_info ( block, &info ) ) {
        (void) fuzz_tmz_touch ( info.body, info.body_size );
        tmz_mzt_block_info_free ( &info );
    }

    /* převod bloku v1.0 na 0x46 (vstup se nemění) */
    st_TZX_BLOCK *conv = NULL;
    en_TMZ_V1CONV_RESULT r = tmz_v1conv_block ( block, v1cfg, &conv );
    (void) tmz_v1conv_result_string ( r );
    if ( conv ) {
        (void) fuzz_tmz_touch ( conv->data, conv->length );
        tmz_block_free ( conv );
    }
}


/**
 * @brief Vyexportuje soubor do MZT v obou variantách a výstup uvolní.
 * @param file Načtený soubor (nemění se).
 */
static void fuzz_tmz_export_mzt ( const st_TZX_FILE *file ) {
    static const en_TMZ_MZT_MODE modes[] = { TMZ_MZT_CLASSIC, TMZ_MZT_UNICMT };
    for ( size_t i = 0; i < sizeof ( modes ) / sizeof ( modes[0] ); i++ ) {
        uint8_t *out = NULL;
        uint32_t out_size = 0;
        if ( EXIT_SUCCESS == tmz_mzt_export ( file, modes[i], &out, &out_size, fuzz_tmz_warn_cb, NULL ) ) {
            (void) fuzz_tmz_touch ( out, out_size );
        }
        free ( out );

        out = NULL;
        out_size = 0;
        if ( EXIT_SUCCESS == tmz_mzt_export_traced ( file, modes[i], &out, &out_size, fuzz_tmz_warn_cb, fuzz_tmz_emit_cb, NULL ) ) {
            (void) fuzz_tmz_touch ( out, out_size );
        }
        free ( out );
    }
}


/**
 * @brief Přehraje pásku hráčem tak, jak ji hraje emulátor MZ-800.
 *
 * Konfigurace podle cmt_tmz.c: vstream, vzorkovací frekvence emulátoru,
 * v1_convert = 1. Jeden rozpočet iterací TMZ_PLAYER_MAX_ITERATIONS je
 * společný pro všechna volání. Po zastavení pásky (Pause 0, 0x2A) a po bloku,
 * který přehrát nejde, se pokračuje dalším blokem.
 *
 * @param file Načtený soubor (nemění se).
 * @param budget Rozpočet vstupu.
 */
static void fuzz_tmz_play_tape ( const st_TZX_FILE *file, st_FUZZ_TMZ_BUDGET *budget ) {
    st_TMZ_PLAYER_CONFIG cfg;
    tmz_player_config_init ( &cfg );
    cfg.sample_rate = FUZZ_TMZ_PLAY_RATE;
    cfg.stream_type = CMT_STREAM_TYPE_VSTREAM;
    cfg.v1_convert = 1;

    st_TMZ_PLAYER_STATE st;
    tmz_player_state_init ( &st, file, &cfg );

    uint32_t iterations = TMZ_PLAYER_MAX_ITERATIONS;
    for ( uint32_t call = 0; call < FUZZ_TMZ_MAX_PLAY_CALLS; call++ ) {
        if ( budget->streams == 0 || budget->bytes == 0 ) break;
        en_TMZ_PLAYER_ERROR err = TMZ_PLAYER_OK;
        st_CMT_STREAM *stream = tmz_player_play_next_budget ( &st, &iterations, &err );
        (void) tmz_player_error_string ( err );
        (void) tmz_player_state_stopped ( &st );
        fuzz_tmz_consume ( stream, budget );
        if ( tmz_player_state_finished ( &st ) ) break;
    }
}


/**
 * @brief Přehraje bloky jednotlivě cestou v1.0 při frekvenci exportu do WAV.
 *
 * tmz_player_play_block() s v1_convert = 0 hraje bloky 0x40 a 0x41 přímo
 * knihovnami mztape a mzcmt_*; při přehrání pásky (v1_convert = 1) se tato
 * cesta použije jen u nepřevoditelných bloků.
 *
 * @param file Načtený soubor (nemění se).
 * @param budget Rozpočet vstupu.
 */
static void fuzz_tmz_play_blocks ( const st_TZX_FILE *file, st_FUZZ_TMZ_BUDGET *budget ) {
    st_TMZ_PLAYER_CONFIG cfg;
    tmz_player_config_init ( &cfg );
    cfg.sample_rate = FUZZ_TMZ_WAV_RATE;
    cfg.stream_type = CMT_STREAM_TYPE_VSTREAM;
    cfg.v1_convert = 0;

    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        if ( budget->streams == 0 || budget->bytes == 0 ) break;
        /* bloky TZX už hrálo přehrání pásky stejným generátorem */
        if ( !tmz_block_is_mz_extension ( file->blocks[i].id ) ) continue;
        en_TMZ_PLAYER_ERROR err = TMZ_PLAYER_OK;
        fuzz_tmz_consume ( tmz_player_play_block ( &file->blocks[i], &cfg, &err ), budget );
    }
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru TMZ (nebo TZX).
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    st_HANDLER h;
    if ( size > FUZZ_TMZ_MAX_INPUT ) return 0;

    fuzz_tmz_quiet ();

    if ( !fuzz_open_memory ( &h, data, size ) ) return 0;
    en_TZX_ERROR err = TZX_OK;
    st_TZX_FILE *file = tzx_load ( &h, &err );
    /* tzx_load() si data bloků zkopíroval, handler už není potřeba */
    generic_driver_close ( &h );
    if ( !file ) return 0;

    (void) tmz_header_is_tmz ( &file->header );
    (void) tzx_header_is_tzx ( &file->header );

    st_TMZ_V1CONV_CONFIG v1cfg;
    tmz_v1conv_config_init ( &v1cfg );

    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        fuzz_tmz_parse_block ( &file->blocks[i], &v1cfg );
    }

    fuzz_tmz_export_mzt ( file );

    st_FUZZ_TMZ_BUDGET budget = { FUZZ_TMZ_MAX_STREAMS, FUZZ_TMZ_MAX_STREAM_BYTES };
    fuzz_tmz_play_tape ( file, &budget );
    fuzz_tmz_play_blocks ( file, &budget );

    /* převod na místě mění soubor, proto až nakonec; výchozí alokátory tzx zůstávají */
    st_TMZ_V1CONV_REPORT rep;
    (void) tmz_v1conv_file ( file, &v1cfg, &rep );
    fuzz_tmz_export_mzt ( file );

    tzx_free ( file );
    return 0;
}
