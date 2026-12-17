/**
 * @file   test_qd.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 0.4.0
 * @brief  Unit testy knihovny qd (Quick Disk): CRC, rozbor stopy, kontrola, zapisovač, hlavička, MZQ, QDF, převody, soubory.
 *
 * Data obrazů skládá test sám. Očekávané hodnoty pocházejí z etapy E0
 * mutanta qd-lib (`emu-experiments/qd-lib/plans/E0-format.md`):
 *
 * - naformátovaný MZQ ze skutečného běhu ROM MZ-800 v emulátoru začíná
 *   `00 16 16 A5 00 43 52 43 00 16 16 A5 55 AA`, končí `55 43 52 43`
 *   a jeho poslední nenulový bajt leží na offsetu 61 453;
 * - CRC bloku `01 0A` (značka 01h, počet 0Ah, obraz Batten Tanuki) je 9781h,
 *   na disku uložené jako `81 97`.
 *
 * @par Changelog:
 * - 2026-12-14: první verze
 * - 2026-12-14: QDF a převody QDF <-> MZQ (E2)
 * - 2026-12-14: soubory na disku, qd_dir (E3); hlavičky a obraz se dvěma soubory z E0 (monitor QS)
 * - 2026-12-14: qd_crc16_update() po bajtech (E4b)
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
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
 */

#include "mztest.h"

#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <stdio.h>

#include "libs/qd/qd.h"
#include "libs/qd/qd_mzq.h"
#include "libs/qd/qd_qdf.h"
#include "libs/qd/qd_dir.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"


/** @brief Příprava před každým testem (nic). */
void setUp ( void ) {
}


/** @brief Úklid po každém testu (nic). */
void tearDown ( void ) {
}


/* ========================================================================
 * Pomocné funkce
 * ======================================================================== */

/**
 * @brief Vyplní 64 B hlavičku souboru QD.
 * @param dst Výstup 64 B.
 * @param ftype Typ.
 * @param name Jméno v ASCII (nejvýš 16 znaků), doplní se 0Dh.
 * @param fsize Velikost.
 * @param fstrt Adresa uložení.
 * @param fexec Adresa spuštění.
 */
static void make_header ( uint8_t *dst, uint8_t ftype, const char *name, uint16_t fsize, uint16_t fstrt, uint16_t fexec ) {
    st_QD_FILE_HEADER h;
    memset ( &h, 0, sizeof ( h ) );
    h.ftype = ftype;
    size_t n = strlen ( name );
    memcpy ( h.fname, name, n );
    h.fname[n] = 0x0D;
    h.fsize = fsize;
    h.fstrt = fstrt;
    h.fexec = fexec;
    qd_file_header_encode ( &h, dst );
}


/**
 * @brief Složí stopu se dvěma soubory zapisovačem.
 * @param format Formát stopy.
 * @param img Výstup.
 */
static void build_two_files ( en_QD_FORMAT format, st_QD_IMAGE *img ) {
    uint8_t hdr[QD_HEADER_SIZE];
    uint8_t body1[10] = { 0xC3, 0x00, 0x20, 1, 2, 3, 4, 5, 6, 7 };
    uint8_t body2[4] = { 0x00, 0xC9, 0x16, 0x16 };
    st_QD_WRITER w;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, format, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_count ( &w, QD_MARKER, 4 ) );
    make_header ( hdr, 0x01, "AAA", sizeof ( body1 ), 0x2000, 0x2000 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, body1, sizeof ( body1 ) ) );
    make_header ( hdr, 0x01, "BB", sizeof ( body2 ), 0x2000, 0x2001 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, body2, sizeof ( body2 ) ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, img ) );
}


/* ========================================================================
 * Jádro
 * ======================================================================== */

/** @brief Verze a texty chyb. */
static void test_version_and_errors ( void ) {
    TEST_ASSERT_EQUAL_STRING ( QD_VERSION, qd_version () );
    TEST_ASSERT_EQUAL_STRING ( "OK", qd_error_string ( QD_OK ) );
    TEST_ASSERT_EQUAL_STRING ( "Unknown error", qd_error_string ( ( en_QD_ERROR ) 999 ) );
}


/** @brief CRC-16/ARC: kontrolní hodnota "123456789" a blok Batten Tanuki. */
static void test_crc16 ( void ) {
    TEST_ASSERT_EQUAL_HEX16 ( 0xBB3D, qd_crc16 ( ( const uint8_t* ) "123456789", 9 ) );
    const uint8_t batten[2] = { 0x01, 0x0A };
    TEST_ASSERT_EQUAL_HEX16 ( 0x9781, qd_crc16 ( batten, 2 ) );
    TEST_ASSERT_EQUAL_HEX16 ( 0x0000, qd_crc16 ( NULL, 0 ) );
    /* po bajtech totéž; CRC přes data i uložené CRC (nižší bajt napřed) je 0 */
    uint16_t crc = 0;
    for ( int i = 0; i < 9; i++ ) crc = qd_crc16_update ( crc, ( uint8_t ) "123456789"[i] );
    TEST_ASSERT_EQUAL_HEX16 ( 0xBB3D, crc );
    crc = qd_crc16_update ( crc, 0x3D );
    crc = qd_crc16_update ( crc, 0xBB );
    TEST_ASSERT_EQUAL_HEX16 ( 0x0000, crc );
}


/** @brief Rozpoznání formátu podle hlavičky QDF. */
static void test_detect_format ( void ) {
    uint8_t qdf[16] = "-QD format-";
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_QDF, qd_detect_format ( qdf, sizeof ( qdf ) ) );
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_MZQ, qd_detect_format ( qdf, 10 ) );
    uint8_t zero[16] = { 0 };
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_MZQ, qd_detect_format ( zero, sizeof ( zero ) ) );
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_MZQ, qd_detect_format ( NULL, 0 ) );
}


/** @brief Obraz z bufferu: kopie, vynucený QDF bez hlavičky selže. */
static void test_image_from_buffer ( void ) {
    st_QD_IMAGE img;
    uint8_t data[4] = { 1, 2, 3, 4 };
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_from_buffer ( &img, QD_FORMAT_UNKNOWN, data, sizeof ( data ) ) );
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_MZQ, img.format );
    TEST_ASSERT_EQUAL_UINT32 ( 4, img.size );
    TEST_ASSERT_TRUE ( img.data != data );
    TEST_ASSERT_EQUAL_MEMORY ( data, img.data, 4 );
    qd_image_free ( &img );
    TEST_ASSERT_NULL ( img.data );

    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_image_from_buffer ( &img, QD_FORMAT_QDF, data, sizeof ( data ) ) );
    TEST_ASSERT_NULL ( img.data );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_image_from_buffer ( &img, QD_FORMAT_MZQ, NULL, 4 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_image_from_buffer ( NULL, QD_FORMAT_MZQ, data, 4 ) );

    /* prázdný obraz má platný ukazatel */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_from_buffer ( &img, QD_FORMAT_MZQ, NULL, 0 ) );
    TEST_ASSERT_NOT_NULL ( img.data );
    qd_image_free ( &img );
    qd_image_free ( NULL );
}


/* ========================================================================
 * Hlavička souboru
 * ======================================================================== */

/** @brief Rozložení 64 B hlavičky: velikost na 14h, adresy 16h a 18h, bajty 12h a 13h beze změny. */
static void test_file_header_layout ( void ) {
    uint8_t raw[QD_HEADER_SIZE];
    for ( int i = 0; i < QD_HEADER_SIZE; i++ ) raw[i] = ( uint8_t ) ( 0x80 + i );
    raw[0x00] = 0x02;
    raw[0x12] = 0xAB;
    raw[0x13] = 0xCD;
    raw[0x14] = 0x0D;
    raw[0x15] = 0x00;
    raw[0x16] = 0x00;
    raw[0x17] = 0x20;
    raw[0x18] = 0x01;
    raw[0x19] = 0x20;

    st_QD_FILE_HEADER h;
    qd_file_header_decode ( raw, &h );
    TEST_ASSERT_EQUAL_HEX8 ( 0x02, h.ftype );
    TEST_ASSERT_EQUAL_HEX8 ( 0xAB, h.extra[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 0xCD, h.extra[1] );
    TEST_ASSERT_EQUAL_HEX16 ( 0x000D, h.fsize );
    TEST_ASSERT_EQUAL_HEX16 ( 0x2000, h.fstrt );
    TEST_ASSERT_EQUAL_HEX16 ( 0x2001, h.fexec );
    TEST_ASSERT_EQUAL_MEMORY ( raw + 0x01, h.fname, 17 );
    TEST_ASSERT_EQUAL_MEMORY ( raw + 0x1A, h.cmnt, QD_HEADER_CMNT_SIZE );

    uint8_t back[QD_HEADER_SIZE];
    qd_file_header_encode ( &h, back );
    TEST_ASSERT_EQUAL_MEMORY ( raw, back, QD_HEADER_SIZE );
}


/** @brief Převod MZF <-> QD: typy jako monitor QX, bajty 12h a 13h nulové, komentář 38 B. */
static void test_file_header_mzf ( void ) {
    st_MZF_HEADER mzf;
    memset ( &mzf, 0, sizeof ( mzf ) );
    mzf.ftype = 0x05;
    memcpy ( mzf.fname.name, "PROG", 4 );
    mzf.fname.name[4] = 0x0D;
    mzf.fname.terminator = 0x0D;
    mzf.fsize = 0x1234;
    mzf.fstrt = 0x1200;
    mzf.fexec = 0x1300;
    for ( int i = 0; i < MZF_CMNT_LENGTH; i++ ) mzf.cmnt[i] = ( uint8_t ) i;

    st_QD_FILE_HEADER h;
    qd_file_header_from_mzf ( &mzf, QD_CONV_ROM_TYPES, &h );
    TEST_ASSERT_EQUAL_HEX8 ( 0x02, h.ftype );
    qd_file_header_from_mzf ( &mzf, QD_CONV_PLAIN, &h );
    TEST_ASSERT_EQUAL_HEX8 ( 0x05, h.ftype );
    mzf.ftype = 0x04;
    qd_file_header_from_mzf ( &mzf, QD_CONV_ROM_TYPES, &h );
    TEST_ASSERT_EQUAL_HEX8 ( 0x03, h.ftype );
    mzf.ftype = 0x01;
    qd_file_header_from_mzf ( &mzf, QD_CONV_ROM_TYPES, &h );
    TEST_ASSERT_EQUAL_HEX8 ( 0x01, h.ftype );

    TEST_ASSERT_EQUAL_HEX8 ( 0x00, h.extra[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, h.extra[1] );
    TEST_ASSERT_EQUAL_HEX16 ( 0x1234, h.fsize );
    TEST_ASSERT_EQUAL_HEX16 ( 0x1200, h.fstrt );
    TEST_ASSERT_EQUAL_HEX16 ( 0x1300, h.fexec );
    TEST_ASSERT_EQUAL_MEMORY ( &mzf.fname, h.fname, 17 );
    TEST_ASSERT_EQUAL_MEMORY ( mzf.cmnt, h.cmnt, QD_HEADER_CMNT_SIZE );

    st_MZF_HEADER back;
    qd_file_header_to_mzf ( &h, &back );
    TEST_ASSERT_EQUAL_HEX8 ( 0x01, back.ftype );
    TEST_ASSERT_EQUAL_HEX16 ( 0x1234, back.fsize );
    TEST_ASSERT_EQUAL_MEMORY ( mzf.cmnt, back.cmnt, QD_HEADER_CMNT_SIZE );
    for ( int i = QD_HEADER_CMNT_SIZE; i < MZF_CMNT_LENGTH; i++ ) TEST_ASSERT_EQUAL_HEX8 ( 0, back.cmnt[i] );
}


/* ========================================================================
 * MZQ: nový obraz
 * ======================================================================== */

/** @brief Naformátovaný MZQ odpovídá zápisu formátování ROM MZ-800 (E0). */
static void test_mzq_formatted ( void ) {
    st_QD_IMAGE img;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_MZQ, img.format );
    TEST_ASSERT_EQUAL_UINT32 ( QD_MZQ_FORMATTED_SIZE, img.size );

    const uint8_t head[14] = { 0x00, 0x16, 0x16, 0xA5, 0x00, 'C', 'R', 'C', 0x00, 0x16, 0x16, 0xA5, 0x55, 0xAA };
    TEST_ASSERT_EQUAL_MEMORY ( head, img.data, sizeof ( head ) );
    const uint8_t tail[4] = { 0x55, 'C', 'R', 'C' };
    TEST_ASSERT_EQUAL_MEMORY ( tail, img.data + img.size - 4, sizeof ( tail ) );
    TEST_ASSERT_EQUAL_UINT32 ( 61453, img.size - 1 );

    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
    TEST_ASSERT_TRUE ( l.has_count );
    TEST_ASSERT_EQUAL_UINT8 ( 0, l.count );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_PATTERN, l.blocks[1].kind );
    TEST_ASSERT_EQUAL_UINT32 ( QD_FORMAT_PATTERN_SIZE, l.blocks[1].payload_size );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_TEXT, l.blocks[1].tail );
    qd_layout_free ( &l );

    st_QD_CHECK c;
    int over;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_check ( &img, &c, &over ) );
    TEST_ASSERT_EQUAL_INT ( 0, over );
    TEST_ASSERT_EQUAL_UINT32 ( 0, c.n_files );
    TEST_ASSERT_EQUAL_UINT32 ( 1, c.extra_blocks );
    qd_image_free ( &img );
}


/** @brief Nenaformátovaný MZQ: nuly, bez bloku s počtem, kontrola selže. */
static void test_mzq_blank ( void ) {
    st_QD_IMAGE img;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_blank ( &img, QD_MZQ_MAX_SIZE ) );
    TEST_ASSERT_EQUAL_UINT32 ( 82958, img.size );
    for ( uint32_t i = 0; i < img.size; i++ ) TEST_ASSERT_EQUAL_HEX8 ( 0, img.data[i] );
    st_QD_CHECK c;
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_mzq_check ( &img, &c, NULL ) );
    TEST_ASSERT_FALSE ( c.has_count );
    TEST_ASSERT_EQUAL_UINT32 ( 0, c.n_blocks );
    qd_image_free ( &img );

    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_mzq_new_blank ( &img, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_mzq_new_blank ( &img, QD_MZQ_MAX_SIZE + 1 ) );
}


/* ========================================================================
 * Rozbor a kontrola stopy
 * ======================================================================== */

/** @brief MZQ se dvěma soubory: přesné rozložení bloků a kontrola. */
static void test_mzq_two_files ( void ) {
    st_QD_IMAGE img;
    build_two_files ( QD_FORMAT_MZQ, &img );
    /* počet 8 + (4 + 3 + 64 + 3) * 2 + (4 + 3 + 10 + 3) + (4 + 3 + 4 + 3) */
    TEST_ASSERT_EQUAL_UINT32 ( 8 + 74 * 2 + 20 + 14, img.size );

    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, l.n_blocks );
    TEST_ASSERT_EQUAL_UINT8 ( 4, l.count );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_HEADER, l.blocks[1].kind );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_BODY, l.blocks[2].kind );
    TEST_ASSERT_EQUAL_UINT32 ( 10, l.blocks[2].payload_size );
    TEST_ASSERT_EQUAL_UINT32 ( 8 + 74 + 7, l.blocks[2].payload_offset );
    TEST_ASSERT_EQUAL_UINT32 ( 4, l.blocks[4].payload_size );
    /* tělo končící 16h 16h: konec bloku se bere podle délky, ne podle synchronizace */
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_TEXT, l.blocks[4].tail );
    for ( uint32_t i = 0; i < l.n_blocks; i++ ) {
        TEST_ASSERT_TRUE ( l.blocks[i].gap_clean );
        TEST_ASSERT_EQUAL_HEX8 ( QD_MARKER, l.blocks[i].marker );
    };

    st_QD_FILE_HEADER h;
    qd_file_header_decode ( img.data + l.blocks[3].payload_offset, &h );
    TEST_ASSERT_EQUAL_HEX16 ( 0x2001, h.fexec );
    TEST_ASSERT_EQUAL_MEMORY ( "BB\r", h.fname, 3 );
    qd_layout_free ( &l );

    st_QD_CHECK c;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_check ( &img, &c, NULL ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, c.n_files );
    TEST_ASSERT_EQUAL_UINT32 ( 0, c.extra_blocks );
    qd_image_free ( &img );
}


/** @brief QDF se dvěma soubory: kanonické mezery, CRC sedí, velikost stopy. */
static void test_qdf_two_files ( void ) {
    st_QD_IMAGE img;
    build_two_files ( QD_FORMAT_QDF, &img );
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_QDF, img.format );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, img.size );
    TEST_ASSERT_EQUAL_MEMORY ( "-QD format-\xFF\xFF\xFF\xFF\xFF", img.data, 16 );

    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, l.n_blocks );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_TRACK_SIZE, l.track_size );
    TEST_ASSERT_EQUAL_UINT32 ( QD_GAP_FIRST, l.blocks[0].sync_offset );
    TEST_ASSERT_EQUAL_UINT32 ( QD_GAP_FIRST + QD_SYNC_BEFORE, l.blocks[0].marker_offset );
    TEST_ASSERT_EQUAL_UINT32 ( QD_SYNC_AFTER, l.blocks[0].post_sync );
    TEST_ASSERT_EQUAL_UINT32 ( QD_GAP_SECOND, l.blocks[1].sync_offset - l.blocks[1].gap_start );
    TEST_ASSERT_EQUAL_UINT32 ( QD_GAP_OTHER, l.blocks[2].sync_offset - l.blocks[2].gap_start );
    for ( uint32_t i = 0; i < l.n_blocks; i++ ) TEST_ASSERT_EQUAL_INT ( QD_TAIL_CRC_OK, l.blocks[i].tail );
    qd_layout_free ( &l );
    qd_image_free ( &img );
}


/** @brief Vadný konec bloku: MZQ bez textu `CRC`, QDF s poškozeným CRC. */
static void test_bad_tails ( void ) {
    st_QD_IMAGE img;
    st_QD_CHECK c;
    st_QD_LAYOUT l;

    build_two_files ( QD_FORMAT_MZQ, &img );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    img.data[l.blocks[2].tail_offset + 1] = 'X';
    qd_layout_free ( &l );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_mzq_check ( &img, &c, NULL ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, c.bad_tails );
    qd_image_free ( &img );

    build_two_files ( QD_FORMAT_QDF, &img );
    uint32_t tsize;
    uint8_t *t = qd_image_track ( &img, &tsize );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, tsize, QD_FORMAT_QDF, &l ) );
    t[l.blocks[2].payload_offset] ^= 0x01;
    qd_layout_free ( &l );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, tsize, QD_FORMAT_QDF, &l ) );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_CRC_BAD, l.blocks[2].tail );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_BODY, l.blocks[2].kind );
    TEST_ASSERT_EQUAL_INT ( 0, qd_layout_check ( &l, &c ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, c.bad_tails );
    qd_layout_free ( &l );
    qd_image_free ( &img );
}


/** @brief Zbytek starého záznamu: bloky přes vzor po formátování (jako po QS v E0). */
static void test_mzq_over_pattern ( void ) {
    st_QD_IMAGE fmt, two;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &fmt ) );
    build_two_files ( QD_FORMAT_MZQ, &two );
    /* nové bloky přepíšou začátek, zbytek vzoru zůstane */
    memcpy ( fmt.data, two.data, two.size );

    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &fmt, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, l.n_blocks );
    TEST_ASSERT_FALSE ( l.truncated );
    qd_layout_free ( &l );

    st_QD_CHECK c;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_check ( &fmt, &c, NULL ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, c.n_files );
    qd_image_free ( &fmt );
    qd_image_free ( &two );
}


/** @brief Značka 01h a blok s počtem jako na disku Batten Tanuki; neznámé tělo najde CRC. */
static void test_qdf_raw_block ( void ) {
    uint8_t body[300];
    for ( unsigned i = 0; i < sizeof ( body ); i++ ) body[i] = ( uint8_t ) ( i * 7 + 3 );
    body[0] = 0x01;  /* příznak 01h, délka z dalších dvou bajtů nesedí */
    body[1] = 0xFF;
    body[2] = 0xFF;

    st_QD_WRITER w;
    st_QD_IMAGE img;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_QDF, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_count ( &w, 0x01, 0x0A ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_raw ( &w, 0x01, body, sizeof ( body ) ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &img ) );

    uint32_t tsize;
    uint8_t *t = qd_image_track ( &img, &tsize );
    /* blok s počtem: 01 0A a CRC 81 97 */
    const uint8_t cnt[4] = { 0x01, 0x0A, 0x81, 0x97 };
    TEST_ASSERT_EQUAL_MEMORY ( cnt, t + QD_GAP_FIRST + QD_SYNC_BEFORE, 4 );

    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, tsize, QD_FORMAT_QDF, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_CRC_OK, l.blocks[0].tail );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_RAW, l.blocks[1].kind );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_CRC_OK, l.blocks[1].tail );
    TEST_ASSERT_EQUAL_UINT32 ( sizeof ( body ), l.blocks[1].payload_size );
    TEST_ASSERT_EQUAL_HEX8 ( 0x01, l.blocks[1].marker );

    st_QD_CHECK c;
    qd_layout_check ( &l, &c );
    TEST_ASSERT_EQUAL_UINT32 ( 2, c.nonstd_markers );
    TEST_ASSERT_EQUAL_UINT32 ( 9, c.missing_blocks );
    qd_layout_free ( &l );
    qd_image_free ( &img );
}


/** @brief Počet 0FFh a platné bloky za rozsahem počtu (chráněné disky). */
static void test_count_and_extra ( void ) {
    uint8_t hdr[QD_HEADER_SIZE];
    uint8_t body[3] = { 1, 2, 3 };
    st_QD_WRITER w;
    st_QD_IMAGE img;
    st_QD_LAYOUT l;
    st_QD_CHECK c;

    /* počet 2, ale tři soubory: poslední dva bloky jsou navíc */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_MZQ, 0 ) );
    qd_writer_count ( &w, QD_MARKER, 2 );
    make_header ( hdr, 1, "A", 3, 0x1200, 0x1200 );
    for ( int f = 0; f < 3; f++ ) {
        qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) );
        qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, body, sizeof ( body ) );
    };
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    TEST_ASSERT_EQUAL_INT ( 1, qd_layout_check ( &l, &c ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, c.n_files );
    TEST_ASSERT_EQUAL_UINT32 ( 4, c.extra_blocks );
    qd_layout_free ( &l );

    /* vadný konec za rozsahem počtu není problém, v rozsahu ano */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    uint32_t extra_tail = l.blocks[6].tail_offset;
    uint32_t in_range_tail = l.blocks[2].tail_offset;
    img.data[extra_tail] = 'X';
    qd_layout_free ( &l );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    TEST_ASSERT_EQUAL_INT ( 1, qd_layout_check ( &l, &c ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, c.bad_tails );
    TEST_ASSERT_EQUAL_UINT32 ( 1, c.extra_bad_tails );
    qd_layout_free ( &l );
    img.data[in_range_tail] = 'X';
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    TEST_ASSERT_EQUAL_INT ( 0, qd_layout_check ( &l, &c ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, c.bad_tails );
    qd_layout_free ( &l );
    img.data[in_range_tail] = 'C';
    img.data[extra_tail] = 'C';

    /* počet 0FFh: chybí bloky do počtu */
    uint32_t cnt_off = 4;
    TEST_ASSERT_EQUAL_HEX8 ( 2, img.data[cnt_off] );
    img.data[cnt_off] = 0xFF;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    TEST_ASSERT_EQUAL_INT ( 0, qd_layout_check ( &l, &c ) );
    TEST_ASSERT_EQUAL_UINT8 ( 0xFF, c.count );
    TEST_ASSERT_TRUE ( c.count_odd );
    TEST_ASSERT_EQUAL_UINT32 ( 3, c.n_files );
    TEST_ASSERT_EQUAL_UINT32 ( 255 - 6, c.missing_blocks );
    qd_layout_free ( &l );
    qd_image_free ( &img );
}


/** @brief Blok přes konec stopy a stopa končící uprostřed synchronizace. */
static void test_truncated ( void ) {
    st_QD_IMAGE img;
    build_two_files ( QD_FORMAT_MZQ, &img );
    uint32_t cut = img.size - 6;

    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( img.data, cut, QD_FORMAT_MZQ, &l ) );
    TEST_ASSERT_TRUE ( l.truncated );
    TEST_ASSERT_EQUAL_UINT32 ( 5, l.n_blocks );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_MISSING, l.blocks[4].tail );
    TEST_ASSERT_EQUAL_UINT32 ( cut, l.blocks[4].end );
    TEST_ASSERT_TRUE ( l.blocks[4].payload_offset + l.blocks[4].payload_size <= cut );
    st_QD_CHECK c;
    TEST_ASSERT_EQUAL_INT ( 0, qd_layout_check ( &l, &c ) );
    qd_layout_free ( &l );

    /* jen 00 16 16: žádný blok */
    const uint8_t sync_only[3] = { 0x00, 0x16, 0x16 };
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( sync_only, 3, QD_FORMAT_MZQ, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, l.n_blocks );
    qd_layout_free ( &l );

    /* 00 16 16 A5 05: blok bez délky */
    const uint8_t short_blk[9] = { 0x00, 0x16, 0x16, 0xA5, 0x00, 'C', 'R', 'C', 0x00 };
    uint8_t buf[14];
    memcpy ( buf, short_blk, 8 );
    memcpy ( buf + 8, "\x00\x16\x16\xA5\x05\x01", 6 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( buf, sizeof ( buf ), QD_FORMAT_MZQ, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
    TEST_ASSERT_TRUE ( l.truncated );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_MISSING, l.blocks[1].tail );
    qd_layout_free ( &l );
    qd_image_free ( &img );
}


/** @brief Nečistá mezera: zbytek dat před synchronizací se počítá, blok se najde. */
static void test_dirty_gap ( void ) {
    st_QD_IMAGE img;
    build_two_files ( QD_FORMAT_MZQ, &img );
    uint8_t *buf = malloc ( img.size + 5 );
    TEST_ASSERT_NOT_NULL ( buf );
    memcpy ( buf, "\x55\xAA\x55\x43\x52", 5 );
    memcpy ( buf + 5, img.data, img.size );

    st_QD_LAYOUT l;
    st_QD_CHECK c;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( buf, img.size + 5, QD_FORMAT_MZQ, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, l.n_blocks );
    TEST_ASSERT_FALSE ( l.blocks[0].gap_clean );
    TEST_ASSERT_EQUAL_INT ( 1, qd_layout_check ( &l, &c ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, c.dirty_gaps );
    qd_layout_free ( &l );
    free ( buf );
    qd_image_free ( &img );
}


/* ========================================================================
 * Zapisovač
 * ======================================================================== */

/** @brief Meze zapisovače: délka bloku, mez souboru, QDF přes stopu, doplnění MZQ. */
static void test_writer_limits ( void ) {
    st_QD_WRITER w;
    st_QD_IMAGE img;

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_MZQ, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_LIMIT, qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, NULL, 0x10000 ) );
    /* po první chybě další zápisy nic nedělají a finish vrátí tutéž chybu */
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_LIMIT, qd_writer_count ( &w, QD_MARKER, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_LIMIT, qd_writer_finish ( &w, 0, &img ) );
    TEST_ASSERT_NULL ( img.data );
    TEST_ASSERT_NULL ( w.data );

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_MZQ, 20 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_count ( &w, QD_MARKER, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_SPACE, qd_writer_pattern ( &w, QD_MARKER, 20 ) );
    qd_writer_free ( &w );

    /* QDF: vzor 0EFFFh se do stopy vejde, dva ne */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_QDF, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_count ( &w, QD_MARKER, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_pattern ( &w, QD_MARKER, QD_FORMAT_PATTERN_SIZE ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_SPACE, qd_writer_pattern ( &w, QD_MARKER, QD_FORMAT_PATTERN_SIZE ) );
    qd_writer_free ( &w );

    /* MZQ doplněný nulami */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_MZQ, 0 ) );
    qd_writer_count ( &w, QD_MARKER, 0 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 100, &img ) );
    TEST_ASSERT_EQUAL_UINT32 ( 100, img.size );
    TEST_ASSERT_EQUAL_HEX8 ( 0, img.data[99] );
    qd_image_free ( &img );

    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_writer_begin ( &w, QD_FORMAT_UNKNOWN, 0 ) );
    qd_writer_free ( NULL );
}


/** @brief Naformátovaný QDF: vzor s CRC, které samo vypadá jako vzor, najde správný konec. */
static void test_qdf_formatted_pattern ( void ) {
    st_QD_WRITER w;
    st_QD_IMAGE img;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_QDF, 0 ) );
    qd_writer_count ( &w, QD_MARKER, 0 );
    qd_writer_pattern ( &w, QD_MARKER, QD_FORMAT_PATTERN_SIZE );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &img ) );

    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_PATTERN, l.blocks[1].kind );
    TEST_ASSERT_EQUAL_UINT32 ( QD_FORMAT_PATTERN_SIZE, l.blocks[1].payload_size );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_CRC_OK, l.blocks[1].tail );
    qd_layout_free ( &l );
    qd_image_free ( &img );

    /* krátké vzory všech délek 2 až 40: konec vždy přesně */
    for ( uint32_t len = 2; len <= 40; len++ ) {
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_QDF, 0 ) );
        qd_writer_count ( &w, QD_MARKER, 0 );
        qd_writer_pattern ( &w, QD_MARKER, len );
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &img ) );
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &l ) );
        TEST_ASSERT_EQUAL_UINT32 ( len, l.blocks[1].payload_size );
        TEST_ASSERT_EQUAL_INT ( QD_TAIL_CRC_OK, l.blocks[1].tail );
        qd_layout_free ( &l );
        qd_image_free ( &img );
    };
}


/* ========================================================================
 * Načtení a uložení přes handler
 * ======================================================================== */

/** @brief MZQ přes paměťový handler: uložení, načtení, odmítnutí QDF. */
static void test_mzq_load_save ( void ) {
    st_HANDLER h;
    memset ( &h, 0, sizeof ( h ) );
    memory_driver_init ();
    TEST_ASSERT_NOT_NULL ( generic_driver_open_memory ( &h, &g_memory_driver_realloc, 16 ) );

    st_QD_IMAGE img, back;
    build_two_files ( QD_FORMAT_MZQ, &img );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_save ( &img, &h ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_load ( &back, &h ) );
    TEST_ASSERT_EQUAL_UINT32 ( img.size, back.size );
    TEST_ASSERT_EQUAL_MEMORY ( img.data, back.data, img.size );
    qd_image_free ( &back );
    qd_image_free ( &img );

    build_two_files ( QD_FORMAT_QDF, &img );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_mzq_save ( &img, &h ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_save ( &img, &h ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_mzq_load ( &back, &h ) );
    TEST_ASSERT_NULL ( back.data );
    qd_image_free ( &img );
    generic_driver_close ( &h );
}


/* ========================================================================
 * QDF a převody (E2)
 * ======================================================================== */

/** @brief Nový QDF: prázdný (jen nuly) a naformátovaný (stejné bloky jako naformátovaný MZQ). */
static void test_qdf_new ( void ) {
    st_QD_IMAGE img, mzq, fmt_mzq;
    st_QD_QDF_CHECK c;

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_new_blank ( &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_QDF, img.format );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, img.size );
    TEST_ASSERT_EQUAL_MEMORY ( "-QD format-\xFF\xFF\xFF\xFF\xFF", img.data, 16 );
    for ( uint32_t i = QD_QDF_HEADER_SIZE; i < img.size; i++ ) TEST_ASSERT_EQUAL_HEX8 ( 0, img.data[i] );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_qdf_check ( &img, &c ) );
    TEST_ASSERT_FALSE ( c.layout.has_count );
    TEST_ASSERT_FALSE ( c.size_nonstd );
    TEST_ASSERT_FALSE ( c.header_nonstd );
    qd_image_free ( &img );

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_new_formatted ( &img ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, img.size );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_check ( &img, &c ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, c.layout.n_blocks );
    TEST_ASSERT_EQUAL_UINT32 ( 0, c.stray_bytes );
    /* blok s počtem: 4826 nul, 10 x 16h, A5 00 a CRC */
    uint32_t tsize;
    uint8_t *t = qd_image_track ( &img, &tsize );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, t[QD_GAP_FIRST - 1] );
    TEST_ASSERT_EQUAL_HEX8 ( QD_SYNC, t[QD_GAP_FIRST] );
    TEST_ASSERT_EQUAL_HEX8 ( QD_MARKER, t[QD_GAP_FIRST + QD_SYNC_BEFORE] );
    uint16_t crc = qd_crc16 ( t + QD_GAP_FIRST + QD_SYNC_BEFORE, 2 );
    TEST_ASSERT_EQUAL_HEX8 ( ( uint8_t ) crc, t[QD_GAP_FIRST + QD_SYNC_BEFORE + 2] );
    TEST_ASSERT_EQUAL_HEX8 ( ( uint8_t ) ( crc >> 8 ), t[QD_GAP_FIRST + QD_SYNC_BEFORE + 3] );

    /* převod na MZQ dá přesně naformátovaný MZQ */
    st_QD_CONV_REPORT r;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_to_mzq ( &img, 0, &mzq, &r ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &fmt_mzq ) );
    TEST_ASSERT_EQUAL_UINT32 ( fmt_mzq.size, mzq.size );
    TEST_ASSERT_EQUAL_MEMORY ( fmt_mzq.data, mzq.data, mzq.size );
    TEST_ASSERT_EQUAL_INT ( 0, qd_conv_report_lossy ( &r ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, r.blocks_out );

    /* a naformátovaný MZQ na QDF dá přesně naformátovaný QDF */
    st_QD_IMAGE back;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_from_mzq ( &fmt_mzq, &back, &r ) );
    TEST_ASSERT_EQUAL_UINT32 ( img.size, back.size );
    TEST_ASSERT_EQUAL_MEMORY ( img.data, back.data, img.size );
    qd_image_free ( &back );
    qd_image_free ( &fmt_mzq );
    qd_image_free ( &mzq );
    qd_image_free ( &img );
}


/** @brief Kontrola QDF: nestandardní délka, rezerva hlavičky, data mimo bloky. */
static void test_qdf_check ( void ) {
    st_QD_IMAGE img, big;
    st_QD_QDF_CHECK c;
    build_two_files ( QD_FORMAT_QDF, &img );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_check ( &img, &c ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, c.layout.n_files );

    /* zbytek vzoru za posledním blokem a bajt v mezeře */
    uint32_t tsize;
    uint8_t *t = qd_image_track ( &img, &tsize );
    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, tsize, QD_FORMAT_QDF, &l ) );
    uint32_t after = l.blocks[4].end + l.blocks[4].post_sync;
    TEST_ASSERT_EQUAL_UINT32 ( l.blocks[4].end + QD_SYNC_AFTER, after );
    for ( uint32_t i = 0; i < 10; i++ ) t[after + 100 + i] = ( i & 1 ) ? 0xAA : 0x55;
    t[l.blocks[2].gap_start + 5] = 0x42;
    TEST_ASSERT_EQUAL_UINT32 ( 11, qd_layout_stray_bytes ( t, &l ) );
    qd_layout_free ( &l );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_check ( &img, &c ) );
    TEST_ASSERT_EQUAL_UINT32 ( 11, c.stray_bytes );
    TEST_ASSERT_EQUAL_UINT32 ( 1, c.layout.dirty_gaps );

    /* rezerva hlavičky jen hlášena */
    img.data[15] = 0x00;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_check ( &img, &c ) );
    TEST_ASSERT_TRUE ( c.header_nonstd );

    /* delší soubor (jako obraz 82 816 B v atlasu) je problém */
    uint8_t *buf = calloc ( img.size + 880, 1 );
    TEST_ASSERT_NOT_NULL ( buf );
    memcpy ( buf, img.data, img.size );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_from_buffer ( &big, QD_FORMAT_UNKNOWN, buf, img.size + 880 ) );
    free ( buf );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_qdf_check ( &big, &c ) );
    TEST_ASSERT_TRUE ( c.size_nonstd );
    TEST_ASSERT_EQUAL_UINT32 ( 2, c.layout.n_files );
    qd_image_free ( &big );

    /* MZQ není QDF */
    st_QD_IMAGE mzq;
    build_two_files ( QD_FORMAT_MZQ, &mzq );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_qdf_check ( &mzq, &c ) );
    qd_image_free ( &mzq );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_qdf_check ( NULL, &c ) );
    qd_image_free ( &img );
}


/** @brief Zápis bloku do stopy na místě: přesné bajty, okolí beze změny, meze. */
static void test_qdf_put_block ( void ) {
    uint8_t track[600];
    memset ( track, 0xEE, sizeof ( track ) );
    const uint8_t data[5] = { 1, 2, 3, 4, 5 };
    uint32_t end;

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_put_block ( track, sizeof ( track ), 10, 20, QD_MARKER, QD_FLAG_BODY, data, 5, &end ) );
    TEST_ASSERT_EQUAL_UINT32 ( 10 + 20 + QD_SYNC_BEFORE + 1 + 3 + 5 + 2 + QD_SYNC_AFTER, end );
    TEST_ASSERT_EQUAL_HEX8 ( 0xEE, track[9] );
    TEST_ASSERT_EQUAL_HEX8 ( 0xEE, track[end] );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, track[10] );
    TEST_ASSERT_EQUAL_HEX8 ( QD_SYNC, track[30] );
    const uint8_t blk[9] = { 0xA5, 0x05, 0x05, 0x00, 1, 2, 3, 4, 5 };
    TEST_ASSERT_EQUAL_MEMORY ( blk, track + 30 + QD_SYNC_BEFORE, sizeof ( blk ) );
    uint16_t crc = qd_crc16 ( blk, sizeof ( blk ) );
    TEST_ASSERT_EQUAL_HEX8 ( ( uint8_t ) crc, track[30 + QD_SYNC_BEFORE + 9] );
    TEST_ASSERT_EQUAL_HEX8 ( ( uint8_t ) ( crc >> 8 ), track[30 + QD_SYNC_BEFORE + 10] );
    TEST_ASSERT_EQUAL_HEX8 ( QD_SYNC, track[end - 1] );

    /* blok, který se nevejde, nezapíše nic */
    uint8_t copy[600];
    memcpy ( copy, track, sizeof ( track ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_SPACE, qd_qdf_put_block ( track, sizeof ( track ), end, 600, QD_MARKER, QD_FLAG_BODY, data, 5, &end ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, end );
    TEST_ASSERT_EQUAL_MEMORY ( copy, track, sizeof ( track ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_SPACE, qd_qdf_put_raw ( track, sizeof ( track ), 601, 0, QD_MARKER, data, 1, NULL ) );
    /* přesně do konce stopy se vejde */
    uint32_t exact = sizeof ( track ) - ( QD_SYNC_BEFORE + 1 + 1 + 2 + QD_SYNC_AFTER );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_put_raw ( track, sizeof ( track ), exact, 0, QD_MARKER, data, 1, &end ) );
    TEST_ASSERT_EQUAL_UINT32 ( sizeof ( track ), end );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_LIMIT, qd_qdf_put_block ( track, sizeof ( track ), 0, 0, QD_MARKER, QD_FLAG_BODY, data, 0x10000, NULL ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_qdf_put_raw ( NULL, 10, 0, 0, QD_MARKER, NULL, 0, NULL ) );

    /* bloky zapsané do prázdné stopy obrazu rozbor najde */
    st_QD_IMAGE img;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_new_blank ( &img ) );
    uint32_t tsize;
    uint8_t *t = qd_image_track ( &img, &tsize );
    uint8_t cnt = 2;
    uint8_t hdr[QD_HEADER_SIZE];
    make_header ( hdr, 0x01, "PUT", 5, 0x1200, 0x1200 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_put_raw ( t, tsize, 0, qd_gap_before ( 0 ), QD_MARKER, &cnt, 1, &end ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_put_block ( t, tsize, end, qd_gap_before ( 1 ), QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ), &end ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_put_block ( t, tsize, end, qd_gap_before ( 2 ), QD_MARKER, QD_FLAG_BODY, data, 5, &end ) );
    st_QD_QDF_CHECK c;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_check ( &img, &c ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, c.layout.n_files );

    /* stejné bloky ze zapisovače dají tutéž stopu */
    st_QD_WRITER w;
    st_QD_IMAGE ref;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_QDF, 0 ) );
    qd_writer_count ( &w, QD_MARKER, 2 );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, data, 5 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &ref ) );
    TEST_ASSERT_EQUAL_MEMORY ( ref.data, img.data, img.size );
    qd_image_free ( &ref );
    qd_image_free ( &img );
}


/** @brief Převody QDF <-> MZQ se dvěma soubory: výsledek přesně jako ze zapisovače. */
static void test_convert_two_files ( void ) {
    st_QD_IMAGE qdf, mzq, out;
    st_QD_CONV_REPORT r;
    build_two_files ( QD_FORMAT_QDF, &qdf );
    build_two_files ( QD_FORMAT_MZQ, &mzq );

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_to_mzq ( &qdf, 0, &out, &r ) );
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_MZQ, out.format );
    TEST_ASSERT_EQUAL_UINT32 ( mzq.size, out.size );
    TEST_ASSERT_EQUAL_MEMORY ( mzq.data, out.data, mzq.size );
    TEST_ASSERT_EQUAL_UINT32 ( 5, r.blocks_in );
    TEST_ASSERT_EQUAL_UINT32 ( 5, r.blocks_out );
    TEST_ASSERT_EQUAL_UINT32 ( 0, r.stray_bytes );
    TEST_ASSERT_EQUAL_INT ( 0, qd_conv_report_lossy ( &r ) );
    qd_image_free ( &out );

    /* doplnění nulami */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_to_mzq ( &qdf, QD_MZQ_FORMATTED_SIZE, &out, &r ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_MZQ_FORMATTED_SIZE, out.size );
    TEST_ASSERT_EQUAL_MEMORY ( mzq.data, out.data, mzq.size );
    qd_image_free ( &out );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_qdf_to_mzq ( &qdf, QD_MZQ_MAX_SIZE + 1, &out, &r ) );

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_from_mzq ( &mzq, &out, &r ) );
    TEST_ASSERT_EQUAL_INT ( QD_FORMAT_QDF, out.format );
    TEST_ASSERT_EQUAL_UINT32 ( qdf.size, out.size );
    TEST_ASSERT_EQUAL_MEMORY ( qdf.data, out.data, qdf.size );
    TEST_ASSERT_EQUAL_INT ( 0, qd_conv_report_lossy ( &r ) );
    qd_image_free ( &out );

    /* špatný formát zdroje */
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_qdf_to_mzq ( &mzq, 0, &out, &r ) );
    TEST_ASSERT_NULL ( out.data );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_qdf_from_mzq ( &qdf, &out, &r ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_qdf_from_mzq ( NULL, &out, &r ) );
    TEST_ASSERT_EQUAL_INT ( -1, qd_conv_report_lossy ( NULL ) );
    qd_image_free ( &qdf );
    qd_image_free ( &mzq );
}


/** @brief QDF -> MZQ se ztrátou: vadné CRC, useknutý poslední blok, data mimo bloky. */
static void test_convert_lossy ( void ) {
    st_QD_IMAGE qdf, out;
    st_QD_CONV_REPORT r;
    build_two_files ( QD_FORMAT_QDF, &qdf );
    uint32_t tsize;
    uint8_t *t = qd_image_track ( &qdf, &tsize );
    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, tsize, QD_FORMAT_QDF, &l ) );
    t[l.blocks[2].tail_offset] ^= 0xFF;                     /* vadné CRC těla */
    t[l.blocks[3].gap_start + 1] = 0x77;                    /* bajt v mezeře */
    uint32_t junk = tsize - 12;                             /* useknutý blok na konci stopy */
    memcpy ( t + junk, "\x16\x16\xA5\x05\xFF\x00\x01\x02\x03\x04\x05\x06", 12 );

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_to_mzq ( &qdf, 0, &out, &r ) );
    TEST_ASSERT_EQUAL_UINT32 ( 6, r.blocks_in );
    TEST_ASSERT_EQUAL_UINT32 ( 5, r.blocks_out );
    TEST_ASSERT_EQUAL_UINT32 ( 0, r.dropped );
    TEST_ASSERT_EQUAL_UINT32 ( 1, r.extra_dropped );    /* za rozsahem počtu 4 */
    TEST_ASSERT_EQUAL_UINT32 ( 1, r.bad_tails );
    TEST_ASSERT_EQUAL_UINT32 ( 0, r.extra_bad_tails );
    TEST_ASSERT_EQUAL_UINT32 ( 1, r.stray_bytes );
    TEST_ASSERT_FALSE ( r.layout_differs );
    TEST_ASSERT_EQUAL_INT ( 1, qd_conv_report_lossy ( &r ) );

    /* ve výsledku má tělo platný konec */
    st_QD_CHECK c;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_check ( &out, &c, NULL ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, c.n_files );
    qd_image_free ( &out );

    /* jen zbytky za rozsahem počtu: převod není ztrátový */
    t[l.blocks[2].tail_offset] ^= 0xFF;
    t[l.blocks[3].gap_start + 1] = 0x00;
    memcpy ( t + junk, "\x00\x00\x00\x16\x16\x06\x00\x00\x00\x00\x00\x00", 12 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_to_mzq ( &qdf, 0, &out, &r ) );
    TEST_ASSERT_EQUAL_UINT32 ( 6, r.blocks_out );
    TEST_ASSERT_EQUAL_UINT32 ( 0, r.bad_tails );
    TEST_ASSERT_EQUAL_UINT32 ( 1, r.extra_bad_tails );
    TEST_ASSERT_EQUAL_INT ( 0, qd_conv_report_lossy ( &r ) );
    qd_image_free ( &out );

    /* useknuté tělo v rozsahu počtu: stopa končí uprostřed posledního těla */
    st_QD_IMAGE cut;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_from_buffer ( &cut, QD_FORMAT_QDF, qdf.data, QD_QDF_HEADER_SIZE + l.blocks[4].payload_offset + 2 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_to_mzq ( &cut, 0, &out, &r ) );
    TEST_ASSERT_EQUAL_UINT32 ( 4, r.blocks_out );
    TEST_ASSERT_EQUAL_UINT32 ( 1, r.dropped );
    TEST_ASSERT_EQUAL_INT ( 1, qd_conv_report_lossy ( &r ) );
    qd_image_free ( &out );
    qd_image_free ( &cut );
    qd_layout_free ( &l );
    qd_image_free ( &qdf );
}


/** @brief Synchronizace bez bloku (16h a za nimi nuly) blok nezačíná; skutečný blok z nul ano. */
static void test_sync_stub ( void ) {
    st_QD_IMAGE img;
    st_QD_LAYOUT l;
    build_two_files ( QD_FORMAT_QDF, &img );
    uint32_t tsize;
    uint8_t *t = qd_image_track ( &img, &tsize );
    /* zbytek přerušeného zápisu na konci stopy (jako HP_A.qdf, offset 69 132) */
    memcpy ( t + 69132, "\x16\x16\x16", 3 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, tsize, QD_FORMAT_QDF, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, l.n_blocks );
    TEST_ASSERT_EQUAL_UINT32 ( 3, qd_layout_stray_bytes ( t, &l ) );
    qd_layout_free ( &l );
    /* na samém konci stopy */
    memcpy ( t + tsize - 4, "\x16\x16\x00\x00", 4 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, tsize, QD_FORMAT_QDF, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, l.n_blocks );
    TEST_ASSERT_FALSE ( l.truncated );
    qd_layout_free ( &l );
    qd_image_free ( &img );

    /* prázdná stopa se zbytkem synchronizace nemá blok s počtem */
    const uint8_t stub[12] = { 0, 0, 0x16, 0x16, 0x16, 0, 0, 0, 0, 0, 0, 0 };
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( stub, sizeof ( stub ), QD_FORMAT_QDF, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, l.n_blocks );
    TEST_ASSERT_FALSE ( l.has_count );
    qd_layout_free ( &l );

    /* blok z nul se 16h za CRC je skutečný blok (značka 00h, příznak 00h, délka 0, CRC 0000h) */
    uint8_t zb[19] = { 0x16, 0x16, 0xA5, 0x00, 0, 0, 0x16, 0x16, 0x00, 0x16, 0x16, 0, 0, 0, 0, 0, 0, 0x16, 0x16 };
    uint16_t crc = qd_crc16 ( zb + 2, 2 );
    zb[4] = ( uint8_t ) crc;
    zb[5] = ( uint8_t ) ( crc >> 8 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( zb, sizeof ( zb ), QD_FORMAT_QDF, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, l.blocks[1].marker );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_DATA, l.blocks[1].kind );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_CRC_OK, l.blocks[1].tail );
    qd_layout_free ( &l );

    /* MZQ: blok z nul s textem CRC zůstane blokem */
    const uint8_t mzq_zero[16] = { 0x00, 0x16, 0x16, 0xA5, 0x00, 'C', 'R', 'C', 0x00, 0x16, 0x16, 0x00, 0x00, 0x00, 0x00, 'C' };
    uint8_t mz[18];
    memcpy ( mz, mzq_zero, sizeof ( mzq_zero ) );
    mz[16] = 'R';
    mz[17] = 'C';
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( mz, sizeof ( mz ), QD_FORMAT_MZQ, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_TEXT, l.blocks[1].tail );
    qd_layout_free ( &l );
}


/** @brief Surový blok (značka 01h) projde převodem oběma směry beze změny. */
static void test_convert_raw ( void ) {
    uint8_t body[300];
    for ( unsigned i = 0; i < sizeof ( body ); i++ ) body[i] = ( uint8_t ) ( i * 7 + 3 );
    body[0] = 0x01;
    body[1] = 0xFF;
    body[2] = 0xFF;

    st_QD_WRITER w;
    st_QD_IMAGE qdf, mzq, back;
    st_QD_CONV_REPORT r;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_QDF, 0 ) );
    qd_writer_count ( &w, 0x01, 0x0A );
    qd_writer_raw ( &w, 0x01, body, sizeof ( body ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &qdf ) );

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_to_mzq ( &qdf, 0, &mzq, &r ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, r.raw_blocks );
    TEST_ASSERT_FALSE ( r.layout_differs );
    TEST_ASSERT_EQUAL_INT ( 0, qd_conv_report_lossy ( &r ) );

    /* v MZQ se surový blok najde podle textu CRC */
    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &mzq, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_RAW, l.blocks[1].kind );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_TEXT, l.blocks[1].tail );
    TEST_ASSERT_EQUAL_UINT32 ( sizeof ( body ), l.blocks[1].payload_size );
    qd_layout_free ( &l );

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_from_mzq ( &mzq, &back, &r ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, r.raw_blocks );
    TEST_ASSERT_EQUAL_MEMORY ( qdf.data, back.data, qdf.size );
    qd_image_free ( &back );
    qd_image_free ( &mzq );

    /* text CRC a 00h uvnitř těla: MZQ by blok ukončil dřív, převod to pozná */
    memcpy ( body + 100, "CRC\0", 4 );
    qd_image_free ( &qdf );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_QDF, 0 ) );
    qd_writer_count ( &w, 0x01, 0x0A );
    qd_writer_raw ( &w, 0x01, body, sizeof ( body ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &qdf ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_to_mzq ( &qdf, 0, &mzq, &r ) );
    TEST_ASSERT_TRUE ( r.layout_differs );
    TEST_ASSERT_EQUAL_INT ( 1, qd_conv_report_lossy ( &r ) );
    qd_image_free ( &mzq );
    qd_image_free ( &qdf );
}


/** @brief Surový blok v QDF se uzná jen s 16h nebo koncem stopy za CRC (jinak nahodilá shoda v nulách). */
static void test_qdf_raw_needs_sync ( void ) {
    uint8_t body[40];
    for ( unsigned i = 0; i < sizeof ( body ); i++ ) body[i] = ( uint8_t ) ( 0x30 + i );
    body[1] = 0xFF;  /* délka 0FFFFh: konec podle délky nesedí */
    body[2] = 0xFF;
    st_QD_IMAGE img;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_new_blank ( &img ) );
    uint32_t tsize, end;
    uint8_t *t = qd_image_track ( &img, &tsize );
    uint8_t cnt = 0;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_put_raw ( t, tsize, 0, qd_gap_before ( 0 ), 0x01, &cnt, 1, &end ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_put_raw ( t, tsize, end, qd_gap_before ( 1 ), 0x01, body, sizeof ( body ), &end ) );

    st_QD_LAYOUT l;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, tsize, QD_FORMAT_QDF, &l ) );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_RAW, l.blocks[1].kind );
    qd_layout_free ( &l );

    /* bez 16h za CRC: surový konec se neuzná, zůstane blok s délkou a vadným CRC.
     * Za CRC musí být nenulový bajt: data i s vlastním CRC dají stav CRC 0
     * a v samých nulách za nimi by pak CRC sedělo na každém místě. */
    memset ( t + end - QD_SYNC_AFTER, 0x00, QD_SYNC_AFTER );
    t[end - QD_SYNC_AFTER] = 0x99;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, tsize, QD_FORMAT_QDF, &l ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
    TEST_ASSERT_EQUAL_INT ( QD_BLOCK_DATA, l.blocks[1].kind );
    TEST_ASSERT_EQUAL_INT ( QD_TAIL_CRC_BAD, l.blocks[1].tail );
    TEST_ASSERT_EQUAL_UINT32 ( 0xFFFF, l.blocks[1].payload_size );
    qd_layout_free ( &l );
    qd_image_free ( &img );
}


/** @brief MZQ -> QDF: bloky, které se do stopy nevejdou, a QDF přes handler. */
static void test_convert_no_space_and_io ( void ) {
    st_QD_WRITER w;
    st_QD_IMAGE mzq, qdf, back;
    st_QD_CONV_REPORT r;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_MZQ, 0 ) );
    qd_writer_count ( &w, QD_MARKER, 0 );
    qd_writer_pattern ( &w, QD_MARKER, QD_FORMAT_PATTERN_SIZE );
    qd_writer_pattern ( &w, QD_MARKER, 20000 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &mzq ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_SPACE, qd_qdf_from_mzq ( &mzq, &qdf, &r ) );
    TEST_ASSERT_NULL ( qdf.data );
    qd_image_free ( &mzq );

    st_HANDLER h;
    memset ( &h, 0, sizeof ( h ) );
    memory_driver_init ();
    TEST_ASSERT_NOT_NULL ( generic_driver_open_memory ( &h, &g_memory_driver_realloc, 16 ) );
    build_two_files ( QD_FORMAT_QDF, &qdf );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_save ( &qdf, &h ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_load ( &back, &h ) );
    TEST_ASSERT_EQUAL_UINT32 ( qdf.size, back.size );
    TEST_ASSERT_EQUAL_MEMORY ( qdf.data, back.data, qdf.size );
    qd_image_free ( &back );

    build_two_files ( QD_FORMAT_MZQ, &mzq );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_qdf_save ( &mzq, &h ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_save ( &mzq, &h ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_FORMAT, qd_qdf_load ( &back, &h ) );
    TEST_ASSERT_NULL ( back.data );
    qd_image_free ( &mzq );
    qd_image_free ( &qdf );
    generic_driver_close ( &h );
}



/* ========================================================================
 * Soubory na disku (qd_dir)
 * ======================================================================== */

/**
 * @brief Hlavička souboru "AAA" tak, jak ji v E0 zapsal monitor QS
 *        (`work/e0/02-one-file.mzq`, offset 0Fh; za 0Dh zbytek řádku).
 */
static const uint8_t e0_hdr_aaa[QD_HEADER_SIZE] = {
    0x01, 0x41, 0x41, 0x41, 0x0D, 0xB0, 0xA1, 0xB3, 0x92, 0x3F, 0x20, 0x41, 0x41, 0x41, 0x0D, 0x0D,
    0x0D, 0x0D, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x20, 0x00, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

/** @brief Hlavička souboru "BB" z E0 (`work/e0/03-two-files.mzq`, offset 6Dh). */
static const uint8_t e0_hdr_bb[QD_HEADER_SIZE] = {
    0x01, 0x42, 0x42, 0x0D, 0x92, 0xB0, 0xA1, 0xB3, 0x92, 0x3F, 0x20, 0x42, 0x42, 0x0D, 0x0D, 0x0D,
    0x0D, 0x0D, 0x00, 0x00, 0x04, 0x00, 0x00, 0x20, 0x01, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

/**
 * @brief Začátek obrazu `work/e0/03-two-files.mzq` (0BEh B): blok s počtem 4
 *        a dva soubory zapsané monitorem QS na naformátovaný disk. Za nimi
 *        je v obrazu do konce beze změny obsah naformátovaného disku.
 */
static const uint8_t e0_two_files_prefix[0xBE] = {
    0x00, 0x16, 0x16, 0xA5, 0x04, 0x43, 0x52, 0x43, 0x00, 0x16, 0x16, 0xA5, 0x00, 0x40, 0x00, 0x01,
    0x41, 0x41, 0x41, 0x0D, 0xB0, 0xA1, 0xB3, 0x92, 0x3F, 0x20, 0x41, 0x41, 0x41, 0x0D, 0x0D, 0x0D,
    0x0D, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x20, 0x00, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x43,
    0x52, 0x43, 0x00, 0x16, 0x16, 0xA5, 0x05, 0x0A, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
    0x88, 0x99, 0xAA, 0x43, 0x52, 0x43, 0x00, 0x16, 0x16, 0xA5, 0x00, 0x40, 0x00, 0x01, 0x42, 0x42,
    0x0D, 0x92, 0xB0, 0xA1, 0xB3, 0x92, 0x3F, 0x20, 0x42, 0x42, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x00,
    0x00, 0x04, 0x00, 0x00, 0x20, 0x01, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x43, 0x52, 0x43,
    0x00, 0x16, 0x16, 0xA5, 0x05, 0x04, 0x00, 0x11, 0x22, 0x33, 0x44, 0x43, 0x52, 0x43
};

/** @brief Tělo souboru "AAA" z E0 */
static const uint8_t e0_body_aaa[10] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA };

/** @brief Tělo souboru "BB" z E0 */
static const uint8_t e0_body_bb[4] = { 0x11, 0x22, 0x33, 0x44 };


/**
 * @brief Přidá soubor s hlavičkou ve tvaru 64 B z disku.
 * @param img Obraz.
 * @param raw 64 B hlavičky.
 * @param body Tělo.
 * @param len Délka těla.
 * @param limit Mez MZQ.
 * @param opts Volby.
 * @return Výsledek qd_dir_add().
 */
static en_QD_ERROR add_raw ( st_QD_IMAGE *img, const uint8_t *raw, const uint8_t *body, uint32_t len, uint32_t limit, unsigned opts ) {
    st_QD_FILE_HEADER h;
    qd_file_header_decode ( raw, &h );
    return qd_dir_add ( img, &h, body, len, limit, opts );
}


/**
 * @brief Přidá soubor se jménem `name`, typem 01h a tělem `len` bajtů hodnoty `fill`.
 * @param img Obraz.
 * @param name Jméno.
 * @param len Délka těla (smí být i nad 0FFFFh, pak se čeká chyba).
 * @param fill Hodnota bajtů těla.
 * @param limit Mez MZQ.
 * @param opts Volby.
 * @return Výsledek qd_dir_add().
 */
static en_QD_ERROR add_named ( st_QD_IMAGE *img, const char *name, uint32_t len, uint8_t fill, uint32_t limit, unsigned opts ) {
    uint8_t raw[QD_HEADER_SIZE];
    make_header ( raw, 0x01, name, ( uint16_t ) len, 0x1200, 0x1200 );
    uint8_t *body = malloc ( len ? len : 1 );
    TEST_ASSERT_NOT_NULL ( body );
    memset ( body, fill, len );
    st_QD_FILE_HEADER h;
    qd_file_header_decode ( raw, &h );
    en_QD_ERROR err = qd_dir_add ( img, &h, body, len, limit, opts );
    free ( body );
    return err;
}


/**
 * @brief Složí obraz zapisovačem: blok s počtem, soubory se jmény z `names`
 *        (tělo 3 B), volitelně surový blok za soubory.
 * @param format Formát.
 * @param names Jména souborů.
 * @param n Počet souborů.
 * @param raw_marker Značka surového bloku za soubory (0 = bez něj).
 * @param pad_to Doplnění MZQ.
 * @param img Výstup.
 */
static void build_files ( en_QD_FORMAT format, const char * const *names, uint32_t n, uint8_t raw_marker, uint32_t pad_to, st_QD_IMAGE *img ) {
    st_QD_WRITER w;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, format, 0 ) );
    qd_writer_count ( &w, QD_MARKER, ( uint8_t ) ( 2 * n ) );
    for ( uint32_t i = 0; i < n; i++ ) {
        uint8_t hdr[QD_HEADER_SIZE];
        uint8_t body[3] = { ( uint8_t ) names[i][0], ( uint8_t ) names[i][1], 0x5A };
        make_header ( hdr, 0x01, names[i], sizeof ( body ), 0x1200, 0x1200 );
        qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) );
        qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, body, sizeof ( body ) );
    };
    if ( raw_marker ) {
        uint8_t raw[40];
        for ( uint32_t i = 0; i < sizeof ( raw ); i++ ) raw[i] = ( uint8_t ) ( 0xF3 + i );
        qd_writer_raw ( &w, raw_marker, raw, sizeof ( raw ) );
    };
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, pad_to, img ) );
}


/**
 * @brief Ověří neporušený rozsah počtu, počet souborů a chráněných bloků.
 * @param img Obraz.
 * @param files Očekávaný počet souborů.
 * @param prot Očekávaný počet chráněných bloků.
 */
static void assert_dir_ok ( const st_QD_IMAGE *img, uint32_t files, uint32_t prot ) {
    st_QD_DIR d;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( img, &d ) );
    TEST_ASSERT_EQUAL_UINT32 ( files, d.n_entries );
    TEST_ASSERT_EQUAL_UINT32 ( 2 * files, d.layout.count );
    TEST_ASSERT_EQUAL_UINT32 ( prot, d.n_protected );
    TEST_ASSERT_EQUAL_INT ( 0, d.count_invalid );
    TEST_ASSERT_EQUAL_UINT32 ( 0, d.check.bad_tails );
    TEST_ASSERT_EQUAL_UINT32 ( 0, d.check.bad_pairs );
    for ( uint32_t i = 0; i < d.n_entries; i++ ) TEST_ASSERT_EQUAL_UINT16 ( 0, d.entries[i].flags );
    qd_dir_close ( &d );
}


/** @brief Přidání na naformátovaný MZQ dá bajt po bajtu obraz, který zapsal monitor QS (E0). */
static void test_dir_add_like_rom ( void ) {
    st_QD_IMAGE img, fmt;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &fmt ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &img ) );

    TEST_ASSERT_EQUAL_INT ( QD_OK, add_raw ( &img, e0_hdr_aaa, e0_body_aaa, sizeof ( e0_body_aaa ), 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, add_raw ( &img, e0_hdr_bb, e0_body_bb, sizeof ( e0_body_bb ), 0, 0 ) );
    TEST_ASSERT_EQUAL_UINT32 ( fmt.size, img.size );
    TEST_ASSERT_EQUAL_MEMORY ( e0_two_files_prefix, img.data, sizeof ( e0_two_files_prefix ) );
    TEST_ASSERT_EQUAL_MEMORY ( fmt.data + sizeof ( e0_two_files_prefix ), img.data + sizeof ( e0_two_files_prefix ),
                               fmt.size - sizeof ( e0_two_files_prefix ) );

    /* výpis a čtení */
    st_QD_DIR d;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &d ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, d.n_entries );
    TEST_ASSERT_EQUAL_UINT32 ( 0, d.n_protected );
    TEST_ASSERT_EQUAL_UINT16 ( 0, d.entries[0].flags );
    TEST_ASSERT_EQUAL_UINT16 ( 0, d.entries[1].flags );
    TEST_ASSERT_EQUAL_UINT16 ( 4, d.entries[1].hdr.fsize );
    TEST_ASSERT_EQUAL_HEX16 ( 0x2001, d.entries[1].hdr.fexec );
    const uint8_t bb[17] = { 0x42, 0x42, 0x0D, 0xFF };
    const uint8_t cc[17] = { 0x43, 0x0D };
    TEST_ASSERT_EQUAL_INT ( 1, qd_dir_find ( &d, bb ) );
    TEST_ASSERT_EQUAL_INT ( -1, qd_dir_find ( &d, cc ) );
    const uint8_t *data;
    uint32_t len;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_body ( &img, &d, 0, &data, &len ) );
    TEST_ASSERT_EQUAL_UINT32 ( sizeof ( e0_body_aaa ), len );
    TEST_ASSERT_EQUAL_MEMORY ( e0_body_aaa, data, len );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NOT_FOUND, qd_dir_body ( &img, &d, 2, &data, &len ) );
    st_MZF *m;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_read_mzf ( &img, &d, 1, &m ) );
    TEST_ASSERT_EQUAL_UINT8 ( 0x01, m->header.ftype );
    TEST_ASSERT_EQUAL_MEMORY ( e0_hdr_bb + 1, &m->header.fname, 17 );
    TEST_ASSERT_EQUAL_UINT16 ( 4, m->header.fsize );
    TEST_ASSERT_EQUAL_HEX16 ( 0x2000, m->header.fstrt );
    TEST_ASSERT_EQUAL_UINT32 ( 4, m->body_size );
    TEST_ASSERT_EQUAL_MEMORY ( e0_body_bb, m->body, 4 );
    qd_dir_close ( &d );

    /* MZF zpět na disk: shodné jméno se odmítne, s povolením projde */
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_EXISTS, qd_dir_add_mzf ( &img, m, QD_CONV_PLAIN, 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_add_mzf ( &img, m, QD_CONV_PLAIN, 0, QD_DIR_OPT_ALLOW_DUP ) );
    assert_dir_ok ( &img, 3, 0 );
    m->body_size = 3;
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_dir_add_mzf ( &img, m, QD_CONV_PLAIN, 0, QD_DIR_OPT_ALLOW_DUP ) );
    mzf_free ( m );

    qd_image_free ( &img );
    qd_image_free ( &fmt );
}


/** @brief Přidání do QDF: kanonické mezery, výsledek jako zapisovač; zbytek vzoru za soubory. */
static void test_dir_add_qdf ( void ) {
    st_QD_IMAGE img, ref;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_new_formatted ( &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, add_raw ( &img, e0_hdr_aaa, e0_body_aaa, sizeof ( e0_body_aaa ), 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, add_raw ( &img, e0_hdr_bb, e0_body_bb, sizeof ( e0_body_bb ), 0, 0 ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, img.size );

    st_QD_WRITER w;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_begin ( &w, QD_FORMAT_QDF, 0 ) );
    qd_writer_count ( &w, QD_MARKER, 4 );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, e0_hdr_aaa, QD_HEADER_SIZE );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, e0_body_aaa, sizeof ( e0_body_aaa ) );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, e0_hdr_bb, QD_HEADER_SIZE );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, e0_body_bb, sizeof ( e0_body_bb ) );
    uint32_t files_end = w.size;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &ref ) );
    TEST_ASSERT_EQUAL_MEMORY ( ref.data, img.data, files_end );

    /* za soubory zůstal zbytek vzoru (bez synchronizace) */
    st_QD_LAYOUT lay;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &lay ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, lay.n_blocks );
    TEST_ASSERT_TRUE ( qd_layout_stray_bytes ( qd_image_track ( &img, NULL ), &lay ) > 50000 );
    qd_layout_free ( &lay );
    assert_dir_ok ( &img, 2, 0 );
    qd_image_free ( &ref );
    qd_image_free ( &img );
}


/** @brief Smazání: výsledek je stejný jako disk zapsaný jen se zbylými soubory. */
static void test_dir_delete ( void ) {
    static const char * const all[3] = { "ONE", "TWO", "THREE" };
    static const char * const no_one[2] = { "TWO", "THREE" };
    static const char * const no_two[2] = { "ONE", "THREE" };
    static const char * const no_three[2] = { "ONE", "TWO" };
    const char * const *exp[3] = { no_one, no_two, no_three };
    const en_QD_FORMAT fmts[2] = { QD_FORMAT_MZQ, QD_FORMAT_QDF };
    for ( int f = 0; f < 2; f++ ) {
        uint32_t pad = ( fmts[f] == QD_FORMAT_MZQ ) ? QD_MZQ_MAX_SIZE : 0;
        for ( uint32_t del = 0; del < 3; del++ ) {
            st_QD_IMAGE img, ref;
            build_files ( fmts[f], all, 3, 0, pad, &img );
            build_files ( fmts[f], exp[del], 2, 0, pad, &ref );
            TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_delete ( &img, del ) );
            TEST_ASSERT_EQUAL_UINT32 ( ref.size, img.size );
            TEST_ASSERT_EQUAL_MEMORY ( ref.data, img.data, ref.size );
            qd_image_free ( &ref );
            qd_image_free ( &img );
        };
        st_QD_IMAGE img;
        build_files ( fmts[f], all, 1, 0, pad, &img );
        TEST_ASSERT_EQUAL_INT ( QD_ERROR_NOT_FOUND, qd_dir_delete ( &img, 1 ) );
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_delete ( &img, 0 ) );
        assert_dir_ok ( &img, 0, 0 );
        TEST_ASSERT_EQUAL_INT ( QD_ERROR_NOT_FOUND, qd_dir_delete ( &img, 0 ) );
        qd_image_free ( &img );
    };
}


/** @brief Smazání se zbytkem vzoru (MZQ) a s chráněným blokem za soubory (QDF). */
static void test_dir_delete_keeps_rest ( void ) {
    /* MZQ: zbytek vzoru se posune o délku smazaného souboru, délka obrazu zůstane */
    st_QD_IMAGE img;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, add_named ( &img, "A", 100, 0x11, 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, add_named ( &img, "B", 50, 0x22, 0, 0 ) );
    uint32_t size = img.size;
    TEST_ASSERT_EQUAL_MEMORY ( "CRC", img.data + QD_MZQ_FORMATTED_SIZE - 3, 3 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_delete ( &img, 0 ) );
    TEST_ASSERT_EQUAL_UINT32 ( size, img.size );
    assert_dir_ok ( &img, 1, 0 );
    uint32_t shift = ( QD_DIR_MZQ_BLOCK_OVERHEAD + QD_HEADER_SIZE ) + ( QD_DIR_MZQ_BLOCK_OVERHEAD + 100 );
    TEST_ASSERT_EQUAL_MEMORY ( "CRC", img.data + QD_MZQ_FORMATTED_SIZE - 3 - shift, 3 );
    for ( uint32_t k = QD_MZQ_FORMATTED_SIZE - shift; k < img.size; k++ ) TEST_ASSERT_EQUAL_HEX8 ( 0, img.data[k] );
    qd_image_free ( &img );

    /* QDF: chráněný blok za soubory zůstane na místě, uvolněný úsek je nulový */
    static const char * const names[2] = { "ONE", "TWO" };
    build_files ( QD_FORMAT_QDF, names, 2, 0x01, 0, &img );
    st_QD_LAYOUT before;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &before ) );
    TEST_ASSERT_EQUAL_UINT32 ( 6, before.n_blocks );
    st_QD_BLOCK prot = before.blocks[5];
    uint32_t old_end = before.blocks[4].end + before.blocks[4].post_sync;
    qd_layout_free ( &before );
    uint8_t saved[50];
    memcpy ( saved, qd_image_track ( &img, NULL ) + prot.marker_offset, sizeof ( saved ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_delete ( &img, 0 ) );
    assert_dir_ok ( &img, 1, 1 );
    st_QD_LAYOUT after;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &after ) );
    TEST_ASSERT_EQUAL_UINT32 ( 4, after.n_blocks );
    TEST_ASSERT_EQUAL_UINT32 ( prot.marker_offset, after.blocks[3].marker_offset );
    const uint8_t *t = qd_image_track ( &img, NULL );
    TEST_ASSERT_EQUAL_MEMORY ( saved, t + prot.marker_offset, sizeof ( saved ) );
    for ( uint32_t k = after.blocks[2].end + after.blocks[2].post_sync; k < old_end; k++ ) TEST_ASSERT_EQUAL_HEX8 ( 0, t[k] );
    qd_layout_free ( &after );
    qd_image_free ( &img );
}


/** @brief Chráněný blok za soubory: přidání ho bez volby nepřepíše, setřesení ho bez volby nezahodí. */
static void test_dir_protected ( void ) {
    static const char * const names[1] = { "ONE" };
    const en_QD_FORMAT fmts[2] = { QD_FORMAT_MZQ, QD_FORMAT_QDF };
    for ( int f = 0; f < 2; f++ ) {
        uint32_t pad = ( fmts[f] == QD_FORMAT_MZQ ) ? QD_MZQ_MAX_SIZE : 0;
        st_QD_IMAGE img;
        build_files ( fmts[f], names, 1, 0x01, pad, &img );
        assert_dir_ok ( &img, 1, 1 );

        st_QD_DIR_SPACE s;
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_space ( &img, 0, &s ) );
        TEST_ASSERT_EQUAL_INT ( 1, s.blocked );
        TEST_ASSERT_EQUAL_INT ( 0, s.fits );

        st_QD_IMAGE copy;
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_from_buffer ( &copy, fmts[f], img.data, img.size ) );
        TEST_ASSERT_EQUAL_INT ( QD_ERROR_PROTECTED, add_named ( &img, "TWO", 1, 0, 0, 0 ) );
        TEST_ASSERT_EQUAL_MEMORY ( copy.data, img.data, img.size );
        TEST_ASSERT_EQUAL_INT ( QD_ERROR_PROTECTED, qd_dir_compact ( &img, 0 ) );
        TEST_ASSERT_EQUAL_MEMORY ( copy.data, img.data, img.size );

        /* setřesení s volbou chráněný blok zachová za soubory (tady beze změny) */
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_compact ( &img, QD_DIR_OPT_FORCE ) );
        TEST_ASSERT_EQUAL_UINT32 ( copy.size, img.size );
        TEST_ASSERT_EQUAL_MEMORY ( copy.data, img.data, img.size );

        /* přidání s volbou blok přepíše */
        TEST_ASSERT_EQUAL_INT ( QD_OK, add_named ( &img, "TWO", 1, 0, 0, QD_DIR_OPT_FORCE ) );
        assert_dir_ok ( &img, 2, 0 );
        qd_image_free ( &copy );
        qd_image_free ( &img );
    };
}


/** @brief Přejmenování a změna hlavičky na místě (QDF i s CRC), shodná jména. */
static void test_dir_rename ( void ) {
    static const char * const names[2] = { "ONE", "TWO" };
    const en_QD_FORMAT fmts[2] = { QD_FORMAT_MZQ, QD_FORMAT_QDF };
    for ( int f = 0; f < 2; f++ ) {
        st_QD_IMAGE img;
        build_files ( fmts[f], names, 2, 0, 0, &img );
        uint32_t size = img.size;
        const uint8_t two[17] = { 'T', 'W', 'O', 0x0D };
        const uint8_t new_name[17] = { 'N', 'E', 'W', 0x0D, 0x20, 0x20 };
        TEST_ASSERT_EQUAL_INT ( QD_ERROR_EXISTS, qd_dir_rename ( &img, 0, two, 0 ) );
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_rename ( &img, 1, two, 0 ) );
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_rename ( &img, 0, new_name, 0 ) );
        TEST_ASSERT_EQUAL_INT ( QD_ERROR_NOT_FOUND, qd_dir_rename ( &img, 2, new_name, 0 ) );
        TEST_ASSERT_EQUAL_UINT32 ( size, img.size );
        assert_dir_ok ( &img, 2, 0 );

        st_QD_DIR d;
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &d ) );
        TEST_ASSERT_EQUAL_MEMORY ( new_name, d.entries[0].hdr.fname, 17 );
        TEST_ASSERT_EQUAL_INT ( 0, qd_dir_find ( &d, new_name ) );
        st_QD_FILE_HEADER h = d.entries[1].hdr;
        qd_dir_close ( &d );

        h.fstrt = 0x3000;
        h.fexec = 0x3003;
        h.ftype = 0x05;
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_set_header ( &img, 1, &h, 0 ) );
        memcpy ( h.fname, new_name, 17 );
        TEST_ASSERT_EQUAL_INT ( QD_ERROR_EXISTS, qd_dir_set_header ( &img, 1, &h, 0 ) );
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_set_header ( &img, 1, &h, QD_DIR_OPT_ALLOW_DUP ) );
        h.fsize = 99;
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_set_header ( &img, 1, &h, QD_DIR_OPT_ALLOW_DUP ) );
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &d ) );
        TEST_ASSERT_EQUAL_HEX16 ( 0x3003, d.entries[1].hdr.fexec );
        TEST_ASSERT_EQUAL_UINT8 ( 0x05, d.entries[1].hdr.ftype );
        TEST_ASSERT_EQUAL_UINT16 ( QD_DIR_F_SIZE_MISMATCH, d.entries[1].flags );
        TEST_ASSERT_EQUAL_UINT32 ( 0, d.check.bad_tails );
        /* MZF dostane délku těla, ne velikost z hlavičky */
        st_MZF *m;
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_read_mzf ( &img, &d, 1, &m ) );
        TEST_ASSERT_EQUAL_UINT16 ( 3, m->header.fsize );
        mzf_free ( m );
        qd_dir_close ( &d );
        qd_image_free ( &img );
    };
}


/** @brief Disky, které upravit nejde: bez počtu, počet 0FFh, lichý počet, useknutý blok. */
static void test_dir_damaged ( void ) {
    st_QD_IMAGE img;
    st_QD_DIR d;
    st_QD_DIR_SPACE s;

    /* prázdný disk bez bloku s počtem */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_blank ( &img, 1000 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &d ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, d.n_entries );
    qd_dir_close ( &d );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_COUNT, add_named ( &img, "X", 1, 0, 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_COUNT, qd_dir_space ( &img, 0, &s ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_COUNT, qd_dir_delete ( &img, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_COUNT, qd_dir_compact ( &img, 0 ) );
    /* formátování z něj udělá použitelný disk... */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_format ( &img ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_MZQ_FORMATTED_SIZE, img.size );
    assert_dir_ok ( &img, 0, 0 );
    qd_image_free ( &img );
    /* ... a delší obraz nezkrátí */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_blank ( &img, QD_MZQ_MAX_SIZE ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_format ( &img ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_MZQ_MAX_SIZE, img.size );
    qd_image_free ( &img );

    /* počet 0FFh (chráněné disky): výpis dvojic, úpravy ne */
    st_QD_WRITER w;
    uint8_t hdr[QD_HEADER_SIZE];
    uint8_t body[2] = { 1, 2 };
    make_header ( hdr, 0x01, "P", 2, 0, 0 );
    qd_writer_begin ( &w, QD_FORMAT_QDF, 0 );
    qd_writer_count ( &w, QD_MARKER, 0xFF );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, body, sizeof ( body ) );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &d ) );
    TEST_ASSERT_EQUAL_INT ( 1, d.count_invalid );
    TEST_ASSERT_EQUAL_UINT32 ( 2, d.n_entries );
    TEST_ASSERT_EQUAL_UINT16 ( 0, d.entries[0].flags );
    TEST_ASSERT_EQUAL_UINT16 ( QD_DIR_F_BODY_MISSING, d.entries[1].flags );
    st_MZF *m;
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, qd_dir_read_mzf ( &img, &d, 1, &m ) );
    TEST_ASSERT_NULL ( m );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_read_mzf ( &img, &d, 0, &m ) );
    mzf_free ( m );
    qd_dir_close ( &d );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, add_named ( &img, "X", 1, 0, 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, qd_dir_delete ( &img, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, qd_dir_rename ( &img, 0, hdr + 1, QD_DIR_OPT_ALLOW_DUP ) );
    qd_image_free ( &img );

    /* lichý počet 3 */
    qd_writer_begin ( &w, QD_FORMAT_MZQ, 0 );
    qd_writer_count ( &w, QD_MARKER, 3 );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, body, sizeof ( body ) );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, add_named ( &img, "X", 1, 0, 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, qd_dir_compact ( &img, 0 ) );
    qd_image_free ( &img );

    /* useknutý poslední soubor v rozsahu počtu */
    static const char * const names[2] = { "ONE", "TWO" };
    build_files ( QD_FORMAT_MZQ, names, 2, 0, 0, &img );
    img.size -= 4;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &d ) );
    TEST_ASSERT_EQUAL_UINT16 ( QD_DIR_F_BODY_TAIL | QD_DIR_F_SIZE_MISMATCH, d.entries[1].flags );
    qd_dir_close ( &d );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, add_named ( &img, "X", 1, 0, 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, qd_dir_delete ( &img, 0 ) );
    qd_image_free ( &img );

    /* NULL */
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_dir_open ( NULL, &d ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_dir_open ( &img, NULL ) );
    TEST_ASSERT_EQUAL_INT ( -1, qd_dir_find ( NULL, hdr ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_dir_add ( NULL, NULL, NULL, 0, 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_ARG, qd_dir_format ( NULL ) );
    qd_dir_close ( NULL );
}


/** @brief Neznámý blok mezi soubory (v rozsahu počtu): výpis ho označí, smazání jiného souboru ho zachová. */
static void test_dir_unknown_between ( void ) {
    st_QD_WRITER w;
    uint8_t hdr[QD_HEADER_SIZE];
    uint8_t body[3] = { 7, 8, 9 };
    uint8_t raw[20];
    for ( uint32_t i = 0; i < sizeof ( raw ); i++ ) raw[i] = ( uint8_t ) ( 0x80 + i );
    qd_writer_begin ( &w, QD_FORMAT_QDF, 0 );
    qd_writer_count ( &w, QD_MARKER, 4 );
    make_header ( hdr, 0x01, "ONE", 3, 0, 0 );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr, sizeof ( hdr ) );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, body, sizeof ( body ) );
    qd_writer_raw ( &w, 0x01, raw, sizeof ( raw ) );
    qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, body, sizeof ( body ) );
    st_QD_IMAGE img;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_writer_finish ( &w, 0, &img ) );

    st_QD_DIR d;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &d ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, d.n_entries );
    TEST_ASSERT_EQUAL_UINT16 ( QD_DIR_F_HEADER_KIND, d.entries[1].flags );
    st_MZF *m;
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, qd_dir_read_mzf ( &img, &d, 1, &m ) );
    qd_dir_close ( &d );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_DAMAGED, qd_dir_rename ( &img, 1, hdr + 1, 0 ) );

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_delete ( &img, 0 ) );
    st_QD_LAYOUT lay;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &lay ) );
    TEST_ASSERT_EQUAL_UINT8 ( 2, lay.count );
    TEST_ASSERT_EQUAL_UINT32 ( 3, lay.n_blocks );
    TEST_ASSERT_EQUAL_UINT8 ( 0x01, lay.blocks[1].marker );
    TEST_ASSERT_EQUAL_UINT32 ( sizeof ( raw ), lay.blocks[1].payload_size );
    TEST_ASSERT_EQUAL_MEMORY ( raw, qd_image_track ( &img, NULL ) + lay.blocks[1].payload_offset, sizeof ( raw ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_GAP_SECOND, lay.blocks[1].sync_offset - lay.blocks[1].gap_start );
    qd_layout_free ( &lay );
    qd_image_free ( &img );
}


/** @brief 127 souborů je mez počtu; plný disk; volné místo sedí s tím, co se vejde. */
static void test_dir_full ( void ) {
    st_QD_IMAGE img;
    st_QD_DIR_SPACE s;
    char name[8];

    /* MZQ: 127 prázdných souborů se vejde, 128. ne kvůli počtu */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &img ) );
    for ( int i = 0; i < QD_DIR_FILES_MAX; i++ ) {
        snprintf ( name, sizeof ( name ), "F%03d", i );
        TEST_ASSERT_EQUAL_INT ( QD_OK, add_named ( &img, name, 0, 0, 0, 0 ) );
    };
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_space ( &img, 0, &s ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_DIR_FILES_MAX, s.files );
    TEST_ASSERT_EQUAL_UINT32 ( 0, s.files_left );
    TEST_ASSERT_EQUAL_INT ( 0, s.fits );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_LIMIT, add_named ( &img, "LAST", 0, 0, 0, 0 ) );
    assert_dir_ok ( &img, QD_DIR_FILES_MAX, 0 );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_delete ( &img, 63 ) );
    assert_dir_ok ( &img, QD_DIR_FILES_MAX - 1, 0 );
    qd_image_free ( &img );

    /* naformátovaný MZQ s mezí 61 454 B: největší tělo projde, o bajt větší ne */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_space ( &img, QD_MZQ_FORMATTED_SIZE, &s ) );
    TEST_ASSERT_EQUAL_INT ( 1, s.fits );
    TEST_ASSERT_EQUAL_UINT32 ( QD_MZQ_FORMATTED_SIZE - 8 - 74 - 10, s.max_body );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_SPACE, add_named ( &img, "BIG", s.max_body + 1, 0xE5, QD_MZQ_FORMATTED_SIZE, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, add_named ( &img, "BIG", s.max_body, 0xE5, QD_MZQ_FORMATTED_SIZE, 0 ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_MZQ_FORMATTED_SIZE, img.size );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_space ( &img, QD_MZQ_FORMATTED_SIZE, &s ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, s.free_bytes );
    TEST_ASSERT_EQUAL_INT ( 0, s.fits );
    qd_image_free ( &img );

    /* krátký MZQ se při přidání prodlouží (nejvýš na mez); tělo nad 0FFFFh nejde */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, add_named ( &img, "BIG", 0xFFFF, 0xE5, 0, 0 ) );
    TEST_ASSERT_EQUAL_UINT32 ( 8 + 74 + 10 + 0xFFFF, img.size );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_LIMIT, add_named ( &img, "BIG2", 0x10000, 0, 0, 0 ) );
    qd_image_free ( &img );

    /* QDF: disk se zaplní dřív, než dojde počet; volné místo sedí */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_new_formatted ( &img ) );
    int n = 0;
    for ( ;; ) {
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_space ( &img, 0, &s ) );
        if ( !s.fits ) break;
        uint32_t len = ( s.max_body > 9000 ) ? 9000 : s.max_body;
        snprintf ( name, sizeof ( name ), "Q%03d", n++ );
        TEST_ASSERT_EQUAL_INT ( QD_OK, add_named ( &img, name, len, ( uint8_t ) n, 0, 0 ) );
    };
    TEST_ASSERT_TRUE ( n > 5 );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_SPACE, add_named ( &img, "MORE", 0, 0, 0, 0 ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_QDF_FILE_SIZE, img.size );
    assert_dir_ok ( &img, ( uint32_t ) n, 0 );
    qd_image_free ( &img );
}


/** @brief Přidání do QDF s nestandardním zbytkem stopy: vadný blok a šum za soubory se přepíšou. */
static void test_dir_add_over_junk ( void ) {
    static const char * const names[1] = { "ONE" };
    st_QD_IMAGE img;
    build_files ( QD_FORMAT_QDF, names, 1, 0x06, 0, &img );
    uint8_t *t = qd_image_track ( &img, NULL );
    st_QD_LAYOUT lay;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &lay ) );
    /* surový blok za soubory poškodit (vadné CRC) a za něj dát šum bez 16h */
    t[lay.blocks[3].payload_offset + 2] ^= 0xFF;
    uint32_t junk = lay.blocks[3].end + 100;
    qd_layout_free ( &lay );
    for ( uint32_t k = 0; k < 3000; k++ ) t[junk + k] = ( uint8_t ) ( 0x30 + ( k % 7 ) );

    st_QD_DIR d;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &d ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, d.n_protected );
    qd_dir_close ( &d );
    TEST_ASSERT_EQUAL_INT ( QD_OK, add_named ( &img, "TWO", 2500, 0x77, 0, 0 ) );
    assert_dir_ok ( &img, 2, 0 );
    const uint8_t two[17] = { 'T', 'W', 'O', 0x0D };
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &d ) );
    TEST_ASSERT_EQUAL_INT ( 1, qd_dir_find ( &d, two ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2500, d.entries[1].body_size );
    qd_dir_close ( &d );

    /* setřesení zahodí šum za soubory */
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_compact ( &img, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_scan ( &img, &lay ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, qd_layout_stray_bytes ( qd_image_track ( &img, NULL ), &lay ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, lay.n_blocks );
    qd_layout_free ( &lay );
    assert_dir_ok ( &img, 2, 0 );
    qd_image_free ( &img );
}


/** @brief Formátování QDF zachová 16 B hlavičky; setřesení MZQ zahodí zbytek vzoru za soubory. */
static void test_dir_format_compact ( void ) {
    st_QD_IMAGE img, ref;
    static const char * const names[2] = { "ONE", "TWO" };
    build_files ( QD_FORMAT_QDF, names, 2, 0, 0, &img );
    img.data[15] = 0x00;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_format ( &img ) );
    TEST_ASSERT_EQUAL_HEX8 ( 0x00, img.data[15] );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_new_formatted ( &ref ) );
    TEST_ASSERT_EQUAL_UINT32 ( ref.size, img.size );
    TEST_ASSERT_EQUAL_MEMORY ( ref.data + QD_QDF_HEADER_SIZE, img.data + QD_QDF_HEADER_SIZE, QD_QDF_TRACK_SIZE );
    qd_image_free ( &ref );
    qd_image_free ( &img );

    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_mzq_new_formatted ( &img ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, add_raw ( &img, e0_hdr_aaa, e0_body_aaa, sizeof ( e0_body_aaa ), 0, 0 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_compact ( &img, 0 ) );
    TEST_ASSERT_EQUAL_UINT32 ( QD_MZQ_FORMATTED_SIZE, img.size );
    TEST_ASSERT_EQUAL_HEX8 ( 0x02, img.data[4] );
    TEST_ASSERT_EQUAL_MEMORY ( e0_two_files_prefix + 8, img.data + 8, 0x66 - 8 );
    for ( uint32_t k = 0x66; k < img.size; k++ ) TEST_ASSERT_EQUAL_HEX8 ( 0, img.data[k] );
    assert_dir_ok ( &img, 1, 0 );
    qd_image_free ( &img );
}


/* ========================================================================
 * Blok bez mezery a useknutý začátek stopy (0.4.1)
 * ======================================================================== */

/** @brief Druh konce bloku složeného append_block() */
typedef enum en_TAIL_MODE {
    TAIL_GOOD = 0,      /**< platný konec */
    TAIL_BROKEN         /**< poškozený konec (CRC, text `CRC`) */
} en_TAIL_MODE;


/**
 * @brief Přidá do bufferu bajt opakovaně.
 * @param t Buffer.
 * @param p Pozice (posune se).
 * @param val Hodnota.
 * @param n Počet.
 */
static void append_fill ( uint8_t *t, uint32_t *p, uint8_t val, uint32_t n ) {
    memset ( t + *p, val, n );
    *p += n;
}


/**
 * @brief Přidá do bufferu značku, tělo a konec bloku (bez synchronizace a mezery).
 * @param t Buffer.
 * @param p Pozice (posune se).
 * @param format Formát stopy.
 * @param marker Značka.
 * @param body Vše mezi značkou a koncem.
 * @param len Délka body.
 * @param mode Platný nebo poškozený konec.
 */
static void append_block ( uint8_t *t, uint32_t *p, en_QD_FORMAT format, uint8_t marker, const uint8_t *body, uint32_t len, en_TAIL_MODE mode ) {
    uint32_t m = *p;
    t[( *p )++] = marker;
    memcpy ( t + *p, body, len );
    *p += len;
    if ( format == QD_FORMAT_QDF ) {
        uint16_t crc = qd_crc16 ( t + m, *p - m );
        if ( mode == TAIL_BROKEN ) crc ^= 0x0101;
        t[( *p )++] = ( uint8_t ) crc;
        t[( *p )++] = ( uint8_t ) ( crc >> 8 );
    } else {
        memcpy ( t + *p, ( mode == TAIL_BROKEN ) ? "CXC" : "CRC", 3 );
        *p += 3;
    };
}


/** @brief Přidá blok s počtem (značka 0A5h) */
static void append_count ( uint8_t *t, uint32_t *p, en_QD_FORMAT format, uint8_t count ) {
    append_block ( t, p, format, QD_MARKER, &count, 1, TAIL_GOOD );
}


/** @brief Přidá blok hlavičky souboru (značka 0A5h) */
static void append_header ( uint8_t *t, uint32_t *p, en_QD_FORMAT format, const char *name, uint16_t fsize ) {
    uint8_t b[3 + QD_HEADER_SIZE] = { QD_FLAG_HEADER, QD_HEADER_SIZE, 0 };
    make_header ( b + 3, 1, name, fsize, 0x1200, 0x1200 );
    append_block ( t, p, format, QD_MARKER, b, sizeof ( b ), TAIL_GOOD );
}


/** @brief Přidá blok těla souboru vyplněný znakem (značka 0A5h, nejvýš 200 B) */
static void append_body ( uint8_t *t, uint32_t *p, en_QD_FORMAT format, uint8_t fill, uint8_t len, en_TAIL_MODE mode ) {
    uint8_t b[3 + 200] = { QD_FLAG_BODY, len, 0 };
    memset ( b + 3, fill, len );
    append_block ( t, p, format, QD_MARKER, b, 3u + len, mode );
}


/**
 * @brief Rozebere stopu a ověří invarianty: úseky na sebe navazují a součet
 *        zbylých bajtů odpovídá nenulovým bajtům mimo bloky a jejich 16h.
 * @param t Stopa.
 * @param size Délka.
 * @param format Formát.
 * @param l Výstup (uvolní volající).
 */
static void scan_checked ( const uint8_t *t, uint32_t size, en_QD_FORMAT format, st_QD_LAYOUT *l ) {
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, size, format, l ) );
    uint32_t at = 0, stray = 0;
    for ( uint32_t i = 0; i < l->n_blocks; i++ ) {
        const st_QD_BLOCK *b = &l->blocks[i];
        TEST_ASSERT_EQUAL_UINT32 ( at, b->gap_start );
        TEST_ASSERT_TRUE ( b->gap_start <= b->sync_offset );
        TEST_ASSERT_TRUE ( b->sync_offset + 2 <= b->marker_offset );
        for ( uint32_t k = b->sync_offset; k < b->marker_offset; k++ ) TEST_ASSERT_EQUAL_HEX8 ( QD_SYNC, t[k] );
        uint32_t dirty = 0;
        for ( uint32_t k = at; k < b->sync_offset; k++ ) if ( t[k] ) dirty++;
        TEST_ASSERT_EQUAL_INT ( dirty ? 0 : 1, b->gap_clean );
        stray += dirty;
        at = b->end + b->post_sync;
        TEST_ASSERT_TRUE ( at <= size );
    };
    for ( uint32_t k = at; k < size; k++ ) if ( t[k] ) stray++;
    TEST_ASSERT_EQUAL_UINT32 ( stray, qd_layout_stray_bytes ( t, l ) );
}


/** @brief Ověří, že soubor má očekávané příznaky a obsah samých `fill` (100 B) */
static void check_file ( const st_QD_IMAGE *img, const st_QD_DIR *dir, uint32_t index, uint32_t flags, uint8_t fill ) {
    const uint8_t *data;
    uint32_t len;
    TEST_ASSERT_TRUE ( index < dir->n_entries );
    TEST_ASSERT_EQUAL_HEX32 ( flags, dir->entries[index].flags );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_body ( img, dir, index, &data, &len ) );
    TEST_ASSERT_EQUAL_UINT32 ( 100, len );
    for ( uint32_t k = 0; k < len; k++ ) TEST_ASSERT_EQUAL_HEX8 ( fill, data[k] );
}


/**
 * @brief Blok hned za řadou 16h (bez nul) se najde: čtyři stopy z podnětu
 *        mzdisku, obsah souborů, setřesení, převod a smazání.
 */
static void test_block_without_gap ( void ) {
    static const en_QD_FORMAT fmts[2] = { QD_FORMAT_MZQ, QD_FORMAT_QDF };
    for ( int f = 0; f < 2; f++ ) {
        en_QD_FORMAT fmt = fmts[f];
        uint32_t after = ( fmt == QD_FORMAT_QDF ) ? QD_SYNC_AFTER : 0;
        for ( int variant = 0; variant < 4; variant++ ) {
            /* 0: s mezerou; 1: A bez mezery, B celé; 2: A bez mezery s vadným koncem, jen tělo B; 3: totéž se zdravým A */
            int with_header_b = ( variant < 2 );
            en_TAIL_MODE mode = ( variant == 2 ) ? TAIL_BROKEN : TAIL_GOOD;
            uint8_t buf[2048];
            memset ( buf, 0, sizeof ( buf ) );
            uint32_t off = 0;
            if ( fmt == QD_FORMAT_QDF ) {
                memcpy ( buf, "-QD format-\xFF\xFF\xFF\xFF\xFF", QD_QDF_HEADER_SIZE );
                off = QD_QDF_HEADER_SIZE;
            };
            uint8_t *t = buf + off;
            uint32_t p = 20;
            append_fill ( t, &p, QD_SYNC, 10 );
            append_count ( t, &p, fmt, with_header_b ? 4 : 2 );
            append_fill ( t, &p, QD_SYNC, after );
            p += 20;
            append_fill ( t, &p, QD_SYNC, 10 );
            append_header ( t, &p, fmt, "A", 100 );
            if ( variant == 0 ) p += 20;
            append_fill ( t, &p, QD_SYNC, 10 );
            append_body ( t, &p, fmt, 'A', 100, mode );
            append_fill ( t, &p, QD_SYNC, after );
            p += 20;
            append_fill ( t, &p, QD_SYNC, 10 );
            if ( with_header_b ) {
                append_header ( t, &p, fmt, "B", 100 );
                append_fill ( t, &p, QD_SYNC, after );
                p += 20;
                append_fill ( t, &p, QD_SYNC, 10 );
            };
            append_body ( t, &p, fmt, 'B', 100, TAIL_GOOD );
            append_fill ( t, &p, QD_SYNC, after );
            p += 20;

            st_QD_LAYOUT l;
            scan_checked ( t, p, fmt, &l );
            TEST_ASSERT_EQUAL_UINT32 ( with_header_b ? 5 : 4, l.n_blocks );
            TEST_ASSERT_EQUAL_INT ( QD_BLOCK_BODY, l.blocks[2].kind );
            TEST_ASSERT_EQUAL_UINT32 ( 0, qd_layout_stray_bytes ( t, &l ) );
            if ( variant ) {
                /* řada 10 x 16h: poslední dva patří dalšímu bloku, zbytek předchozímu */
                TEST_ASSERT_EQUAL_UINT32 ( 8, l.blocks[1].post_sync );
                TEST_ASSERT_EQUAL_UINT32 ( l.blocks[2].gap_start, l.blocks[2].sync_offset );
            };
            qd_layout_free ( &l );

            st_QD_IMAGE img;
            st_QD_DIR dir;
            TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_from_buffer ( &img, fmt, buf, off + p ) );
            uint32_t fl_a = ( variant == 2 ) ? QD_DIR_F_BODY_TAIL : 0;
            TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &dir ) );
            check_file ( &img, &dir, 0, fl_a, 'A' );
            if ( with_header_b ) check_file ( &img, &dir, 1, 0, 'B' );
            else TEST_ASSERT_EQUAL_UINT32 ( 1, dir.n_protected );
            qd_dir_close ( &dir );

            /* převod do druhého formátu obsah neztratí */
            st_QD_IMAGE conv;
            st_QD_CONV_REPORT r;
            if ( fmt == QD_FORMAT_QDF ) TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_to_mzq ( &img, 0, &conv, &r ) );
            else TEST_ASSERT_EQUAL_INT ( QD_OK, qd_qdf_from_mzq ( &img, &conv, &r ) );
            TEST_ASSERT_EQUAL_UINT32 ( with_header_b ? 5 : 4, r.blocks_out );
            TEST_ASSERT_EQUAL_INT ( ( variant == 2 ) ? 1 : 0, qd_conv_report_lossy ( &r ) );
            TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &conv, &dir ) );
            check_file ( &conv, &dir, 0, 0, 'A' );
            qd_dir_close ( &dir );
            qd_image_free ( &conv );

            /* smazání souboru A nechá B celé (QDF: kanonické mezery se do krátké stopy nevejdou) */
            if ( with_header_b && ( fmt == QD_FORMAT_MZQ ) ) {
                TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_from_buffer ( &conv, fmt, buf, sizeof ( buf ) ) );
                TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_delete ( &conv, 0 ) );
                TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &conv, &dir ) );
                TEST_ASSERT_EQUAL_UINT32 ( 1, dir.n_entries );
                check_file ( &conv, &dir, 0, 0, 'B' );
                qd_dir_close ( &dir );
                qd_image_free ( &conv );
            };

            /* setřesení obsah zachová */
            if ( with_header_b ) {
                TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_compact ( &img, 0 ) );
                TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &dir ) );
                TEST_ASSERT_EQUAL_INT ( 1, qd_layout_check ( &dir.layout, &dir.check ) );
                check_file ( &img, &dir, 0, 0, 'A' );
                check_file ( &img, &dir, 1, 0, 'B' );
                qd_dir_close ( &dir );
            };
            qd_image_free ( &img );
        };
    };
}


/**
 * @brief Co za řadou 16h blok není: zbytek starého bloku s počtem, šum,
 *        krátká mezera nul, jediný bajt 16h; další blok se přitom nesmí ztratit.
 */
static void test_after_sync_not_block ( void ) {
    static const en_QD_FORMAT fmts[2] = { QD_FORMAT_MZQ, QD_FORMAT_QDF };
    for ( int f = 0; f < 2; f++ ) {
        en_QD_FORMAT fmt = fmts[f];
        /* případy 0 až 255: zbytek starého bloku s počtem 0 až 255 (po QS zůstane hned za novým);
         * 256 až 264: krátká mezera 1 až 9 nul; 265 a dál: šum */
        static const uint8_t junk[5][6] = {
            { 0x99, 0, 0, 0, 0, 0 },
            { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 },
            { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA },
            { 0xA5, 0x05, 0x02, 0x00, 0x00, 0x00 },
            { 0xA5, 0x55, 0xAA, 0x55, 0xAA, 0x00 },
        };
        for ( int c = 0; c < 256 + 9 + 5; c++ ) {
            uint8_t t[1024];
            memset ( t, 0, sizeof ( t ) );
            uint32_t p = 4;
            append_fill ( t, &p, QD_SYNC, 10 );
            append_count ( t, &p, fmt, 2 );
            append_fill ( t, &p, QD_SYNC, 6 );
            uint32_t stray = 0;
            if ( c < 256 ) {
                uint32_t s = p;
                append_count ( t, &p, QD_FORMAT_QDF, ( uint8_t ) c );
                append_fill ( t, &p, QD_SYNC, 6 );
                for ( uint32_t k = s; k < p; k++ ) if ( t[k] ) stray++;
                p += 30;
            } else if ( c < 256 + 9 ) {
                p += ( uint32_t ) ( c - 255 );
            } else {
                const uint8_t *j = junk[c - 265];
                memcpy ( t + p, j, 6 );
                for ( uint32_t k = 0; k < 6; k++ ) if ( j[k] ) stray++;
                p += 6 + 10;
            };
            append_fill ( t, &p, QD_SYNC, 10 );
            append_header ( t, &p, fmt, "A", 100 );
            append_fill ( t, &p, QD_SYNC, 6 );
            p += 20;
            append_fill ( t, &p, QD_SYNC, 10 );
            append_body ( t, &p, fmt, 'A', 100, TAIL_GOOD );
            append_fill ( t, &p, QD_SYNC, 6 );
            p += 100;

            char msg[40];
            snprintf ( msg, sizeof ( msg ), "format %d case %d", f, c );
            st_QD_LAYOUT l;
            scan_checked ( t, p, fmt, &l );
            TEST_ASSERT_EQUAL_UINT32_MESSAGE ( 3, l.n_blocks, msg );
            TEST_ASSERT_EQUAL_INT_MESSAGE ( QD_BLOCK_HEADER, l.blocks[1].kind, msg );
            TEST_ASSERT_EQUAL_INT_MESSAGE ( QD_BLOCK_BODY, l.blocks[2].kind, msg );
            TEST_ASSERT_EQUAL_UINT32_MESSAGE ( stray, qd_layout_stray_bytes ( t, &l ), msg );
            TEST_ASSERT_EQUAL_INT_MESSAGE ( stray ? 0 : 1, l.blocks[1].gap_clean, msg );
            qd_layout_free ( &l );
        };

        /* jediný bajt 16h synchronizaci nedá */
        uint8_t t[512];
        memset ( t, 0, sizeof ( t ) );
        uint32_t p = 4;
        append_fill ( t, &p, QD_SYNC, 2 );
        append_count ( t, &p, fmt, 2 );
        append_fill ( t, &p, QD_SYNC, 1 );
        append_header ( t, &p, fmt, "A", 100 );
        st_QD_LAYOUT l;
        scan_checked ( t, p + 20, fmt, &l );
        TEST_ASSERT_EQUAL_UINT32 ( 1, l.n_blocks );
        TEST_ASSERT_TRUE ( qd_layout_stray_bytes ( t, &l ) > 0 );
        qd_layout_free ( &l );
    };
}


/** @brief Blok jiné značky hned za řadou 16h: v QDF ho doloží CRC, v MZQ se nebere. */
static void test_raw_without_gap ( void ) {
    uint8_t body[60];
    for ( unsigned i = 0; i < sizeof ( body ); i++ ) body[i] = ( uint8_t ) ( 0x30 + i );
    uint8_t t[512];
    for ( int f = 0; f < 2; f++ ) {
        en_QD_FORMAT fmt = f ? QD_FORMAT_QDF : QD_FORMAT_MZQ;
        memset ( t, 0, sizeof ( t ) );
        uint32_t p = 4;
        append_fill ( t, &p, QD_SYNC, 10 );
        append_block ( t, &p, fmt, 0x01, body, 1, TAIL_GOOD );
        append_fill ( t, &p, QD_SYNC, 6 );
        append_block ( t, &p, fmt, 0x01, body, sizeof ( body ), TAIL_GOOD );
        append_fill ( t, &p, QD_SYNC, 6 );
        p += 30;
        st_QD_LAYOUT l;
        scan_checked ( t, p, fmt, &l );
        if ( fmt == QD_FORMAT_QDF ) {
            TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
            TEST_ASSERT_EQUAL_INT ( QD_BLOCK_RAW, l.blocks[1].kind );
            TEST_ASSERT_EQUAL_UINT32 ( sizeof ( body ), l.blocks[1].payload_size );
            TEST_ASSERT_EQUAL_UINT32 ( 0, qd_layout_stray_bytes ( t, &l ) );
        } else {
            TEST_ASSERT_EQUAL_UINT32 ( 1, l.n_blocks );
            /* přeskočený blok je vidět ve zbylých bajtech: značka, tělo, text CRC a 6 x 16h */
            TEST_ASSERT_EQUAL_UINT32 ( 1 + sizeof ( body ) + 3 + 6, qd_layout_stray_bytes ( t, &l ) );
        };
        qd_layout_free ( &l );
    };
}


/** @brief Stopa useknutá hned za značkou prvního bloku: počet se za koncem stopy nečte. */
static void test_count_past_end ( void ) {
    /* bajt za stopou (02h) nesmí ovlivnit výsledek */
    const uint8_t t[5] = { 0x16, 0x16, 0xA5, 0x02, 0x00 };
    static const en_QD_FORMAT fmts[2] = { QD_FORMAT_MZQ, QD_FORMAT_QDF };
    for ( int f = 0; f < 2; f++ ) {
        st_QD_LAYOUT l;
        st_QD_CHECK c;
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, 3, fmts[f], &l ) );
        TEST_ASSERT_EQUAL_UINT32 ( 1, l.n_blocks );
        TEST_ASSERT_TRUE ( l.truncated );
        TEST_ASSERT_FALSE ( l.has_count );
        TEST_ASSERT_EQUAL_UINT8 ( 0, l.count );
        TEST_ASSERT_EQUAL_INT ( 0, qd_layout_check ( &l, &c ) );
        TEST_ASSERT_FALSE ( c.has_count );
        qd_layout_free ( &l );

        /* s bajtem počtu uvnitř stopy platí počet i bez konce bloku */
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, 4, fmts[f], &l ) );
        TEST_ASSERT_TRUE ( l.has_count );
        TEST_ASSERT_EQUAL_UINT8 ( 2, l.count );
        TEST_ASSERT_TRUE ( l.truncated );
        qd_layout_free ( &l );
    };

    st_QD_IMAGE img;
    st_QD_DIR dir;
    st_QD_DIR_SPACE sp;
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_image_from_buffer ( &img, QD_FORMAT_MZQ, t, 3 ) );
    TEST_ASSERT_EQUAL_INT ( QD_OK, qd_dir_open ( &img, &dir ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, dir.n_entries );
    qd_dir_close ( &dir );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_COUNT, qd_dir_space ( &img, 0, &sp ) );
    TEST_ASSERT_EQUAL_INT ( QD_ERROR_NO_COUNT, qd_dir_compact ( &img, 0 ) );
    qd_image_free ( &img );
}


/* ========================================================================
 * Okrajové případy rozboru (0.4.2)
 * ======================================================================== */

/**
 * @brief Surový blok MZQ (neznámá délka) skončí textem `CRC` i před řadou 16h:
 *        dalšího bloku bez mezery, nebo s nulami za ní. Další blok nepohltí.
 */
static void test_mzq_raw_ends_at_sync ( void ) {
    for ( int c = 0; c < 9; c++ ) {
        uint8_t body[67];
        memset ( body, 0x41, sizeof ( body ) );
        body[0] = 0x00;
        body[1] = 200;      /* délka v bloku nesedí */
        body[2] = 0x00;
        uint32_t sync = 10, zeros = 0;
        en_TAIL_MODE mode = TAIL_GOOD;
        int other = 0;
        switch ( c ) {
            case 1: sync = 2; break;
            case 2: zeros = 20; break;                          /* za 16h mezera */
            case 3: sync = 1; zeros = 20; break;
            case 4: mode = TAIL_BROKEN; break;                  /* hlavička s vadným koncem */
            case 5: other = 1; break;                           /* další blok jiné značky */
            case 6: memcpy ( body + 20, "CRCA", 4 ); break;     /* text CRC uvnitř dat */
            case 7: memcpy ( body + 20, "CRC\x16\xA5", 5 ); break;
            case 8: memcpy ( body + 20, "CRC\x16\x16\x16\x41", 7 ); break;
            default: break;
        };
        uint8_t t[1024];
        memset ( t, 0, sizeof ( t ) );
        uint32_t p = 4;
        append_fill ( t, &p, QD_SYNC, 10 );
        append_count ( t, &p, QD_FORMAT_MZQ, 2 );
        p += 20;
        append_fill ( t, &p, QD_SYNC, 2 );
        append_block ( t, &p, QD_FORMAT_MZQ, 0xA4, body, sizeof ( body ), TAIL_GOOD );
        append_fill ( t, &p, QD_SYNC, sync );
        p += zeros;
        if ( zeros ) append_fill ( t, &p, QD_SYNC, 2 );
        uint32_t next = p;
        uint8_t hb[3 + QD_HEADER_SIZE] = { QD_FLAG_HEADER, QD_HEADER_SIZE, 0 };
        make_header ( hb + 3, 1, "A", 100, 0x1200, 0x1200 );
        append_block ( t, &p, QD_FORMAT_MZQ, other ? 0x01 : QD_MARKER, hb, sizeof ( hb ), mode );
        p += 30;

        char msg[24];
        snprintf ( msg, sizeof ( msg ), "case %d", c );
        st_QD_LAYOUT l;
        scan_checked ( t, p, QD_FORMAT_MZQ, &l );
        TEST_ASSERT_EQUAL_UINT32_MESSAGE ( 3, l.n_blocks, msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( QD_BLOCK_RAW, l.blocks[1].kind, msg );
        TEST_ASSERT_EQUAL_UINT32_MESSAGE ( sizeof ( body ), l.blocks[1].payload_size, msg );
        TEST_ASSERT_EQUAL_UINT32_MESSAGE ( next, l.blocks[2].marker_offset, msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( QD_BLOCK_HEADER, l.blocks[2].kind, msg );
        TEST_ASSERT_EQUAL_UINT32_MESSAGE ( 0, qd_layout_stray_bytes ( t, &l ), msg );
        qd_layout_free ( &l );
    };
}


/**
 * @brief Surový blok MZQ s poškozeným vlastním koncem nesmí převzít konec
 *        dalšího zdravého bloku a pohltit ho (bez mezery i s mezerou).
 */
static void test_mzq_raw_keeps_next_block ( void ) {
    for ( int c = 0; c < 8; c++ ) {
        /* délka v bloku sedí, nebo (c >= 4) sahá daleko za další blok */
        const uint8_t body[5] = { 0x07, 2, ( c & 4 ) ? 0x40 : 0x00, 0x41, 0x42 };
        uint8_t t[1024];
        memset ( t, 0, sizeof ( t ) );
        uint32_t p = 4;
        append_fill ( t, &p, QD_SYNC, 10 );
        append_count ( t, &p, QD_FORMAT_MZQ, 3 );
        p += 20;
        append_fill ( t, &p, QD_SYNC, 2 );
        append_block ( t, &p, QD_FORMAT_MZQ, 0x01, body, sizeof ( body ), TAIL_BROKEN );
        if ( c & 1 ) p += 20;
        append_fill ( t, &p, QD_SYNC, 10 );
        uint32_t m = p;
        append_header ( t, &p, QD_FORMAT_MZQ, "A", 100 );
        if ( c & 2 ) p += 20;
        append_fill ( t, &p, QD_SYNC, 10 );
        append_body ( t, &p, QD_FORMAT_MZQ, 'A', 100, TAIL_GOOD );
        p += 30;
        char msg[24];
        snprintf ( msg, sizeof ( msg ), "case %d", c );
        st_QD_LAYOUT l;
        scan_checked ( t, p, QD_FORMAT_MZQ, &l );
        TEST_ASSERT_EQUAL_UINT32_MESSAGE ( 4, l.n_blocks, msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( QD_TAIL_TEXT_BAD, l.blocks[1].tail, msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( ( c & 4 ) ? QD_BLOCK_RAW : QD_BLOCK_DATA, l.blocks[1].kind, msg );
        TEST_ASSERT_EQUAL_UINT32_MESSAGE ( l.blocks[1].marker_offset + 1 + sizeof ( body ) + 3, l.blocks[1].end, msg );
        TEST_ASSERT_EQUAL_UINT32_MESSAGE ( m, l.blocks[2].marker_offset, msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( QD_BLOCK_HEADER, l.blocks[2].kind, msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( QD_BLOCK_BODY, l.blocks[3].kind, msg );
        qd_layout_free ( &l );
    };
}


/**
 * @brief QDF: blok 0A5h bez mezery s platným CRC, za kterým není 16h, se najde
 *        (i chráněný, i vzor). Zbytek starého bloku s počtem se neuzná, ani
 *        když na místě podle jeho "délky" náhodou sedí CRC.
 */
static void test_qdf_adjacent_crc_without_sync ( void ) {
    uint8_t body[53];
    memset ( body, 0x41, sizeof ( body ) );
    body[0] = 0x07;
    body[1] = 50;
    body[2] = 0x00;
    uint8_t pattern[40];
    for ( unsigned i = 0; i < sizeof ( pattern ); i++ ) pattern[i] = ( i & 1 ) ? 0xAA : 0x55;
    for ( int c = 0; c < 3; c++ ) {
        uint8_t t[1024];
        memset ( t, 0, sizeof ( t ) );
        uint32_t p = 4;
        append_fill ( t, &p, QD_SYNC, 10 );
        append_count ( t, &p, QD_FORMAT_QDF, 2 );
        append_fill ( t, &p, QD_SYNC, 10 );
        uint32_t m = p;
        if ( c == 1 ) append_block ( t, &p, QD_FORMAT_QDF, QD_MARKER, pattern, sizeof ( pattern ), TAIL_GOOD );
        else append_block ( t, &p, QD_FORMAT_QDF, QD_MARKER, body, sizeof ( body ), ( c == 2 ) ? TAIL_BROKEN : TAIL_GOOD );
        p += 30;
        append_fill ( t, &p, QD_SYNC, 10 );
        append_header ( t, &p, QD_FORMAT_QDF, "A", 100 );
        p += 30;
        st_QD_LAYOUT l;
        scan_checked ( t, p, QD_FORMAT_QDF, &l );
        if ( c == 2 ) {
            /* s vadným CRC blok nic nedoloží, zůstane ve zbylých bajtech */
            TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
            TEST_ASSERT_TRUE ( qd_layout_stray_bytes ( t, &l ) > 0 );
        } else {
            TEST_ASSERT_EQUAL_UINT32 ( 3, l.n_blocks );
            TEST_ASSERT_EQUAL_UINT32 ( m, l.blocks[1].marker_offset );
            TEST_ASSERT_EQUAL_INT ( c ? QD_BLOCK_PATTERN : QD_BLOCK_DATA, l.blocks[1].kind );
            TEST_ASSERT_EQUAL_INT ( QD_TAIL_CRC_OK, l.blocks[1].tail );
            TEST_ASSERT_EQUAL_UINT32 ( 0, qd_layout_stray_bytes ( t, &l ) );
        };
        TEST_ASSERT_EQUAL_INT ( QD_BLOCK_HEADER, l.blocks[l.n_blocks - 1].kind );
        qd_layout_free ( &l );
    };

    /* zbytek starého bloku s počtem: za ním celý soubor a na místě podle "délky" podvržené CRC */
    static uint8_t t[70000];
    for ( int c = 0; c < 256; c++ ) {
        memset ( t, 0, sizeof ( t ) );
        uint32_t p = 4;
        append_fill ( t, &p, QD_SYNC, 10 );
        append_count ( t, &p, QD_FORMAT_QDF, 1 );
        append_fill ( t, &p, QD_SYNC, 6 );
        uint32_t m = p;
        append_count ( t, &p, QD_FORMAT_QDF, ( uint8_t ) c );
        uint32_t e = m + 4 + ( ( uint32_t ) t[m + 2] | ( ( uint32_t ) t[m + 3] << 8 ) );
        append_fill ( t, &p, QD_SYNC, 6 );
        p += 30;
        append_fill ( t, &p, QD_SYNC, 10 );
        append_header ( t, &p, QD_FORMAT_QDF, "A", 100 );
        append_fill ( t, &p, QD_SYNC, 6 );
        if ( e < p + 20 ) continue;
        uint16_t crc = qd_crc16 ( t + m, e - m );
        t[e] = ( uint8_t ) crc;
        t[e + 1] = ( uint8_t ) ( crc >> 8 );
        st_QD_LAYOUT l;
        scan_checked ( t, e + 10, QD_FORMAT_QDF, &l );
        TEST_ASSERT_EQUAL_UINT32 ( 2, l.n_blocks );
        TEST_ASSERT_EQUAL_INT ( QD_BLOCK_HEADER, l.blocks[1].kind );
        qd_layout_free ( &l );
    };
}


/**
 * @brief Čas rozboru roste s délkou stopy, ne s její druhou mocninou: stopy,
 *        které nutí hledat konec bloku za každou synchronizací (0.4.1: 1 až
 *        16 s na jednu stopu QDF, build bez optimalizace). Mez je volná, aby
 *        test neselhal na zatíženém stroji.
 */
static void test_scan_time ( void ) {
    uint8_t pat[4][14] = {
        { 0x16, 0x16, 0x00 },
        { 0x16, 0x16, 0x01, 0x07, 0x00, 0x00, 0x99, 0x99 },
        { 0x16, 0x16, 0x01, 0xFF, 0xFF, 0x7F },                                             /* platné CRC, nesmyslná délka */
        { 0x16, 0x16, 0xA5, 0x07, 0x00, 0x00, 0, 0, 0x16, 0x16, 0xA5, 0x07, 0xFF, 0x7F },   /* blok bez mezery, nesmyslná délka */
    };
    static const uint32_t len[4] = { 3, 8, 8, 14 };
    for ( int i = 2; i < 4; i++ ) {
        uint16_t crc = qd_crc16 ( pat[i] + 2, 4 );
        pat[i][6] = ( uint8_t ) crc;
        pat[i][7] = ( uint8_t ) ( crc >> 8 );
    };
    static uint8_t t[QD_QDF_TRACK_SIZE];
    clock_t start = clock ();
    for ( int i = 0; i < 4; i++ ) {
        for ( uint32_t k = 0; k < sizeof ( t ); k++ ) t[k] = pat[i][k % len[i]];
        st_QD_LAYOUT l;
        TEST_ASSERT_EQUAL_INT ( QD_OK, qd_layout_scan ( t, sizeof ( t ), QD_FORMAT_QDF, &l ) );
        TEST_ASSERT_TRUE ( l.n_blocks > 2000 );
        qd_layout_free ( &l );
        TEST_ASSERT_TRUE ( ( double ) ( clock () - start ) / CLOCKS_PER_SEC < 3.0 );
    };
}


int main ( void ) {
    mztest_init ();
    UNITY_BEGIN ();

    RUN_TEST ( test_version_and_errors );
    RUN_TEST ( test_crc16 );
    RUN_TEST ( test_detect_format );
    RUN_TEST ( test_image_from_buffer );
    RUN_TEST ( test_file_header_layout );
    RUN_TEST ( test_file_header_mzf );
    RUN_TEST ( test_mzq_formatted );
    RUN_TEST ( test_mzq_blank );
    RUN_TEST ( test_mzq_two_files );
    RUN_TEST ( test_qdf_two_files );
    RUN_TEST ( test_bad_tails );
    RUN_TEST ( test_mzq_over_pattern );
    RUN_TEST ( test_qdf_raw_block );
    RUN_TEST ( test_count_and_extra );
    RUN_TEST ( test_truncated );
    RUN_TEST ( test_dirty_gap );
    RUN_TEST ( test_writer_limits );
    RUN_TEST ( test_qdf_formatted_pattern );
    RUN_TEST ( test_mzq_load_save );
    RUN_TEST ( test_qdf_new );
    RUN_TEST ( test_qdf_check );
    RUN_TEST ( test_qdf_put_block );
    RUN_TEST ( test_convert_two_files );
    RUN_TEST ( test_convert_lossy );
    RUN_TEST ( test_sync_stub );
    RUN_TEST ( test_convert_raw );
    RUN_TEST ( test_qdf_raw_needs_sync );
    RUN_TEST ( test_convert_no_space_and_io );
    RUN_TEST ( test_dir_add_like_rom );
    RUN_TEST ( test_dir_add_qdf );
    RUN_TEST ( test_dir_delete );
    RUN_TEST ( test_dir_delete_keeps_rest );
    RUN_TEST ( test_dir_protected );
    RUN_TEST ( test_dir_rename );
    RUN_TEST ( test_dir_damaged );
    RUN_TEST ( test_dir_unknown_between );
    RUN_TEST ( test_dir_full );
    RUN_TEST ( test_dir_add_over_junk );
    RUN_TEST ( test_dir_format_compact );
    RUN_TEST ( test_block_without_gap );
    RUN_TEST ( test_after_sync_not_block );
    RUN_TEST ( test_raw_without_gap );
    RUN_TEST ( test_count_past_end );
    RUN_TEST ( test_mzq_raw_ends_at_sync );
    RUN_TEST ( test_mzq_raw_keeps_next_block );
    RUN_TEST ( test_qdf_adjacent_crc_without_sync );
    RUN_TEST ( test_scan_time );

    int result = UNITY_END ();
    mztest_teardown ();
    return result;
}
