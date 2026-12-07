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
 * Plán R2: stav Connected jen se souborem, který jde použít (bez souboru,
 * s chybějícím nebo prázdným souborem se odmítne, ztráta souboru Connected
 * odpojí), převod MZF na obraz s hlavičkou SRAM (součty, výplň do dolního
 * bajtu 0A5h, rozpoznání podle přípony a hlavičky), meze MZF z výpisu ROM
 * (`@RDLOAD`, `]GOPGM`; romdisk_image.h) a rozbor obrazu z pohledu IPL.
 * Plán R3: rozbor sleduje pořadí IPL - připojený řadič FDC0, který karta
 * neskryje, má přednost (`fdc_first`, test_romdisk_diagnose_fdc(); stav
 * karty Unicard pokrývá test_unicard_uc3_037.c). Na `25058904e` se test R3
 * nepřeloží (romdisk_image_apply_fdc(), ROMDISK_FDC_* neexistují) a věcně by
 * selhal: romdisk_diagnose() s připojeným FDC0 hlásil ROMDISK_IPL_BOOTS.
 *
 * Etapa 3 předvydávací revize: změna báze obrazu se zavaděčem jako jediná
 * operace (test_romdisk_set_base_atomic(); na `0f17cae85` selže).
 *
 * Na `55f27e9cd` se testy R2 nepřeloží (romdisk_image.h neexistuje);
 * test_romdisk_connected_needs_file by tam selhal i bez nového API
 * (romdisk_set_state() stav Connected bez souboru nastavil).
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
#include "hw-generic/fdc/fdc.h"
#include "mzarch/mzarch.h"
#include "mzarch/mz800/mz800_iorq.h"
#include "cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"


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
    romdisk_set_mzf_loader ( 0 );
    /* rozbor obrazu bez řadiče FDC (plán R3: řadič, který IPL uvidí, má přednost) */
    g_fdc[FDC0].connected = FDC_DISCONNECTED;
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
    const uint8_t img[2] = { 0xA5, 0x00 };
    char *p = write_image ( "u.rom", img, sizeof ( img ) );
    romdisk_set_file ( p );
    g_free ( p );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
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


/**
 * @brief Sestaví soubor MZF (hlavička 128 bajtů a data).
 * @param ftype Typ souboru.
 * @param size Délka dat (FSIZE MZF).
 * @param fstrt Zaváděcí adresa.
 * @param fexec Startovací adresa.
 * @param data Data (NULL = vzor podle indexu).
 * @param out_len Výstup: délka souboru.
 * @return Obsah souboru (g_free).
 */
static uint8_t *make_mzf ( uint8_t ftype, uint16_t size, uint16_t fstrt, uint16_t fexec, const uint8_t *data, size_t *out_len ) {
    const size_t len = ROMDISK_MZF_HEADER_SIZE + size;
    uint8_t *m = g_malloc0 ( len );
    m[0] = ftype;
    memcpy ( &m[1], "TEST", 4 );
    m[5] = 0x0D;
    m[0x12] = size & 0xFF;
    m[0x13] = size >> 8;
    m[0x14] = fstrt & 0xFF;
    m[0x15] = fstrt >> 8;
    m[0x16] = fexec & 0xFF;
    m[0x17] = fexec >> 8;
    for ( uint32_t i = 0; i < size; i++ ) m[ROMDISK_MZF_HEADER_SIZE + i] = data ? data[i] : (uint8_t) ( i * 7 + 3 );
    *out_len = len;
    return m;
}


/** @brief Počet jedničkových bitů v bloku (nezávisle na romdisk_image_bitsum16()). */
static uint32_t popcount_block ( const uint8_t *d, uint32_t n ) {
    uint32_t c = 0;
    for ( uint32_t i = 0; i < n; i++ ) c += (uint32_t) __builtin_popcount ( d[i] );
    return c;
}


/* Connected jen se souborem: bez souboru, s chybějícím a s prázdným souborem odmítnuto; ztráta souboru odpojí. */
void test_romdisk_connected_needs_file ( void ) {
    TEST_ASSERT_EQUAL_INT ( -2, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_DISCONNECTED, g_romdisk.state );
    char *missing = g_build_filename ( s_dir, "missing.rom", NULL );
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_file ( missing ) );
    TEST_ASSERT_EQUAL_INT ( -2, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_DISCONNECTED, g_romdisk.state );
    char *empty = write_image ( "empty.rom", (const uint8_t*) "", 0 );
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_file ( empty ) );
    TEST_ASSERT_EQUAL_INT ( -2, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    /* stav Unicard se odmítnutým Connected nezmění */
    romdisk_set_state ( ROMDISK_STATE_UNICARD );
    TEST_ASSERT_EQUAL_INT ( -2, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_UNICARD, g_romdisk.state );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_get_boot_srom ( ) );
    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    /* se souborem jde; soubor, který nejde použít, Connected odpojí */
    const uint8_t img[2] = { 0xA5, 0x01 };
    char *ok = write_image ( "ok.rom", img, sizeof ( img ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( ok ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_file ( missing ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_DISCONNECTED, g_romdisk.state );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( ok ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( NULL ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_DISCONNECTED, g_romdisk.state );
    /* soubor zmizel za stavu Connected: nové Connected ho odpojí */
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( ok ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    g_remove ( ok );
    TEST_ASSERT_EQUAL_INT ( -2, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_DISCONNECTED, g_romdisk.state );
    g_free ( missing );
    g_free ( empty );
    g_free ( ok );
}


/* MZF -> obraz: hlavička SRAM, součty jako @RDCRC a JE729, výplň 00h do dolního bajtu 0A5h, porty čtou obraz. */
void test_romdisk_mzf_image ( void ) {
    size_t len = 0;
    uint8_t *m = make_mzf ( 0x01, 7, 0x2000, 0x2003, NULL, &len );
    char *p = write_image ( "prog.MZF", m, len );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( p ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    TEST_ASSERT_EQUAL_UINT32 ( 9 + 0xA5, g_romdisk.image_size );
    const uint8_t *im = g_romdisk.image;
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, im[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, im[1] );
    TEST_ASSERT_EQUAL_HEX16 ( 0x2000, im[2] | ( im[3] << 8 ) );
    TEST_ASSERT_EQUAL_HEX16 ( 0x2003, im[4] | ( im[5] << 8 ) );
    TEST_ASSERT_EQUAL_MEMORY ( &m[128], &im[9], 7 );
    for ( unsigned i = 7; i < 0xA5; i++ ) TEST_ASSERT_EQUAL_HEX8 ( 0x00, im[9 + i] );
    TEST_ASSERT_EQUAL_HEX8 ( 0xFF, im[9 + 0xA5] );
    TEST_ASSERT_EQUAL_UINT16 ( popcount_block ( &im[9], 0xA5 ), im[6] | ( im[7] << 8 ) );
    TEST_ASSERT_EQUAL_UINT8 ( popcount_block ( im, 8 ), im[8] );
    TEST_ASSERT_TRUE ( g_romdisk.mzf.valid );
    TEST_ASSERT_EQUAL_STRING ( "TEST", g_romdisk.mzf.name );
    TEST_ASSERT_EQUAL_UINT16 ( 7, g_romdisk.mzf.size );
    TEST_ASSERT_EQUAL_UINT16 ( 0xA5 - 7, g_romdisk.mzf.padding );
    st_ROMDISK_DIAG d;
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BOOTS, d.ipl );
    /* porty: @???RD najde 0A5h */
    (void) in ( 0x00F8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, in ( 0x00F9 ) );
    /* soubor na disku se nezměnil */
    gchar *back = NULL;
    gsize back_len = 0;
    TEST_ASSERT_TRUE ( g_file_get_contents ( p, &back, &back_len, NULL ) );
    TEST_ASSERT_EQUAL_UINT32 ( len, back_len );
    TEST_ASSERT_EQUAL_MEMORY ( m, back, len );
    g_free ( back );
    g_free ( p );
    g_free ( m );

    /* délky 0A5h (bez výplně), 0A6h (výplň 0FFh) a 0FFFFh bitů přes 16 bitů součtu */
    static uint8_t image[0x10000];
    uint32_t sz = 0;
    st_ROMDISK_MZF_INFO inf;
    m = make_mzf ( 0x01, 0xA5, 0x1200, 0x1200, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf ( m, (uint32_t) len, image, &sz, &inf ) );
    TEST_ASSERT_EQUAL_UINT16 ( 0, inf.padding );
    TEST_ASSERT_EQUAL_UINT32 ( 9 + 0xA5, sz );
    g_free ( m );
    m = make_mzf ( 0x01, 0xA6, 0x1200, 0x1200, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf ( m, (uint32_t) len, image, &sz, &inf ) );
    TEST_ASSERT_EQUAL_UINT16 ( 0xFF, inf.padding );
    TEST_ASSERT_EQUAL_UINT16 ( 0x1A5, inf.fsize );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, image[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x01, image[1] );
    g_free ( m );
    uint8_t *ff = g_malloc ( 0x80A5 );
    memset ( ff, 0xFF, 0x80A5 );
    m = make_mzf ( 0x01, 0x80A5, 0x1200, 0x1200, ff, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf ( m, (uint32_t) len, image, &sz, &inf ) );
    TEST_ASSERT_EQUAL_HEX16 ( (uint16_t) ( 0x80A5u * 8u ), image[6] | ( image[7] << 8 ) );
    g_free ( m );
    g_free ( ff );
}


/* Meze MZF z výpisu ROM (@RDLOAD, ]GOPGM) a chybné MZF; typ jiný než 01h se převede. */
void test_romdisk_mzf_limits ( void ) {
    static uint8_t image[0x10000];
    uint32_t sz = 1;
    size_t len = 0;
    uint8_t *m;
    struct {
        uint16_t size, fstrt, fexec;
        en_ROMDISK_MZF expect;
    } cases[] = {
        { 0x80A5, 0x1200, 0x1200, ROMDISK_MZF_OK },         /* nejdelší: horní bajt FSIZE 80h */
        { 0x80A6, 0x1200, 0x1200, ROMDISK_MZF_ERR_TOO_LONG }, /* zarovná se na 81A5h */
        { 0x0010, 0x0FFF, 0x1000, ROMDISK_MZF_ERR_FSTRT },  /* do dolní ROM */
        { 0x0010, 0x0000, 0x1200, ROMDISK_MZF_ERR_FSTRT },  /* FSTRT 0, ale FEXEC ne: ]GOPGM RAM nenamapuje */
        { 0x0010, 0x0000, 0x0000, ROMDISK_MZF_OK },         /* ]GOPGM: OUT 0E0h */
        { 0x0010, 0x1000, 0x1000, ROMDISK_MZF_OK },
        { 0x005B, 0xCF00, 0xCF00, ROMDISK_MZF_OK },         /* CF00h + 0A5h = 0CFA5h */
        { 0x0100, 0xCF00, 0xCF00, ROMDISK_MZF_ERR_END },    /* CF00h + 1A5h nad 0D000h */
        { 0x0001, 0xFF80, 0xFF80, ROMDISK_MZF_ERR_END },    /* přes 0FFFFh */
        { 0x0000, 0x2000, 0x2000, ROMDISK_MZF_ERR_EMPTY },
    };
    for ( unsigned i = 0; i < sizeof ( cases ) / sizeof ( cases[0] ); i++ ) {
        m = make_mzf ( 0x01, cases[i].size, cases[i].fstrt, cases[i].fexec, NULL, &len );
        image[0] = 0x5A;
        en_ROMDISK_MZF r = romdisk_image_from_mzf ( m, (uint32_t) len, image, &sz, NULL );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( cases[i].expect, r, romdisk_image_mzf_error_string ( r ) );
        if ( r != ROMDISK_MZF_OK ) {
            TEST_ASSERT_EQUAL_UINT32 ( 0, sz );
            TEST_ASSERT_EQUAL_HEX8 ( 0x5A, image[0] );     /* obraz beze změny */
        };
        g_free ( m );
    };
    /* kratší data a chybějící ukončení jména */
    m = make_mzf ( 0x01, 0x20, 0x2000, 0x2000, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_ERR_SHORT, romdisk_image_from_mzf ( m, (uint32_t) len - 1, image, &sz, NULL ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_ERR_HEADER, romdisk_image_from_mzf ( m, 100, image, &sz, NULL ) );
    memset ( &m[1], 'A', 17 );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_ERR_HEADER, romdisk_image_from_mzf ( m, (uint32_t) len, image, &sz, NULL ) );
    /* .mzf s neplatnou hlavičkou: chyba, obraz prázdný; Connected nejde */
    char *bad = write_image ( "bad.mzf", m, len );
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_file ( bad ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, g_romdisk.image_size );
    TEST_ASSERT_EQUAL_INT ( -2, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    g_free ( bad );
    g_free ( m );
    /* příliš dlouhé MZF přes romdisk_set_file(): odmítnuto */
    m = make_mzf ( 0x01, 0x9000, 0x1200, 0x1200, NULL, &len );
    char *big = write_image ( "big.mzf", m, len );
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_file ( big ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, g_romdisk.image_size );
    g_free ( big );
    g_free ( m );
    /* typ 02h: převede se (IPL ho spustí jako strojový kód), typ se pamatuje */
    m = make_mzf ( 0x02, 0x10, 0x2000, 0x2000, NULL, &len );
    char *btx = write_image ( "basic.mzf", m, len );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( btx ) );
    TEST_ASSERT_TRUE ( g_romdisk.mzf.valid );
    TEST_ASSERT_EQUAL_HEX8 ( 0x02, g_romdisk.mzf.ftype );
    g_free ( btx );
    g_free ( m );
}


/* Rozpoznání MZF: přípona (i velká písmena, .mzt, .m12), jinak hlavička s přesnou délkou a bajt 0 jiný než 0A5h. */
void test_romdisk_mzf_detect ( void ) {
    size_t len = 0;
    uint8_t *m = make_mzf ( 0x01, 0x10, 0x2000, 0x2000, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( 1, romdisk_image_is_mzf ( m, (uint32_t) len, (uint32_t) len, "c:/x/PROG.Mzf" ) );
    TEST_ASSERT_EQUAL_INT ( 1, romdisk_image_is_mzf ( m, (uint32_t) len, (uint32_t) len, "a.mzt" ) );
    TEST_ASSERT_EQUAL_INT ( 1, romdisk_image_is_mzf ( m, (uint32_t) len, (uint32_t) len, "a.M12" ) );
    TEST_ASSERT_EQUAL_INT ( 1, romdisk_image_is_mzf ( m, (uint32_t) len, (uint32_t) len, "a.bin" ) );
    /* délka jiná než 128 + FSIZE: podle obsahu ne, rozhoduje jen přípona (jen ta za poslední tečkou) */
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_image_is_mzf ( m, (uint32_t) len, (uint32_t) len + 1, "a.bin" ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_image_is_mzf ( m, (uint32_t) len, (uint32_t) len + 1, "a.mzf.bin" ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_image_is_mzf ( m, (uint32_t) len, (uint32_t) len + 1, "dir.mzf/image" ) );
    m[0] = 0xA5;
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_image_is_mzf ( m, (uint32_t) len, (uint32_t) len, "a.rom" ) );
    m[0] = 0x01;
    m[5] = 'X';
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_image_is_mzf ( m, (uint32_t) len, (uint32_t) len, "a.rom" ) );
    m[5] = 0x0D;
    /* MZF s příponou .rom se převede, obraz s 0A5h na začátku zůstane, jak je */
    char *p = write_image ( "mzf.rom", m, len );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( p ) );
    TEST_ASSERT_TRUE ( g_romdisk.mzf.valid );
    g_free ( p );
    const uint8_t raw[4] = { 0xA5, 0x00, 0x00, 0x12 };
    p = write_image ( "raw.rom", raw, sizeof ( raw ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( p ) );
    TEST_ASSERT_FALSE ( g_romdisk.mzf.valid );
    TEST_ASSERT_EQUAL_UINT32 ( 4, g_romdisk.image_size );
    g_free ( p );
    g_free ( m );
}


/* Rozbor obrazu z pohledu IPL: první nesplněný krok rozhoduje. */
void test_romdisk_diagnose ( void ) {
    static uint8_t image[0x10000];
    st_ROMDISK_DIAG d;
    size_t len = 0;
    uint32_t sz = 0;
    uint8_t *m = make_mzf ( 0x01, 0x30, 0x2000, 0x2000, NULL, &len );
    memset ( image, 0xFF, sizeof ( image ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf ( m, (uint32_t) len, image, &sz, NULL ) );
    g_free ( m );
    romdisk_image_diagnose ( image, sz, sizeof ( image ), 0xF8, &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BOOTS, d.ipl );
    TEST_ASSERT_EQUAL_HEX16 ( 0x00A5, d.fsize );
    TEST_ASSERT_EQUAL_HEX16 ( 0x2000, d.fstrt );
    romdisk_image_diagnose ( image, 0, sizeof ( image ), 0xF8, &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_NO_IMAGE, d.ipl );
    romdisk_image_diagnose ( image, sz, sizeof ( image ), 0xA8, &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BASE_A8, d.ipl );
    image[9 + 0x40] ^= 0x01;                       /* bajt výplně */
    romdisk_image_diagnose ( image, sz, sizeof ( image ), 0xF8, &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_DATA_SUM, d.ipl );
    image[9 + 0x40] ^= 0x01;
    image[8] ^= 0x01;
    romdisk_image_diagnose ( image, sz, sizeof ( image ), 0xF8, &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_HEADER_SUM, d.ipl );
    image[8] ^= 0x01;
    /* horní bajt FSIZE 81h se sedícím součtem hlavičky */
    image[1] = 0x81;
    image[8] = (uint8_t) romdisk_image_bitsum16 ( image, 8 );
    romdisk_image_diagnose ( image, sz, sizeof ( image ), 0xF8, &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_TOO_LONG, d.ipl );
    image[0] = 0xA4;
    romdisk_image_diagnose ( image, sz, sizeof ( image ), 0xF8, &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BYTE0, d.ipl );
    TEST_ASSERT_EQUAL_STRING ( "byte0", romdisk_image_ipl_name ( d.ipl ) );
}


/* Pořadí IPL (plán R3): @???FD před IPLRD - řadič, který IPL uvidí, rozhodne dřív než obraz. */
void test_romdisk_diagnose_fdc ( void ) {
    /* čistá funkce: seen a unknown = fdc_first, rozbor obrazu zůstane v image_ipl */
    static const struct {
        en_ROMDISK_FDC fdc;
        en_ROMDISK_IPL expect;
        const char *name;
    } cases[] = {
        { ROMDISK_FDC_NONE, ROMDISK_IPL_BOOTS, "none" },
        { ROMDISK_FDC_HIDDEN, ROMDISK_IPL_BOOTS, "hidden" },
        { ROMDISK_FDC_SEEN, ROMDISK_IPL_FDC_FIRST, "seen" },
        { ROMDISK_FDC_UNKNOWN, ROMDISK_IPL_FDC_FIRST, "unknown" },
    };
    static uint8_t image[0x10000];
    size_t len = 0;
    uint32_t sz = 0;
    uint8_t *m = make_mzf ( 0x01, 0x30, 0x2000, 0x2000, NULL, &len );
    memset ( image, 0xFF, sizeof ( image ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf ( m, (uint32_t) len, image, &sz, NULL ) );
    st_ROMDISK_DIAG d;
    for ( unsigned i = 0; i < sizeof ( cases ) / sizeof ( cases[0] ); i++ ) {
        romdisk_image_diagnose ( image, sz, sizeof ( image ), 0xF8, &d );
        TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_NONE, d.fdc );
        TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BOOTS, d.image_ipl );
        romdisk_image_apply_fdc ( &d, cases[i].fdc );
        TEST_ASSERT_EQUAL_INT ( cases[i].expect, d.ipl );
        TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BOOTS, d.image_ipl );
        TEST_ASSERT_EQUAL_INT ( cases[i].fdc, d.fdc );
        TEST_ASSERT_EQUAL_STRING ( cases[i].name, romdisk_image_fdc_name ( d.fdc ) );
    };
    TEST_ASSERT_EQUAL_STRING ( "fdc_first", romdisk_image_ipl_name ( ROMDISK_IPL_FDC_FIRST ) );
    /* chyba obrazu zůstane v image_ipl i za řadičem */
    romdisk_image_diagnose ( image, sz, sizeof ( image ), 0xA8, &d );
    romdisk_image_apply_fdc ( &d, ROMDISK_FDC_SEEN );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_FDC_FIRST, d.ipl );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BASE_A8, d.image_ipl );

    /* romdisk_diagnose() nad stavem emulátoru: FDC0 připojený bez karty = IPL zkusí disketu */
    char *p = write_image ( "prog.mzf", m, len );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( p ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    const unsigned saved_connected = g_fdc[FDC0].connected;
    const unsigned saved_mounted = g_fdc[FDC0].drive[0].mounted;
    const en_UNICARD_CONNECTION saved_card = g_unicard.connected;
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );      /* karta zvlášť: test_unicard_uc3_037.c */
    g_fdc[FDC0].connected = FDC_DISCONNECTED;
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_NONE, d.fdc );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BOOTS, d.ipl );
    g_fdc[FDC0].connected = FDC_CONNECTED;
    for ( unsigned mounted = 0; mounted < 2; mounted++ ) {
        /* s disketou v A i bez ní: k ROM disku IPL nedojde */
        g_fdc[FDC0].drive[0].mounted = mounted;
        romdisk_diagnose ( &d );
        TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_SEEN, d.fdc );
        TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_FDC_FIRST, d.ipl );
        TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BOOTS, d.image_ipl );
    };
    /* volba karty bez připojené karty nic neskryje */
    unicard_set_fdc_hide_empty ( 1 );
    g_fdc[FDC0].drive[0].mounted = 0;
    romdisk_diagnose ( &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_FDC_SEEN, d.fdc );
    unicard_set_fdc_hide_empty ( 0 );
    g_fdc[FDC0].drive[0].mounted = saved_mounted;
    g_fdc[FDC0].connected = saved_connected;
    unicard_set_connected ( saved_card );
    g_free ( p );
    g_free ( m );
}


/**
 * @brief Ověří obraz se zavaděčem (plán R4): hlavička SRAM zavaděče, kód, port, hlavička a tělo MZF.
 * @param im Obraz.
 * @param size Délka obrazu.
 * @param m Soubor MZF.
 * @param mlen Délka souboru MZF.
 * @param addr Očekávané místo zavaděče.
 * @param port Očekávaný datový port (báze + 1).
 */
static void check_loader_image ( const uint8_t *im, uint32_t size, const uint8_t *m, size_t mlen, uint16_t addr, uint8_t port ) {
    TEST_ASSERT_EQUAL_UINT32 ( ROMDISK_LOADER_MZF_OFS + mlen, size );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, im[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, im[1] );
    TEST_ASSERT_EQUAL_UINT16 ( addr, (uint16_t) ( im[2] | ( im[3] << 8 ) ) );
    TEST_ASSERT_EQUAL_UINT16 ( addr, (uint16_t) ( im[4] | ( im[5] << 8 ) ) );
    TEST_ASSERT_EQUAL_UINT16 ( (uint16_t) popcount_block ( &im[9], 0xA5 ), (uint16_t) ( im[6] | ( im[7] << 8 ) ) );
    TEST_ASSERT_EQUAL_HEX8 ( (uint8_t) popcount_block ( im, 8 ), im[8] );
    /* kód: DI, LD C,port ... LD C,port ... JP (IX) a výplň 00h */
    TEST_ASSERT_EQUAL_HEX8 ( 0xF3, im[9] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x0E, im[9 + ROMDISK_LOADER_PORT_OFS1 - 1] );
    TEST_ASSERT_EQUAL_HEX8 ( port, im[9 + ROMDISK_LOADER_PORT_OFS1] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x0E, im[9 + ROMDISK_LOADER_PORT_OFS2 - 1] );
    TEST_ASSERT_EQUAL_HEX8 ( port, im[9 + ROMDISK_LOADER_PORT_OFS2] );
    TEST_ASSERT_EQUAL_HEX8 ( 0xDD, im[9 + ROMDISK_LOADER_CODE_SIZE - 2] );
    TEST_ASSERT_EQUAL_HEX8 ( 0xE9, im[9 + ROMDISK_LOADER_CODE_SIZE - 1] );
    for ( uint32_t i = ROMDISK_LOADER_CODE_SIZE; i < 0xA5; i++ ) TEST_ASSERT_EQUAL_HEX8 ( 0x00, im[9 + i] );
    /* za zavaděčem celé MZF beze změny (hlavička 128 B a tělo) */
    TEST_ASSERT_EQUAL_MEMORY ( m, &im[ROMDISK_LOADER_MZF_OFS], mlen );
}


/* Plán R4: převod MZF se zavaděčem - stavba obrazu, místo zavaděče, port podle báze, meze. */
void test_romdisk_mzf_loader_image ( void ) {
    static uint8_t img[0x10000];
    uint32_t size = 0;
    st_ROMDISK_MZF_INFO info;
    size_t len = 0;
    /* běžné MZF: zavaděč na 1200h */
    uint8_t *m = make_mzf ( 0x01, 0x100, 0x2000, 0x2003, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    check_loader_image ( img, size, m, len, 0x1200, 0xF9 );
    TEST_ASSERT_TRUE ( info.valid );
    TEST_ASSERT_TRUE ( info.loader );
    TEST_ASSERT_EQUAL_UINT16 ( 0x1200, info.loader_addr );
    TEST_ASSERT_EQUAL_UINT16 ( 0xA5, info.fsize );
    TEST_ASSERT_EQUAL_UINT16 ( 0, info.padding );
    TEST_ASSERT_EQUAL_UINT16 ( 0x2000, info.fstrt );
    TEST_ASSERT_EQUAL_UINT16 ( 0x2003, info.fexec );
    /* báze 0A8h: zavaděč čte z 0A9h */
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xA8, img, &size, &info ) );
    check_loader_image ( img, size, m, len, 0x1200, 0xA9 );
    /* hlavička SRAM zavaděče: rozbor IPL "boots" */
    st_ROMDISK_DIAG d;
    romdisk_image_diagnose ( img, size, sizeof ( img ), 0xF8, &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BOOTS, d.ipl );
    g_free ( m );
    /* tělo přes 1200h až 12A4h: zavaděč pod 0D000h; konec těla přesně 0D000h jde */
    m = make_mzf ( 0x01, 0x1000, 0x1100, 0x1100, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    check_loader_image ( img, size, m, len, 0xCF5B, 0xF9 );
    g_free ( m );
    m = make_mzf ( 0x01, 0x100, 0x12A5, 0x12A5, NULL, &len );
    /* tělo začíná hned za zavaděčem na 1200h: zavaděč zůstane na 1200h */
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    TEST_ASSERT_EQUAL_UINT16 ( 0x1200, info.loader_addr );
    g_free ( m );
    /* tělo končí přesně na 0CF5Bh a začíná na 12A4h: zavaděč na 1200h nejde, pod 0D000h ano */
    m = make_mzf ( 0x01, 0xCF5B - 0x12A4, 0x12A4, 0x12A4, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    TEST_ASSERT_EQUAL_UINT16 ( 0xCF5B, info.loader_addr );
    g_free ( m );
    /* tělo přes obě místa: odmítnuto */
    m = make_mzf ( 0x01, 0xCF5C - 0x12A4, 0x12A4, 0x12A4, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_ERR_LOADER_PLACE, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, size );
    TEST_ASSERT_FALSE ( info.valid );
    g_free ( m );
    /* delší než 80A5h: se zavaděčem jde, bez něj odmítnuto s nabídkou volby */
    m = make_mzf ( 0x01, 0x9000, 0x2000, 0x2000, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    check_loader_image ( img, size, m, len, 0x1200, 0xF9 );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_ERR_TOO_LONG, romdisk_image_from_mzf ( m, (uint32_t) len, img, &size, &info ) );
    TEST_ASSERT_NOT_NULL ( strstr ( romdisk_image_mzf_error_string ( ROMDISK_MZF_ERR_TOO_LONG ), "Boot MZF as from tape" ) );
    g_free ( m );
    /* meze těla: konec nad 0D000h, FSTRT pod 1000h; FSTRT = FEXEC = 0 jde */
    m = make_mzf ( 0x01, 0x0101, 0xCF00, 0xCF00, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_ERR_END, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    g_free ( m );
    m = make_mzf ( 0x01, 0x10, 0x0800, 0x0800, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_ERR_FSTRT, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    g_free ( m );
    m = make_mzf ( 0x01, 0x10, 0x0000, 0x0000, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    TEST_ASSERT_EQUAL_UINT16 ( 0x1200, info.loader_addr );
    g_free ( m );
    m = make_mzf ( 0x01, 0, 0x2000, 0x2000, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_ERR_EMPTY, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    g_free ( m );
    /* největší tělo: 0D000h - 1000h bez místa zavaděče nejde, 1000h až 0CF5Bh ano a obraz se vejde do 64 KB */
    m = make_mzf ( 0x01, 0xCF5B - 0x1000, 0x1000, 0x1000, NULL, &len );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_MZF_OK, romdisk_image_from_mzf_loader ( m, (uint32_t) len, 0xF8, img, &size, &info ) );
    TEST_ASSERT_TRUE ( size <= ROMDISK_IMAGE_MAX );
    g_free ( m );
}


/* Plán R4: volba mzf_loader (výchozí vypnutá), nové sestavení obrazu při změně volby a báze, snapshot. */
void test_romdisk_mzf_loader_option ( void ) {
    TEST_ASSERT_EQUAL_INT ( 0, g_romdisk.mzf_loader );
    size_t len = 0;
    uint8_t *m = make_mzf ( 0x01, 0x9000, 0x2000, 0x2000, NULL, &len );
    char *p = write_image ( "long.mzf", m, len );
    /* bez volby odmítnuto (R2) */
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_file ( p ) );
    TEST_ASSERT_EQUAL_INT ( -2, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    /* s volbou se obraz sestaví ze zvoleného souboru */
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_mzf_loader ( 1 ) );
    TEST_ASSERT_TRUE ( g_romdisk.mzf.valid );
    TEST_ASSERT_TRUE ( g_romdisk.mzf.loader );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    check_loader_image ( g_romdisk.image, g_romdisk.image_size, m, len, 0x1200, 0xF9 );
    /* porty čtou obraz: hlavička SRAM zavaděče */
    in ( 0xF8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, in ( 0xF9 ) );
    /* změna báze obraz se zavaděčem znovu sestaví */
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_base ( ROMDISK_BASE_A8 ) );
    check_loader_image ( g_romdisk.image, g_romdisk.image_size, m, len, 0x1200, 0xA9 );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_base ( ROMDISK_BASE_F8 ) );
    /* snapshot bez volby (-1) nic nemění; s volbou 0 se obraz sestaví bez zavaděče (MZF nejde -> prázdný) */
    romdisk_snapshot_apply ( ROMDISK_STATE_CONNECTED, ROMDISK_BASE_F8, 5, -1 );
    TEST_ASSERT_TRUE ( g_romdisk.mzf.loader );
    TEST_ASSERT_EQUAL_UINT16 ( 5, g_romdisk.pointer );
    romdisk_snapshot_apply ( ROMDISK_STATE_CONNECTED, ROMDISK_BASE_F8, 7, 0 );
    TEST_ASSERT_EQUAL_INT ( 0, g_romdisk.mzf_loader );
    TEST_ASSERT_FALSE ( g_romdisk.mzf.valid );
    TEST_ASSERT_EQUAL_UINT32 ( 0, g_romdisk.image_size );
    TEST_ASSERT_EQUAL_UINT16 ( 7, g_romdisk.pointer );
    romdisk_snapshot_apply ( ROMDISK_STATE_CONNECTED, ROMDISK_BASE_F8, 0, 1 );
    TEST_ASSERT_TRUE ( g_romdisk.mzf.loader );
    /* vypnutí volby: MZF delší než 80A5h nejde, Connected se odpojí */
    TEST_ASSERT_EQUAL_INT ( -1, romdisk_set_mzf_loader ( 0 ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_DISCONNECTED, g_romdisk.state );
    g_free ( p );
    g_free ( m );
    /* krátké MZF bez volby: převod R2 (výplň, žádný zavaděč) */
    m = make_mzf ( 0x01, 7, 0x2000, 0x2003, NULL, &len );
    p = write_image ( "short.mzf", m, len );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( p ) );
    TEST_ASSERT_FALSE ( g_romdisk.mzf.loader );
    TEST_ASSERT_EQUAL_UINT32 ( 9 + 0xA5, g_romdisk.image_size );
    TEST_ASSERT_EQUAL_UINT16 ( 0x2000, (uint16_t) ( g_romdisk.image[2] | ( g_romdisk.image[3] << 8 ) ) );
    g_free ( p );
    g_free ( m );
}


/**
 * @brief Uschovaný stav ROM disku pro porovnání před pokusem a po něm.
 *
 * `image` je kopie celého obrazu (ROMDISK_IMAGE_MAX bajtů, g_free).
 */
typedef struct st_RD_SNAP {
    uint8_t *image;             /**< Kopie obrazu. */
    uint32_t image_size;        /**< Délka obrazu. */
    st_ROMDISK_MZF_INFO mzf;    /**< Údaje MZF. */
    unsigned base;              /**< Báze. */
    uint16_t pointer;           /**< Ukazatel. */
    en_ROMDISK_STATE state;     /**< Stav. */
    int mzf_loader;             /**< Volba zavaděče. */
    char *filepath;             /**< Cesta (g_free). */
} st_RD_SNAP;


/** @brief Uschová stav ROM disku. */
static void rd_snap_take ( st_RD_SNAP *s ) {
    s->image = g_memdup2 ( g_romdisk.image, ROMDISK_IMAGE_MAX );
    s->image_size = g_romdisk.image_size;
    s->mzf = g_romdisk.mzf;
    s->base = g_romdisk.base;
    s->pointer = g_romdisk.pointer;
    s->state = g_romdisk.state;
    s->mzf_loader = g_romdisk.mzf_loader;
    s->filepath = g_strdup ( g_romdisk.filepath );
}


/** @brief Ověří, že stav ROM disku odpovídá uschovanému, a uschovaný stav uvolní. */
static void rd_snap_check_free ( st_RD_SNAP *s ) {
    TEST_ASSERT_EQUAL_MEMORY ( s->image, g_romdisk.image, ROMDISK_IMAGE_MAX );
    TEST_ASSERT_EQUAL_UINT32 ( s->image_size, g_romdisk.image_size );
    TEST_ASSERT_EQUAL_MEMORY ( &s->mzf, &g_romdisk.mzf, sizeof ( s->mzf ) );
    TEST_ASSERT_EQUAL_UINT ( s->base, g_romdisk.base );
    TEST_ASSERT_EQUAL_UINT16 ( s->pointer, g_romdisk.pointer );
    TEST_ASSERT_EQUAL_INT ( s->state, g_romdisk.state );
    TEST_ASSERT_EQUAL_INT ( s->mzf_loader, g_romdisk.mzf_loader );
    TEST_ASSERT_EQUAL_STRING ( s->filepath, g_romdisk.filepath );
    g_free ( s->image );
    g_free ( s->filepath );
    s->image = NULL;
    s->filepath = NULL;
}


/*
 * Etapa 3 (změna báze jako jediná operace): obraz se zavaděčem na 0F8h,
 * zdroj přejmenovaný -> změna na 0A8h selže a nic nezmění (obsah, délka,
 * MZF, ukazatel, báze, stav, mapování portů); po vrácení souboru uspěje
 * a zavaděč čte z 0A9h; neplatné MZF odmítnuto beze změny; surový obraz
 * jen přemapuje porty bez čtení souboru a bez posunu ukazatele; stejná
 * báze obraz ani ukazatel nemění (INI viz test_romdisk_set_base_ini_and_states()).
 *
 * Na `0f17cae85` selže hned první kontrola: romdisk_set_base() vrátí 0
 * a obraz zůstane prázdný (image_size 0).
 */
void test_romdisk_set_base_atomic ( void ) {
    size_t len = 0;
    uint8_t *m = make_mzf ( 0x01, 0x1234, 0x2000, 0x2003, NULL, &len );
    char *p = write_image ( "prog.mzf", m, len );
    char *moved = g_build_filename ( s_dir, "prog.away", NULL );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_mzf_loader ( 1 ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( p ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    check_loader_image ( g_romdisk.image, g_romdisk.image_size, m, len, 0x1200, 0xF9 );
    /* několik bajtů přečíst: ukazatel 4 */
    (void) in ( 0x00F8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, in ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, in ( 0x00F9 ) );
    (void) in ( 0x00F9 );
    (void) in ( 0x00F9 );
    TEST_ASSERT_EQUAL_UINT16 ( 4, g_romdisk.pointer );

    /* zdroj pryč: změna báze se odmítne a nic nezmění */
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( p, moved ) );
    st_RD_SNAP s;
    rd_snap_take ( &s );
    TEST_ASSERT_NOT_EQUAL ( 0, romdisk_set_base ( ROMDISK_BASE_A8 ) );
    rd_snap_check_free ( &s );
    TEST_ASSERT_TRUE ( romdisk_port_is_mapped ( 0xF9 ) );
    TEST_ASSERT_FALSE ( romdisk_port_is_mapped ( 0xA9 ) );
    /* čtení pokračuje z téže pozice na původních portech */
    TEST_ASSERT_EQUAL_HEX8 ( g_romdisk.image[4], in ( 0x00F9 ) );
    TEST_ASSERT_EQUAL_UINT16 ( 5, g_romdisk.pointer );

    /* neplatné MZF na místě zdroje (FSIZE 0): odmítnuto, beze změny */
    size_t elen = 0;
    uint8_t *bad = make_mzf ( 0x01, 0, 0x2000, 0x2000, NULL, &elen );
    char *badp = write_image ( "prog.mzf", bad, elen );
    rd_snap_take ( &s );
    TEST_ASSERT_NOT_EQUAL ( 0, romdisk_set_base ( ROMDISK_BASE_A8 ) );
    rd_snap_check_free ( &s );
    TEST_ASSERT_EQUAL_INT ( 0, g_remove ( badp ) );

    /* zdroj zpět: změna uspěje, obraz pro 0A9h, ukazatel 0, porty 0A8h */
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( moved, p ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_base ( ROMDISK_BASE_A8 ) );
    TEST_ASSERT_EQUAL_UINT ( ROMDISK_BASE_A8, g_romdisk.base );
    TEST_ASSERT_EQUAL_UINT16 ( 0, g_romdisk.pointer );
    check_loader_image ( g_romdisk.image, g_romdisk.image_size, m, len, 0x1200, 0xA9 );
    for ( uint32_t i = g_romdisk.image_size; i < ROMDISK_IMAGE_MAX; i++ ) TEST_ASSERT_EQUAL_HEX8 ( 0xFF, g_romdisk.image[i] );
    TEST_ASSERT_TRUE ( g_romdisk.mzf.loader );
    TEST_ASSERT_TRUE ( romdisk_port_is_mapped ( 0xA9 ) );
    TEST_ASSERT_FALSE ( romdisk_port_is_mapped ( 0xF9 ) );
    st_ROMDISK_DIAG d;
    romdisk_image_diagnose ( g_romdisk.image, g_romdisk.image_size, ROMDISK_IMAGE_MAX, ROMDISK_BASE_F8, &d );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_IPL_BOOTS, d.ipl );     /* součty hlavičky i dat SRAM sedí */
    (void) in ( 0x00A8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, in ( 0x00A9 ) );

    /* stejná báze: obraz ani ukazatel beze změny (ani bez souboru) */
    (void) in ( 0x00A9 );
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( p, moved ) );
    rd_snap_take ( &s );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_base ( ROMDISK_BASE_A8 ) );
    rd_snap_check_free ( &s );
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( moved, p ) );
    g_free ( badp );
    g_free ( bad );

    /* surový obraz: jen mapování portů, bez čtení souboru a bez posunu ukazatele */
    uint8_t raw[300];
    for ( unsigned i = 0; i < sizeof ( raw ); i++ ) raw[i] = (uint8_t) ( i * 13 + 5 );
    char *rp = write_image ( "raw.bin", raw, sizeof ( raw ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( rp ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_CONNECTED, g_romdisk.state );
    (void) in ( 0x00A8 );
    for ( int i = 0; i < 7; i++ ) TEST_ASSERT_EQUAL_HEX8 ( raw[i], in ( 0x00A9 ) );
    TEST_ASSERT_EQUAL_INT ( 0, g_remove ( rp ) );
    rd_snap_take ( &s );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_base ( ROMDISK_BASE_F8 ) );
    TEST_ASSERT_EQUAL_UINT ( ROMDISK_BASE_F8, g_romdisk.base );
    s.base = ROMDISK_BASE_F8;
    rd_snap_check_free ( &s );
    TEST_ASSERT_EQUAL_HEX8 ( raw[7], in ( 0x00F9 ) );
    TEST_ASSERT_FALSE ( romdisk_port_is_mapped ( 0xA9 ) );

    g_free ( rp );
    g_free ( moved );
    g_free ( p );
    g_free ( m );
}


/** @brief Báze v prvku INI `[ROMDISK] base`. */
static unsigned rd_ini_base ( void ) {
    CFGMOD *cmod = cfgroot_get_module_by_name ( g_cfgmain, (char*) "ROMDISK" );
    TEST_ASSERT_NOT_NULL ( cmod );
    st_CFGELEMENT *e = cfgmodule_get_element_by_name ( cmod, (char*) "base" );
    TEST_ASSERT_NOT_NULL ( e );
    return (unsigned) cfgelement_get_keyword_value ( e );
}


/*
 * Oprava A1 a A2 revize etap 3 a 4:
 * - A1: báze ze snapshotu (0A8h) se od INI (0F8h) liší; volba téže báze
 *   uloží bázi do INI a obraz ani ukazatel nezmění (na `55998b918` INI
 *   zůstalo 0F8h);
 * - A2: mimo stav CONNECTED se báze obrazu se zavaděčem změní i bez
 *   zdroje (jako na `0f17cae85`; na `55998b918` vrátila -2), obraz je pak
 *   prázdný a sestaví se pro aktuální bázi při připojení, a to jak přes
 *   romdisk_set_state(), tak přes snapshot; ve stavu UNICARD totéž.
 */
void test_romdisk_set_base_ini_and_states ( void ) {
    /* A1: báze ze snapshotu jiná než INI */
    uint8_t raw[200];
    for ( unsigned i = 0; i < sizeof ( raw ); i++ ) raw[i] = (uint8_t) ( i * 29 + 1 );
    char *rp = write_image ( "a1.bin", raw, sizeof ( raw ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_mzf_loader ( 0 ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_base ( ROMDISK_BASE_F8 ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( rp ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    romdisk_snapshot_apply ( ROMDISK_STATE_CONNECTED, ROMDISK_BASE_A8, 3, -1 );
    TEST_ASSERT_EQUAL_UINT ( ROMDISK_BASE_A8, g_romdisk.base );
    TEST_ASSERT_EQUAL_UINT ( ROMDISK_BASE_F8, rd_ini_base ( ) );
    st_RD_SNAP s;
    rd_snap_take ( &s );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_base ( ROMDISK_BASE_A8 ) );
    rd_snap_check_free ( &s );
    TEST_ASSERT_EQUAL_UINT_MESSAGE ( ROMDISK_BASE_A8, rd_ini_base ( ), "the same base is stored to the INI" );
    TEST_ASSERT_EQUAL_HEX8 ( raw[3], in ( 0x00A9 ) );
    TEST_ASSERT_EQUAL_INT ( 0, g_remove ( rp ) );

    /* A2: obraz se zavaděčem, DISCONNECTED, zdroj pryč -> báze se změní */
    size_t len = 0;
    uint8_t *m = make_mzf ( 0x01, 0x0800, 0x3000, 0x3000, NULL, &len );
    char *p = write_image ( "a2.mzf", m, len );
    char *moved = g_build_filename ( s_dir, "a2.away", NULL );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_base ( ROMDISK_BASE_F8 ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_file ( p ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_mzf_loader ( 1 ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_CONNECTED, g_romdisk.state );
    check_loader_image ( g_romdisk.image, g_romdisk.image_size, m, len, 0x1200, 0xF9 );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_DISCONNECTED ) );
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( p, moved ) );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 0, romdisk_set_base ( ROMDISK_BASE_A8 ), "base change while disconnected" );
    TEST_ASSERT_EQUAL_UINT ( ROMDISK_BASE_A8, g_romdisk.base );
    TEST_ASSERT_EQUAL_UINT ( ROMDISK_BASE_A8, rd_ini_base ( ) );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_DISCONNECTED, g_romdisk.state );
    TEST_ASSERT_EQUAL_UINT32 ( 0, g_romdisk.image_size );
    /* bez zdroje připojení nejde, se zdrojem obraz pro 0A9h */
    TEST_ASSERT_NOT_EQUAL ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( moved, p ) );
    TEST_ASSERT_EQUAL_INT ( 0, romdisk_set_state ( ROMDISK_STATE_CONNECTED ) );
    check_loader_image ( g_romdisk.image, g_romdisk.image_size, m, len, 0x1200, 0xA9 );

    /* totéž ve stavu UNICARD (ze snapshotu) a připojení snapshotem */
    romdisk_snapshot_apply ( ROMDISK_STATE_UNICARD, ROMDISK_BASE_A8, 0, -1 );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_UNICARD, g_romdisk.state );
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( p, moved ) );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 0, romdisk_set_base ( ROMDISK_BASE_F8 ), "base change in the Unicard state" );
    TEST_ASSERT_EQUAL_UINT ( ROMDISK_BASE_F8, g_romdisk.base );
    TEST_ASSERT_EQUAL_UINT ( ROMDISK_BASE_F8, rd_ini_base ( ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, g_romdisk.image_size );
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( moved, p ) );
    romdisk_snapshot_apply ( ROMDISK_STATE_CONNECTED, ROMDISK_BASE_F8, 2, 1 );
    TEST_ASSERT_EQUAL_INT ( ROMDISK_STATE_CONNECTED, g_romdisk.state );
    check_loader_image ( g_romdisk.image, g_romdisk.image_size, m, len, 0x1200, 0xF9 );
    TEST_ASSERT_EQUAL_UINT16 ( 2, g_romdisk.pointer );

    /* ve stavu CONNECTED bez zdroje dál odmítnuto */
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( p, moved ) );
    rd_snap_take ( &s );
    TEST_ASSERT_EQUAL_INT ( -2, romdisk_set_base ( ROMDISK_BASE_A8 ) );
    rd_snap_check_free ( &s );
    TEST_ASSERT_EQUAL_UINT ( ROMDISK_BASE_F8, rd_ini_base ( ) );
    TEST_ASSERT_EQUAL_INT ( 0, g_rename ( moved, p ) );

    romdisk_set_state ( ROMDISK_STATE_DISCONNECTED );
    romdisk_set_mzf_loader ( 0 );
    romdisk_set_base ( ROMDISK_BASE_F8 );
    g_unicard.boot_srom = 0;
    g_free ( rp );
    g_free ( moved );
    g_free ( p );
    g_free ( m );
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
    RUN_TEST ( test_romdisk_connected_needs_file );
    RUN_TEST ( test_romdisk_mzf_image );
    RUN_TEST ( test_romdisk_mzf_limits );
    RUN_TEST ( test_romdisk_mzf_detect );
    RUN_TEST ( test_romdisk_diagnose );
    RUN_TEST ( test_romdisk_diagnose_fdc );
    RUN_TEST ( test_romdisk_mzf_loader_image );
    RUN_TEST ( test_romdisk_mzf_loader_option );
    RUN_TEST ( test_romdisk_set_base_atomic );
    RUN_TEST ( test_romdisk_set_base_ini_and_states );
    int result = UNITY_END ( );
    mztest_teardown ( );
    return result;
}
