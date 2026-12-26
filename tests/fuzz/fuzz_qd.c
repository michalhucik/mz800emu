/**
 * @file   fuzz_qd.c
 * @brief  Fuzzovací cíl: čtení obrazu Quick Disku (MZQ a QDF) knihovnou qd.
 *
 * Vstup je obsah souboru MZQ nebo QDF. Formát rozliší knihovna sama
 * (qd_detect_format(): QDF začíná textem `-QD format-`, vše ostatní je MZQ),
 * proto je cíl jeden pro oba formáty. Cíl projde:
 *
 * - načtení obrazu z handleru (qd_image_load(), qd_mzq_load(), qd_qdf_load())
 *   a z bufferu (qd_image_from_buffer()), jak ho načítá emulátor,
 * - rozbor stopy (qd_image_scan()) s kontrolou dokumentovaných invariantů
 *   bloků, kontrolu (qd_layout_check(), qd_mzq_check(), qd_qdf_check()),
 * - výpis souborů (qd_dir_open()), těla souborů (qd_dir_body(),
 *   qd_dir_read_mzf()), hledání podle jména a volné místo (qd_dir_space()),
 * - převody MZQ <-> QDF a zpět,
 * - úpravy nad kopií obrazu v paměti: setřesení, smazání, přejmenování,
 *   přidání souboru a formátování; po každé se obraz přečte znovu,
 * - uložení obrazu do handleru.
 *
 * Obraz QDF se navíc přečte i jako proud MZQ: tak ho čte karta Unicard
 * emulátoru, která formát souboru nerozlišuje.
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování, zacyklení
 * a porušení invariantů st_QD_BLOCK a st_QD_LAYOUT (pak cíl volá abort()).
 * Návratové kódy knihovny se nekontrolují, poškozený obraz smí odmítnout.
 *
 * Vynechané funkce: zapisovač bloků (qd_writer_*) a qd_qdf_put_raw(),
 * qd_qdf_put_block() se volají jen nepřímo přes převody a úpravy;
 * qd_mzq_new_blank(), qd_qdf_new_blank() a spol. nečtou vstup.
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
#include "libs/qd/qd.h"
#include "libs/qd/qd_mzq.h"
#include "libs/qd/qd_qdf.h"
#include "libs/qd/qd_dir.h"

/**
 * Největší zpracovaný vstup. QDF má 81 936 B a MZQ nejvýš 82 958 B; rezerva
 * je pro obrazy nestandardní délky. Rozbor QDF si alokuje asi šestinásobek
 * délky stopy, větší vstup by běh jen zpomaloval.
 */
#define FUZZ_QD_MAX_SIZE        ( 256u * 1024u )

/** Délka těla zkušebního souboru přidávaného do kopie obrazu. */
#define FUZZ_QD_ADD_SIZE        300

/** Odkladiště přečtených bajtů; čtení dat bloků se tak neodstraní optimalizací. */
static volatile uint32_t g_fuzz_qd_sink = 0;


/**
 * @brief Ukončí běh, když neplatí dokumentovaný invariant knihovny.
 * @param cond Podmínka, která má platit.
 * @note abort() vezme fuzzer i sanitizér jako nález.
 */
static void fuzz_qd_require ( int cond ) {
    if ( !cond ) abort ( );
}


/**
 * @brief Přečte všechny bajty úseku (přesah za blok paměti zachytí sanitizér).
 * @param p Začátek; smí být NULL jen při len 0.
 * @param len Délka.
 */
static void fuzz_qd_touch ( const uint8_t *p, uint32_t len ) {
    uint32_t sum = 0;
    for ( uint32_t i = 0; i < len; i++ ) sum += p[i];
    g_fuzz_qd_sink += sum;
}


/**
 * @brief Rozebere stopu obrazu, ověří invarianty bloků a přečte jejich data.
 *
 * Invarianty podle popisu st_QD_BLOCK a st_QD_LAYOUT v qd.h:
 * `gap_start <= sync_offset < marker_offset < payload_offset <=
 * payload_offset + payload_size <= tail_offset <= end <= track_size`,
 * úsek před blokem začíná za předchozím blokem a jeho bajty 16h, první
 * blok je blok s počtem, useknutý smí být jen poslední blok.
 *
 * @param img Obraz; ne NULL.
 */
static void fuzz_qd_scan ( const st_QD_IMAGE *img ) {
    uint32_t tsize = 0;
    const uint8_t *track = qd_image_track ( img, &tsize );

    st_QD_LAYOUT lay;
    if ( QD_OK != qd_image_scan ( img, &lay ) ) return;

    fuzz_qd_require ( track != NULL );
    fuzz_qd_require ( lay.track_size == tsize );
    fuzz_qd_require ( lay.n_blocks <= lay.alloc_blocks );
    if ( lay.has_count ) fuzz_qd_require ( lay.n_blocks > 0 );

    uint32_t prev_next = 0;
    for ( uint32_t i = 0; i < lay.n_blocks; i++ ) {
        const st_QD_BLOCK *b = &lay.blocks[i];
        fuzz_qd_require ( b->gap_start == prev_next );
        fuzz_qd_require ( b->gap_start <= b->sync_offset );
        fuzz_qd_require ( b->sync_offset < b->marker_offset );
        fuzz_qd_require ( b->marker_offset < b->payload_offset );
        fuzz_qd_require ( b->payload_size <= tsize );
        fuzz_qd_require ( b->payload_offset + b->payload_size <= b->tail_offset );
        fuzz_qd_require ( b->tail_offset <= b->end );
        fuzz_qd_require ( b->end <= tsize );
        fuzz_qd_require ( b->post_sync <= tsize - b->end );
        if ( i == 0 ) fuzz_qd_require ( b->kind == QD_BLOCK_COUNT );
        if ( b->tail == QD_TAIL_MISSING ) {
            fuzz_qd_require ( i == lay.n_blocks - 1 );
            fuzz_qd_require ( b->end == tsize );
            fuzz_qd_require ( lay.truncated == 1 );
        };
        prev_next = b->end + b->post_sync;

        fuzz_qd_touch ( track + b->marker_offset, b->end - b->marker_offset );
        fuzz_qd_touch ( track + b->payload_offset, b->payload_size );
        g_fuzz_qd_sink += (uint32_t) strlen ( qd_block_kind_name ( b->kind ) );
    };

    st_QD_CHECK check;
    (void) qd_layout_check ( &lay, &check );
    g_fuzz_qd_sink += qd_layout_stray_bytes ( track, &lay );
    qd_layout_free ( &lay );
}


/**
 * @brief Otevře výpis souborů a přečte hlavičky i těla všech souborů.
 *
 * Odpovídá výpisu mechaniky v emulátoru (dbgapi: qd_dir_open(), jméno přes
 * qd_file_header_to_mzf() a mzf_tools_get_fname_ex()); těla čte
 * qd_dir_body() a qd_dir_read_mzf().
 *
 * @param img Obraz; ne NULL. Nemění se.
 */
static void fuzz_qd_read_dir ( const st_QD_IMAGE *img ) {
    st_QD_DIR dir;
    if ( QD_OK == qd_dir_open ( img, &dir ) ) {
        char *name = (char*) malloc ( MZF_FNAME_UTF8_BUF_SIZE );
        uint8_t *raw = (uint8_t*) malloc ( QD_HEADER_SIZE );

        for ( uint32_t i = 0; i < dir.n_entries; i++ ) {
            const st_QD_DIR_ENTRY *e = &dir.entries[i];
            fuzz_qd_require ( e->index == i );
            fuzz_qd_require ( e->header_block == 1 + 2 * i );
            fuzz_qd_require ( e->header_block < dir.layout.n_blocks );
            fuzz_qd_require ( ( e->body_block == QD_DIR_NO_BLOCK ) || ( e->body_block < dir.layout.n_blocks ) );

            st_MZF_HEADER mh;
            qd_file_header_to_mzf ( &e->hdr, &mh );
            if ( name ) {
                mzf_tools_get_fname_ex ( &mh, name, MZF_FNAME_UTF8_BUF_SIZE, MZF_NAME_UTF8_EU );
                g_fuzz_qd_sink += (uint32_t) strlen ( name );
            };
            if ( raw ) {
                /* hlavička zpět na 64 B pro disk a znovu z nich */
                st_QD_FILE_HEADER back;
                qd_file_header_encode ( &e->hdr, raw );
                qd_file_header_decode ( raw, &back );
            };
            (void) qd_dir_find ( &dir, e->hdr.fname );

            const uint8_t *body = NULL;
            uint32_t len = 0;
            if ( QD_OK == qd_dir_body ( img, &dir, i, &body, &len ) ) fuzz_qd_touch ( body, len );

            st_MZF *mzf = NULL;
            if ( QD_OK == qd_dir_read_mzf ( img, &dir, i, &mzf ) && mzf ) {
                fuzz_qd_touch ( mzf->body, mzf->body_size );
            };
            mzf_free ( mzf );
        };

        /* index za koncem výpisu musí knihovna odmítnout */
        const uint8_t *body = NULL;
        uint32_t len = 0;
        (void) qd_dir_body ( img, &dir, dir.n_entries, &body, &len );
        st_MZF *none = NULL;
        (void) qd_dir_read_mzf ( img, &dir, dir.n_entries, &none );
        mzf_free ( none );

        free ( name );
        free ( raw );
        qd_dir_close ( &dir );
    };
}


/**
 * @brief Úplné čtení obrazu: rozbor, kontrola podle formátu, výpis souborů a volné místo.
 *
 * Volné místo se počítá s výchozí mezí i s mezí rovnou délce obrazu (tak
 * ho volá výpis mechaniky v emulátoru).
 * @param img Obraz; ne NULL. Nemění se.
 */
static void fuzz_qd_read_all ( const st_QD_IMAGE *img ) {
    fuzz_qd_scan ( img );

    if ( img->format == QD_FORMAT_QDF ) {
        st_QD_QDF_CHECK qcheck;
        (void) qd_qdf_check ( img, &qcheck );
    } else {
        st_QD_CHECK check;
        int oversize = 0;
        (void) qd_mzq_check ( img, &check, &oversize );
    };

    fuzz_qd_read_dir ( img );

    st_QD_DIR_SPACE space;
    (void) qd_error_string ( qd_dir_space ( img, 0, &space ) );
    (void) qd_dir_space ( img, img->size, &space );
}


/**
 * @brief Převede obraz do druhého formátu, výsledek přečte a převede zpět.
 *
 * QDF -> MZQ se volá bez doplnění i s doplněním na QD_MZQ_MAX_SIZE (tak
 * převádí emulátor při vložení QDF do mechaniky s proudem MZQ).
 *
 * @param img Obraz; ne NULL. Nemění se.
 */
static void fuzz_qd_convert ( const st_QD_IMAGE *img ) {
    st_QD_IMAGE out, back;
    st_QD_CONV_REPORT rep;

    if ( img->format == QD_FORMAT_QDF ) {
        if ( QD_OK == qd_qdf_to_mzq ( img, 0, &out, &rep ) ) {
            (void) qd_conv_report_lossy ( &rep );
            fuzz_qd_read_all ( &out );
            if ( QD_OK == qd_qdf_from_mzq ( &out, &back, &rep ) ) qd_image_free ( &back );
            qd_image_free ( &out );
        };
        if ( QD_OK == qd_qdf_to_mzq ( img, QD_MZQ_MAX_SIZE, &out, NULL ) ) {
            fuzz_qd_require ( out.size == QD_MZQ_MAX_SIZE );
            qd_image_free ( &out );
        };
    } else {
        if ( QD_OK == qd_qdf_from_mzq ( img, &out, &rep ) ) {
            (void) qd_conv_report_lossy ( &rep );
            fuzz_qd_require ( out.size == QD_QDF_FILE_SIZE );
            fuzz_qd_read_all ( &out );
            if ( QD_OK == qd_qdf_to_mzq ( &out, 0, &back, &rep ) ) qd_image_free ( &back );
            qd_image_free ( &out );
        };
    };
}


/**
 * @brief Vytvoří kopii obrazu pro úpravu.
 * @param img Zdroj; ne NULL.
 * @param copy Výstup; při úspěchu ho volající uvolní qd_image_free().
 * @return 1 při úspěchu, 0 při chybě (copy je pak prázdný).
 */
static int fuzz_qd_copy ( const st_QD_IMAGE *img, st_QD_IMAGE *copy ) {
    return ( QD_OK == qd_image_from_buffer ( copy, img->format, img->data, img->size ) ) ? 1 : 0;
}


/**
 * @brief Úpravy nad kopiemi obrazu; po každé úpravě se kopie přečte znovu.
 *
 * Každá úprava začíná z čerstvé kopie, aby výsledek nezávisel na pořadí
 * a nález šel přiřadit jedné funkci. Argumenty dodržují popis v qd_dir.h:
 * jméno má 17 B, tělo přidávaného souboru má přesně fsize bajtů.
 *
 * @param img Obraz; ne NULL. Nemění se.
 */
static void fuzz_qd_modify ( const st_QD_IMAGE *img ) {
    st_QD_IMAGE c;

    /* setřesení bez chráněných bloků a s nimi */
    if ( fuzz_qd_copy ( img, &c ) ) {
        if ( QD_OK == qd_dir_compact ( &c, 0 ) ) fuzz_qd_read_dir ( &c );
        qd_image_free ( &c );
    };
    if ( fuzz_qd_copy ( img, &c ) ) {
        if ( QD_OK == qd_dir_compact ( &c, QD_DIR_OPT_FORCE ) ) fuzz_qd_read_all ( &c );
        qd_image_free ( &c );
    };

    /* smazání prvního souboru, pak nového prvního */
    if ( fuzz_qd_copy ( img, &c ) ) {
        if ( QD_OK == qd_dir_delete ( &c, 0 ) ) {
            fuzz_qd_read_dir ( &c );
            if ( QD_OK == qd_dir_delete ( &c, 0 ) ) fuzz_qd_read_dir ( &c );
        };
        qd_image_free ( &c );
    };

    /* smazání druhého souboru (soubory za ním se zapíšou znovu) a souboru, který není */
    if ( fuzz_qd_copy ( img, &c ) ) {
        if ( QD_OK == qd_dir_delete ( &c, 1 ) ) fuzz_qd_read_dir ( &c );
        (void) qd_dir_delete ( &c, 0xFFFFFFFFu );
        qd_image_free ( &c );
    };

    /* přejmenování a přepis hlavičky na místě */
    uint8_t *fname = (uint8_t*) malloc ( sizeof ( ( (st_QD_FILE_HEADER*) 0 )->fname ) );
    if ( fname ) {
        memset ( fname, MZF_FNAME_TERMINATOR, sizeof ( ( (st_QD_FILE_HEADER*) 0 )->fname ) );
        memcpy ( fname, "FUZZ", 4 );
        if ( fuzz_qd_copy ( img, &c ) ) {
            if ( QD_OK == qd_dir_rename ( &c, 0, fname, 0 ) ) fuzz_qd_read_dir ( &c );
            (void) qd_dir_rename ( &c, 1, fname, QD_DIR_OPT_ALLOW_DUP );

            st_QD_FILE_HEADER hdr;
            memset ( &hdr, 0, sizeof ( hdr ) );
            hdr.ftype = MZF_FTYPE_OBJ;
            memcpy ( hdr.fname, fname, sizeof ( hdr.fname ) );
            hdr.fsize = 0x1234;
            (void) qd_dir_set_header ( &c, 0, &hdr, QD_DIR_OPT_ALLOW_DUP );
            fuzz_qd_read_dir ( &c );
            qd_image_free ( &c );
        };
    };

    /* přidání souboru: běžně, s přepsáním chráněných bloků a z MZF přečteného z disku */
    uint8_t *body = (uint8_t*) malloc ( FUZZ_QD_ADD_SIZE );
    if ( fname && body ) {
        for ( unsigned i = 0; i < FUZZ_QD_ADD_SIZE; i++ ) body[i] = (uint8_t) ( i * 7u );
        st_QD_FILE_HEADER hdr;
        memset ( &hdr, 0, sizeof ( hdr ) );
        hdr.ftype = MZF_FTYPE_OBJ;
        memcpy ( hdr.fname, fname, sizeof ( hdr.fname ) );
        hdr.fsize = FUZZ_QD_ADD_SIZE;
        hdr.fstrt = 0x1200;
        hdr.fexec = 0x1200;

        if ( fuzz_qd_copy ( img, &c ) ) {
            if ( QD_OK == qd_dir_add ( &c, &hdr, body, FUZZ_QD_ADD_SIZE, 0, 0 ) ) fuzz_qd_scan ( &c );
            /* druhé přidání téhož jména má knihovna odmítnout, s volbou povolit */
            (void) qd_dir_add ( &c, &hdr, body, FUZZ_QD_ADD_SIZE, 0, 0 );
            (void) qd_dir_add ( &c, &hdr, body, FUZZ_QD_ADD_SIZE, 0, QD_DIR_OPT_ALLOW_DUP );
            fuzz_qd_read_dir ( &c );
            qd_image_free ( &c );
        };
        if ( fuzz_qd_copy ( img, &c ) ) {
            if ( QD_OK == qd_dir_add ( &c, &hdr, body, FUZZ_QD_ADD_SIZE, 0, QD_DIR_OPT_FORCE | QD_DIR_OPT_ALLOW_DUP ) ) {
                fuzz_qd_read_dir ( &c );
            };
            qd_image_free ( &c );
        };
    };
    free ( body );
    free ( fname );

    if ( fuzz_qd_copy ( img, &c ) ) {
        st_QD_DIR dir;
        st_MZF *mzf = NULL;
        if ( QD_OK == qd_dir_open ( &c, &dir ) ) {
            (void) qd_dir_read_mzf ( &c, &dir, 0, &mzf );
            qd_dir_close ( &dir );
        };
        if ( mzf ) {
            if ( QD_OK == qd_dir_add_mzf ( &c, mzf, QD_CONV_ROM_TYPES, 0, QD_DIR_OPT_ALLOW_DUP ) ) fuzz_qd_read_dir ( &c );
            mzf_free ( mzf );
        };
        qd_image_free ( &c );
    };

    /* formátování (jako monitor QF) */
    if ( fuzz_qd_copy ( img, &c ) ) {
        if ( QD_OK == qd_dir_format ( &c ) ) fuzz_qd_read_dir ( &c );
        qd_image_free ( &c );
    };
}


/**
 * @brief Uloží obraz do nového obrazu v paměti stejné délky.
 *
 * Paměťový driver s pevnou velikostí zkrácení neumí; knihovna to má snést,
 * když má médium délku obrazu (qd_image_save()).
 *
 * @param img Obraz; ne NULL.
 */
static void fuzz_qd_save ( const st_QD_IMAGE *img ) {
    if ( img->size == 0 ) return;
    st_HANDLER out;
    if ( !fuzz_open_memory ( &out, img->data, img->size ) ) return;
    (void) qd_image_save ( img, &out );
    (void) qd_mzq_save ( img, &out );
    (void) qd_qdf_save ( img, &out );
    generic_driver_close ( &out );
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru MZQ nebo QDF.
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size > FUZZ_QD_MAX_SIZE ) return 0;

    g_fuzz_qd_sink += qd_crc16 ( data, (uint32_t) size );
    en_QD_FORMAT detected = qd_detect_format ( data, (uint32_t) size );

    /* načtení z handleru, jak čtou nástroje soubor */
    st_HANDLER h;
    if ( fuzz_open_memory ( &h, data, size ) ) {
        st_QD_IMAGE loaded;
        if ( QD_OK == qd_image_load ( &loaded, &h ) ) {
            fuzz_qd_require ( loaded.format == detected );
            fuzz_qd_require ( loaded.size == size );
            qd_image_free ( &loaded );
        };
        if ( QD_OK == qd_mzq_load ( &loaded, &h ) ) qd_image_free ( &loaded );
        if ( QD_OK == qd_qdf_load ( &loaded, &h ) ) qd_image_free ( &loaded );
        generic_driver_close ( &h );
    };

    /* načtení z bufferu, jak čte emulátor obsah mechaniky; formát podle obsahu */
    st_QD_IMAGE img;
    if ( QD_OK == qd_image_from_buffer ( &img, QD_FORMAT_UNKNOWN, data, (uint32_t) size ) ) {
        fuzz_qd_read_all ( &img );
        fuzz_qd_convert ( &img );
        fuzz_qd_modify ( &img );
        fuzz_qd_save ( &img );
        qd_image_free ( &img );
    };

    /* soubor QDF čtený jako proud MZQ (karta Unicard formát nerozlišuje) */
    if ( detected == QD_FORMAT_QDF ) {
        if ( QD_OK == qd_image_from_buffer ( &img, QD_FORMAT_MZQ, data, (uint32_t) size ) ) {
            fuzz_qd_read_all ( &img );
            qd_image_free ( &img );
        };
    };

    /* vynucený QDF u dat bez hlavičky má knihovna odmítnout */
    if ( detected != QD_FORMAT_QDF ) {
        if ( QD_OK == qd_image_from_buffer ( &img, QD_FORMAT_QDF, data, (uint32_t) size ) ) abort ( );
    };

    return 0;
}
