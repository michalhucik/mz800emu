/**
 * @file   fuzz_dsk.c
 * @brief  Fuzzovací cíl: čtení obrazu diskety DSK knihovnou dsk.
 *
 * Vstup je obsah souboru DSK. Cíl ho otevře stejně jako řadič disket
 * emulátoru (paměťový driver s pevnou velikostí) a projde čtecí cesty:
 * geometrii, hlavičky, všechny stopy a sektory, kontrolu, diagnostiku,
 * rozpoznání formátu a nakonec opravu (zapisuje do kopie v paměti).
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování a zacyklení.
 * Návratové kódy knihovny se nekontrolují, poškozený obraz smí odmítnout.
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
#include "libs/dsk/dsk.h"
#include "libs/dsk/dsk_tools.h"


/**
 * @brief Callback průchodu stop, jen počítá.
 * @return 0 (pokračovat).
 */
static int fuzz_dsk_track_cb ( st_HANDLER *h, uint8_t abstrack, const st_DSK_SHORT_TRACK_INFO *tinfo, void *user_data ) {
    (void) h; (void) abstrack; (void) tinfo;
    ( *(unsigned*) user_data )++;
    return 0;
}


/**
 * @brief Projde všechny stopy a sektory čtecími funkcemi.
 *
 * @param h Otevřený handler obrazu.
 *
 * Stopy se zkoušejí v celém rozsahu čísla (0 až 255), protože řadič může
 * hlavu poslat i za konec obrazu a knihovna to musí odmítnout sama.
 */
static void fuzz_dsk_read_all ( st_HANDLER *h ) {
    /* buffer přesně pro největší sektor; přepis za něj zachytí sanitizér */
    uint8_t *buf = (uint8_t*) malloc ( DSK_MAX_SECTOR_SIZE );
    if ( !buf ) return;

    for ( unsigned t = 0; t < 256; t++ ) {
        st_DSK_SHORT_TRACK_INFO tinfo;
        if ( EXIT_SUCCESS != dsk_read_short_track_info ( h, NULL, (uint8_t) t, &tinfo ) ) continue;

        for ( unsigned s = 0; s < tinfo.sectors && s < DSK_MAX_SECTORS; s++ ) {
            uint32_t offset = 0;
            uint16_t ssize = 0;
            uint8_t id = tinfo.sinfo[s];
            if ( EXIT_SUCCESS == dsk_read_short_sector_info ( h, NULL, NULL, (uint8_t) t, id, &offset, &ssize ) ) {
                (void) dsk_read_sector ( h, (uint8_t) t, id, buf );
                (void) dsk_read_sector_sized ( h, (uint8_t) t, id, buf, 256 );
            }
        }
        /* sektor, který na stopě nejspíš není */
        (void) dsk_read_sector ( h, (uint8_t) t, 0xf7, buf );

        st_DSK_TRACK_HEADER_INFO thinfo;
        (void) dsk_tools_read_track_header_info ( h, (uint8_t) t, &thinfo );
    }
    free ( buf );
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru DSK.
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    st_HANDLER h;
    /* skutečné diskety mají do 1 MB; větší vstup jen zpomaluje */
    if ( size > 2u * 1024u * 1024u ) return 0;
    if ( !fuzz_open_memory ( &h, data, size ) ) return 0;

    st_DSK_GEOMETRY geom;
    (void) dsk_get_geometry ( &h, &geom );

    st_DSK_SHORT_IMAGE_INFO iinfo;
    (void) dsk_read_short_image_info ( &h, &iinfo );

    st_DSK_HEADER_INFO hinfo;
    (void) dsk_tools_read_header_info ( &h, &hinfo );

    uint8_t fileinfo[DSK_FILEINFO_FIELD_LENGTH + 1];
    uint8_t creator[DSK_CREATOR_FIELD_LENGTH + 1];
    (void) dsk_tools_get_dsk_fileinfo ( &h, fileinfo );
    (void) dsk_tools_check_dsk_fileinfo ( &h );
    (void) dsk_tools_get_dsk_creator ( &h, creator );

    uint32_t trailing_offset = 0, trailing_size = 0;
    (void) dsk_tools_detect_trailing_data ( &h, &trailing_offset, &trailing_size );

    fuzz_dsk_read_all ( &h );

    unsigned tracks_seen = 0;
    (void) dsk_for_each_track ( &h, fuzz_dsk_track_cb, &tracks_seen );

    en_DSK_TOOLS_IDENTFORMAT fmt;
    (void) dsk_tools_identformat ( &h, &fmt );
    st_DSK_TOOLS_TRACKS_RULES_INFO *rules = dsk_tools_get_tracks_rules ( &h );
    if ( rules ) {
        (void) dsk_tools_identformat_from_tracks_rules ( rules );
        (void) dsk_tools_get_rule_for_track ( rules, 0 );
        dsk_tools_destroy_track_rules ( rules );
    }

    (void) dsk_tools_check_dsk ( &h, 0, 0 );

    st_DSK_DIAG_RESULT *diag = dsk_tools_diagnose ( &h );
    if ( diag ) {
        (void) dsk_tools_diag_has_fatal_errors ( diag );
        if ( dsk_tools_diag_has_repairable_errors ( diag ) ) {
            /* oprava zapisuje do kopie v paměti; pak čtení znovu */
            (void) dsk_tools_repair ( &h, diag );
            fuzz_dsk_read_all ( &h );
        }
        dsk_tools_destroy_diag_result ( diag );
    }

    /* kontrola s automatickou opravou, jak ji volá mzdisk */
    (void) dsk_tools_check_dsk ( &h, 0, 1 );

    generic_driver_close ( &h );
    return 0;
}
