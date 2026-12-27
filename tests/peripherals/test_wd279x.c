/*
 * test_wd279x.c - unit testy WD279x chip vrstvy.
 *
 * Pokrývá wd279x_decode_command_type() a wd279x_command_type_name(). Tyto
 * funkce jsou čisté lookup (žádný chip state), tedy testovatelné bez
 * mztest_init() emu inicializace.
 *
 * Dále pokrývá WRITE TRACK (formátování stopy) nad místní instancí chipu
 * a mechaniky s paměťovým DSK obrazem: velikost sektoru podle kódu N
 * z ID pole (128 << N) a délku dat sektoru v Sector Info. Multi-blokový
 * WRITE SECTOR přes konec stopy (přechodný RNF s BUSY jako u čtení), počet
 * stran obrazu po formátu, ochrana proti zápisu ve statusu, READ ADDRESS
 * a čtení, zápis a READ TRACK stopy se sektory různých velikostí.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <string.h>
#include <stdlib.h>

#include "hw-generic/fdc/wd279x.h"
#include "hw-generic/fdc/wd279x_internal.h"
#include "hw-generic/fdc/fdc.h"
#include "libs/dsk/dsk.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"

/** Chip pro testy WRITE TRACK (mimo g_fdc, aby test neměnil stav emulátoru). */
static st_WD279X s_chip;
/** Mechaniky napojené na s_chip; používá se jen mechanika 0. */
static st_FDDrive s_drives[FDC_NUM_DRIVES];

/** @brief Vynuluje místní chip a mechaniky před každým testem. */
void setUp ( void ) {
    memset ( &s_chip, 0, sizeof ( s_chip ) );
    memset ( s_drives, 0, sizeof ( s_drives ) );
}

/** @brief Zavře paměťový obraz mechaniky 0, pokud ho test otevřel. */
void tearDown ( void ) {
    if ( s_drives[0].handler_valid ) {
        generic_driver_close ( &s_drives[0].handler );
        s_drives[0].handler_valid = 0;
    }
}


/* ================================================================
 * Decoder top-nibble pokrytí - každý opcode rozsah mapovaný na enum.
 * ================================================================ */

void test_wd279x_decode_command_type_type1 ( void )
{
    /* Type I commands: Restore / Seek / Step (3 varianty - každá s/bez
     * update bit 4). */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_RESTORE,
                             wd279x_decode_command_type ( 0x00 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_RESTORE,
                             wd279x_decode_command_type ( 0x0F ) );

    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_SEEK,
                             wd279x_decode_command_type ( 0x10 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_SEEK,
                             wd279x_decode_command_type ( 0x1F ) );

    /* Step bez update: top nibble 2 nebo 3, bit 4 (= 0x10) = 0 */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_STEP,
                             wd279x_decode_command_type ( 0x20 ) );
    /* Step s update: bit 4 = 1 */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_STEP_UPDATE,
                             wd279x_decode_command_type ( 0x30 ) );

    /* Step In - bez/s update */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_STEP_IN,
                             wd279x_decode_command_type ( 0x40 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_STEP_IN_UPDATE,
                             wd279x_decode_command_type ( 0x50 ) );

    /* Step Out - bez/s update */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_STEP_OUT,
                             wd279x_decode_command_type ( 0x60 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_STEP_OUT_UPDATE,
                             wd279x_decode_command_type ( 0x70 ) );
}


void test_wd279x_decode_command_type_type2_3 ( void )
{
    /* Read Sector single (0x80) i multi (0x90) -> stejný typ. */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_READ_SECTOR,
                             wd279x_decode_command_type ( 0x80 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_READ_SECTOR,
                             wd279x_decode_command_type ( 0x90 ) );

    /* Write Sector single (0xA0) i multi (0xB0). */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_WRITE_SECTOR,
                             wd279x_decode_command_type ( 0xA0 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_WRITE_SECTOR,
                             wd279x_decode_command_type ( 0xB0 ) );

    /* Read Address (0xC0..0xCF). */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_READ_ADDRESS,
                             wd279x_decode_command_type ( 0xC0 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_READ_ADDRESS,
                             wd279x_decode_command_type ( 0xCF ) );

    /* Read Track (0xE0..0xEF). */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_READ_TRACK,
                             wd279x_decode_command_type ( 0xE0 ) );

    /* Write Track (0xF0..0xFF). */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_WRITE_TRACK,
                             wd279x_decode_command_type ( 0xF0 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_WRITE_TRACK,
                             wd279x_decode_command_type ( 0xFF ) );
}


void test_wd279x_decode_command_type_force_interrupt ( void )
{
    /* Force Interrupt 0xD0..0xDF - všechno mapuje na FORCE_INTERRUPT. */
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_FORCE_INTERRUPT,
                             wd279x_decode_command_type ( 0xD0 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_FORCE_INTERRUPT,
                             wd279x_decode_command_type ( 0xD8 ) );
    TEST_ASSERT_EQUAL_INT ( WD279X_CMD_FORCE_INTERRUPT,
                             wd279x_decode_command_type ( 0xDF ) );
}


/* ================================================================
 * Lidsky čitelné jméno - každá enum hodnota má unikátní string.
 * ================================================================ */

void test_wd279x_command_type_name_known ( void )
{
    TEST_ASSERT_EQUAL_STRING ( "Restore",
                                wd279x_command_type_name ( WD279X_CMD_RESTORE ) );
    TEST_ASSERT_EQUAL_STRING ( "Seek",
                                wd279x_command_type_name ( WD279X_CMD_SEEK ) );
    TEST_ASSERT_EQUAL_STRING ( "Step",
                                wd279x_command_type_name ( WD279X_CMD_STEP ) );
    TEST_ASSERT_EQUAL_STRING ( "Step+U",
                                wd279x_command_type_name ( WD279X_CMD_STEP_UPDATE ) );
    TEST_ASSERT_EQUAL_STRING ( "Step In",
                                wd279x_command_type_name ( WD279X_CMD_STEP_IN ) );
    TEST_ASSERT_EQUAL_STRING ( "Step In+U",
                                wd279x_command_type_name ( WD279X_CMD_STEP_IN_UPDATE ) );
    TEST_ASSERT_EQUAL_STRING ( "Step Out",
                                wd279x_command_type_name ( WD279X_CMD_STEP_OUT ) );
    TEST_ASSERT_EQUAL_STRING ( "Step Out+U",
                                wd279x_command_type_name ( WD279X_CMD_STEP_OUT_UPDATE ) );
    TEST_ASSERT_EQUAL_STRING ( "Read Sector",
                                wd279x_command_type_name ( WD279X_CMD_READ_SECTOR ) );
    TEST_ASSERT_EQUAL_STRING ( "Write Sector",
                                wd279x_command_type_name ( WD279X_CMD_WRITE_SECTOR ) );
    TEST_ASSERT_EQUAL_STRING ( "Read Address",
                                wd279x_command_type_name ( WD279X_CMD_READ_ADDRESS ) );
    TEST_ASSERT_EQUAL_STRING ( "Read Track",
                                wd279x_command_type_name ( WD279X_CMD_READ_TRACK ) );
    TEST_ASSERT_EQUAL_STRING ( "Write Track",
                                wd279x_command_type_name ( WD279X_CMD_WRITE_TRACK ) );
    TEST_ASSERT_EQUAL_STRING ( "Force INT",
                                wd279x_command_type_name ( WD279X_CMD_FORCE_INTERRUPT ) );
}


void test_wd279x_command_type_name_unknown ( void )
{
    /* Explicit UNKNOWN enum hodnota. */
    TEST_ASSERT_EQUAL_STRING ( "Unknown",
                                wd279x_command_type_name ( WD279X_CMD_UNKNOWN ) );
    /* Hodnota mimo enum range -> fallback default branch. */
    TEST_ASSERT_EQUAL_STRING ( "Unknown",
                                wd279x_command_type_name (
                                    (en_WD279X_COMMAND_TYPE) 0x55 ) );
}


/* ================================================================
 * WRITE TRACK - velikost sektoru podle kódu N a délka dat v Sector Info.
 * ================================================================ */

/**
 * @brief Připraví místní chip s mechanikou 0 nad paměťovým DSK obrazem.
 *
 * Obraz má jednu stopu 16 x 256 B; WRITE TRACK ho přeformátuje. Mechanika
 * je připravená k zápisu (mounted, handler_valid, geometry_valid).
 *
 * @return 1 = připraveno, 0 = chyba. Obraz zavírá tearDown().
 */
static int wt_prepare_drive ( void ) {
    st_FDDrive *drv = &s_drives[0];

    if ( NULL == generic_driver_open_memory ( &drv->handler, &g_memory_driver_realloc, 1024 ) ) return 0;
    drv->handler_valid = 1;

    size_t desc_size = dsk_tools_compute_description_size ( 1 );
    st_DSK_DESCRIPTION *desc = (st_DSK_DESCRIPTION *) malloc ( desc_size );
    if ( desc == NULL ) return 0;
    memset ( desc, 0, desc_size );
    desc->tracks = 1;
    desc->sides = 1;
    desc->count_rules = 1;
    dsk_tools_assign_description ( desc, 0, 0, 16, DSK_SECTOR_SIZE_256, DSK_SEC_ORDER_NORMAL, NULL, 0xFF );
    int ret = dsk_tools_create_image ( &drv->handler, desc );
    free ( desc );
    if ( ret != EXIT_SUCCESS ) return 0;

    if ( EXIT_SUCCESS != dsk_get_geometry ( &drv->handler, &drv->geometry ) ) return 0;
    drv->geometry_valid = 1;
    drv->mounted = 1;
    drv->readonly = 0;

    s_chip.drives = s_drives;
    s_chip.MOTOR = 0x00; /* mechanika 0 */
    s_chip.SIDE = 0x00;
    s_chip.regTRACK = 0;
    return 1;
}


/**
 * @brief Pošle chipu proud bajtů WRITE TRACK pro stopu 0 a danou stranu.
 *
 * Proud: IAM (FCh), pro každý sektor IDAM (FEh), track, side, ID sektoru,
 * kód N, CRC (F7h), mezera, DAM (FBh), data sektoru (128 << N bajtů
 * výplně), CRC (F7h) a mezera; nakonec mezera delší než časový limit
 * fáze 4, která spustí uložení stopy do obrazu.
 *
 * @param side    Strana (0 nebo 1).
 * @param sectors Počet sektorů (ID 1..sectors).
 * @param n       Kód velikosti sektoru N (0..3).
 * @param fill    Bajt výplně dat sektoru.
 */
static void wt_format_track0 ( uint8_t side, uint8_t sectors, uint8_t n, uint8_t fill ) {
    s_chip.SIDE = side;
    do_write_track_setup ( &s_chip, 0xF4 );
    do_write_track_byte ( &s_chip, 0xFC );

    uint16_t sec_bytes = (uint16_t) ( 128u << n );
    uint8_t sec;
    uint16_t i;
    for ( sec = 1; sec <= sectors; sec++ ) {
        do_write_track_byte ( &s_chip, 0xFE );
        do_write_track_byte ( &s_chip, 0 );      /* track */
        do_write_track_byte ( &s_chip, side );   /* side */
        do_write_track_byte ( &s_chip, sec );    /* ID sektoru */
        do_write_track_byte ( &s_chip, n );      /* kód velikosti N */
        do_write_track_byte ( &s_chip, 0xF7 );   /* CRC */
        for ( i = 0; i < 22; i++ ) do_write_track_byte ( &s_chip, 0x4E );
        do_write_track_byte ( &s_chip, 0xFB );
        for ( i = 0; i < sec_bytes; i++ ) do_write_track_byte ( &s_chip, fill );
        do_write_track_byte ( &s_chip, 0xF7 );   /* CRC */
        for ( i = 0; i < 24; i++ ) do_write_track_byte ( &s_chip, 0x4E );
    }
    for ( i = 0; i < 300; i++ ) do_write_track_byte ( &s_chip, 0x4E );
}


/**
 * @brief Naformátuje obě strany stopy 0 a ověří hlavičky i data v obrazu.
 *
 * Jednostranný obraz se formátem strany 1 změní na dvoustranný.
 *
 * Kontroluje: konec příkazu (fáze 5), u obou stran počet sektorů a kód N
 * v hlavičce stopy, u každého sektoru kód N a délku dat 128 << N, velikost
 * stopy v hlavičce obrazu, velikost obrazu, čitelnost posledního sektoru
 * přes libs/dsk a čistou diagnostiku obrazu.
 *
 * @param sectors Počet sektorů.
 * @param n       Kód velikosti sektoru N (0..3).
 */
static void wt_check_format ( uint8_t sectors, uint8_t n ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    st_HANDLER *h = &s_drives[0].handler;
    uint16_t sec_bytes = (uint16_t) ( 128u << n );
    uint8_t tsize = dsk_encode_track_size ( sectors, (en_DSK_SECTOR_SIZE) n );

    uint8_t side;
    for ( side = 0; side < 2; side++ ) {
        wt_format_track0 ( side, sectors, n, 0xE5 );
        TEST_ASSERT_EQUAL_UINT8 ( 5, s_chip.write_track_stage );
    }

    st_DSK_SHORT_IMAGE_INFO iinfo;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_read_short_image_info ( h, &iinfo ) );
    TEST_ASSERT_EQUAL_UINT8 ( 1, iinfo.tracks );
    TEST_ASSERT_EQUAL_UINT8 ( 2, iinfo.sides );

    for ( side = 0; side < 2; side++ ) {
        st_DSK_TRACK_HEADER_INFO info;
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_tools_read_track_header_info ( h, side, &info ) );
        TEST_ASSERT_EQUAL_UINT8 ( 0, info.track );
        TEST_ASSERT_EQUAL_UINT8 ( side, info.side );
        TEST_ASSERT_EQUAL_UINT8 ( sectors, info.sectors );
        TEST_ASSERT_EQUAL_UINT8 ( n, info.ssize );
        uint8_t i;
        for ( i = 0; i < sectors; i++ ) {
            TEST_ASSERT_EQUAL_UINT8 ( i + 1, info.sinfo[i].sector );
            TEST_ASSERT_EQUAL_UINT8 ( n, info.sinfo[i].ssize );
            TEST_ASSERT_EQUAL_UINT16 ( sec_bytes, dsk_sector_info_get_data_length ( &info.sinfo[i] ) );
        }

        /* Velikost stopy v hlavičce obrazu odpovídá skutečné geometrii
         * (hlavička stopy + data, zaokrouhleno nahoru na 256 B). */
        TEST_ASSERT_EQUAL_UINT8 ( tsize, iinfo.tsize[side] );

        /* Poslední sektor je čitelný celý a obsahuje výplň. */
        uint8_t data[1024];
        memset ( data, 0, sizeof ( data ) );
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_read_sector ( h, side, sectors, data ) );
        uint16_t b;
        for ( b = 0; b < sec_bytes; b++ ) {
            TEST_ASSERT_EQUAL_HEX8 ( 0xE5, data[b] );
        }
    }

    TEST_ASSERT_EQUAL_UINT32 ( 0x100u + 2u * (uint32_t) tsize * 0x100u, (uint32_t) h->spec.memspec.size );

    st_DSK_DIAG_RESULT *diag = dsk_tools_diagnose ( h );
    TEST_ASSERT_NOT_NULL ( diag );
    uint16_t flags = diag->image_flags;
    uint8_t count_tracks = diag->count_tracks;
    uint16_t track_flags = 0;
    uint8_t t;
    for ( t = 0; t < count_tracks; t++ ) track_flags |= diag->tracks[t].flags;
    dsk_tools_destroy_diag_result ( diag );
    TEST_ASSERT_EQUAL_UINT8 ( 2, count_tracks );
    TEST_ASSERT_EQUAL_HEX16 ( DSK_DIAG_TRACK_OK, track_flags );
    TEST_ASSERT_EQUAL_HEX16 ( DSK_DIAG_IMAGE_OK, flags );
}

/** @brief WRITE TRACK se sektory 128 B (N=0), lichý počet sektorů */
void test_wd279x_write_track_128 ( void ) {
    wt_check_format ( 9, 0 );
}

/** @brief WRITE TRACK se sektory 256 B (N=1) */
void test_wd279x_write_track_256 ( void ) {
    wt_check_format ( 16, 1 );
}

/** @brief WRITE TRACK se sektory 512 B (N=2) */
void test_wd279x_write_track_512 ( void ) {
    wt_check_format ( 9, 2 );
}

/** @brief WRITE TRACK se sektory 1024 B (N=3) */
void test_wd279x_write_track_1024 ( void ) {
    wt_check_format ( 5, 3 );
}

/** @brief WRITE TRACK s kódem N mimo 0..3 stopu do obrazu neuloží */
void test_wd279x_write_track_invalid_size_code ( void ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    st_HANDLER *h = &s_drives[0].handler;

    do_write_track_setup ( &s_chip, 0xF4 );
    do_write_track_byte ( &s_chip, 0xFC );
    do_write_track_byte ( &s_chip, 0xFE );
    do_write_track_byte ( &s_chip, 0 );
    do_write_track_byte ( &s_chip, 0 );
    do_write_track_byte ( &s_chip, 1 );
    do_write_track_byte ( &s_chip, 4 );      /* neplatný kód N */
    do_write_track_byte ( &s_chip, 0xFB );
    uint16_t i;
    for ( i = 0; i < 1024 + 2; i++ ) do_write_track_byte ( &s_chip, 0xE5 );
    for ( i = 0; i < 300; i++ ) do_write_track_byte ( &s_chip, 0x4E );
    TEST_ASSERT_EQUAL_UINT8 ( 5, s_chip.write_track_stage );

    /* Zahájení formátu stopy 0 vynulovalo počet stop a velikosti stop
     * v hlavičce obrazu; odmítnutá stopa je nesmí změnit. */
    uint8_t hdr[2] = { 0xFF, 0xFF };
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_read_on_offset ( h, 0x30, &hdr[0], 1 ) );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_read_on_offset ( h, 0x34, &hdr[1], 1 ) );
    TEST_ASSERT_EQUAL_UINT8 ( 0, hdr[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, hdr[1] );
}


/* ================================================================
 * WRITE SECTOR multi-blok přes konec stopy.
 * ================================================================ */

/** @brief Přečte STATUS chipu (true-bus hodnota, s vedlejšími efekty čtení). */
static uint8_t wm_status ( void ) {
    uint8_t v = 0xFF;
    wd279x_read_byte ( &s_chip, FDCPORT_CMDSTS, &v );
    return v;
}

/** @brief Zapíše jeden sektor 256 B s výplní @p fill do registru DATA. */
static void wm_write_sector_data ( uint8_t fill ) {
    uint16_t i;
    for ( i = 0; i < 256; i++ ) {
        uint8_t v = fill;
        wd279x_write_byte ( &s_chip, FDCPORT_DATA, &v );
    }
}

/**
 * @brief Multi-blokový WRITE SECTOR za posledním sektorem stopy: přechodný RNF s BUSY.
 *
 * Postup jako MZ-800 disk BASIC při SAVE: zápis od sektoru 15 multi-blokovým
 * příkazem (zde B4h: WRITE SECTOR, m = 1), po každém sektoru čtení STATUS. Po sektoru 16
 * (poslední ve stopě) další sektor neexistuje: první čtení STATUS musí
 * vrátit BUSY + RNF (11h), další 00h; trvalé RNF bez BUSY (10h) Disk BASIC
 * vykládal jako chybu a SAVE přes víc stop končil FD1:Unformat error.
 * Ověřuje i to, že obě data sektorů jsou v obrazu a Sector zůstal na 16.
 */
void test_wd279x_write_multi_end_of_track ( void ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    st_HANDLER *h = &s_drives[0].handler;

    s_chip.regSECTOR = 15;
    uint8_t cmd = 0xB4;
    wd279x_write_byte ( &s_chip, FDCPORT_CMDSTS, &cmd );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_BUSY | WDST_T2_DRQ, wm_status ( ) );

    /* Sektor 15: po zápisu přechod na sektor 16 (nejdřív BUSY, pak BUSY+DRQ). */
    wm_write_sector_data ( 0x15 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_BUSY, wm_status ( ) );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_BUSY | WDST_T2_DRQ, wm_status ( ) );
    TEST_ASSERT_EQUAL_UINT8 ( 16, s_chip.regSECTOR );

    /* Sektor 16: konec stopy - přechodný RNF. */
    wm_write_sector_data ( 0x16 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_BUSY | WDST_T2_RNF, wm_status ( ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
    TEST_ASSERT_EQUAL_UINT8 ( 16, s_chip.regSECTOR );

    uint8_t data[256];
    uint16_t b;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_read_sector ( h, 0, 15, data ) );
    for ( b = 0; b < 256; b++ ) TEST_ASSERT_EQUAL_HEX8 ( 0x15, data[b] );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_read_sector ( h, 0, 16, data ) );
    for ( b = 0; b < 256; b++ ) TEST_ASSERT_EQUAL_HEX8 ( 0x16, data[b] );

    /* Force Interrupt (D0h) jako Disk BASIC po konci stopy. */
    cmd = 0xD0;
    wd279x_write_byte ( &s_chip, FDCPORT_CMDSTS, &cmd );
    TEST_ASSERT_EQUAL_UINT8 ( 0, s_chip.pending_rnf_end );
}


/* ================================================================
 * WRITE TRACK - počet stran v hlavičce obrazu a ochrana proti zápisu.
 * ================================================================ */

/** @brief Přečte bajt hlavičky obrazu mechaniky 0. @param offset Offset v obrazu. @return Bajt. */
static uint8_t wt_header_byte ( uint32_t offset ) {
    uint8_t v = 0xFF;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_read_on_offset ( &s_drives[0].handler, offset, &v, 1 ) );
    return v;
}

/**
 * @brief Formát strany 0 nemění počet stran obrazu; na 2 ho zvedne formát strany 1.
 *
 * Ověřuje i to, že přeformátovaný jednostranný obraz je úplný (čistá
 * diagnostika) a že dvoustranný obraz zůstane po formátu stopy 0 strany 0
 * dvoustranný.
 */
void test_wd279x_write_track_keeps_sides ( void ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    wt_format_track0 ( 0, 9, 2, 0xE5 );
    TEST_ASSERT_EQUAL_UINT8 ( 1, wt_header_byte ( 0x30 ) );
    TEST_ASSERT_EQUAL_UINT8 ( 1, wt_header_byte ( 0x31 ) );
    TEST_ASSERT_EQUAL_UINT8 ( 1, s_drives[0].geometry.sides );

    st_DSK_DIAG_RESULT *diag = dsk_tools_diagnose ( &s_drives[0].handler );
    TEST_ASSERT_NOT_NULL ( diag );
    uint16_t flags = diag->image_flags;
    uint8_t count_tracks = diag->count_tracks;
    dsk_tools_destroy_diag_result ( diag );
    TEST_ASSERT_EQUAL_UINT8 ( 1, count_tracks );
    TEST_ASSERT_EQUAL_HEX16 ( DSK_DIAG_IMAGE_OK, flags );

    wt_format_track0 ( 1, 9, 2, 0xE5 );
    TEST_ASSERT_EQUAL_UINT8 ( 2, wt_header_byte ( 0x31 ) );
    TEST_ASSERT_EQUAL_UINT8 ( 2, s_drives[0].geometry.sides );

    wt_format_track0 ( 0, 9, 2, 0xE5 );
    TEST_ASSERT_EQUAL_UINT8 ( 2, wt_header_byte ( 0x31 ) );
}


/** @brief Pošle chipu příkaz (true-bus). @param cmd Příkaz. */
static void wm_command ( uint8_t cmd ) {
    wd279x_write_byte ( &s_chip, FDCPORT_CMDSTS, &cmd );
}

/**
 * @brief Disketa jen pro čtení: WRITE TRACK a WRITE SECTOR skončí s bitem S6
 *        (WRITE PROTECT, ne NOT READY) a obraz se nezmění.
 */
void test_wd279x_write_protect_status ( void ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    s_drives[0].readonly = 1;
    uint8_t tracks = wt_header_byte ( 0x30 );
    uint8_t tsize = wt_header_byte ( 0x34 );

    wm_command ( 0xF4 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_T2_WP, wm_status ( ) );
    uint16_t i;
    for ( i = 0; i < 1000; i++ ) {
        uint8_t v = ( i & 1 ) ? 0xFC : 0xFE;
        wd279x_write_byte ( &s_chip, FDCPORT_DATA, &v );
    }
    TEST_ASSERT_EQUAL_UINT8 ( tracks, wt_header_byte ( 0x30 ) );
    TEST_ASSERT_EQUAL_UINT8 ( tsize, wt_header_byte ( 0x34 ) );

    s_chip.regSECTOR = 1;
    wm_command ( 0xA4 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_T2_WP, wm_status ( ) );

    /* Prázdná mechanika dál hlásí NOT READY. */
    s_drives[0].mounted = 0;
    wm_command ( 0xF4 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_NOT_READY, wm_status ( ) );
    s_drives[0].mounted = 1;
}

/**
 * @brief Status typu I hlásí ochranu proti zápisu v S6, i po Force Interrupt
 *        a hned po přepnutí ochrany za běhu.
 */
void test_wd279x_type1_write_protect ( void ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    wm_command ( 0x00 );
    (void) wm_status ( );       /* první čtení po příkazu typu I: BUSY */
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) & ( WDST_T1_WP | WDST_NOT_READY | WDST_BUSY ) );

    s_drives[0].readonly = 1;
    TEST_ASSERT_EQUAL_HEX8 ( WDST_T1_WP, wm_status ( ) & ( WDST_T1_WP | WDST_NOT_READY | WDST_BUSY ) );
    wm_command ( 0xD0 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_T1_WP, wm_status ( ) );

    /* IPL ROM MZ-800 (0E5BFh až 0E5E9h): multi-blokové čtení 94h přeruší po
     * posledním potřebném sektoru příkazem D8h a chce status 00h. Ochranu
     * ukáže až Force Interrupt bez běžícího příkazu. */
    s_chip.regSECTOR = 1;
    wm_command ( 0x94 );
    uint16_t i;
    uint8_t v;
    for ( i = 0; i < 256; i++ ) wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
    wm_command ( 0xD8 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
    wm_command ( 0xD0 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_T1_WP, wm_status ( ) );

    s_drives[0].readonly = 0;
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );

    /* Prázdná mechanika: NOT READY bez WRITE PROTECT. */
    s_drives[0].readonly = 1;
    s_drives[0].mounted = 0;
    TEST_ASSERT_EQUAL_HEX8 ( WDST_NOT_READY, wm_status ( ) );
    s_drives[0].mounted = 1;
}


/**
 * @brief Přečte multi-blokem (90h) sektory first až 16 a vrátí status po každém z nich.
 *
 * Po posledním sektoru stopy zůstane čip za přechodným koncem stopy: první
 * čtení statusu dá BUSY + RNF, BUSY pak spadne.
 *
 * @param first První čtený sektor (1 až 16).
 */
static void eot_read_to_track_end ( uint8_t first ) {
    s_chip.regSECTOR = first;
    wm_command ( 0x90 );
    int sec;
    for ( sec = first; sec <= 16; sec++ ) {
        uint8_t v;
        int i;
        for ( i = 0; i < 256; i++ ) wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
        TEST_ASSERT_EQUAL_HEX8 ( ( sec == 16 ) ? ( WDST_BUSY | WDST_T2_RNF ) : WDST_BUSY, wm_status ( ) );
    }
}

/**
 * @brief Disketa jen pro čtení: Force Interrupt po multi-blokovém čtení až za
 *        poslední sektor stopy vrátí status 00h, i když program status mezitím
 *        přečetl (Disk BASIC MZ-2Z046 chce přesně 00h). Ochranu ukáže až
 *        další Force Interrupt nebo příkaz typu I.
 */
void test_wd279x_force_int_after_track_end_readonly ( void ) {
    static const uint8_t force[2] = { 0xD0, 0xD8 };
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    int ro, f, reads, i;
    for ( ro = 0; ro < 2; ro++ ) {
        for ( f = 0; f < 2; f++ ) {
            /* Počet dalších čtení statusu mezi koncem stopy a přerušením. */
            for ( reads = 0; reads < 3; reads++ ) {
                s_drives[0].readonly = (uint8_t) ro;
                eot_read_to_track_end ( ( reads == 2 ) ? 15 : 16 );
                for ( i = 0; i < reads; i++ ) TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
                wm_command ( force[f] );
                TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
                TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
                wm_command ( 0xD0 );
                TEST_ASSERT_EQUAL_HEX8 ( ro ? WDST_T1_WP : 0x00, wm_status ( ) );
            }
        }
    }

    /* Konec stopy bez odebírání dat (kontrola po zápisu v Disk BASICu). */
    s_chip.regSECTOR = 16;
    wm_command ( 0x90 );
    for ( i = 0; i < 100 && wm_status ( ) != ( WDST_BUSY | WDST_T2_RNF ); i++ ) { }
    TEST_ASSERT_TRUE ( i < 100 );
    wm_command ( 0xD0 );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );

    /* Jiný příkaz po konci stopy potlačení ruší. */
    eot_read_to_track_end ( 16 );
    wm_command ( 0x00 );
    (void) wm_status ( );       /* první čtení po příkazu typu I: BUSY */
    TEST_ASSERT_EQUAL_HEX8 ( WDST_T1_WP, wm_status ( ) & ( WDST_T1_WP | WDST_NOT_READY | WDST_BUSY ) );

    /* Dokončené čtení jednoho sektoru: příkaz už neběží, ochrana je vidět. */
    s_chip.regSECTOR = 16;
    wm_command ( 0x80 );
    uint8_t v;
    for ( i = 0; i < 256; i++ ) wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
    wm_command ( 0xD0 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_T1_WP, wm_status ( ) );
    s_drives[0].readonly = 0;
}

/**
 * @brief Konec stopy při multi-blokovém čtení bez odebírání dat: registr
 *        sektoru zůstane o 1 za posledním sektorem (17) a Force Interrupt
 *        pak vrátí status 00h.
 *
 * Postup kontroly zápisu v Disk BASICu MZ-2Z046 (3A65h až 3A8Eh): čte status,
 * a dokud je BUSY, porovnává registr sektoru s posledním zapsaným sektorem + 1.
 */
void test_wd279x_sector_register_past_track_end ( void ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    int first;
    for ( first = 14; first <= 16; first++ ) {
        s_chip.regSECTOR = (uint8_t) first;
        wm_command ( 0x90 );
        uint8_t sector = 0;
        int i;
        for ( i = 0; i < 200; i++ ) {
            if ( !( wm_status ( ) & WDST_BUSY ) ) break;
            wd279x_read_byte ( &s_chip, FDCPORT_SECTOR, &sector );
            if ( sector == 17 ) break;
        }
        TEST_ASSERT_EQUAL_UINT8 ( 17, sector );
        wm_command ( 0xD0 );
        TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
    }
}


/* ================================================================
 * READ ADDRESS
 * ================================================================ */

/**
 * @brief Provede READ ADDRESS a přečte 6 bajtů ID pole.
 * @param id Výstup, 6 bajtů.
 */
static void ra_read ( uint8_t id[6] ) {
    wm_command ( 0xC0 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_BUSY | WDST_T2_DRQ, wm_status ( ) );
    int i;
    for ( i = 0; i < 6; i++ ) wd279x_read_byte ( &s_chip, FDCPORT_DATA, &id[i] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
}

/**
 * @brief Bajty v pořadí stopa, strana, sektor, N; opakovaný příkaz projde
 *        všechna ID pole stopy v pořadí na stopě a začne znovu.
 *
 * Čísla sektorů v hlavičce stopy jsou přeházená, takže test odliší pořadí na
 * stopě od pořadí čísel.
 */
void test_wd279x_read_address_sequence ( void ) {
    static const uint8_t order[4] = { 3, 1, 4, 2 };
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    wt_format_track0 ( 0, 4, 2, 0xE5 );
    wt_format_track0 ( 1, 4, 2, 0xE5 );
    uint32_t track1 = 0x100u + (uint32_t) wt_header_byte ( 0x34 ) * 0x100u;
    int i;
    for ( i = 0; i < 4; i++ ) {
        dsk_write_on_offset ( &s_drives[0].handler, track1 + 0x18 + 8u * (uint32_t) i + 2, &order[i], 1 );
    }

    s_chip.SIDE = 1;
    uint8_t id[6];
    for ( i = 0; i < 9; i++ ) {
        ra_read ( id );
        TEST_ASSERT_EQUAL_UINT8 ( 0, id[0] );
        TEST_ASSERT_EQUAL_UINT8 ( 1, id[1] );
        TEST_ASSERT_EQUAL_UINT8 ( order[i % 4], id[2] );
        TEST_ASSERT_EQUAL_UINT8 ( 2, id[3] );
    }

    /* Po přečtení sektoru 4 (3. v pořadí) následuje ID pole sektoru 2. */
    s_chip.regSECTOR = 4;
    wm_command ( 0x80 );
    uint8_t v;
    for ( i = 0; i < 512; i++ ) wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
    ra_read ( id );
    TEST_ASSERT_EQUAL_UINT8 ( 2, id[2] );

    /* Druhá strana začíná prvním ID polem. */
    s_chip.SIDE = 0;
    ra_read ( id );
    TEST_ASSERT_EQUAL_UINT8 ( 0, id[1] );
    TEST_ASSERT_EQUAL_UINT8 ( 1, id[2] );
}

/**
 * @brief Vrací se obsah ID pole z obrazu (i když neodpovídá poloze hlavy)
 *        a číslo stopy z něj se zapíše do registru Sector. Dvě ID pole se
 *        stejným číslem sektoru příkaz projde obě.
 */
void test_wd279x_read_address_id_field ( void ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    wt_format_track0 ( 0, 3, 1, 0xE5 );
    const uint8_t ids[3][4] = { { 39, 1, 7, 1 }, { 40, 0, 7, 1 }, { 41, 0, 9, 1 } };
    int i;
    for ( i = 0; i < 3; i++ ) {
        dsk_write_on_offset ( &s_drives[0].handler, 0x100u + 0x18 + 8u * (uint32_t) i, ids[i], 4 );
    }
    for ( i = 0; i < 6; i++ ) {
        uint8_t id[6];
        ra_read ( id );
        TEST_ASSERT_EQUAL_MEMORY ( ids[i % 3], id, 4 );
        TEST_ASSERT_EQUAL_UINT8 ( ids[i % 3][0], s_chip.regSECTOR );
    }
}

/** @brief Stopa, která v obrazu není: RNF bez přenosu bajtů; prázdná mechanika: NOT READY. */
void test_wd279x_read_address_errors ( void ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    s_chip.regTRACK = 5;
    wm_command ( 0xC0 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_T2_RNF, wm_status ( ) );
    TEST_ASSERT_EQUAL_UINT16 ( 0, s_chip.data_counter );

    s_drives[0].mounted = 0;
    wm_command ( 0xC0 );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_NOT_READY, wm_status ( ) );
    s_drives[0].mounted = 1;
}


/* ================================================================
 * Sektory 1024 B (N = 3).
 * ================================================================ */

/** @brief Vzorek dat sektoru: liší se i mezi oběma polovinami sektoru 1024 B. */
static uint8_t big_pattern ( uint16_t i ) {
    return (uint8_t) ( i * 7u + ( i >> 8 ) * 13u + 1u );
}

/**
 * @brief Sektor 1024 B projde WRITE SECTOR, READ SECTOR (i multi-blok) a READ TRACK.
 *
 * Emulátor s bufferem 512 B takovou stopu naformátoval, ale každý z těchto
 * příkazů na ní končil RNF.
 */
void test_wd279x_sector_1024_transfer ( void ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    wt_format_track0 ( 0, 5, 3, 0xE5 );
    wt_format_track0 ( 1, 5, 3, 0xE5 );
    s_chip.SIDE = 0;
    uint16_t i;
    uint8_t v;

    /* WRITE SECTOR 2 */
    s_chip.regSECTOR = 2;
    v = 0xA0;
    wd279x_write_byte ( &s_chip, FDCPORT_CMDSTS, &v );
    TEST_ASSERT_EQUAL_HEX8 ( WDST_BUSY | WDST_T2_DRQ, wm_status ( ) );
    for ( i = 0; i < 1024; i++ ) {
        TEST_ASSERT_EQUAL_UINT16 ( 1024 - i, s_chip.data_counter );
        v = big_pattern ( i );
        wd279x_write_byte ( &s_chip, FDCPORT_DATA, &v );
    }
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) & ( WDST_T2_RNF | WDST_T2_DRQ ) );
    uint8_t data[1024];
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, dsk_read_sector ( &s_drives[0].handler, 0, 2, data ) );
    for ( i = 0; i < 1024; i++ ) TEST_ASSERT_EQUAL_HEX8 ( big_pattern ( i ), data[i] );

    /* READ SECTOR 2 multi-blokem, pokračuje sektorem 3 (výplň formátu) */
    s_chip.regSECTOR = 2;
    v = 0x90;
    wd279x_write_byte ( &s_chip, FDCPORT_CMDSTS, &v );
    for ( i = 0; i < 1024; i++ ) {
        wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
        TEST_ASSERT_EQUAL_HEX8 ( big_pattern ( i ), v );
    }
    TEST_ASSERT_EQUAL_UINT8 ( 3, s_chip.regSECTOR );
    for ( i = 0; i < 1024; i++ ) {
        wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
        TEST_ASSERT_EQUAL_HEX8 ( 0xE5, v );
    }
    v = 0xD0;
    wd279x_write_byte ( &s_chip, FDCPORT_CMDSTS, &v );

    /* READ TRACK: IAM a 5 bloků (6 bajtů hlavičky + 1024 dat) */
    v = 0xE0;
    wd279x_write_byte ( &s_chip, FDCPORT_CMDSTS, &v );
    TEST_ASSERT_EQUAL_UINT16 ( 1 + 5 * 1030, s_chip.data_counter );
    for ( i = 0; i < 1 + 5 * 1030; i++ ) {
        wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
        if ( i >= 1 + 1030 + 6 && i < 1 + 2 * 1030 ) {
            TEST_ASSERT_EQUAL_HEX8 ( big_pattern ( (uint16_t) ( i - ( 1 + 1030 + 6 ) ) ), v );
        }
    }
    TEST_ASSERT_EQUAL_UINT16 ( 0, s_chip.data_counter );
}


/* ================================================================
 * Stopa se sektory různých velikostí (Extended CPC DSK).
 * ================================================================ */

/** @brief Počet sektorů stopy z mix_prepare(). */
#define MIX_SECTORS 5
/** @brief Kódy N sektorů 1..5 stopy z mix_prepare(); dohromady 2048 B. */
static const uint8_t s_mix_n[MIX_SECTORS] = { 2, 1, 2, 2, 1 };
/** @brief Offset dat stopy 0 strany 0 v obrazu (hlavička obrazu a hlavička stopy po 256 B). */
#define MIX_DATA 0x200u

/** @brief Polohová značka bajtu dat stopy (liší se mezi sousedními bloky 256 B). */
static uint8_t mix_pattern ( uint32_t i ) {
    return (uint8_t) ( i * 3u + ( i >> 8 ) * 29u + 5u );
}

/**
 * @brief Připraví stopu 0 strany 0 se sektory 512, 256, 512, 512 a 256 B, stranu 1 se 4 sektory 512 B.
 *
 * Data první stopy nesou mix_pattern() podle polohy, kódy N jsou jen v Sector Info.
 *
 * @param header_n Kód velikosti v hlavičce stopy (u žádného sektoru nemá rozhodovat).
 */
static void mix_prepare ( uint8_t header_n ) {
    TEST_ASSERT_TRUE ( wt_prepare_drive ( ) );
    wt_format_track0 ( 0, 4, 2, 0xE5 );
    wt_format_track0 ( 1, 4, 2, 0xE5 );
    s_chip.SIDE = 0;
    st_HANDLER *h = &s_drives[0].handler;
    const uint8_t count = MIX_SECTORS;
    dsk_write_on_offset ( h, 0x100u + 0x14, &header_n, 1 );
    dsk_write_on_offset ( h, 0x100u + 0x15, &count, 1 );
    uint8_t i;
    for ( i = 0; i < MIX_SECTORS; i++ ) {
        const uint16_t len = (uint16_t) ( 128u << s_mix_n[i] );
        const uint8_t info[8] = { 0, 0, (uint8_t) ( i + 1 ), s_mix_n[i], 0, 0, (uint8_t) len, (uint8_t) ( len >> 8 ) };
        dsk_write_on_offset ( h, 0x100u + 0x18 + 8u * i, info, 8 );
    }
    uint32_t k;
    for ( k = 0; k < 2048; k++ ) {
        const uint8_t v = mix_pattern ( k );
        dsk_write_on_offset ( h, MIX_DATA + k, &v, 1 );
    }
}

/** @brief Poloha dat sektoru @p sec (1..5) od začátku dat stopy. */
static uint32_t mix_offset ( uint8_t sec ) {
    uint32_t offset = 0;
    uint8_t i;
    for ( i = 0; i + 1 < sec; i++ ) offset += 128u << s_mix_n[i];
    return offset;
}

/**
 * @brief READ SECTOR (i multi-blok) a WRITE SECTOR přenesou každý sektor v jeho velikosti.
 *
 * Emulátor bral velikost z hlavičky stopy: zápis kratšího sektoru přepsal začátek dalšího, u posledního
 * sektoru hlavičku následující stopy.
 */
void test_wd279x_mixed_sizes_transfer ( void ) {
    uint8_t header_n;
    for ( header_n = 1; header_n <= 3; header_n++ ) {
        mix_prepare ( header_n );
        st_HANDLER *h = &s_drives[0].handler;
        uint8_t v;
        uint8_t sec;
        uint32_t i;

        /* READ SECTOR jednotlivě */
        for ( sec = 1; sec <= MIX_SECTORS; sec++ ) {
            const uint16_t len = (uint16_t) ( 128u << s_mix_n[sec - 1] );
            s_chip.regSECTOR = sec;
            wm_command ( 0x80 );
            TEST_ASSERT_EQUAL_UINT16 ( len, s_chip.data_counter );
            for ( i = 0; i < len; i++ ) {
                wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
                TEST_ASSERT_EQUAL_HEX8 ( mix_pattern ( mix_offset ( sec ) + i ), v );
            }
            TEST_ASSERT_EQUAL_HEX8 ( 0x00, wm_status ( ) );
        }

        /* READ SECTOR multi-blokem: celá stopa za sebou */
        s_chip.regSECTOR = 1;
        wm_command ( 0x90 );
        for ( i = 0; i < 2048; i++ ) {
            wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
            TEST_ASSERT_EQUAL_HEX8 ( mix_pattern ( i ), v );
        }
        wm_command ( 0xD0 );

        /* WRITE SECTOR: změní se jen data sektoru */
        const uint32_t size = h->spec.memspec.size;
        uint8_t *want = (uint8_t *) malloc ( size );
        TEST_ASSERT_NOT_NULL ( want );
        memcpy ( want, h->spec.memspec.ptr, size );
        for ( sec = 1; sec <= MIX_SECTORS; sec++ ) {
            const uint16_t len = (uint16_t) ( 128u << s_mix_n[sec - 1] );
            s_chip.regSECTOR = sec;
            wm_command ( 0xA0 );
            TEST_ASSERT_EQUAL_UINT16 ( len, s_chip.data_counter );
            for ( i = 0; i < len; i++ ) {
                v = (uint8_t) ( 0xC0 + sec );
                wd279x_write_byte ( &s_chip, FDCPORT_DATA, &v );
            }
            TEST_ASSERT_EQUAL_UINT16 ( 0, s_chip.data_counter );
            memset ( want + MIX_DATA + mix_offset ( sec ), 0xC0 + sec, len );
            TEST_ASSERT_EQUAL_UINT32 ( size, (uint32_t) h->spec.memspec.size );
            TEST_ASSERT_EQUAL_MEMORY ( want, h->spec.memspec.ptr, size );
        }

        /* WRITE SECTOR multi-blokem přes celou stopu: hlavička další stopy zůstane */
        s_chip.regSECTOR = 1;
        wm_command ( 0xB0 );
        for ( i = 0; i < 2048; i++ ) {
            v = mix_pattern ( i + 1 );
            want[MIX_DATA + i] = v;
            wd279x_write_byte ( &s_chip, FDCPORT_DATA, &v );
        }
        TEST_ASSERT_EQUAL_MEMORY ( want, h->spec.memspec.ptr, size );
        free ( want );
        wm_command ( 0xD0 );
        tearDown ( );
        setUp ( );
    }
}

/** @brief READ TRACK: každý blok má kód N i počet bajtů dat podle svého sektoru. */
void test_wd279x_mixed_sizes_read_track ( void ) {
    uint8_t header_n;
    for ( header_n = 1; header_n <= 3; header_n++ ) {
        mix_prepare ( header_n );
        wm_command ( 0xE0 );
        TEST_ASSERT_EQUAL_UINT16 ( 1 + MIX_SECTORS * 6 + 2048, s_chip.data_counter );
        uint8_t v;
        wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
        TEST_ASSERT_EQUAL_HEX8 ( 0xFC, v );
        uint8_t sec;
        for ( sec = 1; sec <= MIX_SECTORS; sec++ ) {
            const uint8_t head[6] = { 0xFE, 0, 0, sec, s_mix_n[sec - 1], 0xFB };
            uint32_t i;
            for ( i = 0; i < 6; i++ ) {
                wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
                TEST_ASSERT_EQUAL_HEX8 ( head[i], v );
            }
            for ( i = 0; i < ( 128u << s_mix_n[sec - 1] ); i++ ) {
                wd279x_read_byte ( &s_chip, FDCPORT_DATA, &v );
                TEST_ASSERT_EQUAL_HEX8 ( mix_pattern ( mix_offset ( sec ) + i ), v );
            }
        }
        TEST_ASSERT_EQUAL_UINT16 ( 0, s_chip.data_counter );
        tearDown ( );
        setUp ( );
    }
}


/* === MAIN === */

int main ( int argc, char *argv[] )
{
    mztest_parse_args ( argc, argv );
    mztest_init ( );

    UNITY_BEGIN ( );

    RUN_TEST ( test_wd279x_decode_command_type_type1 );
    RUN_TEST ( test_wd279x_decode_command_type_type2_3 );
    RUN_TEST ( test_wd279x_decode_command_type_force_interrupt );
    RUN_TEST ( test_wd279x_command_type_name_known );
    RUN_TEST ( test_wd279x_command_type_name_unknown );

    RUN_TEST ( test_wd279x_write_track_128 );
    RUN_TEST ( test_wd279x_write_track_256 );
    RUN_TEST ( test_wd279x_write_track_512 );
    RUN_TEST ( test_wd279x_write_track_1024 );
    RUN_TEST ( test_wd279x_write_track_invalid_size_code );
    RUN_TEST ( test_wd279x_write_multi_end_of_track );
    RUN_TEST ( test_wd279x_write_track_keeps_sides );
    RUN_TEST ( test_wd279x_write_protect_status );
    RUN_TEST ( test_wd279x_type1_write_protect );
    RUN_TEST ( test_wd279x_force_int_after_track_end_readonly );
    RUN_TEST ( test_wd279x_sector_register_past_track_end );
    RUN_TEST ( test_wd279x_read_address_sequence );
    RUN_TEST ( test_wd279x_read_address_id_field );
    RUN_TEST ( test_wd279x_read_address_errors );
    RUN_TEST ( test_wd279x_sector_1024_transfer );
    RUN_TEST ( test_wd279x_mixed_sizes_transfer );
    RUN_TEST ( test_wd279x_mixed_sizes_read_track );

    int result = UNITY_END ( );
    mztest_teardown ( );
    return result;
}
