/* 
 * File:   mz800_framebuffer.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 5. července 2015, 8:40
 * 
 * 
 * ----------------------------- License -------------------------------------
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
 * 
 * ---------------------------------------------------------------------------
 */


#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "mz800_framebuffer.h"
#include "mz800_framebuffer_done.h"
#include "mz800_gdg.h"
#include "mz800_vramctrl.h"
#include "mz800_hwscroll.h"
#include "hw-generic/gdg/video.h"
#include "memory/memory.h"
#include "iface/iface_video.h"

gdg_framebuffer_t g_framebuffer;

#define BIT0POS( val, pos ) ( ( val & 1 ) << pos )

/* Definice barev pro MZ700 */
static const int c_MZ700_COLORMAP [] = { 0, 9, 10, 11, 12, 13, 14, 15 };


void framebuffer_init(void) 
{
    memset(g_framebuffer.pixbuff, 0, sizeof(g_framebuffer.pixbuff));
    g_framebuffer.pixels = g_framebuffer.pixbuff[0];
    g_framebuffer.pixels_id = 0;

    g_framebuffer.framebuffer_state = FB_STATE_NOT_CHANGED;
    g_framebuffer.screen_changes = SCRSTS_IS_NOT_CHANGED;
    g_framebuffer.border_changes = SCRSTS_IS_NOT_CHANGED;
    framebudef_clear_flag_20ms_passed();
    /* Prázdný framebuffer odpovídá černému borderu v geometrii podle DMD. */
    framebuffer_row_geometry_assume_steady();
}

/**
 * @brief Barva režimu MZ-700 (0 až 7) jako IGRB: 0 pro 0, jinak s intenzitou.
 * @param c Barva (bity 0 až 2).
 */
static inline uint8_t framebuffer_mz700_igrb ( unsigned c ) {
    c &= 7;
    return (uint8_t) ( c ? ( 8u | c ) : 0u );
}


/**
 * @brief Nakreslí řádek canvasu v nedokumentovaných režimech DMD 0Ch až 0Fh.
 *
 * Pravidla z C modelu netlistu GDG (emu-experiments hw-fixes/research/dmd0c/
 * SPEC.md, pravidla 1, 2 a 5; referenční implementace dmd0c_ref.c sedí s modelem
 * ve 522 240 z 522 240 bodů a se záznamy U5 ze skutečného MZ-800, měření 8, 14,
 * 16 a 17, ve 218 880 z 218 880 bodů):
 * - buňka k (0 až 39) čte znak C a atribut A z offsetu (40 * row_addr + k)
 *   mod 1024, vzor P = CG[sada * 800h + 8 * C + r] (sada = bit 7 atributu,
 *   r = řádek znaku) a čtvrtý bajt F = CG[sada * 800h + (P >> 5) * 100h +
 *   ((8 * C + r) & 0FFh)];
 * - body 0 až 7 buňky jsou bity 0 až 7 vzoru P v barvách atributu A,
 *   body 8 až 15 bity 0 až 7 atributu následující buňky v barvách bajtu F
 *   (u buňky 39 místo atributu následující buňky bajt F); 1 bod = 1 px;
 * - barva c se převádí na IGRB c ? 8 | c : 0, bez palety.
 * Adresa F stojí na předpokladu, že paměť VRAM nepoužije sloupcové bity 0 a 7
 * (shoda se strojem; datasheet MB81416 nedohledán [neověřeno]). Mechanismus
 * druhé poloviny buňky (atribut následující buňky) je z chování modelu,
 * v netlistu nerozebraný (hypotéza).
 *
 * @param beam_row Řádek rastru v canvasu.
 * @param p Cíl: sloupec 154 řádku; body se kreslí do p[-2] až p[637]
 *        (sloupce 152 až 791, poloha jako 640x200).
 * @pre g_gdg.row_addr_of_row[beam_row] platí; p[-2] je platná paměť.
 */
static void framebuffer_DMD0C_row_render ( unsigned beam_row, uint8_t *p ) {
    const uint8_t *vram = g_memoryVRAM;
    unsigned text_off = ( g_gdg.row_addr_of_row [ beam_row ] * 40u ) & 0x03ff;
    unsigned r = ( beam_row - VIDEO_BEAM_CANVAS_FIRST_ROW ) & 0x07;
    uint8_t attr[41], pat[40], fourth[40];
    unsigned k;
    for ( k = 0; k < 40; k++ ) {
        unsigned off = ( text_off + k ) & 0x03ff;
        unsigned ch = vram [ 0x1000 + off ];
        unsigned at = vram [ 0x1800 + off ];
        unsigned set = ( at >> 7 ) * 0x800u;
        unsigned lo = ( ch * 8u + r ) & 0xffu;
        unsigned pt = vram [ set + ch * 8u + r ];
        attr[k] = (uint8_t) at;
        pat[k] = (uint8_t) pt;
        fourth[k] = vram [ set + ( ( pt >> 5 ) << 8 ) + lo ];
    };
    attr[40] = fourth[39];
    uint8_t *o = p - 2;
    for ( k = 0; k < 40; k++ ) {
        uint8_t fg1 = framebuffer_mz700_igrb ( attr[k] >> 4 ), bg1 = framebuffer_mz700_igrb ( attr[k] );
        uint8_t fg2 = framebuffer_mz700_igrb ( fourth[k] >> 4 ), bg2 = framebuffer_mz700_igrb ( fourth[k] );
        unsigned x = attr[k + 1];
        unsigned j;
        for ( j = 0; j < 8; j++ ) {
            o[j] = ( ( pat[k] >> j ) & 1u ) ? fg1 : bg1;
            o[8 + j] = ( ( x >> j ) & 1u ) ? fg2 : bg2;
        };
        o += 16;
    };
}


/**
 * @brief Nakreslí celý řádek canvasu v režimu MZ-700 (DMD 08h až 0Fh).
 *
 * Text a atributy se čtou od offsetu 40 * row_addr_of_row[beam_row] mod 1024
 * (čítač adresy řádku GDG, viz st_GDG.row_addr), offset buňky přetéká na
 * 1024 jako na stroji (textový řádek 25 bere buňky 24 až 39 z offsetu 0
 * až 15). Řádek znaku je řádek canvasu mod 8. DMD 0Ch až 0Fh kreslí
 * framebuffer_DMD0C_row_render() (zapisuje i 2 body před @p p).
 *
 * @param beam_row Řádek rastru v canvasu.
 * @param p Cíl: první bod canvasu řádku (VIDEO_CANVAS_WIDTH bajtů, v DMD
 *        0Ch až 0Fh navíc p[-2] a p[-1]).
 * @pre g_gdg.row_addr_of_row[beam_row] platí pro tento řádek.
 */
static inline void framebuffer_MZ700_row_render ( unsigned beam_row, uint8_t *p ) {
    if ( g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640 ) {
        /* DMD 0Ch až 0Fh: nedokumentované režimy podle C modelu netlistu. */
        framebuffer_DMD0C_row_render ( beam_row, p );
        return;
    };
    unsigned mz700_mask = 0;
    unsigned mz700_attr_fgc = 0;
    unsigned mz700_attr_bgc = 0;
    unsigned mz700_attr_grp;
    unsigned mz700_cgram_addr = 0;

    uint8_t *CGRAM = &g_memoryVRAM[0];
    uint8_t *VRAM_CHAR = &g_memoryVRAM [ 0x1000 ];
    uint8_t *VRAM_ATTR = &g_memoryVRAM [ 0x1800 ];

    unsigned pos_Y = beam_row - VIDEO_BEAM_CANVAS_FIRST_ROW;

    /* Offset textu podle čítače adresy řádku, 10 bitů (přetéká na 1024). */
    unsigned vram_addr = ( g_gdg.row_addr_of_row [ beam_row ] * 40u ) & 0x03ff;

    unsigned pos_X;

    for ( pos_X = 0; pos_X < VIDEO_CANVAS_WIDTH; pos_X += 16 ) {

        unsigned vram_data = VRAM_CHAR [ vram_addr ];
        unsigned vram_attr = VRAM_ATTR [ vram_addr ];

        mz700_attr_fgc = ( vram_attr >> 4 ) & 0x07;
        mz700_attr_bgc = vram_attr & 0x07;
        mz700_attr_grp = ( ( vram_attr << 4 ) & 0x0800 );

        mz700_cgram_addr = mz700_attr_grp | ( vram_data * 8 );

        mz700_mask = CGRAM [ mz700_cgram_addr + pos_Y % 8 ];
        mz700_mask = mz700_mask >> ( ( pos_X & 0x0f ) / 2 );

        vram_addr = ( vram_addr + 1 ) & 0x03ff;

        /* 0. pixel */
        p[0] = ( mz700_mask & 1 ) ? c_MZ700_COLORMAP [ mz700_attr_fgc ] : c_MZ700_COLORMAP [ mz700_attr_bgc ];
        p[1] = p[0];
        mz700_mask = mz700_mask >> 1;

        /* 1. pixel */
        p[2] = ( mz700_mask & 1 ) ? c_MZ700_COLORMAP [ mz700_attr_fgc ] : c_MZ700_COLORMAP [ mz700_attr_bgc ];
        p[3] = p[2];
        mz700_mask = mz700_mask >> 1;

        /* 2. pixel */
        p[4] = ( mz700_mask & 1 ) ? c_MZ700_COLORMAP [ mz700_attr_fgc ] : c_MZ700_COLORMAP [ mz700_attr_bgc ];
        p[5] = p[4];
        mz700_mask = mz700_mask >> 1;

        /* 3. pixel */
        p[6] = ( mz700_mask & 1 ) ? c_MZ700_COLORMAP [ mz700_attr_fgc ] : c_MZ700_COLORMAP [ mz700_attr_bgc ];
        p[7] = p[6];
        mz700_mask = mz700_mask >> 1;

        /* 4. pixel */
        p[8] = ( mz700_mask & 1 ) ? c_MZ700_COLORMAP [ mz700_attr_fgc ] : c_MZ700_COLORMAP [ mz700_attr_bgc ];
        p[9] = p[8];
        mz700_mask = mz700_mask >> 1;

        /* 5. pixel */
        p[10] = ( mz700_mask & 1 ) ? c_MZ700_COLORMAP [ mz700_attr_fgc ] : c_MZ700_COLORMAP [ mz700_attr_bgc ];
        p[11] = p[10];
        mz700_mask = mz700_mask >> 1;

        /* 6. pixel */
        p[12] = ( mz700_mask & 1 ) ? c_MZ700_COLORMAP [ mz700_attr_fgc ] : c_MZ700_COLORMAP [ mz700_attr_bgc ];
        p[13] = p[12];
        mz700_mask = mz700_mask >> 1;

        /* 7. pixel */
        p[14] = ( mz700_mask & 1 ) ? c_MZ700_COLORMAP [ mz700_attr_fgc ] : c_MZ700_COLORMAP [ mz700_attr_bgc ];
        p[15] = p[14];

        p += 16;
    };
}


/** Pomocný řádek canvasu pro kreslení části řádku (přepnutí režimu uprostřed
 *  řádku); 2 bajty před ním pro body DMD 0Ch až 0Fh ve sloupcích 152 a 153. */
static uint8_t s_row_tmp_buf[VIDEO_CANVAS_WIDTH + 2];
static uint8_t * const s_row_tmp = &s_row_tmp_buf[2];

/** Body režimu 640 aktuálního řádku podle indexu bodu (0 až 639), viz framebuffer_MZ800_fill_640(). */
static uint8_t s_row640[VIDEO_CANVAS_WIDTH];

/** Kam je s_row640 nakreslený (index bodu); 0 = nic. Platí jen pro řádek s_row640_row. */
static unsigned s_row640_done;

/** Řádek, pro který platí s_row640_done (jiný řádek = nic nakreslené); ~0u = žádný.
 *  Nuluje framebuffer_row_state_reset() na konci řádku a po načtení snapshotu. */
static unsigned s_row640_row = ~0u;

/** DMD (bity 0 až 2), se kterým se s_row640 naposled kreslil. Po změně režimu uvnitř řádku se
 *  rozpracovaná buňka načte znovu od začátku bajtu: nový režim může brát jiné roviny. */
static unsigned s_row640_dmd;

/** Řádek a sloupec canvasu přepnutí 320 -> 640 v aktuálním řádku (framebuffer_MZ800_resolution_switch()):
 *  grafika 640 tam začíná už bodem s indexem sloupce (sloupec framebufferu 152 + x), ne x + 2.
 *  ~0u = v tomto řádku nebylo; nuluje framebuffer_row_state_reset(). */
static unsigned s_sw640_row = ~0u;
static unsigned s_sw640_x;

/** Řádek a bod canvasu, od kterého je aktuální řádek nakreslený v režimu MZ-700 po přepnutí
 *  z grafiky uprostřed řádku (framebuffer_mode700_switch()); body před ním patří grafice a návrat
 *  do grafiky na témže řádku je nesmí přepsat. ~0u = v tomto řádku se do režimu MZ-700 nepřepnulo;
 *  nuluje framebuffer_row_state_reset(). */
static unsigned s_to700_row = ~0u;
static unsigned s_to700_x;

/** Zápisy do textové VRAM režimu MZ-700 těsně před canvasem (framebuffer_MZ700_text_write_before()):
 *  řádek rastru, snímek (st_GDG.total_elapsed.screens), počet zápisů, jejich offsety ve VRAM
 *  a bajty, které tam byly před zápisem. Buňky 0 a 1 toho řádku stroj četl ještě se starými bajty. Dva zápisy stihne jedna instrukce (PUSH,
 *  LD (nn),HL). Řádek ~0u = žádný; ruší framebuffer_update_MZ700_current_screen_row()
 *  a framebuffer_row_state_reset(). */
static unsigned s_late700_row = ~0u;
static unsigned s_late700_screen;
static unsigned s_late700_count;
static uint16_t s_late700_addr [ 2 ];
static uint8_t s_late700_old [ 2 ];

/** Řádek, ve kterém jsou body 0 a 1 režimu 640 (sloupce 152 a 153) už nakreslené se starou hodnotou
 *  registru (framebuffer_MZ800_lead640_fill()); další kreslení řádku je nepřepíše. ~0u = žádný;
 *  nuluje framebuffer_row_state_reset(). */
static unsigned s_lead640_row = ~0u;

/** Sloupec framebufferu prvního bodu canvasu v režimu 640 (338 px). */
#define FB_CANVAS640_FIRST_COLUMN ( VIDEO_BEAM_CANVAS_FIRST_COLUMN - 2 )


/** Bit podpisu geometrie: podpis je platný (0 = geometrie řádku neznámá). */
#define FB_ROW_GEOM_VALID 0x80u

/**
 * @brief Geometrie, se kterou je řádek framebufferu naposled nakreslený (podpis, viz framebuffer_row_geometry_sig()).
 *
 * Geometrie (konec levého borderu, začátek pravého borderu, konec viditelné
 * části) rozhoduje, kterým sloupcům patří canvas, border a zatemnění:
 * sloupce 152, 153, 792, 793 a 911 až 927 mění vlastníka podle bitu 2 DMD
 * a bitu CKSW. Řádek nakreslený s jinou geometrií, než jakou má teď, má
 * v těchto sloupcích zastaralý obsah, i když se barvy ani VRAM nezměnily.
 * Pole tak dává překreslení podle stavu framebufferu, nezávisle na tom, kdo
 * geometrii změnil (zápis DMD, reset, snapshot).
 *
 * Invarianty: index = řádek rastru 0 až VIDEO_BEAM_DISPLAY_LAST_ROW; hodnota
 * 0 nebo FB_ROW_GEOM_VALID | bity geometrie. Obsah se kopíruje mezi buffery
 * (framebuffer_screen_done() kopíruje pixely), proto jedno pole pro všechny.
 */
static uint8_t s_row_geom [ VIDEO_DISPLAY_HEIGHT ];


/**
 * @brief Podpis geometrie řádku.
 * @param cs     Začátek canvasu podle režimu 640 (nenulové = ano).
 * @param ce     Konec canvasu podle režimu 640.
 * @param be     Konec borderu podle režimu 640.
 * @param shrink Zkrácení řádku (0 nebo GDG_CKSW_ROW_SHRINK).
 * @return FB_ROW_GEOM_VALID | cs | ce << 1 | be << 2 | (shrink ? 8 : 0).
 */
static inline uint8_t framebuffer_row_geometry_sig ( unsigned cs, unsigned ce, unsigned be, unsigned shrink ) {
    return (uint8_t) ( FB_ROW_GEOM_VALID | ( cs ? 1u : 0u ) | ( ce ? 2u : 0u ) | ( be ? 4u : 0u ) | ( shrink ? 8u : 0u ) );
}


/**
 * @brief Zapíše geometrii aktuálního řádku (g_gdg.beam_row) a vrátí, jestli se liší od uložené.
 *
 * Geometrie se bere z g_gdg.geom640_cs, geom640_ce, geom640_be
 * a g_gdg.row_shrink, tedy ze stejných hodnot, podle kterých kreslí
 * framebuffer_border_current_row_fill() a kreslení canvasu.
 *
 * @return 1 = řádek je nakreslený s jinou geometrií (nebo neznámou), 0 = stejná
 *         geometrie nebo řádek mimo viditelnou část.
 * @pre Emu vlákno.
 * @post s_row_geom[g_gdg.beam_row] = geometrie aktuálního řádku (viditelný řádek).
 */
static unsigned framebuffer_row_geometry_update ( void ) {
    unsigned row = g_gdg.beam_row;
    if ( row > VIDEO_BEAM_DISPLAY_LAST_ROW ) return 0;
    uint8_t sig = framebuffer_row_geometry_sig ( g_gdg.geom640_cs, g_gdg.geom640_ce, g_gdg.geom640_be, g_gdg.row_shrink );
    if ( s_row_geom [ row ] == sig ) return 0;
    s_row_geom [ row ] = sig;
    return 1;
}


/* Kontrola geometrie řádku na konci viditelné části, viz mz800_framebuffer.h. */
void framebuffer_row_geometry_check ( void ) {
    if ( !framebuffer_row_geometry_update ( ) ) return;
    /* Border tohoto řádku nakreslí volající hned; canvas tohoto řádku už
     * prošel, nakreslí se v příštím snímku (příznak platí pro tento
     * a příští snímek). */
    g_framebuffer.border_changes = SCRSTS_THIS_IS_CHANGED;
    g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED;
}


/* Ustálená geometrie všech řádků, viz mz800_framebuffer.h. */
void framebuffer_row_geometry_assume_steady ( void ) {
    unsigned g640 = GDG_DMD_IS_GEOM640 ( g_gdg.regDMD );
    memset ( s_row_geom, framebuffer_row_geometry_sig ( g640, g640, g640, g_gdg.cksw ? GDG_CKSW_ROW_SHRINK : 0 ), sizeof ( s_row_geom ) );
}


/**
 * @brief První sloupec za levým borderem řádku (152 v geometrii 640, jinak 154).
 * @param beam_row Řádek rastru.
 */
static inline unsigned framebuffer_border_left_end ( unsigned beam_row ) {
    return ( ( beam_row == g_gdg.beam_row ) && g_gdg.geom640_cs ) ? FB_CANVAS640_FIRST_COLUMN : VIDEO_BORDER_LEFT_WIDTH;
}


/**
 * @brief První sloupec pravého borderu řádku (792 v geometrii 640, jinak 794).
 * @param beam_row Řádek rastru.
 */
static inline unsigned framebuffer_border_right_first ( unsigned beam_row ) {
    return ( ( beam_row == g_gdg.beam_row ) && g_gdg.geom640_ce ) ? VIDEO_BEAM_BORDER_RIGHT_FIRST_COLUMN - 2 : VIDEO_BEAM_BORDER_RIGHT_FIRST_COLUMN;
}


/**
 * @brief Konec viditelné části řádku ve framebufferu pro danou délku řádku a geometrii.
 *
 * Krátký řádek (CKSW = 1) končí o GDG_CKSW_ROW_SHRINK bodů dřív a border
 * v režimu 640 o další 1 bod dřív, obojí se sčítá. Změřeno na MZ-800
 * (emu-experiments gdg-meas, měření 15, testy 3 a 4): border končí v 1114 px
 * (320, CKSW 0), 1113 px (640, CKSW 0), 1098 px (320, CKSW 1) a 1097 px
 * (640, CKSW 1) po sestupné hraně HSYNC; sloupec 0 framebufferu = 186 px.
 * C model netlistu GDG dává tytéž čtyři hodnoty.
 *
 * @param shrink  Zkrácení řádku v bodech (0 nebo GDG_CKSW_ROW_SHRINK).
 * @param geom640 Nenulové = konec borderu podle režimu 640.
 * @return Sloupec za posledním viditelným bodem (928, 927, 912 nebo 911).
 */
static inline unsigned framebuffer_visible_end_of ( unsigned shrink, unsigned geom640 ) {
    return VIDEO_DISPLAY_WIDTH - shrink - ( geom640 ? 1 : 0 );
}


/**
 * @brief Konec viditelné části řádku ve framebufferu (viz framebuffer_visible_end_of()).
 * @param beam_row Řádek rastru. Pro jiný než právě kreslený řádek vrací plnou šířku.
 * @return Sloupec za posledním viditelným bodem.
 */
static inline unsigned framebuffer_visible_end ( unsigned beam_row ) {
    if ( beam_row != g_gdg.beam_row ) return VIDEO_DISPLAY_WIDTH;
    return framebuffer_visible_end_of ( g_gdg.row_shrink, g_gdg.geom640_be );
}


/**
 * @brief Ukazatel na první bod canvasu řádku ve framebufferu.
 * @param beam_row Řádek rastru.
 * @return Ukazatel do g_framebuffer.pixels.
 */
static inline uint8_t* framebuffer_canvas_row ( unsigned beam_row ) {
    return g_framebuffer.pixels + ( beam_row * VIDEO_DISPLAY_WIDTH + VIDEO_BORDER_LEFT_WIDTH );
}


/**
 * @brief Nakreslí celý řádek canvasu v režimu MZ-700 do framebufferu.
 * @param beam_row Řádek rastru v canvasu.
 */
static inline void framebuffer_update_MZ700_screen_row ( unsigned beam_row ) {
    framebuffer_MZ700_row_render ( beam_row, framebuffer_canvas_row ( beam_row ) );
}


/**
 * @brief Nakreslí v režimu MZ-700 jen body canvasu @p from až @p to - 1 aktuálního řádku.
 *
 * V DMD 0Ch až 0Fh leží bod i řádku ve sloupci 152 + i (poloha jako
 * 640x200, viz framebuffer_DMD0C_row_render()), body @p from až @p to - 1
 * jsou tedy o 2 sloupce vlevo; sloupce 792 a 793 (pravý border geometrie 640)
 * se nemění.
 *
 * @param from První bod (0 až VIDEO_CANVAS_WIDTH).
 * @param to Bod za posledním (0 až VIDEO_CANVAS_WIDTH).
 */
static void framebuffer_MZ700_current_row_range ( unsigned from, unsigned to ) {
    if ( from >= to ) return;
    int shift = ( g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640 ) ? -2 : 0;
    framebuffer_MZ700_row_render ( g_gdg.beam_row, s_row_tmp );
    memcpy ( framebuffer_canvas_row ( g_gdg.beam_row ) + (int) from + shift, s_row_tmp + (int) from + shift, to - from );
}


/**
 * @brief IGRB bodu režimu 320x200@4 nebo 320x200@16 z kódu bodu (bity rovin I až IV).
 * @param dmd DMD režimu (bit 1 = 16 barev).
 * @param code Bity bodu: bit 0 rovina I, bit 1 rovina II, bit 2 III, bit 3 IV.
 */
static inline uint8_t framebuffer_color320 ( unsigned dmd, unsigned code ) {
    static const unsigned *const pal[4] = { &g_gdg.regPAL0, &g_gdg.regPAL1, &g_gdg.regPAL2, &g_gdg.regPAL3 };
    if ( dmd & 0x02 ) {
        if ( g_gdg.regPALGRP == ( ( code >> 2 ) & 0x03 ) ) return (uint8_t) *pal [ code & 0x03 ];
        return (uint8_t) ( code & 0x0f );
    };
    return (uint8_t) *pal [ code & 0x03 ];
}


/**
 * @brief IGRB bodu režimů 640x200 (04h až 07h) z bitů dvou řetězců rovin.
 *
 * 04h: položka z bitu rovin I / II; 05h (frame B): z bitu rovin III / IV;
 * 06h: bit I / II a bit III / IV jako bity 0 a 1 položky; 07h: bit III / IV
 * v obou bitech položky (položka 0 nebo 3). Shodné s ustáleným kreslením
 * framebuffer_MZ800_screen_row_fill_pixels().
 *
 * @param dmd DMD režimu (bit 0 = frame B, bit 1 = 4 barvy).
 * @param lo Bit roviny I (sudý bajt) / II (lichý bajt).
 * @param hi Bit roviny III (sudý bajt) / IV (lichý bajt).
 */
static inline uint8_t framebuffer_color640 ( unsigned dmd, unsigned lo, unsigned hi ) {
    static const unsigned *const pal[4] = { &g_gdg.regPAL0, &g_gdg.regPAL1, &g_gdg.regPAL2, &g_gdg.regPAL3 };
    unsigned e;
    lo &= 1;
    hi &= 1;
    if ( dmd & 0x01 ) {
        e = ( dmd & 0x02 ) ? ( hi | ( hi << 1 ) ) : hi;
    } else {
        e = lo | ( ( dmd & 0x02 ) ? ( hi << 1 ) : 0 );
    };
    return (uint8_t) *pal [ e ];
}


/**
 * @brief Bajty, které z buňky textu načte video fetch režimu MZ-700.
 *
 * Pořadí odpovídá rovinám grafického režimu: [0] vzor znaku (místo roviny I),
 * [1] čtvrté čtení (místo roviny II, viz gdg_mz700_fourth_read_addr()), [2]
 * a [3] tytéž adresy v rozšířené VRAM (místo rovin III a IV).
 *
 * @param cell Buňka 0 až 39.
 * @param out Čtyři bajty, bit 0 vlevo.
 * @pre Emu vlákno; aktuální řádek je v canvasu.
 */
static void framebuffer_MZ700_cell_bytes ( unsigned cell, uint8_t out[4] ) {
    unsigned row = g_gdg.beam_row;
    unsigned row_addr = g_gdg.row_addr_of_row [ row ];
    unsigned r = ( row - VIDEO_BEAM_CANVAS_FIRST_ROW ) % 8;
    unsigned offset = ( row_addr * 40u + cell ) & 0x03ff;
    unsigned set = ( g_memoryVRAM_I [ 0x1800 + offset ] & 0x80u ) << 4;
    unsigned pattern = set + g_memoryVRAM_I [ 0x1000 + offset ] * 8u + r;
    unsigned fourth = gdg_mz700_fourth_read_addr ( row_addr, r, cell );
    out[0] = g_memoryVRAM_I [ pattern ];
    out[1] = g_memoryVRAM_I [ fourth ];
    out[2] = g_memoryVRAM_III [ pattern ];
    out[3] = g_memoryVRAM_III [ fourth ];
}


/**
 * @brief IGRB bodu 320x200 složeného z bajtů framebuffer_MZ700_cell_bytes().
 * @param dmd Nový režim 00h až 03h.
 * @param c Čtyři bajty buňky.
 * @param i Bit 0 až 7 (bod zleva).
 */
static uint8_t framebuffer_MZ700_cell_color320 ( unsigned dmd, const uint8_t c[4], unsigned i ) {
    unsigned lo = ( ( c[0] >> i ) & 1u ) | ( ( ( c[1] >> i ) & 1u ) << 1 );
    unsigned hi = ( ( c[2] >> i ) & 1u ) | ( ( ( c[3] >> i ) & 1u ) << 1 );
    /* frame B bere položku palety z rovin III a IV */
    if ( ( dmd & 0x01 ) && ( !( dmd & 0x02 ) || ( g_gdg.regPALGRP == hi ) ) ) lo = hi;
    return framebuffer_color320 ( dmd, lo | ( hi << 2 ) );
}


/**
 * @brief Nakreslí rozhraní přepnutí z režimu MZ-700 do grafiky: konec textu a první buňku grafiky.
 *
 * Registr DMD se překlopí 6 bodů před začátkem buňky k. Buňku k už kreslí
 * nový grafický režim, ale z bajtů, které ještě načetl video fetch režimu
 * MZ-700 (framebuffer_MZ700_cell_bytes()), a v paletě, kterou po sobě režim
 * MZ-700 nechal (gdg_palette_after_mz700(): obě liché položky popředí, obě
 * sudé pozadí předchozí buňky). Buňka tak má vlastní vzor v barvách
 * předchozí buňky. Novým režimem jdou i poslední body buňky k - 1:
 * - 320x200: body -4 až -1 (bity 6 a 7), buňka k celá.
 * - 640x200: vzor se posouvá po 1 bodu; body -5 a -4 jsou bity 6 a 7, bod -3
 *   je vždy popředí, body -2 až 5 vzor a body 6 až 13 čtvrtý bajt buňky k.
 *   Bod -6 je ještě bit 5 vzoru buňky k - 1 v rovině I.
 *
 * Barvy jsou změřené na MZ-800 pro 320x200 (emu-experiments gdg-meas, měření
 * 6, test 3, řádky zápisu DMD 08h -> 00h): 102 ze 102 průchodů buněk 1 až 39
 * a 16 ze 16 průchodů buňky 0. Ostatní je z C modelu netlistu (gdg-mz800
 * c-whid-0; emu-experiments dmd640-cell, všech osm režimů s náhodným obsahem
 * VRAM) [na stroji neměřeno].
 *
 * Z DMD 0Ch až 0Fh je buňka k stejná, konec buňky k - 1 jiný: od hrany
 * registru se vysouvá zbytek její druhé poloviny (bity atributu buňky k):
 * - 320x200: body -6 a -5 bit 4 starým režimem, -4 a -3 bit 5 a -2 a -1
 *   bit 6 novým režimem. Změřeno na MZ-800 pro 0Ch -> 00h (gdg-meas,
 *   měření 19 test 2, 5 z 5 průchodů, i s celou buňkou k); C model dává
 *   o jeden posun navíc (bity 5 až 7), stejně jako u 640 -> 320 (U19).
 *   Pro 01h až 03h [na stroji neměřeno], dekódování podle C modelu.
 * - 640x200: bod -6 bit 4 starým režimem, body -5 až -3 bity 5 až 7 novým
 *   (C model, 04h až 07h) [na stroji neměřeno].
 *
 * @param x Bod canvasu, od kterého platí grafika (i mimo canvas).
 * @param new_dmd Nová hodnota DMD.
 * @pre Emu vlákno; aktuální řádek je v canvasu a jeho body před @p x jsou
 *      nakreslené v režimu MZ-700; g_gdg.regDMD je ještě starý režim;
 *      paletové registry už nastavila gdg_palette_after_mz700().
 * @post Mění jen body od hrany registru po @p x.
 */
static void framebuffer_MZ700_last_cell ( int x, unsigned new_dmd ) {
    if ( x <= 0 ) return;
    unsigned cell = (unsigned) ( x - 1 ) / 16;
    if ( cell > VIDEO_CANVAS_WIDTH / 16 ) return;
    unsigned old640 = g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640;

    uint8_t *p = framebuffer_canvas_row ( g_gdg.beam_row ) + cell * 16;
    const uint8_t col[2] = { (uint8_t) g_gdg.regPAL0, (uint8_t) g_gdg.regPAL1 };
    unsigned mode640 = new_dmd & REGISTER_DMD_FLAG_SCRW640;
    unsigned frame = ( new_dmd & 0x01 ) ? 2 : 0;     /* 640x200: roviny I a II, frame B III a IV */
    uint8_t c[4];
    unsigned i;

    if ( cell > 0 ) {
        framebuffer_MZ700_cell_bytes ( cell - 1, c );
        if ( old640 ) {
            /* Druhá polovina buňky 0Ch: bity atributu buňky k (u buňky 39 jejího čtvrtého bajtu)
             * v řetězci rovin I / II, tatáž adresa rozšířené VRAM v řetězci III / IV. */
            unsigned at = 0x1800 + ( ( g_gdg.row_addr_of_row [ g_gdg.beam_row ] * 40u + cell ) & 0x03ff );
            unsigned lo = ( cell < 40 ) ? g_memoryVRAM_I [ at ] : c[1];
            unsigned hi = ( cell < 40 ) ? g_memoryVRAM_III [ at ] : c[3];
            if ( mode640 ) {
                /* bit 4 zůstává starým režimem */
                for ( i = 5; i <= 7; i++ ) p [ (int) i - 10 ] = framebuffer_color640 ( new_dmd, lo >> i, hi >> i );
            } else {
                p[-5] = p[-6];      /* bit 4 starým režimem přes dva body */
                for ( i = 5; i <= 6; i++ ) {
                    const uint8_t b[4] = { (uint8_t) ( lo >> i ), (uint8_t) ( lo >> i ), (uint8_t) ( hi >> i ), (uint8_t) ( hi >> i ) };
                    p [ 2 * (int) i - 14 ] = p [ 2 * (int) i - 13 ] = framebuffer_MZ700_cell_color320 ( new_dmd, b, 0 );
                };
            };
        } else if ( mode640 ) {
            p[-6] = col [ ( c[0] >> 5 ) & 1u ];
            p[-5] = col [ ( c[frame] >> 6 ) & 1u ];
            p[-4] = col [ ( c[frame] >> 7 ) & 1u ];
            p[-3] = col[1];
        } else {
            p[-4] = p[-3] = framebuffer_MZ700_cell_color320 ( new_dmd, c, 6 );
            p[-2] = p[-1] = framebuffer_MZ700_cell_color320 ( new_dmd, c, 7 );
        };
    };
    if ( cell >= VIDEO_CANVAS_WIDTH / 16 ) return;
    framebuffer_MZ700_cell_bytes ( cell, c );
    for ( i = 0; i < 8; i++ ) {
        if ( mode640 ) {
            p [ (int) i - 2 ] = col [ ( c[frame] >> i ) & 1u ];
            p [ i + 6 ] = col [ ( c[frame + 1] >> i ) & 1u ];
        } else {
            p [ i * 2 ] = p [ i * 2 + 1 ] = framebuffer_MZ700_cell_color320 ( new_dmd, c, i );
        };
    };
}


/* Řádek v režimu MZ-700 na konci HBLN, viz mz800_framebuffer.h. */
void framebuffer_update_MZ700_current_screen_row ( void ) {
    unsigned late = ( s_late700_row == g_gdg.beam_row ) && ( s_late700_screen == g_gdg.total_elapsed.screens );
    s_late700_row = ~0u;
    /* Řádek už nakreslila změna režimu uprostřed řádku (framebuffer_mode700_switch()). */
    if ( g_gdg.mz700_skip_row == g_gdg.beam_row + 1 ) return;
    framebuffer_update_MZ700_screen_row ( g_gdg.beam_row );
    if ( late && !( g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640 ) ) {
        /* Zápis těsně před canvasem do znaku nebo atributu buňky 0 nebo 1 tohoto řádku: stroj je
         * přečetl dřív, kreslí je se starým bajtem (viz framebuffer_MZ700_text_write_before()). */
        unsigned first = g_gdg.row_addr_of_row [ g_gdg.beam_row ] * 40u;
        unsigned cells = 0;     /* bit c = zápis mířil do buňky c */
        uint8_t cur [ 2 ];
        unsigned i;
        for ( i = 0; i < s_late700_count; i++ ) {
            unsigned cell = ( ( s_late700_addr [ i ] & 0x07ff ) - first ) & 0x03ff;
            if ( ( cell < 2 ) && !( s_late700_addr [ i ] & 0x0400 ) ) cells |= 1u << cell;
        };
        if ( !cells ) return;
        for ( i = 0; i < s_late700_count; i++ ) {
            cur [ i ] = g_memoryVRAM [ s_late700_addr [ i ] ];
        };
        /* od posledního zápisu, aby u dvou zápisů na stejný offset platil nejstarší bajt */
        for ( i = s_late700_count; i-- > 0; ) {
            g_memoryVRAM [ s_late700_addr [ i ] ] = s_late700_old [ i ];
        };
        framebuffer_MZ700_row_render ( g_gdg.beam_row, s_row_tmp );
        for ( i = 0; i < s_late700_count; i++ ) {
            g_memoryVRAM [ s_late700_addr [ i ] ] = cur [ i ];
        };
        for ( i = 0; i < 2; i++ ) {
            if ( cells & ( 1u << i ) ) memcpy ( framebuffer_canvas_row ( g_gdg.beam_row ) + i * 16, s_row_tmp + i * 16, 16 );
        };
    };
}


/* Zápis do textové VRAM režimu MZ-700 těsně před canvasem, viz mz800_framebuffer.h. */
void framebuffer_MZ700_text_write_before ( uint16_t addr ) {
    unsigned row = g_gdg.beam_row;
    if ( ( row < VIDEO_BEAM_CANVAS_FIRST_ROW ) || ( row > VIDEO_BEAM_CANVAS_LAST_ROW ) ) return;
    unsigned col = gdg_get_beam_col ( );
    if ( ( col < FB_MZ700_CELL0_READ_E ) || ( col >= VIDEO_BEAM_CANVAS_FIRST_COLUMN ) ) return;
    /* Snímek se porovnává kvůli zápisu, po kterém se ještě před canvasem přepnulo do režimu MZ-800:
     * ten nikdo nezrušil a na stejném řádku dalšího snímku už neplatí. */
    if ( ( s_late700_row != row ) || ( s_late700_screen != g_gdg.total_elapsed.screens ) ) s_late700_count = 0;
    if ( s_late700_count >= 2 ) return;
    s_late700_row = row;
    s_late700_screen = g_gdg.total_elapsed.screens;
    s_late700_addr [ s_late700_count ] = addr;
    s_late700_old [ s_late700_count ] = g_memoryVRAM [ addr ];
    s_late700_count++;
}


void framebuffer_update_MZ700_all_rows ( void ) {
    int i;
    for ( i = VIDEO_BEAM_CANVAS_FIRST_ROW; i <= VIDEO_BEAM_CANVAS_LAST_ROW; i++ ) {
        framebuffer_update_MZ700_screen_row ( i );
    };
}


/**
 * @brief Zatemní část prvního a posledního řádku obrazu, ve které stroj border nekreslí.
 *
 * Svislé okno borderu se na stroji otevírá a zavírá uprostřed řádku, ve
 * sloupci konce canvasu: první řádek obrazu (řádek rastru 22) má border až
 * od 978 px po sestupné hraně /HSYN (977 px v režimech 640) a poslední
 * (řádek 309) jen do téhož místa; zbytek obou řádků je zatemnění (mz800-knowledge
 * hw/08a-video-timing.md, hw-measurement/vysledky.md oddíl 12; C model
 * netlistu GDG totéž, emu-experiments gdg-fuzz nález N1). Sloupec 0
 * framebufferu = 186 px, hrana je tedy ve sloupci 792, resp. 791.
 * O 1 px dřívější hraně rozhoduje u právě kresleného řádku geometrie konce
 * borderu (g_gdg.geom640_be), u ostatních DMD (hypotéza: který okamžik
 * rozhoduje při změně režimu uvnitř řádku, se neměřilo).
 *
 * @param beam_row Řádek framebufferu; jiný než první a poslední nemění.
 * @pre Emu vlákno; řádek je ve framebufferu nakreslený.
 * @post Řádek 0 má sloupce před hranou černé (IGRB 0), poslední řádek sloupce od hrany.
 */
static void framebuffer_border_vblank_mask ( unsigned beam_row ) {
    if ( ( beam_row != 0 ) && ( beam_row != VIDEO_BEAM_DISPLAY_LAST_ROW ) ) return;
    unsigned g640 = ( beam_row == g_gdg.beam_row ) ? g_gdg.geom640_be : GDG_DMD_IS_GEOM640 ( g_gdg.regDMD );
    unsigned edge = VIDEO_BEAM_BORDER_RIGHT_FIRST_COLUMN - 2 - ( g640 ? 1u : 0u );
    uint8_t *p = g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH;
    if ( beam_row == 0 ) {
        memset ( p, 0x00, edge );
    } else {
        memset ( p + edge, 0x00, VIDEO_DISPLAY_WIDTH - edge );
    };
}


/*
 * 
 * Na konci viditelneho radku zaktualizujeme aktualni radek borderu ve framebufferu.
 * 
 */
void framebuffer_border_current_row_fill ( void ) {

    /* Pokud uz je radek ve framebufferu hotov, tak jdeme pryc */
    if ( g_gdg.last_updated_border_pixel == VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1 ) return;

    unsigned beam_row = g_gdg.beam_row;
    uint8_t *p = g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH;

    if ( ( beam_row < VIDEO_BORDER_TOP_HEIGHT ) || ( beam_row > VIDEO_BORDER_TOP_HEIGHT + VIDEO_CANVAS_HEIGHT - 1 ) ) {
        memset ( &p [ g_gdg.last_updated_border_pixel ], g_gdg.regBOR, VIDEO_DISPLAY_WIDTH - g_gdg.last_updated_border_pixel );
    } else {
        unsigned left_end = framebuffer_border_left_end ( beam_row );
        if ( g_gdg.last_updated_border_pixel < left_end ) {
            memset ( &p [ g_gdg.last_updated_border_pixel ], g_gdg.regBOR, left_end - g_gdg.last_updated_border_pixel );
        };
        unsigned right_first = framebuffer_border_right_first ( beam_row );
        unsigned pos_x = ( g_gdg.last_updated_border_pixel >= right_first ) ? g_gdg.last_updated_border_pixel : right_first;
        memset ( &p [ pos_x ], g_gdg.regBOR, VIDEO_DISPLAY_WIDTH - pos_x );
    };

    /* Krátký řádek (CKSW = 1): viditelná část končí o row_shrink bodů dřív,
     * zbytek řádku ve framebufferu je zatemnění (černá, IGRB 0). V režimu
     * 640 končí border o 1 px dřív (1113 px místo 1114, v krátkém řádku
     * 1097 místo 1098). */
    unsigned end = framebuffer_visible_end ( beam_row );
    if ( end < VIDEO_DISPLAY_WIDTH ) {
        memset ( &p [ end ], 0x00, VIDEO_DISPLAY_WIDTH - end );
    };
    framebuffer_border_vblank_mask ( beam_row );
}


/* Oprava konce borderu po pozdní změně geometrie, viz mz800_framebuffer.h. */
void framebuffer_border_end_refresh ( void ) {
    unsigned beam_row = g_gdg.beam_row;
    if ( beam_row > VIDEO_BEAM_DISPLAY_LAST_ROW ) return;
    /* Viditelná část řádku ještě není uzavřená: nakreslí se s novou geometrií sama. */
    if ( g_gdg.last_updated_border_pixel != VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1 ) return;
    unsigned end320 = framebuffer_visible_end_of ( g_gdg.row_shrink, 0 );
    uint8_t *p = g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH;
    p [ end320 - 1 ] = (uint8_t) ( g_gdg.geom640_be ? 0x00 : g_gdg.regBOR );
    framebuffer_border_vblank_mask ( beam_row );
    if ( framebuffer_row_geometry_update ( ) ) g_framebuffer.border_changes = SCRSTS_THIS_IS_CHANGED;
}


/**
 * @brief Přebarví už nakreslený border řádku ve sloupcích @p col až @p end - 1.
 *
 * Body canvasu nechává být. Konec ořízne na viditelnou šířku řádku
 * (zatemnění krátkého řádku při CKSW = 1 zůstává černé).
 *
 * @param beam_row Řádek framebufferu (viditelný).
 * @param col      První sloupec s novou barvou.
 * @param end      První sloupec, který se už nemění.
 * @param value    Nová barva borderu.
 * @pre Sloupce col až end - 1 jsou ve framebufferu nakreslené.
 */
static void framebuffer_border_repaint ( unsigned beam_row, unsigned col, unsigned end, unsigned value ) {
    unsigned vis_end = framebuffer_visible_end ( beam_row );
    if ( end > vis_end ) end = vis_end;
    if ( col >= end ) return;
    uint8_t *p = g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH;

    if ( ( beam_row <= VIDEO_BEAM_BORDER_TOP_LAST_ROW ) || ( beam_row >= VIDEO_BEAM_BORDER_BOTOM_FIRST_ROW ) ) {
        memset ( &p [ col ], value, end - col );
        framebuffer_border_vblank_mask ( beam_row );
        return;
    };
    unsigned left_end_col = framebuffer_border_left_end ( beam_row );
    if ( col < left_end_col ) {
        unsigned left_end = ( end < left_end_col ) ? end : left_end_col;
        memset ( &p [ col ], value, left_end - col );
    };
    unsigned right_first = framebuffer_border_right_first ( beam_row );
    unsigned start = ( col > right_first ) ? col : right_first;
    if ( start < end ) {
        memset ( &p [ start ], value, end - start );
    };
}


/**
 * @brief Společné tělo framebuffer_border_changed() a framebuffer_border_write().
 *
 * @param write     0 = jen dokreslit starou barvou po paprsek;
 *                  1 = zápis nové barvy (místo změny je před koncem M-cyklu).
 * @param new_value Nová barva borderu (jen při write = 1).
 */
static inline void framebuffer_border_paint ( int write, unsigned new_value ) {

    g_framebuffer.border_changes = SCRSTS_THIS_IS_CHANGED;

    /* Pozice od začátku aktuálního řádku (délka řádku závisí na CKSW).
     * Změnu na hranici dvou řádků nebo snímků, jejíž konec řádku ještě není
     * zpracovaný, gdg_get_beam_pos() přiřadí následujícímu řádku. */
    unsigned beam_row;
    unsigned beam_col = gdg_get_beam_pos ( g_gdg.total_elapsed.ticks, &beam_row );

    /* Pokud jsme na radku, ktery je mimo viditelnou oblast, tak neni potreba aktualizovat framebuffer. */
    if ( beam_row > VIDEO_BEAM_DISPLAY_LAST_ROW ) return;

    /* Barva se mění už během zápisového pulzu: v 320x200 a v režimu MZ-700
     * na sudém sloupci, v režimech s bitem 2 registru DMD (640x200, 0Ch až
     * 0Fh) v rastru 1 px vždy o GDG_BORDER_WR_LEAD_TICKS + 1 před koncem
     * M-cyklu. Změna před sloupcem 0 padla do zatemnění na konci předchozího
     * řádku: celý tento řádek má novou barvu a není co dokreslovat. */
    if ( write ) {
        unsigned lead = GDG_BORDER_WR_LEAD_TICKS
                        + ( ( g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640 ) ? 1u : ( ( beam_col + GDG_BORDER_WR_LEAD_TICKS ) & 1u ) );
        if ( beam_col <= lead ) return;
        beam_col -= lead;
    };

    /* Řádek je ve framebufferu už nakreslený za místo změny (uzavřený řádek,
     * nebo dokreslení po paprsek při pauze): při zápisu tu část přebarvit
     * novou barvou, jinak není co dělat. */
    if ( ( beam_row == g_gdg.beam_row )
         && ( ( beam_col <= g_gdg.last_updated_border_pixel )
              || ( g_gdg.last_updated_border_pixel == VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1 ) ) ) {
        if ( write ) framebuffer_border_repaint ( beam_row, beam_col, g_gdg.last_updated_border_pixel, new_value );
        return;
    };

    /* Pokud doslo ke zmene na zacatku framebufferu, tak neni co updatovat. */
    if ( beam_col == 0 ) return;

    /* Osetreni maximalni horni hranice paprsku na radku. */
    beam_col = ( beam_col > VIDEO_BEAM_DISPLAY_LAST_COLUMN ) ? ( VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1 ) : beam_col;

    /* V krátkém řádku (CKSW = 1) končí viditelná část o row_shrink bodů dřív;
     * dál už se border nekreslí (zatemnění doplní konec viditelné části). */
    if ( ( beam_row == g_gdg.beam_row ) && ( beam_col > framebuffer_visible_end ( beam_row ) ) ) {
        beam_col = framebuffer_visible_end ( beam_row );
    };

    /* */
    if ( beam_row != g_gdg.beam_row ) {
        g_gdg.last_updated_border_pixel = 0;
    }
    /*
     *  Nyni provedeme aktualizaci framebufferu. 
     *  Ulozime stav od posledni aktualizace po nynejsi pozici - 1.
     *  Do last_updated ulozime pozici od ktere bude platit novy stav.
     *  Pokud do last_updated ulozime DISPLAY_VISIBLE_LAST_COLUMN + 1, tak to znamena, ze uz je cely radek hotovy.
     */
    uint8_t *p = g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH;

    /* Jsme v hornim, nebo dolnim borderu? */
    if ( ( beam_row <= VIDEO_BEAM_BORDER_TOP_LAST_ROW ) || ( beam_row >= VIDEO_BEAM_BORDER_BOTOM_FIRST_ROW ) ) {
        memset ( &p [ g_gdg.last_updated_border_pixel ], g_gdg.regBOR, beam_col - g_gdg.last_updated_border_pixel );

        g_gdg.last_updated_border_pixel = beam_col;

    } else {

        /* Je potreba aktualizovat levy border? (Konec levého borderu závisí
         * na režimu na začátku canvasu; rozhodne se dřív, než ho paprsek
         * dosáhne, viz gdg_geometry_dmd_written().) */
        unsigned left_end = framebuffer_border_left_end ( beam_row );
        if ( g_gdg.last_updated_border_pixel < left_end ) {

            unsigned last_pixel = ( beam_col < left_end ) ? beam_col : left_end;
            memset ( &p [ g_gdg.last_updated_border_pixel ], g_gdg.regBOR, last_pixel - g_gdg.last_updated_border_pixel );

            g_gdg.last_updated_border_pixel = last_pixel;
        };

        /* Je potreba aktualizovat pravy border? */
        unsigned right_first = framebuffer_border_right_first ( beam_row );
        if ( beam_col >= right_first ) {

            unsigned start_pixel = ( g_gdg.last_updated_border_pixel >= right_first ) ? g_gdg.last_updated_border_pixel : right_first;
            memset ( &p [ start_pixel ], g_gdg.regBOR, beam_col - start_pixel );

            g_gdg.last_updated_border_pixel = beam_col;
        };
    };
}


/* Dokreslení borderu po paprsek, viz mz800_framebuffer.h. */
void framebuffer_border_changed ( void ) {
    framebuffer_border_paint ( 0, 0 );
}


/* Zápis nové barvy borderu, viz mz800_framebuffer.h. */
void framebuffer_border_write ( unsigned new_value ) {
    framebuffer_border_paint ( 1, new_value );
}


/**
 * @brief O kolik sloupců za koncem M-cyklu zápisu do VRAM ještě leží buňka, kterou video fetch už přečetl.
 *
 * Na MZ-800 (mz800-knowledge hw-measurement/vysledky.md, oddíl 18, U8 po
 * 1 px) se zapsaný bajt v řádku zápisu ukáže, jestliže T1 zápisu je nejvýš
 * 626,5 px a buňka začíná v 660 px (320x200) nebo 658 px (640x200); od
 * 627,5 px ne, a to v obou režimech na stejném místě. Buňka k (340 + 16k px
 * v mřížce 320) se tedy čte asi 33,5 px před svým začátkem. Bez čekání je T1
 * = konec M-cyklu na stroji - 15 px a konec M-cyklu emulátoru E (sloupec)
 * leží v konci na stroji + 0,5 px - 186; zápis s T1 = 626,5 px má E = 456.
 * Čtená buňka je ta s 16k < (E - 154) + 17,5, pro celé E tedy 16k <= E - 154
 * + 17 (proto konstanta 17). Ověřeno vyhodnocením programu
 * gdg_meas12 v emulátoru skriptem explore12.py: meze U8 po 1 px jako na stroji.
 */
#define FB_VRAM_WR_FETCHED_AHEAD 17

void framebuffer_MZ800_screen_changed ( void ) {
    g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED;
    unsigned column = gdg_get_beam_col ( );
    if ( ( column > VIDEO_BEAM_CANVAS_LAST_COLUMN ) || ( g_gdg.beam_row < VIDEO_BEAM_CANVAS_FIRST_ROW ) || ( g_gdg.beam_row > VIDEO_BEAM_CANVAS_LAST_ROW ) ) return;
    /* Buňky, které video fetch už přečetl, se dokreslí se starým obsahem VRAM
     * (volá se před zápisem). Čekací takty zápisu posunou konec M-cyklu
     * a s ním i mez (hypotéza, změřeno jen bez čekání). */
    int x = (int) column - (int) VIDEO_BEAM_CANVAS_FIRST_COLUMN + FB_VRAM_WR_FETCHED_AHEAD;
    if ( x < 0 ) return;
    unsigned lim = ( (unsigned) x / 16u + 1u ) * 16u;
    if ( lim > VIDEO_CANVAS_WIDTH ) lim = VIDEO_CANVAS_WIDTH;
    /* v režimu 640 je buňka k v bodech 16k až 16k + 15 = sloupcích canvasu 16k - 2 až 16k + 13 */
    if ( g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640 ) lim -= 2;
    framebuffer_MZ800_current_screen_row_fill ( lim );
}


/**
 * @name Rozpracovaný bajt řádku grafiky
 *
 * Bajty rovin VRAM právě kreslené buňky (16 bodů canvasu), posouvané vpravo
 * o bit za každý nakreslený bod (pár bodů v režimu 320). Platí přes volání:
 * pokračování od bodu uvnitř buňky předpokládá, že předchozí volání pro
 * tentýž řádek buňku načetlo. Po dokreslení celé buňky jsou roviny, které
 * režim načítá, nulové; ostatní si drží hodnotu z dřívějška.
 * @{
 */
static unsigned s_fb_vram_data1 = 0; /**< Rovina I. */
static unsigned s_fb_vram_data2 = 0; /**< Rovina II. */
static unsigned s_fb_vram_data3 = 0; /**< Rovina III. */
static unsigned s_fb_vram_data4 = 0; /**< Rovina IV. */
/** @} */


/**
 * @brief Nakreslí část řádku canvasu v grafickém režimu bod po bodu.
 *
 * Obecná cesta: začíná i končí kdekoli uvnitř buňky. Celé buňky kreslí
 * rychleji framebuffer_MZ800_screen_row_fill(), která tuto funkci volá jen
 * pro neúplnou buňku na začátku a na konci.
 *
 * @param beam_row Řádek rastru v canvasu.
 * @param pos_X První kreslený bod canvasu.
 * @param last_pixel Bod canvasu za posledním kresleným (sudý).
 * @param dst Cíl: první bod canvasu řádku (framebuffer nebo pomocný řádek).
 * @param cell Bajty rovin I až IV jedné buňky, které se použijí místo VRAM
 *        (rozsah pak smí být nejvýš jedna buňka); NULL = číst z VRAM.
 * @return Bod canvasu, kam se dokreslilo.
 * @pre Emu vlákno; při pos_X uvnitř buňky platí s_fb_vram_data1 až 4.
 */
static inline unsigned framebuffer_MZ800_screen_row_fill_pixels ( unsigned beam_row, unsigned pos_X, unsigned last_pixel, uint8_t *dst, const uint8_t *cell ) {

    uint8_t *p = dst + pos_X;

    /* Řádek VRAM podle čítače adresy řádku (st_GDG.row_addr): po přepnutí
     * z režimu MZ-700 uprostřed snímku není roven řádku canvasu. */
    unsigned vram_addr;
    vram_addr = ( pos_X / 16 ) + ( g_gdg.row_addr_of_row [ beam_row ] * 40 );
    if ( pos_X % 16 ) vram_addr++;

    unsigned plt_code;
    unsigned IGRB_output;

    /* Neosazené rozšíření VRAM: g_memoryVRAM_III/IV ukazují na samé 0FFh
     * (mz800_memory_set_exvram()). */
    const uint8_t *plane1 = cell ? &cell [ 0 ] : g_memoryVRAM_I;
    const uint8_t *plane2 = cell ? &cell [ 1 ] : g_memoryVRAM_II;
    const uint8_t *plane3 = cell ? &cell [ 2 ] : g_memoryVRAM_III;
    const uint8_t *plane4 = cell ? &cell [ 3 ] : g_memoryVRAM_IV;

    switch ( g_gdg.regDMD & 0x07 ) {

            /* 320x200 @ 4/A */
        case 0x00:
            while ( pos_X < last_pixel ) {

                if ( 0 == ( pos_X & 0x0f ) ) {
                    unsigned real_vram_addr = cell ? 0 : hwscroll_shift_addr ( vram_addr++ );
                    s_fb_vram_data1 = plane1 [ real_vram_addr ];
                    s_fb_vram_data2 = plane2 [ real_vram_addr ];
                };

                plt_code = BIT0POS ( s_fb_vram_data2, 1 ) | BIT0POS ( s_fb_vram_data1, 0 );

                switch ( plt_code ) {
                    case 0:
                        IGRB_output = g_gdg.regPAL0;
                        break;
                    case 1:
                        IGRB_output = g_gdg.regPAL1;
                        break;
                    case 2:
                        IGRB_output = g_gdg.regPAL2;
                        break;
                    case 3:
                        IGRB_output = g_gdg.regPAL3;
                        break;
                };

                *p++ = IGRB_output;
                *p++ = IGRB_output;

                s_fb_vram_data1 = s_fb_vram_data1 >> 1;
                s_fb_vram_data2 = s_fb_vram_data2 >> 1;

                pos_X += 2;
            };
            break;


            /* 320x200 @ 4/B */
        case 0x01:
            while ( pos_X < last_pixel ) {

                if ( 0 == ( pos_X & 0x0f ) ) {
                    unsigned real_vram_addr = cell ? 0 : hwscroll_shift_addr ( vram_addr++ );
                    s_fb_vram_data3 = plane3 [ real_vram_addr ];
                    s_fb_vram_data4 = plane4 [ real_vram_addr ];
                };

                plt_code = BIT0POS ( s_fb_vram_data4, 1 ) | BIT0POS ( s_fb_vram_data3, 0 );

                switch ( plt_code ) {
                    case 0:
                        IGRB_output = g_gdg.regPAL0;
                        break;
                    case 1:
                        IGRB_output = g_gdg.regPAL1;
                        break;
                    case 2:
                        IGRB_output = g_gdg.regPAL2;
                        break;
                    case 3:
                        IGRB_output = g_gdg.regPAL3;
                        break;
                };

                *p++ = IGRB_output;
                *p++ = IGRB_output;

                s_fb_vram_data3 = s_fb_vram_data3 >> 1;
                s_fb_vram_data4 = s_fb_vram_data4 >> 1;

                pos_X += 2;
            };
            break;


            /* 320x200 @ 16 */
        case 0x02:
            while ( pos_X < last_pixel ) {
                if ( 0 == ( pos_X & 0x0f ) ) {
                    unsigned real_vram_addr = cell ? 0 : hwscroll_shift_addr ( vram_addr++ );
                    s_fb_vram_data1 = plane1 [ real_vram_addr ];
                    s_fb_vram_data2 = plane2 [ real_vram_addr ];
                    s_fb_vram_data3 = plane3 [ real_vram_addr ];
                    s_fb_vram_data4 = plane4 [ real_vram_addr ];
                };

                plt_code = BIT0POS ( s_fb_vram_data4, 3 ) | BIT0POS ( s_fb_vram_data3, 2 ) | BIT0POS ( s_fb_vram_data2, 1 ) | BIT0POS ( s_fb_vram_data1, 0 );

                if ( g_gdg.regPALGRP == ( ( plt_code >> 2 ) & 0x03 ) ) {
                    switch ( plt_code & 0x03 ) {
                        case 0:
                            IGRB_output = g_gdg.regPAL0;
                            break;
                        case 1:
                            IGRB_output = g_gdg.regPAL1;
                            break;
                        case 2:
                            IGRB_output = g_gdg.regPAL2;
                            break;
                        case 3:
                            IGRB_output = g_gdg.regPAL3;
                            break;
                    };
                } else {
                    IGRB_output = plt_code;
                };

                *p++ = IGRB_output;
                *p++ = IGRB_output;

                s_fb_vram_data1 = s_fb_vram_data1 >> 1;
                s_fb_vram_data2 = s_fb_vram_data2 >> 1;
                s_fb_vram_data3 = s_fb_vram_data3 >> 1;
                s_fb_vram_data4 = s_fb_vram_data4 >> 1;

                pos_X += 2;
            };
            break;


            /* 320x200 @ 16 undoc */
        case 0x03:
            while ( pos_X < last_pixel ) {

                if ( 0 == ( pos_X & 0x0f ) ) {
                    unsigned real_vram_addr = cell ? 0 : hwscroll_shift_addr ( vram_addr++ );
                    s_fb_vram_data1 = plane1 [ real_vram_addr ];
                    s_fb_vram_data2 = plane2 [ real_vram_addr ];
                    s_fb_vram_data3 = plane3 [ real_vram_addr ];
                    s_fb_vram_data4 = plane4 [ real_vram_addr ];
                };

                if ( g_gdg.regPALGRP == ( BIT0POS ( s_fb_vram_data4, 1 ) | BIT0POS ( s_fb_vram_data3, 0 ) ) ) {
                    plt_code = BIT0POS ( s_fb_vram_data4, 3 ) | BIT0POS ( s_fb_vram_data3, 2 ) | BIT0POS ( s_fb_vram_data4, 1 ) | BIT0POS ( s_fb_vram_data3, 0 );
                } else {
                    plt_code = BIT0POS ( s_fb_vram_data4, 3 ) | BIT0POS ( s_fb_vram_data3, 2 ) | BIT0POS ( s_fb_vram_data2, 1 ) | BIT0POS ( s_fb_vram_data1, 0 );
                };

                if ( g_gdg.regPALGRP == ( ( plt_code >> 2 ) & 0x03 ) ) {
                    switch ( plt_code & 0x03 ) {
                        case 0:
                            IGRB_output = g_gdg.regPAL0;
                            break;
                        case 1:
                            IGRB_output = g_gdg.regPAL1;
                            break;
                        case 2:
                            IGRB_output = g_gdg.regPAL2;
                            break;
                        case 3:
                            IGRB_output = g_gdg.regPAL3;
                            break;
                    };
                } else {
                    IGRB_output = plt_code;
                };

                *p++ = IGRB_output;
                *p++ = IGRB_output;

                s_fb_vram_data1 = s_fb_vram_data1 >> 1;
                s_fb_vram_data2 = s_fb_vram_data2 >> 1;
                s_fb_vram_data3 = s_fb_vram_data3 >> 1;
                s_fb_vram_data4 = s_fb_vram_data4 >> 1;

                pos_X += 2;
            };
            break;


            /* 640x200 @ 2/A */
        case 0x04:
            while ( pos_X < last_pixel ) {

                if ( 0 == ( pos_X & 0x0f ) ) {
                    unsigned real_vram_addr = cell ? 0 : hwscroll_shift_addr ( vram_addr++ );
                    s_fb_vram_data1 = plane1 [ real_vram_addr ];
                    s_fb_vram_data2 = plane2 [ real_vram_addr ];
                };

                if ( 0x00 == ( pos_X & 0x08 ) ) {
                    /* sudy bajt */
                    plt_code = BIT0POS ( s_fb_vram_data1, 0 );
                    s_fb_vram_data1 = s_fb_vram_data1 >> 1;
                } else {
                    /* lichy bajt */
                    plt_code = BIT0POS ( s_fb_vram_data2, 0 );
                    s_fb_vram_data2 = s_fb_vram_data2 >> 1;
                };

                switch ( plt_code ) {
                    case 0:
                        IGRB_output = g_gdg.regPAL0;
                        break;
                    case 1:
                        IGRB_output = g_gdg.regPAL1;
                        break;
                };

                *p++ = IGRB_output;

                pos_X++;
            };
            break;


            /* 640x200 @ 2/B */
        case 0x05:
            while ( pos_X < last_pixel ) {

                if ( 0 == ( pos_X & 0x0f ) ) {
                    unsigned real_vram_addr = cell ? 0 : hwscroll_shift_addr ( vram_addr++ );
                    s_fb_vram_data3 = plane3 [ real_vram_addr ];
                    s_fb_vram_data4 = plane4 [ real_vram_addr ];
                };

                if ( 0x00 == ( pos_X & 0x08 ) ) {
                    /* sudy bajt */
                    plt_code = BIT0POS ( s_fb_vram_data3, 0 );
                    s_fb_vram_data3 = s_fb_vram_data3 >> 1;
                } else {
                    /* lichy bajt */
                    plt_code = BIT0POS ( s_fb_vram_data4, 0 );
                    s_fb_vram_data4 = s_fb_vram_data4 >> 1;
                };

                switch ( plt_code ) {
                    case 0:
                        IGRB_output = g_gdg.regPAL0;
                        break;
                    case 1:
                        IGRB_output = g_gdg.regPAL1;
                        break;
                };

                *p++ = IGRB_output;

                pos_X++;
            };
            break;


            /* 640x200 @ 4 */
        case 0x06:
            while ( pos_X < last_pixel ) {

                if ( 0 == ( pos_X & 0x0f ) ) {
                    unsigned real_vram_addr = cell ? 0 : hwscroll_shift_addr ( vram_addr++ );
                    s_fb_vram_data1 = plane1 [ real_vram_addr ];
                    s_fb_vram_data2 = plane2 [ real_vram_addr ];
                    s_fb_vram_data3 = plane3 [ real_vram_addr ];
                    s_fb_vram_data4 = plane4 [ real_vram_addr ];
                };

                if ( 0x00 == ( pos_X & 0x08 ) ) {
                    /* sudy bajt */
                    plt_code = BIT0POS ( s_fb_vram_data3, 1 ) | BIT0POS ( s_fb_vram_data1, 0 );
                    s_fb_vram_data1 = s_fb_vram_data1 >> 1;
                    s_fb_vram_data3 = s_fb_vram_data3 >> 1;
                } else {
                    /* lichy bajt */
                    plt_code = BIT0POS ( s_fb_vram_data4, 1 ) | BIT0POS ( s_fb_vram_data2, 0 );
                    s_fb_vram_data2 = s_fb_vram_data2 >> 1;
                    s_fb_vram_data4 = s_fb_vram_data4 >> 1;
                };

                switch ( plt_code ) {
                    case 0:
                        IGRB_output = g_gdg.regPAL0;
                        break;
                    case 1:
                        IGRB_output = g_gdg.regPAL1;
                        break;
                    case 2:
                        IGRB_output = g_gdg.regPAL2;
                        break;
                    case 3:
                        IGRB_output = g_gdg.regPAL3;
                        break;
                };

                *p++ = IGRB_output;

                pos_X++;
            };
            break;


            /* 640x200 @ 4 undoc */
        case 0x07:
            while ( pos_X < last_pixel ) {

                if ( 0 == ( pos_X & 0x0f ) ) {
                    unsigned real_vram_addr = cell ? 0 : hwscroll_shift_addr ( vram_addr++ );
                    s_fb_vram_data3 = plane3 [ real_vram_addr ];
                    s_fb_vram_data4 = plane4 [ real_vram_addr ];
                };

                if ( 0x00 == ( pos_X & 0x08 ) ) {
                    /* sudy bajt */
                    plt_code = BIT0POS ( s_fb_vram_data3, 1 ) | BIT0POS ( s_fb_vram_data3, 0 );
                    s_fb_vram_data3 = s_fb_vram_data3 >> 1;
                } else {
                    /* lichy bajt */
                    plt_code = BIT0POS ( s_fb_vram_data4, 1 ) | BIT0POS ( s_fb_vram_data4, 0 );
                    s_fb_vram_data4 = s_fb_vram_data4 >> 1;
                };

                switch ( plt_code ) {
                    case 0:
                        IGRB_output = g_gdg.regPAL0;
                        break;
                    case 1:
                        IGRB_output = g_gdg.regPAL1;
                        break;
                    case 2:
                        IGRB_output = g_gdg.regPAL2;
                        break;
                    case 3:
                        IGRB_output = g_gdg.regPAL3;
                        break;
                };

                *p++ = IGRB_output;

                pos_X++;
            };
            break;
    };
    return pos_X;
}




/**
 * @brief Rozloží bity bajtu do osmi bajtů (bit i do bajtu i, hodnota 0 nebo 1).
 *
 * @param b Bajt roviny VRAM (bit 0 = první bod zleva).
 * @return Osm bajtů v pořadí bodů: nejnižší bajt patří prvnímu bodu.
 */
static inline uint64_t framebuffer_spread_bits ( unsigned b ) {
    uint64_t x = ( (uint64_t) ( b & 0xffu ) * 0x0101010101010101ULL ) & 0x8040201008040201ULL;
    return ( ( x + 0x7f7f7f7f7f7f7f7fULL ) >> 7 ) & 0x0101010101010101ULL;
}


/**
 * @brief Nakreslí řádek canvasu v grafickém režimu od g_gdg.screen_need_update_from po @p last_pixel.
 *
 * Celé buňky (16 bodů canvasu od hranice buňky) kreslí naráz: kódy osmi bodů
 * složí z bajtů rovin a barvy vezme z tabulky sestavené z palety. Neúplnou
 * buňku na začátku a na konci kreslí framebuffer_MZ800_screen_row_fill_pixels().
 * Výsledek včetně stavu rozpracovaného bajtu (s_fb_vram_data1 až 4) je shodný
 * s kreslením bod po bodu; kreslení řádku bod po bodu bylo v profilu běhu
 * MAX SPEED u grafických programů nejdražší položkou vlákna emulátoru.
 *
 * @param beam_row Řádek rastru v canvasu.
 * @param last_pixel Bod canvasu za posledním kresleným (sudý).
 * @param dst Cíl: první bod canvasu řádku (framebuffer nebo pomocný řádek).
 * @return Bod canvasu, kam se dokreslilo.
 * @pre Emu vlákno; paleta, DMD a scroll se během volání nemění.
 */
static inline unsigned framebuffer_MZ800_screen_row_fill ( unsigned beam_row, unsigned last_pixel, uint8_t *dst ) {
    unsigned pos_X = g_gdg.screen_need_update_from;

    /* neúplná buňka na začátku */
    if ( ( pos_X & 0x0f ) && ( pos_X < last_pixel ) ) {
        unsigned head_end = ( pos_X + 15u ) & ~15u;
        if ( head_end > last_pixel ) head_end = last_pixel;
        pos_X = framebuffer_MZ800_screen_row_fill_pixels ( beam_row, pos_X, head_end, dst, NULL );
    };

    if ( ( 0 == ( pos_X & 0x0f ) ) && ( pos_X + 16u <= last_pixel ) ) {
        const unsigned mode = g_gdg.regDMD & 0x07;
        unsigned vram_addr = ( pos_X / 16 ) + ( g_gdg.row_addr_of_row [ beam_row ] * 40 );
        uint8_t *p = dst + pos_X;

        /* Barva bodu podle jeho kódu. Režimy se 4 barvami a 640x200: paleta.
         * 320x200 @ 16: kód ve skupině palety (regPALGRP) jde přes paletu,
         * jinak je barvou přímo kód. */
        uint8_t lut [ 16 ];
        lut [ 0 ] = (uint8_t) g_gdg.regPAL0;
        lut [ 1 ] = (uint8_t) g_gdg.regPAL1;
        lut [ 2 ] = (uint8_t) g_gdg.regPAL2;
        lut [ 3 ] = (uint8_t) g_gdg.regPAL3;
        if ( ( mode == 0x02 ) || ( mode == 0x03 ) ) {
            uint8_t lut16 [ 16 ];
            for ( unsigned c = 0; c < 16; c++ ) {
                lut16 [ c ] = ( g_gdg.regPALGRP == ( ( c >> 2 ) & 0x03 ) ) ? lut [ c & 0x03 ] : (uint8_t) c;
            };
            for ( unsigned c = 0; c < 16; c++ ) {
                unsigned plt_code = c;
                /* nedokumentovaný režim: ve skupině palety nahradí roviny I a II roviny III a IV */
                if ( ( mode == 0x03 ) && ( g_gdg.regPALGRP == ( ( c >> 2 ) & 0x03 ) ) ) plt_code = ( c & 0x0c ) | ( ( c >> 2 ) & 0x03 );
                lut [ c ] = lut16 [ plt_code ];
            };
        };

        do {
            unsigned real_vram_addr = hwscroll_shift_addr ( vram_addr++ );
            uint64_t codes_a;
            uint64_t codes_b = 0;

            switch ( mode ) {
                case 0x00: /* 320x200 @ 4/A */
                    codes_a = framebuffer_spread_bits ( g_memoryVRAM_I [ real_vram_addr ] )
                            | ( framebuffer_spread_bits ( g_memoryVRAM_II [ real_vram_addr ] ) << 1 );
                    s_fb_vram_data1 = 0;
                    s_fb_vram_data2 = 0;
                    break;
                case 0x01: /* 320x200 @ 4/B */
                    codes_a = framebuffer_spread_bits ( g_memoryVRAM_III [ real_vram_addr ] )
                            | ( framebuffer_spread_bits ( g_memoryVRAM_IV [ real_vram_addr ] ) << 1 );
                    s_fb_vram_data3 = 0;
                    s_fb_vram_data4 = 0;
                    break;
                case 0x02: /* 320x200 @ 16 */
                case 0x03: /* 320x200 @ 16 undoc */
                    codes_a = framebuffer_spread_bits ( g_memoryVRAM_I [ real_vram_addr ] )
                            | ( framebuffer_spread_bits ( g_memoryVRAM_II [ real_vram_addr ] ) << 1 )
                            | ( framebuffer_spread_bits ( g_memoryVRAM_III [ real_vram_addr ] ) << 2 )
                            | ( framebuffer_spread_bits ( g_memoryVRAM_IV [ real_vram_addr ] ) << 3 );
                    s_fb_vram_data1 = 0;
                    s_fb_vram_data2 = 0;
                    s_fb_vram_data3 = 0;
                    s_fb_vram_data4 = 0;
                    break;
                case 0x04: /* 640x200 @ 2/A */
                    codes_a = framebuffer_spread_bits ( g_memoryVRAM_I [ real_vram_addr ] );
                    codes_b = framebuffer_spread_bits ( g_memoryVRAM_II [ real_vram_addr ] );
                    s_fb_vram_data1 = 0;
                    s_fb_vram_data2 = 0;
                    break;
                case 0x05: /* 640x200 @ 2/B */
                    codes_a = framebuffer_spread_bits ( g_memoryVRAM_III [ real_vram_addr ] );
                    codes_b = framebuffer_spread_bits ( g_memoryVRAM_IV [ real_vram_addr ] );
                    s_fb_vram_data3 = 0;
                    s_fb_vram_data4 = 0;
                    break;
                case 0x06: /* 640x200 @ 4 */
                    codes_a = framebuffer_spread_bits ( g_memoryVRAM_I [ real_vram_addr ] )
                            | ( framebuffer_spread_bits ( g_memoryVRAM_III [ real_vram_addr ] ) << 1 );
                    codes_b = framebuffer_spread_bits ( g_memoryVRAM_II [ real_vram_addr ] )
                            | ( framebuffer_spread_bits ( g_memoryVRAM_IV [ real_vram_addr ] ) << 1 );
                    s_fb_vram_data1 = 0;
                    s_fb_vram_data2 = 0;
                    s_fb_vram_data3 = 0;
                    s_fb_vram_data4 = 0;
                    break;
                default: /* 0x07: 640x200 @ 4 undoc - oba bity kódu z téže roviny */
                    codes_a = framebuffer_spread_bits ( g_memoryVRAM_III [ real_vram_addr ] ) * 3u;
                    codes_b = framebuffer_spread_bits ( g_memoryVRAM_IV [ real_vram_addr ] ) * 3u;
                    s_fb_vram_data3 = 0;
                    s_fb_vram_data4 = 0;
                    break;
            };

            if ( mode & 0x04 ) {
                /* 640: bod na bit, sudý bajt a po něm lichý */
                for ( unsigned i = 0; i < 8; i++ ) {
                    p [ i ] = lut [ ( codes_a >> ( 8 * i ) ) & 0x0f ];
                    p [ 8 + i ] = lut [ ( codes_b >> ( 8 * i ) ) & 0x0f ];
                };
            } else {
                /* 320: dva body na bit */
                for ( unsigned i = 0; i < 8; i++ ) {
                    uint8_t v = lut [ ( codes_a >> ( 8 * i ) ) & 0x0f ];
                    p [ 2 * i ] = v;
                    p [ 2 * i + 1 ] = v;
                };
            };
            p += 16;
            pos_X += 16;
        } while ( pos_X + 16u <= last_pixel );
    };

    /* neúplná buňka na konci (nebo kreslení od lichého bodu, které hranici buňky nepotká) */
    if ( pos_X < last_pixel ) {
        pos_X = framebuffer_MZ800_screen_row_fill_pixels ( beam_row, pos_X, last_pixel, dst, NULL );
    };
    return pos_X;
}


/**
 * @brief Kreslení grafiky v režimu 640 (DMD 04h až 07h) do aktuálního řádku.
 *
 * Na MZ-800 leží bod režimu 640 s indexem i (0 až 639) v 338 + i px, o 2 px
 * dřív než v režimu 320 (mz800-knowledge hw-measurement/vysledky.md, oddíly
 * 12, 17 a 18; C model netlistu totéž). Přepnutí 320 / 640 uprostřed řádku
 * platí od hranice bajtu režimu 320 (sloupec 154 + 16k): sloupec c canvasu
 * v režimu 640 ukazuje bod c - 152 (U7: 700 -> 640 od 346 + 16k px, na
 * hranici bajtu režimu 640). Sloupce 148 + 16k až 153 + 16k kolem přepnutí
 * 320 / 640 přepíše framebuffer_MZ800_resolution_switch() (U19).
 *
 * Body se kreslí podle indexu do s_row640 (data bajtu drží statické proměnné
 * framebuffer_MZ800_screen_row_fill(), proto souvisle po bajtech) a do
 * framebufferu se kopírují posunuté: sloupce canvasu @p from až
 * @p last_pixel - 1 dostanou body from + 2 až last_pixel + 1. Na začátku
 * canvasu v geometrii 640 (st_GDG.geom640_cs) ještě sloupce 152 a 153 body
 * 0 a 1. Body s indexem 640 a 641 nejsou: sloupce 792 a 793 kreslí border
 * (geometrie 640 na konci canvasu).
 *
 * @param from První sloupec canvasu (g_gdg.screen_need_update_from).
 * @param last_pixel Sloupec canvasu za posledním (sudý).
 * @param keep Sloupce canvasu pod touto hodnotou se nepřepisují (část řádku
 *        v režimu MZ-700, st_GDG.canvas_split_x).
 * @pre Emu vlákno; DMD je režim 640; aktuální řádek je v canvasu.
 */
static void framebuffer_MZ800_fill_640 ( unsigned from, unsigned last_pixel, unsigned keep ) {
    unsigned beam_row = g_gdg.beam_row;
    if ( s_row640_row != beam_row ) {
        s_row640_row = beam_row;
        s_row640_done = 0;
    };
    unsigned first = ( ( from == 0 ) && g_gdg.geom640_cs && ( keep == 0 ) ) ? 0 : from + 2;
    /* Body 0 a 1 už nakreslil zápis do registru se starou hodnotou. */
    if ( ( first == 0 ) && ( s_lead640_row == beam_row ) ) first = 2;
    /* Po přepnutí 320 -> 640 v tomto řádku začíná režim 640 už ve sloupci
     * 152 + x bodem x (C model netlistu, hw-fixes/research/sw640/SPEC.md). */
    if ( ( s_sw640_row == beam_row ) && ( from == s_sw640_x ) && ( from > 0 ) ) first = from;
    unsigned end = last_pixel + 2;
    if ( end > VIDEO_CANVAS_WIDTH ) end = VIDEO_CANVAS_WIDTH;
    if ( first < end ) {
        /* Souvislé pokračování, jinak nové načtení od začátku bajtu. */
        unsigned render_from = ( ( first == s_row640_done ) && ( s_row640_dmd == ( g_gdg.regDMD & 0x07u ) ) ) ? s_row640_done : ( first & ~15u );
        s_row640_dmd = g_gdg.regDMD & 0x07u;
        if ( render_from < end ) {
            unsigned saved = g_gdg.screen_need_update_from;
            g_gdg.screen_need_update_from = render_from;
            s_row640_done = framebuffer_MZ800_screen_row_fill ( beam_row, end, s_row640 );
            g_gdg.screen_need_update_from = saved;
        };
        uint8_t *row = g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH + FB_CANVAS640_FIRST_COLUMN;
        /* Sloupec canvasu c = index bodu c + 2; chráněná část pod keep. */
        unsigned copy_from = first;
        if ( keep && ( copy_from < keep + 2 ) ) copy_from = keep + 2;
        if ( copy_from < end ) {
            memcpy ( row + copy_from, s_row640 + copy_from, end - copy_from );
        };
    };
    g_gdg.screen_need_update_from = last_pixel;
}


void framebuffer_MZ800_current_screen_row_fill ( unsigned last_pixel ) {
    last_pixel -= last_pixel % 2;
    if ( g_gdg.screen_need_update_from >= last_pixel ) return;
    unsigned beam_row = g_gdg.beam_row;
    unsigned keep = g_gdg.canvas_split_x;
    if ( g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640 ) {
        framebuffer_MZ800_fill_640 ( g_gdg.screen_need_update_from, last_pixel, keep );
        return;
    };
    if ( ( g_gdg.screen_need_update_from == 0 ) && g_gdg.geom640_cs && ( keep == 0 ) ) {
        /* Začátek canvasu ještě v geometrii 640 (zápis DMD 640 -> 320 po hraně
         * začátku canvasu, ale před první hranicí bajtu): sloupce 152 a 153 jsou
         * canvas. Body 0 a 1 bajtu roviny I v barvách 640x200@2 (hypotéza, na
         * stroji ověřena jen poloha začátku canvasu, U19 po 1 px). */
        uint8_t *row = framebuffer_canvas_row ( beam_row );
        unsigned b = g_memoryVRAM_I [ hwscroll_shift_addr ( g_gdg.row_addr_of_row [ beam_row ] * 40u ) ];
        row[-2] = (uint8_t) ( ( b & 1 ) ? g_gdg.regPAL1 : g_gdg.regPAL0 );
        row[-1] = (uint8_t) ( ( b & 2 ) ? g_gdg.regPAL1 : g_gdg.regPAL0 );
    };
    if ( keep > g_gdg.screen_need_update_from ) {
        /* Grafika začíná až v bodě keep (přepnutí z režimu MZ-700 uprostřed
         * bajtu): celé bajty do pomocného řádku, do framebufferu jen od keep,
         * aby zůstala část řádku v režimu MZ-700. */
        unsigned end = framebuffer_MZ800_screen_row_fill ( beam_row, last_pixel, s_row_tmp );
        if ( end > keep ) {
            memcpy ( framebuffer_canvas_row ( beam_row ) + keep, s_row_tmp + keep, end - keep );
        };
        g_gdg.screen_need_update_from = end;
        return;
    };
    g_gdg.screen_need_update_from = framebuffer_MZ800_screen_row_fill ( beam_row, last_pixel, framebuffer_canvas_row ( beam_row ) );
}


/* Body na rozhraní přepnutí mezi grafickými režimy, viz mz800_framebuffer.h. */
void framebuffer_MZ800_resolution_switch ( unsigned old_dmd, unsigned new_dmd, unsigned lead ) {
    if ( ( old_dmd | new_dmd ) & REGISTER_DMD_FLAG_MZ700 ) return;   /* jen mezi režimy MZ-800 */
    old_dmd &= 0x07;
    new_dmd &= 0x07;
    if ( old_dmd == new_dmd ) return;

    unsigned row;
    unsigned col = gdg_get_beam_pos ( g_gdg.total_elapsed.ticks, &row );
    if ( row != g_gdg.beam_row ) return;
    if ( ( row < VIDEO_BEAM_CANVAS_FIRST_ROW ) || ( row > VIDEO_BEAM_CANVAS_LAST_ROW ) ) return;
    if ( col <= lead + VIDEO_BEAM_CANVAS_FIRST_COLUMN ) return;
    unsigned x = ( col - lead - VIDEO_BEAM_CANVAS_FIRST_COLUMN + 15u ) & ~15u;
    /* x == šířka canvasu: poslední hrana registru v canvasu, buňka k už neexistuje. */
    if ( ( x < 16 ) || ( x > VIDEO_CANVAS_WIDTH ) ) return;
    unsigned last = ( x == VIDEO_CANVAS_WIDTH );

    /* Bajty buňky c = k - 1 (k = x / 16) téhož řádku VRAM, roviny I až IV. */
    unsigned line = g_gdg.row_addr_of_row [ row ] * 40u;
    unsigned addr = hwscroll_shift_addr ( line + ( x / 16 ) - 1 );
    const uint8_t b[4] = { g_memoryVRAM_I [ addr ], g_memoryVRAM_II [ addr ], g_memoryVRAM_III [ addr ], g_memoryVRAM_IV [ addr ] };
    uint8_t *p = framebuffer_canvas_row ( row ) + x - 6;              /* sloupec 148 + 16k */
    unsigned n;

    if ( !( old_dmd & 0x04 ) && !( new_dmd & 0x04 ) ) {
        /* 320 -> 320: body 6 a 7 buňky c už dekóduje nový režim. */
        p[2] = p[3] = framebuffer_MZ700_cell_color320 ( new_dmd, b, 6 );
        p[4] = p[5] = framebuffer_MZ700_cell_color320 ( new_dmd, b, 7 );
        return;
    };

    if ( !( old_dmd & 0x04 ) ) {
        /* 320 -> 640: sloupec 148 zůstává (bod 5 režimu 320), 149 a 150 bity 6
         * a 7 sudého bajtu buňky c v barvách nového režimu, 151 barva dvou
         * jedniček; od 152 normální 640 buňky k. */
        p[1] = framebuffer_color640 ( new_dmd, b[0] >> 6, b[2] >> 6 );
        p[2] = framebuffer_color640 ( new_dmd, b[0] >> 7, b[2] >> 7 );
        p[3] = framebuffer_color640 ( new_dmd, 1, 1 );
        if ( !last ) {
            s_sw640_row = row;
            s_sw640_x = x;
        };
        return;
    };

    if ( !( new_dmd & 0x04 ) ) {
        /* 640 -> 320: bit 4 lichého bajtu buňky c ještě starým režimem přes dva
         * sloupce, bity 5 a 6 už novým; řetězec rovin I / II dává oba dolní
         * bity bodu, řetězec III / IV oba horní. */
        p[0] = p[1] = framebuffer_color640 ( old_dmd, b[1] >> 4, b[3] >> 4 );
        for ( n = 5; n <= 6; n++ ) {
            const uint8_t c[4] = { (uint8_t) ( b[1] >> n ), (uint8_t) ( b[1] >> n ), (uint8_t) ( b[3] >> n ), (uint8_t) ( b[3] >> n ) };
            p [ 2 * n - 8 ] = p [ 2 * n - 7 ] = framebuffer_MZ700_cell_color320 ( new_dmd, c, 0 );
        };
        return;
    };

    /* 640 -> 640: body 13 až 15 buňky c (lichý bajt, bity 5 až 7) a body 0 a 1
     * buňky k už dekóduje nový režim; zbytek buňky k kreslí
     * framebuffer_MZ800_fill_640() od začátku bajtu znovu. */
    for ( n = 5; n <= 7; n++ ) {
        p [ n - 4 ] = framebuffer_color640 ( new_dmd, b[1] >> n, b[3] >> n );
    };
    if ( last ) return;
    unsigned addr2 = hwscroll_shift_addr ( line + ( x / 16 ) );
    for ( n = 0; n <= 1; n++ ) {
        p [ n + 4 ] = framebuffer_color640 ( new_dmd, g_memoryVRAM_I [ addr2 ] >> n, g_memoryVRAM_III [ addr2 ] >> n );
    };
}


/* Nulování stavu kreslení vázaného na řádek, viz mz800_framebuffer.h. */
void framebuffer_row_state_reset ( void ) {
    s_row640_row = ~0u;
    s_row640_done = 0;
    s_sw640_row = ~0u;
    s_to700_row = ~0u;
    s_lead640_row = ~0u;
    s_late700_row = ~0u;
}


/**
 * @brief Nakreslí rozhraní přepnutí z grafiky do režimu MZ-700: konec grafiky a první buňku.
 *
 * Registr DMD se překlopí 6 bodů před začátkem buňky c a obsah režimu
 * MZ-700 začíná až buňkou c + 1. Buňka c už jde cestou režimu MZ-700, ale
 * s bajty načtenými ještě v grafice: vzor je grafický bajt roviny I buňky c
 * a atribut to, co zůstalo v latchi roviny II. V 320x200 je to bajt roviny
 * II na adrese posledního přístupu CPU do VRAM (čtení naprázdno ve slotu CPU,
 * vramctrl_mz800_idle_read_addr()), v 640x200 bajt roviny II předchozí
 * buňky. Konec grafiky před buňkou: v 320x200 jdou body -4 až -1
 * jen z roviny I (položky 0 a 1), v 640x200 body -6 až -1 nesou bity 4, 5
 * a 6 lichého bajtu po dvou bodech, poslední dva v položkách 0 a 1. (C model
 * má bity 5 až 7; stroj je o posun pozadu stejně jako u 640x200 -> 320x200
 * a 0Ch -> 00h.)
 *
 * Do DMD 0Ch až 0Fh je buňka c obyčejná buňka těchto režimů (viz
 * framebuffer_DMD0C_row_render()) z týchž zbylých bajtů: body -2 až 5 vzor
 * z roviny I v barvách atributu, body 6 až 13 bity atributu buňky c + 1
 * (u buňky 39 bajtu roviny II) v barvách bajtu roviny II buňky c. Konec
 * grafiky: body -5 až -3 jsou z 320x200 bity 6 a 7 roviny I a jednička,
 * z 640x200 bity 5 až 7 lichého bajtu, v položkách 0 a 1. V 0Eh a 0Fh (bit 1
 * DMD) dává bit 1 položky rovina III, resp. IV, jednička je tedy položka 3.
 * Změřeno na MZ-800: 00h až 07h -> 0Ch a 00h -> 0Dh až 0Fh (gdg-meas, měření
 * 19 test 2 a 22 test 3, vždy 5 průchodů). 02h, 04h a 06h -> 0Eh, 04h ->
 * 0Dh a 0Fh a 06h -> 0Fh podle C modelu, ostatní do 0Dh až 0Fh [neověřeno].
 *
 * Zdroj: C model netlistu (gdg-mz800 c-whid-0, emu-experiments dmd640-cell
 * a gdg-fuzz2, náhodný obsah VRAM). Na MZ-800 potvrzena barva buňky po přepnutí z 320x200
 * (měření 4 až 7, roviny I = 0Fh a II = 33h: celá buňka Bh) a závislost
 * atributu na posledním přístupu CPU (hwtest/dmd_edge: po čtení 0D000h černá,
 * i když na adrese 0 nula není; měření 22: čtení i zápis v režimu MZ-700,
 * CG-RAM, 320x200 i 640x200). Konec grafiky 04h -> 08h: měření 22 test 2, 20 z 20
 * průchodů, hrana na konci canvasu; uvnitř řádku a z 05h až 07h stejně
 * [neověřeno]. Atribut pro slot, ve kterém CPU právě čte
 * nebo zapisuje VRAM, model nezkoušel.
 *
 * @param x Bod canvasu, od kterého platí obsah režimu MZ-700 (i mimo canvas).
 * @param new_dmd Nová hodnota DMD (s bitem MZ-700).
 * @pre Emu vlákno; aktuální řádek je v canvasu a grafika je v něm nakreslená
 *      až po @p x; g_gdg.regDMD je ještě grafický režim.
 * @post Mění jen body x - 22 až x - 1.
 */
static void framebuffer_MZ700_first_cell ( int x, unsigned new_dmd ) {
    unsigned new640 = new_dmd & REGISTER_DMD_FLAG_SCRW640;
    int start = x - 16;
    if ( ( start < 0 ) || ( start > VIDEO_CANVAS_WIDTH ) ) return;

    unsigned dmd = g_gdg.regDMD;
    unsigned row = g_gdg.beam_row;
    unsigned cell = (unsigned) start / 16;
    unsigned line = g_gdg.row_addr_of_row [ row ] * 40u;
    uint8_t *p = framebuffer_canvas_row ( row ) + start;
    const uint8_t col[2] = { (uint8_t) g_gdg.regPAL0, (uint8_t) g_gdg.regPAL1 };
    unsigned attr;

    if ( cell > 0 ) {
        unsigned addr = hwscroll_shift_addr ( line + cell - 1 );
        unsigned b1 = g_memoryVRAM_I [ addr ], b2 = g_memoryVRAM_II [ addr ], b4 = g_memoryVRAM_IV [ addr ];
        /* rovina bitu 1 položky má v 0Ch a 0Dh hodnotu 0 */
        unsigned hi = ( new_dmd & REGISTER_DMD_FLAG_HICOLOR ) ? ( ( dmd & REGISTER_DMD_FLAG_SCRW640 ) ? b4 : g_memoryVRAM_III [ addr ] ) : 0;
        unsigned c4 = new_dmd & REGISTER_DMD_FLAG_HICOLOR;
        attr = b2;
        if ( new640 && ( dmd & REGISTER_DMD_FLAG_SCRW640 ) ) {
            p[-5] = framebuffer_color640 ( c4, b2 >> 5, hi >> 5 );
            p[-4] = framebuffer_color640 ( c4, b2 >> 6, hi >> 6 );
            p[-3] = framebuffer_color640 ( c4, b2 >> 7, hi >> 7 );
        } else if ( new640 ) {
            p[-5] = framebuffer_color640 ( c4, b1 >> 6, hi >> 6 );
            p[-4] = framebuffer_color640 ( c4, b1 >> 7, hi >> 7 );
            p[-3] = framebuffer_color640 ( c4, 1, 1 );
        } else if ( dmd & REGISTER_DMD_FLAG_SCRW640 ) {
            p[-6] = p[-5] = framebuffer_color640 ( dmd, ( ( dmd & 0x01 ) ? b4 : b2 ) >> 4, b4 >> 4 );
            p[-4] = p[-3] = col [ ( b2 >> 5 ) & 1u ];
            p[-2] = p[-1] = col [ ( b2 >> 6 ) & 1u ];
        } else {
            p[-4] = p[-3] = col [ ( b1 >> 6 ) & 1u ];
            p[-2] = p[-1] = col [ ( b1 >> 7 ) & 1u ];
        };
    } else {
        /* buňka 0: naposledy se četla buňka 39 předchozího řádku rastru */
        attr = g_memoryVRAM_II [ hwscroll_shift_addr ( g_gdg.row_addr_of_row [ row - 1 ] * 40u + 39 ) ];
    };
    if ( !( dmd & REGISTER_DMD_FLAG_SCRW640 ) ) attr = g_memoryVRAM_II [ vramctrl_mz800_idle_read_addr ( ) ];
    if ( cell >= VIDEO_CANVAS_WIDTH / 16 ) return;

    unsigned pattern = g_memoryVRAM_I [ hwscroll_shift_addr ( line + cell ) ];
    unsigned f = ( attr >> 4 ) & 0x07, b = attr & 0x07;
    uint8_t fg = (uint8_t) ( f ? ( f | 0x08 ) : 0 ), bg = (uint8_t) ( b ? ( b | 0x08 ) : 0 );
    unsigned i;
    if ( new640 ) {
        unsigned fourth = g_memoryVRAM_II [ hwscroll_shift_addr ( line + cell ) ];
        unsigned next = ( cell < 39 ) ? g_memoryVRAM [ 0x1800 + ( ( line + cell + 1 ) & 0x03ff ) ] : fourth;
        for ( i = 0; i < 8; i++ ) {
            p [ (int) i - 2 ] = ( ( pattern >> i ) & 1u ) ? fg : bg;
            p [ i + 6 ] = framebuffer_mz700_igrb ( ( ( next >> i ) & 1u ) ? fourth >> 4 : fourth );
        };
        return;
    };
    for ( i = 0; i < 16; i++ ) {
        p[i] = ( ( pattern >> ( i / 2 ) ) & 1u ) ? fg : bg;
    };
}


/* Přepnutí mezi DMD 08h a 0Ch uvnitř řádku, viz mz800_framebuffer.h. */
void framebuffer_mode700_variant_switch ( int x, int rendered, int done ) {
    g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED;
    unsigned row = g_gdg.beam_row;
    if ( ( row < VIDEO_BEAM_CANVAS_FIRST_ROW ) || ( row > VIDEO_BEAM_CANVAS_LAST_ROW ) ) return;
    if ( x - 6 >= (int) VIDEO_CANVAS_WIDTH ) return;
    unsigned ux = ( x <= 0 ) ? 0u : ( x >= (int) VIDEO_CANVAS_WIDTH ) ? VIDEO_CANVAS_WIDTH : (unsigned) x;
    int drawn = rendered || ( g_gdg.mz700_skip_row == row + 1 );
    if ( !done ) {
        if ( !drawn && ( ux > 0 ) ) {
            /* začátek řádku patří starému režimu: nakreslit ho teď */
            framebuffer_update_MZ700_screen_row ( row );
            g_gdg.mz700_skip_row = row + 1;
        };
        return;
    };
    if ( !drawn ) return;
    /* Přechodové body mezi hranou registru (x - 6) a prvním bodem nového režimu: posuvný
     * registr dál vysouvá bity staré buňky, ale už v taktu nového režimu. Berou se z toho,
     * co je na řádku nakresleno ve starém režimu. */
    uint8_t *p = framebuffer_canvas_row ( row );
    int e = x - 6;
    uint8_t t[6];
    int n, j;
    if ( g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640 ) {
        /* do 0Ch: bity 5, 6 a 7 vzoru po 1 px, čtvrtý bod v barvě popředí buňky */
        n = 4;
        if ( ( e >= 0 ) && ( e + 2 < (int) VIDEO_CANVAS_WIDTH ) ) {
            unsigned cell = (unsigned) e / 16u;
            unsigned offset = ( g_gdg.row_addr_of_row [ row ] * 40u + cell ) & 0x03ff;
            t[0] = p [ e ];
            t[1] = p [ e + 2 ];
            t[2] = ( e + 4 < (int) VIDEO_CANVAS_WIDTH ) ? p [ e + 4 ] : p [ e + 3 ];
            t[3] = framebuffer_mz700_igrb ( g_memoryVRAM [ 0x1800 + offset ] >> 4 );
        } else {
            n = 0;
        };
    } else {
        /* do 08h: tři bity druhé poloviny buňky 0Ch, každý 2 px */
        n = 6;
        if ( ( e >= 0 ) && ( e + 2 < (int) VIDEO_CANVAS_WIDTH ) ) {
            for ( j = 0; j < 6; j++ ) t[j] = p [ e + j / 2 ];
        } else {
            n = 0;
        };
    };
    framebuffer_MZ700_current_row_range ( ux, VIDEO_CANVAS_WIDTH );
    for ( j = 0; j < n; j++ ) {
        if ( e + j < (int) VIDEO_CANVAS_WIDTH ) p [ e + j ] = t[j];
    };
}


/* Přepnutí z a do režimu MZ-700, viz mz800_framebuffer.h. */
void framebuffer_mode700_switch ( int x, unsigned new_dmd, int done ) {
    int to700 = ( new_dmd & REGISTER_DMD_FLAG_MZ700 ) ? 1 : 0;
    g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED;
    unsigned row = g_gdg.beam_row;
    if ( ( row < VIDEO_BEAM_CANVAS_FIRST_ROW ) || ( row > VIDEO_BEAM_CANVAS_LAST_ROW ) ) return;

    unsigned ux = ( x <= 0 ) ? 0u : ( x >= VIDEO_CANVAS_WIDTH ) ? VIDEO_CANVAS_WIDTH : (unsigned) x;

    if ( to700 ) {
        if ( !done ) {
            /* Před změnou DMD: grafika po místo přepnutí. */
            framebuffer_MZ800_current_screen_row_fill ( ux );
            framebuffer_MZ700_first_cell ( x, new_dmd );
            return;
        };
        /* Po změně DMD: zbytek řádku v režimu MZ-700 hned; HBLN_END tohoto
         * řádku (je-li ještě před námi) řádek už nepřekreslí. */
        if ( ux > 0 ) {
            framebuffer_MZ700_current_row_range ( ux, VIDEO_CANVAS_WIDTH );
            g_gdg.mz700_skip_row = row + 1;
            s_to700_row = row;
            s_to700_x = ux;
        };
        return;
    };

    if ( done ) return;
    /* Z režimu MZ-700: část před místem přepnutí v režimu MZ-700 hned,
     * grafika od místa přepnutí až s paprskem (paleta zapsaná potom platí).
     * Začal-li režim MZ-700 až uprostřed tohoto řádku, zůstává před jeho
     * začátkem grafika, kterou paprsek nakreslil před prvním zápisem. */
    unsigned from700 = ( s_to700_row == row ) ? s_to700_x : 0u;
    if ( from700 >= ux ) {
        /* Oba zápisy převzala táž hrana registru: režim MZ-700 se na řádku
         * neukáže (hypotéza, v modelu nezkoušeno); grafika se dokreslí od
         * buňky před místem přepnutí. */
        s_to700_row = ~0u;
        g_gdg.screen_need_update_from = ( ux >= 16u ) ? ( ( ux - 16u ) & ~15u ) : 0u;
        return;
    };
    s_to700_row = ~0u;
    framebuffer_MZ700_current_row_range ( from700, ux );
    framebuffer_MZ700_last_cell ( x, new_dmd );
    g_gdg.screen_need_update_from = ux & ~15u;
    g_gdg.canvas_split_x = ux;
}


/** Kam byl řádek nakreslený před vrácením kreslení ve framebuffer_MZ800_reg_write_begin(); 0 = nic. */
static unsigned s_reg_write_refill_to;


/**
 * @brief Nakreslí body 0 a 1 řádku režimu 640 (sloupce 152 a 153) se současnou hodnotou registrů.
 *
 * Canvas režimu 640 začíná o 2 sloupce dřív než mřížka bajtů režimu 320
 * (sloupec 154). Zápis do palety, jehož změna vychází právě na sloupec 154,
 * proto nesmí změnit první dva body: paprsek je nakreslil se starou paletou
 * (C model netlistu GDG, emu-experiments gdg-fuzz nález N16; na stroji
 * neměřeno).
 *
 * @pre Emu vlákno; aktuální řádek je v canvasu; volá se před změnou registru.
 * @post Nedělá nic mimo režim 640x200 s geometrií 640 na začátku canvasu
 *       a nic, pokud je z řádku už něco nakreslené nebo část patří režimu MZ-700.
 */
static void framebuffer_MZ800_lead640_fill ( void ) {
    unsigned beam_row = g_gdg.beam_row;
    if ( ( g_gdg.regDMD & ( REGISTER_DMD_FLAG_SCRW640 | REGISTER_DMD_FLAG_MZ700 ) ) != REGISTER_DMD_FLAG_SCRW640 ) return;
    if ( !g_gdg.geom640_cs || ( g_gdg.screen_need_update_from != 0 ) || ( g_gdg.canvas_split_x != 0 ) ) return;
    if ( ( s_row640_row == beam_row ) && ( s_row640_done != 0 ) ) return;
    s_row640_row = beam_row;
    s_row640_done = framebuffer_MZ800_screen_row_fill ( beam_row, 2, s_row640 );
    memcpy ( g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH + FB_CANVAS640_FIRST_COLUMN, s_row640, 2 );
    s_lead640_row = beam_row;
}


/* Začátek zápisu do registru měnícího canvas, viz mz800_framebuffer.h. */
void framebuffer_MZ800_reg_write_begin ( unsigned lead, int align16 ) {
    g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED;
    s_reg_write_refill_to = 0;

    unsigned row;
    unsigned col = gdg_get_beam_pos ( g_gdg.total_elapsed.ticks, &row );

    /* Konec M-cyklu až v dalším řádku, jehož začátek ještě není zpracovaný:
     * místo změny leží v zatemnění nebo v levém borderu, canvas se nemění. */
    if ( row != g_gdg.beam_row ) return;
    if ( ( row < VIDEO_BEAM_CANVAS_FIRST_ROW ) || ( row > VIDEO_BEAM_CANVAS_LAST_ROW ) ) return;
    if ( col <= lead + VIDEO_BEAM_CANVAS_FIRST_COLUMN ) {
        /* Změna přesně na začátku mřížky bajtů: v režimu 640 už jsou před ní dva body. */
        if ( !align16 && ( col == lead + VIDEO_BEAM_CANVAS_FIRST_COLUMN ) ) framebuffer_MZ800_lead640_fill ( );
        return;
    };

    unsigned x = col - lead - VIDEO_BEAM_CANVAS_FIRST_COLUMN;
    /* Změna o 1 sloupec dál se v režimu 640 kreslí od téhož sudého bodu. */
    if ( !align16 && ( x < 2 ) ) framebuffer_MZ800_lead640_fill ( );
    if ( align16 ) x = ( x + 15u ) & ~15u;
    /* Změna na konci canvasu nebo za ním: celý řádek patří staré hodnotě. */
    if ( x > VIDEO_CANVAS_WIDTH ) x = VIDEO_CANVAS_WIDTH;

    if ( x >= g_gdg.screen_need_update_from ) {
        framebuffer_MZ800_current_screen_row_fill ( x );
        return;
    };

    /* Řádek je nakreslený za místo změny. Kreslení se vrátí na začátek bajtu
     * (tam se znovu načtou data z VRAM), po místo změny se nakreslí starou
     * hodnotou a zbytek doplní framebuffer_MZ800_reg_write_end() novou. */
    s_reg_write_refill_to = g_gdg.screen_need_update_from;
    g_gdg.screen_need_update_from = x & ~15u;
    framebuffer_MZ800_current_screen_row_fill ( x );
}


/* Konec zápisu do registru měnícího canvas, viz mz800_framebuffer.h. */
void framebuffer_MZ800_reg_write_end ( void ) {
    if ( s_reg_write_refill_to ) {
        framebuffer_MZ800_current_screen_row_fill ( s_reg_write_refill_to );
        s_reg_write_refill_to = 0;
    };
}


/** Buňka, ve které začíná platit zápis do registru scrollu (framebuffer_MZ800_scroll_write_begin()); -1 = žádná. */
static int s_scroll_cell = -1;
/** Vzdálenost místa změny od začátku buňky s_scroll_cell (0 až 15 bodů). */
static unsigned s_scroll_phase;
/** Adresa buňky s_scroll_cell v rovině se starými registry scrollu. */
static unsigned s_scroll_old_addr;


/* Začátek zápisu do registru scrollu, viz mz800_framebuffer.h. */
void framebuffer_MZ800_scroll_write_begin ( void ) {
    s_scroll_cell = -1;
    framebuffer_MZ800_reg_write_begin ( GDG_SCROLL_WR_LEAD_TICKS, 0 );
    unsigned row;
    unsigned col = gdg_get_beam_pos ( g_gdg.total_elapsed.ticks, &row );
    if ( ( row != g_gdg.beam_row ) || ( row < VIDEO_BEAM_CANVAS_FIRST_ROW ) || ( row > VIDEO_BEAM_CANVAS_LAST_ROW ) ) return;
    if ( col < GDG_SCROLL_WR_LEAD_TICKS + VIDEO_BEAM_CANVAS_FIRST_COLUMN ) return;
    unsigned x = col - GDG_SCROLL_WR_LEAD_TICKS - VIDEO_BEAM_CANVAS_FIRST_COLUMN;
    if ( x >= VIDEO_CANVAS_WIDTH ) return;
    s_scroll_cell = (int) ( x / 16u );
    s_scroll_phase = x % 16u;
    s_scroll_old_addr = hwscroll_shift_addr ( g_gdg.row_addr_of_row [ row ] * 40u + x / 16u );
}


/* Konec zápisu do registru scrollu, viz mz800_framebuffer.h. */
void framebuffer_MZ800_scroll_write_end ( void ) {
    framebuffer_MZ800_reg_write_end ( );
    if ( s_scroll_cell < 0 ) return;
    unsigned cell = (unsigned) s_scroll_cell;
    s_scroll_cell = -1;
    int mode640 = ( g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640 ) ? 1 : 0;
    if ( ( s_scroll_phase > 4 ) || ( ( s_scroll_phase == 0 ) && !mode640 ) ) return;

    unsigned beam_row = g_gdg.beam_row;
    unsigned new_addr = hwscroll_shift_addr ( g_gdg.row_addr_of_row [ beam_row ] * 40u + cell );
    if ( new_addr == s_scroll_old_addr ) return;
    /* řádková adresa DRAM ještě stará, sloupcová už nová */
    unsigned mixed = ( s_scroll_old_addr & 0x00ffu ) | ( new_addr & 0x1f00u );
    unsigned even = ( s_scroll_phase == 0 ) ? new_addr : ( s_scroll_phase == 1 ) ? mixed : s_scroll_old_addr;
    unsigned odd = ( s_scroll_phase == 0 ) ? new_addr : mixed;

    const uint8_t bytes[4] = { g_memoryVRAM_I [ even ], g_memoryVRAM_II [ odd ], g_memoryVRAM_III [ even ], g_memoryVRAM_IV [ odd ] };
    unsigned data[4] = { s_fb_vram_data1, s_fb_vram_data2, s_fb_vram_data3, s_fb_vram_data4 };
    unsigned from = cell * 16u;
    unsigned end = from + 16u;
    uint8_t *line = mode640 ? s_row640 : s_row_tmp;
    framebuffer_MZ800_screen_row_fill_pixels ( beam_row, from, end, line, bytes );

    /* bod s indexem i leží v režimu 640 ve sloupci canvasu i - 2 */
    unsigned lead = mode640 ? 2u : 0u;
    uint8_t *dst = mode640 ? g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH + FB_CANVAS640_FIRST_COLUMN
                           : framebuffer_canvas_row ( beam_row );
    unsigned copy_from = from;
    if ( mode640 && ( from == 0 ) && !g_gdg.geom640_cs ) copy_from = 2;
    if ( g_gdg.canvas_split_x && ( copy_from < g_gdg.canvas_split_x + lead ) ) copy_from = g_gdg.canvas_split_x + lead;
    if ( copy_from < end ) memcpy ( dst + copy_from, line + copy_from, end - copy_from );

    if ( g_gdg.screen_need_update_from <= end - lead ) {
        /* buňka je hotová, řádek pokračuje další */
        g_gdg.screen_need_update_from = end - lead;
        if ( mode640 ) {
            s_row640_row = beam_row;
            s_row640_done = end;
            s_row640_dmd = g_gdg.regDMD & 0x07u;
        };
    } else {
        /* řádek už je nakreslený dál: vrátit rozpracovaný bajt */
        s_fb_vram_data1 = data[0];
        s_fb_vram_data2 = data[1];
        s_fb_vram_data3 = data[2];
        s_fb_vram_data4 = data[3];
    };
}


void framebuffer_MZ800_all_screen_rows_fill ( void ) {
    int i;
    g_gdg.screen_need_update_from = 0;
    int mode640 = ( g_gdg.regDMD & REGISTER_DMD_FLAG_SCRW640 ) ? 1 : 0;
    for ( i = VIDEO_BEAM_CANVAS_FIRST_ROW; i <= VIDEO_BEAM_CANVAS_LAST_ROW; i++ ) {
        if ( mode640 ) {
            /* Režim 640: bod i v sloupci 152 + i (viz framebuffer_MZ800_fill_640()). */
            framebuffer_MZ800_screen_row_fill ( i, VIDEO_CANVAS_WIDTH, s_row640 );
            memcpy ( g_framebuffer.pixels + i * VIDEO_DISPLAY_WIDTH + FB_CANVAS640_FIRST_COLUMN, s_row640, VIDEO_CANVAS_WIDTH );
        } else {
            framebuffer_MZ800_screen_row_fill ( i, VIDEO_CANVAS_WIDTH, framebuffer_canvas_row ( i ) );
        };
    };
    s_row640_row = ~0u;
}


void framebuffer_border_all_rows_fill ( void ) {

    int i;
    /* Geometrie podle současného DMD a bitu CKSW pro všechny řádky (režim
     * 640: canvas o 2 sloupce dřív, border končí o 1 sloupec dřív; CKSW = 1:
     * řádek kratší o GDG_CKSW_ROW_SHRINK). Bere se ustálený stav: řádky
     * nakreslené před změnou DMD nebo CKSW uprostřed snímku se překreslí
     * podle současných hodnot. */
    unsigned g640 = GDG_DMD_IS_GEOM640 ( g_gdg.regDMD );
    unsigned left_end = g640 ? FB_CANVAS640_FIRST_COLUMN : VIDEO_BORDER_LEFT_WIDTH;
    unsigned right_first = g640 ? ( VIDEO_BEAM_BORDER_RIGHT_FIRST_COLUMN - 2 ) : VIDEO_BEAM_BORDER_RIGHT_FIRST_COLUMN;
    unsigned vis_end = framebuffer_visible_end_of ( g_gdg.cksw ? GDG_CKSW_ROW_SHRINK : 0, g640 );

    for ( i = 0; i < VIDEO_DISPLAY_HEIGHT; i++ ) {
        uint8_t *p = g_framebuffer.pixels + ( i * VIDEO_DISPLAY_WIDTH );
        if ( ( i < VIDEO_BORDER_TOP_HEIGHT ) || ( i >= VIDEO_BORDER_TOP_HEIGHT + VIDEO_CANVAS_HEIGHT ) ) {
            memset ( p, g_gdg.regBOR, vis_end );
        } else {
            memset ( p, g_gdg.regBOR, left_end );
            memset ( p + right_first, g_gdg.regBOR, vis_end - right_first );
        };
        if ( vis_end < VIDEO_DISPLAY_WIDTH ) memset ( p + vis_end, 0x00, VIDEO_DISPLAY_WIDTH - vis_end );
        /* první a poslední řádek obrazu jsou zčásti zatemnění; hrana podle DMD */
        if ( ( i == 0 ) || ( i == VIDEO_DISPLAY_HEIGHT - 1 ) ) {
            unsigned edge = VIDEO_BEAM_BORDER_RIGHT_FIRST_COLUMN - 2 - ( g640 ? 1u : 0u );
            if ( i == 0 ) memset ( p, 0x00, edge );
            else memset ( p + edge, 0x00, VIDEO_DISPLAY_WIDTH - edge );
        };
    };
    /* Všechny řádky teď mají geometrii podle DMD a CKSW. */
    framebuffer_row_geometry_assume_steady ( );
}

/*
 *
 * Sem si odskocime, pokud jsme zastavili emulator v cmthack a potrebujeme vykreslit kompletni screeen.
 *
 */
void framebuffer_flush_full_screen(void)
{

    /* Smyčka běží i bez příznaků změn: řádek nakreslený s jinou geometrií
     * (framebuffer_row_geometry_update()) se kreslí znovu celý. */
    {
        unsigned beam_row = g_gdg.beam_row;
        unsigned geom_changed = 0;
        /* Stav kreslení, který platí jen pro aktuální řádek (část řádku
         * v režimu MZ-700, geometrie 640 v okamžiku hran); ostatní řádky se
         * kreslí podle DMD a po smyčce se stav aktuálního řádku vrátí. */
        unsigned saved_split = g_gdg.canvas_split_x;
        unsigned saved_skip = g_gdg.mz700_skip_row;
        unsigned saved_cs = g_gdg.geom640_cs, saved_ce = g_gdg.geom640_ce, saved_be = g_gdg.geom640_be;

        do
        {
            unsigned row_geom_changed = framebuffer_row_geometry_update();
            geom_changed |= row_geom_changed;

            if (g_framebuffer.screen_changes || row_geom_changed)
            {
                if ((g_gdg.beam_row >= VIDEO_BEAM_CANVAS_FIRST_ROW) && (g_gdg.beam_row <= VIDEO_BEAM_CANVAS_LAST_ROW))
                {
                    if (!GDG_MZ800_DMD_TEST_MZ700)
                    {
                        framebuffer_MZ800_current_screen_row_fill(VIDEO_CANVAS_WIDTH);
                    }
                    else
                    {
                        framebuffer_update_MZ700_current_screen_row();
                    };
                };
                g_gdg.screen_need_update_from = 0;
            };

            if (g_framebuffer.border_changes || row_geom_changed)
            {
                if (g_gdg.beam_row <= VIDEO_BEAM_DISPLAY_LAST_ROW)
                {
                    framebuffer_border_current_row_fill();
                    g_gdg.last_updated_border_pixel = 0;
                };
            };

            if (g_gdg.beam_row == beam_row)
            {
                g_gdg.canvas_split_x = 0;
                g_gdg.mz700_skip_row = 0;
                gdg_geometry_row_start();
            };

            if (g_gdg.beam_row < VIDEO_SCREEN_HEIGHT - 1)
            {
                g_gdg.beam_row++;
            }
            else
            {
                g_gdg.beam_row = 0;
            };

        } while (g_gdg.beam_row != beam_row);

        g_gdg.canvas_split_x = saved_split;
        g_gdg.mz700_skip_row = saved_skip;
        g_gdg.geom640_cs = saved_cs;
        g_gdg.geom640_ce = saved_ce;
        g_gdg.geom640_be = saved_be;

        if (g_framebuffer.screen_changes || geom_changed)
        {
            g_framebuffer.framebuffer_state |= FB_STATE_SCREEN_CHANGED;
        };

        if (g_framebuffer.border_changes || geom_changed)
        {
            g_framebuffer.framebuffer_state |= FB_STATE_BORDER_CHANGED;
        };
    };

    if (g_framebuffer.framebuffer_state || iface_video_get_redraw_full_screen_request())
    {
        framebuffer_screen_done();
        g_framebuffer.framebuffer_state = FB_STATE_NOT_CHANGED;
    };
}
