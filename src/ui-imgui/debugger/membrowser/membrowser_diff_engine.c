/**
 * @file membrowser_diff_engine.c
 * @brief Diff engine - implementace (V5).
 *
 * Pure C - kompiluje se nezávisle na ImGui/dbgapi/SDL. Smí volat jen
 * stdint + stdbool. Žádný stdio/stdlib.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#include "membrowser_diff_engine.h"

#include <stddef.h>

uint64_t membrowser_diff_compute ( const uint8_t *a, uint64_t size_a,
                                    const uint8_t *b, uint64_t size_b,
                                    membrowser_diff_byte_cb_t cb,
                                    void *user,
                                    st_MB_DIFF_STATS *stats )
{
    if ( !stats ) return 0;

    stats->size_a = size_a;
    stats->size_b = size_b;
    stats->compared_bytes = ( size_a < size_b ) ? size_a : size_b;
    stats->total_bytes = ( size_a > size_b ) ? size_a : size_b;
    stats->changed = 0;
    stats->size_mismatch = ( size_a != size_b );

    /* Společný prefix - per-byte porovnání + callback. */
    if ( stats->compared_bytes > 0 && a && b ) {
        for ( uint64_t i = 0; i < stats->compared_bytes; i++ ) {
            if ( a[i] != b[i] ) {
                stats->changed++;
                if ( cb ) {
                    if ( !cb ( user, i, a[i], b[i] ) ) {
                        /* Iterace přerušena - changed obsahuje jen
                         * bajty doiterované; tail mismatch i tak připočteme
                         * níže (= konsistentní celkový pohled). */
                        break;
                    }
                }
            }
        }
    }

    /* Tail mismatch - delší strana se celá počítá jako changed. */
    if ( stats->size_mismatch ) {
        uint64_t tail = ( size_a > size_b )
            ? ( size_a - size_b ) : ( size_b - size_a );
        stats->changed += tail;
    }

    return stats->changed;
}


double membrowser_diff_changed_percent ( const st_MB_DIFF_STATS *stats )
{
    if ( !stats || stats->total_bytes == 0 ) return 0.0;
    return ( double ) stats->changed / ( double ) stats->total_bytes * 100.0;
}


bool membrowser_diff_is_changed ( const uint8_t *a, uint64_t size_a,
                                   const uint8_t *b, uint64_t size_b,
                                   uint64_t offset )
{
    bool in_a = ( a != NULL ) && ( offset < size_a );
    bool in_b = ( b != NULL ) && ( offset < size_b );

    if ( in_a && in_b ) {
        return a[offset] != b[offset];
    }
    if ( !in_a && !in_b ) {
        /* Offset mimo oba buffery - "neexistuje" v obou, neoznačujeme. */
        return false;
    }
    /* Jen jedna strana má bajt - tail mismatch. */
    return true;
}


/**
 * @brief Má řádek výpisu aspoň jednu změněnou pozici?
 * @param a      Buffer A.
 * @param size_a Velikost A.
 * @param b      Buffer B.
 * @param size_b Velikost B.
 * @param first  Offset první pozice řádku.
 * @param count  Počet pozic řádku.
 * @return true = řádek se změnou.
 */
static bool diff_row_changed ( const uint8_t *a, uint64_t size_a,
                               const uint8_t *b, uint64_t size_b,
                               uint64_t first, uint32_t count )
{
    const uint64_t end = first + count;
    const uint64_t common = ( size_a < size_b ) ? size_a : size_b;
    /* pozice mimo kratší zdroj (a uvnitř delšího) jsou změněné */
    const uint64_t longer = ( size_a > size_b ) ? size_a : size_b;
    if ( end > common && first < longer ) return true;
    if ( !a || !b ) return false;
    const uint64_t stop = ( end < common ) ? end : common;
    for ( uint64_t off = first; off < stop; off++ ) {
        if ( a[off] != b[off] ) return true;
    }
    return false;
}


uint32_t membrowser_diff_rows_changed_only ( const uint8_t *a, uint64_t size_a,
                                             const uint8_t *b, uint64_t size_b,
                                             uint32_t bytes_per_row,
                                             st_MB_DIFF_VIEW_ROW *out, uint32_t cap,
                                             uint32_t *changed_rows )
{
    if ( !a ) size_a = 0;
    if ( !b ) size_b = 0;
    uint32_t n = 0;
    uint32_t changed = 0;
    if ( bytes_per_row == 0 ) {
        if ( changed_rows ) *changed_rows = 0;
        return 0;
    }
    const uint64_t total = ( size_a > size_b ) ? size_a : size_b;
    const uint64_t rows = ( total + bytes_per_row - 1 ) / bytes_per_row;
    uint32_t hidden = 0;
    uint32_t hidden_first = 0;
    for ( uint64_t r = 0; r < rows; r++ ) {
        if ( diff_row_changed ( a, size_a, b, size_b, r * bytes_per_row, bytes_per_row ) ) {
            if ( hidden > 0 ) {
                if ( out && n < cap ) {
                    out[n].row = hidden_first;
                    out[n].hidden = hidden;
                }
                n++;
                hidden = 0;
            }
            if ( out && n < cap ) {
                out[n].row = ( uint32_t ) r;
                out[n].hidden = 0;
            }
            n++;
            changed++;
        } else {
            if ( hidden == 0 ) hidden_first = ( uint32_t ) r;
            hidden++;
        }
    }
    if ( hidden > 0 ) {
        if ( out && n < cap ) {
            out[n].row = hidden_first;
            out[n].hidden = hidden;
        }
        n++;
    }
    if ( changed_rows ) *changed_rows = changed;
    return n;
}
