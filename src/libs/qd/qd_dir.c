/**
 * @file   qd_dir.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 0.3.0
 * @brief  Soubory na Quick Disku: výpis, čtení, přidání, smazání, přejmenování,
 *         změna hlavičky, formátování, volné místo a setřesení.
 *
 * Popis pravidel a API je v qd_dir.h.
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

#include "qd_dir.h"
#include "qd_mzq.h"
#include "qd_qdf.h"


/** @brief Délka těla bloku hlavičky: příznak, délka (2 B) a 64 B */
#define QD_DIR_HEADER_BODY  ( 3 + QD_HEADER_SIZE )


/* ------------------------------------------------------------------------
 * Pomocné funkce
 * ------------------------------------------------------------------------ */


/**
 * @brief Zjistí, zda má blok platný konec (CRC sedí, v MZQ text `CRC`).
 * @param b Blok.
 * @return 1 = platný.
 */
static int qd_dir_tail_ok ( const st_QD_BLOCK *b ) {
    return ( b->tail == QD_TAIL_CRC_OK ) || ( b->tail == QD_TAIL_TEXT );
}


/**
 * @brief Zjistí, zda je blok za rozsahem počtu chráněný (platný konec, ne vzor).
 * @param b Blok.
 * @return 1 = chráněný.
 */
static int qd_dir_protected ( const st_QD_BLOCK *b ) {
    return qd_dir_tail_ok ( b ) && ( b->kind != QD_BLOCK_PATTERN );
}


/**
 * @brief Místo, kde začíná úsek před dalším blokem (za blokem a jeho 16h).
 * @param b Blok.
 * @return Offset ve stopě.
 */
static uint32_t qd_dir_next_at ( const st_QD_BLOCK *b ) {
    return b->end + b->post_sync;
}


/**
 * @brief Délka těla bloku: bajty mezi značkou a koncem.
 * @param b Blok.
 * @return Délka.
 */
static uint32_t qd_dir_raw_len ( const st_QD_BLOCK *b ) {
    return b->tail_offset - b->marker_offset - 1;
}


/**
 * @brief Kolik bajtů stopy zabere blok s tělem dané délky v kanonickém tvaru.
 * @param format Formát stopy.
 * @param index Pořadí bloku ve stopě od 0 (určuje mezeru v QDF).
 * @param body Délka těla (vše mezi značkou a koncem).
 * @return Počet bajtů včetně mezery a synchronizace.
 */
static uint32_t qd_dir_block_need ( en_QD_FORMAT format, uint32_t index, uint32_t body ) {
    if ( format == QD_FORMAT_QDF ) {
        return qd_gap_before ( index ) + QD_SYNC_BEFORE + 1 + body + QD_QDF_TAIL_SIZE + QD_SYNC_AFTER;
    };
    return 1 + 2 + 1 + body + QD_MZQ_TAIL_SIZE;
}


/**
 * @brief Zapíše blok v kanonickém tvaru formátu na místo `at`.
 *
 * MZQ: 00h, 16h 16h, značka, tělo, text `CRC`. QDF: qd_qdf_put_raw()
 * s mezerou qd_gap_before(index).
 *
 * @param format Formát stopy.
 * @param track Stopa.
 * @param size Délka stopy.
 * @param at Kde blok začíná (mezera).
 * @param index Pořadí bloku ve stopě od 0.
 * @param marker Značka.
 * @param body Tělo bloku.
 * @param len Délka těla.
 * @param end Výstup: první bajt za blokem.
 * @return QD_OK; QD_ERROR_NO_SPACE (nic se nezapíše).
 */
static en_QD_ERROR qd_dir_emit ( en_QD_FORMAT format, uint8_t *track, uint32_t size, uint32_t at, uint32_t index,
                                 uint8_t marker, const uint8_t *body, uint32_t len, uint32_t *end ) {
    if ( format == QD_FORMAT_QDF ) {
        return qd_qdf_put_raw ( track, size, at, qd_gap_before ( index ), marker, body, len, end );
    };
    uint64_t need = qd_dir_block_need ( format, index, len );
    if ( ( at > size ) || ( need > ( uint64_t ) ( size - at ) ) ) return QD_ERROR_NO_SPACE;
    uint32_t p = at;
    track[p++] = 0x00;
    track[p++] = QD_SYNC;
    track[p++] = QD_SYNC;
    track[p++] = marker;
    if ( len ) memcpy ( track + p, body, len );
    p += len;
    memcpy ( track + p, QD_MZQ_CRC_TEXT, QD_MZQ_TAIL_SIZE );
    p += QD_MZQ_TAIL_SIZE;
    *end = p;
    return QD_OK;
}


/**
 * @brief Po úpravě těla bloku na místě dopočítá jeho CRC (jen QDF).
 * @param format Formát stopy.
 * @param track Stopa.
 * @param b Blok (polohy se nemění).
 */
static void qd_dir_fix_crc ( en_QD_FORMAT format, uint8_t *track, const st_QD_BLOCK *b ) {
    if ( format != QD_FORMAT_QDF ) return;
    uint16_t crc = qd_crc16 ( track + b->marker_offset, b->tail_offset - b->marker_offset );
    track[b->tail_offset] = ( uint8_t ) crc;
    track[b->tail_offset + 1] = ( uint8_t ) ( crc >> 8 );
}


/**
 * @brief Přepíše hodnotu bloku s počtem.
 * @param format Formát stopy.
 * @param track Stopa.
 * @param b Blok s počtem.
 * @param count Nová hodnota.
 */
static void qd_dir_set_count ( en_QD_FORMAT format, uint8_t *track, const st_QD_BLOCK *b, uint8_t count ) {
    track[b->payload_offset] = count;
    qd_dir_fix_crc ( format, track, b );
}


/**
 * @brief Porovná jména souborů po první 0Dh včetně (nejvýš 17 B).
 * @param a Jméno.
 * @param b Jméno.
 * @return 1 = shodná.
 */
static int qd_dir_name_eq ( const uint8_t *a, const uint8_t *b ) {
    for ( uint32_t i = 0; i < sizeof ( ( ( st_QD_FILE_HEADER* ) 0 )->fname ); i++ ) {
        if ( a[i] != b[i] ) return 0;
        if ( a[i] == MZF_FNAME_TERMINATOR ) return 1;
    };
    return 1;
}


/**
 * @brief Najde jiný soubor se stejným jménem v rozsahu počtu.
 * @param track Stopa.
 * @param lay Rozbor (neporušený rozsah počtu).
 * @param fname Hledané jméno (17 B).
 * @param skip Pořadí souboru, které se přeskočí (UINT32_MAX = žádné).
 * @return 1 = jméno má jiný soubor.
 */
static int qd_dir_name_taken ( const uint8_t *track, const st_QD_LAYOUT *lay, const uint8_t *fname, uint32_t skip ) {
    for ( uint32_t i = 0; 1 + 2 * i < lay->count; i++ ) {
        if ( i == skip ) continue;
        const st_QD_BLOCK *b = &lay->blocks[1 + 2 * i];
        if ( b->kind != QD_BLOCK_HEADER ) continue;
        st_QD_FILE_HEADER h;
        qd_file_header_decode ( track + b->payload_offset, &h );
        if ( qd_dir_name_eq ( h.fname, fname ) ) return 1;
    };
    return 0;
}


/**
 * @brief Najde první chráněný blok za rozsahem počtu, jehož synchronizace
 *        začíná před `limit`.
 * @param lay Rozbor.
 * @param limit Mez (offset ve stopě).
 * @return Index bloku, nebo 0, když takový není (blok 0 je vždy blok s počtem).
 */
static uint32_t qd_dir_first_protected ( const st_QD_LAYOUT *lay, uint32_t limit ) {
    for ( uint32_t j = ( uint32_t ) lay->count + 1; j < lay->n_blocks; j++ ) {
        const st_QD_BLOCK *b = &lay->blocks[j];
        if ( qd_dir_protected ( b ) && ( b->sync_offset < limit ) ) return j;
    };
    return 0;
}


/**
 * @brief Rozebere obraz a ověří, že jde upravit: blok s počtem, sudý počet
 *        nejvýš QD_COUNT_MAX, všechny bloky v rozsahu počtu celé.
 * @param img Obraz.
 * @param lay Výstup; při chybě uvolněný.
 * @return QD_OK; QD_ERROR_ARG; QD_ERROR_FORMAT; QD_ERROR_NO_COUNT;
 *         QD_ERROR_DAMAGED; QD_ERROR_ALLOC.
 */
static en_QD_ERROR qd_dir_prepare ( const st_QD_IMAGE *img, st_QD_LAYOUT *lay ) {
    memset ( lay, 0, sizeof ( *lay ) );
    if ( !img || !img->data ) return QD_ERROR_ARG;
    if ( ( img->format != QD_FORMAT_MZQ ) && ( img->format != QD_FORMAT_QDF ) ) return QD_ERROR_FORMAT;
    en_QD_ERROR err = qd_image_scan ( img, lay );
    if ( err != QD_OK ) return err;
    err = QD_OK;
    if ( !lay->has_count ) {
        err = QD_ERROR_NO_COUNT;
    } else if ( ( lay->count & 1 ) || ( lay->count > QD_COUNT_MAX ) ) {
        err = QD_ERROR_DAMAGED;
    } else if ( lay->n_blocks < ( uint32_t ) lay->count + 1 ) {
        err = QD_ERROR_DAMAGED;
    } else if ( lay->truncated && ( lay->n_blocks - 1 <= lay->count ) ) {
        err = QD_ERROR_DAMAGED;
    };
    if ( err != QD_OK ) qd_layout_free ( lay );
    return err;
}


/**
 * @brief Nahradí data obrazu novým bufferem.
 * @param img Obraz.
 * @param data Nová data (převezme je obraz).
 * @param size Délka.
 */
static void qd_dir_replace ( st_QD_IMAGE *img, uint8_t *data, uint32_t size ) {
    free ( img->data );
    img->data = data;
    img->size = size;
}


/* ------------------------------------------------------------------------
 * Výpis
 * ------------------------------------------------------------------------ */


en_QD_ERROR qd_dir_open ( const st_QD_IMAGE *img, st_QD_DIR *dir ) {
    if ( !dir ) return QD_ERROR_ARG;
    memset ( dir, 0, sizeof ( *dir ) );
    if ( !img || !img->data ) return QD_ERROR_ARG;
    if ( ( img->format != QD_FORMAT_MZQ ) && ( img->format != QD_FORMAT_QDF ) ) return QD_ERROR_FORMAT;

    en_QD_ERROR err = qd_image_scan ( img, &dir->layout );
    if ( err != QD_OK ) return err;
    qd_layout_check ( &dir->layout, &dir->check );
    const st_QD_LAYOUT *lay = &dir->layout;
    if ( !lay->has_count ) return QD_OK;

    const uint8_t *track = qd_image_track ( img, NULL );
    dir->count_invalid = ( ( lay->count & 1 ) || ( lay->count > QD_COUNT_MAX ) ) ? 1 : 0;

    /* bloky 1 až last patří souborům */
    uint32_t last = lay->count;
    if ( last > lay->n_blocks - 1 ) last = lay->n_blocks - 1;
    uint32_t n = ( last + 1 ) / 2;
    if ( n ) {
        dir->entries = calloc ( n, sizeof ( st_QD_DIR_ENTRY ) );
        if ( !dir->entries ) {
            qd_dir_close ( dir );
            return QD_ERROR_ALLOC;
        };
    };
    dir->n_entries = n;

    for ( uint32_t i = 0; i < n; i++ ) {
        st_QD_DIR_ENTRY *e = &dir->entries[i];
        uint32_t h = 1 + 2 * i;
        const st_QD_BLOCK *hb = &lay->blocks[h];
        e->index = i;
        e->header_block = h;
        if ( ( hb->kind == QD_BLOCK_HEADER ) && ( hb->payload_size == QD_HEADER_SIZE ) ) {
            qd_file_header_decode ( track + hb->payload_offset, &e->hdr );
        } else {
            e->flags |= QD_DIR_F_HEADER_KIND;
        };
        if ( !qd_dir_tail_ok ( hb ) ) e->flags |= QD_DIR_F_HEADER_TAIL;

        if ( h + 1 > last ) {
            e->body_block = QD_DIR_NO_BLOCK;
            e->flags |= QD_DIR_F_BODY_MISSING;
            continue;
        };
        const st_QD_BLOCK *bb = &lay->blocks[h + 1];
        e->body_block = h + 1;
        e->body_flag = bb->flag;
        e->body_size = bb->payload_size;
        if ( bb->kind != QD_BLOCK_BODY ) e->flags |= QD_DIR_F_BODY_KIND;
        if ( !qd_dir_tail_ok ( bb ) ) e->flags |= QD_DIR_F_BODY_TAIL;
        if ( !( e->flags & QD_DIR_F_HEADER_KIND ) && ( e->hdr.fsize != e->body_size ) ) e->flags |= QD_DIR_F_SIZE_MISMATCH;
    };

    for ( uint32_t j = ( uint32_t ) lay->count + 1; j < lay->n_blocks; j++ ) {
        if ( qd_dir_protected ( &lay->blocks[j] ) ) dir->n_protected++;
    };
    return QD_OK;
}


void qd_dir_close ( st_QD_DIR *dir ) {
    if ( !dir ) return;
    qd_layout_free ( &dir->layout );
    free ( dir->entries );
    memset ( dir, 0, sizeof ( *dir ) );
}


int qd_dir_find ( const st_QD_DIR *dir, const uint8_t *fname ) {
    if ( !dir || !fname ) return -1;
    for ( uint32_t i = 0; i < dir->n_entries; i++ ) {
        const st_QD_DIR_ENTRY *e = &dir->entries[i];
        if ( e->flags & QD_DIR_F_HEADER_KIND ) continue;
        if ( qd_dir_name_eq ( e->hdr.fname, fname ) ) return ( int ) i;
    };
    return -1;
}


en_QD_ERROR qd_dir_body ( const st_QD_IMAGE *img, const st_QD_DIR *dir, uint32_t index,
                          const uint8_t **data, uint32_t *len ) {
    if ( data ) *data = NULL;
    if ( len ) *len = 0;
    if ( !img || !dir || !data || !len ) return QD_ERROR_ARG;
    if ( index >= dir->n_entries ) return QD_ERROR_NOT_FOUND;
    const st_QD_DIR_ENTRY *e = &dir->entries[index];
    if ( e->body_block == QD_DIR_NO_BLOCK ) return QD_ERROR_DAMAGED;
    uint32_t tsize;
    const uint8_t *track = qd_image_track ( img, &tsize );
    const st_QD_BLOCK *b = &dir->layout.blocks[e->body_block];
    if ( !track || ( b->payload_offset + b->payload_size > tsize ) ) return QD_ERROR_ARG;
    *data = track + b->payload_offset;
    *len = b->payload_size;
    return QD_OK;
}


en_QD_ERROR qd_dir_read_mzf ( const st_QD_IMAGE *img, const st_QD_DIR *dir, uint32_t index, st_MZF **mzf ) {
    if ( mzf ) *mzf = NULL;
    if ( !mzf ) return QD_ERROR_ARG;
    const uint8_t *data;
    uint32_t len;
    en_QD_ERROR err = qd_dir_body ( img, dir, index, &data, &len );
    if ( err != QD_OK ) return err;
    const st_QD_DIR_ENTRY *e = &dir->entries[index];
    if ( e->flags & QD_DIR_F_HEADER_KIND ) return QD_ERROR_DAMAGED;
    if ( len > MZF_MAX_BODY_SIZE ) return QD_ERROR_DAMAGED;

    st_MZF *m = calloc ( 1, sizeof ( st_MZF ) );
    if ( !m ) return QD_ERROR_ALLOC;
    m->body = malloc ( len ? len : 1 );
    if ( !m->body ) {
        free ( m );
        return QD_ERROR_ALLOC;
    };
    qd_file_header_to_mzf ( &e->hdr, &m->header );
    m->header.fsize = ( uint16_t ) len;
    if ( len ) memcpy ( m->body, data, len );
    m->body_size = len;
    *mzf = m;
    return QD_OK;
}


en_QD_ERROR qd_dir_space ( const st_QD_IMAGE *img, uint32_t limit, st_QD_DIR_SPACE *space ) {
    if ( !space ) return QD_ERROR_ARG;
    memset ( space, 0, sizeof ( *space ) );
    st_QD_LAYOUT lay;
    en_QD_ERROR err = qd_dir_prepare ( img, &lay );
    if ( err != QD_OK ) return err;

    uint32_t tsize;
    qd_image_track ( img, &tsize );
    uint32_t end = ( img->format == QD_FORMAT_QDF ) ? tsize : ( limit ? limit : QD_MZQ_MAX_SIZE );
    uint32_t used = qd_dir_next_at ( &lay.blocks[lay.count] );
    uint32_t j = qd_dir_first_protected ( &lay, end );
    if ( j ) {
        end = lay.blocks[j].sync_offset;
        space->blocked = 1;
    };
    space->used = used;
    space->end = end;
    space->free_bytes = ( end > used ) ? end - used : 0;
    space->files = lay.count / 2;
    space->files_left = QD_DIR_FILES_MAX - space->files;

    uint32_t hdr_need = qd_dir_block_need ( img->format, lay.count + 1u, QD_DIR_HEADER_BODY );
    uint32_t body_base = qd_dir_block_need ( img->format, lay.count + 2u, 3 );
    if ( space->files_left && ( space->free_bytes >= hdr_need + body_base ) ) {
        space->fits = 1;
        uint32_t m = space->free_bytes - hdr_need - body_base;
        space->max_body = ( m > MZF_MAX_BODY_SIZE ) ? MZF_MAX_BODY_SIZE : m;
    };
    qd_layout_free ( &lay );
    return QD_OK;
}


/* ------------------------------------------------------------------------
 * Úpravy
 * ------------------------------------------------------------------------ */


en_QD_ERROR qd_dir_add ( st_QD_IMAGE *img, const st_QD_FILE_HEADER *hdr, const uint8_t *data, uint32_t len,
                         uint32_t limit, unsigned opts ) {
    if ( !img || !hdr || ( !data && len ) ) return QD_ERROR_ARG;
    if ( len > MZF_MAX_BODY_SIZE ) return QD_ERROR_LIMIT;
    if ( hdr->fsize != len ) return QD_ERROR_ARG;

    st_QD_LAYOUT lay;
    en_QD_ERROR err = qd_dir_prepare ( img, &lay );
    if ( err != QD_OK ) return err;

    uint32_t count = lay.count;
    uint32_t tsize;
    uint8_t *track = qd_image_track ( img, &tsize );
    uint32_t at = qd_dir_next_at ( &lay.blocks[count] );
    uint32_t end = at + qd_dir_block_need ( img->format, count + 1, QD_DIR_HEADER_BODY )
        + qd_dir_block_need ( img->format, count + 2, len + 3 );

    if ( count + 2 > QD_COUNT_MAX ) {
        err = QD_ERROR_LIMIT;
    } else if ( !( opts & QD_DIR_OPT_ALLOW_DUP ) && qd_dir_name_taken ( track, &lay, hdr->fname, UINT32_MAX ) ) {
        err = QD_ERROR_EXISTS;
    } else if ( !( opts & QD_DIR_OPT_FORCE ) && qd_dir_first_protected ( &lay, end ) ) {
        err = QD_ERROR_PROTECTED;
    } else if ( img->format == QD_FORMAT_QDF ) {
        if ( end > tsize ) err = QD_ERROR_NO_SPACE;
    } else {
        uint32_t lim = limit ? limit : QD_MZQ_MAX_SIZE;
        if ( end > lim ) err = QD_ERROR_NO_SPACE;
    };

    uint8_t *body = NULL;
    if ( err == QD_OK ) {
        body = malloc ( len + 3 );
        if ( !body ) err = QD_ERROR_ALLOC;
    };
    if ( ( err == QD_OK ) && ( img->format == QD_FORMAT_MZQ ) && ( end > img->size ) ) {
        uint8_t *nd = realloc ( img->data, end );
        if ( !nd ) {
            err = QD_ERROR_ALLOC;
        } else {
            memset ( nd + img->size, 0x00, end - img->size );
            img->data = nd;
            img->size = end;
            track = qd_image_track ( img, &tsize );
        };
    };

    if ( err == QD_OK ) {
        uint8_t hbody[QD_DIR_HEADER_BODY] = { QD_FLAG_HEADER, QD_HEADER_SIZE, 0 };
        qd_file_header_encode ( hdr, hbody + 3 );
        body[0] = QD_FLAG_BODY;
        body[1] = ( uint8_t ) len;
        body[2] = ( uint8_t ) ( len >> 8 );
        if ( len ) memcpy ( body + 3, data, len );
        uint32_t p;
        qd_dir_emit ( img->format, track, tsize, at, count + 1, QD_MARKER, hbody, sizeof ( hbody ), &p );
        qd_dir_emit ( img->format, track, tsize, p, count + 2, QD_MARKER, body, len + 3, &p );
        qd_dir_set_count ( img->format, track, &lay.blocks[0], ( uint8_t ) ( count + 2 ) );
    };
    free ( body );
    qd_layout_free ( &lay );
    return err;
}


en_QD_ERROR qd_dir_add_mzf ( st_QD_IMAGE *img, const st_MZF *mzf, en_QD_CONV conv, uint32_t limit, unsigned opts ) {
    if ( !img || !mzf ) return QD_ERROR_ARG;
    uint32_t len = mzf->header.fsize;
    if ( ( len && !mzf->body ) || ( mzf->body_size < len ) ) return QD_ERROR_ARG;
    st_QD_FILE_HEADER hdr;
    qd_file_header_from_mzf ( &mzf->header, conv, &hdr );
    return qd_dir_add ( img, &hdr, mzf->body, len, limit, opts );
}


en_QD_ERROR qd_dir_delete ( st_QD_IMAGE *img, uint32_t index ) {
    st_QD_LAYOUT lay;
    en_QD_ERROR err = qd_dir_prepare ( img, &lay );
    if ( err != QD_OK ) return err;
    uint32_t count = lay.count;
    if ( index >= count / 2 ) {
        qd_layout_free ( &lay );
        return QD_ERROR_NOT_FOUND;
    };

    uint32_t tsize;
    const uint8_t *orig = qd_image_track ( img, &tsize );
    uint32_t h = 1 + 2 * index;
    uint32_t at = lay.blocks[h].gap_start;
    uint32_t old_end = qd_dir_next_at ( &lay.blocks[count] );

    /* délka souborů za smazaným v kanonickém tvaru */
    uint32_t new_end = at;
    for ( uint32_t k = h + 2; k <= count; k++ ) {
        new_end += qd_dir_block_need ( img->format, k - 2, qd_dir_raw_len ( &lay.blocks[k] ) );
    };

    uint8_t *buf = NULL;
    uint32_t buf_size = 0;
    if ( img->format == QD_FORMAT_QDF ) {
        if ( new_end > tsize ) {
            err = QD_ERROR_NO_SPACE;
        } else if ( new_end > old_end ) {
            /* kanonické mezery jsou delší než původní: zápis by sáhl za soubory */
            uint32_t j = qd_dir_first_protected ( &lay, new_end );
            if ( j ) err = QD_ERROR_PROTECTED;
        };
        buf_size = img->size;
    } else {
        /* MZQ: zbytek proudu za soubory se posune na nový konec */
        uint32_t len = new_end + ( tsize - old_end );
        buf_size = ( len > tsize ) ? len : tsize;
        if ( buf_size > QD_MZQ_MAX_SIZE && buf_size > tsize ) err = QD_ERROR_NO_SPACE;
    };

    if ( err == QD_OK ) {
        buf = calloc ( buf_size, 1 );
        if ( !buf ) err = QD_ERROR_ALLOC;
    };
    if ( err != QD_OK ) {
        qd_layout_free ( &lay );
        return err;
    };

    uint8_t *track;
    uint32_t track_size;
    if ( img->format == QD_FORMAT_QDF ) {
        memcpy ( buf, img->data, img->size );
        track = buf + QD_QDF_HEADER_SIZE;
        track_size = tsize;
    } else {
        memcpy ( buf, orig, at );
        track = buf;
        track_size = buf_size;
    };

    uint32_t p = at;
    for ( uint32_t k = h + 2; k <= count; k++ ) {
        const st_QD_BLOCK *b = &lay.blocks[k];
        qd_dir_emit ( img->format, track, track_size, p, k - 2, b->marker, orig + b->marker_offset + 1, qd_dir_raw_len ( b ), &p );
    };

    if ( img->format == QD_FORMAT_QDF ) {
        if ( p < old_end ) memset ( track + p, 0x00, old_end - p );
    } else {
        memcpy ( track + p, orig + old_end, tsize - old_end );
        /* prodloužený proud zkrátit o nuly na konci zpět k původní délce */
        uint32_t len = p + ( tsize - old_end );
        while ( ( len > tsize ) && ( track[len - 1] == 0x00 ) ) len--;
        if ( len < tsize ) len = tsize;
        buf_size = len;
    };
    qd_dir_set_count ( img->format, track, &lay.blocks[0], ( uint8_t ) ( count - 2 ) );

    qd_dir_replace ( img, buf, buf_size );
    qd_layout_free ( &lay );
    return QD_OK;
}


en_QD_ERROR qd_dir_set_header ( st_QD_IMAGE *img, uint32_t index, const st_QD_FILE_HEADER *hdr, unsigned opts ) {
    if ( !hdr ) return QD_ERROR_ARG;
    st_QD_LAYOUT lay;
    en_QD_ERROR err = qd_dir_prepare ( img, &lay );
    if ( err != QD_OK ) return err;

    uint8_t *track = qd_image_track ( img, NULL );
    const st_QD_BLOCK *b = ( index < ( uint32_t ) lay.count / 2 ) ? &lay.blocks[1 + 2 * index] : NULL;
    if ( !b ) {
        err = QD_ERROR_NOT_FOUND;
    } else if ( ( b->kind != QD_BLOCK_HEADER ) || ( b->payload_size != QD_HEADER_SIZE ) ) {
        err = QD_ERROR_DAMAGED;
    } else if ( !( opts & QD_DIR_OPT_ALLOW_DUP ) && qd_dir_name_taken ( track, &lay, hdr->fname, index ) ) {
        err = QD_ERROR_EXISTS;
    } else {
        qd_file_header_encode ( hdr, track + b->payload_offset );
        qd_dir_fix_crc ( img->format, track, b );
    };
    qd_layout_free ( &lay );
    return err;
}


en_QD_ERROR qd_dir_rename ( st_QD_IMAGE *img, uint32_t index, const uint8_t *fname, unsigned opts ) {
    if ( !fname ) return QD_ERROR_ARG;
    st_QD_DIR dir;
    en_QD_ERROR err = qd_dir_open ( img, &dir );
    if ( err != QD_OK ) return err;
    st_QD_FILE_HEADER hdr;
    if ( index >= dir.n_entries ) {
        err = QD_ERROR_NOT_FOUND;
    } else {
        hdr = dir.entries[index].hdr;
        memcpy ( hdr.fname, fname, sizeof ( hdr.fname ) );
    };
    qd_dir_close ( &dir );
    if ( err != QD_OK ) return err;
    return qd_dir_set_header ( img, index, &hdr, opts );
}


en_QD_ERROR qd_dir_format ( st_QD_IMAGE *img ) {
    if ( !img || !img->data ) return QD_ERROR_ARG;
    st_QD_IMAGE n;
    en_QD_ERROR err;
    if ( img->format == QD_FORMAT_MZQ ) {
        err = qd_mzq_new_formatted ( &n );
        if ( ( err == QD_OK ) && ( img->size > n.size ) ) {
            uint8_t *nd = realloc ( n.data, img->size );
            if ( !nd ) {
                qd_image_free ( &n );
                return QD_ERROR_ALLOC;
            };
            memset ( nd + n.size, 0x00, img->size - n.size );
            n.data = nd;
            n.size = img->size;
        };
    } else if ( img->format == QD_FORMAT_QDF ) {
        err = qd_qdf_new_formatted ( &n );
        if ( ( err == QD_OK ) && ( img->size >= QD_QDF_HEADER_SIZE ) ) memcpy ( n.data, img->data, QD_QDF_HEADER_SIZE );
    } else {
        return QD_ERROR_FORMAT;
    };
    if ( err != QD_OK ) return err;
    qd_dir_replace ( img, n.data, n.size );
    return QD_OK;
}


en_QD_ERROR qd_dir_compact ( st_QD_IMAGE *img, unsigned opts ) {
    st_QD_LAYOUT lay;
    en_QD_ERROR err = qd_dir_prepare ( img, &lay );
    if ( err != QD_OK ) return err;

    if ( !( opts & QD_DIR_OPT_FORCE ) && qd_dir_first_protected ( &lay, UINT32_MAX ) ) {
        qd_layout_free ( &lay );
        return QD_ERROR_PROTECTED;
    };

    const uint8_t *track = qd_image_track ( img, NULL );
    uint32_t limit = 0;
    if ( img->format == QD_FORMAT_MZQ ) limit = ( img->size > QD_MZQ_MAX_SIZE ) ? img->size : QD_MZQ_MAX_SIZE;
    st_QD_WRITER w;
    err = qd_writer_begin ( &w, img->format, limit );
    if ( err != QD_OK ) {
        qd_layout_free ( &lay );
        return err;
    };
    qd_writer_count ( &w, lay.blocks[0].marker, lay.count );
    for ( uint32_t k = 1; k < lay.n_blocks; k++ ) {
        const st_QD_BLOCK *b = &lay.blocks[k];
        if ( ( k > lay.count ) && !qd_dir_protected ( b ) ) continue;
        qd_writer_raw ( &w, b->marker, track + b->marker_offset + 1, qd_dir_raw_len ( b ) );
    };
    st_QD_IMAGE n;
    err = qd_writer_finish ( &w, ( img->format == QD_FORMAT_MZQ ) ? img->size : 0, &n );
    if ( err == QD_OK ) {
        if ( img->format == QD_FORMAT_QDF ) memcpy ( n.data, img->data, QD_QDF_HEADER_SIZE );
        qd_dir_replace ( img, n.data, n.size );
    };
    qd_layout_free ( &lay );
    return err;
}
