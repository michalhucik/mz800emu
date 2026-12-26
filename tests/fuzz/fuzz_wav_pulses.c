/**
 * @file   fuzz_wav_pulses.c
 * @brief  Fuzzovací cíl: analýza kazetového záznamu zadaného posloupností pulzů.
 *
 * Vstup není WAV, ale zhuštěný zápis délek pulzů (půlvln). Cíl z něj sestaví
 * st_WAV_PULSE_SEQUENCE stejně jako emulátor (cmt_tmz_analyze.c,
 * cmt_tmz_record.c: délka ve vzorcích, délka v us = vzorky * 1e6 / frekvence,
 * úroveň se střídá od první úrovně) a zavolá wav_analyzer_analyze_pulses()
 * nebo wav_analyzer_observe_pulses(). Fuzzer se tak dostane k hledání
 * zaváděcích tónů, klasifikaci a dekodérům (NORMAL FM, TURBO, FASTIPL, BSD,
 * CPM-TAPE, FSK, SLOW, DIRECT, ZX) přímo, bez hlavičky WAV a bez vzorků.
 *
 * Formát vstupu:
 *  - bajt 0: bity 0 až 2 index vzorkovací frekvence (s_rates), bit 3 první
 *    úroveň, bit 4 recover_header, bit 5 recover_body, bit 6 recover_bsd,
 *    bit 7 keep_unknown;
 *  - bajt 1: bity 0 až 2 index tolerance (s_tolerances), bit 3 volání
 *    s pozorovatelem (wav_analyzer_observe_pulses()), ostatní bity bez významu;
 *  - dál příkazy:
 *    - 01h až FDh: jeden pulz této délky ve vzorcích,
 *    - 00h: jeden pulz nulové délky (analyzér ho podle kontraktu vynechá),
 *    - FEh lo hi: jeden pulz délky lo + 256 * hi vzorků,
 *    - FFh n L: pulz délky L vzorků opakovaný ( n + 1 ) * 16 krát (zaváděcí
 *      tón; výchozí nejmenší délka tónu je 500 pulzů).
 *    Neúplný příkaz na konci vstupu se zahodí.
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování, úniky paměti
 * a zacyklení. Návratové kódy se nekontrolují.
 *
 * @note Dekodéry při chybě CRC tisknou na stderr i bez volby verbose
 *       (wav_decode_fm.c, wav_decode_turbo.c); vypnout to nejde. Cíl stderr
 *       nepřesměrovává, schoval by tím i hlášení sanitizéru.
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

#include "libs/wav_analyzer/wav_analyzer.h"


/** @brief Největší vstup v bajtech. */
#define FUZZ_WAV_PULSES_MAX_INPUT       ( 64u * 1024u )

/** @brief Nejvyšší počet pulzů sestavené posloupnosti (opakování ho jinak násobí až 1365x). */
#define FUZZ_WAV_PULSES_MAX_PULSES      200000u

/**
 * @brief Nejvyšší součet délek ve vzorcích, se kterým se zapne keep_unknown.
 *
 * Surový blok má 1 bit na vzorek nedekódovaného úseku a alokuje se celý
 * (poznámka u wav_analyzer_analyze_pulses()); 16 milionů vzorků = 2 MB.
 */
#define FUZZ_WAV_PULSES_MAX_RAW_SAMPLES 16000000u


/**
 * @brief Vzorkovací frekvence volené bajtem 0 (Hz).
 *
 * Běžné frekvence WAV a 17 721 600 Hz, kterou jako horní příklad uvádí
 * dokumentace wav_analyzer_analyze_pulses() (záznam emulátoru s přesností
 * na takt).
 */
static const uint32_t s_rates[8] = { 44100u, 48000u, 22050u, 96000u, 8000u, 192000u, 17721600u, 1000000u };

/** @brief Tolerance zaváděcího tónu volené bajtem 1; všechny v mezích 0.02 až 0.35, index 0 je výchozí. */
static const double s_tolerances[8] = { 0.20, 0.02, 0.05, 0.10, 0.15, 0.25, 0.30, 0.35 };


/**
 * @brief Stav pozorovatele zaváděcích tónů.
 *
 * @invariant calls je počet volání pozorovatele od vynulování.
 */
typedef struct st_FUZZ_WAV_PULSES_OBS {
    uint32_t calls;     /**< počet volání */
    uint32_t added;     /**< součet přidaných souborů */
    uint32_t last;      /**< index posledního oznámeného tónu */
} st_FUZZ_WAV_PULSES_OBS;


/**
 * @brief Pozorovatel průchodu zaváděcími tóny, jen počítá.
 *
 * @param context Ukazatel na st_FUZZ_WAV_PULSES_OBS.
 * @param index Index tónu.
 * @param outcome Rozhodnutí hlavního průchodu.
 * @param error Návratový kód dekodéru.
 * @param added Počet přidaných souborů.
 *
 * Nemění analyzovaná data a nevstupuje znovu do analyzéru (kontrakt
 * WAV_LEADER_OBSERVER).
 */
static void fuzz_wav_pulses_observer ( void *context, uint32_t index, en_WAV_LEADER_OUTCOME outcome,
                                       en_WAV_ANALYZER_ERROR error, uint32_t added ) {
    st_FUZZ_WAV_PULSES_OBS *o = (st_FUZZ_WAV_PULSES_OBS*) context;
    (void) outcome;
    (void) wav_analyzer_error_string ( error );
    o->calls++;
    o->added += added;
    o->last = index;
}


/**
 * @brief Přidá pulzy dané délky na konec posloupnosti.
 *
 * @param seq Posloupnost s alokovaným polem (capacity FUZZ_WAV_PULSES_MAX_PULSES).
 * @param samples Délka jednoho pulzu ve vzorcích (0 = pulz bez délky).
 * @param repeat Počet pulzů.
 * @param first_level Úroveň pulzu s indexem 0 (0 nebo 1).
 * @param[in,out] total Součet délek ve vzorcích.
 *
 * Délka v us a úroveň se počítají stejně jako v emulátoru
 * (cmt_tmz_analyze.c): us = vzorky * 1e6 / frekvence, úroveň
 * first_level ^ (index & 1). Co se nevejde do kapacity, se zahodí.
 *
 * @pre seq->sample_rate > 0, seq->count <= seq->capacity.
 */
static void fuzz_wav_pulses_push ( st_WAV_PULSE_SEQUENCE *seq, uint32_t samples, uint32_t repeat,
                                   int first_level, uint64_t *total ) {
    for ( uint32_t r = 0; r < repeat && seq->count < seq->capacity; r++ ) {
        st_WAV_PULSE *p = &seq->pulses[seq->count];
        p->duration_samples = samples;
        p->duration_us = (double) samples * 1000000.0 / (double) seq->sample_rate;
        p->level = ( first_level ^ (int) ( seq->count & 1u ) ) & 1;
        seq->count++;
        *total += samples;
    }
}


/**
 * @brief Vyloží příkazy vstupu jako pulzy (formát v popisu souboru).
 *
 * @param seq Prázdná posloupnost s alokovaným polem a nastavenou frekvencí.
 * @param data Příkazy (bez dvou bajtů hlavičky).
 * @param size Počet bajtů příkazů.
 * @param first_level Úroveň prvního pulzu (0 nebo 1).
 * @return Součet délek všech pulzů ve vzorcích.
 */
static uint64_t fuzz_wav_pulses_build ( st_WAV_PULSE_SEQUENCE *seq, const uint8_t *data, size_t size, int first_level ) {
    uint64_t total = 0;
    size_t i = 0;
    while ( i < size && seq->count < seq->capacity ) {
        uint8_t b = data[i++];
        if ( b == 0xff ) {
            if ( size - i < 2 ) break;
            uint32_t repeat = ( (uint32_t) data[i] + 1u ) * 16u;
            uint32_t samples = data[i + 1];
            i += 2;
            fuzz_wav_pulses_push ( seq, samples, repeat, first_level, &total );
        } else if ( b == 0xfe ) {
            if ( size - i < 2 ) break;
            uint32_t samples = (uint32_t) data[i] | ( (uint32_t) data[i + 1] << 8 );
            i += 2;
            fuzz_wav_pulses_push ( seq, samples, 1, first_level, &total );
        } else {
            fuzz_wav_pulses_push ( seq, b, 1, first_level, &total );
        }
    }
    return total;
}


/**
 * @brief Přečte celý výsledek analýzy (všechna pole, na která ukazuje).
 *
 * @param res Výsledek po analýze; smí být prázdný (vynulovaný).
 * @return Součet přečtených bajtů (aby čtení nešlo odstranit optimalizací).
 *
 * Projde těla souborů MZF, data TAP, surové bloky a seznam zaváděcích
 * tónů v délkách, které výsledek hlásí; nesoulad délky a alokace zachytí
 * sanitizér. Pro každý bajt těla se zeptá na původ
 * (wav_analyzer_byte_source()), včetně indexu za koncem těla (dokumentovaně
 * vrací WAV_BYTE_UNKNOWN). Výsledek nemění.
 */
static uint32_t fuzz_wav_pulses_walk_result ( const st_WAV_ANALYZER_RESULT *res ) {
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
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Dva bajty voleb a příkazy pulzů (formát v popisu souboru).
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size < 3 || size > FUZZ_WAV_PULSES_MAX_INPUT ) return 0;

    uint8_t opt0 = data[0];
    uint8_t opt1 = data[1];

    st_WAV_PULSE_SEQUENCE seq;
    memset ( &seq, 0, sizeof ( seq ) );
    seq.pulses = (st_WAV_PULSE*) malloc ( (size_t) FUZZ_WAV_PULSES_MAX_PULSES * sizeof ( st_WAV_PULSE ) );
    if ( !seq.pulses ) return 0;
    seq.capacity = FUZZ_WAV_PULSES_MAX_PULSES;
    seq.sample_rate = s_rates[opt0 & 0x07];

    uint64_t total = fuzz_wav_pulses_build ( &seq, data + 2, size - 2, ( opt0 >> 3 ) & 1 );

    st_WAV_ANALYZER_CONFIG cfg;
    wav_analyzer_config_default ( &cfg );   /* verbose 0 */
    cfg.tolerance = s_tolerances[opt1 & 0x07];
    cfg.recover_header = ( opt0 & 0x10 ) ? 1 : 0;
    cfg.recover_body = ( opt0 & 0x20 ) ? 1 : 0;
    cfg.recover_bsd = ( opt0 & 0x40 ) ? 1 : 0;
    cfg.keep_unknown = ( ( opt0 & 0x80 ) && total <= FUZZ_WAV_PULSES_MAX_RAW_SAMPLES ) ? 1 : 0;

    st_WAV_ANALYZER_RESULT res;
    memset ( &res, 0, sizeof ( res ) );
    st_FUZZ_WAV_PULSES_OBS obs = { 0, 0, 0 };
    if ( opt1 & 0x08 ) {
        (void) wav_analyzer_observe_pulses ( &seq, &cfg, &res, fuzz_wav_pulses_observer, &obs );
    } else {
        (void) wav_analyzer_analyze_pulses ( &seq, &cfg, &res );
    }

    /* při chybě je výsledek vynulovaný; přečíst a uvolnit jde vždy */
    volatile uint32_t sum = fuzz_wav_pulses_walk_result ( &res ) + obs.calls + obs.added + obs.last;
    (void) sum;
    wav_analyzer_result_destroy ( &res );
    free ( seq.pulses );
    return 0;
}
