/**
 * @file test_unicard_pcb_state.c
 * @brief Unit testy načtení stavu modelu pcb lwIP v modulech uc3-0.26 a uc3-0.37.
 *
 * Každý modul má vlastní kopii modelu (bez sdíleného kódu), test proto
 * prochází obě zvlášť: platný stav se načte beze chyby, stav s rozbitou
 * frontou odesílání (počet pbuf nad TCP_SND_QUEUELEN, nesouhlasný součet
 * segmentů nebo pbuf, potvrzeno víc než délka segmentu, segment nad MSS)
 * nastaví `r.err` a pcb nechá volné. Vypnutý modul (UNICARD_FW_DISABLE_*)
 * se přeskočí.
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <string.h>

#include "hw-generic/unicard/unicard_state.h"

#ifndef UNICARD_FW_DISABLE_UC3_026
#include "hw-generic/unicard/fw/uc3_026/uc3_026_net_int.h"

/** @brief Druh poškození stavu pcb 026 pro check_026(). */
typedef enum {
    BREAK_026_NONE = 0,     /**< Platný stav (dva segmenty, tři pbuf, část potvrzená). */
    BREAK_026_QUEUELEN,     /**< `queuelen` 9 (nad UC3_026_TCP_SND_QUEUELEN) i v segmentu. */
    BREAK_026_PBUF_SUM,     /**< `queuelen` nesouhlasí se součtem `npbuf`. */
    BREAK_026_BYTE_SUM,     /**< Součet `len - acked` nesouhlasí s `tx_len`. */
    BREAK_026_ACKED,        /**< `acked` > `len`. */
    BREAK_026_MSS,          /**< Segment delší než MSS (1460 B). */
} en_BREAK_026;

/**
 * @brief Uloží pcb 026 s volitelně poškozenou frontou, načte ho zpět a vrátí `r.err`.
 * @param how Druh poškození.
 * @param[out] used `used` načteného pcb.
 * @return `r.err` po načtení.
 */
static int check_026 ( en_BREAK_026 how, int *used ) {
    static st_UC3_026_PCB p, q;
    uc3_026_pcb_init ( &p );
    p.used = 1;
    p.est = 1;
    p.id = 7;
    p.tx_len = 1000 + 200 - 50;
    p.tx_out = 600;
    p.tx_void = 0;
    p.seg_n = 2;
    p.seg[0].len = 1000;
    p.seg[0].acked = 50;
    p.seg[0].npbuf = 2;
    p.seg[0].out = 1;
    p.seg[1].len = 200;
    p.seg[1].acked = 0;
    p.seg[1].npbuf = 1;
    p.queuelen = 3;
    switch ( how ) {
        case BREAK_026_QUEUELEN: p.seg[1].npbuf = 7; p.queuelen = 9; break;
        case BREAK_026_PBUF_SUM: p.queuelen = 4; break;
        case BREAK_026_BYTE_SUM: p.seg[1].len = 201; break;
        case BREAK_026_ACKED: p.seg[1].acked = 300; p.seg[1].len = 200; p.tx_len = 950 - 100; p.tx_out = 600; break;
        case BREAK_026_MSS: p.seg[0].len = 1461; p.tx_len = 1461 - 50 + 200; break;
        default: break;
    }
    GByteArray *b = g_byte_array_new ( );
    uc3_026_pcb_state_save ( &p, b );
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, b->data, b->len );
    uc3_026_pcb_state_load ( &q, &r );
    *used = q.used;
    g_byte_array_unref ( b );
    return r.err;
}

/* Platný stav se načte, poškozená fronta odesílání stav odmítne. */
void test_pcb_state_026 ( void ) {
    int used = 0;
    TEST_ASSERT_EQUAL_INT ( 0, check_026 ( BREAK_026_NONE, &used ) );
    TEST_ASSERT_EQUAL_INT ( 1, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_026 ( BREAK_026_QUEUELEN, &used ), "queuelen over 8" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_026 ( BREAK_026_PBUF_SUM, &used ), "queuelen != sum of npbuf" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_026 ( BREAK_026_BYTE_SUM, &used ), "segment bytes != tx_len" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_026 ( BREAK_026_ACKED, &used ), "acked > len" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_026 ( BREAK_026_MSS, &used ), "segment over MSS" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
}
#endif

#ifndef UNICARD_FW_DISABLE_UC3_037
#include "hw-generic/unicard/fw/uc3_037/uc3_037_net_int.h"

/** @brief Druh poškození stavu pcb 037 pro check_037(). */
typedef enum {
    BREAK_037_NONE = 0,     /**< Platný stav (dva segmenty, tři pbuf, část potvrzená). */
    BREAK_037_QUEUELEN,     /**< `queuelen` 9 (nad UC3_037_TCP_SND_QUEUELEN) i v segmentu. */
    BREAK_037_PBUF_SUM,     /**< `queuelen` nesouhlasí se součtem `npbuf`. */
    BREAK_037_BYTE_SUM,     /**< Součet `len - acked` nesouhlasí s `tx_len`. */
    BREAK_037_ACKED,        /**< `acked` > `len`. */
    BREAK_037_MSS,          /**< Segment delší než MSS (1460 B). */
} en_BREAK_037;

/**
 * @brief Uloží pcb 037 s volitelně poškozenou frontou, načte ho zpět a vrátí `r.err`.
 * @param how Druh poškození.
 * @param[out] used `used` načteného pcb.
 * @return `r.err` po načtení.
 */
static int check_037 ( en_BREAK_037 how, int *used ) {
    static st_UC3_037_PCB p, q;
    uc3_037_pcb_init ( &p );
    p.used = 1;
    p.est = 1;
    p.id = 7;
    p.tx_len = 1000 + 200 - 50;
    p.tx_out = 600;
    p.tx_void = 0;
    p.seg_n = 2;
    p.seg[0].len = 1000;
    p.seg[0].acked = 50;
    p.seg[0].npbuf = 2;
    p.seg[0].out = 1;
    p.seg[1].len = 200;
    p.seg[1].acked = 0;
    p.seg[1].npbuf = 1;
    p.queuelen = 3;
    switch ( how ) {
        case BREAK_037_QUEUELEN: p.seg[1].npbuf = 7; p.queuelen = 9; break;
        case BREAK_037_PBUF_SUM: p.queuelen = 4; break;
        case BREAK_037_BYTE_SUM: p.seg[1].len = 201; break;
        case BREAK_037_ACKED: p.seg[1].acked = 300; p.seg[1].len = 200; p.tx_len = 950 - 100; p.tx_out = 600; break;
        case BREAK_037_MSS: p.seg[0].len = 1461; p.tx_len = 1461 - 50 + 200; break;
        default: break;
    }
    GByteArray *b = g_byte_array_new ( );
    uc3_037_pcb_state_save ( &p, b );
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, b->data, b->len );
    uc3_037_pcb_state_load ( &q, &r );
    *used = q.used;
    g_byte_array_unref ( b );
    return r.err;
}

/* Platný stav se načte, poškozená fronta odesílání stav odmítne. */
void test_pcb_state_037 ( void ) {
    int used = 0;
    TEST_ASSERT_EQUAL_INT ( 0, check_037 ( BREAK_037_NONE, &used ) );
    TEST_ASSERT_EQUAL_INT ( 1, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_037 ( BREAK_037_QUEUELEN, &used ), "queuelen over 8" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_037 ( BREAK_037_PBUF_SUM, &used ), "queuelen != sum of npbuf" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_037 ( BREAK_037_BYTE_SUM, &used ), "segment bytes != tx_len" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_037 ( BREAK_037_ACKED, &used ), "acked > len" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, check_037 ( BREAK_037_MSS, &used ), "segment over MSS" );
    TEST_ASSERT_EQUAL_INT ( 0, used );
}
#endif


/** @brief Unity: bez přípravy. */
void setUp ( void ) {
}


/** @brief Unity: bez úklidu. */
void tearDown ( void ) {
}


int main ( int argc, char *argv[] ) {
    mztest_parse_args ( argc, argv );
    mztest_init ( );

    UNITY_BEGIN ( );
#ifndef UNICARD_FW_DISABLE_UC3_026
    RUN_TEST ( test_pcb_state_026 );
#endif
#ifndef UNICARD_FW_DISABLE_UC3_037
    RUN_TEST ( test_pcb_state_037 );
#endif
    return UNITY_END ( );
}
