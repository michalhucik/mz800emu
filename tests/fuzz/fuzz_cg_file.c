/**
 * @file   fuzz_cg_file.c
 * @brief  Fuzzovací cíl: načtení sady znaků okna Character Generator (cg_file).
 *
 * Modul cg_file.c čte soubory zvolené uživatelem: binární data sady znaků,
 * tělo souboru MZF a body RGBA dekódovaného archu PNG. Je čistý (nečte
 * globály jádra, nealokuje, nepracuje se soubory), takže cíl nepotřebuje
 * inicializovaný emulátor a linkuje jen cg_file.c, cg_edit.c a cg_glyph.c.
 *
 * Vstup má hlavičku @ref FUZZ_CG_HEADER bajtů s volbami, které v aplikaci
 * zadává uživatel v dialogu (offset, počet, cílový znak, přiřazení, pořadí
 * bitů, tvar cílové sady), a za ní obsah souboru:
 *
 * | Bajt | Význam |
 * |------|--------|
 * | 0    | bit 0 přiřazení (0 LINEAR, 1 BY_CODE), bit 1 pořadí bitů dat, bit 2 pořadí bitů cíle, bity 4 a 5 režim (0 binární data, 1 tělo MZF, 2 body PNG) |
 * | 1    | bit 0: počet sad - 1; bity 1 až 7: výška PNG / 8 (režim 2) |
 * | 2, 3 | znaků v sadě (little-endian) |
 * | 4, 5 | kód prvního znaku sady |
 * | 6, 7 | offset prvního znaku v datech; v režimu MZF adresa v paměti Z80 |
 * | 8, 9 | počet znaků (LINEAR) |
 * | 10, 11 | index prvního cílového znaku |
 * | 12   | režim 2: bit 0 šířka (0 = 256, 1 = 248), bity 1 až 3 přídavek k délce řádku |
 *
 * Cílová sada má na haldě přesně `chars * 8` bajtů a obsah souboru blok
 * přesné délky, takže přístup mimo ně zachytí sanitizér adres. Návratové
 * kódy se nekontrolují, vadný soubor i vadné volby má modul odmítnout chybou.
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

#include "emulator/debugger/cg/cg_file.h"

/** @brief Délka hlavičky vstupu s volbami načtení. */
#define FUZZ_CG_HEADER 13u

/** @brief Největší zpracovaný vstup; MZF má nejvýš 128 + 65535 B, arch PNG 256 x 128 bodů. */
#define FUZZ_CG_MAX_INPUT ( 256u * 1024u )


/**
 * @brief Slovo little-endian z hlavičky vstupu.
 * @param p Ukazatel na dva bajty; nesmí být NULL.
 * @return Hodnota 0 až 65535.
 */
static unsigned fuzz_cg_le16 ( const uint8_t *p ) {
    return (unsigned) p[0] | ( (unsigned) p[1] << 8 );
}


/**
 * @brief Načte binární data (nebo tělo MZF) do cílové sady.
 *
 * @param hdr  Hlavička vstupu (@ref FUZZ_CG_HEADER bajtů).
 * @param file Obsah souboru; nesmí být NULL.
 * @param len  Délka obsahu (smí být 0).
 * @param mzf  Nenulové = soubor je MZF: offset se odvodí z adresy přes hlavičku MZF.
 * @param d    Cílová sada (platná podle invariantů st_CG_DATA).
 * @param t    Tvar cíle (smí být neplatný, modul ho kontroluje).
 */
static void fuzz_cg_bin ( const uint8_t *hdr, const uint8_t *file, size_t len, int mzf, st_CG_DATA *d, const st_CG_FILE_LAYOUT *t ) {
    st_CG_FILE_BIN o;
    memset ( &o, 0, sizeof ( o ) );
    o.offset = fuzz_cg_le16 ( hdr + 6 );
    o.count = fuzz_cg_le16 ( hdr + 8 );
    o.to = fuzz_cg_le16 ( hdr + 10 );
    o.map = ( hdr[0] & 1u ) ? CG_FILE_MAP_BY_CODE : CG_FILE_MAP_LINEAR;
    o.order = ( hdr[0] & 2u ) ? CG_BIT7_LEFT : CG_BIT0_LEFT;

    if ( mzf ) {
        /* adresa znaků v paměti -> offset v těle -> offset v souboru */
        st_CG_FILE_MZF m;
        memset ( &m, 0, sizeof ( m ) );
        if ( CG_FILE_OK != cg_file_mzf_parse ( file, len, &m ) ) return;
        size_t body_offset = 0;
        if ( !cg_file_mzf_addr_offset ( &m, (uint32_t) o.offset, &body_offset ) ) return;
        o.offset = CG_FILE_MZF_HEADER + body_offset;
    }

    unsigned n = 0;
    (void) cg_file_bin_avail ( len, o.offset );
    (void) cg_file_bin_check ( len, &o, t, &n );

    st_CG_CHARSET changed;
    cg_charset_clear ( &changed );
    if ( CG_FILE_OK == cg_file_bin_load ( file, len, &o, t, d, &changed, &n ) ) {
        st_CG_RUN runs[CG_EDIT_RUNS_MAX];
        (void) cg_charset_count ( &changed );
        (void) cg_charset_runs ( &changed, runs );
    }
}


/**
 * @brief Načte body RGBA jako arch PNG do cílové sady.
 *
 * Obrázek dostane buffer přesně `(h - 1) * stride + w * 4` bajtů (poslední
 * řádek bez výplně), aby sanitizér zachytil čtení za poslední bod. Chybějící
 * body jsou nulové (průhledné).
 *
 * @param hdr  Hlavička vstupu.
 * @param file Body ze vstupu; nesmí být NULL.
 * @param len  Počet bajtů bodů.
 * @param d    Cílová sada.
 */
static void fuzz_cg_png ( const uint8_t *hdr, const uint8_t *file, size_t len, st_CG_DATA *d ) {
    const unsigned w = ( hdr[12] & 1u ) ? 248u : CG_FILE_PNG_W;
    const unsigned h = ( (unsigned) hdr[1] >> 1 ) * 8u; /* 0 až 1016, i neplatné hodnoty */
    const size_t stride = (size_t) w * 4u + ( ( hdr[12] >> 1 ) & 7u );
    const unsigned to = fuzz_cg_le16 ( hdr + 10 );

    (void) cg_file_png_size_ok ( w, h );
    if ( h == 0 ) return; /* obrázek bez řádků nemá žádný bod */

    const size_t need = (size_t) ( h - 1u ) * stride + (size_t) w * 4u;
    uint8_t *rgba = (uint8_t*) calloc ( need, 1 );
    if ( !rgba ) return;
    memcpy ( rgba, file, len < need ? len : need );

    st_CG_CHARSET changed;
    cg_charset_clear ( &changed );
    unsigned n = 0;
    st_CG_FILE_PNG_INFO info;
    memset ( &info, 0, sizeof ( info ) );
    (void) cg_file_png_load ( rgba, w, h, stride, to, d, &changed, &n, &info );
    free ( rgba );
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Hlavička s volbami a obsah souboru (viz popis souboru).
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size < FUZZ_CG_HEADER || size > FUZZ_CG_MAX_INPUT ) return 0;

    st_CG_FILE_LAYOUT t;
    t.sets = ( data[1] & 1u ) + 1u;
    t.per_set = fuzz_cg_le16 ( data + 2 );
    t.first_code = fuzz_cg_le16 ( data + 4 );

    /* Cílová sada musí splnit invarianty st_CG_DATA (1 až CG_CHARS_MAX znaků).
     * Když tvar ze vstupu dává platný počet, má ho i sada; jinak má sada 256
     * znaků a modul má vrátit CG_FILE_ERR_RANGE. */
    unsigned chars = 256u;
    if ( t.per_set >= 1u && t.per_set <= CG_CHARS_MAX / t.sets ) chars = t.sets * t.per_set;

    st_CG_DATA d;
    d.chars = chars;
    d.order = ( data[0] & 4u ) ? CG_BIT7_LEFT : CG_BIT0_LEFT;
    d.data = (uint8_t*) calloc ( (size_t) chars * CG_CHAR_BYTES, 1 );
    if ( !d.data ) return 0;

    /* obsah souboru v bloku přesné délky (délka 0 -> 1 bajt, který se nečte) */
    const size_t len = size - FUZZ_CG_HEADER;
    uint8_t *file = (uint8_t*) malloc ( len ? len : 1 );
    if ( !file ) {
        free ( d.data );
        return 0;
    }
    if ( len ) memcpy ( file, data + FUZZ_CG_HEADER, len );

    switch ( ( data[0] >> 4 ) & 3u ) {
        case 1:
            fuzz_cg_bin ( data, file, len, 1, &d, &t );
            break;
        case 2:
            fuzz_cg_png ( data, file, len, &d );
            break;
        default:
            fuzz_cg_bin ( data, file, len, 0, &d, &t );
            break;
    }

    /* uložení celé sady zpět do binárních dat */
    {
        st_CG_FONT f;
        f.data = d.data;
        f.chars = d.chars;
        f.order = d.order;
        const size_t out_size = (size_t) d.chars * CG_CHAR_BYTES;
        uint8_t *out = (uint8_t*) malloc ( out_size );
        if ( out ) {
            (void) cg_file_bin_save ( &f, 0, d.chars, CG_BIT7_LEFT, out, out_size );
            free ( out );
        }
    }

    free ( file );
    free ( d.data );
    return 0;
}
