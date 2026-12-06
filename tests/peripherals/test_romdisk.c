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
    int result = UNITY_END ( );
    mztest_teardown ( );
    return result;
}
