/**
 * @file test_unicard_uc3_037.c
 * @brief Testy modulu firmwaru uc3-0.37 přes porty karty (50h až 53h, zavaděč SROM, řadič FDC).
 *
 * Očekávané hodnoty jsou podle zdrojáku vydaného firmwaru 0.37
 * (unicard-mk3b `2feaff1`: emu_MZFREPO.c, interrupt.c) a FatFs R0.13a.
 * Každý test má prázdný dočasný kořen SD s runtime vytvořeným při připojení.
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_net_host.h"
#include "hw-generic/gdg/gdg.h"
#include "emulator/mzarch/mzarch_platform.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/romdisk/romdisk.h"
#include "unicard/fw/uc3_037/uc3_037_srom.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/qdisk/qdisk_request.h"
#include "cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"
#include "replay.h"


#define P_CMD   0x50
#define P_DATA  0x51
#define P_CMD2  0x52
#define P_DATA2 0x53

#define ST_BUSY     0x01
#define ST_DOUT     0x02
#define ST_DIR      0x04
#define ST_READ     0x08
#define ST_WRITE    0x10
#define ST_EOF      0x20
#define ST_PROG     0x40
#define ST_ERR      0x80

/** @brief Firmware pod testem. */
#define TEST_FW     unicard_fw_find("uc3-0.37")

/** @brief Dočasný kořen SD. */
static char *s_root = NULL;


/** @brief Rekurzivní smazání. @param path Cesta. */
static void rmtree ( const char *path ) {
    if ( g_file_test ( path, G_FILE_TEST_IS_DIR ) ) {
        GDir *d = g_dir_open ( path, 0, NULL );
        if ( d ) {
            const gchar *n;
            while ( ( n = g_dir_read_name ( d ) ) != NULL ) {
                char *c = g_build_filename ( path, n, NULL );
                rmtree ( c );
                g_free ( c );
            }
            g_dir_close ( d );
        }
        g_rmdir ( path );
    } else {
        g_remove ( path );
    }
}


void setUp ( void ) {
    if ( TEST_FW == NULL ) TEST_IGNORE_MESSAGE ( "firmware module uc3-0.37 is not in this build" );
    s_root = g_dir_make_tmp ( "mztest-uc3-037-XXXXXX", NULL );
    TEST_ASSERT_NOT_NULL ( s_root );
    g_rmdir ( s_root );     /* připojení vytvoří kořen i runtime */
    g_mzarch_platform_numeric = 800;
    unicard_set_readonly ( 0 );
    unicard_set_sd_root_dirpath ( s_root );
    unicard_set_sd_min_free_mb ( 0 );       /* zápis na SD nesmí záviset na zaplnění disku hostitele */
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    unicard_set_fw ( TEST_FW );
    /* testy zavaděče SROM (E6) počítají s chováním skutečné karty (E18):
     * ROM Disk ve stavu Unicard (plán R1) a skrývání prázdné mechaniky A */
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    unicard_set_fdc_hide_empty ( 1 );
    unicard_set_connected ( UNICARD_CONNECTION_CONNECTED );
    TEST_ASSERT_TRUE ( UNICARD_TEST_IS_CONNECTED );
}


void tearDown ( void ) {
    unicard_set_sd_min_free_mb ( UNICARD_SD_MIN_FREE_MB_DEFAULT );
    g_ramdisk.std.user.connected = 0;
    g_ramdisk.std.user.memory = NULL;
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    unicard_set_readonly ( 0 );
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    unicard_set_fdc_hide_empty ( 0 );
    unicard_set_net_cable ( 1 );     /* výchozí kabel (test STATUS ho vytahuje) */
    if ( s_root ) {
        rmtree ( s_root );
        g_free ( s_root );
        s_root = NULL;
    }
}


/* --- přístup na porty --- */

static void cmd ( uint8_t c ) { unicard_write_byte ( P_CMD, c ); }
static void dat ( uint8_t d ) { unicard_write_byte ( P_DATA, d ); }
static uint8_t get ( void ) { return unicard_read_byte ( P_DATA ); }

/** @brief Řetězec a ukončení 0Dh. */
static void str ( const char *s ) {
    while ( *s ) dat ( (uint8_t) *s++ );
    dat ( 0x0d );
}

static GByteArray* blob_save ( void );

/** @brief STSR a 4 bajty stavu. */
static void sts ( uint8_t out[4] ) {
    cmd ( 0x03 );
    for ( int i = 0; i < 4; i++ ) out[i] = unicard_read_byte ( P_CMD );
}

/** @brief Soubor na SD (relativně ke kořeni). */
static char* sd_path ( const char *rel ) {
    return g_build_filename ( s_root, rel, NULL );
}

/** @brief Posun emulovaného času o `frames` snímků. */
static void advance_frames ( unsigned frames ) {
    g_gdg.total_elapsed.screens += frames;
}


/* REV, REVD a INFO podle version.h a do_cmdINFO 0.37. */
void test_uc3_037_identification ( void ) {
    uint8_t b[16], st[4];
    cmd ( 0x05 );
    char rev[16];
    int i = 0;
    do {
        rev[i] = (char) get ( );
    } while ( rev[i++] != 0x0d && i < 15 );
    rev[i] = 0;
    TEST_ASSERT_EQUAL_STRING ( "MZ800 v0.37\r", rev );
    cmd ( 0x06 );
    for ( i = 0; i < 4; i++ ) b[i] = get ( );
    const uint8_t revd[4] = { 0, 37, 3, 0 };
    TEST_ASSERT_EQUAL_HEX8_ARRAY ( revd, b, 4 );
    cmd ( 0x95 );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_DOUT, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 16, st[2] );
    for ( i = 0; i < 16; i++ ) b[i] = get ( );
    TEST_ASSERT_EQUAL_UINT8 ( 2, b[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 1, b[1] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x08, b[3] );     /* NET (PHY a výchozí relay); bez NTP, cloud (01h) až s linkou po 1 s */
    TEST_ASSERT_EQUAL_HEX8 ( 0xFF, b[8] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x01, b[9] );
}


/* Stav: ukazatel po 4 bajtech zaparkuje; neznámý příkaz = chyba 1 a fáze se nemění. */
void test_uc3_037_status_and_unknown ( void ) {
    uint8_t st[4];
    cmd ( 0x05 );       /* REV: výstup čeká */
    cmd ( 0x7F );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR | ST_DOUT, st[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x7F, st[1] );
    TEST_ASSERT_EQUAL_UINT8 ( 1, st[2] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, unicard_read_byte ( P_CMD ) );   /* zaparkováno */
}


/* E2-1 (b): výstup neznámého příkazu = poslední bajt pomalé cesty repozitáře.
 * Vydaná binárka 0.37 sdílí proměnnou `data` všech RUN_*_read v rámci main()
 * a větev neznámého příkazu do ní nic nezapíše (plans/E7b-sit.md oddíl 8,
 * [neověřeno na kartě]). Rychlá cesta (RKEY) hodnotu nemění, reset MZ taky
 * ne, blok stavu ji nese. */
void test_uc3_037_unknown_output_last_slow ( void ) {
    cmd ( 0x05 );       /* REV: fáze výstupu */
    cmd ( 0x7F );       /* neznámý příkaz: fáze výstupu zůstane */
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR | ST_DOUT, unicard_read_byte ( P_CMD ) );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR | ST_DOUT, get ( ) );   /* právě přečtený stav */
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR | ST_DOUT, unicard_read_byte ( P_CMD ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x7F, unicard_read_byte ( P_CMD ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x7F, get ( ) );               /* druhý bajt stavu */
    TEST_ASSERT_EQUAL_HEX8 ( 0x7F, unicard_read_byte ( P_DATA2 ) );  /* zrcadlo 53h: pomalá cesta */
    /* RKEY jde rychlou cestou v přerušení: místo nemění */
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, get ( ) );               /* prázdná fronta */
    TEST_ASSERT_EQUAL_HEX8 ( 0x7F, get ( ) );
    /* reset MZ místo nemění (rámec main() trvá) */
    unicard_reset ( );
    TEST_ASSERT_EQUAL_HEX8 ( 0x7F, get ( ) );
    /* blok stavu */
    GByteArray *b = blob_save ( );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR | ST_DOUT, unicard_read_byte ( P_CMD ) );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR | ST_DOUT, get ( ) );
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->state_load ( b->data, b->len ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x7F, get ( ) );
    g_byte_array_unref ( b );
}


/* Zrcadla 52h a 53h pomalou cestou; RKEY jen na 50h/51h. */
void test_uc3_037_mirrors_and_rkey ( void ) {
    uint8_t st[4];
    TEST_ASSERT_TRUE ( unicard_port_is_mapped ( 0x52 ) );
    unicard_write_byte ( P_CMD2, 0x06 );
    TEST_ASSERT_EQUAL_UINT8 ( 0, unicard_read_byte ( P_DATA2 ) );
    TEST_ASSERT_EQUAL_UINT8 ( 37, unicard_read_byte ( P_DATA2 ) );
    /* RKEY na 50h: příští čtení 51h je klávesa (fronta prázdná = 00h), stav se nemění */
    cmd ( 0x06 );
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_UINT8 ( 0, get ( ) );
    TEST_ASSERT_EQUAL_UINT8 ( 0, get ( ) );     /* REVD pokračuje prvním bajtem */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0x06, st[1] );
    /* 9Ch na zrcadle 52h je neznámý příkaz */
    unicard_write_byte ( P_CMD2, 0x9C );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR | ST_DOUT, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 1, st[2] );
}


/* RKEY: frontu plní shell karty (KEY hh ..., KEY CLR; USARTshell.c rkey_shell()),
 * program ji čte zápisem 9Ch na 50h a čtením 51h; 64 kódů, plná fronta zbytek
 * nepřijme, reset MZ ji vyprázdní, stav je v bloku snapshotu. */
void test_uc3_037_rkey_shell ( void ) {
    const uint8_t keys[3] = { 0x41, 0x42, 0x0D };
    size_t added = 99;
    unsigned queued = 99, cap = 0;
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, keys, 3, &added, &queued, &cap ) );
    TEST_ASSERT_EQUAL_UINT ( 3, added );
    TEST_ASSERT_EQUAL_UINT ( 3, queued );
    TEST_ASSERT_EQUAL_UINT ( 64, cap );
    /* bez kódů a bez CLR jen stav fronty (odpověď shellu "KEY") */
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, NULL, 0, &added, &queued, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 0, added );
    TEST_ASSERT_EQUAL_UINT ( 3, queued );
    /* program: RKEY + čtení 51h po jednom kódu */
    for ( int i = 0; i < 3; i++ ) {
        cmd ( 0x9C );
        TEST_ASSERT_EQUAL_HEX8 ( keys[i], get ( ) );
    }
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, get ( ) );               /* prázdná fronta */
    /* zápis jiný než 9Ch na 50h ohlášení ruší: 51h pak nečte frontu */
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, keys, 1, NULL, NULL, NULL ) );
    cmd ( 0x9C );
    cmd ( 0x06 );                                           /* REVD */
    TEST_ASSERT_EQUAL_UINT8 ( 0, get ( ) );
    TEST_ASSERT_EQUAL_UINT8 ( 37, get ( ) );
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_HEX8 ( 0x41, get ( ) );               /* kód zůstal ve frontě */

    /* plná fronta: z 70 kódů se přijme 64, zbytek ne; pořadí zachované */
    uint8_t many[70];
    for ( int i = 0; i < 70; i++ ) many[i] = (uint8_t) ( 0x80 + i );
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, many, 70, &added, &queued, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 64, added );
    TEST_ASSERT_EQUAL_UINT ( 64, queued );
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, many, 1, &added, &queued, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 0, added );
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_HEX8 ( 0x80, get ( ) );
    /* uvolněné místo se znovu zaplní (indexy přes 255 přetékají jako bajty) */
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, many + 64, 6, &added, &queued, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 1, added );
    TEST_ASSERT_EQUAL_UINT ( 64, queued );
    for ( int i = 1; i < 65; i++ ) {
        cmd ( 0x9C );
        TEST_ASSERT_EQUAL_HEX8 ( 0x80 + i, get ( ) );
    }
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, get ( ) );

    /* KEY CLR, pak nové kódy */
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, many, 10, NULL, NULL, NULL ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 1, keys + 2, 1, &added, &queued, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 1, added );
    TEST_ASSERT_EQUAL_UINT ( 1, queued );
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_HEX8 ( 0x0D, get ( ) );

    /* stav fronty ve snapshotu */
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, keys, 2, NULL, NULL, NULL ) );
    GByteArray *b = g_byte_array_new ( );
    TEST_FW->state_save ( b );
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_HEX8 ( 0x41, get ( ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 1, NULL, 0, NULL, &queued, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 0, queued );
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->state_load ( b->data, b->len ) );
    g_byte_array_unref ( b );
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, NULL, 0, NULL, &queued, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 2, queued );
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_HEX8 ( 0x41, get ( ) );

    /* reset MZ frontu vyprázdní */
    unicard_reset ( );
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_OK, unicard_rkey_shell ( 0, NULL, 0, NULL, &queued, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 0, queued );
    cmd ( 0x9C );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, get ( ) );

    /* odpojená karta: chyba, nic se nezmění */
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_NOT_CONNECTED, unicard_rkey_shell ( 0, keys, 1, NULL, NULL, NULL ) );
    /* firmware bez fronty (uc1, je-li v sestavení) */
    const st_UNICARD_FW_DESC *uc1 = unicard_fw_find ( "uc1-rev60" );
    if ( uc1 ) {
        unicard_set_fw ( uc1 );
        unicard_bypass_runtime_check_once ( );      /* na SD je runtime 0.37 */
        unicard_set_connected ( UNICARD_CONNECTION_CONNECTED );
        TEST_ASSERT_TRUE ( UNICARD_TEST_IS_CONNECTED );
        TEST_ASSERT_EQUAL_INT ( UNICARD_RKEY_NO_QUEUE, unicard_rkey_shell ( 0, keys, 1, NULL, NULL, NULL ) );
        unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
        unicard_set_fw ( TEST_FW );
    }
}


/* Soubor: zápis, CLOSE, čtení, EOF (size <= offset), SEEK, TELL a SIZE bez souboru = 4. */
void test_uc3_037_file ( void ) {
    uint8_t st[4];
    cmd ( 0x55 );
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 4, st[2] );
    cmd ( 0x50 );
    dat ( 0x0A );       /* FA_WRITE | FA_CREATE_ALWAYS */
    str ( "/T.BIN" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_WRITE | ST_EOF, st[0] );
    for ( int i = 0; i < 5000; i++ ) dat ( (uint8_t) i );
    cmd ( 0x54 );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
    char *p = sd_path ( "T.BIN" );
    GStatBuf sb;
    TEST_ASSERT_EQUAL_INT ( 0, g_stat ( p, &sb ) );
    TEST_ASSERT_EQUAL_INT ( 5000, (int) sb.st_size );
    g_free ( p );

    cmd ( 0x50 );
    dat ( 0x01 );
    str ( "t.bin" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_READ, st[0] );
    cmd ( 0x51 );       /* SEEK od konce 1 */
    dat ( 1 ); dat ( 1 ); dat ( 0 ); dat ( 0 ); dat ( 0 );
    TEST_ASSERT_EQUAL_UINT8 ( (uint8_t) 4999, get ( ) );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_READ | ST_EOF, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, get ( ) );     /* za koncem 00h bez chyby */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
    dat ( 0x55 );       /* zápis do souboru jen pro čtení = 4 */
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 4, st[2] );
    cmd ( 0x54 );
}


/* READDIR: FILINFO 55 B, altname prázdné u čistého 8.3, LFN nejvýš 31 znaků. */
void test_uc3_037_readdir ( void ) {
    char *d = sd_path ( "D" );
    g_mkdir ( d, 0775 );
    g_free ( d );
    char *f1 = sd_path ( "D/SAPO-P.MZF" );
    char *f2 = sd_path ( "D/Long name of a test.txt" );
    g_file_set_contents ( f1, "abc", 3, NULL );
    g_file_set_contents ( f2, "", 0, NULL );
    g_free ( f1 );
    g_free ( f2 );
    uint8_t r[55], st[4];
    cmd ( 0x41 );
    str ( "/D" );
    for ( int i = 0; i < 55; i++ ) r[i] = get ( );
    TEST_ASSERT_EQUAL_STRING ( "LONGNA~1.TXT", (char*) &r[9] );
    TEST_ASSERT_EQUAL_UINT8 ( 23, r[22] );
    TEST_ASSERT_EQUAL_STRING ( "Long name of a test.txt", (char*) &r[23] );
    for ( int i = 0; i < 55; i++ ) r[i] = get ( );
    TEST_ASSERT_EQUAL_UINT8 ( 3, r[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, r[9] );            /* altname "" */
    TEST_ASSERT_EQUAL_STRING ( "SAPO-P.MZF", (char*) &r[23] );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_DIR );   /* konec výpisu, ".." se neposílá */
}


/* MOUNT neexistujícího obrazu: ERROR, bajt 2 = 0, bajt 3 = 0, cfg zůstane; MOUNTS; vysunutí. */
void test_uc3_037_mount ( void ) {
    uint8_t st[4];
    cmd ( 0x10 );
    dat ( 1 );
    str ( "/NOPE.DSK" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[2] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[3] );
    char *cfg = sd_path ( "unicard/fd1.cfg" );
    gchar *c = NULL;
    TEST_ASSERT_TRUE ( g_file_get_contents ( cfg, &c, NULL, NULL ) );
    TEST_ASSERT_EQUAL_STRING ( "/NOPE.DSK", c );
    g_free ( c );
    cmd ( 0x98 );
    char line[32];
    int i = 0;
    for ( int u = 0; u < 2; u++ ) {
        i = 0;
        do {
            line[i] = (char) get ( );
        } while ( line[i++] != 0x0d );
        line[i] = 0;
    }
    TEST_ASSERT_EQUAL_STRING ( "2:/NOPE.DSK\r", line );
    cmd ( 0x10 );
    dat ( 1 );
    str ( "" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
    TEST_ASSERT_FALSE ( g_file_test ( cfg, G_FILE_TEST_EXISTS ) );
    g_free ( cfg );
}


/* GETCONFIG STATUS: 12 záznamů po 80 B, karta bez kabelu (výslovně, výchozí je kabel zapojený). */
void test_uc3_037_getconfig_status ( void ) {
    uint8_t st[4], rec[80];
    int n = 0;
    unicard_set_net_cable ( 0 );
    unicard_net_host_on_frame_boundary ( );    /* fakt LINK vrstvy hostitele */
    advance_frames ( 100 );     /* 2 s: kontrola linky karty proběhla */
    cmd ( 0x92 );
    str ( "status" );
    for (;; ) {
        sts ( st );
        if ( !( st[0] & ST_DIR ) ) break;
        for ( int i = 0; i < 80; i++ ) rec[i] = get ( );
        n++;
        if ( 0 == strcmp ( (char*) rec, "LINK" ) ) TEST_ASSERT_EQUAL_STRING ( "0", (char*) &rec[16] );
        if ( 0 == strcmp ( (char*) rec, "CLOUD" ) ) TEST_ASSERT_EQUAL_STRING ( "OFF", (char*) &rec[16] );
        if ( 0 == strcmp ( (char*) rec, "VERSION" ) ) TEST_ASSERT_EQUAL_STRING ( "MZ800 v0.37", (char*) &rec[16] );
        if ( 0 == strcmp ( (char*) rec, "OPENCPU" ) ) TEST_ASSERT_EQUAL_STRING ( "1", (char*) &rec[16] );
    }
    TEST_ASSERT_EQUAL_INT ( 12, n );
}


/* COPY postupuje podle emulovaného času, ne podle čtení stavu; STORNO cíl smaže. */
void test_uc3_037_copy_time ( void ) {
    char *src = sd_path ( "SRC.BIN" );
    char *dst = sd_path ( "DST.BIN" );
    char *big = g_malloc0 ( 20000 );
    g_file_set_contents ( src, big, 20000, NULL );
    g_free ( big );
    uint8_t st[4];
    cmd ( 0x9A );
    str ( "SRC.BIN" );
    str ( "DST.BIN" );
    for ( int i = 0; i < 100; i++ ) sts ( st );     /* čtení stavu kopii neposouvá */
    TEST_ASSERT_EQUAL_HEX8 ( ST_PROG, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[2] );
    cmd ( 0x95 );       /* jiný příkaz během kopie = 5 */
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 5, st[2] );
    advance_frames ( 50 );      /* 1 s: 5 kusů po 4 KB stačí */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ( ST_PROG | ST_ERR ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x9A, st[1] );
    GStatBuf sb;
    TEST_ASSERT_EQUAL_INT ( 0, g_stat ( dst, &sb ) );
    TEST_ASSERT_EQUAL_INT ( 20000, (int) sb.st_size );

    cmd ( 0x9A );
    str ( "SRC.BIN" );
    str ( "DST2.BIN" );
    cmd ( 0x04 );       /* STORNO */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ( ST_PROG | ST_ERR ) );
    char *dst2 = sd_path ( "DST2.BIN" );
    TEST_ASSERT_FALSE ( g_file_test ( dst2, G_FILE_TEST_EXISTS ) );
    g_free ( dst2 );
    g_free ( src );
    g_free ( dst );
}


/* Reset MZ repozitář neresetuje: soubor zůstane otevřený. */
void test_uc3_037_mz_reset_keeps_repo ( void ) {
    uint8_t st[4];
    cmd ( 0x50 );
    dat ( 0x0A );
    str ( "R.BIN" );
    unicard_reset ( );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_WRITE, st[0] & ST_WRITE );
    cmd ( 0x54 );
}


/* SHASCII: ToSHASCII i na vstupu ('a' -> A1h = CP852 'í'); GETCWD bez "0:". */
void test_uc3_037_shascii_and_cwd ( void ) {
    uint8_t st[4];
    cmd ( 0x02 );
    cmd ( 0x40 );
    str ( "a" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
    char *p = sd_path ( "\xC3\xAD" );      /* UTF-8 í */
    TEST_ASSERT_TRUE ( g_file_test ( p, G_FILE_TEST_IS_DIR ) );
    g_free ( p );
    cmd ( 0x01 );
    cmd ( 0x22 );
    TEST_ASSERT_EQUAL_UINT8 ( '/', get ( ) );
    TEST_ASSERT_EQUAL_UINT8 ( 0x0d, get ( ) );
}


/* SD jen pro čtení: zápis = 6 / FR_WRITE_PROTECTED (10). */
void test_uc3_037_readonly ( void ) {
    uint8_t st[4];
    unicard_set_readonly ( 1 );
    cmd ( 0x40 );
    str ( "X" );
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 6, st[2] );
    TEST_ASSERT_EQUAL_UINT8 ( 10, st[3] );
    unicard_set_readonly ( 0 );
}


/* BOOT 07h: karta stáhne /RESET (reset stroje mimo záznam vstupů), stav ERROR 0/0. */
void test_uc3_037_boot_resets_machine ( void ) {
    uint8_t st[4];
    unsigned before = unicard_machine_reset_request_count ( );
    cmd ( 0x07 );
    TEST_ASSERT_EQUAL_UINT ( before + 1, unicard_machine_reset_request_count ( ) );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR, st[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x07, st[1] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[2] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[3] );
}


/* GDGSYNC 0Bh: sekvence 55h, AAh, FFh, 00h v A8-A15 resetuje stroj; jiná ne; stav se nemění. */
void test_uc3_037_gdgsync_reset ( void ) {
    uint8_t st[4];
    unsigned before = unicard_machine_reset_request_count ( );
    cmd ( 0x06 );                           /* REVD: výstup čeká, GDGSYNC ho nezmění */
    unicard_write_byte ( 0x5550, 0x0B );
    unicard_write_byte ( 0xAA50, 0x0B );
    unicard_write_byte ( 0x2F50, 0x0B );   /* n = 47 (VGA) */
    unicard_write_byte ( 0xD050, 0x0B );   /* ~n */
    TEST_ASSERT_EQUAL_UINT ( before, unicard_machine_reset_request_count ( ) );
    unicard_write_byte ( 0x5550, 0x0B );
    unicard_write_byte ( 0xAA50, 0x0B );
    unicard_write_byte ( 0xFF50, 0x0B );
    unicard_write_byte ( 0x0150, 0x0B );   /* špatné ~n: sekvence od začátku */
    TEST_ASSERT_EQUAL_UINT ( before, unicard_machine_reset_request_count ( ) );
    unicard_write_byte ( 0x5550, 0x0B );
    unicard_write_byte ( 0xAA50, 0x0B );
    unicard_write_byte ( 0xFF50, 0x0B );
    unicard_write_byte ( 0x0050, 0x0B );
    TEST_ASSERT_EQUAL_UINT ( before + 1, unicard_machine_reset_request_count ( ) );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_DOUT, st[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x06, st[1] );
    /* Na zrcadle 52h jde GDGSYNC pomalou cestou: A8-A15 se nečte, platí hodnota
     * z posledního zápisu 03h/0Bh na 50h (STSR s A8-A15 = 0 z sts() výše). */
    unicard_write_byte ( 0x5552, 0x0B );
    unicard_write_byte ( 0xAA52, 0x0B );
    unicard_write_byte ( 0xFF52, 0x0B );
    unicard_write_byte ( 0x0052, 0x0B );
    TEST_ASSERT_EQUAL_UINT ( before + 1, unicard_machine_reset_request_count ( ) );
}


/* Odpojení karty zapíše cache otevřeného souboru (odchylka od výpadku napájení). */
void test_uc3_037_disconnect_flushes_cache ( void ) {
    cmd ( 0x50 );
    dat ( 0x0A );
    str ( "/F.BIN" );
    for ( int i = 0; i < 100; i++ ) dat ( (uint8_t) i );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    char *p = sd_path ( "F.BIN" );
    gchar *c = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE ( g_file_get_contents ( p, &c, &len, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 100, (unsigned) len );
    TEST_ASSERT_EQUAL_UINT8 ( 99, (uint8_t) c[99] );
    g_free ( c );
    g_free ( p );
}


/* --- zavaděč karty SROM (E6) --- */

/** @brief Obsah falešného RAM disku MZ-1R18 (banka 0). */
static uint8_t s_rd[0x10000];

/** @brief Připojí falešný MZ-1R18 s obsahem `fill`. @param fill Bajt výplně. */
static void ramdisk_plug ( uint8_t fill ) {
    memset ( s_rd, fill, sizeof ( s_rd ) );
    g_ramdisk.std.user.memory = s_rd;
    g_ramdisk.std.user.connected = 1;
}

/** @brief Odpojí falešný MZ-1R18. */
static void ramdisk_unplug ( void ) {
    g_ramdisk.std.user.connected = 0;
    g_ramdisk.std.user.memory = NULL;
}

/**
 * @brief Čtení portu přes společnou vrstvu.
 * @param port Adresa portu.
 * @return Bajt, -1 = karta port nemá, -2 = karta přístup převzala bez dat.
 */
static int xin ( uint16_t port ) {
    uint8_t d = 0;
    en_UNICARD_FW_PORT r = unicard_port_read_ex ( port, &d );
    if ( r == UNICARD_FW_PORT_NOT_MINE ) return -1;
    if ( r == UNICARD_FW_PORT_NO_DATA ) return -2;
    return d;
}

/**
 * @brief Stav zavaděče zvenku: A8h (na začátek), dva bajty z A9h, A8h.
 *
 * SROM začíná A5h 00h, SDERR A5h 03h, stav 0 vrací FFh. Ukazatel zůstane
 * na začátku; stav se nezmění (konec kódu je daleko). Bez ROM disku ve stavu
 * Unicard karta A8h nemá; pak stav vrátí modul (uc3_037_srom_status()).
 * @return 0, 1 nebo 2; 99 = neznámé.
 */
static int srom_status ( void ) {
    /* bez ROM disku Unicard karta A8h nemá (plán R1): stav z modulu */
    if ( xin ( 0x00A8 ) == -1 ) return uc3_037_srom_status ( );
    int b0 = xin ( 0x00A9 );
    int b1 = xin ( 0x00A9 );
    xin ( 0x00A8 );
    if ( b0 == 0xFF ) return 0;
    if ( b0 == 0xA5 && b1 == 0x00 ) return 1;
    if ( b0 == 0xA5 && b1 == 0x03 ) return 2;
    return 99;
}

/** @brief Začátek `SROM_code` (emu_RAMDISC.c:56): hlavička a DI, XOR A, OUT (50h),A. */
static const uint8_t c_srom_head[13] = { 0xA5, 0x00, 0x00, 0x12, 0x00, 0x12, 0x32, 0x02, 0x0C, 0xF3, 0xAF, 0xD3, 0x50 };


/* Bez obrazu RAM disku karta F8h-FAh nemá, A8h/A9h ano: 174 bajtů SROM_code, pak FFh. */
void test_uc3_037_srom_without_ramdisk ( void ) {
    ramdisk_unplug ( );
    TEST_FW->connect ( );
    TEST_ASSERT_EQUAL_UINT8 ( 1, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_FW_PORT_NOT_MINE, unicard_port_write_ex ( 0x00FA, 0x11 ) );
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00A8 ) );
    for ( int i = 0; i < 13; i++ ) TEST_ASSERT_EQUAL_INT ( c_srom_head[i], xin ( 0x00A9 ) );
    for ( int i = 13; i < 174; i++ ) TEST_ASSERT_TRUE ( xin ( 0x00A9 ) >= 0 );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( 0xFF, xin ( 0x00A9 ) );
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00A8 ) );
    TEST_ASSERT_EQUAL_INT ( 0xFF, xin ( 0x00A9 ) );    /* stav 0: FFh i od začátku */
    /* reset MZ vrátí stav po zapnutí */
    TEST_FW->reset ( );
    TEST_ASSERT_EQUAL_UINT8 ( 1, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( 0xA5, xin ( 0x00A9 ) );
}


/* S obrazem (MZ-1R18) a neplatným součtem: F8h/F9h podávají SROM, FAh přepíše ROMDISC,
 * po posledním bajtu patří porty RAM disku; EAh/EBh ukončí stav SROM, E9h ne. */
void test_uc3_037_srom_with_ramdisk ( void ) {
    ramdisk_plug ( 0xFF );          /* 8 x 8 jedniček = 40h, bajt 8 FFh */
    TEST_FW->connect ( );
    TEST_ASSERT_EQUAL_UINT8 ( 1, srom_status ( ) );
    /* @???RD: na začátek, bajt 0, OUT 0A5h, zpět, kontrola, vrácení bajtu 0 */
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( 0xA5, xin ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_FW_PORT_NO_DATA, unicard_port_write_ex ( 0x00FA, 0x11 ) );
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( 0x11, xin ( 0x00F9 ) );    /* ROMDISC[0] přepsaný */
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_FW_PORT_NO_DATA, unicard_port_write_ex ( 0x00FA, 0xA5 ) );
    /* @RDLOAD: celých 174 bajtů */
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00F8 ) );
    for ( int i = 0; i < 13; i++ ) TEST_ASSERT_EQUAL_INT ( c_srom_head[i], xin ( 0x00F9 ) );
    for ( int i = 13; i < 174; i++ ) TEST_ASSERT_TRUE ( xin ( 0x00F9 ) >= 0 );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_FW_PORT_NOT_MINE, unicard_port_write_ex ( 0x00FA, 0x22 ) );

    /* reset MZ: zase SROM, první 4 bajty znovu z kódu */
    TEST_FW->reset ( );
    TEST_ASSERT_EQUAL_UINT8 ( 1, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( 0xA5, xin ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_FW_PORT_NOT_MINE, unicard_port_write_ex ( 0x00E9, 0x00 ) );
    TEST_ASSERT_EQUAL_UINT8 ( 1, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_FW_PORT_NOT_MINE, unicard_port_write_ex ( 0x00EA, 0x00 ) );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_FW->reset ( );
    TEST_ASSERT_EQUAL_INT ( UNICARD_FW_PORT_NOT_MINE, unicard_port_write_ex ( 0x12EB, 0x34 ) );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    ramdisk_unplug ( );
}


/* Obraz s platným součtem (bajty 0-7 bez jedniček, bajt 8 = 0) má přednost: stav 0 i po resetu. */
void test_uc3_037_srom_valid_image_boots ( void ) {
    ramdisk_plug ( 0x00 );
    TEST_FW->connect ( );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_INT ( 0xFF, xin ( 0x00A9 ) );
    TEST_FW->reset ( );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    /* součet se posuzuje jen při zapnutí karty */
    s_rd[8] = 0x01;
    TEST_FW->reset ( );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_FW->connect ( );
    TEST_ASSERT_EQUAL_UINT8 ( 1, srom_status ( ) );
    ramdisk_unplug ( );
}


/* Chyba SD při zapnutí karty: SDERR (942 bajtů) na F8h/F9h i bez RAM disku, pak dolní bajt adresy. */
void test_uc3_037_srom_sd_error ( void ) {
    static const uint8_t head[9] = { 0xA5, 0x03, 0x00, 0x20, 0x00, 0x20, 0x04, 0x0A, 0x0B };
    ramdisk_unplug ( );
    char *bad = g_build_filename ( s_root, "missing-sd", NULL );
    unicard_set_sd_root_dirpath ( bad );
    TEST_FW->connect ( );
    TEST_ASSERT_EQUAL_UINT8 ( 2, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00F8 ) );
    for ( int i = 0; i < 9; i++ ) TEST_ASSERT_EQUAL_INT ( head[i], xin ( 0x00F9 ) );
    for ( int i = 9; i < 942; i++ ) TEST_ASSERT_TRUE ( xin ( 0x00F9 ) >= 0 );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( 0xF9, xin ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_INT ( 0xF8, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_FW_PORT_NO_DATA, unicard_port_write_ex ( 0x00FA, 0x00 ) );
    TEST_FW->reset ( );
    TEST_ASSERT_EQUAL_UINT8 ( 2, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( 0xA5, xin ( 0x00A9 ) );
    unicard_set_sd_root_dirpath ( s_root );
    TEST_FW->connect ( );
    g_free ( bad );
}


/* Řadič FDC karty se zapnutou volbou fdc_hide_empty (setUp): registr stopy 0A5h (CPU) při prázdné mechanice A čte FFh, jinak řadič. */
void test_uc3_037_fdc_empty_drive_a ( void ) {
    st_FDC saved = g_fdc[FDC0];
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_FDC0 );
    g_fdc[FDC0].connected = 1;
    g_fdc[FDC0].bus_xlate = FDC_BUS_XLATE_INVERT;
    g_fdc[FDC0].wd279x.regTRACK = 0x5A;           /* CPU zapsal 0A5h, data invertovaná */
    g_fdc[FDC0].drive[0].mounted = 0;
    TEST_FW->connect ( );
    TEST_ASSERT_EQUAL_INT ( 0xFF, xin ( 0x00D9 ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x0059 ) );        /* FDC1 karta nespravuje */
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D8 ) );
    g_fdc[FDC0].wd279x.regTRACK = 0x5B;
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D9 ) );
    g_fdc[FDC0].wd279x.regTRACK = 0x5A;
    g_fdc[FDC0].drive[0].mounted = 1;
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D9 ) );
    /* fd0disabled.cfg: zjistí se jednou do příštího zapnutí karty */
    char *p = sd_path ( "unicard/fd0disabled.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "", 0, NULL ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D9 ) );
    TEST_FW->connect ( );
    TEST_ASSERT_EQUAL_INT ( 0xFF, xin ( 0x00D9 ) );
    g_free ( p );
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_NONE );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D9 ) );
    g_fdc[FDC0] = saved;
}


/* Bez volby fdc_hide_empty karta do řadiče FDC emulátoru nezasahuje: registr
 * stopy 0A5h čte řadič i s prázdnou mechanikou A a s fd0disabled.cfg (IPL ukáže
 * Floppy jako s uc1), a to i s ROM diskem ve stavu Unicard (volby jsou nezávislé,
 * 2026-12-06). Volba platí až resetem MZ, pak karta "lže" jako firmware, i bez
 * stavu Unicard. Na 8e587acbc (lež svázaná s boot_srom) test selže. */
void test_uc3_037_fdc_no_lie_without_option ( void ) {
    st_FDC saved = g_fdc[FDC0];
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    unicard_set_fdc_hide_empty ( 0 );
    unicard_set_connected ( UNICARD_CONNECTION_CONNECTED );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_get_boot_srom_active ( ) );      /* ROM Disk = Unicard (setUp) */
    TEST_ASSERT_EQUAL_INT ( 0, unicard_get_fdc_hide_empty_active ( ) );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_fdc_hide_empty_available ( ) );
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_FDC0 );
    g_fdc[FDC0].connected = 1;
    g_fdc[FDC0].bus_xlate = FDC_BUS_XLATE_INVERT;
    g_fdc[FDC0].wd279x.regTRACK = 0x5A;           /* CPU zapsal 0A5h, data invertovaná */
    g_fdc[FDC0].drive[0].mounted = 0;
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D9 ) );        /* prázdná mechanika A: řadič */
    char *p = sd_path ( "unicard/fd0disabled.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "", 0, NULL ) );
    g_fdc[FDC0].drive[0].mounted = 1;
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D9 ) );        /* fd0disabled.cfg se nečte */
    /* zapnutí volby platí resetem MZ, i bez ROM disku Unicard */
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    unicard_set_fdc_hide_empty ( 1 );
    g_fdc[FDC0].drive[0].mounted = 0;
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D9 ) );
    unicard_reset ( );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_get_boot_srom_active ( ) );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_get_fdc_hide_empty_active ( ) );
    TEST_ASSERT_EQUAL_INT ( 0xFF, xin ( 0x00D9 ) );
    /* vypnutí platí také až resetem */
    unicard_set_fdc_hide_empty ( 0 );
    TEST_ASSERT_EQUAL_INT ( 0xFF, xin ( 0x00D9 ) );
    unicard_reset ( );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D9 ) );
    g_free ( p );
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_NONE );
    g_fdc[FDC0] = saved;
}


/* Rozbor ROM disku podle pořadí IPL (plán R3): karta s volbou (setUp) skryje
 * FDC0 před @???FD s prázdnou mechanikou A, s obrazem v ní jen s
 * fd0disabled.cfg (dokud ho firmware nepřečte, rozbor neví: unknown); bez
 * volby, se spravovaným FDC1 nebo s odpojeným FDC0 ne. Předpověď nic nečte
 * ze SD a stav karty nemění. Na 25058904e se test nepřeloží
 * (unicard_fdc_ipl_hide_predict() a ROMDISK_FDC_* neexistují). */
void test_uc3_037_romdisk_diag_fdc ( void ) {
    st_FDC saved = g_fdc[FDC0];
    st_ROMDISK_DIAG d;
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_FDC0 );
    g_fdc[FDC0].connected = 1;
    g_fdc[FDC0].bus_xlate = FDC_BUS_XLATE_INVERT;
    g_fdc[FDC0].wd279x.regTRACK = 0x5A;           /* CPU zapsal 0A5h, data invertovaná */
    g_fdc[FDC0].drive[0].mounted = 0;
    TEST_FW->connect ( );
    /* prázdná mechanika A: karta skryje, rozhodne obraz */
    TEST_ASSERT_EQUAL_INT ( 1, unicard_fdc_ipl_hide_predict ( ) );
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_HIDDEN, d.fdc );
    TEST_ASSERT_EQUAL_INT ( d.image_ipl, d.ipl );
    /* obraz v A, fd0disabled.cfg ještě nečtený: neví se, IPL k ROM disku nemusí dojít */
    g_fdc[FDC0].drive[0].mounted = 1;
    TEST_ASSERT_EQUAL_INT ( -1, unicard_fdc_ipl_hide_predict ( ) );
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_UNKNOWN, d.fdc );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_FDC_FIRST, d.ipl );
    TEST_ASSERT_EQUAL_INT ( -1, unicard_fdc_ipl_hide_predict ( ) );   /* rozbor soubor nečetl */
    /* IPL přečte registr stopy, soubor na SD není: karta neskryje */
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00D9 ) );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_fdc_ipl_hide_predict ( ) );
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_SEEN, d.fdc );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_FDC_FIRST, d.ipl );
    /* se souborem (zjistí se po zapnutí karty při čtení registru stopy) skryje */
    char *p = sd_path ( "unicard/fd0disabled.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "", 0, NULL ) );
    TEST_FW->connect ( );
    TEST_ASSERT_EQUAL_INT ( -1, unicard_fdc_ipl_hide_predict ( ) );
    TEST_ASSERT_EQUAL_INT ( 0xFF, xin ( 0x00D9 ) );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_fdc_ipl_hide_predict ( ) );
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_HIDDEN, d.fdc );
    /* volba vypnutá: po resetu karta řadič neskryje ani s prázdnou A */
    g_fdc[FDC0].drive[0].mounted = 0;
    unicard_set_fdc_hide_empty ( 0 );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_fdc_ipl_hide_predict ( ) );
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_SEEN, d.fdc );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_FDC_FIRST, d.ipl );
    unicard_set_fdc_hide_empty ( 1 );
    /* karta spravuje FDC1: IPL čte registr stopy jen na 0D9h, FDC0 neskryje */
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_FDC1 );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_fdc_ipl_hide_predict ( ) );
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_SEEN, d.fdc );
    /* FDC0 odpojený: IPL disketu nenajde */
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_FDC0 );
    g_fdc[FDC0].connected = 0;
    TEST_ASSERT_EQUAL_INT ( 0, unicard_fdc_ipl_hide_predict ( ) );
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_NONE, d.fdc );
    TEST_ASSERT_EQUAL_INT ( d.image_ipl, d.ipl );
    g_free ( p );
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_NONE );
    g_fdc[FDC0] = saved;
}


/* Volba fdc_hide_empty jen s firmwarem, který lež má: uc1 ji nemá (menu šedé), karta bez připojení také ne. */
void test_uc3_037_fdc_hide_available ( void ) {
    TEST_ASSERT_EQUAL_INT ( 1, TEST_FW->fdc_hide_empty );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_fdc_hide_empty_available ( ) );
    const st_UNICARD_FW_DESC *uc1 = unicard_fw_find ( "uc1-rev60" );
    if ( uc1 ) TEST_ASSERT_EQUAL_INT ( 0, uc1->fdc_hide_empty );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_fdc_hide_empty_available ( ) );
    unicard_set_connected ( UNICARD_CONNECTION_CONNECTED );
}


/* Bez ROM disku Unicard karta na 0A8h, 0A9h ani 0F8h až 0FAh nesahá (plán R1);
 * se stavem Unicard A8h/A9h hned, zavaděč až resetem. Na 8e587acbc karta
 * obsluhovala 0A8h a 0A9h vždy, test selže. */
void test_uc3_037_no_romdisk_ports_without_unicard_state ( void ) {
    ramdisk_plug ( 0xFF );
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    unicard_reset ( );
    TEST_ASSERT_EQUAL_UINT8 ( 0, uc3_037_srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00A8 ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00A9 ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_INT ( UNICARD_FW_PORT_NOT_MINE, unicard_port_write_ex ( 0x00FA, 0x11 ) );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00A8 ) );
    TEST_ASSERT_EQUAL_INT ( 0xFF, xin ( 0x00A9 ) );    /* stav 0 do resetu */
    unicard_reset ( );
    TEST_ASSERT_EQUAL_UINT8 ( 1, uc3_037_srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( 0xA5, xin ( 0x00F9 ) );
    ramdisk_unplug ( );
}


/* E18: 0.37 má vedle zavaděče SROM i zavaděč pro Quick Disk: `mzfloader.mzq`
 * s `SROM_code` (UC3SROM037), na SD i z paměti, když soubor chybí. */
void test_uc3_037_qd_loader ( void ) {
    TEST_ASSERT_EQUAL_INT ( 1, TEST_FW->card_boot_loader );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_qd_loader_available ( ) );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_has_extra_ports ( ) );
    char *p = unicard_get_mzfloader_image_filepath ( );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( p, "mzfloader.mzq" ) );
    TEST_ASSERT_TRUE ( g_file_test ( p, G_FILE_TEST_IS_REGULAR ) );
    g_free ( p );
    char *unimgr = sd_path ( "unicard" );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_runtime_loader_is ( unimgr, "UC3SROM037" ) );
    g_free ( unimgr );
    /* obraz z paměti: tělo MZF = kód SROM_code (DI, XOR A, OUT (50h),A ...) na 1200h */
    TEST_ASSERT_NOT_NULL ( TEST_FW->fallback_loader );
    static uint8_t mzq[1024];
    uint32_t n = TEST_FW->fallback_loader ( mzq, sizeof ( mzq ) );
    TEST_ASSERT_TRUE ( n > 89 + 4 );
    static const uint8_t code[4] = { 0xF3, 0xAF, 0xD3, 0x50 };
    TEST_ASSERT_EQUAL_MEMORY ( code, &mzq[89], 4 );
    TEST_ASSERT_EQUAL_MEMORY ( "UC3SROM037\r", &mzq[16], 11 );
}


/* E18: bez volby boot_srom karta zavaděč SROM nepodává (stav 0 po zapnutí
 * i resetu, F8h patří MZ-1R18, s chybou SD F8h neregistruje); volba se
 * uplatní resetem MZ a přepne Quick Disk na zavaděč karty a zpět. */
void test_uc3_037_boot_srom_off ( void ) {
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    ramdisk_plug ( 0xFF );          /* obraz s neplatným součtem: karta by podávala SROM */
    unicard_set_connected ( UNICARD_CONNECTION_CONNECTED );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_get_boot_srom_active ( ) );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F9 ) );
    TEST_ASSERT_TRUE ( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD );   /* zavaděč na QD */
    unicard_reset ( );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    /* zapnutí platí až resetem MZ */
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_ASSERT_TRUE ( QDISK_TEST_TYPE_UNICARD );
    unicard_reset ( );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_get_boot_srom_active ( ) );
    TEST_ASSERT_EQUAL_UINT8 ( 1, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( 0xA5, xin ( 0x00F9 ) );
    TEST_ASSERT_FALSE ( QDISK_TEST_TYPE_UNICARD );                      /* QD zpět uživateli */
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    unicard_reset ( );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_ASSERT_TRUE ( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD );
    ramdisk_unplug ( );
    /* chyba SD bez volby: karta F8h nebere a SDERR nepodává */
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    char *bad = g_build_filename ( s_root, "missing-sd", NULL );
    unicard_set_sd_root_dirpath ( bad );
    unicard_set_connected ( UNICARD_CONNECTION_CONNECTED );
    TEST_ASSERT_EQUAL_UINT8 ( 0, srom_status ( ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F8 ) );
    TEST_ASSERT_EQUAL_INT ( -1, xin ( 0x00F9 ) );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    unicard_set_sd_root_dirpath ( s_root );
    g_free ( bad );
}


/* Runtime 0.37 (R5): mzfloader.cfg a soubor, na který ukazuje; mzfloader.mzq není potřeba. */
void test_uc3_037_runtime_cfg_target ( void ) {
    char *unimgr = sd_path ( "unicard" );
    char *mzq = sd_path ( "unicard/mzfloader.mzq" );
    char *cfg = sd_path ( "unicard/mzfloader.cfg" );
    char *other = sd_path ( "unicard/UMGR800.MZF" );
    TEST_ASSERT_TRUE ( g_file_test ( mzq, G_FILE_TEST_EXISTS ) );      /* E18: zavaděč pro QD */
    TEST_ASSERT_EQUAL_INT ( 1, TEST_FW->runtime_is_mine ( unimgr ) );
    /* cizí zavaděč (jméno v hlavičce MZF uvnitř MZQ) runtime nepatří, chybějící ano */
    {
        uint8_t head[32];
        memset ( head, 0, sizeof ( head ) );
        memcpy ( &head[16], "SC3SROM\r", 8 );
        TEST_ASSERT_TRUE ( g_file_set_contents ( mzq, (const char*) head, sizeof ( head ), NULL ) );
        TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->runtime_is_mine ( unimgr ) );
        g_remove ( mzq );
        TEST_ASSERT_EQUAL_INT ( 1, TEST_FW->runtime_is_mine ( unimgr ) );
    }
    /* jiný manažer, jméno jinak velkými písmeny, konec CR: karta soubor najde */
    TEST_ASSERT_TRUE ( g_file_set_contents ( other, "x", 1, NULL ) );
    TEST_ASSERT_TRUE ( g_file_set_contents ( cfg, "/unicard/umgr800.mzf\r", -1, NULL ) );
    TEST_ASSERT_EQUAL_INT ( 1, TEST_FW->runtime_is_mine ( unimgr ) );
    TEST_ASSERT_TRUE ( g_file_set_contents ( cfg, "/unicard/none.mzf", -1, NULL ) );
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->runtime_is_mine ( unimgr ) );
    TEST_ASSERT_TRUE ( g_file_set_contents ( cfg, "/unicard", -1, NULL ) );
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->runtime_is_mine ( unimgr ) );   /* adresář není MZF */
    g_remove ( cfg );
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->runtime_is_mine ( unimgr ) );
    g_free ( other );
    g_free ( unimgr );
    g_free ( mzq );
    g_free ( cfg );
}


/* --- stav karty ve snapshotu (E8) --- */

/** @brief Uloží blok stavu modulu. @return Blok (g_byte_array_unref). */
static GByteArray* blob_save ( void ) {
    GByteArray *b = g_byte_array_new ( );
    TEST_FW->state_save ( b );
    return b;
}


/* Čtení souboru přes hranici stránky cache: po obnovení bloku pokračuje stejně. */
void test_uc3_037_state_read_roundtrip ( void ) {
    char *p = sd_path ( "R.BIN" );
    uint8_t data[9000];
    for ( int i = 0; i < (int) sizeof ( data ); i++ ) data[i] = (uint8_t) ( i * 7 + ( i >> 8 ) );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, (const char*) data, sizeof ( data ), NULL ) );
    g_free ( p );
    cmd ( 0x50 );
    dat ( 0x01 );
    str ( "/R.BIN" );
    for ( int i = 0; i < 4500; i++ ) TEST_ASSERT_EQUAL_HEX8 ( data[i], get ( ) );
    GByteArray *b = blob_save ( );
    uint8_t r1[200], r2[200];
    for ( int i = 0; i < 200; i++ ) r1[i] = get ( );
    for ( int i = 0; i < 3000; i++ ) get ( );
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->state_load ( b->data, b->len ) );
    for ( int i = 0; i < 200; i++ ) r2[i] = get ( );
    TEST_ASSERT_EQUAL_MEMORY ( r1, r2, sizeof ( r1 ) );
    TEST_ASSERT_EQUAL_MEMORY ( &data[4500], r2, sizeof ( r2 ) );
    /* stejný stav = stejný blok */
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->state_load ( b->data, b->len ) );
    GByteArray *b2 = blob_save ( );
    TEST_ASSERT_EQUAL_UINT ( b->len, b2->len );
    TEST_ASSERT_EQUAL_MEMORY ( b->data, b2->data, b->len );
    g_byte_array_unref ( b2 );
    g_byte_array_unref ( b );
}


/* Zápis s neuloženou stránkou cache: načtení bloku ji vrátí, nic se nezapíše navíc. */
void test_uc3_037_state_dirty_page ( void ) {
    cmd ( 0x50 );
    dat ( 0x0A );
    str ( "/W.BIN" );
    for ( int i = 0; i < 100; i++ ) dat ( (uint8_t) i );
    GByteArray *b = blob_save ( );
    for ( int i = 0; i < 100; i++ ) dat ( 0xEE );          /* jiná budoucnost */
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->state_load ( b->data, b->len ) );
    char *p = sd_path ( "W.BIN" );
    gchar *c = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE ( g_file_get_contents ( p, &c, &len, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 0, (unsigned) len );          /* stránka je jen v cache */
    g_free ( c );
    for ( int i = 100; i < 200; i++ ) dat ( (uint8_t) i );
    cmd ( 0x54 );                                           /* CLOSE */
    TEST_ASSERT_TRUE ( g_file_get_contents ( p, &c, &len, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( 200, (unsigned) len );
    for ( int i = 0; i < 200; i++ ) TEST_ASSERT_EQUAL_HEX8 ( (uint8_t) i, (uint8_t) c[i] );
    g_free ( c );
    g_free ( p );
    g_byte_array_unref ( b );
}


/* Výpis adresáře uprostřed, SROM, RKEY a CWD se obnoví; chybný blok = stav po zapnutí. */
void test_uc3_037_state_dir_and_misc ( void ) {
    char *d = sd_path ( "LST" );
    g_mkdir ( d, 0775 );
    for ( int i = 0; i < 6; i++ ) {
        char n[16];
        snprintf ( n, sizeof ( n ), "F%d.TXT", i );
        char *f = g_build_filename ( d, n, NULL );
        g_file_set_contents ( f, "x", 1, NULL );
        g_free ( f );
    }
    g_free ( d );
    cmd ( 0x21 );                                           /* CHDIR */
    str ( "/LST" );
    cmd ( 0x41 );                                           /* READDIR */
    str ( "/LST" );
    for ( int i = 0; i < 10; i++ ) get ( );
    cmd ( 0x43 );                                           /* NEXT */
    GByteArray *b = blob_save ( );
    uint8_t r1[55], r2[55];
    for ( int i = 0; i < 55; i++ ) r1[i] = get ( );
    cmd ( 0x43 );
    cmd ( 0x43 );
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->state_load ( b->data, b->len ) );
    for ( int i = 0; i < 55; i++ ) r2[i] = get ( );
    TEST_ASSERT_EQUAL_MEMORY ( r1, r2, sizeof ( r1 ) );
    cmd ( 0x22 );                                           /* GETCWD */
    char cwd[32];
    int n = 0;
    for ( ; n < 31; n++ ) {
        cwd[n] = (char) get ( );
        if ( (uint8_t) cwd[n] < 0x20 ) break;
    }
    cwd[n] = 0;
    TEST_ASSERT_EQUAL_STRING ( "/LST", cwd );

    /* chybný blok: -1 a karta ve stavu po zapnutí (CWD "/") */
    uint8_t bad[3] = { 0x77, 0, 0 };
    TEST_ASSERT_EQUAL_INT ( -1, TEST_FW->state_load ( bad, sizeof ( bad ) ) );
    cmd ( 0x22 );
    TEST_ASSERT_EQUAL_HEX8 ( '/', get ( ) );
    TEST_ASSERT_TRUE ( get ( ) < 0x20 );
    /* zkrácený blok */
    TEST_ASSERT_EQUAL_INT ( -1, TEST_FW->state_load ( b->data, b->len / 2 ) );
    g_byte_array_unref ( b );
}

/* --- jednotky karty v zařízeních emulátoru (E4b) --- */

/* ramdisc.cfg při zapnutí: obraz karty jako MZ-1R18 (maska podle velikosti, SRAM),
 * zavaděč SROM podle hlavičky obrazu; MOUNT 4 ho vymění a vysune. */
void test_uc3_037_units_ramdisk ( void ) {
    ramdisk_unplug ( );
    uint8_t img[0x30000];                                   /* 192 KB -> maska 1 (128 KB) */
    memset ( img, 0x11, sizeof ( img ) );
    memset ( img, 0x00, 9 );                                /* platný součet: 0 jedniček = bajt 8 */
    char *p = sd_path ( "RD.MZR" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, (const char*) img, sizeof ( img ), NULL ) );
    g_free ( p );
    p = sd_path ( "unicard/ramdisc.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "/RD.MZR", -1, NULL ) );
    g_free ( p );

    TEST_FW->connect ( );
    TEST_ASSERT_NOT_NULL ( g_ramdisk.std.ext_filepath );
    TEST_ASSERT_NOT_NULL ( strstr ( g_ramdisk.std.ext_filepath, "RD.MZR" ) );
    TEST_ASSERT_EQUAL_UINT ( 1, (unsigned) ramdisk_std_active ( )->connected );
    TEST_ASSERT_EQUAL_UINT ( 0x01, (unsigned) ramdisk_std_active ( )->size );
    TEST_ASSERT_EQUAL_INT ( RAMDISK_TYPE_SRAM, (int) ramdisk_std_active ( )->type );
    TEST_ASSERT_EQUAL_HEX8 ( 0x11, ramdisk_std_active ( )->memory[0x10000] );
    TEST_ASSERT_EQUAL_INT ( 0, srom_status ( ) );           /* obraz má přednost */

    /* MOUNT 4 s prázdným jménem: cfg pryč, obraz karty se vysune */
    uint8_t st[4];
    cmd ( 0x10 );
    dat ( 4 );
    dat ( 0x0d );
    TEST_ASSERT_NULL ( g_ramdisk.std.ext_filepath );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
    /* bez obrazu stav 1 (MZ-1R18 není); ROMDISC zůstal z resetu ve stavu 0 (nuly),
     * kód SROM_code jde od bajtu 4 (emu_RAMDISC_init nastaví jen stav a ukazatel) */
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00A8 ) );
    for ( int i = 0; i < 4; i++ ) TEST_ASSERT_EQUAL_INT ( 0x00, xin ( 0x00A9 ) );
    TEST_ASSERT_EQUAL_INT ( 0x00, xin ( 0x00A9 ) );
    TEST_ASSERT_EQUAL_INT ( 0x12, xin ( 0x00A9 ) );
    TEST_ASSERT_EQUAL_INT ( -2, xin ( 0x00A8 ) );

    /* MOUNT 4 znovu: obraz zpět, stav zavaděče podle hlavičky */
    cmd ( 0x10 );
    dat ( 4 );
    str ( "/RD.MZR" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
    TEST_ASSERT_NOT_NULL ( g_ramdisk.std.ext_filepath );
    TEST_ASSERT_EQUAL_INT ( 0, srom_status ( ) );

    /* zápis MZ do RAM disku se při odpojení karty zapíše do obrazu (bez zkrácení) */
    ramdisk_std_active ( )->memory[5] = 0x77;
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_NULL ( g_ramdisk.std.ext_filepath );
    p = sd_path ( "RD.MZR" );
    gchar *c = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE ( g_file_get_contents ( p, &c, &len, NULL ) );
    TEST_ASSERT_EQUAL_UINT ( sizeof ( img ), (unsigned) len );
    TEST_ASSERT_EQUAL_HEX8 ( 0x77, (uint8_t) c[5] );
    g_free ( c );
    g_free ( p );
}


/* Obraz pod 64 KB se nepřipojí; s Read-only SD karta obraz dostane (emu_RAMDISC_init
 * otevírá FA_READ | FA_WRITE a ochranu SD nevidí): MZ-1R18 jako SRAM, zápisy jen
 * v paměti (E9e). */
void test_uc3_037_units_ramdisk_readonly_and_small ( void ) {
    ramdisk_unplug ( );
    char *p = sd_path ( "SMALL.MZR" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "abc", 3, NULL ) );
    g_free ( p );
    uint8_t img[0x10000];
    memset ( img, 0xFF, sizeof ( img ) );
    p = sd_path ( "RO.MZR" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, (const char*) img, sizeof ( img ), NULL ) );
    g_free ( p );

    p = sd_path ( "unicard/ramdisc.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "/SMALL.MZR", -1, NULL ) );
    TEST_FW->connect ( );
    TEST_ASSERT_NULL ( g_ramdisk.std.ext_filepath );

    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "/RO.MZR", -1, NULL ) );
    g_free ( p );
    unicard_set_readonly ( 1 );
    TEST_FW->connect ( );
    TEST_ASSERT_NOT_NULL ( g_ramdisk.std.ext_filepath );
    TEST_ASSERT_EQUAL_INT ( RAMDISK_TYPE_SRAM, (int) ramdisk_std_active ( )->type );
    TEST_ASSERT_EQUAL_UINT ( 0x00, (unsigned) ramdisk_std_active ( )->size );
    unicard_set_readonly ( 0 );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_NULL ( g_ramdisk.std.ext_filepath );
}


/* --- Read-only SD = ochrana souborů na SD (E9e) --- */

/** @brief Zapíše malý DSK (2 stopy, 16 x 256 B, výplň 0E5h). @param path Cesta. */
static void write_test_dsk_fill ( const char *path, uint8_t fill );

/** @brief DSK s výplní sektorů 0E5h. @param path Cílový soubor. */
static void write_test_dsk ( const char *path ) {
    write_test_dsk_fill ( path, 0xE5 );
}

/**
 * @brief Malý DSK (2 stopy, 16 x 256 B) s danou výplní sektorů.
 * @param path Cílový soubor (přepíše se).
 * @param fill Bajt výplně (různé obrazy = různý obsah a SHA-256).
 */
static void write_test_dsk_fill ( const char *path, uint8_t fill ) {
    st_HANDLER h;
    memset ( &h, 0, sizeof ( h ) );
    TEST_ASSERT_NOT_NULL ( generic_driver_open_memory ( &h, &g_memory_driver_realloc, 1024 ) );
    size_t desc_size = dsk_tools_compute_description_size ( 1 );
    st_DSK_DESCRIPTION *desc = (st_DSK_DESCRIPTION*) g_malloc0 ( desc_size );
    desc->tracks = 2;
    desc->sides = 1;
    desc->count_rules = 1;
    dsk_tools_assign_description ( desc, 0, 0, 16, DSK_SECTOR_SIZE_256, DSK_SEC_ORDER_NORMAL, NULL, fill );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_tools_create_image ( &h, desc ) );
    g_free ( desc );
    TEST_ASSERT_TRUE ( g_file_set_contents ( path, (const char*) h.spec.memspec.ptr, (gssize) h.spec.memspec.size, NULL ) );
    generic_driver_close ( &h );
}

/** @brief SHA-256 souboru na SD. @param rel Cesta relativně ke kořeni. @return Text (g_free). */
static char* sd_sha ( const char *rel ) {
    char *p = sd_path ( rel );
    gchar *c = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE ( g_file_get_contents ( p, &c, &len, NULL ) );
    char *h = g_compute_checksum_for_data ( G_CHECKSUM_SHA256, (const guchar*) c, len );
    g_free ( c );
    g_free ( p );
    return h;
}

/** @brief Stav zařízení před testem jednotek (obnova v units_ro_end()). */
static struct {
    st_FDC fdc;
    unsigned qd_connected;
    unsigned qd_type;
} s_units_saved;

/**
 * @brief Obrazy jednotek karty na SD a cfg: Quick Disk, mechanika A, RAM disk.
 * @param fdd_storage Režim úložiště mechaniky z INI ("cached", "direct").
 */
static void units_ro_begin ( const char *fdd_storage ) {
    ramdisk_unplug ( );
    s_units_saved.fdc = g_fdc[FDC0];
    s_units_saved.qd_connected = g_qdisk.connected;
    s_units_saved.qd_type = g_qdisk.type;
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_FDC0 );
    g_fdc[FDC0].connected = FDC_CONNECTED;
    fdc_umount ( &g_fdc[FDC0], 0 );
    fdc_cfg_set_readonly ( &g_fdc[FDC0], 0, 0 );
    fdc_cfg_set_storage_mode ( &g_fdc[FDC0], 0, fdd_storage );
    fdc_cfg_set_dskpath ( &g_fdc[FDC0], 0, "" );
    g_qdisk.connected = QDISK_CONNECTED;
    /* karta se zapne až po vytvoření obrazů (units_connect()) */
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );

    uint8_t qd[0x1000];
    for ( unsigned i = 0; i < sizeof ( qd ); i++ ) qd[i] = (uint8_t) ( i * 7 );
    char *p = sd_path ( "GAME.MZQ" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, (const char*) qd, sizeof ( qd ), NULL ) );
    g_free ( p );
    p = sd_path ( "DISK.DSK" );
    write_test_dsk ( p );
    g_free ( p );
    uint8_t rd[0x10000];
    memset ( rd, 0x33, sizeof ( rd ) );
    p = sd_path ( "RD.MZR" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, (const char*) rd, sizeof ( rd ), NULL ) );
    g_free ( p );
    p = sd_path ( "unicard" );
    g_mkdir_with_parents ( p, 0755 );
    g_free ( p );
    p = sd_path ( "unicard/qd.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "/GAME.MZQ", -1, NULL ) );
    g_free ( p );
    p = sd_path ( "unicard/fd0.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "/DISK.DSK", -1, NULL ) );
    g_free ( p );
    p = sd_path ( "unicard/ramdisc.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "/RD.MZR", -1, NULL ) );
    g_free ( p );
}

/** @brief Zapne kartu (jednotky podle cfg na SD). */
static void units_connect ( void ) {
    unicard_set_connected ( UNICARD_CONNECTION_CONNECTED );
    TEST_ASSERT_TRUE ( UNICARD_TEST_IS_CONNECTED );
}

/** @brief Odpojí kartu a vrátí zařízení do stavu před testem. */
static void units_ro_end ( void ) {
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    unicard_set_readonly ( 0 );
    fdc_umount ( &g_fdc[FDC0], 0 );
    fdc_cfg_set_storage_mode ( &g_fdc[FDC0], 0, "cached" );
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_NONE );
    qdisk_close ( );
    g_qdisk.connected = s_units_saved.qd_connected;
    g_qdisk.type = s_units_saved.qd_type;
    g_fdc[FDC0] = s_units_saved.fdc;
    ramdisk_unplug ( );
}

/**
 * @brief Program zapíše do všech tří jednotek (Quick Disk přes SIO, sektor
 *        mechaniky A přes obraz, RAM disk přes porty EBh a EAh) a kartu odpojí.
 */
static void units_write_all ( void ) {
    /* Quick Disk: motor (WR5 B bit 7), vysílání (WR5 A bit 3), bajt dat A */
    qdisk_write_byte ( QDSIO_ADDR_CTRL_B, 0x05 );
    qdisk_write_byte ( QDSIO_ADDR_CTRL_B, 0x80 );
    qdisk_write_byte ( QDSIO_ADDR_CTRL_A, 0x05 );
    qdisk_write_byte ( QDSIO_ADDR_CTRL_A, 0x08 );
    qdisk_write_byte ( QDSIO_ADDR_DATA_A, 0x5A );
    qdisk_write_byte ( QDSIO_ADDR_DATA_A, 0xA5 );
    /* mechanika A: bajt v obrazu (zápis sektoru řadičem končí stejně) */
    uint8_t v = 0x5A;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_write ( &g_fdc[FDC0].drive[0].handler, 0x200, &v, 1 ) );
    /* RAM disk: adresa 0 (EBh, horní bajt z B), dva bajty dat (EAh) */
    ramdisk_std_write_byte ( 0x00EB, 0x00 );
    ramdisk_std_write_byte ( 0x00EA, 0x5A );
    ramdisk_std_write_byte ( 0x00EA, 0xA5 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x5A, ramdisk_std_active ( )->memory[0] );
    advance_frames ( 200 );
    ramdisk_on_screen_done ( );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
}


/* Read-only SD při připojení: jednotky obraz dostanou bez ochrany proti zápisu,
 * zapisují do paměti, soubory na SD se nezmění. Bez Read-only SD se změní. */
void test_uc3_037_units_readonly_sd ( void ) {
    for ( int ro = 1; ro >= 0; ro-- ) {
        units_ro_begin ( "direct" );
        char *qd0 = sd_sha ( "GAME.MZQ" ), *fd0 = sd_sha ( "DISK.DSK" ), *rd0 = sd_sha ( "RD.MZR" );
        unicard_set_readonly ( ro );
        units_connect ( );
        /* Quick Disk karty: vložený, zapisovatelný (program ochranu nevidí) */
        TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );
        TEST_ASSERT_TRUE ( g_qdisk.status & QDSTS_IMG_READY );
        TEST_ASSERT_FALSE ( g_qdisk.status & QDSTS_IMG_READONLY );
        TEST_ASSERT_EQUAL_INT ( ro ? QDISK_STORAGE_DISCARD : QDISK_STORAGE_DIRECT, (int) g_qdisk.storage_mode );
        /* mechanika A: obraz karty bez ochrany proti zápisu */
        TEST_ASSERT_TRUE ( fdc_test_drive_id_mounted ( &g_fdc[FDC0], 0 ) );
        TEST_ASSERT_EQUAL_INT ( 0, g_fdc[FDC0].drive[0].readonly );
        TEST_ASSERT_EQUAL_INT ( ro ? FDC_STORAGE_DISCARD : FDC_STORAGE_DIRECT, (int) g_fdc[FDC0].drive[0].storage_mode );
        /* RAM disk: SRAM */
        TEST_ASSERT_NOT_NULL ( g_ramdisk.std.ext_filepath );
        TEST_ASSERT_EQUAL_INT ( RAMDISK_TYPE_SRAM, (int) ramdisk_std_active ( )->type );
        units_write_all ( );
        char *qd1 = sd_sha ( "GAME.MZQ" ), *fd1 = sd_sha ( "DISK.DSK" ), *rd1 = sd_sha ( "RD.MZR" );
        if ( ro ) {
            TEST_ASSERT_EQUAL_STRING ( qd0, qd1 );
            TEST_ASSERT_EQUAL_STRING ( fd0, fd1 );
            TEST_ASSERT_EQUAL_STRING ( rd0, rd1 );
        } else {
            TEST_ASSERT_NOT_EQUAL ( 0, strcmp ( qd0, qd1 ) );
            TEST_ASSERT_NOT_EQUAL ( 0, strcmp ( fd0, fd1 ) );
            TEST_ASSERT_NOT_EQUAL ( 0, strcmp ( rd0, rd1 ) );
        }
        g_free ( qd0 ); g_free ( fd0 ); g_free ( rd0 );
        g_free ( qd1 ); g_free ( fd1 ); g_free ( rd1 );
        units_ro_end ( );
    }
}


/* Read-only SD zapnuté za běhu: média vložená kartou dřív (Quick Disk DIRECT,
 * mechanika A CACHED i DIRECT, RAM disk) se přestanou zapisovat hned. */
void test_uc3_037_units_readonly_sd_runtime ( void ) {
    const char *modes[2] = { "cached", "direct" };
    for ( int m = 0; m < 2; m++ ) {
        units_ro_begin ( modes[m] );
        unicard_set_readonly ( 0 );
        units_connect ( );
        TEST_ASSERT_EQUAL_INT ( QDISK_STORAGE_DIRECT, (int) g_qdisk.storage_mode );
        /* změna z doby před zapnutím ochrany (CACHED ji zapíše při přepnutí) */
        uint8_t v = 0x77;
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_write ( &g_fdc[FDC0].drive[0].handler, 0x300, &v, 1 ) );
        unicard_set_readonly ( 1 );
        char *qd0 = sd_sha ( "GAME.MZQ" ), *fd0 = sd_sha ( "DISK.DSK" ), *rd0 = sd_sha ( "RD.MZR" );
        TEST_ASSERT_EQUAL_INT ( QDISK_STORAGE_DISCARD, (int) g_qdisk.storage_mode );
        TEST_ASSERT_TRUE ( g_qdisk.status & QDSTS_IMG_READY );
        TEST_ASSERT_FALSE ( g_qdisk.status & QDSTS_IMG_READONLY );
        TEST_ASSERT_EQUAL_INT ( FDC_STORAGE_DISCARD, (int) g_fdc[FDC0].drive[0].storage_mode );
        TEST_ASSERT_EQUAL_INT ( 0, g_fdc[FDC0].drive[0].readonly );
        /* obsah médií zůstal (Quick Disk ze souboru do paměti) */
        uint8_t b = 0;
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_read ( &g_qdisk.handler, 0x10, &b, 1 ) );
        TEST_ASSERT_EQUAL_HEX8 ( (uint8_t) ( 0x10 * 7 ), b );
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_read ( &g_fdc[FDC0].drive[0].handler, 0x300, &b, 1 ) );
        TEST_ASSERT_EQUAL_HEX8 ( 0x77, b );
        /* změna z doby před ochranou je v souboru (CACHED při přepnutí, DIRECT hned) */
        char *dp = sd_path ( "DISK.DSK" );
        gchar *c = NULL;
        gsize len = 0;
        TEST_ASSERT_TRUE ( g_file_get_contents ( dp, &c, &len, NULL ) );
        TEST_ASSERT_TRUE ( len > 0x300 );
        TEST_ASSERT_EQUAL_HEX8 ( 0x77, (uint8_t) c[0x300] );
        g_free ( c );
        g_free ( dp );
        units_write_all ( );
        char *qd1 = sd_sha ( "GAME.MZQ" ), *fd1 = sd_sha ( "DISK.DSK" ), *rd1 = sd_sha ( "RD.MZR" );
        TEST_ASSERT_EQUAL_STRING ( qd0, qd1 );
        TEST_ASSERT_EQUAL_STRING ( fd0, fd1 );
        TEST_ASSERT_EQUAL_STRING ( rd0, rd1 );
        g_free ( qd0 ); g_free ( fd0 ); g_free ( rd0 );
        g_free ( qd1 ); g_free ( fd1 ); g_free ( rd1 );
        units_ro_end ( );
    }
}


/* --- vlastnictví mechanik FDD a Quick Disku (plans/E24-media-fdd-qd-vlastnictvi.md) --- */

/** @brief FDC1 před testem vlastnictví (obnova v owner_end()). */
static st_FDC s_owner_saved_fdc1;

/**
 * @brief Hodnota INI klíče cesty mechaniky (`[FDC] wd279x_fdd<n>_dskpath`, `[FDC1] ...`).
 * @param fdc_index FDC0 nebo FDC1.
 * @param drive Mechanika 0 až 3.
 * @return Text klíče (patří cfgfile), "" bez sekce.
 */
static const char* owner_ini ( unsigned fdc_index, unsigned drive ) {
    CFGMOD *m = cfgroot_get_module_by_name ( g_cfgmain, (char*) fdc_cfg_section_name ( &g_fdc[fdc_index] ) );
    TEST_ASSERT_NOT_NULL ( m );
    const char *v = cfgmodule_get_element_text_value_by_name ( m, (char*) fdc_dskpath_keyname ( &g_fdc[fdc_index], drive ) );
    return v ? v : "";
}

/** @brief Má mechanika vložený soubor s touto koncovkou cesty? */
static int owner_holds ( unsigned fdc_index, unsigned drive, const char *suffix ) {
    const st_FDDrive *d = &g_fdc[fdc_index].drive[drive];
    return d->mounted && g_str_has_suffix ( d->filename, suffix );
}

/** @brief SHA-256 a délka souboru na SD jako text "délka:sha" (g_free). */
static char* owner_digest ( const char *rel ) {
    char *p = sd_path ( rel );
    gchar *c = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE ( g_file_get_contents ( p, &c, &len, NULL ) );
    char *h = g_compute_checksum_for_data ( G_CHECKSUM_SHA256, (const guchar*) c, len );
    char *r = g_strdup_printf ( "%lu:%s", (unsigned long) len, h );
    g_free ( h );
    g_free ( c );
    g_free ( p );
    return r;
}

/**
 * @brief Obrazy karty (units_ro_begin(), DISK.DSK výplň 0E5h) a obrazy uživatele
 *        USER0.DSK (0A1h), USER1.DSK (0B2h), USERQ.MZQ (0C3h); FDC0 i FDC1 prázdné.
 */
static void owner_begin ( void ) {
    units_ro_begin ( "direct" );
    s_owner_saved_fdc1 = g_fdc[FDC1];
    g_fdc[FDC1].connected = FDC_CONNECTED;
    for ( unsigned c = 0; c < 2; c++ ) {
        for ( unsigned d = 0; d < 4; d++ ) {
            fdc_umount ( &g_fdc[c], d );
            fdc_cfg_set_readonly ( &g_fdc[c], d, 0 );
            fdc_cfg_set_storage_mode ( &g_fdc[c], d, "direct" );
            fdc_cfg_set_dskpath ( &g_fdc[c], d, "" );
        }
    }
    char *p = sd_path ( "USER0.DSK" );
    write_test_dsk_fill ( p, 0xA1 );
    g_free ( p );
    p = sd_path ( "USER1.DSK" );
    write_test_dsk_fill ( p, 0xB2 );
    g_free ( p );
    uint8_t *q = g_malloc ( QDISK_FORMAT_SIZE );
    memset ( q, 0xC3, QDISK_FORMAT_SIZE );
    p = sd_path ( "USERQ.MZQ" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, (const char*) q, QDISK_FORMAT_SIZE, NULL ) );
    g_free ( p );
    g_free ( q );
}

/** @brief Odpojí kartu, vyprázdní mechaniky obou řadičů a vrátí stav před testem. */
static void owner_end ( void ) {
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    unicard_set_readonly ( 0 );
    for ( unsigned c = 0; c < 2; c++ ) {
        for ( unsigned d = 0; d < 4; d++ ) {
            fdc_umount ( &g_fdc[c], d );
            fdc_cfg_set_storage_mode ( &g_fdc[c], d, "cached" );
        }
    }
    g_fdc[FDC1] = s_owner_saved_fdc1;
    units_ro_end ( );
}

/** @brief Vložení obrazu uživatelem (menu: cesta do INI). @param rel Soubor na SD. */
static void owner_user_insert ( unsigned fdc_index, unsigned drive, const char *rel ) {
    char *p = sd_path ( rel );
    fdc_mount_dskfile ( &g_fdc[fdc_index], drive, p );
    TEST_ASSERT_TRUE ( owner_holds ( fdc_index, drive, rel ) );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( fdc_index, drive ), rel ) );
    g_free ( p );
}

/** @brief Příkaz MOUNT karty (10h) pro jednotku 0 až 3 bez chyby. */
static void owner_card_mount ( uint8_t unit, const char *sd_name ) {
    uint8_t st[4];
    cmd ( 0x10 );
    dat ( unit );
    str ( sd_name );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
}


/**
 * @brief E24 F1: karta drží mechaniku 0 v FDC0, uživatel přepne Managed FDC na FDC1.
 * Read-only SD i odpojení karty míří na FDC0 (kde karta je), uživatelův obraz
 * se vrátí do FDC0, FDC1 zůstane netknutý; soubory se nezmění.
 */
void test_uc3_037_fdd_owner_follows_controller ( void ) {
    owner_begin ( );
    owner_user_insert ( FDC0, 0, "USER0.DSK" );
    char *u0 = owner_digest ( "USER0.DSK" ), *c0 = owner_digest ( "DISK.DSK" );
    units_connect ( );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "USER0.DSK" ) );

    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_FDC1 );
    unicard_set_readonly ( 1 );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( FDC_STORAGE_DISCARD, (int) g_fdc[FDC0].drive[0].storage_mode,
                                    "Read-only SD must reach the drive the card holds (FDC0)" );
    TEST_ASSERT_FALSE ( g_fdc[FDC1].drive[0].mounted );
    uint8_t v = 0x5A;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_write ( &g_fdc[FDC0].drive[0].handler, 0x200, &v, 1 ) );

    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE_MESSAGE ( owner_holds ( FDC0, 0, "USER0.DSK" ), "the user image must return to FDC0" );
    TEST_ASSERT_FALSE ( g_fdc[FDC1].drive[0].mounted );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "USER0.DSK" ) );
    TEST_ASSERT_EQUAL_STRING ( "", owner_ini ( FDC1, 0 ) );
    char *u1 = owner_digest ( "USER0.DSK" ), *c1 = owner_digest ( "DISK.DSK" );
    TEST_ASSERT_EQUAL_STRING ( u0, u1 );
    TEST_ASSERT_EQUAL_STRING ( c0, c1 );
    g_free ( u0 ); g_free ( c0 ); g_free ( u1 ); g_free ( c1 );
    owner_end ( );
}


/**
 * @brief E24 F1: po změně Managed FDC karta vloží obraz do nového řadiče (MOUNT);
 * mechanika v původním řadiči se vrátí uživateli hned, ne až nikdy.
 */
void test_uc3_037_fdd_owner_moves_with_mount ( void ) {
    owner_begin ( );
    owner_user_insert ( FDC0, 0, "USER0.DSK" );
    units_connect ( );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    unicard_set_managed_fdc ( UNICARD_MANAGED_FDC_FDC1 );
    owner_card_mount ( 0, "/DISK.DSK" );
    TEST_ASSERT_TRUE ( owner_holds ( FDC1, 0, "DISK.DSK" ) );
    TEST_ASSERT_TRUE_MESSAGE ( owner_holds ( FDC0, 0, "USER0.DSK" ), "FDC0 drive 0 must go back to the user" );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "USER0.DSK" ) );
    TEST_ASSERT_FALSE ( g_fdc[FDC1].drive[0].mounted );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "USER0.DSK" ) );
    TEST_ASSERT_EQUAL_STRING ( "", owner_ini ( FDC1, 0 ) );
    owner_end ( );
}


/**
 * @brief E24 F3: uživatel vloží do mechaniky karty vlastní obraz (menu i MCP bez
 * cesty v INI). Mechanika pak patří jemu: Read-only SD ji nepřepne do paměti
 * a odpojení karty ji nezmění.
 */
void test_uc3_037_fdd_user_insert_takes_drive ( void ) {
    owner_begin ( );
    units_connect ( );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    char *c0 = owner_digest ( "DISK.DSK" ), *u0 = owner_digest ( "USER0.DSK" );
    owner_user_insert ( FDC0, 0, "USER0.DSK" );
    unicard_set_readonly ( 1 );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( FDC_STORAGE_DIRECT, (int) g_fdc[FDC0].drive[0].storage_mode,
                                    "Read-only SD must not discard the user's image" );
    uint8_t v = 0x5A;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_write ( &g_fdc[FDC0].drive[0].handler, 0x200, &v, 1 ) );
    unicard_set_readonly ( 0 );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "USER0.DSK" ) );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "USER0.DSK" ) );
    fdc_umount_keep_cfg ( &g_fdc[FDC0], 0 );     /* zavřít soubor (DIRECT bufferuje) */
    char *c1 = owner_digest ( "DISK.DSK" ), *u1 = owner_digest ( "USER0.DSK" );
    TEST_ASSERT_EQUAL_STRING ( c0, c1 );
    TEST_ASSERT_NOT_EQUAL ( 0, strcmp ( u0, u1 ) );     /* zápis programu šel do obrazu uživatele */
    g_free ( c0 ); g_free ( u0 ); g_free ( c1 ); g_free ( u1 );

    /* vysunutí uživatelem a vložení bez cesty v INI (MCP bytes_b64) */
    units_connect ( );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    fdc_umount ( &g_fdc[FDC0], 0 );
    TEST_ASSERT_EQUAL_STRING ( "", owner_ini ( FDC0, 0 ) );
    char *p = sd_path ( "USER1.DSK" );
    fdc_mount_dskfile_keep_cfg ( &g_fdc[FDC0], 0, p );
    g_free ( p );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "USER1.DSK" ) );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE_MESSAGE ( owner_holds ( FDC0, 0, "USER1.DSK" ), "the disconnect must not eject the user's image" );
    TEST_ASSERT_EQUAL_STRING ( "", owner_ini ( FDC0, 0 ) );
    owner_end ( );
}


/**
 * @brief media-unsaved M1b: MOUNT do mechaniky uživatele se změnami, které nejde uložit.
 *
 * Uživatel má v mechanice 1 obraz USER1.DSK v režimu cached se zápisem,
 * soubor je jen pro čtení. MOUNT 1 s prázdnou cestou i s obrazem karty
 * musí skončit chybou, kterou program vidí (dřív prázdná cesta hlásila
 * úspěch); mechanika zůstane uživateli i se změnou a cfg zapsaný na SD
 * zůstane (jako ve firmwaru). Odpojení karty mechaniku nesmí "vrátit"
 * z INI: změna v paměti zůstane (ověření bodu a revize: zapsaný bit
 * `fdc_owned` bez převzetí). Po zpřístupnění souboru vysunutí změnu uloží.
 */
void test_uc3_037_mount_refused_unsaved_user_drive ( void ) {
    owner_begin ( );
    fdc_cfg_set_storage_mode ( &g_fdc[FDC0], 1, "cached" );
    units_connect ( );
    owner_user_insert ( FDC0, 1, "USER1.DSK" );
    uint8_t v = 0x5A;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_write ( &g_fdc[FDC0].drive[1].handler, 0x200, &v, 1 ) );
    TEST_ASSERT_TRUE ( fdc_drive_has_unsaved_changes ( &g_fdc[FDC0], 1 ) );
    char *user = sd_path ( "USER1.DSK" );
    TEST_ASSERT_EQUAL_INT ( 0, g_chmod ( user, 0444 ) );

    uint8_t st_empty[4], st_img[4];
    cmd ( 0x10 );
    dat ( 1 );
    str ( "" );
    sts ( st_empty );
    const int held1 = owner_holds ( FDC0, 1, "USER1.DSK" );
    cmd ( 0x10 );
    dat ( 1 );
    str ( "/USER0.DSK" );
    sts ( st_img );
    const int held2 = owner_holds ( FDC0, 1, "USER1.DSK" );
    char *cfg = sd_path ( "unicard/fd1.cfg" );
    gchar *c = NULL;
    const int cfg_kept = g_file_get_contents ( cfg, &c, NULL, NULL ) && c && !strcmp ( c, "/USER0.DSK" );
    g_free ( c );

    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    const int held3 = owner_holds ( FDC0, 1, "USER1.DSK" );
    const int unsaved3 = fdc_drive_has_unsaved_changes ( &g_fdc[FDC0], 1 );
    uint8_t r = 0;
    if ( held3 ) ( void ) generic_driver_read ( &g_fdc[FDC0].drive[1].handler, 0x200, &r, 1 );

    TEST_ASSERT_EQUAL_INT ( 0, g_chmod ( user, 0666 ) );
    TEST_ASSERT_EQUAL_HEX8_MESSAGE ( ST_ERR, st_empty[0] & ST_ERR, "MOUNT 1 with an empty name is an error" );
    TEST_ASSERT_TRUE_MESSAGE ( held1, "the user keeps the drive after MOUNT with an empty name" );
    TEST_ASSERT_EQUAL_HEX8_MESSAGE ( ST_ERR, st_img[0] & ST_ERR, "MOUNT 1 with an image is an error" );
    TEST_ASSERT_TRUE_MESSAGE ( held2, "the user keeps the drive after MOUNT with an image" );
    TEST_ASSERT_TRUE_MESSAGE ( cfg_kept, "fd1.cfg written by MOUNT stays on the SD card" );
    TEST_ASSERT_TRUE_MESSAGE ( held3 && unsaved3 && r == 0x5A, "disconnecting the card keeps the user's changes" );

    fdc_umount ( &g_fdc[FDC0], 1 );
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE ( g_file_get_contents ( user, &data, &len, NULL ) );
    TEST_ASSERT_TRUE ( len > 0x200 );
    TEST_ASSERT_EQUAL_HEX8_MESSAGE ( 0x5A, (uint8_t) data[0x200], "the change is saved on eject" );
    g_free ( data );
    g_remove ( cfg );
    g_free ( cfg );
    g_free ( user );
    fdc_cfg_set_storage_mode ( &g_fdc[FDC0], 1, "cached" );
    owner_end ( );
}


/**
 * @brief E24 F2: stav modulu ze snapshotu (`fdc_owned` 0) nesouhlasí s mechanikou,
 * do které karta mezitím vložila obraz. Odpojení karty ji přesto vrátí
 * uživateli (vlastnictví hostitele ověřené proti skutečnému médiu).
 */
void test_uc3_037_fdd_owner_survives_module_state ( void ) {
    owner_begin ( );
    char *p = sd_path ( "unicard/fd0.cfg" );
    g_remove ( p );
    g_free ( p );
    owner_user_insert ( FDC0, 0, "USER0.DSK" );
    units_connect ( );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "USER0.DSK" ) );
    GByteArray *b = blob_save ( );
    owner_card_mount ( 0, "/DISK.DSK" );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    TEST_ASSERT_EQUAL_INT ( 0, TEST_FW->state_load ( b->data, b->len ) );
    g_byte_array_unref ( b );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE_MESSAGE ( owner_holds ( FDC0, 0, "USER0.DSK" ), "the card image must not stay after the disconnect" );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "USER0.DSK" ) );
    owner_end ( );
}


/**
 * @brief E24 F4: zavaděč SROM, karta převzala Quick Disk (obraz z qd.cfg). Uživatel
 * pak zvolí MZ-1F11 s vlastním obrazem: reset MZ ani výměna strany mu
 * mechaniku nevezmou, odpojení karty ji nechá. Až nové zapnutí karty ji
 * převezme znovu.
 */
void test_uc3_037_qd_user_choice_after_card ( void ) {
    owner_begin ( );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    units_connect ( );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "GAME.MZQ" ) );
    char *q0 = owner_digest ( "USERQ.MZQ" ), *g0 = owner_digest ( "GAME.MZQ" );

    TEST_ASSERT_EQUAL_INT ( 0, qdisk_apply_connection ( QDISK_REQ_MZ1F11 ) );
    char *p = sd_path ( "USERQ.MZQ" );
    TEST_ASSERT_EQUAL_INT ( 0, qdisk_mount_path ( p, 0 ) );
    g_free ( p );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type );

    unicard_reset ( );
    TEST_ASSERT_EQUAL_UINT_MESSAGE ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type, "MZ reset must not take QD back" );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "USERQ.MZQ" ) );
    p = sd_path ( "GAME.MZQ" );
    unicard_host_qd_swap ( p );
    g_free ( p );
    TEST_ASSERT_EQUAL_UINT_MESSAGE ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type, "side swap must not take QD back" );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "USERQ.MZQ" ) );
    unicard_reset ( );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type );

    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "USERQ.MZQ" ) );
    char *q1 = owner_digest ( "USERQ.MZQ" ), *g1 = owner_digest ( "GAME.MZQ" );
    TEST_ASSERT_EQUAL_STRING ( q0, q1 );
    TEST_ASSERT_EQUAL_STRING ( g0, g1 );

    /* nové zapnutí karty: karta Quick Disk převezme znovu */
    units_connect ( );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "GAME.MZQ" ) );
    g_free ( q0 ); g_free ( g0 ); g_free ( q1 ); g_free ( g1 );
    owner_end ( );
}


/**
 * @brief E24 F6: zavádění přes Quick Disk (bez boot_srom) převezme mechaniku i od
 * uživatele, který ji měl odpojenou nebo virtuální. Odpojení karty mu vrátí
 * jeho volbu (2.0.7 ji ztrácel: připojená MZ-1F11).
 */
void test_uc3_037_qd_loader_restores_user_choice ( void ) {
    owner_begin ( );
    char *p = sd_path ( "unicard/qd.cfg" );
    g_remove ( p );
    g_free ( p );
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    for ( int pass = 0; pass < 2; pass++ ) {
        qdisk_close ( );
        if ( pass == 0 ) {
            g_qdisk.connected = QDISK_DISCONNECTED;
            g_qdisk.type = QDISK_TYPE_IMAGE;
        } else {
            g_qdisk.connected = QDISK_CONNECTED;
            g_qdisk.type = QDISK_TYPE_VIRTUAL;
        }
        units_connect ( );
        TEST_ASSERT_EQUAL_UINT ( QDISK_CONNECTED, (unsigned) g_qdisk.connected );
        TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );
        unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
        if ( pass == 0 ) {
            TEST_ASSERT_EQUAL_UINT_MESSAGE ( QDISK_DISCONNECTED, (unsigned) g_qdisk.connected,
                                             "the user's disconnected QD must stay disconnected" );
        } else {
            TEST_ASSERT_EQUAL_UINT ( QDISK_CONNECTED, (unsigned) g_qdisk.connected );
            TEST_ASSERT_EQUAL_UINT_MESSAGE ( QDISK_TYPE_VIRTUAL, (unsigned) g_qdisk.type,
                                             "the user's virtual QD must come back" );
        }
    }
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    owner_end ( );
}


/* --- nálezy revize E24 (plans/E24b-revize-e24.md) --- */

/** @brief Příkaz MOUNT karty (10h), který skončí chybou (jednotka zůstane bez obrazu karty). */
static void owner_card_mount_fails ( uint8_t unit, const char *sd_name ) {
    uint8_t st[4];
    cmd ( 0x10 );
    dat ( unit );
    str ( sd_name );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR, st[0] & ST_ERR );
}


/**
 * @brief E24b G1: uživatel vloží do mechaniky karty tutéž cestu, jakou tam
 * vložila karta. Je to vložení uživatelem: cesta jde do INI, mechanika je
 * jeho (Read-only SD ji nepřepne do paměti) a odpojení karty ji nezmění.
 */
void test_uc3_037_fdd_user_inserts_card_path ( void ) {
    owner_begin ( );
    owner_user_insert ( FDC0, 0, "USER0.DSK" );
    units_connect ( );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    TEST_ASSERT_EQUAL_INT ( 1, g_fdc[FDC0].drive[0].cfg_keep );
    /* přesně tentýž řetězec cesty, jaký vložila karta (menu, MCP media_insert) */
    char *p = g_strdup ( g_fdc[FDC0].drive[0].filename );
    fdc_mount_dskfile ( &g_fdc[FDC0], 0, p );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( p, owner_ini ( FDC0, 0 ), "the user's insert of the card's path must go to the INI" );
    g_free ( p );
    TEST_ASSERT_EQUAL_INT ( 0, g_fdc[FDC0].drive[0].cfg_keep );
    unicard_set_readonly ( 1 );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( FDC_STORAGE_DIRECT, (int) g_fdc[FDC0].drive[0].storage_mode,
                                    "Read-only SD must not discard the user's drive" );
    unicard_set_readonly ( 0 );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE_MESSAGE ( owner_holds ( FDC0, 0, "DISK.DSK" ), "the disconnect must keep the user's choice" );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "DISK.DSK" ) );
    owner_end ( );
}


/**
 * @brief E24b G1 obráceně: karta vloží obraz, který má uživatel v INI. Vrácení
 * uživateli je vložení uživatelem (`cfg_keep` 0, nastavení uživatele), ne
 * nové otevření obrazu karty.
 */
void test_uc3_037_fdd_card_inserts_user_path ( void ) {
    owner_begin ( );
    fdc_cfg_set_storage_mode ( &g_fdc[FDC0], 0, "cached" );
    /* uživatel vloží přesně tentýž řetězec cesty, jaký vkládá karta */
    units_connect ( );
    char *p = g_strdup ( g_fdc[FDC0].drive[0].filename );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    fdc_mount_dskfile ( &g_fdc[FDC0], 0, p );
    TEST_ASSERT_EQUAL_STRING ( p, owner_ini ( FDC0, 0 ) );
    g_free ( p );
    TEST_ASSERT_EQUAL_INT ( 0, g_fdc[FDC0].drive[0].cfg_keep );
    unicard_set_readonly ( 1 );
    units_connect ( );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    TEST_ASSERT_EQUAL_INT ( 1, g_fdc[FDC0].drive[0].cfg_keep );
    TEST_ASSERT_EQUAL_INT ( FDC_STORAGE_DISCARD, (int) g_fdc[FDC0].drive[0].storage_mode );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 0, g_fdc[FDC0].drive[0].cfg_keep,
                                    "the drive given back must not inherit the card's cfg_keep" );
    TEST_ASSERT_EQUAL_INT ( FDC_STORAGE_CACHED, (int) g_fdc[FDC0].drive[0].storage_mode );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "DISK.DSK" ) );
    /* nová volba read-only pak zapisuje do INI jako u každé mechaniky uživatele */
    fdc_umount ( &g_fdc[FDC0], 0 );
    TEST_ASSERT_EQUAL_STRING ( "", owner_ini ( FDC0, 0 ) );
    owner_end ( );
}


/**
 * @brief E24b G2: neúspěšný MOUNT 0 až 3 (soubor chybí) vrátí mechaniku
 * uživateli, ať ji karta předtím držela, nebo ne; při zapnutí karty
 * s `fdN.cfg` na chybějící soubor totéž.
 */
void test_uc3_037_fdd_failed_mount_gives_back ( void ) {
    owner_begin ( );
    owner_user_insert ( FDC0, 0, "USER0.DSK" );
    owner_user_insert ( FDC0, 1, "USER1.DSK" );
    units_connect ( );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 1, "USER1.DSK" ) );

    owner_card_mount_fails ( 1, "/NOFILE.DSK" );
    TEST_ASSERT_TRUE_MESSAGE ( owner_holds ( FDC0, 1, "USER1.DSK" ), "a failed MOUNT must give the drive back" );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 1 ), "USER1.DSK" ) );
    owner_card_mount_fails ( 0, "/NOFILE.DSK" );
    TEST_ASSERT_TRUE_MESSAGE ( owner_holds ( FDC0, 0, "USER0.DSK" ), "a failed MOUNT must give the card's drive back" );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "USER0.DSK" ) );

    /* fd0.cfg a fd1.cfg teď míří na chybějící soubor: zapnutí karty mechaniky nechá */
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    units_connect ( );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "USER0.DSK" ) );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 1, "USER1.DSK" ) );
    /* MOUNT s existujícím souborem mechaniku zase vezme */
    owner_card_mount ( 1, "/DISK.DSK" );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 1, "DISK.DSK" ) );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 1, "USER1.DSK" ) );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 1 ), "USER1.DSK" ) );
    owner_end ( );
}


/**
 * @brief E24b G3: karta převzala Quick Disk (zavaděč SROM, obraz z qd.cfg),
 * uživatel ho přepne na virtuální, pak reset se změnou boot_srom Quick Disk
 * převezme znovu (zavaděč). Odpojení karty vrátí poslední volbu uživatele
 * (virtuální), ne volbu z prvního převzetí.
 */
void test_uc3_037_qd_user_choice_survives_srom_switch ( void ) {
    owner_begin ( );
    TEST_ASSERT_EQUAL_INT ( 0, qdisk_apply_connection ( QDISK_REQ_MZ1F11 ) );
    char *p = sd_path ( "USERQ.MZQ" );
    TEST_ASSERT_EQUAL_INT ( 0, qdisk_mount_path ( p, 0 ) );
    g_free ( p );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    units_connect ( );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );

    TEST_ASSERT_EQUAL_INT ( 0, qdisk_apply_connection ( QDISK_REQ_VIRTUAL ) );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_VIRTUAL, (unsigned) g_qdisk.type );
    p = sd_path ( "unicard/qd.cfg" );
    g_remove ( p );
    g_free ( p );
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    unicard_reset ( );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );

    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_EQUAL_UINT ( QDISK_CONNECTED, (unsigned) g_qdisk.connected );
    TEST_ASSERT_EQUAL_UINT_MESSAGE ( QDISK_TYPE_VIRTUAL, (unsigned) g_qdisk.type,
                                     "the disconnect must give back the user's latest QD choice" );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    owner_end ( );
}


/**
 * @brief E24b G3 v režimu zavaděče (0.37 bez boot_srom): uživatel po převzetí
 * kartou zvolí MZ-1F11 s vlastním obrazem. MOUNT 5 skončí chybou (obraz karty
 * v mechanice není), reset MZ mechaniku nevezme, odpojení ji nechá.
 */
void test_uc3_037_qd_loader_mode_user_holds ( void ) {
    owner_begin ( );
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    units_connect ( );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "GAME.MZQ" ) );
    TEST_ASSERT_EQUAL_INT ( 0, qdisk_apply_connection ( QDISK_REQ_MZ1F11 ) );
    char *p = sd_path ( "USERQ.MZQ" );
    TEST_ASSERT_EQUAL_INT ( 0, qdisk_mount_path ( p, 0 ) );
    g_free ( p );

    owner_card_mount_fails ( 5, "/GAME.MZQ" );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "USERQ.MZQ" ) );
    unicard_reset ( );
    TEST_ASSERT_EQUAL_UINT_MESSAGE ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type, "MZ reset must not take QD back" );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "USERQ.MZQ" ) );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "USERQ.MZQ" ) );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    owner_end ( );
}


/**
 * @brief Mezery testů E24: Quick Disk karty, který uživatel odpojí, nebo do
 * kterého vloží tentýž obraz jako karta (zavaděč SROM). Volba platí do
 * odpojení karty, výměna strany ani reset ji nemění.
 */
void test_uc3_037_qd_user_disconnect_and_same_image ( void ) {
    owner_begin ( );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    for ( int pass = 0; pass < 2; pass++ ) {
        units_connect ( );
        TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );
        if ( pass == 0 ) {
            TEST_ASSERT_EQUAL_INT ( 0, qdisk_apply_connection ( QDISK_REQ_DISCONNECTED ) );
        } else {
            TEST_ASSERT_EQUAL_INT ( 0, qdisk_apply_connection ( QDISK_REQ_MZ1F11 ) );
            char *p = sd_path ( "GAME.MZQ" );
            TEST_ASSERT_EQUAL_INT ( 0, qdisk_mount_path ( p, 0 ) );
            g_free ( p );
        }
        unicard_reset ( );
        char *p = sd_path ( "GAME.MZQ" );
        unicard_host_qd_swap ( p );
        g_free ( p );
        if ( pass == 0 ) {
            TEST_ASSERT_EQUAL_UINT ( QDISK_DISCONNECTED, (unsigned) g_qdisk.connected );
        } else {
            TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type );
            TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "GAME.MZQ" ) );
        }
        unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
        if ( pass == 0 ) {
            TEST_ASSERT_EQUAL_UINT ( QDISK_DISCONNECTED, (unsigned) g_qdisk.connected );
        } else {
            TEST_ASSERT_EQUAL_UINT ( QDISK_CONNECTED, (unsigned) g_qdisk.connected );
            TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_IMAGE, (unsigned) g_qdisk.type );
            TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "GAME.MZQ" ) );
        }
    }
    owner_end ( );
}


/* --- nálezy revize E24b (plans/E24c-revize-e24b.md) --- */

/** @brief Soubor na SD, který není platný obraz DSK. @param rel Cesta relativně ke kořeni SD. */
static void owner_write_bad_dsk ( const char *rel ) {
    char *p = sd_path ( rel );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "this is not a DSK image", -1, NULL ) );
    g_free ( p );
}

/** @brief "Zápis programu" do paměťového obrazu mechaniky FDC0 (bajt a příznak změny jako WRITE SECTOR). */
static void owner_drive_poke ( unsigned drive, size_t off ) {
    st_FDDrive *d = &g_fdc[FDC0].drive[drive];
    TEST_ASSERT_TRUE ( d->mounted );
    TEST_ASSERT_EQUAL_INT ( HANDLER_TYPE_MEMORY, d->handler.type );
    TEST_ASSERT_TRUE ( off < d->handler.spec.memspec.size );
    d->handler.spec.memspec.ptr[off] ^= 0xFF;
    d->handler.spec.memspec.updated = 1;
}


/**
 * @brief E24c A: obraz karty s Read-only SD je v paměti (DISCARD). Nové
 * otevření (volba ochrany proti zápisu, režim úložiště) ho tam nechá: zápisy
 * programu na SD nejdou. Platí i pro obraz, který se do paměti přepnul až
 * zapnutím Read-only SD.
 */
void test_uc3_037_fdd_ro_reopen_keeps_discard ( void ) {
    owner_begin ( );
    owner_user_insert ( FDC0, 0, "USER0.DSK" );
    char *c0 = owner_digest ( "DISK.DSK" );
    for ( int late = 0; late < 2; late++ ) {
        if ( !late ) unicard_set_readonly ( 1 );
        units_connect ( );
        if ( late ) unicard_set_readonly ( 1 );
        TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
        TEST_ASSERT_EQUAL_INT ( FDC_STORAGE_DISCARD, (int) g_fdc[FDC0].drive[0].storage_mode );

        TEST_ASSERT_EQUAL_INT ( 0, fdc_drive_set_write_protect ( &g_fdc[FDC0], 0, 1, NULL ) );
        TEST_ASSERT_EQUAL_INT ( 0, fdc_drive_set_write_protect ( &g_fdc[FDC0], 0, 0, NULL ) );
        TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( FDC_STORAGE_DISCARD, (int) g_fdc[FDC0].drive[0].storage_mode,
                                        "a reopen must keep the card's image in memory under Read-only SD" );
        fdc_cfg_set_storage_mode ( &g_fdc[FDC0], 0, "cached" );
        fdc_drive_reopen ( &g_fdc[FDC0], 0 );
        TEST_ASSERT_EQUAL_INT ( FDC_STORAGE_DISCARD, (int) g_fdc[FDC0].drive[0].storage_mode );
        TEST_ASSERT_EQUAL_INT ( 1, g_fdc[FDC0].drive[0].cfg_keep );
        TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "USER0.DSK" ) );
        fdc_cfg_set_storage_mode ( &g_fdc[FDC0], 0, "direct" );

        owner_drive_poke ( 0, 0x200 );
        unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
        unicard_set_readonly ( 0 );
        TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "USER0.DSK" ) );
        char *c1 = owner_digest ( "DISK.DSK" );
        TEST_ASSERT_EQUAL_STRING_MESSAGE ( c0, c1, "a write under Read-only SD must not reach the SD" );
        g_free ( c1 );
    }
    g_free ( c0 );
    owner_end ( );
}


/**
 * @brief E24c D: obraz karty, který nejde otevřít (soubor existuje, ale není
 * platný DSK), mechaniku nechá uživateli: MOUNT i zapnutí karty s `fd0.cfg`.
 * Platný obraz pak mechaniku vezme a odpojení ji vrátí.
 */
void test_uc3_037_fdd_bad_card_image_gives_back ( void ) {
    owner_begin ( );
    owner_write_bad_dsk ( "BAD.DSK" );
    owner_user_insert ( FDC0, 1, "USER1.DSK" );
    units_connect ( );
    uint8_t st[4];
    cmd ( 0x10 );
    dat ( 1 );
    str ( "/BAD.DSK" );
    sts ( st );
    TEST_ASSERT_TRUE_MESSAGE ( owner_holds ( FDC0, 1, "USER1.DSK" ), "a card image that cannot be opened must give the drive back" );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 1 ), "USER1.DSK" ) );
    owner_card_mount ( 1, "/DISK.DSK" );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 1, "DISK.DSK" ) );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 1, "USER1.DSK" ) );

    /* zapnutí karty: fd0.cfg míří na neplatný obraz */
    char *p = sd_path ( "unicard/fd0.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, "/BAD.DSK", -1, NULL ) );
    g_free ( p );
    owner_user_insert ( FDC0, 0, "USER0.DSK" );
    units_connect ( );
    TEST_ASSERT_TRUE_MESSAGE ( owner_holds ( FDC0, 0, "USER0.DSK" ), "power on with an invalid card image must keep the user's drive" );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( owner_ini ( FDC0, 0 ), "USER0.DSK" ) );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "USER0.DSK" ) );
    owner_end ( );
}


/**
 * @brief E24c E: vrácení mechaniky uživateli, jehož obraz z INI chybí nebo
 * nejde otevřít. Mechanika zůstane prázdná, INI cestu uživatele drží dál.
 */
void test_uc3_037_fdd_give_back_failure_keeps_ini ( void ) {
    owner_begin ( );
    owner_user_insert ( FDC0, 0, "USER0.DSK" );
    owner_user_insert ( FDC0, 1, "USER1.DSK" );
    char *u0 = g_strdup ( owner_ini ( FDC0, 0 ) );
    char *u1 = g_strdup ( owner_ini ( FDC0, 1 ) );
    units_connect ( );
    owner_card_mount ( 1, "/DISK.DSK" );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 0, "DISK.DSK" ) );
    TEST_ASSERT_TRUE ( owner_holds ( FDC0, 1, "DISK.DSK" ) );
    char *p = sd_path ( "USER0.DSK" );
    TEST_ASSERT_EQUAL_INT ( 0, g_remove ( p ) );
    g_free ( p );
    owner_write_bad_dsk ( "USER1.DSK" );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    TEST_ASSERT_FALSE ( g_fdc[FDC0].drive[0].mounted );
    TEST_ASSERT_FALSE ( g_fdc[FDC0].drive[1].mounted );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( u0, owner_ini ( FDC0, 0 ), "a failed give-back must not clear the user's INI (missing file)" );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( u1, owner_ini ( FDC0, 1 ), "a failed give-back must not clear the user's INI (invalid image)" );
    g_free ( u0 );
    g_free ( u1 );
    owner_end ( );
}


/**
 * @brief E24c C: obraz Quick Disku karty po načtení stavu karty do prázdné
 * mechaniky. Vloží se jen tehdy, když stav kartu zapíná (snapshot s kartou
 * načtený bez karty: Quick Disk typu UNICARD se otevřel dřív, než se karta
 * připojila). Mechaniku vysunutou uživatelem ani mechaniku při přehrávání
 * záznamu nemění.
 */
void test_uc3_037_qd_state_sync_empty_drive ( void ) {
    owner_begin ( );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    units_connect ( );
    TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );
    TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "GAME.MZQ" ) );
    GByteArray *b = unicard_state_blob ( );
    TEST_ASSERT_NOT_NULL ( b );

    for ( int playing = 1; playing >= 0; playing-- ) {
        /* karta odpojená; snapshot nastaví Quick Disk UNICARD dřív, než kartu připojí */
        unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
        qdisk_close ( );
        g_qdisk.connected = QDISK_CONNECTED;
        g_qdisk.type = QDISK_TYPE_UNICARD;
        qdisk_open ( );
        TEST_ASSERT_FALSE ( g_qdisk.handler_valid );
        const int saved_mode = g_replay_mode;
        if ( playing ) g_replay_mode = REPLAY_MODE_PLAYING;
        TEST_ASSERT_EQUAL_INT ( 0, unicard_state_apply ( TEST_FW, UNICARD_CONNECTION_CONNECTED, b->data, b->len ) );
        g_replay_mode = saved_mode;
        if ( playing ) {
            TEST_ASSERT_FALSE_MESSAGE ( g_qdisk.handler_valid, "the card state must not insert the card image while a replay plays" );
        } else {
            TEST_ASSERT_TRUE_MESSAGE ( g_qdisk.handler_valid, "a snapshot that powers the card on must insert the card image" );
            TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "GAME.MZQ" ) );
        }
    }

    /* uživatel Quick Disk vysunul, načte se stav s toutéž (připojenou) kartou */
    qdisk_umount ( );
    TEST_ASSERT_FALSE ( g_qdisk.handler_valid );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_state_apply ( TEST_FW, UNICARD_CONNECTION_CONNECTED, b->data, b->len ) );
    TEST_ASSERT_FALSE_MESSAGE ( g_qdisk.handler_valid, "the card state must not insert the card image into a drive the user ejected" );
    g_byte_array_unref ( b );
    owner_end ( );
}

/**
 * @brief E24c B pro Quick Disk: konec přehrání záznamu vrací Quick Disk
 * cestou qdisk_umount_keep_cfg() a qdisk_open() (replay_media_restore()).
 * Typ UNICARD tím dostane zpět obraz karty i jeho režim (s Read-only SD
 * DISCARD), ne obraz z nastavení uživatele.
 */
void test_uc3_037_qd_replay_restore_keeps_card_image ( void ) {
    owner_begin ( );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    for ( int ro = 0; ro < 2; ro++ ) {
        unicard_set_readonly ( ro );
        units_connect ( );
        TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );
        TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "GAME.MZQ" ) );
        qdisk_umount_keep_cfg ( );
        qdisk_open ( );
        TEST_ASSERT_EQUAL_UINT ( QDISK_TYPE_UNICARD, (unsigned) g_qdisk.type );
        TEST_ASSERT_TRUE ( g_qdisk.handler_valid );
        TEST_ASSERT_TRUE ( g_str_has_suffix ( g_qdisk.filename, "GAME.MZQ" ) );
        TEST_ASSERT_EQUAL_INT ( ro ? QDISK_STORAGE_DISCARD : QDISK_STORAGE_DIRECT, (int) g_qdisk.storage_mode );
        unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    }
    unicard_set_readonly ( 0 );
    owner_end ( );
}

/* --- otázky "Z" (plans/E14-otazky-z.md): P1, P2, P3, P4, P8 --- */

/** @brief Výstup příkazu do bufferu (n bajtů z datového portu). */
static void get_n ( uint8_t *out, int n ) {
    for ( int i = 0; i < n; i++ ) out[i] = get ( );
}

/** @brief Celé číslo LE ze 4 bajtů. */
static uint32_t le32 ( const uint8_t *b ) {
    return (uint32_t) b[0] | ( (uint32_t) b[1] << 8 ) | ( (uint32_t) b[2] << 16 ) | ( (uint32_t) b[3] << 24 );
}

/** @brief Soubor na SD s n nulami. */
static void sd_zero_file ( const char *rel, size_t n ) {
    char *p = sd_path ( rel );
    char *data = g_malloc0 ( n ? n : 1 );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, data, (gssize) n, NULL ) );
    g_free ( data );
    g_free ( p );
}

/*
 * P1 (emu_MZFREPO.c 2feaff1): GETFREE 8 B = celkem a volné sektory LE
 * (do_cmdGETFREE ř. 1529); INTCALLER 1 B (ř. 3152, mzint_getFLAG, tady 00h);
 * UTIME 6 bajtů B se ignoruje, datum a čas z textu "d.m.rrrr h:m:s jméno"
 * (ř. 1378, utils.c str2datetime), uloží se do FAT data a času;
 * SEEK BBBBB: režim 0 od začátku, 1 od konce, 2 dopředu, 3 dozadu, nad 3 = chyba 2,
 * bez souboru chyba 4 (ř. 1095).
 */
void test_uc3_037_p1_formats ( void ) {
    uint8_t st[4], b[64];

    cmd ( 0x20 );       /* GETFREE */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_DOUT, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 8, st[2] );
    get_n ( b, 8 );
    TEST_ASSERT_TRUE ( le32 ( b ) > 0 );
    TEST_ASSERT_TRUE ( le32 ( &b[4] ) <= le32 ( b ) );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ( ST_DOUT | ST_ERR ) );

    cmd ( 0x11 );       /* INTCALLER */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_DOUT, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 1, st[2] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, get ( ) );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_DOUT );

    sd_zero_file ( "U.TXT", 3 );
    cmd ( 0x33 );       /* UTIME: 6 bajtů bez významu, pak text */
    for ( int i = 0; i < 6; i++ ) dat ( 0xA5 );
    str ( "1.2.2024 3:04:06 U.TXT" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
    cmd ( 0x30 );       /* STAT */
    str ( "U.TXT" );
    get_n ( b, 55 );
    TEST_ASSERT_EQUAL_UINT32 ( 3, le32 ( b ) );
    TEST_ASSERT_EQUAL_HEX16 ( ( 44 << 9 ) | ( 2 << 5 ) | 1, b[4] | ( b[5] << 8 ) );    /* 1.2.2024 */
    TEST_ASSERT_EQUAL_HEX16 ( ( 3 << 11 ) | ( 4 << 5 ) | 3, b[6] | ( b[7] << 8 ) );    /* 3:04:06 */
    cmd ( 0x33 );       /* rok musí mít 4 číslice (2000 až 2099) */
    for ( int i = 0; i < 6; i++ ) dat ( 0 );
    str ( "1.2.24 3:04:06 U.TXT" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR, st[0] & ST_ERR );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[2] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[3] );
    cmd ( 0x33 );       /* tvar "r-m-d h:m:s" */
    for ( int i = 0; i < 6; i++ ) dat ( 0 );
    str ( "2030-12-31 23:59:58 U.TXT" );
    cmd ( 0x30 );
    str ( "U.TXT" );
    get_n ( b, 55 );
    TEST_ASSERT_EQUAL_HEX16 ( ( 50 << 9 ) | ( 12 << 5 ) | 31, b[4] | ( b[5] << 8 ) );
    TEST_ASSERT_EQUAL_HEX16 ( ( 23 << 11 ) | ( 59 << 5 ) | 29, b[6] | ( b[7] << 8 ) );

    cmd ( 0x51 );       /* SEEK bez souboru = 4 */
    for ( int i = 0; i < 5; i++ ) dat ( 0 );
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 4, st[2] );
    sd_zero_file ( "S.BIN", 1000 );
    cmd ( 0x50 );
    dat ( 0x01 );
    str ( "S.BIN" );
    static const struct { uint8_t mode; uint32_t off; uint32_t tell; } seeks[] = {
        { 0, 100, 100 }, { 2, 50, 150 }, { 3, 30, 120 }, { 1, 10, 990 }, { 0, 0, 0 },
    };
    for ( unsigned i = 0; i < sizeof ( seeks ) / sizeof ( seeks[0] ); i++ ) {
        cmd ( 0x51 );
        dat ( seeks[i].mode );
        for ( int k = 0; k < 4; k++ ) dat ( (uint8_t) ( seeks[i].off >> ( 8 * k ) ) );
        cmd ( 0x55 );   /* TELL */
        get_n ( b, 4 );
        TEST_ASSERT_EQUAL_UINT32 ( seeks[i].tell, le32 ( b ) );
    }
    cmd ( 0x51 );       /* režim 4 = chyba 2, pozice zůstane */
    dat ( 4 );
    for ( int k = 0; k < 4; k++ ) dat ( 0 );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR, st[0] & ST_ERR );
    TEST_ASSERT_EQUAL_UINT8 ( 2, st[2] );
    cmd ( 0x54 );
}


/*
 * P2 (emu_MZFREPO_read ř. 3746 2feaff1): bajt 2 stavu bez chyby po pořadí
 * COPY (procenta), cloud (procenta), výstup nebo parametry (buf_count, zbývá),
 * GETCONFIG (zbytek záznamu), otevřený adresář nebo soubor (filebuf_count), jinak 0.
 * S chybou kód chyby (výslovný, jinak 6 při chybě FatFs, jinak 0).
 */
void test_uc3_037_p2_status_byte2 ( void ) {
    uint8_t st[4], b[80];
    cmd ( 0x04 );       /* STORNO: nic neběží */
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[2] );

    cmd ( 0x51 );       /* SEEK: parametry, 255 - 0 řetězců, po 2 bajtech 253 */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_BUSY, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 255, st[2] );
    dat ( 0 );
    dat ( 0 );
    sts ( st );         /* STSR fázi parametrů nemění */
    TEST_ASSERT_EQUAL_HEX8 ( ST_BUSY, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 253, st[2] );
    cmd ( 0x30 );       /* STAT "S": 255 - 1 */
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 254, st[2] );
    str ( "NONE.TXT" );
    sts ( st );         /* chyba FatFs: 6, FRESULT v bajtu 3 */
    TEST_ASSERT_EQUAL_HEX8 ( ST_ERR, st[0] & ST_ERR );
    TEST_ASSERT_EQUAL_UINT8 ( 6, st[2] );
    TEST_ASSERT_EQUAL_UINT8 ( 4, st[3] );     /* FR_NO_FILE */

    cmd ( 0x20 );       /* výstup: zbývající bajty */
    get ( );
    get ( );
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 6, st[2] );
    cmd ( 0x04 );

    char *net = sd_path ( "unicard/network.cfg" );
    TEST_ASSERT_TRUE ( g_file_set_contents ( net, "IPADDR=10.0.0.2\n", -1, NULL ) );
    g_free ( net );
    cmd ( 0x92 );       /* GETCONFIG: zbytek záznamu 80 B */
    str ( "network" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_DIR, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 80, st[2] );
    get_n ( b, 5 );
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 75, st[2] );
    cmd ( 0x04 );

    sd_zero_file ( "A.TXT", 1 );
    cmd ( 0x41 );       /* READDIR: zbytek položky 23 + 32 */
    str ( "/" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_DIR, st[0] & ST_DIR );
    TEST_ASSERT_EQUAL_UINT8 ( 55, st[2] );
    get_n ( b, 10 );
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 45, st[2] );
    cmd ( 0x04 );       /* STORNO adresář nezavře (ř. 3110): bajt 2 dál zbytek položky */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_DIR, st[0] & ST_DIR );
    TEST_ASSERT_EQUAL_UINT8 ( 45, st[2] );
}


/*
 * P3 a P4 (emu_MZFREPO.c 2feaff1 ř. 1698-1776, 3734, 3749): COPY běží v hlavní
 * smyčce, stav se čte v přerušení bez zamčení: bajt 0 a bajt 2 téhož čtení
 * můžou popisovat jiný okamžik (výsledek už v bajtu 2 po bajtu 0 s bitem 6).
 * Průběh = f_tell(zdroj) * 100 / f_size(zdroj), nejvýš 99, prázdný zdroj 0;
 * f_tell roste po čtení kusu 4 KB, zápis ho nemění. V emulátoru krok po 4 ms:
 * čtení, zápis, čtení, ... (první krok 4 ms po příkazu).
 */
void test_uc3_037_p3p4_copy_progress ( void ) {
    uint8_t st[4];
    sd_zero_file ( "C10.BIN", 10 * 4096 );
    cmd ( 0x9A );
    str ( "C10.BIN" );
    str ( "D10.BIN" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_PROG, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[2] );      /* před prvním čtením */
    advance_frames ( 1 );       /* 20 ms: 5 kroků, 3 čtení = 12288 B */
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 30, st[2] );
    advance_frames ( 1 );       /* 40 ms: 5 čtení */
    sts ( st );
    TEST_ASSERT_EQUAL_UINT8 ( 50, st[2] );
    /* bajt 0 s bitem 6, pak čas běží, bajt 2 ukáže pozdější průběh */
    cmd ( 0x03 );
    TEST_ASSERT_EQUAL_HEX8 ( ST_PROG, unicard_read_byte ( P_CMD ) );
    advance_frames ( 1 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x9A, unicard_read_byte ( P_CMD ) );
    TEST_ASSERT_EQUAL_UINT8 ( 80, unicard_read_byte ( P_CMD ) );
    /* 10 čtení (100 % -> 99), pak zápis posledního kusu a čtení konce = výsledek */
    advance_frames ( 1 );       /* 80 ms: 10 čtení, 10 zápisů; konec v kroku 84 ms */
    cmd ( 0x03 );
    TEST_ASSERT_EQUAL_HEX8 ( ST_PROG, unicard_read_byte ( P_CMD ) );
    advance_frames ( 1 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x9A, unicard_read_byte ( P_CMD ) );
    TEST_ASSERT_EQUAL_UINT8 ( 0, unicard_read_byte ( P_CMD ) );    /* hotovo: výsledek, ne průběh */
    TEST_ASSERT_EQUAL_UINT8 ( 0, unicard_read_byte ( P_CMD ) );    /* FR_OK */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ( ST_PROG | ST_ERR ) );

    /* nejvýš 99: celý zdroj přečtený, zápis posledního kusu ještě čeká */
    sd_zero_file ( "C3.BIN", 3 * 4096 );
    cmd ( 0x9A );
    str ( "C3.BIN" );
    str ( "D3.BIN" );
    advance_frames ( 1 );       /* 3 čtení = celý zdroj, 2 zápisy */
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_PROG, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 99, st[2] );
    advance_frames ( 1 );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ( ST_PROG | ST_ERR ) );

    /* prázdný zdroj: průběh 0, konec při prvním čtení */
    sd_zero_file ( "C0.BIN", 0 );
    cmd ( 0x9A );
    str ( "C0.BIN" );
    str ( "D0.BIN" );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( ST_PROG, st[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, st[2] );
    advance_frames ( 1 );
    sts ( st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ( ST_PROG | ST_ERR ) );
    char *d0 = sd_path ( "D0.BIN" );
    GStatBuf sb;
    TEST_ASSERT_EQUAL_INT ( 0, g_stat ( d0, &sb ) );
    TEST_ASSERT_EQUAL_INT ( 0, (int) sb.st_size );
    g_free ( d0 );
}


/** @brief Všechny záznamy GETCONFIG sekce; vrací počet, záznamy do recs. */
static int getconfig ( const char *sec, uint8_t recs[][80], int max ) {
    uint8_t st[4];
    int n = 0;
    cmd ( 0x92 );
    str ( sec );
    for (;; ) {
        sts ( st );
        if ( !( st[0] & ST_DIR ) ) break;
        uint8_t tmp[80];
        get_n ( tmp, 80 );
        if ( n < max ) memcpy ( recs[n], tmp, 80 );
        n++;
    }
    return n;
}

/** @brief Obsah souboru SD jako řetězec (g_free). */
static char* sd_read ( const char *rel ) {
    char *p = sd_path ( rel ), *c = NULL;
    g_file_get_contents ( p, &c, NULL, NULL );
    g_free ( p );
    return c;
}

/** @brief SETCONFIG sekce, klíč, hodnota; vrací 4 bajty stavu. */
static void setconfig ( const char *sec, const char *key, const char *val, uint8_t st[4] ) {
    cmd ( 0x99 );
    str ( sec );
    str ( key );
    str ( val );
    sts ( st );
}

/*
 * P8 (emu_MZFREPO.c 2feaff1 ř. 2004-2357): klíč v záznamu nejvýš 15 znaků
 * a hodnota 63 (zbytek se useká), řádek končí CR i LF, chybějící soubor =
 * prázdný proud (SETCONFIG ho založí), řádky před první sekcí patří jen
 * u network.cfg do NETWORK, nový řádek SETCONFIG má konec CR LF, když soubor
 * obsahuje CR, a klíč delší než 31 znaků se v souboru nenajde (přidá se znovu).
 */
void test_uc3_037_p8_config ( void ) {
    uint8_t st[4], r[8][80];
    char *ucfg = sd_path ( "unicard/unicard.cfg" );
    char *ncfg = sd_path ( "unicard/network.cfg" );
    g_remove ( ucfg );
    g_remove ( ncfg );
    TEST_ASSERT_EQUAL_INT ( 0, getconfig ( "MZ800", r, 8 ) );     /* chybějící soubor */
    TEST_ASSERT_EQUAL_INT ( 0, getconfig ( "NETWORK", r, 8 ) );

    char v70[71];
    memset ( v70, 'v', 70 );
    v70[70] = 0;
    TEST_ASSERT_TRUE ( g_file_set_contents ( ucfg,
        "PRE=1\r[MZ800]\r\nABCDEFGHIJKLMNOPQRST=x ; komentář\rB = 2\r\n", -1, NULL ) );
    TEST_ASSERT_EQUAL_INT ( 2, getconfig ( "mz800", r, 8 ) );     /* PRE před sekcí ne */
    TEST_ASSERT_EQUAL_STRING ( "ABCDEFGHIJKLMNO", (char*) r[0] );   /* 15 znaků */
    TEST_ASSERT_EQUAL_STRING ( "x", (char*) &r[0][16] );
    TEST_ASSERT_EQUAL_STRING ( "B", (char*) r[1] );
    TEST_ASSERT_EQUAL_STRING ( "2", (char*) &r[1][16] );
    setconfig ( "MZ800", "c", v70, st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
    char *c = sd_read ( "unicard/unicard.cfg" );
    char *want = g_strdup_printf ( "PRE=1\r[MZ800]\r\nABCDEFGHIJKLMNOPQRST=x ; komentář\rB = 2\r\nC=%s\r\n", v70 );
    TEST_ASSERT_EQUAL_STRING ( want, c );       /* celá hodnota v souboru, CR LF */
    g_free ( want );
    g_free ( c );
    TEST_ASSERT_EQUAL_INT ( 3, getconfig ( "MZ800", r, 8 ) );
    TEST_ASSERT_EQUAL_INT ( 63, (int) strlen ( (char*) &r[2][16] ) );    /* záznam 63 znaků */

    /* klíč nad 31 znaků: v souboru se nenajde, SETCONFIG ho přidá podruhé */
    const char *k40 = "K234567890123456789012345678901234567890";
    setconfig ( "MZ800", k40, "1", st );
    setconfig ( "MZ800", k40, "2", st );
    c = sd_read ( "unicard/unicard.cfg" );
    TEST_ASSERT_NOT_NULL ( strstr ( c, "=1\r\n" ) );
    TEST_ASSERT_NOT_NULL ( strstr ( c, "=2\r\n" ) );
    g_free ( c );

    /* network.cfg: řádky před sekcí jsou NETWORK; nový soubor s LF */
    g_remove ( ucfg );
    setconfig ( "MZ700", "Q", "3", st );
    TEST_ASSERT_EQUAL_HEX8 ( 0, st[0] & ST_ERR );
    c = sd_read ( "unicard/unicard.cfg" );
    TEST_ASSERT_EQUAL_STRING ( "[MZ700]\nQ=3\n", c );
    g_free ( c );
    TEST_ASSERT_TRUE ( g_file_set_contents ( ncfg, "TCPPORT=81\n[X]\nTCPADDR=1.2.3.4\n", -1, NULL ) );
    TEST_ASSERT_EQUAL_INT ( 1, getconfig ( "NETWORK", r, 8 ) );
    TEST_ASSERT_EQUAL_STRING ( "TCPPORT", (char*) r[0] );
    setconfig ( "NETWORK", "TCPPORT", "", st );     /* prázdná hodnota klíč smaže */
    c = sd_read ( "unicard/network.cfg" );
    TEST_ASSERT_EQUAL_STRING ( "[X]\nTCPADDR=1.2.3.4\n", c );
    g_free ( c );
    g_free ( ucfg );
    g_free ( ncfg );
}

int main ( int argc, char *argv[] ) {
    mztest_parse_args ( argc, argv );
    mztest_init ( );

    UNITY_BEGIN ( );
    RUN_TEST ( test_uc3_037_identification );
    RUN_TEST ( test_uc3_037_status_and_unknown );
    RUN_TEST ( test_uc3_037_unknown_output_last_slow );
    RUN_TEST ( test_uc3_037_mirrors_and_rkey );
    RUN_TEST ( test_uc3_037_rkey_shell );
    RUN_TEST ( test_uc3_037_file );
    RUN_TEST ( test_uc3_037_readdir );
    RUN_TEST ( test_uc3_037_mount );
    RUN_TEST ( test_uc3_037_getconfig_status );
    RUN_TEST ( test_uc3_037_copy_time );
    RUN_TEST ( test_uc3_037_p1_formats );
    RUN_TEST ( test_uc3_037_p2_status_byte2 );
    RUN_TEST ( test_uc3_037_p3p4_copy_progress );
    RUN_TEST ( test_uc3_037_p8_config );
    RUN_TEST ( test_uc3_037_mz_reset_keeps_repo );
    RUN_TEST ( test_uc3_037_shascii_and_cwd );
    RUN_TEST ( test_uc3_037_readonly );
    RUN_TEST ( test_uc3_037_boot_resets_machine );
    RUN_TEST ( test_uc3_037_gdgsync_reset );
    RUN_TEST ( test_uc3_037_disconnect_flushes_cache );
    RUN_TEST ( test_uc3_037_srom_without_ramdisk );
    RUN_TEST ( test_uc3_037_srom_with_ramdisk );
    RUN_TEST ( test_uc3_037_srom_valid_image_boots );
    RUN_TEST ( test_uc3_037_srom_sd_error );
    RUN_TEST ( test_uc3_037_fdc_empty_drive_a );
    RUN_TEST ( test_uc3_037_fdc_no_lie_without_option );
    RUN_TEST ( test_uc3_037_fdc_hide_available );
    RUN_TEST ( test_uc3_037_romdisk_diag_fdc );
    RUN_TEST ( test_uc3_037_no_romdisk_ports_without_unicard_state );
    RUN_TEST ( test_uc3_037_qd_loader );
    RUN_TEST ( test_uc3_037_boot_srom_off );
    RUN_TEST ( test_uc3_037_runtime_cfg_target );
    RUN_TEST ( test_uc3_037_state_read_roundtrip );
    RUN_TEST ( test_uc3_037_state_dirty_page );
    RUN_TEST ( test_uc3_037_state_dir_and_misc );
    RUN_TEST ( test_uc3_037_units_ramdisk );
    RUN_TEST ( test_uc3_037_units_ramdisk_readonly_and_small );
    RUN_TEST ( test_uc3_037_units_readonly_sd );
    RUN_TEST ( test_uc3_037_units_readonly_sd_runtime );
    RUN_TEST ( test_uc3_037_fdd_owner_follows_controller );
    RUN_TEST ( test_uc3_037_fdd_owner_moves_with_mount );
    RUN_TEST ( test_uc3_037_fdd_user_insert_takes_drive );
    RUN_TEST ( test_uc3_037_fdd_owner_survives_module_state );
    RUN_TEST ( test_uc3_037_mount_refused_unsaved_user_drive );
    RUN_TEST ( test_uc3_037_qd_user_choice_after_card );
    RUN_TEST ( test_uc3_037_qd_loader_restores_user_choice );
    RUN_TEST ( test_uc3_037_fdd_user_inserts_card_path );
    RUN_TEST ( test_uc3_037_fdd_card_inserts_user_path );
    RUN_TEST ( test_uc3_037_fdd_failed_mount_gives_back );
    RUN_TEST ( test_uc3_037_qd_user_choice_survives_srom_switch );
    RUN_TEST ( test_uc3_037_qd_loader_mode_user_holds );
    RUN_TEST ( test_uc3_037_qd_user_disconnect_and_same_image );
    RUN_TEST ( test_uc3_037_fdd_ro_reopen_keeps_discard );
    RUN_TEST ( test_uc3_037_fdd_bad_card_image_gives_back );
    RUN_TEST ( test_uc3_037_fdd_give_back_failure_keeps_ini );
    RUN_TEST ( test_uc3_037_qd_state_sync_empty_drive );
    RUN_TEST ( test_uc3_037_qd_replay_restore_keeps_card_image );
    return UNITY_END ( );
}
