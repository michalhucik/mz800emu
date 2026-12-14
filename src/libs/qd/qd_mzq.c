/**
 * @file   qd_mzq.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 0.1.0
 * @brief  Obrazy Quick Disku ve formátu MZQ: nový obraz, kontrola, načtení a uložení.
 *
 * Popis formátu a API je v qd_mzq.h.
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

#include "qd_mzq.h"


en_QD_ERROR qd_mzq_new_formatted ( st_QD_IMAGE *img ) {
    if ( !img ) return QD_ERROR_ARG;
    memset ( img, 0, sizeof ( *img ) );

    st_QD_WRITER w;
    en_QD_ERROR err = qd_writer_begin ( &w, QD_FORMAT_MZQ, QD_MZQ_MAX_SIZE );
    if ( err != QD_OK ) return err;
    qd_writer_count ( &w, QD_MARKER, 0 );
    qd_writer_pattern ( &w, QD_MARKER, QD_FORMAT_PATTERN_SIZE );
    return qd_writer_finish ( &w, 0, img );
}


en_QD_ERROR qd_mzq_new_blank ( st_QD_IMAGE *img, uint32_t size ) {
    if ( !img ) return QD_ERROR_ARG;
    memset ( img, 0, sizeof ( *img ) );
    if ( ( size == 0 ) || ( size > QD_MZQ_MAX_SIZE ) ) return QD_ERROR_ARG;
    uint8_t *buf = calloc ( size, 1 );
    if ( !buf ) return QD_ERROR_ALLOC;
    img->format = QD_FORMAT_MZQ;
    img->data = buf;
    img->size = size;
    return QD_OK;
}


en_QD_ERROR qd_mzq_check ( const st_QD_IMAGE *img, st_QD_CHECK *check, int *oversize ) {
    st_QD_CHECK local;
    if ( !check ) check = &local;
    memset ( check, 0, sizeof ( *check ) );
    if ( oversize ) *oversize = 0;
    if ( !img ) return QD_ERROR_ARG;
    if ( img->format != QD_FORMAT_MZQ ) return QD_ERROR_FORMAT;

    int over = ( img->size > QD_MZQ_MAX_SIZE );
    if ( oversize ) *oversize = over;

    st_QD_LAYOUT layout;
    en_QD_ERROR err = qd_image_scan ( img, &layout );
    if ( err != QD_OK ) return err;
    int ok = qd_layout_check ( &layout, check );
    qd_layout_free ( &layout );
    return ( ok == 1 && !over ) ? QD_OK : QD_ERROR_FORMAT;
}


en_QD_ERROR qd_mzq_load ( st_QD_IMAGE *img, st_HANDLER *h ) {
    en_QD_ERROR err = qd_image_load ( img, h );
    if ( err != QD_OK ) return err;
    if ( ( img->format != QD_FORMAT_MZQ ) || ( img->size > QD_MZQ_MAX_SIZE ) ) {
        qd_image_free ( img );
        return QD_ERROR_FORMAT;
    };
    return QD_OK;
}


en_QD_ERROR qd_mzq_save ( const st_QD_IMAGE *img, st_HANDLER *h ) {
    if ( !img || !h ) return QD_ERROR_ARG;
    if ( img->format != QD_FORMAT_MZQ ) return QD_ERROR_FORMAT;
    return qd_image_save ( img, h );
}
