/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_qdisk_lib.c
 * @brief Testy částí emulátoru, které skládají nebo čtou obraz Quick Disku mimo emulaci SIO.
 *
 * Testy zachycují chování před náhradou knihovnou `src/libs/qd/` (etapa E4
 * mutanta qd-lib) a musí projít před ní i po ní:
 *
 *  - unicard_make_mzq_from_mzf(): obraz MZQ s jedním souborem pro zavaděč
 *    karty Unicard. Očekávané bajty skládá test sám podle rozložení bloků:
 *    blok s počtem `00 16 16 A5 02 "CRC"`, blok hlavičky `00 16 16 A5 00 40 00`,
 *    64 B hlavičky (typ, jméno 17 B, dva bajty 00h, velikost, adresy, prvních
 *    38 B komentáře MZF) a `"CRC"`, blok těla `00 16 16 A5 05` s délkou
 *    a `"CRC"`. Délka těla je větší z deklarované velikosti a skutečné délky
 *    dat MZF; chybějící bajty jsou nuly, velikost v hlavičce se nemění;
 *  - meze téže funkce: MZF kratší než 128 B, tělo nad 65 535 B, malý buffer;
 *  - unicard_runtime_loader_is(): jméno souboru zavaděče v `mzfloader.mzq`
 *    (do 0Dh) proti očekávanému, chybějící a krátký soubor;
 *  - qdisk_create_image_kind() (E4 krok 3): nový obraz MZQ prázdný (82 958
 *    nul, jako dřív qdisk_create_image()) a naformátovaný (formát ROM
 *    61 454 B z knihovny a nuly do 82 958 B), QDF prázdný a naformátovaný
 *    (shodný s knihovnou), přepsání existujícího souboru, neplatný druh;
 *  - qdisk_save_image_as() (E4 krok 4): kopie vloženého MZQ jako MZQ
 *    (shodná se souborem) a jako QDF (shodná s qd_qdf_from_mzq()), odmítnutí
 *    souboru vloženého obrazu, souboru druhé mechaniky karty a neplatného formátu
 *    (i pro nový obraz, qdisk_create_image_kind_ex()), QDF vložený jako
 *    stopa (E4b: `track`, `track_base`, `track_len`), kopie stopy QDF jako
 *    QDF (shodná se souborem, bez zprávy) a jako MZQ se zprávou o převodu
 *    (bez ztráty i s vadným CRC v rozsahu počtu = ztrátový převod),
 *    mechanika bez obrazu.
 *
 * Typ EMU: funkce jsou v unicard.c, který potřebuje zbytek emulátoru.
 */

#include "mztest.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <stdint.h>
#include <string.h>

#include "hw-generic/unicard/unicard.h"
#include "hw-generic/qdisk/qdisk.h"
#include "libs/qd/qd.h"
#include "libs/qd/qd_mzq.h"
#include "libs/qd/qd_qdf.h"
#include "libs/qd/qd_dir.h"

/** @brief Velikost výstupního bufferu testů (největší tělo 65 535 B + 92 B režie). */
#define TEST_OUT_SIZE ( 92u + 0x10000u )

/** @brief Výstup testované funkce. */
static uint8_t s_out[TEST_OUT_SIZE];
/** @brief Očekávané bajty. */
static uint8_t s_exp[TEST_OUT_SIZE];
/** @brief Vstupní MZF. */
static uint8_t s_mzf[128 + 0x10000];


void setUp ( void ) {
}


void tearDown ( void ) {
}


/**
 * @brief Složí MZF: typ, jméno s 0Dh, velikost, adresy, komentář a data.
 * @param fsize Velikost v hlavičce.
 * @param body_len Skutečná délka dat za hlavičkou.
 * @return Délka MZF (128 + body_len).
 */
static uint32_t make_mzf ( uint16_t fsize, uint32_t body_len ) {
    memset ( s_mzf, 0, sizeof ( s_mzf ) );
    s_mzf[0] = 0x01;
    memcpy ( &s_mzf[1], "LOADER TEST", 11 );
    s_mzf[12] = 0x0D;
    /* bajty jména za 0Dh (nejsou nulové, ať je vidět, že se kopírují beze změny) */
    for ( int i = 13; i <= 17; i++ ) s_mzf[i] = (uint8_t) ( 0x20 + i );
    s_mzf[18] = (uint8_t) fsize;
    s_mzf[19] = (uint8_t) ( fsize >> 8 );
    s_mzf[20] = 0x00; s_mzf[21] = 0x12;    /* 1200h */
    s_mzf[22] = 0x34; s_mzf[23] = 0x12;    /* 1234h */
    for ( int i = 24; i < 128; i++ ) s_mzf[i] = (uint8_t) ( i * 3 );
    for ( uint32_t i = 0; i < body_len; i++ ) s_mzf[128 + i] = (uint8_t) ( i * 7 + 1 );
    return 128 + body_len;
}


/**
 * @brief Složí očekávaný obraz MZQ k MZF z make_mzf().
 * @param fsize Velikost v hlavičce MZF.
 * @param body_len Skutečná délka dat MZF.
 * @return Očekávaná délka obrazu.
 */
static uint32_t make_expected ( uint16_t fsize, uint32_t body_len ) {
    uint32_t body = ( fsize > body_len ) ? fsize : body_len;
    uint32_t p = 0;
    memset ( s_exp, 0, sizeof ( s_exp ) );
    /* blok s počtem */
    s_exp[p++] = 0x00; s_exp[p++] = 0x16; s_exp[p++] = 0x16; s_exp[p++] = 0xA5;
    s_exp[p++] = 0x02;
    memcpy ( &s_exp[p], "CRC", 3 ); p += 3;
    /* blok hlavičky */
    s_exp[p++] = 0x00; s_exp[p++] = 0x16; s_exp[p++] = 0x16; s_exp[p++] = 0xA5;
    s_exp[p++] = 0x00; s_exp[p++] = 0x40; s_exp[p++] = 0x00;
    memcpy ( &s_exp[p], &s_mzf[0], 18 ); p += 18;      /* typ, jméno 17 B */
    s_exp[p++] = 0x00; s_exp[p++] = 0x00;               /* bajty 12h a 13h */
    memcpy ( &s_exp[p], &s_mzf[18], 6 ); p += 6;       /* velikost, adresy */
    memcpy ( &s_exp[p], &s_mzf[24], 38 ); p += 38;     /* komentář */
    memcpy ( &s_exp[p], "CRC", 3 ); p += 3;
    /* blok těla */
    s_exp[p++] = 0x00; s_exp[p++] = 0x16; s_exp[p++] = 0x16; s_exp[p++] = 0xA5;
    s_exp[p++] = 0x05;
    s_exp[p++] = (uint8_t) body; s_exp[p++] = (uint8_t) ( body >> 8 );
    memcpy ( &s_exp[p], &s_mzf[128], body_len );
    p += body;
    memcpy ( &s_exp[p], "CRC", 3 ); p += 3;
    return p;
}


/**
 * @brief Ověří unicard_make_mzq_from_mzf() pro danou velikost a délku dat.
 * @param fsize Velikost v hlavičce MZF.
 * @param body_len Skutečná délka dat.
 */
static void check_loader ( uint16_t fsize, uint32_t body_len ) {
    uint32_t mzf_size = make_mzf ( fsize, body_len );
    uint32_t exp_size = make_expected ( fsize, body_len );
    memset ( s_out, 0xEE, sizeof ( s_out ) );
    uint32_t n = unicard_make_mzq_from_mzf ( s_mzf, mzf_size, s_out, sizeof ( s_out ) );
    TEST_ASSERT_EQUAL_UINT32 ( exp_size, n );
    TEST_ASSERT_EQUAL_MEMORY ( s_exp, s_out, exp_size );
    /* za obrazem funkce nic nezapíše */
    TEST_ASSERT_EQUAL_HEX8 ( 0xEE, s_out[exp_size] );
}


/** @brief Velikost v hlavičce odpovídá délce dat. */
static void test_loader_size_equal ( void ) {
    check_loader ( 300, 300 );
}


/** @brief Deklarovaná velikost je větší než data MZF: tělo se doplní nulami. */
static void test_loader_body_padded ( void ) {
    check_loader ( 500, 120 );
}


/** @brief Dat je víc, než říká hlavička: tělo má skutečnou délku, velikost v hlavičce zůstane. */
static void test_loader_body_longer ( void ) {
    check_loader ( 16, 200 );
}


/** @brief Soubor bez dat. */
static void test_loader_empty_body ( void ) {
    check_loader ( 0, 0 );
}


/** @brief Největší tělo 65 535 B. */
static void test_loader_max_body ( void ) {
    check_loader ( 0xFFFF, 0xFFFF );
}


/** @brief Meze: krátký MZF, tělo nad 65 535 B, malý buffer, NULL. */
static void test_loader_limits ( void ) {
    uint32_t mzf_size = make_mzf ( 10, 10 );
    TEST_ASSERT_EQUAL_UINT32 ( 0, unicard_make_mzq_from_mzf ( s_mzf, 127, s_out, sizeof ( s_out ) ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, unicard_make_mzq_from_mzf ( NULL, mzf_size, s_out, sizeof ( s_out ) ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, unicard_make_mzq_from_mzf ( s_mzf, mzf_size, NULL, sizeof ( s_out ) ) );
    /* buffer o bajt menší než obraz: nic se nezapíše */
    memset ( s_out, 0xEE, 200 );
    TEST_ASSERT_EQUAL_UINT32 ( 0, unicard_make_mzq_from_mzf ( s_mzf, mzf_size, s_out, 92 + 10 - 1 ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0xEE, s_out[0] );
    TEST_ASSERT_EQUAL_UINT32 ( 92 + 10, unicard_make_mzq_from_mzf ( s_mzf, mzf_size, s_out, 92 + 10 ) );
    /* dat 65 536 B */
    mzf_size = make_mzf ( 0, 0x10000 );
    TEST_ASSERT_EQUAL_UINT32 ( 0, unicard_make_mzq_from_mzf ( s_mzf, mzf_size, s_out, sizeof ( s_out ) ) );
}


/**
 * @brief Zapíše soubor do adresáře.
 * @param dir Adresář.
 * @param name Jméno souboru.
 * @param data Obsah.
 * @param len Délka.
 */
static void write_file ( const char *dir, const char *name, const uint8_t *data, uint32_t len ) {
    char *path = g_build_filename ( dir, name, NULL );
    TEST_ASSERT_TRUE ( g_file_set_contents ( path, (const char*) data, len, NULL ) );
    g_free ( path );
}


/** @brief Jméno zavaděče v mzfloader.mzq: shoda do 0Dh, jiné jméno, krátký a chybějící soubor. */
static void test_loader_name ( void ) {
    char *dir = g_dir_make_tmp ( "qdisk_lib_XXXXXX", NULL );
    TEST_ASSERT_NOT_NULL ( dir );

    /* bez souboru */
    TEST_ASSERT_EQUAL_INT ( 0, unicard_runtime_loader_is ( dir, "LOADER TEST" ) );

    uint32_t mzf_size = make_mzf ( 4, 4 );
    uint32_t n = unicard_make_mzq_from_mzf ( s_mzf, mzf_size, s_out, sizeof ( s_out ) );
    TEST_ASSERT_TRUE ( n > 32 );
    write_file ( dir, UNICARD_UNIMGR_MZFLOADER_MZQ, s_out, n );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_runtime_loader_is ( dir, "LOADER TEST" ) );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_runtime_loader_is ( dir, "LOADER" ) );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_runtime_loader_is ( dir, "LOADER TEST2" ) );

    /* jméno přes celých 16 B bez 0Dh */
    memcpy ( &s_out[16], "ABCDEFGHIJKLMNOP", 16 );
    write_file ( dir, UNICARD_UNIMGR_MZFLOADER_MZQ, s_out, n );
    TEST_ASSERT_EQUAL_INT ( 1, unicard_runtime_loader_is ( dir, "ABCDEFGHIJKLMNOP" ) );

    /* soubor kratší než 32 B */
    write_file ( dir, UNICARD_UNIMGR_MZFLOADER_MZQ, s_out, 31 );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_runtime_loader_is ( dir, "ABCDEFGHIJKLMNO" ) );

    char *path = g_build_filename ( dir, UNICARD_UNIMGR_MZFLOADER_MZQ, NULL );
    g_remove ( path );
    g_free ( path );
    g_rmdir ( dir );
    g_free ( dir );
}


/**
 * @brief Vytvoří obraz daného druhu a vrátí jeho obsah.
 * @param dir Adresář.
 * @param name Jméno souboru.
 * @param kind Druh obrazu.
 * @param len Výstup: délka.
 * @return Obsah (g_free()), NULL když soubor nevznikl.
 */
static uint8_t* create_and_read ( const char *dir, const char *name, en_QDISK_NEW_IMAGE kind, gsize *len ) {
    char *path = g_build_filename ( dir, name, NULL );
    TEST_ASSERT_EQUAL_INT ( 0, qdisk_create_image_kind ( path, kind ) );
    gchar *data = NULL;
    *len = 0;
    if ( !g_file_get_contents ( path, &data, len, NULL ) ) data = NULL;
    g_remove ( path );
    g_free ( path );
    return (uint8_t*) data;
}


/** @brief Nové obrazy MZQ a QDF, prázdné a naformátované. */
static void test_create_image_kinds ( void ) {
    char *dir = g_dir_make_tmp ( "qdisk_new_XXXXXX", NULL );
    TEST_ASSERT_NOT_NULL ( dir );
    gsize len;
    st_QD_IMAGE ref;

    /* MZQ prázdný: 82 958 nul */
    uint8_t *d = create_and_read ( dir, "blank.mzq", QDISK_NEW_MZQ_BLANK, &len );
    TEST_ASSERT_NOT_NULL ( d );
    TEST_ASSERT_EQUAL_UINT32 ( QDISK_FORMAT_SIZE, len );
    for ( gsize i = 0; i < len; i++ ) TEST_ASSERT_EQUAL_HEX8 ( 0x00, d[i] );
    g_free ( d );

    /* MZQ naformátovaný: formát ROM a nuly */
    d = create_and_read ( dir, "fmt.mzq", QDISK_NEW_MZQ_FORMATTED, &len );
    TEST_ASSERT_NOT_NULL ( d );
    TEST_ASSERT_EQUAL_UINT32 ( QDISK_FORMAT_SIZE, len );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &ref ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_MZQ_FORMATTED_SIZE, ref.size );
    TEST_ASSERT_EQUAL_MEMORY ( ref.data, d, ref.size );
    for ( gsize i = ref.size; i < len; i++ ) TEST_ASSERT_EQUAL_HEX8 ( 0x00, d[i] );
    qd_image_free ( &ref );
    g_free ( d );

    /* QDF prázdný a naformátovaný: shodné s knihovnou */
    d = create_and_read ( dir, "blank.qdf", QDISK_NEW_QDF_BLANK, &len );
    TEST_ASSERT_NOT_NULL ( d );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_new_blank ( &ref ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, len );
    TEST_ASSERT_EQUAL_MEMORY ( ref.data, d, len );
    qd_image_free ( &ref );
    g_free ( d );
    d = create_and_read ( dir, "fmt.qdf", QDISK_NEW_QDF_FORMATTED, &len );
    TEST_ASSERT_NOT_NULL ( d );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_new_formatted ( &ref ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, len );
    TEST_ASSERT_EQUAL_MEMORY ( ref.data, d, len );
    qd_image_free ( &ref );
    g_free ( d );

    /* přepsání delšího souboru: zůstane jen nový obraz */
    char *path = g_build_filename ( dir, "over.mzq", NULL );
    static uint8_t big[QDISK_FORMAT_SIZE + 1000];
    memset ( big, 0x5A, sizeof ( big ) );
    TEST_ASSERT_TRUE ( g_file_set_contents ( path, (const char*) big, sizeof ( big ), NULL ) );
    TEST_ASSERT_EQUAL_INT ( 0, qdisk_create_image_kind ( path, QDISK_NEW_QDF_FORMATTED ) );
    gchar *data = NULL;
    TEST_ASSERT_TRUE ( g_file_get_contents ( path, &data, &len, NULL ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, len );
    g_free ( data );
    g_remove ( path );

    /* neplatný druh a prázdná cesta: nic nevznikne */
    TEST_ASSERT_EQUAL_INT ( -1, qdisk_create_image_kind ( path, (en_QDISK_NEW_IMAGE) 99 ) );
    TEST_ASSERT_FALSE ( g_file_test ( path, G_FILE_TEST_EXISTS ) );
    TEST_ASSERT_EQUAL_INT ( -1, qdisk_create_image_kind ( "", QDISK_NEW_MZQ_BLANK ) );
    TEST_ASSERT_EQUAL_INT ( -1, qdisk_create_image_kind ( NULL, QDISK_NEW_MZQ_BLANK ) );
    g_free ( path );

    g_rmdir ( dir );
    g_free ( dir );
}


/** @brief Celý obraz MZQ (QDISK_FORMAT_SIZE) pro test_save_as(). */
static uint8_t s_img[QDISK_FORMAT_SIZE];


/**
 * @brief Přečte soubor (selže, když nejde).
 * @param path Cesta.
 * @param len Výstup: délka.
 * @return Obsah (g_free()).
 */
static uint8_t* read_file ( const char *path, gsize *len ) {
    gchar *data = NULL;
    TEST_ASSERT_TRUE_MESSAGE ( g_file_get_contents ( path, &data, len, NULL ), path );
    return (uint8_t*) data;
}


/**
 * @brief Vloží obraz do mechaniky MZ-1F11 bez změny nastavení (selže, když obraz není připravený).
 * @param path Cesta k obrazu.
 */
static void mount_image ( const char *path ) {
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_IMAGE;
    TEST_ASSERT_EQUAL_INT ( 0, qdisk_mount_image_keep_cfg ( path, 0, NULL ) );
    TEST_ASSERT_TRUE ( g_qdisk.handler_valid );
    TEST_ASSERT_TRUE ( g_qdisk.status & QDSTS_IMG_READY );
}


/** @brief Uložení kopie obrazu do MZQ a QDF. */
static void test_save_as ( void ) {
    const unsigned saved_connected = g_qdisk.connected;
    const unsigned saved_type = g_qdisk.type;
    char *dir = g_dir_make_tmp ( "qdisk_saveas_XXXXXX", NULL );
    TEST_ASSERT_NOT_NULL ( dir );
    char *src = g_build_filename ( dir, "src.mzq", NULL );
    char *c_mzq = g_build_filename ( dir, "copy.mzq", NULL );
    char *c_qdf = g_build_filename ( dir, "copy.qdf", NULL );
    char *c_qdf2 = g_build_filename ( dir, "copy2.qdf", NULL );
    char *back = g_build_filename ( dir, "back.mzq", NULL );
    char *bad = g_build_filename ( dir, "bad.qdf", NULL );
    char *bad_mzq = g_build_filename ( dir, "bad.mzq", NULL );
    st_QDISK_SAVE_AS_RESULT res;
    char *err = NULL;
    gsize len, len2;

    /* zdroj: MZQ s jedním souborem, jak ho zapíše knihovna */
    uint32_t mzf_len = make_mzf ( 300, 300 );
    memset ( s_img, 0x00, sizeof ( s_img ) );
    TEST_ASSERT_EQUAL_UINT32 ( 92 + 300, unicard_make_mzq_from_mzf ( s_mzf, mzf_len, s_img, sizeof ( s_img ) ) );
    TEST_ASSERT_TRUE ( g_file_set_contents ( src, (const char*) s_img, QDISK_FORMAT_SIZE, NULL ) );
    mount_image ( src );
    TEST_ASSERT_EQUAL_INT ( 0, g_qdisk.track );

    /* MZQ -> MZQ: obsah beze změny, bez zprávy */
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_OK, qdisk_save_image_as ( c_mzq, QD_FORMAT_MZQ, &res, &err ) );
    TEST_ASSERT_NULL ( err );
    TEST_ASSERT_EQUAL_INT ( 0, res.has_report );
    TEST_ASSERT_EQUAL_INT ( 0, res.from_qdf );
    uint8_t *d = read_file ( c_mzq, &len );
    TEST_ASSERT_EQUAL_UINT32 ( QDISK_FORMAT_SIZE, len );
    TEST_ASSERT_EQUAL_UINT32 ( QDISK_FORMAT_SIZE, res.size );
    TEST_ASSERT_EQUAL_MEMORY ( s_img, d, len );
    g_free ( d );

    /* MZQ -> QDF: shodné s knihovnou, bez ztráty */
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_OK, qdisk_save_image_as ( c_qdf, QD_FORMAT_QDF, &res, &err ) );
    TEST_ASSERT_EQUAL_INT ( 1, res.has_report );
    TEST_ASSERT_EQUAL_INT ( 0, res.lossy );
    TEST_ASSERT_EQUAL_UINT32 ( 3, res.report.blocks_out );
    st_QD_IMAGE mzq, qdf;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_from_buffer ( &mzq, QD_FORMAT_MZQ, s_img, QDISK_FORMAT_SIZE ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_from_mzq ( &mzq, &qdf, NULL ) );
    qd_image_free ( &mzq );
    d = read_file ( c_qdf, &len );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, len );
    TEST_ASSERT_EQUAL_MEMORY ( qdf.data, d, len );
    qd_image_free ( &qdf );

    /* soubor vloženého obrazu se nepřepíše, neplatný formát */
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_SAME_FILE, qdisk_save_image_as ( src, QD_FORMAT_QDF, &res, &err ) );
    TEST_ASSERT_NOT_NULL ( err );
    g_free ( err );
    err = NULL;
    /* ani nový obraz (qdisk_create_image_kind_ex(), -2) */
    TEST_ASSERT_EQUAL_INT ( -2, qdisk_create_image_kind_ex ( src, QDISK_NEW_MZQ_FORMATTED, &err ) );
    TEST_ASSERT_NOT_NULL ( err );
    TEST_ASSERT_NOT_NULL ( strstr ( err, "inserted" ) );
    g_free ( err );
    err = NULL;
    uint8_t *d2 = read_file ( src, &len2 );
    TEST_ASSERT_EQUAL_MEMORY ( s_img, d2, QDISK_FORMAT_SIZE );
    g_free ( d2 );
    /* soubor, do kterého zapisuje druhá mechanika karty, se také nepřepíše */
    TEST_ASSERT_EQUAL_INT ( 0, qdisk_aux_open ( c_mzq ) );
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_SAME_FILE, qdisk_save_image_as ( c_mzq, QD_FORMAT_QDF, &res, &err ) );
    TEST_ASSERT_NOT_NULL ( err );
    TEST_ASSERT_NOT_NULL ( strstr ( err, "another medium" ) );
    g_free ( err );
    err = NULL;
    TEST_ASSERT_EQUAL_INT ( -2, qdisk_create_image_kind_ex ( c_mzq, QDISK_NEW_QDF_BLANK, &err ) );
    TEST_ASSERT_NOT_NULL ( err );
    TEST_ASSERT_NOT_NULL ( strstr ( err, "another medium" ) );
    g_free ( err );
    err = NULL;
    qdisk_aux_close ( );
    d2 = read_file ( c_mzq, &len2 );
    TEST_ASSERT_EQUAL_UINT32 ( QDISK_FORMAT_SIZE, len2 );
    g_free ( d2 );
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_ARG, qdisk_save_image_as ( c_mzq, QD_FORMAT_UNKNOWN, &res, NULL ) );
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_ARG, qdisk_save_image_as ( "", QD_FORMAT_MZQ, &res, NULL ) );

    /* QDF se vloží jako stopa (E4b): za hlavičkou 16 B, 81 920 B */
    mount_image ( c_qdf );
    TEST_ASSERT_EQUAL_INT ( 1, g_qdisk.track );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_HEADER_SIZE, g_qdisk.track_base );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_TRACK_SIZE, g_qdisk.track_len );

    /* stopa QDF -> QDF: bajtově týž soubor, bez zprávy */
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_OK, qdisk_save_image_as ( c_qdf2, QD_FORMAT_QDF, &res, NULL ) );
    TEST_ASSERT_EQUAL_INT ( 1, res.from_qdf );
    TEST_ASSERT_EQUAL_INT ( 0, res.has_report );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, res.size );
    d2 = read_file ( c_qdf2, &len2 );
    TEST_ASSERT_EQUAL_UINT32 ( len, len2 );
    TEST_ASSERT_EQUAL_MEMORY ( d, d2, len2 );
    g_free ( d2 );

    /* stopa QDF -> MZQ: zpráva o převodu, bez ztráty; soubor na disku je
     * týž jako v MZQ, ze kterého QDF vznikl */
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_OK, qdisk_save_image_as ( back, QD_FORMAT_MZQ, &res, NULL ) );
    TEST_ASSERT_EQUAL_INT ( 1, res.from_qdf );
    TEST_ASSERT_EQUAL_INT ( 1, res.has_report );
    TEST_ASSERT_EQUAL_INT ( 0, res.lossy );
    TEST_ASSERT_EQUAL_UINT32 ( 3, res.report.blocks_out );
    d2 = read_file ( back, &len2 );
    TEST_ASSERT_EQUAL_UINT32 ( QDISK_FORMAT_SIZE, len2 );
    TEST_ASSERT_EQUAL_MEMORY ( s_img, d2, len2 );
    g_free ( d2 );

    /* QDF s vadným CRC hlavičky souboru (v rozsahu počtu): ztrátový převod */
    st_QD_LAYOUT lay;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( d + QD_QDF_HEADER_SIZE, (uint32_t) len - QD_QDF_HEADER_SIZE, QD_FORMAT_QDF, &lay ) );
    TEST_ASSERT_EQUAL_UINT32 ( 3, lay.n_blocks );
    d[QD_QDF_HEADER_SIZE + lay.blocks[1].tail_offset] ^= 0xFF;
    qd_layout_free ( &lay );
    TEST_ASSERT_TRUE ( g_file_set_contents ( bad, (const char*) d, (gssize) len, NULL ) );
    g_free ( d );
    mount_image ( bad );
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_OK, qdisk_save_image_as ( bad_mzq, QD_FORMAT_MZQ, &res, NULL ) );
    TEST_ASSERT_EQUAL_INT ( 1, res.lossy );
    TEST_ASSERT_EQUAL_UINT32 ( 1, res.report.bad_tails );

    /* bez obrazu */
    qdisk_close ( );
    TEST_ASSERT_EQUAL_INT ( QDISK_SAVE_AS_NO_IMAGE, qdisk_save_image_as ( c_mzq, QD_FORMAT_MZQ, &res, NULL ) );

    g_qdisk.connected = saved_connected;
    g_qdisk.type = saved_type;
    const char *files[] = { src, c_mzq, c_qdf, c_qdf2, back, bad, bad_mzq };
    for ( unsigned i = 0; i < G_N_ELEMENTS ( files ); i++ ) g_remove ( files[i] );
    g_rmdir ( dir );
    g_free ( src ); g_free ( c_mzq ); g_free ( c_qdf ); g_free ( c_qdf2 ); g_free ( back ); g_free ( bad ); g_free ( bad_mzq );
    g_free ( dir );
}


int main ( int argc, char *argv[] ) {
    mztest_parse_args ( argc, argv );
    mztest_init ( );

    UNITY_BEGIN ( );
    RUN_TEST ( test_loader_size_equal );
    RUN_TEST ( test_loader_body_padded );
    RUN_TEST ( test_loader_body_longer );
    RUN_TEST ( test_loader_empty_body );
    RUN_TEST ( test_loader_max_body );
    RUN_TEST ( test_loader_limits );
    RUN_TEST ( test_loader_name );
    RUN_TEST ( test_create_image_kinds );
    RUN_TEST ( test_save_as );
    int result = UNITY_END ( );

    mztest_teardown ( );
    return result;
}
