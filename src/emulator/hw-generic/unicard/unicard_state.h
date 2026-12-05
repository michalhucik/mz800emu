/*
 * File:   unicard_state.h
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
 * @file unicard_state.h
 * @brief Zápis a čtení neprůhledného bloku stavu modulu firmwaru (snapshot).
 *
 * Společná vrstva: jen kódování čísel a řetězců (little endian, pevné šířky),
 * obsah a verzi formátu bloku určuje modul (st_UNICARD_FW_DESC.state_save,
 * state_load). Čtení hlídá konec dat: po přečtení za koncem je `err` 1
 * a další čtení vracejí nuly a NULL.
 */

#ifndef UNICARD_STATE_H
#define UNICARD_STATE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>
#include <glib.h>


    /**
     * @brief Čtecí kurzor bloku stavu.
     *
     * Invariant: `pos` <= `len`. Data nevlastní (platí po dobu volání state_load).
     */
    typedef struct st_UNICARD_STATE_R {
        const uint8_t *p;   /**< Data bloku. */
        size_t len;         /**< Délka dat. */
        size_t pos;         /**< Pozice čtení. */
        int err;            /**< 1 = čtení za koncem dat (blok je poškozený nebo jiného formátu). */
    } st_UNICARD_STATE_R;


    /** @brief Připíše bajt. @param out Výstup. @param v Hodnota. */
    extern void unicard_state_put_u8 ( GByteArray *out, uint8_t v );
    /** @brief Připíše 16 bitů (little endian). @param out Výstup. @param v Hodnota. */
    extern void unicard_state_put_u16 ( GByteArray *out, uint16_t v );
    /** @brief Připíše 32 bitů (little endian). @param out Výstup. @param v Hodnota. */
    extern void unicard_state_put_u32 ( GByteArray *out, uint32_t v );
    /** @brief Připíše 64 bitů (little endian). @param out Výstup. @param v Hodnota. */
    extern void unicard_state_put_u64 ( GByteArray *out, uint64_t v );
    /** @brief Připíše bajty beze změny. @param out Výstup. @param p Data. @param n Délka. */
    extern void unicard_state_put_bytes ( GByteArray *out, const void *p, size_t n );
    /**
     * @brief Připíše řetězec: délka (32 bitů) a bajty bez nuly; NULL = délka FFFFFFFFh.
     * @param out Výstup.
     * @param s Řetězec nebo NULL.
     */
    extern void unicard_state_put_str ( GByteArray *out, const char *s );

    /**
     * @brief Nastaví kurzor na začátek dat.
     * @param r Kurzor.
     * @param p Data (může být NULL při `len` 0).
     * @param len Délka.
     */
    extern void unicard_state_reader_init ( st_UNICARD_STATE_R *r, const uint8_t *p, size_t len );
    /** @brief Přečte bajt. @param r Kurzor. @return Hodnota, 0 za koncem. */
    extern uint8_t unicard_state_get_u8 ( st_UNICARD_STATE_R *r );
    /** @brief Přečte 16 bitů. @param r Kurzor. @return Hodnota, 0 za koncem. */
    extern uint16_t unicard_state_get_u16 ( st_UNICARD_STATE_R *r );
    /** @brief Přečte 32 bitů. @param r Kurzor. @return Hodnota, 0 za koncem. */
    extern uint32_t unicard_state_get_u32 ( st_UNICARD_STATE_R *r );
    /** @brief Přečte 64 bitů. @param r Kurzor. @return Hodnota, 0 za koncem. */
    extern uint64_t unicard_state_get_u64 ( st_UNICARD_STATE_R *r );
    /**
     * @brief Přečte `n` bajtů.
     * @param r Kurzor.
     * @param dst Cíl; za koncem dat se vyplní nulami.
     * @param n Délka.
     */
    extern void unicard_state_get_bytes ( st_UNICARD_STATE_R *r, void *dst, size_t n );
    /**
     * @brief Přečte řetězec zapsaný unicard_state_put_str().
     * @param r Kurzor.
     * @return Nový řetězec (g_free volající), NULL pro uložené NULL nebo za koncem dat.
     */
    extern char* unicard_state_get_str ( st_UNICARD_STATE_R *r );


#ifdef __cplusplus
}
#endif

#endif /* UNICARD_STATE_H */
