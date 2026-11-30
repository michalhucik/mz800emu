/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file qdisk_qdf.c
 * @brief Převod obrazu Quick Disku QDF na proud bajtů ve tvaru MZQ (popis formátu v qdisk_qdf.h).
 */

#include <string.h>

#include "qdisk_qdf.h"


/** @brief Synchronizační bajt Quick Disku (registry WR6 a WR7 SIO). */
#define QDF_SYNC 0x16

/** @brief Značka začátku bloku. */
#define QDF_MARK 0xA5

/** @brief Délka uvození bloku ve výstupu: 00h, 16h, 16h (značka 0A5h je součástí bloku). */
#define QDF_OUT_PREFIX_LEN 3

/** @brief Délka CRC bloku v bajtech. */
#define QDF_CRC_LEN 2


size_t qdisk_qdf_max_file_size ( size_t format_size ) {
    if ( format_size > ( SIZE_MAX - QDISK_QDF_HEADER_SIZE ) / QDISK_QDF_MAX_STREAM_FACTOR ) return SIZE_MAX;
    return QDISK_QDF_HEADER_SIZE + QDISK_QDF_MAX_STREAM_FACTOR * format_size;
}


int qdisk_qdf_is_qdf ( const uint8_t *data, size_t size ) {
    if ( ( data == NULL ) || ( size < QDISK_QDF_HEADER_SIZE ) ) return 0;
    return ( 0 == memcmp ( data, QDISK_QDF_MAGIC, QDISK_QDF_MAGIC_LEN ) ) ? 1 : 0;
}


uint16_t qdisk_qdf_crc16 ( const uint8_t *data, size_t size ) {
    uint16_t crc = 0;
    for ( size_t i = 0; i < size; i++ ) {
        crc ^= data[i];
        for ( int b = 0; b < 8; b++ ) {
            crc = ( crc & 1 ) ? (uint16_t) ( ( crc >> 1 ) ^ 0xA001u ) : (uint16_t) ( crc >> 1 );
        };
    };
    return crc;
}


/**
 * @brief Jeden průchod převodem: spočte velikost výstupu a při out != NULL ho zapíše.
 *
 * @param qdf Obsah souboru QDF (hlavička už ověřená volajícím).
 * @param qdf_size Velikost obsahu.
 * @param out Výstup, nebo NULL (jen počítat). Volající zaručí dost místa.
 * @param pad_to Minimální velikost výstupu (doplnění nulami).
 * @param info Výsledek rozboru (nesmí být NULL).
 * @return Velikost výstupu v bajtech.
 */
static size_t qdf_pass ( const uint8_t *qdf, size_t qdf_size, uint8_t *out, size_t pad_to,
                         st_QDISK_QDF_INFO *info ) {
    size_t pos = QDISK_QDF_HEADER_SIZE;
    size_t n = 0;
    int first = 1;

    memset ( info, 0, sizeof ( *info ) );

    while ( pos + 1 < qdf_size ) {
        /* v mezeře: čekáme na 16h, po kterém přímo následuje značka */
        if ( !( ( qdf[pos] == QDF_SYNC ) && ( qdf[pos + 1] == QDF_MARK ) ) ) {
            pos++;
            continue;
        };
        size_t mark = pos + 1;
        size_t content_len;
        if ( first ) {
            content_len = 1;                        /* počet bloků */
        } else {
            if ( mark + 3 >= qdf_size ) {
                info->truncated = 1;
                break;
            };
            content_len = 3 + ( (size_t) qdf[mark + 2] | ( (size_t) qdf[mark + 3] << 8 ) );
        };
        size_t block_len = 1 + content_len;         /* značka + obsah */
        if ( mark + block_len + QDF_CRC_LEN > qdf_size ) {
            info->truncated = 1;
            break;
        };

        uint16_t stored = (uint16_t) ( qdf[mark + block_len] | ( qdf[mark + block_len + 1] << 8 ) );
        if ( stored != qdisk_qdf_crc16 ( &qdf[mark], block_len ) ) {
            if ( info->bad_crc == 0 ) info->first_bad_block = info->blocks;
            info->bad_crc++;
        };

        if ( out ) {
            out[n] = 0x00;
            out[n + 1] = QDF_SYNC;
            out[n + 2] = QDF_SYNC;
            memcpy ( &out[n + QDF_OUT_PREFIX_LEN], &qdf[mark], block_len + QDF_CRC_LEN );
        };
        n += QDF_OUT_PREFIX_LEN + block_len + QDF_CRC_LEN;
        info->blocks++;
        first = 0;
        pos = mark + block_len + QDF_CRC_LEN;
    };

    if ( n < pad_to ) {
        if ( out ) memset ( &out[n], 0x00, pad_to - n );
        n = pad_to;
    };
    return n;
}


size_t qdisk_qdf_to_stream ( const uint8_t *qdf, size_t qdf_size,
                             uint8_t *out, size_t out_size, size_t pad_to,
                             st_QDISK_QDF_INFO *info ) {
    st_QDISK_QDF_INFO local;
    if ( info == NULL ) info = &local;
    memset ( info, 0, sizeof ( *info ) );

    if ( !qdisk_qdf_is_qdf ( qdf, qdf_size ) ) return 0;

    size_t need = qdf_pass ( qdf, qdf_size, NULL, pad_to, info );
    if ( out == NULL ) return need;
    if ( out_size < need ) return 0;
    return qdf_pass ( qdf, qdf_size, out, pad_to, info );
}
