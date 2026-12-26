/**
 * @file test_fb_rowfill.c
 * @brief Kreslení řádku grafiky MZ-800: celé buňky naráz proti kreslení bod po bodu.
 *
 * framebuffer_MZ800_current_screen_row_fill() kreslí celé buňky (16 bodů
 * canvasu) naráz přes tabulku barev a neúplné buňky bod po bodu. Test
 * nakreslí tentýž řádek třikrát a výsledky porovná:
 *   - jedním voláním přes celý canvas (celé buňky naráz),
 *   - po 2 bodech (jen kreslení bod po bodu, celá buňka se nikdy nesejde),
 *   - po náhodných sudých úsecích (obě cesty střídavě, pokračování uvnitř
 *     buňky).
 * Všech osm režimů DMD (00h až 07h), náhodný obsah čtyř rovin VRAM, náhodná
 * paleta a skupina palety, scroll vypnutý i zapnutý.
 *
 * Stav GDG a VRAM se nastavuje přímo (bez běhu Z80), stejně jako
 * v test_hwscroll.c.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <string.h>

#include "mzarch/mz800/gdg/mz800_gdg.h"
#include "mzarch/mz800/gdg/mz800_hwscroll.h"
#include "mzarch/mz800/gdg/mz800_framebuffer.h"
#include "mzarch/mz800/gdg/mz800_video.h"
#include "mzarch/mz800/memory/mz800_memory.h"

#if MZARCH != 800
#error "test_fb_rowfill je jen pro MZARCH=800"
#endif

/** @brief Počet náhodných nastavení na jeden režim DMD. */
#define TEST_ROUNDS         60
/** @brief Hodnota, kterou se řádek framebufferu vyplní před kreslením (není barvou 0 až 15). */
#define TEST_FILL           0xee


/** @brief Stav generátoru pseudonáhodných čísel (stálé semínko, test je opakovatelný). */
static unsigned s_seed = 20261225u;


/**
 * @brief Pseudonáhodné číslo (lineární kongruentní generátor).
 *
 * @return 15 bitů.
 */
static unsigned test_rand ( void )
{
    s_seed = s_seed * 1103515245u + 12345u;
    return ( s_seed >> 16 ) & 0x7fffu;
}


void setUp ( void )
{
    framebuffer_init ( );
    hwscroll_reset ( );
    g_gdg.canvas_split_x = 0;
    g_gdg.geom640_cs = 0;
}


void tearDown ( void ) { }


/**
 * @brief Nastaví náhodný obsah VRAM, paletu, skupinu palety a scroll.
 *
 * @param dmd Režim DMD (00h až 07h).
 * @post Paprsek je na náhodném řádku canvasu; pro režimy 640 platí geometrie
 *       640 na začátku canvasu (g_gdg.geom640_cs), aby se kreslily i body 0 a 1.
 */
static void random_state ( unsigned dmd )
{
    for ( unsigned addr = 0; addr < 0x2000; addr++ ) {
        g_memoryVRAM_I [ addr ] = (uint8_t) test_rand ( );
        g_memoryVRAM_II [ addr ] = (uint8_t) test_rand ( );
        g_memoryVRAM_III [ addr ] = (uint8_t) test_rand ( );
        g_memoryVRAM_IV [ addr ] = (uint8_t) test_rand ( );
    };
    g_gdg.regDMD = dmd;
    g_gdg.regPAL0 = test_rand ( ) & 0x0f;
    g_gdg.regPAL1 = test_rand ( ) & 0x0f;
    g_gdg.regPAL2 = test_rand ( ) & 0x0f;
    g_gdg.regPAL3 = test_rand ( ) & 0x0f;
    g_gdg.regPALGRP = test_rand ( ) & 0x03;

    hwscroll_reset ( );
    if ( test_rand ( ) & 1 ) {
        hwscroll_set_reg ( 0x03, 125 );     /* SW */
        hwscroll_set_reg ( 0x04, 0 );       /* SSA */
        hwscroll_set_reg ( 0x05, 125 );     /* SEA */
        hwscroll_set_reg ( 0x02, 0 );       /* SOF_HI */
        hwscroll_set_reg ( 0x01, (uint8_t) ( 1 + ( test_rand ( ) % 100 ) ) );   /* SOF_LO */
    };

    g_gdg.canvas_split_x = 0;
    g_gdg.geom640_cs = ( dmd & 0x04 ) ? 1 : 0;
    g_gdg.beam_row = VIDEO_BEAM_CANVAS_FIRST_ROW + ( test_rand ( ) % VIDEO_CANVAS_HEIGHT );
}


/**
 * @brief Ukazatel na celý řádek framebufferu, na kterém je paprsek.
 */
static uint8_t* beam_row_pixels ( void )
{
    return g_framebuffer.pixels + g_gdg.beam_row * VIDEO_DISPLAY_WIDTH;
}


/**
 * @brief Nakreslí řádek paprsku po úsecích a zkopíruje celý řádek framebufferu.
 *
 * @param step 0 = jedním voláním přes celý canvas; 2 = po 2 bodech;
 *        jiná hodnota = náhodné sudé úseky do této délky.
 * @param out Cíl kopie, VIDEO_DISPLAY_WIDTH bajtů.
 */
static void render_row ( unsigned step, uint8_t *out )
{
    memset ( beam_row_pixels ( ), TEST_FILL, VIDEO_DISPLAY_WIDTH );
    g_gdg.screen_need_update_from = 0;
    if ( step == 0 ) {
        framebuffer_MZ800_current_screen_row_fill ( VIDEO_CANVAS_WIDTH );
    } else {
        unsigned x = 0;
        while ( x < VIDEO_CANVAS_WIDTH ) {
            unsigned len = ( step == 2 ) ? 2 : 2 * ( 1 + ( test_rand ( ) % ( step / 2 ) ) );
            x += len;
            if ( x > VIDEO_CANVAS_WIDTH ) x = VIDEO_CANVAS_WIDTH;
            framebuffer_MZ800_current_screen_row_fill ( x );
        };
    };
    memcpy ( out, beam_row_pixels ( ), VIDEO_DISPLAY_WIDTH );
}


/**
 * @brief Porovná tři způsoby kreslení řádku v jednom režimu DMD.
 *
 * @param dmd Režim DMD (00h až 07h).
 */
static void check_mode ( unsigned dmd )
{
    static uint8_t whole [ VIDEO_DISPLAY_WIDTH ];
    static uint8_t by2 [ VIDEO_DISPLAY_WIDTH ];
    static uint8_t mixed [ VIDEO_DISPLAY_WIDTH ];
    char msg [ 64 ];

    for ( unsigned round = 0; round < TEST_ROUNDS; round++ ) {
        random_state ( dmd );
        snprintf ( msg, sizeof ( msg ), "DMD %02X round %u", dmd, round );

        render_row ( 2, by2 );
        render_row ( 0, whole );
        TEST_ASSERT_EQUAL_UINT8_ARRAY_MESSAGE ( by2, whole, VIDEO_DISPLAY_WIDTH, msg );
        render_row ( 70, mixed );
        TEST_ASSERT_EQUAL_UINT8_ARRAY_MESSAGE ( by2, mixed, VIDEO_DISPLAY_WIDTH, msg );
        /* druhé kreslení celého řádku po kreslení po úsecích: stav rozpracovaného bajtu nevadí */
        render_row ( 0, whole );
        TEST_ASSERT_EQUAL_UINT8_ARRAY_MESSAGE ( by2, whole, VIDEO_DISPLAY_WIDTH, msg );

        /* řádek se opravdu nakreslil: v canvasu nezbyla výplň */
        unsigned drawn = 0;
        for ( unsigned i = 0; i < VIDEO_DISPLAY_WIDTH; i++ ) {
            if ( whole [ i ] != TEST_FILL ) {
                TEST_ASSERT_TRUE_MESSAGE ( whole [ i ] < 16, msg );
                drawn++;
            };
        };
        TEST_ASSERT_EQUAL_UINT_MESSAGE ( VIDEO_CANVAS_WIDTH, drawn, msg );
    };
}


/** Režimy 320x200 se 4 barvami (snímek A a B). */
void test_rowfill_320_4 ( void )
{
    check_mode ( 0x00 );
    check_mode ( 0x01 );
}


/** Režim 320x200 se 16 barvami a jeho nedokumentovaná varianta. */
void test_rowfill_320_16 ( void )
{
    check_mode ( 0x02 );
    check_mode ( 0x03 );
}


/** Režimy 640x200 se 2 barvami (snímek A a B). */
void test_rowfill_640_2 ( void )
{
    check_mode ( 0x04 );
    check_mode ( 0x05 );
}


/** Režim 640x200 se 4 barvami a jeho nedokumentovaná varianta. */
void test_rowfill_640_4 ( void )
{
    check_mode ( 0x06 );
    check_mode ( 0x07 );
}


int main ( int argc, char *argv[] )
{
    mztest_parse_args ( argc, argv );
    mztest_init ( );

    UNITY_BEGIN ( );
    RUN_TEST ( test_rowfill_320_4 );
    RUN_TEST ( test_rowfill_320_16 );
    RUN_TEST ( test_rowfill_640_2 );
    RUN_TEST ( test_rowfill_640_4 );
    int result = UNITY_END ( );

    mztest_teardown ( );
    return result;
}
