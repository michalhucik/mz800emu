/**
 * @file   test_tmz_player.c
 * @brief  Smoke test playeru TMZ: profil ROM-800-NOMINAL, blok, CMT stream.
 *
 * Sestaví MZF s tělem 1 KB v paměti, vytvoří z něj blok TMZ profilem
 * ROM-800-NOMINAL a přehraje ho playerem při 44 100 Hz a při GDGCLK_BASE.
 * Ověřuje délku a velikost streamu a chování bloku Pause 0 (stop pásky).
 * Naměřené hodnoty se vypisují na výstup testu (printf).
 *
 * Dále blok TZX 0x19 (Generalized Data): signál shodný s bloky 0x12 a 0x13,
 * meze počtu pulzů a délky, vadná data; text "Unknown" u neznámého bloku;
 * sbalení dat do kusů BASICu a jejich přečtení z bloku 0x45.
 */

#include "mztest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "libs/mzf/mzf.h"
#include "libs/mzf/mzf_tools.h"
#include "libs/tzx/tzx.h"
#include "libs/tmz/tmz_profile.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_player.h"
#include "libs/cmt_stream/cmt_stream.h"
#include "mzarch/mz800/gdg/mz800_gdgclk.h"

/** @brief Velikost těla testovacího MZF. */
#define BODY_SIZE 1024

/** @brief Sestaví blok ROM-800-NOMINAL z MZF 1 KB; volající uvolní tmz_block_free(). */
static st_TZX_BLOCK* build_test_block ( void ) {
    st_MZF_HEADER header;
    uint8_t body[BODY_SIZE];
    memset ( &header, 0, sizeof ( header ) );
    header.ftype = 0x01;
    mzf_tools_set_fname ( &header, "EMUTEST" );
    header.fsize = BODY_SIZE;
    header.fstrt = 0x1200;
    header.fexec = 0x1200;
    for ( int i = 0; i < BODY_SIZE; i++ ) body[i] = (uint8_t) ( i & 0xFF );

    st_TMZ_PROFILE_ARGS args;
    tmz_profile_args_init ( &args );
    en_TMZ_PROFILE_ERROR perr = 0;
    st_TZX_BLOCK *blk = tmz_profile_build_block ( "ROM-800-NOMINAL", &args, &header, body, BODY_SIZE, &perr );
    TEST_ASSERT_NOT_NULL ( blk );
    return blk;
}

/** @brief Hlavní smoke test: 44 100 Hz a GDGCLK_BASE. */
void test_player_rates ( void ) {
    st_TZX_BLOCK *blk = build_test_block ();

    st_TMZ_PLAYER_CONFIG cfg;
    en_TMZ_PLAYER_ERROR err = TMZ_PLAYER_OK;
    tmz_player_config_init ( &cfg );
    cfg.sample_rate = 44100;
    st_CMT_STREAM *s1 = tmz_player_play_block ( blk, &cfg, &err );
    TEST_ASSERT_NOT_NULL ( s1 );
    TEST_ASSERT_EQUAL_INT ( TMZ_PLAYER_OK, err );
    double len1 = cmt_stream_get_length ( s1 );
    uint32_t size1 = (uint32_t) cmt_stream_get_size ( s1 );
    printf ( "TMZ 44100 Hz: length=%.4f s size=%u B err=%d\n", len1, (unsigned) size1, (int) err );
    TEST_ASSERT_TRUE ( len1 >= 10.0 && len1 <= 40.0 );

    err = TMZ_PLAYER_OK;
    cfg.sample_rate = GDGCLK_BASE;
    st_CMT_STREAM *s2 = tmz_player_play_block ( blk, &cfg, &err );
    printf ( "TMZ GDGCLK_BASE (%u Hz): stream=%s err=%d\n", (unsigned) GDGCLK_BASE, s2 ? "ok" : "NULL", (int) err );
    if ( s2 ) {
        double len2 = cmt_stream_get_length ( s2 );
        uint32_t size2 = (uint32_t) cmt_stream_get_size ( s2 );
        printf ( "TMZ GDGCLK_BASE: length=%.4f s size=%u B ratio_len=%.5f ratio_size=%.3f\n",
                 len2, (unsigned) size2, len2 / len1, (double) size2 / size1 );
        TEST_ASSERT_TRUE ( fabs ( len2 - len1 ) <= 0.01 * len1 );
        TEST_ASSERT_TRUE ( size2 <= 4u * size1 );
        cmt_stream_destroy ( s2 );
    }
    TEST_ASSERT_NOT_NULL ( s2 );
    TEST_ASSERT_EQUAL_INT ( TMZ_PLAYER_OK, err );

    cmt_stream_destroy ( s1 );
    tmz_block_free ( blk );
}

/** @brief Blok TZX 0x20 Pause 0 (stop pásky) nevytváří stream a není chybou. */
void test_pause_zero_returns_null ( void ) {
    uint8_t data[2] = { 0x00, 0x00 };
    st_TZX_BLOCK blk;
    memset ( &blk, 0, sizeof ( blk ) );
    blk.id = TZX_BLOCK_ID_PAUSE;
    blk.length = 2;
    blk.data = data;

    st_TMZ_PLAYER_CONFIG cfg;
    tmz_player_config_init ( &cfg );
    cfg.sample_rate = 44100;
    en_TMZ_PLAYER_ERROR err = TMZ_PLAYER_ERROR_NULL_INPUT;
    st_CMT_STREAM *s = tmz_player_play_block ( &blk, &cfg, &err );
    TEST_ASSERT_NULL ( s );
    TEST_ASSERT_EQUAL_INT ( TMZ_PLAYER_OK, err );
}

/**
 * @brief Vygeneruje signál bloku TZX v paměti (44 100 Hz, výchozí takt) od nízké úrovně.
 * @param id ID bloku. @param data Data bloku bez ID. @param len Délka dat.
 * @param[in,out] level Úroveň signálu. @param[out] err Výsledek generátoru.
 * @return Vstream (uvolnit cmt_vstream_destroy()), nebo NULL.
 */
static st_CMT_VSTREAM* gen ( uint8_t id, const uint8_t *data, uint32_t len, uint8_t *level, en_TZX_ERROR *err ) {
    st_TZX_BLOCK b;
    memset ( &b, 0, sizeof ( b ) );
    b.id = id;
    b.length = len;
    b.data = (uint8_t*) data;
    st_TZX_CONFIG cfg;
    tzx_config_init ( &cfg );
    cfg.sample_rate = 44100;
    return tzx_generate_block ( &b, &cfg, level, err );
}

/** @brief Ověří, že dva bloky dají bajtově stejný signál a stejnou výslednou úroveň. */
static void check_same_signal ( uint8_t id1, const uint8_t *d1, uint32_t n1, uint8_t id2, const uint8_t *d2, uint32_t n2 ) {
    uint8_t l1 = 0, l2 = 0;
    en_TZX_ERROR e1 = TZX_ERROR_NULL_INPUT, e2 = TZX_ERROR_NULL_INPUT;
    st_CMT_VSTREAM *a = gen ( id1, d1, n1, &l1, &e1 );
    st_CMT_VSTREAM *b = gen ( id2, d2, n2, &l2, &e2 );
    TEST_ASSERT_EQUAL_INT ( TZX_OK, e1 );
    TEST_ASSERT_EQUAL_INT ( TZX_OK, e2 );
    TEST_ASSERT_NOT_NULL ( a );
    TEST_ASSERT_NOT_NULL ( b );
    TEST_ASSERT_TRUE ( a->scans > 0 );
    TEST_ASSERT_EQUAL_UINT64 ( a->scans, b->scans );
    TEST_ASSERT_EQUAL_UINT32 ( a->size, b->size );
    TEST_ASSERT_EQUAL_MEMORY ( a->data, b->data, a->size );
    TEST_ASSERT_EQUAL_UINT8 ( l1, l2 );
    cmt_vstream_destroy ( a );
    cmt_vstream_destroy ( b );
}

/** @brief Blok 0x19 jen s pilotem: 1 symbol s 1 pulzem délky ticks, opakovaný rep krát. */
#define GDB_PILOT( ticks, rep ) { 20, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, \
                                  0, ( ticks ) & 0xFF, ( ticks ) >> 8, 0, ( rep ) & 0xFF, ( rep ) >> 8 }

/** @brief Pilot bloku 0x19 = čistý tón 0x12, pilot s daty = posloupnost pulzů 0x13. */
void test_generalized_data_signal ( void ) {
    static const uint8_t pilot[] = GDB_PILOT ( 1000, 11 );
    static const uint8_t tone[] = { 0xE8, 0x03, 11, 0 };
    check_same_signal ( TZX_BLOCK_ID_GENERALIZED_DATA, pilot, sizeof ( pilot ), TZX_BLOCK_ID_PURE_TONE, tone, sizeof ( tone ) );

    /* pilot 2x 3500 T; data 0, 1, 1 (abeceda 2 symbolů: 1000 T a 2000 + 500 T), 1 bit na symbol */
    static const uint8_t data[] = { 32, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 3, 0, 0, 0, 2, 2,
        0, 0xAC, 0x0D, 0, 2, 0,
        0, 0xE8, 0x03, 0, 0, 0, 0xD0, 0x07, 0xF4, 0x01,
        0x60 };
    uint8_t fixed[sizeof ( data )];
    memcpy ( fixed, data, sizeof ( data ) );
    fixed[0] = sizeof ( data ) - 4;
    static const uint8_t pulses[] = { 7, 0xAC, 0x0D, 0xAC, 0x0D, 0xE8, 0x03, 0xD0, 0x07, 0xF4, 0x01, 0xD0, 0x07, 0xF4, 0x01 };
    check_same_signal ( TZX_BLOCK_ID_GENERALIZED_DATA, fixed, sizeof ( fixed ),
                        TZX_BLOCK_ID_PULSE_SEQUENCE, pulses, sizeof ( pulses ) );
}

/** @brief Vadná data bloku 0x19 generátor odmítne a úroveň nezmění. */
void test_generalized_data_invalid ( void ) {
    static const uint8_t good[] = GDB_PILOT ( 1000, 11 );
    /* { offset, hodnota }: délka, počet pulzů symbolu 0, tabulka delší než data, polarita 4, index mimo abecedu, opakování 0 */
    static const uint8_t patch[][2] = { { 0, 19 }, { 10, 0 }, { 10, 9 }, { 18, 4 }, { 21, 1 }, { 22, 0 } };
    for ( size_t i = 0; i < sizeof ( patch ) / sizeof ( patch[0] ); i++ ) {
        uint8_t bad[sizeof ( good )];
        memcpy ( bad, good, sizeof ( good ) );
        bad[patch[i][0]] = patch[i][1];
        uint8_t level = 1;
        en_TZX_ERROR err = TZX_OK;
        TEST_ASSERT_NULL ( gen ( TZX_BLOCK_ID_GENERALIZED_DATA, bad, sizeof ( bad ), &level, &err ) );
        TEST_ASSERT_EQUAL_INT ( TZX_ERROR_INVALID_BLOCK, err );
        TEST_ASSERT_EQUAL_UINT8 ( 1, level );
    }
    static const uint8_t empty[4] = { 0, 0, 0, 0 };
    uint8_t level = 0;
    en_TZX_ERROR err = TZX_OK;
    TEST_ASSERT_NULL ( gen ( TZX_BLOCK_ID_GENERALIZED_DATA, empty, sizeof ( empty ), &level, &err ) );
    TEST_ASSERT_EQUAL_INT ( TZX_ERROR_INVALID_BLOCK, err );
}

/**
 * @brief Blok 0x19 má mez počtu pulzů i délky signálu jako ostatní bloky.
 *
 * Datové symboly bez bitů (abeceda 1 symbolu) dají z 22 B dat libovolný počet
 * pulzů. 770 000 pulzů po 65535 T (3,5 MHz) je přes 4 h a pod mezí počtu pulzů,
 * 760 000 pulzů je pod oběma mezemi.
 */
void test_generalized_data_limits ( void ) {
    static const struct { uint32_t count; uint16_t ticks; en_TZX_ERROR err; } c[] = {
        { 760000, 65535, TZX_OK },
        { 770000, 65535, TZX_ERROR_UNSUPPORTED },
        { TZX_GENERALIZED_MAX_PULSES, 100, TZX_OK },
        { TZX_GENERALIZED_MAX_PULSES + 1, 100, TZX_ERROR_UNSUPPORTED },
    };
    for ( size_t i = 0; i < sizeof ( c ) / sizeof ( c[0] ); i++ ) {
        uint8_t d[21] = { 17, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            (uint8_t) c[i].count, (uint8_t) ( c[i].count >> 8 ), (uint8_t) ( c[i].count >> 16 ), (uint8_t) ( c[i].count >> 24 ),
            1, 1, 0, (uint8_t) c[i].ticks, (uint8_t) ( c[i].ticks >> 8 ) };
        uint8_t level = 0;
        en_TZX_ERROR err = TZX_ERROR_NULL_INPUT;
        st_CMT_VSTREAM *vs = gen ( TZX_BLOCK_ID_GENERALIZED_DATA, d, sizeof ( d ), &level, &err );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( c[i].err, err, "result of the limit check" );
        TEST_ASSERT_TRUE ( ( vs != NULL ) == ( c[i].err == TZX_OK ) );
        if ( vs ) cmt_vstream_destroy ( vs );
    }
}

/** @brief Neznámý blok poznají volající podle přesného textu "Unknown". */
void test_unknown_block_name ( void ) {
    TEST_ASSERT_EQUAL_STRING ( "Unknown", tzx_block_id_name ( 0x1F ) );
    TEST_ASSERT_EQUAL_STRING ( "Unknown", tmz_block_id_name ( 0x1F ) );
    TEST_ASSERT_EQUAL_STRING ( "MZ File", tmz_block_id_name ( TMZ_BLOCK_ID_MZ_FILE ) );
}

/** @brief tmz_basic_pack() a tmz_block_bsd_chunks(): ID kusů, doplnění nulami, meze, blok 0x45 tam a zpět. */
void test_basic_chunks ( void ) {
    uint8_t body[300];
    for ( int i = 0; i < 300; i++ ) body[i] = (uint8_t) ( i + 1 );
    uint16_t n = 99;
    uint8_t *chunks = tmz_basic_pack ( body, sizeof ( body ), &n );
    TEST_ASSERT_NOT_NULL ( chunks );
    TEST_ASSERT_EQUAL_UINT16 ( 2, n );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, chunks[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, chunks[1] );
    TEST_ASSERT_EQUAL_MEMORY ( body, chunks + 2, 256 );
    TEST_ASSERT_EQUAL_HEX8 ( 0xFF, chunks[TMZ_BASIC_CHUNK_SIZE] );
    TEST_ASSERT_EQUAL_HEX8 ( 0xFF, chunks[TMZ_BASIC_CHUNK_SIZE + 1] );
    TEST_ASSERT_EQUAL_MEMORY ( body + 256, chunks + TMZ_BASIC_CHUNK_SIZE + 2, 44 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, chunks[TMZ_BASIC_CHUNK_SIZE + 2 + 44] );

    /* blok 0x45: DWORD délka, struktura s hlavičkou, kusy */
    st_TMZ_MZ_BASIC_DATA raw;
    memset ( &raw, 0, sizeof ( raw ) );
    raw.mzf_header.ftype = 0x04;
    raw.chunk_count = n;
    const uint32_t total = 4 + sizeof ( raw ) + n * TMZ_BASIC_CHUNK_SIZE;
    uint8_t *data = calloc ( 1, total );
    TEST_ASSERT_NOT_NULL ( data );
    memcpy ( data + 4, &raw, sizeof ( raw ) );
    memcpy ( data + 4 + sizeof ( raw ), chunks, (size_t) n * TMZ_BASIC_CHUNK_SIZE );
    st_TZX_BLOCK b;
    memset ( &b, 0, sizeof ( b ) );
    b.id = TMZ_BLOCK_ID_MZ_BASIC_DATA;
    b.length = total;
    b.data = data;
    st_MZF_HEADER hdr;
    uint8_t *out = NULL;
    uint16_t cnt = 0;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, tmz_block_bsd_chunks ( &b, &hdr, &out, &cnt ) );
    TEST_ASSERT_EQUAL_UINT16 ( n, cnt );
    TEST_ASSERT_EQUAL_HEX8 ( 0x04, hdr.ftype );
    TEST_ASSERT_EQUAL_MEMORY ( chunks, out, (size_t) n * TMZ_BASIC_CHUNK_SIZE );
    free ( out );
    b.length = total - 1; /* useknutý poslední kus */
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, tmz_block_bsd_chunks ( &b, &hdr, &out, &cnt ) );
    TEST_ASSERT_NULL ( out );
    TEST_ASSERT_EQUAL_UINT16 ( 0, cnt );
    free ( data );
    free ( chunks );

    chunks = tmz_basic_pack ( NULL, 0, &n ); /* prázdný vstup = jen závěrečný kus */
    TEST_ASSERT_NOT_NULL ( chunks );
    TEST_ASSERT_EQUAL_UINT16 ( 1, n );
    TEST_ASSERT_EQUAL_HEX8 ( 0xFF, chunks[0] );
    free ( chunks );
    TEST_ASSERT_NULL ( tmz_basic_pack ( body, (size_t) TMZ_BASIC_MAX_CHUNKS * TMZ_BASIC_CHUNK_DATA_SIZE + 1, &n ) );
    TEST_ASSERT_EQUAL_UINT16 ( 0, n );
}

void setUp ( void ) {
}

void tearDown ( void ) {
}

int main ( int argc, char *argv[] ) {
    mztest_parse_args ( argc, argv );
    mztest_init ();
    UNITY_BEGIN ();
    RUN_TEST ( test_player_rates );
    RUN_TEST ( test_pause_zero_returns_null );
    RUN_TEST ( test_generalized_data_signal );
    RUN_TEST ( test_generalized_data_invalid );
    RUN_TEST ( test_generalized_data_limits );
    RUN_TEST ( test_unknown_block_name );
    RUN_TEST ( test_basic_chunks );
    int result = UNITY_END ();
    mztest_teardown ();
    return result;
}
