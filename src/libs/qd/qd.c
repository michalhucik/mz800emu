/**
 * @file   qd.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 0.4.1
 * @brief  Jádro knihovny qd: obraz v paměti, rozbor stopy, hlavička souboru, zapisovač bloků.
 *
 * Popis formátu a API je v qd.h.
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

#include <stdlib.h>
#include <string.h>

#include "qd.h"


/** @brief Nejdelší surový blok, který rozbor QDF hledá podle CRC (64 KB těla + značka a délka) */
#define QD_RAW_SEARCH_MAX   0x10006

/** @brief Počáteční velikost pole bloků v rozboru */
#define QD_LAYOUT_INITIAL   16


const char* qd_version ( void ) {
    return QD_VERSION;
}


const char* qd_error_string ( en_QD_ERROR err ) {
    switch ( err ) {
        case QD_OK: return "OK";
        case QD_ERROR_ARG: return "Invalid argument";
        case QD_ERROR_ALLOC: return "Out of memory";
        case QD_ERROR_IO: return "Read or write error";
        case QD_ERROR_FORMAT: return "Not a Quick Disk image of the expected format";
        case QD_ERROR_NO_COUNT: return "The track has no block count";
        case QD_ERROR_TRUNCATED: return "A block runs past the end of the track";
        case QD_ERROR_NO_SPACE: return "Not enough space on the disk";
        case QD_ERROR_LIMIT: return "Too many blocks or a block too long";
        case QD_ERROR_DAMAGED: return "The file area of the disk is damaged";
        case QD_ERROR_PROTECTED: return "The change would overwrite a protected block";
        case QD_ERROR_EXISTS: return "A file with this name already exists";
        case QD_ERROR_NOT_FOUND: return "File not found";
    };
    return "Unknown error";
}


uint16_t qd_crc16_update ( uint16_t crc, uint8_t b ) {
    crc ^= b;
    for ( int i = 0; i < 8; i++ ) {
        crc = ( crc & 1 ) ? ( uint16_t ) ( ( crc >> 1 ) ^ 0xA001 ) : ( uint16_t ) ( crc >> 1 );
    };
    return crc;
}


uint16_t qd_crc16 ( const uint8_t *data, uint32_t len ) {
    uint16_t crc = 0;
    for ( uint32_t i = 0; i < len; i++ ) crc = qd_crc16_update ( crc, data[i] );
    return crc;
}


en_QD_FORMAT qd_detect_format ( const uint8_t *data, uint32_t size ) {
    if ( data && ( size >= QD_QDF_SIGNATURE_SIZE ) && ( 0 == memcmp ( data, QD_QDF_SIGNATURE, QD_QDF_SIGNATURE_SIZE ) ) ) {
        return QD_FORMAT_QDF;
    };
    return QD_FORMAT_MZQ;
}


/* ------------------------------------------------------------------------
 * Obraz v paměti
 * ------------------------------------------------------------------------ */

en_QD_ERROR qd_image_from_buffer ( st_QD_IMAGE *img, en_QD_FORMAT format, const uint8_t *data, uint32_t size ) {
    if ( !img ) return QD_ERROR_ARG;
    memset ( img, 0, sizeof ( *img ) );
    if ( !data && size ) return QD_ERROR_ARG;

    en_QD_FORMAT detected = qd_detect_format ( data, size );
    if ( format == QD_FORMAT_UNKNOWN ) format = detected;
    if ( ( format == QD_FORMAT_QDF ) && ( detected != QD_FORMAT_QDF ) ) return QD_ERROR_FORMAT;
    if ( ( format != QD_FORMAT_QDF ) && ( format != QD_FORMAT_MZQ ) ) return QD_ERROR_ARG;

    /* malloc(0) nemusí vrátit platný ukazatel: alokuj aspoň 1 B */
    uint8_t *buf = malloc ( size ? size : 1 );
    if ( !buf ) return QD_ERROR_ALLOC;
    if ( size ) memcpy ( buf, data, size );
    img->format = format;
    img->data = buf;
    img->size = size;
    return QD_OK;
}


en_QD_ERROR qd_image_load ( st_QD_IMAGE *img, st_HANDLER *h ) {
    if ( !img ) return QD_ERROR_ARG;
    memset ( img, 0, sizeof ( *img ) );
    if ( !h ) return QD_ERROR_ARG;

    uint32_t size = 0;
    if ( EXIT_SUCCESS != generic_driver_get_size ( h, &size ) ) return QD_ERROR_IO;
    uint8_t *buf = malloc ( size ? size : 1 );
    if ( !buf ) return QD_ERROR_ALLOC;
    if ( size && ( EXIT_SUCCESS != generic_driver_read ( h, 0, buf, size ) ) ) {
        free ( buf );
        return QD_ERROR_IO;
    };
    img->format = qd_detect_format ( buf, size );
    img->data = buf;
    img->size = size;
    return QD_OK;
}


en_QD_ERROR qd_image_save ( const st_QD_IMAGE *img, st_HANDLER *h ) {
    if ( !img || !h || ( !img->data && img->size ) ) return QD_ERROR_ARG;
    if ( img->size && ( EXIT_SUCCESS != generic_driver_write ( h, 0, img->data, img->size ) ) ) return QD_ERROR_IO;
    if ( EXIT_SUCCESS != generic_driver_truncate ( h, img->size ) ) {
        /* handler zkrácení neumí: stačí, když médium má délku obrazu */
        uint32_t size = 0;
        if ( ( EXIT_SUCCESS != generic_driver_get_size ( h, &size ) ) || ( size != img->size ) ) return QD_ERROR_IO;
    };
    return QD_OK;
}


void qd_image_free ( st_QD_IMAGE *img ) {
    if ( !img ) return;
    free ( img->data );
    memset ( img, 0, sizeof ( *img ) );
}


uint8_t* qd_image_track ( const st_QD_IMAGE *img, uint32_t *size ) {
    if ( size ) *size = 0;
    if ( !img || !img->data ) return NULL;
    if ( img->format == QD_FORMAT_QDF ) {
        if ( img->size < QD_QDF_HEADER_SIZE ) return NULL;
        if ( size ) *size = img->size - QD_QDF_HEADER_SIZE;
        return img->data + QD_QDF_HEADER_SIZE;
    };
    if ( size ) *size = img->size;
    return img->data;
}


/* ------------------------------------------------------------------------
 * Rozbor stopy
 * ------------------------------------------------------------------------ */

const char* qd_block_kind_name ( en_QD_BLOCK_KIND kind ) {
    switch ( kind ) {
        case QD_BLOCK_COUNT: return "count";
        case QD_BLOCK_HEADER: return "header";
        case QD_BLOCK_BODY: return "body";
        case QD_BLOCK_DATA: return "data";
        case QD_BLOCK_PATTERN: return "pattern";
        case QD_BLOCK_RAW: return "raw";
    };
    return "unknown";
}


void qd_layout_free ( st_QD_LAYOUT *layout ) {
    if ( !layout ) return;
    free ( layout->blocks );
    memset ( layout, 0, sizeof ( *layout ) );
}


/**
 * @brief Přidá blok do rozboru (zvětší pole podle potřeby).
 * @param layout Rozbor.
 * @param b Blok.
 * @return QD_OK nebo QD_ERROR_ALLOC (rozbor zůstane beze změny).
 */
static en_QD_ERROR qd_layout_push ( st_QD_LAYOUT *layout, const st_QD_BLOCK *b ) {
    if ( layout->n_blocks == layout->alloc_blocks ) {
        uint32_t na = layout->alloc_blocks ? layout->alloc_blocks * 2 : QD_LAYOUT_INITIAL;
        st_QD_BLOCK *nb = realloc ( layout->blocks, na * sizeof ( st_QD_BLOCK ) );
        if ( !nb ) return QD_ERROR_ALLOC;
        layout->blocks = nb;
        layout->alloc_blocks = na;
    };
    layout->blocks[layout->n_blocks++] = *b;
    return QD_OK;
}


/**
 * @brief Najde první dvojici 16h 16h od offsetu from (jako hunt obvodu SIO).
 * @param t Stopa.
 * @param from Začátek hledání.
 * @param size Délka stopy.
 * @return Offset první 16h, nebo size, když tam není.
 */
static uint32_t qd_find_sync ( const uint8_t *t, uint32_t from, uint32_t size ) {
    for ( uint32_t i = from; i + 1 < size; i++ ) {
        if ( ( t[i] == QD_SYNC ) && ( t[i + 1] == QD_SYNC ) ) return i;
    };
    return size;
}


/** @brief Kolik nul za synchronizací znamená, že blok nezačal (qd_is_sync_stub()) */
#define QD_SYNC_STUB_ZEROS  6


/**
 * @brief Zjistí, zda za synchronizací nezačal blok: od značky QD_SYNC_STUB_ZEROS
 *        nul (nebo nuly do konce stopy) a za nimi ne 16h.
 *
 * V atlasu takové místo leží za posledním souborem, např. `HP_A.qdf`:
 * 3 bajty 16h na offsetu 69 132 stopy a za nimi do konce stopy jen nuly
 * (zbytek přerušeného zápisu, hypotéza). Nuly mají CRC 0, takže by v QDF
 * vypadaly jako platný blok se značkou 00h, příznakem 00h a délkou 0.
 * Skutečný takový blok by za CRC měl 16h, ten se za zbytek nebere.
 *
 * @param t Stopa.
 * @param q Offset prvního bajtu za synchronizací (místo značky).
 * @param size Délka stopy.
 * @return 1 = jen synchronizace bez bloku.
 */
static int qd_is_sync_stub ( const uint8_t *t, uint32_t q, uint32_t size ) {
    uint32_t i;
    for ( i = 0; ( i < QD_SYNC_STUB_ZEROS ) && ( q + i < size ); i++ ) {
        if ( t[q + i] != 0x00 ) return 0;
    };
    return ( q + i >= size ) || ( t[q + i] != QD_SYNC );
}


/**
 * @brief Zjistí, zda za bajty t[m..e) leží jejich CRC-16 (2 B, nižší napřed).
 * @param t Stopa.
 * @param size Délka stopy.
 * @param m Značka bloku (začátek CRC).
 * @param e Konec dat bloku (první bajt CRC).
 * @return 1 = CRC sedí, 0 = nesedí nebo CRC leží za koncem stopy.
 */
static int qd_crc_at ( const uint8_t *t, uint32_t size, uint32_t m, uint32_t e ) {
    if ( ( e < m ) || ( e + QD_QDF_TAIL_SIZE > size ) ) return 0;
    uint16_t crc = qd_crc16 ( t + m, e - m );
    return crc == ( uint16_t ) ( t[e] | ( t[e + 1] << 8 ) );
}


/**
 * @brief Najde konec surového bloku QDF podle CRC: první e >= m + 2, za kterým
 *        leží CRC-16 bajtů t[m..e) a hned za ním bajt 16h nebo konec stopy.
 *
 * CRC počítá průběžně (jeden průchod), hledá nejvýš QD_RAW_SEARCH_MAX bajtů.
 * Podmínka 16h za CRC odpovídá tomu, co zapisuje SIO (za CRC vysílá
 * synchronizaci, v atlasu 5 až 8 bajtů 16h u bloků s platným CRC). Bez ní
 * hledání bere i nahodilé shody uvnitř dat (1 : 65 536 na pozici): tak
 * vznikl chybný údaj "blok 31 810 B" u `batten-B.qdf` v E0, za tou shodou
 * je bajt 10h a skutečný konec bloku (40 962 B těla, 5 x 16h za CRC) leží
 * dál. S podmínkou je nahodilá shoda asi 1 : 16 777 216 na pozici.
 *
 * @param t Stopa.
 * @param size Délka stopy.
 * @param m Značka bloku.
 * @return e, nebo 0, když se do meze nenajde.
 */
static uint32_t qd_crc_scan ( const uint8_t *t, uint32_t size, uint32_t m ) {
    uint32_t limit = ( size - m > QD_RAW_SEARCH_MAX ) ? m + QD_RAW_SEARCH_MAX : size;
    uint16_t crc = 0;
    for ( uint32_t e = m; e < limit; e++ ) {
        crc = qd_crc16_update ( crc, t[e] );
        uint32_t end = e + 1;
        if ( ( end < m + 2 ) || ( end + QD_QDF_TAIL_SIZE > size ) ) continue;
        if ( crc != ( uint16_t ) ( t[end] | ( t[end + 1] << 8 ) ) ) continue;
        uint32_t after = end + QD_QDF_TAIL_SIZE;
        if ( ( after == size ) || ( t[after] == QD_SYNC ) ) return end;
    };
    return 0;
}


/**
 * @brief Najde konec surového bloku MZQ: první text `CRC` od m + 2, za kterým
 *        je bajt 00h (mezera před dalším blokem) nebo konec stopy.
 *
 * Hledá nejvýš QD_RAW_SEARCH_MAX bajtů. Text `CRC` s 00h uvnitř dat bloku
 * by blok ukončil dřív; převody to poznají novým rozborem výsledku
 * (st_QD_CONV_REPORT::layout_differs).
 *
 * @param t Stopa.
 * @param size Délka stopy.
 * @param m Značka bloku.
 * @return Offset textu `CRC`, nebo 0, když se do meze nenajde.
 */
static uint32_t qd_text_scan ( const uint8_t *t, uint32_t size, uint32_t m ) {
    uint32_t limit = ( size - m > QD_RAW_SEARCH_MAX ) ? m + QD_RAW_SEARCH_MAX : size;
    for ( uint32_t e = m + 2; e + QD_MZQ_TAIL_SIZE <= limit; e++ ) {
        if ( 0 != memcmp ( t + e, QD_MZQ_CRC_TEXT, QD_MZQ_TAIL_SIZE ) ) continue;
        uint32_t after = e + QD_MZQ_TAIL_SIZE;
        if ( ( after == size ) || ( t[after] == 0x00 ) ) return e;
    };
    return 0;
}


/**
 * @brief Najde konec vzoru po formátování.
 *
 * @param t Stopa.
 * @param size Délka stopy.
 * @param m Značka bloku (začátek CRC).
 * @param p První bajt vzoru.
 * @param format Formát stopy.
 * Vzor začíná na p (55h, 0AAh, ...). MZQ: konec je první bajt, který do
 * vzoru nepatří. QDF: z konců p+len-2 až p+len (len = délka střídavé
 * řady) vybere největší, za kterým sedí CRC od značky m; CRC může samo
 * vypadat jako vzor.
 *
 * @param crc_ok Výstup (jen QDF): 1 = CRC nalezeno.
 * @return Offset prvního bajtu za vzorem.
 */
static uint32_t qd_pattern_end ( const uint8_t *t, uint32_t size, uint32_t m, uint32_t p, en_QD_FORMAT format, int *crc_ok ) {
    uint32_t r = p;
    uint8_t expect = QD_FORMAT_PATTERN_FIRST;
    while ( ( r < size ) && ( t[r] == expect ) ) {
        expect = ( uint8_t ) ~expect;
        r++;
    };
    *crc_ok = 0;
    if ( format != QD_FORMAT_QDF ) return r;
    for ( uint32_t back = 0; back <= 2 && r >= p + back; back++ ) {
        if ( qd_crc_at ( t, size, m, r - back ) ) {
            *crc_ok = 1;
            return r - back;
        };
    };
    return r;
}


/**
 * @brief Rozebere blok, jehož značka leží na b->marker_offset.
 *
 * Vyplní druh, data, konec a `end`. `gap_start`, `sync_offset`, `gap_clean`
 * a `post_sync` nemění.
 *
 * @param track Stopa.
 * @param size Délka stopy.
 * @param format Formát stopy (určuje konec bloku).
 * @param first 1 = první blok stopy (blok s počtem).
 * @param raw 1 = konec bloku jiné značky, který nesedí, hledat jako surový blok.
 * @param b Blok; vstup marker_offset (< size), ostatní pole nulová.
 * @param declared Výstup: délka dat podle hlavičky bloku před oříznutím na
 *                 konec stopy (u druhů bez délky totéž co payload_size).
 */
static void qd_block_parse ( const uint8_t *track, uint32_t size, en_QD_FORMAT format, int first, int raw, st_QD_BLOCK *b, uint32_t *declared ) {
    const uint32_t tail_size = ( format == QD_FORMAT_QDF ) ? QD_QDF_TAIL_SIZE : QD_MZQ_TAIL_SIZE;
    uint32_t q = b->marker_offset;
    b->marker = track[q];
    q++;

    if ( first ) {
        b->kind = QD_BLOCK_COUNT;
        b->payload_offset = q;
        b->payload_size = 1;
        b->tail_offset = q + 1;
    } else if ( ( q + 1 < size ) && ( track[q] == QD_FORMAT_PATTERN_FIRST ) && ( track[q + 1] == ( uint8_t ) ~QD_FORMAT_PATTERN_FIRST ) ) {
        int crc_ok;
        b->kind = QD_BLOCK_PATTERN;
        b->payload_offset = q;
        b->tail_offset = qd_pattern_end ( track, size, b->marker_offset, q, format, &crc_ok );
        b->payload_size = b->tail_offset - q;
    } else if ( q + 3 > size ) {
        b->kind = QD_BLOCK_DATA;
        b->payload_offset = size;
        b->tail_offset = size;
    } else {
        b->flag = track[q];
        b->payload_size = ( uint32_t ) track[q + 1] | ( ( uint32_t ) track[q + 2] << 8 );
        b->payload_offset = q + 3;
        b->tail_offset = b->payload_offset + b->payload_size;
        if ( ( b->flag == QD_FLAG_HEADER ) && ( b->payload_size == QD_HEADER_SIZE ) ) {
            b->kind = QD_BLOCK_HEADER;
        } else if ( b->flag == QD_FLAG_BODY ) {
            b->kind = QD_BLOCK_BODY;
        } else {
            b->kind = QD_BLOCK_DATA;
        };
    };
    *declared = b->payload_size;

    /* konec bloku */
    int tail_ok = 0;
    if ( b->tail_offset + tail_size <= size ) {
        if ( format == QD_FORMAT_QDF ) {
            b->tail = qd_crc_at ( track, size, b->marker_offset, b->tail_offset ) ? QD_TAIL_CRC_OK : QD_TAIL_CRC_BAD;
            tail_ok = ( b->tail == QD_TAIL_CRC_OK );
        } else {
            b->tail = ( 0 == memcmp ( track + b->tail_offset, QD_MZQ_CRC_TEXT, QD_MZQ_TAIL_SIZE ) ) ? QD_TAIL_TEXT : QD_TAIL_TEXT_BAD;
            tail_ok = ( b->tail == QD_TAIL_TEXT );
        };
    };

    /* jiná značka a konec nesedí: tělo neznámé, konec hledat podle CRC (QDF) nebo textu (MZQ) */
    if ( raw && !tail_ok && ( b->marker != QD_MARKER ) && ( b->kind != QD_BLOCK_COUNT ) && ( b->kind != QD_BLOCK_PATTERN ) ) {
        uint32_t e = ( format == QD_FORMAT_QDF ) ? qd_crc_scan ( track, size, b->marker_offset ) : qd_text_scan ( track, size, b->marker_offset );
        if ( e ) {
            b->kind = QD_BLOCK_RAW;
            b->flag = 0;
            b->payload_offset = b->marker_offset + 1;
            b->payload_size = e - b->payload_offset;
            b->tail_offset = e;
            b->tail = ( format == QD_FORMAT_QDF ) ? QD_TAIL_CRC_OK : QD_TAIL_TEXT;
            tail_ok = 1;
        };
    };

    if ( !tail_ok && ( b->tail_offset + tail_size > size ) ) {
        if ( b->payload_offset > size ) b->payload_offset = size;
        if ( b->payload_offset + b->payload_size > size ) b->payload_size = size - b->payload_offset;
        if ( b->tail_offset > size ) b->tail_offset = size;
        b->tail = QD_TAIL_MISSING;
        b->end = size;
        return;
    };
    b->end = b->tail_offset + tail_size;
}


/**
 * @brief Zjistí, zda hned za řadou 16h za blokem (bez mezery nul) začíná další blok.
 *
 * Za řadou 16h může ležet i šum nebo zbytek starého záznamu (za každým
 * blokem QDF je obvykle 6 x 16h), proto blok musí něco doložit. Uzná se:
 *
 * - platný konec; v QDF za CRC navíc 16h nebo konec stopy (jako
 *   qd_crc_scan()), vzor po formátování jen se značkou 0A5h. V MZQ se
 *   surový blok (jiná značka, neznámá délka) nehledá: první text `CRC` by
 *   za šumem našel až konec dalšího bloku a ten by se ztratil,
 * - i bez platného konce blok se značkou 0A5h, který má tvar hlavičky
 *   (příznak 00h, délka 64), nebo těla (příznak 05h) s délkou podle hned
 *   předchozí hlavičky.
 *
 * Značka 00h se neuzná nikdy: nuly za řadou 16h jsou mezera a v QDF mají
 * platné CRC 0.
 *
 * @param track Stopa.
 * @param size Délka stopy.
 * @param format Formát stopy.
 * @param prev Předchozí blok.
 * @param m První bajt za řadou 16h (místo značky).
 * @return 1 = na m je značka dalšího bloku.
 */
static int qd_is_adjacent_block ( const uint8_t *track, uint32_t size, en_QD_FORMAT format, const st_QD_BLOCK *prev, uint32_t m ) {
    if ( ( m >= size ) || ( track[m] == 0x00 ) ) return 0;

    st_QD_BLOCK b;
    uint32_t declared;
    memset ( &b, 0, sizeof ( b ) );
    b.marker_offset = m;
    qd_block_parse ( track, size, format, 0, ( format == QD_FORMAT_QDF ), &b, &declared );

    if ( ( b.kind == QD_BLOCK_PATTERN ) && ( b.marker != QD_MARKER ) ) return 0;
    if ( b.tail == QD_TAIL_TEXT ) return 1;
    if ( ( b.tail == QD_TAIL_CRC_OK ) && ( ( b.end >= size ) || ( track[b.end] == QD_SYNC ) ) ) return 1;

    if ( b.marker != QD_MARKER ) return 0;
    if ( b.kind == QD_BLOCK_HEADER ) return 1;
    if ( ( b.kind == QD_BLOCK_BODY ) && ( prev->kind == QD_BLOCK_HEADER ) && ( prev->payload_size == QD_HEADER_SIZE ) ) {
        st_QD_FILE_HEADER hdr;
        qd_file_header_decode ( track + prev->payload_offset, &hdr );
        return declared == hdr.fsize;
    };
    return 0;
}


en_QD_ERROR qd_layout_scan ( const uint8_t *track, uint32_t size, en_QD_FORMAT format, st_QD_LAYOUT *layout ) {
    if ( !layout ) return QD_ERROR_ARG;
    memset ( layout, 0, sizeof ( *layout ) );
    if ( ( !track && size ) || ( ( format != QD_FORMAT_MZQ ) && ( format != QD_FORMAT_QDF ) ) ) return QD_ERROR_ARG;
    layout->format = format;
    layout->track_size = size;

    uint32_t gap = 0;   /* začátek úseku před dalším blokem */
    uint32_t p = 0;     /* odkud se hledá synchronizace */

    while ( p < size ) {
        uint32_t s = qd_find_sync ( track, p, size );
        if ( s >= size ) break;

        /* Sync Character Load Inhibit: další 16h nejsou data */
        uint32_t q = s;
        while ( ( q < size ) && ( track[q] == QD_SYNC ) ) q++;
        if ( q >= size ) break;

        if ( qd_is_sync_stub ( track, q, size ) ) {
            /* synchronizace bez bloku: i s bajty před ní zůstane v úseku před dalším blokem */
            p = q;
            continue;
        };

        st_QD_BLOCK b;
        uint32_t declared;
        memset ( &b, 0, sizeof ( b ) );
        b.gap_start = gap;
        b.sync_offset = s;
        b.marker_offset = q;
        b.gap_clean = 1;
        for ( uint32_t i = gap; i < s; i++ ) {
            if ( track[i] != 0x00 ) {
                b.gap_clean = 0;
                break;
            };
        };
        qd_block_parse ( track, size, format, ( layout->n_blocks == 0 ), 1, &b, &declared );

        if ( b.tail == QD_TAIL_MISSING ) {
            layout->truncated = 1;
            if ( QD_OK != qd_layout_push ( layout, &b ) ) goto alloc_error;
            break;
        };

        uint32_t e = b.end;
        while ( ( e < size ) && ( track[e] == QD_SYNC ) ) e++;
        /* blok bez mezery: poslední dva bajty řady 16h jsou jeho synchronizace */
        if ( ( e - b.end >= 2 ) && qd_is_adjacent_block ( track, size, format, &b, e ) ) e -= 2;
        b.post_sync = e - b.end;

        if ( QD_OK != qd_layout_push ( layout, &b ) ) goto alloc_error;
        gap = e;
        p = e;
    };

    /* blok s počtem useknutý hned za značkou hodnotu počtu nemá */
    if ( ( layout->n_blocks > 0 ) && ( layout->blocks[0].payload_offset < size ) ) {
        layout->has_count = 1;
        layout->count = track[layout->blocks[0].payload_offset];
    };
    return QD_OK;

alloc_error:
    qd_layout_free ( layout );
    return QD_ERROR_ALLOC;
}


uint32_t qd_layout_stray_bytes ( const uint8_t *track, const st_QD_LAYOUT *layout ) {
    if ( !track || !layout ) return 0;
    uint32_t n = 0;
    uint32_t from = 0;
    for ( uint32_t i = 0; i < layout->n_blocks; i++ ) {
        const st_QD_BLOCK *b = &layout->blocks[i];
        for ( uint32_t k = b->gap_start; k < b->sync_offset; k++ ) {
            if ( track[k] != 0x00 ) n++;
        };
        from = b->end + b->post_sync;
    };
    for ( uint32_t k = from; k < layout->track_size; k++ ) {
        if ( track[k] != 0x00 ) n++;
    };
    return n;
}


en_QD_ERROR qd_image_scan ( const st_QD_IMAGE *img, st_QD_LAYOUT *layout ) {
    if ( !img || !layout ) {
        if ( layout ) memset ( layout, 0, sizeof ( *layout ) );
        return QD_ERROR_ARG;
    };
    uint32_t size;
    uint8_t *track = qd_image_track ( img, &size );
    if ( !track ) {
        memset ( layout, 0, sizeof ( *layout ) );
        return QD_ERROR_FORMAT;
    };
    return qd_layout_scan ( track, size, img->format, layout );
}


int qd_layout_check ( const st_QD_LAYOUT *layout, st_QD_CHECK *check ) {
    if ( !layout || !check ) return -1;
    memset ( check, 0, sizeof ( *check ) );
    check->n_blocks = layout->n_blocks;
    check->truncated = layout->truncated;
    check->has_count = layout->has_count;
    check->count = layout->has_count ? layout->count : 0;
    check->count_odd = ( uint8_t ) ( check->count & 1 );

    uint32_t counted = check->count;
    if ( layout->has_count && ( layout->n_blocks < 1 + counted ) ) check->missing_blocks = 1 + counted - layout->n_blocks;

    for ( uint32_t i = 0; i < layout->n_blocks; i++ ) {
        const st_QD_BLOCK *b = &layout->blocks[i];
        int bad_tail = ( b->tail == QD_TAIL_CRC_BAD ) || ( b->tail == QD_TAIL_TEXT_BAD ) || ( b->tail == QD_TAIL_MISSING );
        if ( bad_tail ) {
            if ( i > counted ) check->extra_bad_tails++;
            else check->bad_tails++;
        };
        if ( !b->gap_clean ) check->dirty_gaps++;
        if ( b->marker != QD_MARKER ) check->nonstd_markers++;
        if ( i == 0 ) continue;
        if ( i > counted ) {
            check->extra_blocks++;
            continue;
        };
        /* v rozsahu počtu: liché pořadí = hlavička, sudé = tělo */
        if ( i & 1 ) {
            if ( b->kind != QD_BLOCK_HEADER ) check->bad_pairs++;
        } else {
            if ( b->kind != QD_BLOCK_BODY ) {
                check->bad_pairs++;
            } else if ( layout->blocks[i - 1].kind == QD_BLOCK_HEADER ) {
                check->n_files++;
            };
        };
    };

    int ok = check->has_count && !check->count_odd && !check->missing_blocks && !check->bad_pairs
        && !check->bad_tails && !check->truncated;
    return ok ? 1 : 0;
}


/* ------------------------------------------------------------------------
 * Hlavička souboru
 * ------------------------------------------------------------------------ */

void qd_file_header_decode ( const uint8_t *src, st_QD_FILE_HEADER *hdr ) {
    hdr->ftype = src[0x00];
    memcpy ( hdr->fname, src + 0x01, sizeof ( hdr->fname ) );
    memcpy ( hdr->extra, src + 0x12, sizeof ( hdr->extra ) );
    hdr->fsize = ( uint16_t ) ( src[0x14] | ( src[0x15] << 8 ) );
    hdr->fstrt = ( uint16_t ) ( src[0x16] | ( src[0x17] << 8 ) );
    hdr->fexec = ( uint16_t ) ( src[0x18] | ( src[0x19] << 8 ) );
    memcpy ( hdr->cmnt, src + 0x1A, sizeof ( hdr->cmnt ) );
}


void qd_file_header_encode ( const st_QD_FILE_HEADER *hdr, uint8_t *dst ) {
    dst[0x00] = hdr->ftype;
    memcpy ( dst + 0x01, hdr->fname, sizeof ( hdr->fname ) );
    memcpy ( dst + 0x12, hdr->extra, sizeof ( hdr->extra ) );
    dst[0x14] = ( uint8_t ) hdr->fsize;
    dst[0x15] = ( uint8_t ) ( hdr->fsize >> 8 );
    dst[0x16] = ( uint8_t ) hdr->fstrt;
    dst[0x17] = ( uint8_t ) ( hdr->fstrt >> 8 );
    dst[0x18] = ( uint8_t ) hdr->fexec;
    dst[0x19] = ( uint8_t ) ( hdr->fexec >> 8 );
    memcpy ( dst + 0x1A, hdr->cmnt, sizeof ( hdr->cmnt ) );
}


void qd_file_header_from_mzf ( const st_MZF_HEADER *mzf, en_QD_CONV conv, st_QD_FILE_HEADER *hdr ) {
    memset ( hdr, 0, sizeof ( *hdr ) );
    hdr->ftype = mzf->ftype;
    if ( conv == QD_CONV_ROM_TYPES ) {
        /* monitor QX (0F1CBh): typ 4 na 3, typ 5 na 2 */
        if ( hdr->ftype == 0x04 ) hdr->ftype = 0x03;
        else if ( hdr->ftype == 0x05 ) hdr->ftype = 0x02;
    };
    memcpy ( hdr->fname, &mzf->fname, sizeof ( hdr->fname ) );
    hdr->fsize = mzf->fsize;
    hdr->fstrt = mzf->fstrt;
    hdr->fexec = mzf->fexec;
    memcpy ( hdr->cmnt, mzf->cmnt, sizeof ( hdr->cmnt ) );
}


void qd_file_header_to_mzf ( const st_QD_FILE_HEADER *hdr, st_MZF_HEADER *mzf ) {
    memset ( mzf, 0, sizeof ( *mzf ) );
    mzf->ftype = hdr->ftype;
    memcpy ( &mzf->fname, hdr->fname, sizeof ( mzf->fname ) );
    mzf->fsize = hdr->fsize;
    mzf->fstrt = hdr->fstrt;
    mzf->fexec = hdr->fexec;
    memcpy ( mzf->cmnt, hdr->cmnt, sizeof ( hdr->cmnt ) );
}


/* ------------------------------------------------------------------------
 * Zapisovač bloků
 * ------------------------------------------------------------------------ */

/**
 * @brief Zajistí místo pro dalších n bajtů.
 * @param w Zapisovač.
 * @param n Počet bajtů.
 * @return QD_OK, QD_ERROR_NO_SPACE (mez souboru) nebo QD_ERROR_ALLOC; chybu uloží do w->error.
 */
static en_QD_ERROR qd_writer_reserve ( st_QD_WRITER *w, uint32_t n ) {
    if ( w->error != QD_OK ) return w->error;
    if ( ( uint64_t ) w->size + n > UINT32_MAX ) return w->error = QD_ERROR_NO_SPACE;
    uint32_t need = w->size + n;
    if ( w->limit && ( need > w->limit ) ) return w->error = QD_ERROR_NO_SPACE;
    if ( need > w->alloc ) {
        uint32_t na = w->alloc ? w->alloc : 4096;
        while ( na < need ) na = ( na > UINT32_MAX / 2 ) ? need : na * 2;
        uint8_t *nd = realloc ( w->data, na );
        if ( !nd ) return w->error = QD_ERROR_ALLOC;
        w->data = nd;
        w->alloc = na;
    };
    return QD_OK;
}


/**
 * @brief Zapíše n kopií bajtu b.
 * @param w Zapisovač.
 * @param b Bajt.
 * @param n Počet.
 * @pre Místo zajistil qd_writer_reserve().
 */
static void qd_writer_fill ( st_QD_WRITER *w, uint8_t b, uint32_t n ) {
    memset ( w->data + w->size, b, n );
    w->size += n;
}


en_QD_ERROR qd_writer_begin ( st_QD_WRITER *w, en_QD_FORMAT format, uint32_t limit ) {
    if ( !w ) return QD_ERROR_ARG;
    memset ( w, 0, sizeof ( *w ) );
    if ( ( format != QD_FORMAT_MZQ ) && ( format != QD_FORMAT_QDF ) ) return QD_ERROR_ARG;
    w->format = format;
    w->limit = ( limit == 0 && format == QD_FORMAT_QDF ) ? QD_QDF_FILE_SIZE : limit;
    if ( format == QD_FORMAT_QDF ) {
        if ( QD_OK != qd_writer_reserve ( w, QD_QDF_HEADER_SIZE ) ) {
            en_QD_ERROR err = w->error;
            qd_writer_free ( w );
            return err;
        };
        memcpy ( w->data, QD_QDF_SIGNATURE, QD_QDF_SIGNATURE_SIZE );
        memset ( w->data + QD_QDF_SIGNATURE_SIZE, 0xFF, QD_QDF_HEADER_SIZE - QD_QDF_SIGNATURE_SIZE );
        w->size = QD_QDF_HEADER_SIZE;
    };
    return QD_OK;
}


uint32_t qd_gap_before ( uint32_t index ) {
    if ( index == 0 ) return QD_GAP_FIRST;
    if ( index == 1 ) return QD_GAP_SECOND;
    return QD_GAP_OTHER;
}


/**
 * @brief Zapíše celý blok: mezeru, synchronizaci, značku, tělo z až dvou
 *        částí (hlavička těla a data) a konec.
 *
 * Délka mezery v QDF podle pořadí bloku (qd_gap_before()); v MZQ jeden bajt 00h.
 *
 * @param w Zapisovač.
 * @param marker Značka.
 * @param pre Začátek těla (příznak a délka, počet), smí být NULL při pre_len 0.
 * @param pre_len Délka pre.
 * @param body Data těla, smí být NULL při body_len 0.
 * @param body_len Délka body (nebo vzoru).
 * @param pattern 1 = místo dat body zapsat vzor 55h / 0AAh délky body_len.
 * @return QD_OK nebo první chyba zapisovače (uloží se do w->error).
 */
static en_QD_ERROR qd_writer_put ( st_QD_WRITER *w, uint8_t marker, const uint8_t *pre, uint32_t pre_len,
                                   const uint8_t *body, uint32_t body_len, int pattern ) {
    if ( !w ) return QD_ERROR_ARG;
    if ( w->error != QD_OK ) return w->error;
    if ( !pattern && !body && body_len ) return w->error = QD_ERROR_ARG;

    uint32_t gap, sync_before, tail, sync_after;
    if ( w->format == QD_FORMAT_QDF ) {
        gap = qd_gap_before ( w->n_blocks );
        sync_before = QD_SYNC_BEFORE;
        tail = QD_QDF_TAIL_SIZE;
        sync_after = QD_SYNC_AFTER;
    } else {
        gap = 1;
        sync_before = 2;
        tail = QD_MZQ_TAIL_SIZE;
        sync_after = 0;
    };

    uint64_t total = ( uint64_t ) gap + sync_before + 1 + pre_len + body_len + tail + sync_after;
    if ( total > UINT32_MAX ) return w->error = QD_ERROR_NO_SPACE;
    if ( QD_OK != qd_writer_reserve ( w, ( uint32_t ) total ) ) return w->error;

    qd_writer_fill ( w, 0x00, gap );
    qd_writer_fill ( w, QD_SYNC, sync_before );
    uint32_t m = w->size;
    w->data[w->size++] = marker;
    if ( pre_len ) {
        memcpy ( w->data + w->size, pre, pre_len );
        w->size += pre_len;
    };
    if ( pattern ) {
        uint8_t v = QD_FORMAT_PATTERN_FIRST;
        for ( uint32_t i = 0; i < body_len; i++ ) {
            w->data[w->size++] = v;
            v = ( uint8_t ) ~v;
        };
    } else if ( body_len ) {
        memcpy ( w->data + w->size, body, body_len );
        w->size += body_len;
    };
    if ( w->format == QD_FORMAT_QDF ) {
        uint16_t crc = qd_crc16 ( w->data + m, w->size - m );
        w->data[w->size++] = ( uint8_t ) crc;
        w->data[w->size++] = ( uint8_t ) ( crc >> 8 );
    } else {
        memcpy ( w->data + w->size, QD_MZQ_CRC_TEXT, QD_MZQ_TAIL_SIZE );
        w->size += QD_MZQ_TAIL_SIZE;
    };
    qd_writer_fill ( w, QD_SYNC, sync_after );
    w->n_blocks++;
    return QD_OK;
}


en_QD_ERROR qd_writer_count ( st_QD_WRITER *w, uint8_t marker, uint8_t count ) {
    return qd_writer_put ( w, marker, &count, 1, NULL, 0, 0 );
}


en_QD_ERROR qd_writer_block ( st_QD_WRITER *w, uint8_t marker, uint8_t flag, const uint8_t *data, uint32_t len ) {
    if ( !w ) return QD_ERROR_ARG;
    if ( len > 0xFFFF ) {
        if ( w->error == QD_OK ) w->error = QD_ERROR_LIMIT;
        return w->error;
    };
    uint8_t pre[3] = { flag, ( uint8_t ) len, ( uint8_t ) ( len >> 8 ) };
    return qd_writer_put ( w, marker, pre, sizeof ( pre ), data, len, 0 );
}


en_QD_ERROR qd_writer_pattern ( st_QD_WRITER *w, uint8_t marker, uint32_t len ) {
    return qd_writer_put ( w, marker, NULL, 0, NULL, len, 1 );
}


en_QD_ERROR qd_writer_raw ( st_QD_WRITER *w, uint8_t marker, const uint8_t *body, uint32_t len ) {
    return qd_writer_put ( w, marker, NULL, 0, body, len, 0 );
}


en_QD_ERROR qd_writer_finish ( st_QD_WRITER *w, uint32_t pad_to, st_QD_IMAGE *img ) {
    if ( !w || !img ) return QD_ERROR_ARG;
    memset ( img, 0, sizeof ( *img ) );
    if ( w->error != QD_OK ) {
        en_QD_ERROR err = w->error;
        qd_writer_free ( w );
        return err;
    };

    uint32_t target = ( w->format == QD_FORMAT_QDF ) ? QD_QDF_FILE_SIZE : pad_to;
    if ( w->size > target ) {
        if ( w->format == QD_FORMAT_QDF ) {
            qd_writer_free ( w );
            return QD_ERROR_NO_SPACE;
        };
        target = w->size;
    };
    /* bez meze, i když by doplnění nulami přesáhlo w->limit: mez hlídá zapsaná data */
    uint32_t saved_limit = w->limit;
    w->limit = 0;
    if ( ( target > w->size ) && ( QD_OK != qd_writer_reserve ( w, target - w->size ) ) ) {
        en_QD_ERROR err = w->error;
        qd_writer_free ( w );
        return err;
    };
    w->limit = saved_limit;
    if ( target > w->size ) qd_writer_fill ( w, 0x00, target - w->size );

    if ( w->size == 0 ) {
        /* prázdný MZQ: obraz má mít platný ukazatel */
        if ( QD_OK != qd_writer_reserve ( w, 1 ) ) {
            en_QD_ERROR err = w->error;
            qd_writer_free ( w );
            return err;
        };
    };
    img->format = w->format;
    img->data = w->data;
    img->size = w->size;
    memset ( w, 0, sizeof ( *w ) );
    return QD_OK;
}


void qd_writer_free ( st_QD_WRITER *w ) {
    if ( !w ) return;
    free ( w->data );
    memset ( w, 0, sizeof ( *w ) );
}
