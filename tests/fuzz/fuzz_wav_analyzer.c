/**
 * @file   fuzz_wav_analyzer.c
 * @brief  Fuzzovací cíl: analýza kazetové nahrávky ve WAV knihovnou wav_analyzer.
 *
 * Vstup je obsah souboru WAV. Cíl ho otevře nad paměťovým driverem s pevnou
 * velikostí a zavolá wav_analyzer_analyze(): rozbor hlavičky, předzpracování
 * (výběr kanálu, stejnosměrná složka, horní propust, normalizace), extrakci
 * pulzů (průchod nulou nebo Schmittův obvod), hledání zaváděcích tónů,
 * histogram, klasifikaci a dekodéry (NORMAL FM, TURBO, FASTIPL, BSD,
 * CPM-TAPE, FSK, SLOW, DIRECT, ZX). Výsledek pak celý přečte a uvolní.
 *
 * Konfigurace vychází z wav_analyzer_config_default() a několik voleb se
 * odvodí z POSLEDNÍHO bajtu vstupu (začátek souboru je hlavička RIFF, její
 * bajty použít nejde). Bajt zůstává součástí souboru, vstup je tedy pořád
 * celý soubor WAV. Jeden vstup = jedna analýza.
 *
 * Emulátor sám wav_analyzer_analyze() nevolá (WAV převádí na pulzy vlastním
 * importem a volá wav_analyzer_analyze_pulses(), viz fuzz_wav_pulses.c);
 * funkce je veřejné API knihovny sdílené s TapeMZ a jediná cesta k
 * předzpracování a extrakci pulzů.
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování, úniky paměti
 * a zacyklení. Návratové kódy se nekontrolují.
 *
 * @note Knihovna při chybě hlavičky a při chybě CRC tiskne na stderr i bez
 *       volby verbose (wav_analyzer.c, wav_decode_fm.c, wav_decode_turbo.c);
 *       vypnout to nejde. Cíl stderr nepřesměrovává, schoval by tím i hlášení
 *       sanitizéru.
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
#include <stdio.h>

#include "fuzz_util.h"
#include "libs/wav/wav.h"
#include "libs/wav_analyzer/wav_analyzer.h"


/**
 * @brief Největší vstup v bajtech.
 *
 * Nejmenší skutečné nahrávky NORMAL, TURBO a FASTIPL mají 300 až 480 KB
 * (8 bitů, 44,1 kHz), proto je mez nad obvyklých 256 KB.
 */
#define FUZZ_WAV_ANALYZER_MAX_INPUT     ( 512u * 1024u )

/**
 * @brief Největší velikost dat (počet rámců x velikost rámce) podle hlavičky, se kterou se analýza pustí.
 *
 * wav_preprocess_load_samples() alokuje celý chunk "data" podle čísla
 * z hlavičky dřív, než zjistí, že v souboru tolik dat není (až 4 GB).
 * libFuzzer takovou alokaci hlásí jako nález (-malloc_limit_mb) a každý
 * další běh by skončil na ní. Soubory s větším údajem se proto přeskočí;
 * useknutý chunk "data" do této meze se analyzuje dál.
 */
#define FUZZ_WAV_ANALYZER_MAX_DECLARED  ( 64u * 1024u * 1024u )


/**
 * @brief Sestaví konfiguraci analyzéru z jednoho bajtu.
 *
 * @param[out] cfg Konfigurace (přepíše se celá).
 * @param sel Volič: bit 0 režim pulzů (0 průchod nulou, 1 Schmitt),
 *            bit 1 obrácená polarita, bity 2 a 3 kanál (0 levý, 1 pravý,
 *            2 a 3 automaticky), bit 4 bez předzpracování (stejnosměrná
 *            složka, propust, normalizace vypnuté), bit 5 obnova (recover_bsd,
 *            recover_body, recover_header), bit 6 keep_unknown, bit 7 širší
 *            tolerance (0.35) a širší pásmo Schmittova obvodu (+-0.3).
 *
 * Všechny hodnoty leží v dokumentovaných mezích (tolerance 0.02 až 0.35,
 * schmitt_high > schmitt_low). verbose zůstává 0, min_leader_pulses,
 * highpass_alpha a histogram_bin_width výchozí.
 */
static void fuzz_wav_analyzer_config ( st_WAV_ANALYZER_CONFIG *cfg, uint8_t sel ) {
    wav_analyzer_config_default ( cfg );
    cfg->pulse_mode = ( sel & 0x01 ) ? WAV_PULSE_MODE_SCHMITT_TRIGGER : WAV_PULSE_MODE_ZERO_CROSSING;
    cfg->polarity = ( sel & 0x02 ) ? WAV_SIGNAL_POLARITY_INVERTED : WAV_SIGNAL_POLARITY_NORMAL;
    switch ( ( sel >> 2 ) & 0x03 ) {
        case 0: cfg->channel = WAV_CHANNEL_LEFT; break;
        case 1: cfg->channel = WAV_CHANNEL_RIGHT; break;
        default: cfg->channel = WAV_CHANNEL_AUTO; break;
    }
    if ( sel & 0x10 ) {
        cfg->enable_dc_offset = 0;
        cfg->enable_highpass = 0;
        cfg->enable_normalize = 0;
    }
    if ( sel & 0x20 ) {
        cfg->recover_bsd = 1;
        cfg->recover_body = 1;
        cfg->recover_header = 1;
    }
    cfg->keep_unknown = ( sel & 0x40 ) ? 1 : 0;
    if ( sel & 0x80 ) {
        cfg->tolerance = WAV_ANALYZER_MAX_TOLERANCE;
        cfg->schmitt_high = 0.3;
        cfg->schmitt_low = -0.3;
    }
}


/**
 * @brief Přečte celý výsledek analýzy (všechna pole, na která ukazuje).
 *
 * @param res Výsledek po wav_analyzer_analyze(); smí být prázdný (vynulovaný).
 * @return Součet přečtených bajtů (aby čtení nešlo odstranit optimalizací).
 *
 * Projde těla souborů MZF, data TAP, surové bloky a seznam zaváděcích
 * tónů v délkách, které výsledek hlásí; nesoulad délky a alokace zachytí
 * sanitizér. Pro každý bajt těla se zeptá na původ
 * (wav_analyzer_byte_source()), včetně indexu za koncem těla (dokumentovaně
 * vrací WAV_BYTE_UNKNOWN). Výsledek nemění.
 */
static uint32_t fuzz_wav_analyzer_walk_result ( const st_WAV_ANALYZER_RESULT *res ) {
    uint32_t sum = 0;

    for ( uint32_t i = 0; i < res->file_count; i++ ) {
        const st_WAV_ANALYZER_FILE_RESULT *f = &res->files[i];
        if ( f->mzf ) {
            for ( size_t k = 0; k < sizeof ( f->mzf->header ); k++ ) sum += ( (const uint8_t*) &f->mzf->header )[k];
            if ( f->mzf->body ) {
                for ( uint32_t k = 0; k < f->mzf->body_size; k++ ) sum += f->mzf->body[k];
            }
            for ( uint32_t k = 0; k < f->mzf->body_size; k++ ) sum += (uint32_t) wav_analyzer_byte_source ( f, k );
            sum += (uint32_t) wav_analyzer_byte_source ( f, f->mzf->body_size );
        }
        if ( f->tap_data ) {
            for ( uint32_t k = 0; k < f->tap_data_size; k++ ) sum += f->tap_data[k];
        }
        sum += (uint32_t) wav_analyzer_byte_source ( f, 0 );
        sum += ( wav_tape_format_name ( f->format ) != NULL );
        sum += ( wav_speed_class_name ( f->speed_class ) != NULL );
        sum += ( wav_recovery_status_string ( f->recovery_status ) != NULL );
        sum += f->leader.pulse_count + f->header_leader_pulse + f->consumed_until_pulse;
    }

    for ( uint32_t i = 0; i < res->raw_block_count; i++ ) {
        const st_WAV_ANALYZER_RAW_BLOCK *rb = &res->raw_blocks[i];
        if ( rb->data ) {
            for ( uint32_t k = 0; k < rb->data_size; k++ ) sum += rb->data[k];
        }
        sum += rb->pulse_start + rb->pulse_end + rb->used_bits_last;
    }

    for ( uint32_t i = 0; i < res->leaders.count; i++ ) {
        sum += res->leaders.leaders[i].start_index + res->leaders.leaders[i].pulse_count;
    }
    sum += res->total_pulses + res->pulse_stats.count;
    return sum;
}


/**
 * @brief Zjistí, jestli hlavička hlásí víc dat, než kolik cíl dovolí analyzovat.
 *
 * @param h Otevřený handler se souborem.
 * @return 1 = přeskočit (viz FUZZ_WAV_ANALYZER_MAX_DECLARED), 0 = analyzovat
 *         (také když hlavičku nejde přečíst; odmítne ji pak analyzér sám).
 */
static int fuzz_wav_analyzer_too_big ( st_HANDLER *h ) {
    st_WAV_SIMPLE_HEADER *sh = wav_simple_header_new_from_handler ( h, NULL );
    if ( !sh ) return 0;
    uint64_t declared = (uint64_t) sh->blocks * sh->block_size;
    wav_simple_header_destroy ( sh );
    return declared > FUZZ_WAV_ANALYZER_MAX_DECLARED;
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru WAV; poslední bajt zároveň volí konfiguraci.
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    st_HANDLER h;
    if ( size > FUZZ_WAV_ANALYZER_MAX_INPUT ) return 0;
    if ( !fuzz_open_memory ( &h, data, size ) ) return 0;

    if ( !fuzz_wav_analyzer_too_big ( &h ) ) {
        st_WAV_ANALYZER_CONFIG cfg;
        fuzz_wav_analyzer_config ( &cfg, data[size - 1] );

        st_WAV_ANALYZER_RESULT res;
        memset ( &res, 0, sizeof ( res ) );
        (void) wav_analyzer_analyze ( &h, &cfg, &res );

        /* i při chybě smí výsledek něco vlastnit; přečíst a uvolnit vždy */
        volatile uint32_t sum = fuzz_wav_analyzer_walk_result ( &res );
        (void) sum;
        wav_analyzer_result_destroy ( &res );
    }

    generic_driver_close ( &h );
    return 0;
}
