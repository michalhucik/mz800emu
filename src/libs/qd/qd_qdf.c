/**
 * @file   qd_qdf.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 0.2.0
 * @brief  Obrazy Quick Disku ve formátu QDF: nový obraz, kontrola, načtení, uložení,
 *         zápis bloku do stopy a převody QDF <-> MZQ.
 *
 * Popis formátu a API je v qd_qdf.h.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include <string.h>

#include "qd_qdf.h"
#include "qd_mzq.h"


int qd_conv_report_lossy ( const st_QD_CONV_REPORT *rep ) {
    if ( !rep ) return -1;
    return ( rep->dropped || rep->bad_tails || rep->layout_differs ) ? 1 : 0;
}


en_QD_ERROR qd_qdf_new_blank ( st_QD_IMAGE *img ) {
    if ( !img ) return QD_ERROR_ARG;
    memset ( img, 0, sizeof ( *img ) );
    st_QD_WRITER w;
    en_QD_ERROR err = qd_writer_begin ( &w, QD_FORMAT_QDF, 0 );
    if ( err != QD_OK ) return err;
    return qd_writer_finish ( &w, 0, img );
}


en_QD_ERROR qd_qdf_new_formatted ( st_QD_IMAGE *img ) {
    if ( !img ) return QD_ERROR_ARG;
    memset ( img, 0, sizeof ( *img ) );
    st_QD_WRITER w;
    en_QD_ERROR err = qd_writer_begin ( &w, QD_FORMAT_QDF, 0 );
    if ( err != QD_OK ) return err;
    qd_writer_count ( &w, QD_MARKER, 0 );
    qd_writer_pattern ( &w, QD_MARKER, QD_FORMAT_PATTERN_SIZE );
    return qd_writer_finish ( &w, 0, img );
}


en_QD_ERROR qd_qdf_check ( const st_QD_IMAGE *img, st_QD_QDF_CHECK *check ) {
    st_QD_QDF_CHECK local;
    if ( !check ) check = &local;
    memset ( check, 0, sizeof ( *check ) );
    if ( !img || ( !img->data && img->size ) ) return QD_ERROR_ARG;
    if ( ( img->format != QD_FORMAT_QDF ) || ( img->size < QD_QDF_HEADER_SIZE ) ) return QD_ERROR_FORMAT;

    check->size_nonstd = ( img->size != QD_QDF_FILE_SIZE );
    for ( uint32_t i = QD_QDF_SIGNATURE_SIZE; i < QD_QDF_HEADER_SIZE; i++ ) {
        if ( img->data[i] != QD_QDF_RESERVED_BYTE ) check->header_nonstd = 1;
    };

    st_QD_LAYOUT layout;
    en_QD_ERROR err = qd_image_scan ( img, &layout );
    if ( err != QD_OK ) return err;
    int ok = qd_layout_check ( &layout, &check->layout );
    check->stray_bytes = qd_layout_stray_bytes ( qd_image_track ( img, NULL ), &layout );
    qd_layout_free ( &layout );
    return ( ok == 1 && !check->size_nonstd ) ? QD_OK : QD_ERROR_FORMAT;
}


en_QD_ERROR qd_qdf_load ( st_QD_IMAGE *img, st_HANDLER *h ) {
    en_QD_ERROR err = qd_image_load ( img, h );
    if ( err != QD_OK ) return err;
    if ( ( img->format != QD_FORMAT_QDF ) || ( img->size < QD_QDF_HEADER_SIZE ) ) {
        qd_image_free ( img );
        return QD_ERROR_FORMAT;
    };
    return QD_OK;
}


en_QD_ERROR qd_qdf_save ( const st_QD_IMAGE *img, st_HANDLER *h ) {
    if ( !img || !h ) return QD_ERROR_ARG;
    if ( img->format != QD_FORMAT_QDF ) return QD_ERROR_FORMAT;
    return qd_image_save ( img, h );
}


/**
 * @brief Zapíše blok do stopy z hlavičky těla (příznak a délka) a dat.
 *
 * Společná část qd_qdf_put_raw() a qd_qdf_put_block(); popis zápisu tam.
 *
 * @param track Stopa.
 * @param size Délka stopy.
 * @param at Začátek mezery.
 * @param gap Délka mezery.
 * @param marker Značka.
 * @param pre Začátek těla (smí být NULL při pre_len 0).
 * @param pre_len Délka pre.
 * @param data Zbytek těla (smí být NULL při len 0).
 * @param len Délka data.
 * @param end Výstup (smí být NULL).
 * @return QD_OK; QD_ERROR_ARG; QD_ERROR_NO_SPACE (nic se nezapíše).
 */
static en_QD_ERROR qd_qdf_put ( uint8_t *track, uint32_t size, uint32_t at, uint32_t gap, uint8_t marker,
                                const uint8_t *pre, uint32_t pre_len, const uint8_t *data, uint32_t len, uint32_t *end ) {
    if ( end ) *end = 0;
    if ( !track || ( !data && len ) || ( !pre && pre_len ) ) return QD_ERROR_ARG;
    uint64_t total = ( uint64_t ) gap + QD_SYNC_BEFORE + 1 + pre_len + len + QD_QDF_TAIL_SIZE + QD_SYNC_AFTER;
    if ( ( at > size ) || ( total > ( uint64_t ) ( size - at ) ) ) return QD_ERROR_NO_SPACE;

    uint32_t p = at;
    memset ( track + p, 0x00, gap );
    p += gap;
    memset ( track + p, QD_SYNC, QD_SYNC_BEFORE );
    p += QD_SYNC_BEFORE;
    uint32_t m = p;
    track[p++] = marker;
    if ( pre_len ) {
        memcpy ( track + p, pre, pre_len );
        p += pre_len;
    };
    if ( len ) {
        memcpy ( track + p, data, len );
        p += len;
    };
    uint16_t crc = qd_crc16 ( track + m, p - m );
    track[p++] = ( uint8_t ) crc;
    track[p++] = ( uint8_t ) ( crc >> 8 );
    memset ( track + p, QD_SYNC, QD_SYNC_AFTER );
    p += QD_SYNC_AFTER;
    if ( end ) *end = p;
    return QD_OK;
}


en_QD_ERROR qd_qdf_put_raw ( uint8_t *track, uint32_t size, uint32_t at, uint32_t gap,
                             uint8_t marker, const uint8_t *body, uint32_t len, uint32_t *end ) {
    return qd_qdf_put ( track, size, at, gap, marker, NULL, 0, body, len, end );
}


en_QD_ERROR qd_qdf_put_block ( uint8_t *track, uint32_t size, uint32_t at, uint32_t gap,
                               uint8_t marker, uint8_t flag, const uint8_t *data, uint32_t len, uint32_t *end ) {
    if ( end ) *end = 0;
    if ( len > 0xFFFF ) return QD_ERROR_LIMIT;
    uint8_t pre[3] = { flag, ( uint8_t ) len, ( uint8_t ) ( len >> 8 ) };
    return qd_qdf_put ( track, size, at, gap, marker, pre, sizeof ( pre ), data, len, end );
}


/**
 * @brief Porovná bloky výsledku převodu se zdrojem.
 *
 * Prvních `n` bloků zdroje musí ve výsledku ležet ve stejném pořadí se
 * stejnou značkou a stejným tělem (bajty mezi značkou a koncem) a výsledek
 * nesmí mít blok navíc ani vadný konec.
 *
 * @param src_track Stopa zdroje.
 * @param src Rozbor zdroje.
 * @param dst_img Výsledek převodu.
 * @param n Počet převedených bloků.
 * @param differs Výstup: 1 = rozbor výsledku se liší.
 * @return QD_OK; chyby qd_image_scan().
 */
static en_QD_ERROR qd_conv_compare ( const uint8_t *src_track, const st_QD_LAYOUT *src, const st_QD_IMAGE *dst_img,
                                     uint32_t n, uint8_t *differs ) {
    *differs = 0;
    st_QD_LAYOUT dst;
    en_QD_ERROR err = qd_image_scan ( dst_img, &dst );
    if ( err != QD_OK ) return err;
    const uint8_t *dst_track = qd_image_track ( dst_img, NULL );

    if ( dst.n_blocks != n ) {
        *differs = 1;
    } else {
        for ( uint32_t i = 0; i < n; i++ ) {
            const st_QD_BLOCK *a = &src->blocks[i];
            const st_QD_BLOCK *b = &dst.blocks[i];
            uint32_t la = a->tail_offset - a->marker_offset;
            uint32_t lb = b->tail_offset - b->marker_offset;
            int tail_ok = ( b->tail == QD_TAIL_CRC_OK ) || ( b->tail == QD_TAIL_TEXT );
            if ( !tail_ok || ( la != lb ) || ( 0 != memcmp ( src_track + a->marker_offset, dst_track + b->marker_offset, la ) ) ) {
                *differs = 1;
                break;
            };
        };
    };
    qd_layout_free ( &dst );
    return QD_OK;
}


/**
 * @brief Společný převod: bloky zdroje do zapisovače cílového formátu.
 *
 * @param src Zdroj (QDF nebo MZQ).
 * @param to Cílový formát.
 * @param limit Mez délky výsledku pro qd_writer_begin().
 * @param pad_to Doplnění MZQ pro qd_writer_finish().
 * @param dst Výstup; při chybě vynulovaný.
 * @param rep Zpráva (vyplní se celá).
 * @return QD_OK; chyby rozboru, zapisovače a porovnání.
 */
static en_QD_ERROR qd_convert ( const st_QD_IMAGE *src, en_QD_FORMAT to, uint32_t limit, uint32_t pad_to,
                                st_QD_IMAGE *dst, st_QD_CONV_REPORT *rep ) {
    st_QD_LAYOUT layout;
    en_QD_ERROR err = qd_image_scan ( src, &layout );
    if ( err != QD_OK ) return err;
    const uint8_t *track = qd_image_track ( src, NULL );

    rep->blocks_in = layout.n_blocks;
    /* rozsah počtu jako v qd_layout_check(): blok s počtem a bloky 1 až count */
    uint32_t counted = layout.has_count ? layout.count : 0;
    rep->stray_bytes = qd_layout_stray_bytes ( track, &layout );

    st_QD_WRITER w;
    err = qd_writer_begin ( &w, to, limit );
    if ( err != QD_OK ) {
        qd_layout_free ( &layout );
        return err;
    };

    for ( uint32_t i = 0; i < layout.n_blocks; i++ ) {
        const st_QD_BLOCK *b = &layout.blocks[i];
        int in_range = ( i <= counted );
        if ( b->tail == QD_TAIL_MISSING ) {
            /* useknutý blok je vždy poslední */
            if ( in_range ) rep->dropped++;
            else rep->extra_dropped++;
            continue;
        };
        if ( ( b->tail == QD_TAIL_CRC_BAD ) || ( b->tail == QD_TAIL_TEXT_BAD ) ) {
            if ( in_range ) rep->bad_tails++;
            else rep->extra_bad_tails++;
        };
        if ( b->kind == QD_BLOCK_RAW ) rep->raw_blocks++;
        /* tělo = vše mezi značkou a koncem, beze změny */
        qd_writer_raw ( &w, b->marker, track + b->marker_offset + 1, b->tail_offset - b->marker_offset - 1 );
        rep->blocks_out++;
    };

    err = qd_writer_finish ( &w, pad_to, dst );
    if ( err == QD_OK ) {
        err = qd_conv_compare ( track, &layout, dst, rep->blocks_out, &rep->layout_differs );
        if ( err != QD_OK ) qd_image_free ( dst );
    };
    qd_layout_free ( &layout );
    return err;
}


en_QD_ERROR qd_qdf_to_mzq ( const st_QD_IMAGE *qdf, uint32_t pad_to, st_QD_IMAGE *mzq, st_QD_CONV_REPORT *rep ) {
    st_QD_CONV_REPORT local;
    if ( !rep ) rep = &local;
    memset ( rep, 0, sizeof ( *rep ) );
    if ( !mzq ) return QD_ERROR_ARG;
    memset ( mzq, 0, sizeof ( *mzq ) );
    if ( !qdf || ( pad_to > QD_MZQ_MAX_SIZE ) ) return QD_ERROR_ARG;
    if ( ( qdf->format != QD_FORMAT_QDF ) || !qd_image_track ( qdf, NULL ) ) return QD_ERROR_FORMAT;
    return qd_convert ( qdf, QD_FORMAT_MZQ, QD_MZQ_MAX_SIZE, pad_to, mzq, rep );
}


en_QD_ERROR qd_qdf_from_mzq ( const st_QD_IMAGE *mzq, st_QD_IMAGE *qdf, st_QD_CONV_REPORT *rep ) {
    st_QD_CONV_REPORT local;
    if ( !rep ) rep = &local;
    memset ( rep, 0, sizeof ( *rep ) );
    if ( !qdf ) return QD_ERROR_ARG;
    memset ( qdf, 0, sizeof ( *qdf ) );
    if ( !mzq ) return QD_ERROR_ARG;
    if ( ( mzq->format != QD_FORMAT_MZQ ) || !qd_image_track ( mzq, NULL ) ) return QD_ERROR_FORMAT;
    return qd_convert ( mzq, QD_FORMAT_QDF, 0, 0, qdf, rep );
}
