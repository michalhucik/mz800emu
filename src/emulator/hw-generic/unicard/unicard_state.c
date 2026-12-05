/*
 * File:   unicard_state.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

/**
 * @file unicard_state.c
 * @brief Kódování bloku stavu modulu firmwaru (unicard_state.h).
 */

#include <string.h>

#include "unicard_state.h"


void unicard_state_put_u8 ( GByteArray *out, uint8_t v ) {
    g_byte_array_append ( out, &v, 1 );
}


void unicard_state_put_u16 ( GByteArray *out, uint16_t v ) {
    uint8_t b[2] = { (uint8_t) v, (uint8_t) ( v >> 8 ) };
    g_byte_array_append ( out, b, 2 );
}


void unicard_state_put_u32 ( GByteArray *out, uint32_t v ) {
    uint8_t b[4];
    for ( int i = 0; i < 4; i++ ) b[i] = (uint8_t) ( v >> ( 8 * i ) );
    g_byte_array_append ( out, b, 4 );
}


void unicard_state_put_u64 ( GByteArray *out, uint64_t v ) {
    uint8_t b[8];
    for ( int i = 0; i < 8; i++ ) b[i] = (uint8_t) ( v >> ( 8 * i ) );
    g_byte_array_append ( out, b, 8 );
}


void unicard_state_put_bytes ( GByteArray *out, const void *p, size_t n ) {
    if ( n ) g_byte_array_append ( out, (const guint8*) p, (guint) n );
}


void unicard_state_put_str ( GByteArray *out, const char *s ) {
    if ( !s ) {
        unicard_state_put_u32 ( out, 0xFFFFFFFFu );
        return;
    }
    size_t n = strlen ( s );
    unicard_state_put_u32 ( out, (uint32_t) n );
    unicard_state_put_bytes ( out, s, n );
}


void unicard_state_reader_init ( st_UNICARD_STATE_R *r, const uint8_t *p, size_t len ) {
    r->p = p;
    r->len = p ? len : 0;
    r->pos = 0;
    r->err = 0;
}


void unicard_state_get_bytes ( st_UNICARD_STATE_R *r, void *dst, size_t n ) {
    if ( r->err || ( r->len - r->pos ) < n ) {
        r->err = 1;
        r->pos = r->len;
        if ( dst && n ) memset ( dst, 0, n );
        return;
    }
    if ( dst && n ) memcpy ( dst, &r->p[r->pos], n );
    r->pos += n;
}


uint8_t unicard_state_get_u8 ( st_UNICARD_STATE_R *r ) {
    uint8_t v;
    unicard_state_get_bytes ( r, &v, 1 );
    return v;
}


uint16_t unicard_state_get_u16 ( st_UNICARD_STATE_R *r ) {
    uint8_t b[2];
    unicard_state_get_bytes ( r, b, 2 );
    return (uint16_t) ( b[0] | ( b[1] << 8 ) );
}


uint32_t unicard_state_get_u32 ( st_UNICARD_STATE_R *r ) {
    uint8_t b[4];
    unicard_state_get_bytes ( r, b, 4 );
    uint32_t v = 0;
    for ( int i = 3; i >= 0; i-- ) v = ( v << 8 ) | b[i];
    return v;
}


uint64_t unicard_state_get_u64 ( st_UNICARD_STATE_R *r ) {
    uint8_t b[8];
    unicard_state_get_bytes ( r, b, 8 );
    uint64_t v = 0;
    for ( int i = 7; i >= 0; i-- ) v = ( v << 8 ) | b[i];
    return v;
}


char* unicard_state_get_str ( st_UNICARD_STATE_R *r ) {
    uint32_t n = unicard_state_get_u32 ( r );
    if ( r->err || n == 0xFFFFFFFFu ) return NULL;
    if ( ( r->len - r->pos ) < n ) {
        r->err = 1;
        r->pos = r->len;
        return NULL;
    }
    char *s = g_malloc ( (gsize) n + 1 );
    memcpy ( s, &r->p[r->pos], n );
    s[n] = 0;
    r->pos += n;
    return s;
}
