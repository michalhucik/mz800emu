/*
 * File:   romdisk_image.c
 * Author: Michal Hucik <hucik@ordoz.com>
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

/**
 * @file romdisk_image.c
 * @brief Převod MZF na obraz ROM disku a rozbor obrazu z pohledu IPL (kontrakt a zdroje v romdisk_image.h).
 *
 * Výplň do dolního bajtu 0A5h jsou bajty 00h: součet dat nemění a za
 * programem v RAM nechají nuly (volba emulátoru; IPL obsah výplně nezajímá,
 * jen ji započítá do součtu).
 *
 * Zavaděč MZF (plán R4) je přepis romdisk_loader.asm (pasmo 0.5.5,
 * `--bin`) do pole c_romdisk_loader; bajty portu přepíše
 * romdisk_image_from_mzf_loader() podle báze.
 */

#include <string.h>

#include "romdisk_image.h"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"


/** @brief Offset FSIZE v hlavičce MZF (bajt typu, 17 bajtů jména). */
#define MZF_OFS_FSIZE   0x12u
/** @brief Offset FSTRT v hlavičce MZF. */
#define MZF_OFS_FSTRT   0x14u
/** @brief Offset FEXEC v hlavičce MZF. */
#define MZF_OFS_FEXEC   0x16u
/** @brief Délka pole jména v hlavičce MZF i s ukončením (bajty 1 až 11h). */
#define MZF_NAME_FIELD  17u
/** @brief Ukončení jména MZF. */
#define MZF_NAME_END    0x0Du


/**
 * @brief Kód zavaděče MZF (romdisk_loader.asm sestavený pasmo 0.5.5 `--bin`).
 *
 * Přemístitelný (jen relativní skoky). Na offsetech ROMDISK_LOADER_PORT_OFS1
 * a ROMDISK_LOADER_PORT_OFS2 je datový port 0F9h (`LD C,n`), který se
 * přepisuje na bázi + 1.
 */
static const uint8_t c_romdisk_loader[ROMDISK_LOADER_CODE_SIZE] = {
    0xf3, 0x0e, 0xf9, 0x21, 0xf0, 0x10, 0x06, 0x80, 0xed, 0xb2, 0xdd, 0x2a, 0x06, 0x11, 0x2a, 0x04,
    0x11, 0xed, 0x5b, 0x02, 0x11, 0x7c, 0xfe, 0x12, 0x38, 0x06, 0x20, 0x0f, 0x7d, 0xb7, 0x20, 0x0b,
    0x19, 0xeb, 0x2a, 0x02, 0x11, 0x01, 0x00, 0x12, 0x09, 0x18, 0x05, 0x2b, 0xeb, 0x21, 0xff, 0x11,
    0x01, 0x00, 0x00, 0xd9, 0x2a, 0x04, 0x11, 0xed, 0x5b, 0x02, 0x11, 0xed, 0x4b, 0x06, 0x11, 0x78,
    0xb1, 0xb4, 0xb5, 0x20, 0x02, 0xd3, 0xe0, 0x0e, 0xf9, 0x7b, 0xb7, 0x28, 0x03, 0x47, 0xed, 0xb2,
    0x7a, 0xb7, 0x28, 0x07, 0x06, 0x00, 0xed, 0xb2, 0x15, 0x20, 0xf9, 0x01, 0x00, 0x01, 0x21, 0x00,
    0x12, 0xdd, 0xe9,
};


/**
 * @brief Počet jedničkových bitů v bajtu.
 * @param b Bajt.
 * @return 0 až 8.
 */
static unsigned romdisk_image_popcount8 ( uint8_t b ) {
    unsigned n = 0;
    while ( b ) {
        n += b & 1u;
        b >>= 1;
    };
    return n;
}


uint16_t romdisk_image_bitsum16 ( const uint8_t *data, uint32_t len ) {
    uint32_t sum = 0;
    for ( uint32_t i = 0; i < len; i++ ) sum += romdisk_image_popcount8 ( data[i] );
    return (uint16_t) sum;
}


/**
 * @brief Slovo little-endian.
 * @param p Ukazatel na dolní bajt.
 * @return Slovo.
 */
static uint16_t romdisk_image_le16 ( const uint8_t *p ) {
    return (uint16_t) ( p[0] | ( p[1] << 8 ) );
}


/**
 * @brief Délka jména MZF do ukončení 0Dh.
 * @param mzf Hlavička MZF (aspoň 18 bajtů).
 * @return 0 až 16 = délka jména; -1 = ukončení chybí.
 */
static int romdisk_image_mzf_name_len ( const uint8_t *mzf ) {
    for ( unsigned i = 0; i < MZF_NAME_FIELD; i++ ) {
        if ( mzf[1 + i] == MZF_NAME_END ) return (int) i;
    };
    return -1;
}


/**
 * @brief Má cesta příponu MZF (`.mzf`, `.mzt`, `.m12`)?
 * @param path Cesta (smí být NULL).
 * @return 1 ano, 0 ne.
 */
static int romdisk_image_mzf_ext ( const char *path ) {
    if ( !path ) return 0;
    const char *dot = strrchr ( path, '.' );
    if ( !dot || strchr ( dot, '/' ) || strchr ( dot, '\\' ) ) return 0;
    static const char *const exts[] = { ".mzf", ".mzt", ".m12" };
    for ( unsigned i = 0; i < sizeof ( exts ) / sizeof ( exts[0] ); i++ ) {
        const char *e = exts[i];
        const char *s = dot;
        while ( *e && *s && ( ( *s | 0x20 ) == *e ) ) {
            e++;
            s++;
        };
        if ( !*e && !*s ) return 1;
    };
    return 0;
}


int romdisk_image_is_mzf ( const uint8_t *data, uint32_t len, uint32_t file_len, const char *path ) {
    if ( romdisk_image_mzf_ext ( path ) ) return 1;
    if ( !data || ( len < ROMDISK_MZF_HEADER_SIZE ) ) return 0;
    if ( data[0] == ROMDISK_SRAM_BYTE0 ) return 0;
    if ( romdisk_image_mzf_name_len ( data ) < 0 ) return 0;
    const uint32_t fsize = romdisk_image_le16 ( &data[MZF_OFS_FSIZE] );
    return ( file_len == ROMDISK_MZF_HEADER_SIZE + fsize ) ? 1 : 0;
}


/**
 * @brief Zasahuje úsek [a, a + alen) do úseku [b, b + blen)?
 * @return 1 ano, 0 ne.
 */
static int romdisk_image_overlap ( uint32_t a, uint32_t alen, uint32_t b, uint32_t blen ) {
    return ( ( a < b + blen ) && ( b < a + alen ) ) ? 1 : 0;
}


/**
 * @brief Zapíše hlavičku SRAM (FSIZE, FSTRT, FEXEC, součet dat, součet hlavičky) před data obrazu.
 * @param image Obraz; data (@p fsize bajtů) už leží od offsetu 9.
 * @param fsize FSIZE.
 * @param fstrt FSTRT.
 * @param fexec FEXEC.
 */
static void romdisk_image_put_sram_header ( uint8_t *image, uint16_t fsize, uint16_t fstrt, uint16_t fexec ) {
    const uint16_t sum = romdisk_image_bitsum16 ( &image[ROMDISK_SRAM_HEADER_SIZE], fsize );
    image[0] = (uint8_t) ( fsize & 0xFF );
    image[1] = (uint8_t) ( fsize >> 8 );
    image[2] = (uint8_t) ( fstrt & 0xFF );
    image[3] = (uint8_t) ( fstrt >> 8 );
    image[4] = (uint8_t) ( fexec & 0xFF );
    image[5] = (uint8_t) ( fexec >> 8 );
    image[6] = (uint8_t) ( sum & 0xFF );
    image[7] = (uint8_t) ( sum >> 8 );
    image[8] = (uint8_t) romdisk_image_bitsum16 ( image, 8 );
}


en_ROMDISK_MZF romdisk_image_from_mzf ( const uint8_t *mzf, uint32_t len, uint8_t *image, uint32_t *image_size,
                                        st_ROMDISK_MZF_INFO *info ) {
    st_ROMDISK_MZF_INFO inf;
    memset ( &inf, 0, sizeof ( inf ) );
    en_ROMDISK_MZF r = ROMDISK_MZF_OK;
    if ( image_size ) *image_size = 0;

    const int name_len = ( mzf && len >= ROMDISK_MZF_HEADER_SIZE ) ? romdisk_image_mzf_name_len ( mzf ) : -1;
    if ( name_len < 0 ) {
        r = ROMDISK_MZF_ERR_HEADER;
    } else {
        inf.ftype = mzf[0];
        if ( name_len > 0 ) sharpmz_str_to_utf8 ( &mzf[1], (size_t) name_len, inf.name, sizeof ( inf.name ), SHARPMZ_CHARSET_EU );
        inf.size = romdisk_image_le16 ( &mzf[MZF_OFS_FSIZE] );
        inf.fstrt = romdisk_image_le16 ( &mzf[MZF_OFS_FSTRT] );
        inf.fexec = romdisk_image_le16 ( &mzf[MZF_OFS_FEXEC] );
        /* nejbližší délka >= size s dolním bajtem 0A5h (@???RD čte bajt 0 = FSIZE LO) */
        uint32_t fsize = ( (uint32_t) inf.size & ~0xFFu ) | ROMDISK_SRAM_BYTE0;
        if ( fsize < inf.size ) fsize += 0x100u;
        inf.padding = (uint16_t) ( fsize - inf.size );
        inf.fsize = (uint16_t) ( ( fsize > 0xFFFFu ) ? 0xFFFFu : fsize );
        if ( len - ROMDISK_MZF_HEADER_SIZE < inf.size ) {
            r = ROMDISK_MZF_ERR_SHORT;
        } else if ( inf.size == 0 ) {
            r = ROMDISK_MZF_ERR_EMPTY;
        } else if ( fsize > ROMDISK_IPL_FSIZE_MAX ) {
            /* @RDLOAD: smyčka DEC D / JP P načte celé bloky jen pro horní bajt do 80h */
            r = ROMDISK_MZF_ERR_TOO_LONG;
        } else if ( ( inf.fstrt < ROMDISK_MZF_FSTRT_MIN ) && !( ( inf.fstrt == 0 ) && ( inf.fexec == 0 ) ) ) {
            /* ]GOPGM mapuje dolní RAM (OUT 0E0h) jen pro FSTRT = FEXEC = 0 */
            r = ROMDISK_MZF_ERR_FSTRT;
        } else if ( (uint32_t) inf.fstrt + fsize > ROMDISK_MZF_END_MAX ) {
            r = ROMDISK_MZF_ERR_END;
        } else {
            inf.ignored = len - ROMDISK_MZF_HEADER_SIZE - inf.size;
            uint8_t *data = &image[ROMDISK_SRAM_HEADER_SIZE];
            memcpy ( data, &mzf[ROMDISK_MZF_HEADER_SIZE], inf.size );
            memset ( &data[inf.size], 0x00, inf.padding );
            romdisk_image_put_sram_header ( image, (uint16_t) fsize, inf.fstrt, inf.fexec );
            if ( image_size ) *image_size = ROMDISK_SRAM_HEADER_SIZE + fsize;
            inf.valid = 1;
        };
    };
    if ( info ) *info = inf;
    return r;
}


en_ROMDISK_MZF romdisk_image_from_mzf_loader ( const uint8_t *mzf, uint32_t len, unsigned base, uint8_t *image,
                                               uint32_t *image_size, st_ROMDISK_MZF_INFO *info ) {
    st_ROMDISK_MZF_INFO inf;
    memset ( &inf, 0, sizeof ( inf ) );
    en_ROMDISK_MZF r = ROMDISK_MZF_OK;
    if ( image_size ) *image_size = 0;

    const int name_len = ( mzf && len >= ROMDISK_MZF_HEADER_SIZE ) ? romdisk_image_mzf_name_len ( mzf ) : -1;
    if ( name_len < 0 ) {
        r = ROMDISK_MZF_ERR_HEADER;
    } else {
        inf.ftype = mzf[0];
        if ( name_len > 0 ) sharpmz_str_to_utf8 ( &mzf[1], (size_t) name_len, inf.name, sizeof ( inf.name ), SHARPMZ_CHARSET_EU );
        inf.size = romdisk_image_le16 ( &mzf[MZF_OFS_FSIZE] );
        inf.fstrt = romdisk_image_le16 ( &mzf[MZF_OFS_FSTRT] );
        inf.fexec = romdisk_image_le16 ( &mzf[MZF_OFS_FEXEC] );
        inf.fsize = ROMDISK_LOADER_FSIZE;
        if ( len - ROMDISK_MZF_HEADER_SIZE < inf.size ) {
            r = ROMDISK_MZF_ERR_SHORT;
        } else if ( inf.size == 0 ) {
            r = ROMDISK_MZF_ERR_EMPTY;
        } else if ( ( inf.fstrt < ROMDISK_MZF_FSTRT_MIN ) && !( ( inf.fstrt == 0 ) && ( inf.fexec == 0 ) ) ) {
            /* zavaděč mapuje dolní RAM (OUT 0E0h) jen pro FSTRT = FEXEC = 0, jako ]GOPGM */
            r = ROMDISK_MZF_ERR_FSTRT;
        } else if ( (uint32_t) inf.fstrt + inf.size > ROMDISK_MZF_END_MAX ) {
            r = ROMDISK_MZF_ERR_END;
        } else {
            /* zavaděč na 1200h (]GOPGM ho nepřesouvá), jinak pod 0D000h; tělo do něj nesmí */
            uint16_t addr = ROMDISK_LOADER_ADDR_LOW;
            if ( romdisk_image_overlap ( inf.fstrt, inf.size, ROMDISK_LOADER_ADDR_LOW, ROMDISK_LOADER_FSIZE ) ) {
                addr = ROMDISK_LOADER_ADDR_HIGH;
                if ( romdisk_image_overlap ( inf.fstrt, inf.size, ROMDISK_LOADER_ADDR_HIGH, ROMDISK_LOADER_FSIZE ) ) addr = 0;
            };
            if ( !addr ) {
                r = ROMDISK_MZF_ERR_LOADER_PLACE;
            } else {
                inf.ignored = len - ROMDISK_MZF_HEADER_SIZE - inf.size;
                uint8_t *code = &image[ROMDISK_SRAM_HEADER_SIZE];
                memset ( code, 0x00, ROMDISK_LOADER_FSIZE );
                memcpy ( code, c_romdisk_loader, ROMDISK_LOADER_CODE_SIZE );
                code[ROMDISK_LOADER_PORT_OFS1] = (uint8_t) ( base + 1 );
                code[ROMDISK_LOADER_PORT_OFS2] = (uint8_t) ( base + 1 );
                romdisk_image_put_sram_header ( image, ROMDISK_LOADER_FSIZE, addr, addr );
                memcpy ( &image[ROMDISK_LOADER_MZF_OFS], mzf, ROMDISK_MZF_HEADER_SIZE + inf.size );
                if ( image_size ) *image_size = ROMDISK_LOADER_MZF_OFS + ROMDISK_MZF_HEADER_SIZE + inf.size;
                inf.loader = 1;
                inf.loader_addr = addr;
                inf.valid = 1;
            };
        };
    };
    if ( info ) *info = inf;
    return r;
}


const char *romdisk_image_mzf_error_string ( en_ROMDISK_MZF r ) {
    switch ( r ) {
        case ROMDISK_MZF_OK: return "OK";
        case ROMDISK_MZF_ERR_HEADER: return "not a valid MZF file (no MZF header or the name has no 0Dh end mark)";
        case ROMDISK_MZF_ERR_SHORT: return "the MZF file is shorter than its header says";
        case ROMDISK_MZF_ERR_EMPTY: return "the MZF file has no data";
        case ROMDISK_MZF_ERR_TOO_LONG: return "the program is too long: the IPL loads at most 80A5h bytes (32933) from a ROM disk; "
                                              "turn on ROM Disk > Boot MZF as from tape (adds a loader)";
        case ROMDISK_MZF_ERR_FSTRT: return "the load address is below 1000h: the IPL would copy the program into the monitor ROM "
                                           "(only load address 0000h with start address 0000h maps RAM there)";
        case ROMDISK_MZF_ERR_END: return "the program does not fit in RAM: load address + length (with padding) must not exceed 0D000h";
        case ROMDISK_MZF_ERR_LOADER_PLACE: return "no room for the loader: the program covers both 1200h-12A4h and 0CF5Bh-0CFFFh";
    };
    return "unknown error";
}


void romdisk_image_diagnose ( const uint8_t *image, uint32_t image_size, uint32_t image_max, unsigned base,
                              st_ROMDISK_DIAG *d ) {
    memset ( d, 0, sizeof ( *d ) );
    if ( !image || !image_size || image_max < ROMDISK_SRAM_HEADER_SIZE ) {
        d->ipl = ROMDISK_IPL_NO_IMAGE;
        return;
    };
    d->fsize = romdisk_image_le16 ( &image[0] );
    d->fstrt = romdisk_image_le16 ( &image[2] );
    d->fexec = romdisk_image_le16 ( &image[4] );
    d->data_sum = romdisk_image_le16 ( &image[6] );
    d->head_sum = image[8];
    d->head_sum_calc = (uint8_t) romdisk_image_bitsum16 ( image, 8 );
    uint32_t n = d->fsize;
    if ( ROMDISK_SRAM_HEADER_SIZE + n > image_max ) n = image_max - ROMDISK_SRAM_HEADER_SIZE;
    d->data_sum_calc = romdisk_image_bitsum16 ( &image[ROMDISK_SRAM_HEADER_SIZE], n );
    if ( base != 0xF8u ) d->ipl = ROMDISK_IPL_BASE_A8;
    else if ( image[0] != ROMDISK_SRAM_BYTE0 ) d->ipl = ROMDISK_IPL_BYTE0;
    else if ( d->head_sum != d->head_sum_calc ) d->ipl = ROMDISK_IPL_HEADER_SUM;
    else if ( ( d->fsize >> 8 ) > ROMDISK_IPL_FSIZE_HI_MAX ) d->ipl = ROMDISK_IPL_TOO_LONG;
    else if ( d->data_sum != d->data_sum_calc ) d->ipl = ROMDISK_IPL_DATA_SUM;
    else d->ipl = ROMDISK_IPL_BOOTS;
    d->image_ipl = d->ipl;
    d->fdc = ROMDISK_FDC_NONE;
}


void romdisk_image_apply_fdc ( st_ROMDISK_DIAG *d, en_ROMDISK_FDC fdc ) {
    d->fdc = fdc;
    /* IPL volá @???FD (0E8C7h) před IPLRD (0E8F2h); s nalezeným řadičem jde na IPLFD a ROM disk nezkusí */
    d->ipl = ( ( fdc == ROMDISK_FDC_SEEN ) || ( fdc == ROMDISK_FDC_UNKNOWN ) ) ? ROMDISK_IPL_FDC_FIRST : d->image_ipl;
}


const char *romdisk_image_fdc_name ( en_ROMDISK_FDC fdc ) {
    switch ( fdc ) {
        case ROMDISK_FDC_NONE: return "none";
        case ROMDISK_FDC_HIDDEN: return "hidden";
        case ROMDISK_FDC_SEEN: return "seen";
        case ROMDISK_FDC_UNKNOWN: return "unknown";
    };
    return "";
}


const char *romdisk_image_ipl_name ( en_ROMDISK_IPL ipl ) {
    switch ( ipl ) {
        case ROMDISK_IPL_BOOTS: return "boots";
        case ROMDISK_IPL_NO_IMAGE: return "no_image";
        case ROMDISK_IPL_BASE_A8: return "base_a8";
        case ROMDISK_IPL_BYTE0: return "byte0";
        case ROMDISK_IPL_HEADER_SUM: return "header_sum";
        case ROMDISK_IPL_TOO_LONG: return "too_long";
        case ROMDISK_IPL_DATA_SUM: return "data_sum";
        case ROMDISK_IPL_FDC_FIRST: return "fdc_first";
    };
    return "";
}
