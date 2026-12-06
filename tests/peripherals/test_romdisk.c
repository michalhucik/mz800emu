/**
 * @file test_romdisk.c
 * @brief Jednotkové testy zařízení ROM Disk (romdisk.h, plán R1) přes obsluhu portů MZ-800.
 *
 * Pokrývá: čtení s automatickým posunem, REWIND, zápis bez účinku (ukazatel
 * dál), FFh za koncem souboru, přetečení 16bitového ukazatele, báze 0F8h
 * a 0A8h, kolize s MZ-1R18 na 0F8h až 0FAh (ROM Disk vyhrává, MZ-1R18
 * zůstane na 0E9h až 0EBh), volné porty ve stavu Disconnected, přepnutí
 * volby karty (st_UNICARD.boot_srom) stavem Unicard a soubor delší než 64 KB.
 *
 * Na kódu před plánem R1 (`8e587acbc`) se test nepřeloží (zařízení
 * neexistuje); chování MZ-1R18 typu ROM tam odpovídá jen části testu
 * test_romdisk_wins_over_mz1r18 (port 0F8h četl MZ-1R18).
 */

#include "mztest.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "hw-generic/romdisk/romdisk.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/unicard/unicard.h"
#include "mzarch/mzarch.h"
#include "mzarch/mz800/mz800_iorq.h"


/** @brief Paměť falešného MZ-1R18 (jedna banka). */
static uint8_t s_rd[0x10000];
/** @brief Dočasný adresář s obrazy. */
static char *s_dir;


/**
 * @brief Zapíše soubor obrazu do dočasného adresáře.
 * @param name Jméno souboru.
 * @param data Obsah.
 * @param len Délka.
 * @return Celá cesta (g_free).
 */
static char *write_image ( const char *name, const uint8_t *data, size_t len ) {
    char *path = g_build_filename ( s_dir, name, NULL );
    TEST_ASSERT_TRUE ( g_file_set_contents ( path, (const char*) data, (gssize) len, NULL ) );
    return path;
}


/** @brief IN z portu přes obsluhu portů MZ-800. */
static uint8_t in ( uint16_t port ) {
    return port_read_cb ( NULL, port, NULL );
}


/** @brief OUT na port přes obsluhu portů MZ-800. */
static void out ( uint16_t port, uint8_t v ) {
    port_write_cb ( NULL, port, v, NULL );
}


void setUp ( void ) {
    s_dir = g_dir_make_tmp ( "mztest-romdisk-XXXXXX", NULL );
    TEST_ASSERT_NOT_NULL ( s_dir );
    g_ramdisk.std.user.connected = 0;
    g_ramdisk.std.user.memory = NULL;
    romdisk_set_file ( NULL );
    romdisk_set_base ( ROMDISK_BASE_F8 );
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
}


void tearDown ( void ) {
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    romdisk_set_file ( NULL );
    g_ramdisk.std.user.connected = 0;
    g_ramdisk.std.user.memory = NULL;
    GDir *d = g_dir_open ( s_dir, 0, NULL );
    if ( d ) {
        const char *n;
        while ( ( n = g_dir_read_name ( d ) ) ) {
            char *p = g_build_filename ( s_dir, n, NULL );
            g_remove ( p );
            g_free ( p );
        };
        g_dir_close ( d );
    };
    g_rmdir ( s_dir );
    g_free ( s_dir );
    s_dir = NULL;
}


/* Báze 0F8h: REWIND, čtení s posunem, zápis bez účinku a s posunem, FFh za koncem souboru. */
void test_romdisk_read_rewind_write ( void ) {
    const uint8_t img[5] = { 0xA5, 0x11, 0x22, 0x33, 0x44 };
    char *p = write_image ( "a.rom", img, sizeof ( img ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( p ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, g_romdisk.image_size );

    (void) in ( 0x00F8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, in ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x11, in ( 0x00F9 ) );
    /* @???RD: REWIND, OUT 0A5h na pozici 0, REWIND, čtení - ROM zápis nebere */
    (void) in ( 0x00F8 );
    out ( 0x00FA, 0x5A );
    TEST_ASSERT_EQUAL_UINT16 ( 1, g_romdisk.pointer );
    (void) in ( 0x00F8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, in ( 0x00F9 ) );
    /* zápis posune ukazatel, obsah zůstane */
    out ( 0x00FA, 0x00 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x22, in ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x33, in ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x44, in ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0xFF, in ( 0x00F9 ) );   /* za koncem souboru */
    /* báze 0A8h je ve stavu Connected na 0F8h volná (duch sběrnice) */
    g_mzarch_main.regDBUS_latch = 0x3C;
    TEST_ASSERT_EQUAL_HEX8 ( 0x3C, in ( 0x00A9 ) );
    g_free ( p );
}


/* Báze 0A8h: 0A8h až 0AAh, 0F8h až 0FAh volné. Ukazatel přeteče za 64 KB na 0. */
void test_romdisk_base_a8_and_wrap ( void ) {
    const uint8_t img[3] = { 0xA5, 0x01, 0x02 };
    char *p = write_image ( "b.rom", img, sizeof ( img ) );
    romdisk_set_file ( p );
    romdisk_set_base ( ROMDISK_BASE_A8 );
    romdisk_set_state ( ROMDISK_STATE_CONNECTED );
    (void) in ( 0x00A8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, in ( 0x00A9 ) );
    out ( 0x00AA, 0x99 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x02, in ( 0x00A9 ) );
    TEST_ASSERT_TRUE ( romdisk_port_is_mapped ( 0xAA ) );
    TEST_ASSERT_FALSE ( romdisk_port_is_mapped ( 0xF9 ) );
    g_mzarch_main.regDBUS_latch = 0x77;
    TEST_ASSERT_EQUAL_HEX8 ( 0x77, in ( 0x00F9 ) );   /* bez MZ-1R18 volný port */
    /* přetečení ukazatele */
    g_romdisk.pointer = 0xFFFF;
    TEST_ASSERT_EQUAL_HEX8 ( 0xFF, in ( 0x00A9 ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, in ( 0x00A9 ) );
    g_free ( p );
}


/* Kolize s MZ-1R18: ROM Disk na 0F8h vyhrává, MZ-1R18 zůstane na 0E9h až 0EBh; bez ROM disku 0F8h zase MZ-1R18. */
void test_romdisk_wins_over_mz1r18 ( void ) {
    memset ( s_rd, 0x00, sizeof ( s_rd ) );
    s_rd[0] = 0x42;
    s_rd[1] = 0x43;
    g_ramdisk.std.user.memory = s_rd;
    g_ramdisk.std.user.size = RAMDISK_SIZE_64;
    g_ramdisk.std.user.type = RAMDISK_TYPE_STD;
    g_ramdisk.std.user.connected = 1;
    const uint8_t img[2] = { 0xA5, 0x55 };
    char *p = write_image ( "c.rom", img, sizeof ( img ) );
    romdisk_set_file ( p );

    /* Disconnected: 0F8h a 0F9h čte MZ-1R18 */
    (void) in ( 0x00F8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x42, in ( 0x00F9 ) );

    /* Connected na 0F8h: porty má ROM Disk, MZ-1R18 je nevidí */
    romdisk_set_state ( ROMDISK_STATE_CONNECTED );
    (void) in ( 0x00F8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, in ( 0x00F9 ) );
    out ( 0x00FA, 0xEE );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, s_rd[2] );        /* zápis MZ-1R18 nedostal */
    /* MZ-1R18 na 0E9h až 0EBh dál pracuje */
    out ( 0x00E9, 0x00 );
    out ( 0x00EB, 0x01 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x43, in ( 0x00EA ) );
    out ( 0x00EB, 0x05 );
    out ( 0x00EA, 0x99 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x99, s_rd[5] );

    /* Connected na 0A8h: 0F8h zase MZ-1R18 */
    romdisk_set_base ( ROMDISK_BASE_A8 );
    (void) in ( 0x00F8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x42, in ( 0x00F9 ) );
    g_free ( p );
}


/* Stav Unicard přepne volbu karty (boot_srom), opuštění ji vypne; bez karty jsou porty volné (dál MZ-1R18). */
void test_romdisk_unicard_state_sets_card_option ( void ) {
    unicard_set_boot_srom ( 0 );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_get_boot_srom ( ) );
    g_mzarch_main.regDBUS_latch = 0x5E;
    TEST_ASSERT_EQUAL_HEX8 ( 0x5E, in ( 0x00A9 ) );   /* karta nepřipojená */
    romdisk_set_state ( ROMDISK_STATE_CONNECTED );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_get_boot_srom ( ) );
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_get_boot_srom ( ) );
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_state ( (en_ROMDISK_STATE) 7 ) );
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_base ( 0xB8 ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_UNICARD, romdisk_state_from_name ( "unicard" ) );
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_state_from_name ( "ROM" ) );
    TEST_ASSERT_EQUAL_STRING ( "CONNECTED", romdisk_state_name ( ROMDISK_STATE_CONNECTED ) );
}


/* Soubor delší než 64 KB: jen prvních 64 KB; chybějící soubor: prázdný obraz a chyba. */
void test_romdisk_long_and_missing_file ( void ) {
    const size_t len = ROMDISK_IMAGE_MAX + 16;
    uint8_t *big = g_malloc ( len );
    for ( size_t i = 0; i < len; i++ ) big[i] = (uint8_t) ( i ^ ( i >> 8 ) );
    char *p = write_image ( "big.rom", big, len );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( p ) );
    TEST_ASSERT_EQUAL_UINT32 ( ROMDISK_IMAGE_MAX, g_romdisk.image_size );
    TEST_ASSERT_EQUAL_MEMORY ( big, g_romdisk.image, ROMDISK_IMAGE_MAX );
    g_free ( p );
    g_free ( big );
    char *missing = g_build_filename ( s_dir, "missing.rom", NULL );
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_file ( missing ) );
    TEST_ASSERT_EQUAL_STRING ( missing, g_romdisk.filepath );
    TEST_ASSERT_EQUAL_UINT32 ( 0, g_romdisk.image_size );
    TEST_ASSERT_EQUAL_HEX8 ( 0xFF, g_romdisk.image[0] );
    g_free ( missing );
}


int main ( int argc, char *argv[] ) {
    mztest_parse_args ( argc, argv );
    mztest_init ( );
    UNITY_BEGIN ( );
    RUN_TEST ( test_romdisk_read_rewind_write );
    RUN_TEST ( test_romdisk_base_a8_and_wrap );
    RUN_TEST ( test_romdisk_wins_over_mz1r18 );
    RUN_TEST ( test_romdisk_unicard_state_sets_card_option );
    RUN_TEST ( test_romdisk_long_and_missing_file );
    int result = UNITY_END ( );
    mztest_teardown ( );
    return result;
}
