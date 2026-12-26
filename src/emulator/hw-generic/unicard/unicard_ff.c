/*
 * File:   unicard_ff.c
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
 *
 * Části přepsané z FatFs R0.13a (tabulka uc852, tabulka Ct852 převodu na velká
 * písmena, ff_wtoupper(), create_name(), gen_numname(), get_fileinfo(),
 * cmp_lfn()) nesou licenční podmínku FatFs:
 *
 *   Copyright (C) 2017, ChaN, all right reserved.
 *
 *   FatFs module is an open source software. Redistribution and use of FatFs in
 *   source and binary forms, with or without modification, are permitted provided
 *   that the following condition is met:
 *
 *   1. Redistributions of source code must retain the above copyright notice,
 *      this condition and the following disclaimer.
 *
 *   This software is provided by the copyright holder and contributors "AS IS"
 *   and any warranties related to this software are DISCLAIMED.
 *   The copyright owner or contributors be NOT LIABLE for any damages caused
 *   by use of this software.
 */

/**
 * @file unicard_ff.c
 * @brief Model FatFs R0.13a nad adresářem hostitele (kontrakt v unicard_ff.h).
 *
 * Adresář FAT se modeluje přečtením adresáře hostitele: každé jméno hostitele
 * (UTF-8 -> UTF-16) projde stejnými pravidly jako jméno, které by FatFs na
 * kartě vytvořila (create_name: LFN, SFN, příznaky NTres), aliasy 8.3 přidělí
 * gen_numname() ve stálém pořadí. Vyhledání segmentu cesty odpovídá dir_find()
 * (porovnání LFN bez ohledu na velikost písmen, porovnání SFN, když jméno není
 * ztrátové), výpis odpovídá dir_read() a get_fileinfo().
 *
 * Adresář se v modelu identifikuje relativní cestou od kořene ze jmen
 * hostitele ("" = kořen). Ve FatFs je to číslo clusteru; tečkové položky
 * "." a ".." podadresáře se tu modelují přímo (odkaz na sebe a na rodiče).
 */

#if !defined(_WIN32) && !defined(_XOPEN_SOURCE)
/**
 * @brief Rozhraní X/Open pro realpath() (ff_host_final_path()), jen mimo Windows.
 *
 * Projekt překládá mimo Windows s _POSIX_C_SOURCE=200809L
 * (cmake/Dependencies.cmake) a glibc v tom režimu realpath() nedeklaruje
 * (implicitní deklarace, chyba překladu). Zpřístupní se jen pro tento
 * soubor, před první hlavičkou (E21 N05); definované zvenku se nemění.
 */
#define _XOPEN_SOURCE 700
#endif

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>

#include <glib.h>
#include <glib/gstdio.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#include <utime.h>
#include <fcntl.h>      /* posix_fallocate (Linux) */
#endif

#include "replay.h"

#include "unicard.h"
#include "unicard_hostfs.h"
#include "unicard_ff.h"


/* ------------------------------------------------------------------------
 * Konstanty FatFs R0.13a
 * ------------------------------------------------------------------------ */

/** @brief Ztrátový převod LFN na SFN (bude potřeba alias ~N). */
#define NS_LOSS     0x01
/** @brief Jméno potřebuje položky LFN. */
#define NS_LFN      0x02
/** @brief Poslední segment cesty. */
#define NS_LAST     0x04
/** @brief Tělo jména jen malými písmeny (NTres). */
#define NS_BODY     0x08
/** @brief Přípona jen malými písmeny (NTres). */
#define NS_EXT      0x10
/** @brief Tečková položka "." nebo "..". */
#define NS_DOT      0x20
/** @brief Hledat jen podle SFN (dir_register). */
#define NS_NOLFN    0x40
/** @brief Cesta bez jména (výchozí adresář). */
#define NS_NONAME   0x80

/** @brief Interní příznak FIL: soubor změněn (FA_MODIFIED). */
#define FA_MODIFIED 0x40
/** @brief Interní příznak FIL: posun na konec při otevření (FA_SEEKEND). */
#define FA_SEEKEND  0x20

/** @brief Značka smazané položky FAT. */
#define DDEM        0xE5
/** @brief Náhrada DDEM na prvním místě SFN. */
#define RDDEM       0x05

/** @brief Nejdelší LFN na FAT (UTF-16 jednotky). */
#define FF_LFN_MAX_ON_DISK  255


/* ------------------------------------------------------------------------
 * Kódová stránka 852 a převod na velká písmena (FatFs ffunicode.c, ff.c)
 * ------------------------------------------------------------------------ */

/** @brief CP852 (Latin 2) -> Unicode pro znaky 80h až FFh (FatFs uc852). */
static const uint16_t s_uc852[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x016F, 0x0107, 0x00E7, 0x0142, 0x00EB, 0x0150, 0x0151, 0x00EE, 0x0179, 0x00C4, 0x0106,
    0x00C9, 0x0139, 0x013A, 0x00F4, 0x00F6, 0x013D, 0x013E, 0x015A, 0x015B, 0x00D6, 0x00DC, 0x0164, 0x0165, 0x0141, 0x00D7, 0x010D,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x0104, 0x0105, 0x017D, 0x017E, 0x0118, 0x0119, 0x00AC, 0x017A, 0x010C, 0x015F, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x00C1, 0x00C2, 0x011A, 0x015E, 0x2563, 0x2551, 0x2557, 0x255D, 0x017B, 0x017C, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x0102, 0x0103, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x00A4,
    0x0111, 0x0110, 0x010E, 0x00CB, 0x010F, 0x0147, 0x00CD, 0x00CE, 0x011B, 0x2518, 0x250C, 0x2588, 0x2584, 0x0162, 0x016E, 0x2580,
    0x00D3, 0x00DF, 0x00D4, 0x0143, 0x0144, 0x0148, 0x0160, 0x0161, 0x0154, 0x00DA, 0x0155, 0x0170, 0x00FD, 0x00DD, 0x0163, 0x00B4,
    0x00AD, 0x02DD, 0x02DB, 0x02C7, 0x02D8, 0x00A7, 0x00F7, 0x00B8, 0x00B0, 0x00A8, 0x02D9, 0x0171, 0x0158, 0x0159, 0x25A0, 0x00A0
};

/** @brief CP852: znak 80h až FFh na velké písmeno OEM (FatFs TBL_CT852, ExCvt). */
static const uint8_t s_ct852[128] = {
    0x80, 0x9A, 0x90, 0xB6, 0x8E, 0xDE, 0x8F, 0x80, 0x9D, 0xD3, 0x8A, 0x8A, 0xD7, 0x8D, 0x8E, 0x8F,
    0x90, 0x91, 0x91, 0xE2, 0x99, 0x95, 0x95, 0x97, 0x97, 0x99, 0x9A, 0x9B, 0x9B, 0x9D, 0x9E, 0xAC,
    0xB5, 0xD6, 0xE0, 0xE9, 0xA4, 0xA4, 0xA6, 0xA6, 0xA8, 0xA8, 0xAA, 0x8D, 0xAC, 0xB8, 0xAE, 0xAF,
    0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBD, 0xBF,
    0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC6, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
    0xD1, 0xD1, 0xD2, 0xD3, 0xD2, 0xD5, 0xD6, 0xD7, 0xB7, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
    0xE0, 0xE1, 0xE2, 0xE3, 0xE3, 0xD5, 0xE6, 0xE6, 0xE8, 0xE9, 0xE8, 0xEB, 0xED, 0xED, 0xDD, 0xEF,
    0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xEB, 0xFC, 0xFC, 0xFE, 0xFF
};


uint16_t unicard_ff_oem2uni ( uint16_t oem, unsigned cp ) {
    if ( oem < 0x80 ) return oem;
    if ( ( cp == 852 ) && ( oem < 0x100 ) ) return s_uc852[oem - 0x80];
    return 0;
}


uint16_t unicard_ff_uni2oem ( uint32_t uni, unsigned cp ) {
    uint16_t c = 0;
    if ( uni < 0x80 ) return (uint16_t) uni;
    if ( ( uni < 0x10000 ) && ( cp == 852 ) ) {
        for ( c = 0; ( c < 0x80 ) && ( uni != s_uc852[c] ); c++ ) ;
        c = ( c + 0x80 ) & 0xFF;
    }
    return c;
}


uint32_t unicard_ff_wtoupper ( uint32_t uni ) {
    /* Komprimovaná tabulka FatFs R0.13a (ffunicode.c, ff_wtoupper). */
    static const uint16_t cvt1[] = {
        0x0061, 0x031A,
        0x00E0, 0x0317, 0x00F8, 0x0307, 0x00FF, 0x0001, 0x0178,
        0x0100, 0x0130, 0x0132, 0x0106, 0x0139, 0x0110, 0x014A, 0x012E, 0x0179, 0x0106,
        0x0180, 0x004D, 0x0243, 0x0181, 0x0182, 0x0182, 0x0184, 0x0184, 0x0186, 0x0187, 0x0187, 0x0189, 0x018A, 0x018B, 0x018B, 0x018D, 0x018E, 0x018F, 0x0190, 0x0191, 0x0191, 0x0193, 0x0194, 0x01F6, 0x0196, 0x0197, 0x0198, 0x0198, 0x023D, 0x019B, 0x019C, 0x019D, 0x0220, 0x019F, 0x01A0, 0x01A0, 0x01A2, 0x01A2, 0x01A4, 0x01A4, 0x01A6, 0x01A7, 0x01A7, 0x01A9, 0x01AA, 0x01AB, 0x01AC, 0x01AC, 0x01AE, 0x01AF, 0x01AF, 0x01B1, 0x01B2, 0x01B3, 0x01B3, 0x01B5, 0x01B5, 0x01B7, 0x01B8, 0x01B8, 0x01BA, 0x01BB, 0x01BC, 0x01BC, 0x01BE, 0x01F7, 0x01C0, 0x01C1, 0x01C2, 0x01C3, 0x01C4, 0x01C5, 0x01C4, 0x01C7, 0x01C8, 0x01C7, 0x01CA, 0x01CB, 0x01CA,
        0x01CD, 0x0110, 0x01DD, 0x0001, 0x018E, 0x01DE, 0x0112, 0x01F3, 0x0003, 0x01F1, 0x01F4, 0x01F4, 0x01F8, 0x0128,
        0x0222, 0x0112, 0x023A, 0x0009, 0x2C65, 0x023B, 0x023B, 0x023D, 0x2C66, 0x023F, 0x0240, 0x0241, 0x0241, 0x0246, 0x010A,
        0x0253, 0x0040, 0x0181, 0x0186, 0x0255, 0x0189, 0x018A, 0x0258, 0x018F, 0x025A, 0x0190, 0x025C, 0x025D, 0x025E, 0x025F, 0x0193, 0x0261, 0x0262, 0x0194, 0x0264, 0x0265, 0x0266, 0x0267, 0x0197, 0x0196, 0x026A, 0x2C62, 0x026C, 0x026D, 0x026E, 0x019C, 0x0270, 0x0271, 0x019D, 0x0273, 0x0274, 0x019F, 0x0276, 0x0277, 0x0278, 0x0279, 0x027A, 0x027B, 0x027C, 0x2C64, 0x027E, 0x027F, 0x01A6, 0x0281, 0x0282, 0x01A9, 0x0284, 0x0285, 0x0286, 0x0287, 0x01AE, 0x0244, 0x01B1, 0x01B2, 0x0245, 0x028D, 0x028E, 0x028F, 0x0290, 0x0291, 0x01B7,
        0x037B, 0x0003, 0x03FD, 0x03FE, 0x03FF, 0x03AC, 0x0004, 0x0386, 0x0388, 0x0389, 0x038A, 0x03B1, 0x0311,
        0x03C2, 0x0002, 0x03A3, 0x03A3, 0x03C4, 0x0308, 0x03CC, 0x0003, 0x038C, 0x038E, 0x038F, 0x03D8, 0x0118,
        0x03F2, 0x000A, 0x03F9, 0x03F3, 0x03F4, 0x03F5, 0x03F6, 0x03F7, 0x03F7, 0x03F9, 0x03FA, 0x03FA,
        0x0430, 0x0320, 0x0450, 0x0710, 0x0460, 0x0122, 0x048A, 0x0136, 0x04C1, 0x010E, 0x04CF, 0x0001, 0x04C0, 0x04D0, 0x0144,
        0x0561, 0x0426,
        0x0000
    };
    static const uint16_t cvt2[] = {
        0x1D7D, 0x0001, 0x2C63,
        0x1E00, 0x0196, 0x1EA0, 0x015A,
        0x1F00, 0x0608, 0x1F10, 0x0606, 0x1F20, 0x0608, 0x1F30, 0x0608, 0x1F40, 0x0606,
        0x1F51, 0x0007, 0x1F59, 0x1F52, 0x1F5B, 0x1F54, 0x1F5D, 0x1F56, 0x1F5F, 0x1F60, 0x0608,
        0x1F70, 0x000E, 0x1FBA, 0x1FBB, 0x1FC8, 0x1FC9, 0x1FCA, 0x1FCB, 0x1FDA, 0x1FDB, 0x1FF8, 0x1FF9, 0x1FEA, 0x1FEB, 0x1FFA, 0x1FFB,
        0x1F80, 0x0608, 0x1F90, 0x0608, 0x1FA0, 0x0608, 0x1FB0, 0x0004, 0x1FB8, 0x1FB9, 0x1FB2, 0x1FBC,
        0x1FCC, 0x0001, 0x1FC3, 0x1FD0, 0x0602, 0x1FE0, 0x0602, 0x1FE5, 0x0001, 0x1FEC, 0x1FF3, 0x0001, 0x1FFC,
        0x214E, 0x0001, 0x2132,
        0x2170, 0x0210, 0x2184, 0x0001, 0x2183,
        0x24D0, 0x051A, 0x2C30, 0x042F,
        0x2C60, 0x0102, 0x2C67, 0x0106, 0x2C75, 0x0102,
        0x2C80, 0x0164,
        0x2D00, 0x0826,
        0xFF41, 0x031A,
        0x0000
    };
    const uint16_t *p;
    uint16_t uc, bc, nc, cmd;

    if ( uni < 0x10000 ) {
        uc = (uint16_t) uni;
        p = ( uc < 0x1000 ) ? cvt1 : cvt2;
        for (;; ) {
            bc = *p++;
            if ( !bc || uc < bc ) break;
            nc = *p++;
            cmd = nc >> 8;
            nc &= 0xFF;
            if ( uc < bc + nc ) {
                switch ( cmd ) {
                    case 0: uc = p[uc - bc]; break;
                    case 1: uc -= ( uc - bc ) & 1; break;
                    case 2: uc -= 16; break;
                    case 3: uc -= 32; break;
                    case 4: uc -= 48; break;
                    case 5: uc -= 26; break;
                    case 6: uc += 8; break;
                    case 7: uc -= 80; break;
                    case 8: uc -= 0x1C60; break;
                }
                break;
            }
            if ( !cmd ) p += nc;
        }
        uni = uc;
    }
    return uni;
}


/* ------------------------------------------------------------------------
 * Položka adresáře v modelu
 * ------------------------------------------------------------------------ */

/**
 * @brief Položka adresáře hostitele převedená na položku FAT.
 *
 * Vlastnictví: `host` a `lfn` patří položce (ff_ents_free()).
 * Invariant: `sfn` je 11 bajtů OEM ve tvaru adresářové položky (tělo 8,
 * přípona 3, doplněno mezerami); u položky s NS_LOSS je to přidělený alias.
 */
typedef struct st_UNICARD_FF_ENT {
    char *host;             /**< Jméno na hostiteli (UTF-8). */
    uint16_t *lfn;          /**< Jméno v UTF-16 (LFN, nebo zdroj SFN u jména bez LFN). */
    unsigned lfn_len;       /**< Délka `lfn`. */
    uint8_t sfn[11];        /**< Jméno 8.3 v adresářové položce. */
    uint8_t ns;             /**< Příznaky create_name(): NS_LOSS, NS_LFN, NS_BODY, NS_EXT. */
    uint8_t is_dir;         /**< Adresář. */
} st_UNICARD_FF_ENT;


/**
 * @brief Uvolní pole položek.
 * @param ents Pole (NULL = nic).
 * @param count Počet položek.
 */
static void ff_ents_free ( st_UNICARD_FF_ENT *ents, unsigned count ) {
    if ( !ents ) return;
    for ( unsigned i = 0; i < count; i++ ) {
        g_free ( ents[i].host );
        g_free ( ents[i].lfn );
    }
    g_free ( ents );
}


/* ------------------------------------------------------------------------
 * Pomocné funkce hostitele
 * ------------------------------------------------------------------------ */

/**
 * @brief Úplná cesta na hostiteli z relativní cesty svazku.
 * @param vol Svazek.
 * @param rel Relativní cesta ("" = kořen).
 * @return Nově alokovaná cesta (g_free).
 */
static char* ff_abs ( const st_UNICARD_FF *vol, const char *rel ) {
    if ( !rel || !rel[0] ) return g_strdup ( vol->root );
    return g_strconcat ( vol->root, "/", rel, NULL );
}


/**
 * @brief Relativní cesta potomka.
 * @param rel Adresář ("" = kořen).
 * @param name Jméno hostitele.
 * @return Nově alokovaná cesta (g_free).
 */
static char* ff_child ( const char *rel, const char *name ) {
    if ( !rel || !rel[0] ) return g_strdup ( name );
    return g_strconcat ( rel, "/", name, NULL );
}


/**
 * @brief Relativní cesta rodiče ("" pro kořen i jeho přímé potomky).
 * @param rel Adresář.
 * @return Nově alokovaná cesta (g_free).
 */
static char* ff_parent ( const char *rel ) {
    const char *s = strrchr ( rel, '/' );
    if ( !s ) return g_strdup ( "" );
    return g_strndup ( rel, s - rel );
}


/**
 * @brief Údaje souboru hostitele potřebné pro FILINFO.
 * @param abs Úplná cesta.
 * @param[out] is_dir Adresář.
 * @param[out] size Velikost (ořezaná na 32 bitů).
 * @param[out] mtime Čas změny.
 * @param[out] attr Atributy FAT.
 * @return 1 = existuje, 0 = ne.
 */
static int ff_host_info ( const char *abs, int *is_dir, uint32_t *size, time_t *mtime, uint8_t *attr ) {
    GStatBuf st;
    if ( g_stat ( abs, &st ) != 0 ) return 0;
    int dir = S_ISDIR ( st.st_mode ) ? 1 : 0;
    if ( is_dir ) *is_dir = dir;
    if ( size ) *size = dir ? 0 : ( ( (uint64_t) st.st_size > 0xFFFFFFFFULL ) ? 0xFFFFFFFFu : (uint32_t) st.st_size );
    if ( mtime ) *mtime = st.st_mtime;
    if ( attr ) {
        uint8_t a = 0;
#ifdef _WIN32
        gunichar2 *w = g_utf8_to_utf16 ( abs, -1, NULL, NULL, NULL );
        DWORD wa = w ? GetFileAttributesW ( (LPCWSTR) w ) : INVALID_FILE_ATTRIBUTES;
        g_free ( w );
        if ( wa != INVALID_FILE_ATTRIBUTES ) {
            /* Bity atributů Windows 01h až 20h jsou bity FAT. */
            a = (uint8_t) ( wa & ( UNICARD_FF_AM_RDO | UNICARD_FF_AM_HID | UNICARD_FF_AM_SYS | UNICARD_FF_AM_ARC ) );
        }
#else
        if ( !( st.st_mode & S_IWUSR ) ) a |= UNICARD_FF_AM_RDO;
        if ( !dir ) a |= UNICARD_FF_AM_ARC;
#endif
        if ( dir ) a |= UNICARD_FF_AM_DIR;
        *attr = a;
    }
    return 1;
}


/**
 * @brief Převede datum a čas FAT na čas hostitele (místní čas).
 * @param fdate Datum FAT.
 * @param ftime Čas FAT.
 * @return Čas, (time_t) -1 při neplatném údaji.
 */
static time_t ff_fat_to_time ( uint16_t fdate, uint16_t ftime ) {
    struct tm tmv;
    memset ( &tmv, 0, sizeof ( tmv ) );
    tmv.tm_year = ( fdate >> 9 ) + 1980 - 1900;
    tmv.tm_mon = ( ( fdate >> 5 ) & 0x0F ) - 1;
    tmv.tm_mday = fdate & 0x1F;
    tmv.tm_hour = ftime >> 11;
    tmv.tm_min = ( ftime >> 5 ) & 0x3F;
    tmv.tm_sec = ( ftime & 0x1F ) * 2;
    tmv.tm_isdst = -1;
    return mktime ( &tmv );
}


/**
 * @brief Nastaví čas změny souboru nebo adresáře hostitele.
 * @param abs Úplná cesta.
 * @param t Čas.
 * @return 1 = OK, 0 = chyba.
 */
static int ff_host_set_mtime ( const char *abs, time_t t ) {
#ifdef _WIN32
    /* SetFileTime v UTC (stejný důvod jako unicard_utime() v unicard_hostfs.c:
     * _wutime z msvcrt posouvá letní čas podle dneška). */
    ULARGE_INTEGER v;
    v.QuadPart = ( (ULONGLONG) ( (int64_t) t + 11644473600LL ) ) * 10000000ULL;
    FILETIME ft;
    ft.dwLowDateTime = v.LowPart;
    ft.dwHighDateTime = v.HighPart;
    gunichar2 *w = g_utf8_to_utf16 ( abs, -1, NULL, NULL, NULL );
    HANDLE h = INVALID_HANDLE_VALUE;
    if ( w ) {
        h = CreateFileW ( (LPCWSTR) w, FILE_WRITE_ATTRIBUTES,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                          OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL );
    }
    int ok = ( h != INVALID_HANDLE_VALUE ) && SetFileTime ( h, NULL, &ft, &ft );
    if ( h != INVALID_HANDLE_VALUE ) CloseHandle ( h );
    g_free ( w );
    return ok;
#else
    struct utimbuf u;
    u.actime = t;
    u.modtime = t;
    return utime ( abs, &u ) == 0;
#endif
}


/**
 * @brief Posun v souboru hostitele (64 bitů).
 * @param fh Soubor.
 * @param pos Pozice od začátku.
 * @return 0 = OK.
 */
static int ff_host_seek ( FILE *fh, uint64_t pos ) {
#ifdef _WIN32
    return _fseeki64 ( fh, (__int64) pos, SEEK_SET );
#else
    return fseeko ( fh, (off_t) pos, SEEK_SET );
#endif
}


/** @brief Vyprázdnění bufferu stdio (fflush; testy ho nahradí přes unicard_ff_set_flush_fn()). */
static unicard_ff_flush_fn_t s_ff_flush = fflush;


void unicard_ff_set_flush_fn ( unicard_ff_flush_fn_t fn ) {
    s_ff_flush = fn ? fn : fflush;
}


/** @brief Zápis dat do souboru hostitele (fwrite; testy ho nahradí přes unicard_ff_set_fwrite_fn()). */
static unicard_ff_fwrite_fn_t s_ff_fwrite = fwrite;


void unicard_ff_set_fwrite_fn ( unicard_ff_fwrite_fn_t fn ) {
    s_ff_fwrite = fn ? fn : fwrite;
}


/**
 * @brief Nastaví velikost souboru hostitele (zkrácení nebo doplnění nulami).
 *
 * Nejdřív vyprázdní buffer stdio; chyba vyprázdnění je chyba operace
 * (data v bufferu by se jinak mohla ztratit bez hlášení).
 * @param fh Soubor.
 * @param size Nová velikost.
 * @return 0 = OK, -1 = chyba vyprázdnění nebo změny délky.
 */
static int ff_host_set_size ( FILE *fh, uint32_t size ) {
    if ( s_ff_flush ( fh ) != 0 ) return -1;
#ifdef _WIN32
    return ( _chsize_s ( _fileno ( fh ), (__int64) size ) == 0 ) ? 0 : -1;
#else
    return ftruncate ( fileno ( fh ), (off_t) size );
#endif
}


/**
 * @brief Výchozí přidělení místa prodloužené části souboru hostitele.
 *
 * Linux: posix_fallocate přidělí bloky. Jinde nic (Windows: _chsize_s
 * nuly zapsal; macOS, BSD: ftruncate může vytvořit řídký soubor a místo se
 * obsadí až zápisem dat [omezení]).
 * @param fh Soubor (už prodloužený na @p from + @p len).
 * @param from Začátek prodloužené části.
 * @param len Délka prodloužené části.
 * @return 0 = OK, jinak chyba přidělení.
 */
static int ff_host_alloc_default ( FILE *fh, uint32_t from, uint32_t len ) {
#if defined(__linux__)
    return posix_fallocate ( fileno ( fh ), (off_t) from, (off_t) len );
#else
    ( void ) fh;
    ( void ) from;
    ( void ) len;
    return 0;
#endif
}


/** @brief Přidělení místa při prodloužení (testy ho nahradí přes unicard_ff_set_alloc_fn()). */
static unicard_ff_alloc_fn_t s_ff_alloc = ff_host_alloc_default;


void unicard_ff_set_alloc_fn ( unicard_ff_alloc_fn_t fn ) {
    s_ff_alloc = fn ? fn : ff_host_alloc_default;
}


/**
 * @brief Prodlouží soubor hostitele z velikosti @p from na @p to a místo na disku hned obsadí.
 *
 * Napřed změní délku (ff_host_set_size()), pak přidělí místo (s_ff_alloc,
 * výchozí ff_host_alloc_default()). Když kterýkoliv krok selže, vrátí délku
 * na hostiteli na @p from (R06): volající pak vrací FR_DISK_ERR bez změny
 * velikosti a ukazatele v otevřeném objektu, hostitel i karta tak zůstanou
 * ve shodě.
 * @param fh Soubor.
 * @param from Dosavadní velikost.
 * @param to Nová velikost (> from).
 * @return 0 = OK, -1 = chyba (vyprázdnění, změna délky, přidělení); délka
 *         souboru hostitele je pak znovu @p from (pokud jde nastavit).
 */
static int ff_host_grow ( FILE *fh, uint32_t from, uint32_t to ) {
    if ( ff_host_set_size ( fh, to ) == 0 && s_ff_alloc ( fh, from, to - from ) == 0 ) return 0;
    ff_host_set_size ( fh, from );
    return -1;
}


/** @brief Čas pro adresářové položky ze zdroje svazku. @param vol Svazek. @param fd Datum. @param ft Čas. */
static void ff_fattime ( const st_UNICARD_FF *vol, uint16_t *fd, uint16_t *ft ) {
    if ( vol->fattime ) {
        vol->fattime ( fd, ft );
    } else {
        unicard_hostfs_time_to_fat ( time ( NULL ), fd, ft );
    }
}


/**
 * @brief Zápis na SD: řez historie a kontrola režimu jen pro čtení (find_volume s režimem zápisu).
 * @return FR_OK, nebo FR_WRITE_PROTECTED.
 */
static FRESULT ff_write_access ( void ) {
    replay_hist_note_cut ( "unicard_sd" );
    if ( unicard_test_readonly ( ) ) {
        unicard_warn_readonly_blocked ( );
        return FR_WRITE_PROTECTED;
    }
    return FR_OK;
}


/* ------------------------------------------------------------------------
 * Jména: create_name(), gen_numname(), get_fileinfo()
 * ------------------------------------------------------------------------ */

/** @brief Je znak v seznamu (FatFs chk_chr). @param str Seznam. @param chr Znak. @return 1 ano. */
static int ff_chk_chr ( const char *str, unsigned chr ) {
    while ( *str && (unsigned char) *str != chr ) str++;
    return *str != 0;
}


/**
 * @brief Druhá část create_name(): SFN a příznaky z hotového LFN.
 *
 * Přepis FatFs R0.13a create_name() od "Create SFN in directory form"
 * (SBCS, FF_CODE_PAGE < 900).
 * @param lfn LFN v UTF-16 bez koncových mezer a teček, ukončené nulou.
 * @param cp Kódová stránka.
 * @param[out] fn SFN 11 bajtů.
 * @param cf Příznaky z první části (NS_LAST).
 * @return Příznaky (NS_LOSS, NS_LFN, NS_BODY, NS_EXT a vstupní cf).
 */
static uint8_t ff_make_sfn ( const uint16_t *lfn, unsigned cp, uint8_t fn[11], uint8_t cf ) {
    unsigned si, di, i, ni;
    uint8_t b;
    uint16_t wc;

    for ( di = 0; lfn[di]; di++ ) ;
    for ( si = 0; lfn[si] == ' '; si++ ) ;
    if ( si > 0 || lfn[si] == '.' ) cf |= NS_LOSS | NS_LFN;
    while ( di > 0 && lfn[di - 1] != '.' ) di--;

    memset ( fn, ' ', 11 );
    i = b = 0;
    ni = 8;
    for (;; ) {
        wc = lfn[si++];
        if ( wc == 0 ) break;
        if ( wc == ' ' || ( wc == '.' && si != di ) ) {
            cf |= NS_LOSS | NS_LFN;
            continue;
        }
        if ( i >= ni || si == di ) {
            if ( ni == 11 ) {
                cf |= NS_LOSS | NS_LFN;
                break;
            }
            if ( si != di ) cf |= NS_LOSS | NS_LFN;
            if ( si > di ) break;
            si = di;
            i = 8;
            ni = 11;
            b <<= 2;
            continue;
        }
        if ( wc >= 0x80 ) {
            cf |= NS_LFN;
            wc = unicard_ff_uni2oem ( wc, cp );
            if ( wc & 0x80 ) wc = s_ct852[wc & 0x7F];
        }
        if ( wc == 0 || ff_chk_chr ( "+,;=[]", wc ) ) {
            wc = '_';
            cf |= NS_LOSS | NS_LFN;
        } else {
            if ( wc >= 'A' && wc <= 'Z' ) b |= 2;
            if ( wc >= 'a' && wc <= 'z' ) {
                b |= 1;
                wc -= 0x20;
            }
        }
        fn[i++] = (uint8_t) wc;
    }
    if ( fn[0] == DDEM ) fn[0] = RDDEM;
    if ( ni == 8 ) b <<= 2;
    if ( ( b & 0x0C ) == 0x0C || ( b & 0x03 ) == 0x03 ) cf |= NS_LFN;
    if ( !( cf & NS_LFN ) ) {
        if ( b & 0x01 ) cf |= NS_EXT;
        if ( b & 0x04 ) cf |= NS_BODY;
    }
    return cf;
}


/**
 * @brief Segment cesty: první část create_name() (OEM -> LFN, tečky, kontrola znaků).
 *
 * @param vol Svazek (max_lfn, kódová stránka).
 * @param[in,out] path Ukazatel do cesty; posune se na další segment.
 * @param[out] lfn Buffer aspoň max_lfn + 1 jednotek.
 * @param[out] fn SFN 11 bajtů.
 * @param[out] cf Příznaky (NS_LAST, NS_DOT, NS_LOSS, NS_LFN, NS_BODY, NS_EXT).
 * @return FR_OK, nebo FR_INVALID_NAME.
 */
static FRESULT ff_create_name ( const st_UNICARD_FF *vol, const char **path, uint16_t *lfn, uint8_t fn[11], uint8_t *cf ) {
    const unsigned char *p = (const unsigned char*) *path;
    unsigned di = 0, i;
    uint16_t wc;

    for (;; ) {
        wc = *p++;
        if ( wc != 0 ) {
            wc = unicard_ff_oem2uni ( wc, vol->par.code_page );
            if ( wc == 0 ) return FR_INVALID_NAME;
        }
        if ( wc < ' ' || wc == '/' || wc == '\\' ) break;
        if ( wc < 0x80 && ff_chk_chr ( "\"*:<>\?|\x7F", wc ) ) return FR_INVALID_NAME;
        if ( di >= vol->par.max_lfn ) return FR_INVALID_NAME;
        lfn[di++] = wc;
    }
    /* Za ukončovací nulou už cesta nepokračuje: oddělovače se přeskakují jen
     * po oddělovači, jinak by se četl bajt za koncem řetězce. */
    if ( wc >= ' ' ) {
        while ( *p == '/' || *p == '\\' ) p++;
    }
    *path = (const char*) p;
    uint8_t c = ( wc < ' ' ) ? NS_LAST : 0;

    if ( ( di == 1 && lfn[0] == '.' ) || ( di == 2 && lfn[0] == '.' && lfn[1] == '.' ) ) {
        lfn[di] = 0;
        for ( i = 0; i < 11; i++ ) fn[i] = ( i < di ) ? '.' : ' ';
        *cf = c | NS_DOT;
        return FR_OK;
    }
    while ( di ) {
        wc = lfn[di - 1];
        if ( wc != ' ' && wc != '.' ) break;
        di--;
    }
    lfn[di] = 0;
    if ( di == 0 ) return FR_INVALID_NAME;
    *cf = ff_make_sfn ( lfn, vol->par.code_page, fn, c );
    return FR_OK;
}


/**
 * @brief Číslovaný alias (FatFs gen_numname).
 * @param dst Výstup SFN 11 bajtů.
 * @param src Základ SFN.
 * @param lfn LFN ukončené nulou (hash pro seq > 5).
 * @param seq Pořadí.
 */
static void ff_gen_numname ( uint8_t dst[11], const uint8_t src[11], const uint16_t *lfn, unsigned seq ) {
    uint8_t ns[8], c;
    unsigned i, j;
    uint16_t wc;
    uint32_t sr;

    memcpy ( dst, src, 11 );
    if ( seq > 5 ) {
        sr = seq;
        while ( *lfn ) {
            wc = *lfn++;
            for ( i = 0; i < 16; i++ ) {
                sr = ( sr << 1 ) + ( wc & 1 );
                wc >>= 1;
                if ( sr & 0x10000 ) sr ^= 0x11021;
            }
        }
        seq = (unsigned) sr;
    }
    i = 7;
    do {
        c = (uint8_t) ( ( seq % 16 ) + '0' );
        if ( c > '9' ) c += 7;
        ns[i--] = c;
        seq /= 16;
    } while ( seq );
    ns[i] = '~';
    for ( j = 0; j < i && dst[j] != ' '; j++ ) ;
    do {
        dst[j++] = ( i < 8 ) ? ns[i++] : ' ';
    } while ( j < 8 );
}


/**
 * @brief Jména položky jako FatFs get_fileinfo() (OEM).
 *
 * LFN platí, když položka LFN má, je kratší než max_lfn (pick_lfn) a všechny
 * znaky jsou v kódové stránce (put_utf). Jinak se `fname` složí z SFN s
 * velikostí písmen podle NTres včetně chyby FatFs (index `si >= 9`
 * v řetězci s tečkou) a `altname` se vynuluje, když NTres je 0.
 * @param vol Svazek.
 * @param e Položka.
 * @param[out] fno Jména (fname, altname).
 */
static void ff_get_names ( const st_UNICARD_FF *vol, const st_UNICARD_FF_ENT *e, st_UNICARD_FF_FILINFO *fno ) {
    unsigned si, di;
    uint8_t ntres = ( e->ns & NS_LFN ) ? 0 : ( e->ns & ( NS_BODY | NS_EXT ) );

    fno->fname[0] = 0;
    if ( ( e->ns & NS_LFN ) && ( e->lfn_len < vol->par.max_lfn ) ) {
        uint16_t hs = 0;
        di = 0;
        for ( si = 0; si < e->lfn_len; si++ ) {
            uint16_t wc = e->lfn[si];
            if ( hs == 0 && wc >= 0xD800 && wc <= 0xDFFF ) {
                hs = wc;
                continue;
            }
            uint32_t chr = ( (uint32_t) hs << 16 ) | wc;
            uint16_t o = unicard_ff_uni2oem ( chr, vol->par.code_page );
            if ( o == 0 || di >= UNICARD_FF_LFN_BUF - 1 ) {
                di = 0;
                break;
            }
            fno->fname[di++] = (char) o;
            hs = 0;
        }
        if ( hs != 0 ) di = 0;
        fno->fname[di] = 0;
    }

    di = 0;
    for ( si = 0; si < 11; ) {
        uint8_t wc = e->sfn[si++];
        if ( wc == ' ' ) continue;
        if ( wc == RDDEM ) wc = DDEM;
        if ( si == 9 && di < UNICARD_FF_SFN_BUF - 1 ) fno->altname[di++] = '.';
        fno->altname[di++] = (char) wc;
    }
    fno->altname[di] = 0;

    if ( fno->fname[0] == 0 ) {
        if ( di == 0 ) {
            fno->fname[0] = '?';
            fno->fname[1] = 0;
        } else {
            for ( si = di = 0; fno->altname[si]; si++, di++ ) {
                uint8_t wc = (uint8_t) fno->altname[si];
                if ( ( wc >= 'A' && wc <= 'Z' ) && ( ntres & ( ( si >= 9 ) ? NS_EXT : NS_BODY ) ) ) wc += 0x20;
                fno->fname[di] = (char) wc;
            }
            fno->fname[di] = 0;
        }
        if ( !ntres ) fno->altname[0] = 0;
    }
}


/* ------------------------------------------------------------------------
 * Čtení adresáře hostitele
 * ------------------------------------------------------------------------ */

/**
 * @brief Pořadí položek: adresáře první, pak jméno bez ohledu na velikost písmen.
 * @param pa Položka A.
 * @param pb Položka B.
 * @return <0, 0, >0.
 */
static int ff_ent_cmp ( const void *pa, const void *pb ) {
    const st_UNICARD_FF_ENT *a = pa, *b = pb;
    if ( a->is_dir != b->is_dir ) return a->is_dir ? -1 : 1;
    unsigned n = ( a->lfn_len < b->lfn_len ) ? a->lfn_len : b->lfn_len;
    for ( unsigned i = 0; i < n; i++ ) {
        uint32_t ca = unicard_ff_wtoupper ( a->lfn[i] ), cb = unicard_ff_wtoupper ( b->lfn[i] );
        if ( ca != cb ) return ( ca < cb ) ? -1 : 1;
    }
    if ( a->lfn_len != b->lfn_len ) return ( a->lfn_len < b->lfn_len ) ? -1 : 1;
    for ( unsigned i = 0; i < n; i++ ) {
        if ( a->lfn[i] != b->lfn[i] ) return ( a->lfn[i] < b->lfn[i] ) ? -1 : 1;
    }
    return strcmp ( a->host, b->host );
}


/** @brief Shodné LFN bez ohledu na velikost písmen. @param a A. @param b B. @return 1 ano. */
static int ff_lfn_eq_ci ( const st_UNICARD_FF_ENT *a, const st_UNICARD_FF_ENT *b ) {
    if ( a->lfn_len != b->lfn_len ) return 0;
    for ( unsigned i = 0; i < a->lfn_len; i++ ) {
        if ( unicard_ff_wtoupper ( a->lfn[i] ) != unicard_ff_wtoupper ( b->lfn[i] ) ) return 0;
    }
    return 1;
}


/**
 * @brief Je jméno hostitele platné jako jméno na FAT?
 *
 * Odmítne znaky, které FatFs v LFN nepřijme (pod 20h, `"*:<>?|`, 7Fh,
 * oddělovače), jméno nad 255 jednotek UTF-16, jméno končící mezerou nebo
 * tečkou (create_name je odřízne, na FAT takové jméno nevznikne)
 * a položky "." a "..".
 * @param w Jméno v UTF-16.
 * @param n Délka.
 * @return 1 platné.
 */
static int ff_host_name_ok ( const uint16_t *w, unsigned n ) {
    if ( n == 0 || n > FF_LFN_MAX_ON_DISK ) return 0;
    if ( w[n - 1] == ' ' || w[n - 1] == '.' ) return 0;
    for ( unsigned i = 0; i < n; i++ ) {
        uint16_t c = w[i];
        if ( c < ' ' || c == '/' || c == '\\' ) return 0;
        if ( c < 0x80 && ff_chk_chr ( "\"*:<>\?|\x7F", c ) ) return 0;
    }
    return 1;
}


/**
 * @brief Načte adresář hostitele jako adresář FAT.
 *
 * Položky se seřadí (ff_ent_cmp), vynechají se neplatné a ty, které by na
 * FAT kolidovaly s dřívější položkou (stejné LFN bez ohledu na velikost
 * písmen, stejné nezrátové SFN). Ztrátová jména dostanou alias ~N: napřed
 * se rezervují SFN neztrátových jmen, pak se aliasy přidělí v pořadí položek
 * (dir_register: n = 1 až 99, jinak položka na FAT nevznikne a vynechá se).
 * @param vol Svazek.
 * @param abs Úplná cesta adresáře.
 * @param[out] out Pole položek (ff_ents_free()).
 * @param[out] count Počet.
 * @return FR_OK; FR_DISK_ERR, když adresář nejde otevřít.
 */
static FRESULT ff_scan ( const st_UNICARD_FF *vol, const char *abs, st_UNICARD_FF_ENT **out, unsigned *count ) {
    *out = NULL;
    *count = 0;
    GDir *dh = g_dir_open ( abs, 0, NULL );
    if ( !dh ) return FR_DISK_ERR;

    GArray *arr = g_array_new ( FALSE, TRUE, sizeof ( st_UNICARD_FF_ENT ) );
    const gchar *name;
    while ( ( name = g_dir_read_name ( dh ) ) != NULL ) {
        glong wl = 0;
        gunichar2 *w = g_utf8_to_utf16 ( name, -1, NULL, &wl, NULL );
        if ( !w ) continue;
        if ( !ff_host_name_ok ( w, (unsigned) wl ) ) {
            g_free ( w );
            continue;
        }
        st_UNICARD_FF_ENT e;
        memset ( &e, 0, sizeof ( e ) );
        e.host = g_strdup ( name );
        e.lfn = (uint16_t*) w;
        e.lfn_len = (unsigned) wl;
        e.ns = ff_make_sfn ( e.lfn, vol->par.code_page, e.sfn, 0 );
        char *child = g_build_filename ( abs, name, NULL );
        e.is_dir = g_file_test ( child, G_FILE_TEST_IS_DIR ) ? 1 : 0;
        g_free ( child );
        g_array_append_val ( arr, e );
    }
    g_dir_close ( dh );

    st_UNICARD_FF_ENT *ents = (st_UNICARD_FF_ENT*) arr->data;
    unsigned n = arr->len;
    if ( n > 1 ) qsort ( ents, n, sizeof ( st_UNICARD_FF_ENT ), ff_ent_cmp );

    /* Kolize: položka, která by na FAT nemohla vedle dřívější existovat. */
    unsigned k = 0;
    for ( unsigned i = 0; i < n; i++ ) {
        int dup = 0;
        for ( unsigned j = 0; j < k && !dup; j++ ) {
            if ( ff_lfn_eq_ci ( &ents[i], &ents[j] ) ) dup = 1;
            if ( !( ents[i].ns & NS_LOSS ) && !( ents[j].ns & NS_LOSS ) && 0 == memcmp ( ents[i].sfn, ents[j].sfn, 11 ) ) dup = 1;
        }
        if ( dup ) {
            g_free ( ents[i].host );
            g_free ( ents[i].lfn );
            continue;
        }
        ents[k++] = ents[i];
    }
    n = k;

    /* Aliasy ~N pro ztrátová jména: obsazená SFN jako kopie (11 bajtů). */
    GArray *taken = g_array_new ( FALSE, FALSE, 11 );
    for ( unsigned i = 0; i < n; i++ ) {
        if ( !( ents[i].ns & NS_LOSS ) ) g_array_append_vals ( taken, ents[i].sfn, 1 );
    }
    k = 0;
    for ( unsigned i = 0; i < n; i++ ) {
        if ( ents[i].ns & NS_LOSS ) {
            uint8_t sn[11], cand[11];
            uint16_t *z = g_new0 ( uint16_t, ents[i].lfn_len + 1 );
            memcpy ( z, ents[i].lfn, ents[i].lfn_len * sizeof ( uint16_t ) );
            memcpy ( sn, ents[i].sfn, 11 );
            unsigned seq;
            for ( seq = 1; seq < 100; seq++ ) {
                ff_gen_numname ( cand, sn, z, seq );
                unsigned t;
                for ( t = 0; t < taken->len; t++ ) {
                    if ( 0 == memcmp ( taken->data + t * 11, cand, 11 ) ) break;
                }
                if ( t == taken->len ) break;
            }
            g_free ( z );
            if ( seq == 100 ) {
                g_free ( ents[i].host );
                g_free ( ents[i].lfn );
                continue;
            }
            memcpy ( ents[i].sfn, cand, 11 );
            g_array_append_vals ( taken, cand, 1 );
        }
        ents[k++] = ents[i];
    }
    g_array_free ( taken, TRUE );

    *count = k;
    *out = (st_UNICARD_FF_ENT*) g_array_free ( arr, FALSE );
    return FR_OK;
}


/**
 * @brief Hledání segmentu v adresáři (FatFs dir_find).
 * @param vol Svazek.
 * @param ents Položky.
 * @param n Počet.
 * @param lfn Hledané LFN (ukončené nulou).
 * @param fn Hledané SFN.
 * @param cf Příznaky hledaného jména.
 * @return Index položky, -1 = nenalezeno.
 */
static int ff_dir_find ( const st_UNICARD_FF *vol, const st_UNICARD_FF_ENT *ents, unsigned n, const uint16_t *lfn, const uint8_t fn[11], uint8_t cf ) {
    for ( unsigned i = 0; i < n; i++ ) {
        const st_UNICARD_FF_ENT *e = &ents[i];
        if ( ( e->ns & NS_LFN ) && !( cf & NS_NOLFN ) && ( e->lfn_len < vol->par.max_lfn ) ) {
            /* cmp_lfn: všechny znaky položky a její ukončení se musí vejít do max_lfn. */
            unsigned j;
            for ( j = 0; j < e->lfn_len; j++ ) {
                if ( lfn[j] == 0 || unicard_ff_wtoupper ( e->lfn[j] ) != unicard_ff_wtoupper ( lfn[j] ) ) break;
            }
            if ( j == e->lfn_len && lfn[j] == 0 ) return (int) i;
        }
        if ( !( cf & NS_LOSS ) && 0 == memcmp ( e->sfn, fn, 11 ) ) return (int) i;
    }
    return -1;
}


/* ------------------------------------------------------------------------
 * Vyhodnocení cesty (follow_path)
 * ------------------------------------------------------------------------ */

/** @brief Druh nalezeného objektu. */
typedef enum en_FF_OBJ {
    FF_OBJ_NONE = 0,        /**< Nenalezeno (poslední segment). */
    FF_OBJ_ENTRY,           /**< Běžná položka adresáře. */
    FF_OBJ_DOT,             /**< Tečková položka "." nebo ".." v podadresáři. */
    FF_OBJ_ORIGIN           /**< Výchozí adresář bez jména (NS_NONAME). */
} en_FF_OBJ;


/**
 * @brief Výsledek vyhodnocení cesty.
 *
 * Vlastnictví: řetězce a `ent.host`, `ent.lfn` patří struktuře (ff_path_free()).
 */
typedef struct st_FF_PATH {
    char *dir_rel;          /**< Adresář posledního segmentu (relativní). */
    char *obj_rel;          /**< Objekt (relativní cesta) u FF_OBJ_ENTRY, FF_OBJ_DOT, FF_OBJ_ORIGIN. */
    en_FF_OBJ kind;         /**< Co bylo nalezeno. */
    int is_dir;             /**< Objekt je adresář. */
    uint8_t cf;             /**< Příznaky posledního segmentu (NS_*). */
    uint8_t dot_len;        /**< 1 = ".", 2 = "..". */
    st_UNICARD_FF_ENT ent;  /**< Kopie položky u FF_OBJ_ENTRY. */
    uint16_t *lfn;          /**< LFN posledního segmentu (pro vytvoření). */
    uint8_t fn[11];         /**< SFN posledního segmentu. */
} st_FF_PATH;


/** @brief Uvolní výsledek vyhodnocení cesty. @param p Výsledek. */
static void ff_path_free ( st_FF_PATH *p ) {
    g_free ( p->dir_rel );
    g_free ( p->obj_rel );
    g_free ( p->ent.host );
    g_free ( p->ent.lfn );
    g_free ( p->lfn );
    memset ( p, 0, sizeof ( *p ) );
}


/**
 * @brief Číslo svazku v cestě (FatFs get_ldnumber, FF_VOLUMES 1).
 * @param[in,out] path Cesta; prefix "0:" se odřízne.
 * @return 0, nebo -1 (dvojtečka jinde než po číslici 0 = FR_INVALID_DRIVE).
 */
static int ff_ldnumber ( const char **path ) {
    const char *tt;
    for ( tt = *path; (unsigned char) *tt >= ' ' && *tt != ':'; tt++ ) ;
    if ( *tt == ':' ) {
        const char *tp = *path;
        unsigned char i = (unsigned char) *tp++;
        if ( i >= '0' && i <= '9' && tp == tt && ( i - '0' ) < 1 ) {
            *path = tt + 1;
            return 0;
        }
        return -1;
    }
    return 0;
}


/**
 * @brief Vyhodnotí cestu jako FatFs follow_path() (včetně get_ldnumber).
 * @param vol Svazek.
 * @param path Cesta (OEM).
 * @param[out] r Výsledek (vždy ff_path_free()).
 * @return FR_OK (objekt nalezen nebo NS_NONAME), FR_NO_FILE (chybí poslední
 *         segment, `dir_rel` platí), FR_NO_PATH, FR_INVALID_NAME,
 *         FR_INVALID_DRIVE, FR_NOT_READY (svazek nepřipojen), FR_DISK_ERR.
 */
static FRESULT ff_follow ( const st_UNICARD_FF *vol, const char *path, st_FF_PATH *r ) {
    memset ( r, 0, sizeof ( *r ) );
    if ( !vol->root ) return FR_NOT_READY;
    if ( ff_ldnumber ( &path ) < 0 ) return FR_INVALID_DRIVE;

    if ( *path != '/' && *path != '\\' ) {
        r->dir_rel = g_strdup ( vol->cdir );
    } else {
        while ( *path == '/' || *path == '\\' ) path++;
        r->dir_rel = g_strdup ( "" );
    }
    r->lfn = g_new0 ( uint16_t, vol->par.max_lfn + 2 );

    if ( (unsigned char) *path < ' ' ) {
        r->cf = NS_NONAME;
        r->kind = FF_OBJ_ORIGIN;
        r->obj_rel = g_strdup ( r->dir_rel );
        r->is_dir = 1;
        return FR_OK;
    }

    for (;; ) {
        FRESULT res = ff_create_name ( vol, &path, r->lfn, r->fn, &r->cf );
        if ( res != FR_OK ) return res;
        uint8_t ns = r->cf;

        if ( ns & NS_DOT ) {
            if ( r->dir_rel[0] == 0 ) {
                /* V kořeni tečkové položky nejsou: zůstává se tam. */
                if ( !( ns & NS_LAST ) ) continue;
                r->cf = NS_NONAME;
                r->kind = FF_OBJ_ORIGIN;
                r->obj_rel = g_strdup ( r->dir_rel );
                r->is_dir = 1;
                return FR_OK;
            }
            char *target = ( r->lfn[1] == '.' ) ? ff_parent ( r->dir_rel ) : g_strdup ( r->dir_rel );
            if ( ns & NS_LAST ) {
                r->kind = FF_OBJ_DOT;
                r->dot_len = ( r->lfn[1] == '.' ) ? 2 : 1;
                r->obj_rel = target;
                r->is_dir = 1;
                return FR_OK;
            }
            g_free ( r->dir_rel );
            r->dir_rel = target;
            continue;
        }

        char *abs = ff_abs ( vol, r->dir_rel );
        st_UNICARD_FF_ENT *ents;
        unsigned n;
        res = ff_scan ( vol, abs, &ents, &n );
        g_free ( abs );
        if ( res != FR_OK ) return FR_NO_PATH;
        int idx = ff_dir_find ( vol, ents, n, r->lfn, r->fn, ns );
        if ( idx < 0 ) {
            ff_ents_free ( ents, n );
            return ( ns & NS_LAST ) ? FR_NO_FILE : FR_NO_PATH;
        }
        st_UNICARD_FF_ENT *e = &ents[idx];
        if ( ns & NS_LAST ) {
            r->kind = FF_OBJ_ENTRY;
            r->obj_rel = ff_child ( r->dir_rel, e->host );
            r->is_dir = e->is_dir;
            r->ent = *e;
            r->ent.host = g_strdup ( e->host );
            r->ent.lfn = g_memdup2 ( e->lfn, ( e->lfn_len + 1 ) * sizeof ( uint16_t ) );
            ff_ents_free ( ents, n );
            return FR_OK;
        }
        if ( !e->is_dir ) {
            ff_ents_free ( ents, n );
            return FR_NO_PATH;
        }
        char *next = ff_child ( r->dir_rel, e->host );
        g_free ( r->dir_rel );
        r->dir_rel = next;
        ff_ents_free ( ents, n );
    }
}


/**
 * @brief Jméno pro novou položku (dir_register): jméno na hostiteli a kontrola aliasu.
 *
 * Ztrátové jméno potřebuje volný alias ~1 až ~99 vůči položkám adresáře,
 * jinak FatFs vrátí FR_DENIED.
 * @param vol Svazek.
 * @param r Vyhodnocená cesta (FR_NO_FILE).
 * @param[out] host_name Jméno na hostiteli (UTF-8, g_free).
 * @return FR_OK, FR_DENIED, FR_INVALID_NAME (tečková položka), FR_DISK_ERR.
 */
static FRESULT ff_register_name ( const st_UNICARD_FF *vol, const st_FF_PATH *r, char **host_name ) {
    *host_name = NULL;
    if ( r->cf & ( NS_DOT | NS_NONAME ) ) return FR_INVALID_NAME;
    if ( r->cf & NS_LOSS ) {
        char *abs = ff_abs ( vol, r->dir_rel );
        st_UNICARD_FF_ENT *ents;
        unsigned n;
        FRESULT res = ff_scan ( vol, abs, &ents, &n );
        g_free ( abs );
        if ( res != FR_OK ) return res;
        unsigned seq;
        for ( seq = 1; seq < 100; seq++ ) {
            uint8_t cand[11];
            ff_gen_numname ( cand, r->fn, r->lfn, seq );
            if ( ff_dir_find ( vol, ents, n, r->lfn, cand, NS_NOLFN ) < 0 ) break;
        }
        ff_ents_free ( ents, n );
        if ( seq == 100 ) return FR_DENIED;
    }
    unsigned len = 0;
    while ( r->lfn[len] ) len++;
    *host_name = g_utf16_to_utf8 ( (const gunichar2*) r->lfn, len, NULL, NULL, NULL );
    return *host_name ? FR_OK : FR_INVALID_NAME;
}


/* ------------------------------------------------------------------------
 * FILINFO
 * ------------------------------------------------------------------------ */

/**
 * @brief Najde otevřený soubor svazku podle cesty hostitele.
 * @param vol Svazek.
 * @param abs Úplná cesta.
 * @return Soubor, nebo NULL.
 */
static st_UNICARD_FF_FIL* ff_open_file_for ( const st_UNICARD_FF *vol, const char *abs ) {
    for ( st_UNICARD_FF_FIL *f = vol->open_files; f; f = f->next_open ) {
        if ( f->host_path && 0 == strcmp ( f->host_path, abs ) ) return f;
    }
    return NULL;
}


/**
 * @brief Velikost, čas a atributy položky (adresářová položka FAT).
 *
 * U otevřeného souboru platí údaje z jeho adresářové položky (velikost
 * a čas z otevření nebo posledního f_sync), jinak údaje hostitele.
 * @param vol Svazek.
 * @param abs Úplná cesta.
 * @param[out] fno Velikost, datum, čas, atributy.
 * @return 1 = objekt existuje.
 */
static int ff_fill_info ( const st_UNICARD_FF *vol, const char *abs, st_UNICARD_FF_FILINFO *fno ) {
    int is_dir;
    uint32_t size;
    time_t mt;
    uint8_t attr;
    if ( !ff_host_info ( abs, &is_dir, &size, &mt, &attr ) ) return 0;
    fno->fsize = size;
    fno->fattrib = attr;
    unicard_hostfs_time_to_fat ( mt, &fno->fdate, &fno->ftime );
    st_UNICARD_FF_FIL *f = ff_open_file_for ( vol, abs );
    if ( f && f->dir_valid ) {
        fno->fsize = f->dir_size;
        fno->fdate = f->dir_fdate;
        fno->ftime = f->dir_ftime;
    }
    return 1;
}


/**
 * @brief FILINFO vyhodnoceného objektu (get_fileinfo).
 * @param vol Svazek.
 * @param r Vyhodnocená cesta (FF_OBJ_ENTRY nebo FF_OBJ_DOT).
 * @param[out] fno Informace.
 * @return FR_OK; FR_NO_FILE, když objekt mezitím na hostiteli zmizel.
 */
static FRESULT ff_info_of ( const st_UNICARD_FF *vol, const st_FF_PATH *r, st_UNICARD_FF_FILINFO *fno ) {
    memset ( fno, 0, sizeof ( *fno ) );
    if ( r->kind == FF_OBJ_DOT ) {
        /* Tečkové položky: bez LFN, NTres 0, atribut adresáře, čas adresáře
         * (FatFs f_mkdir zapisuje do "." i ".." čas vzniku adresáře). */
        char *abs = ff_abs ( vol, r->dir_rel );
        int ok = ff_fill_info ( vol, abs, fno );
        g_free ( abs );
        if ( !ok ) return FR_NO_FILE;
        fno->fsize = 0;
        fno->fattrib = UNICARD_FF_AM_DIR;
        strcpy ( fno->fname, ( r->dot_len == 2 ) ? ".." : "." );
        fno->altname[0] = 0;
        return FR_OK;
    }
    char *abs = ff_abs ( vol, r->obj_rel );
    int ok = ff_fill_info ( vol, abs, fno );
    g_free ( abs );
    if ( !ok ) return FR_NO_FILE;
    ff_get_names ( vol, &r->ent, fno );
    return FR_OK;
}


void unicard_ff_filinfo_pack22 ( const st_UNICARD_FF_FILINFO *fno, uint8_t out[22] ) {
    out[0] = (uint8_t) fno->fsize;
    out[1] = (uint8_t) ( fno->fsize >> 8 );
    out[2] = (uint8_t) ( fno->fsize >> 16 );
    out[3] = (uint8_t) ( fno->fsize >> 24 );
    out[4] = (uint8_t) fno->fdate;
    out[5] = (uint8_t) ( fno->fdate >> 8 );
    out[6] = (uint8_t) fno->ftime;
    out[7] = (uint8_t) ( fno->ftime >> 8 );
    out[8] = fno->fattrib;
    memset ( &out[9], 0, 13 );
    for ( int i = 0; i < 12 && fno->altname[i]; i++ ) out[9 + i] = (uint8_t) fno->altname[i];
}


/* ------------------------------------------------------------------------
 * Svazek
 * ------------------------------------------------------------------------ */

FRESULT unicard_ff_mount ( st_UNICARD_FF *vol, const char *host_root, const st_UNICARD_FF_PARAMS *par, unicard_ff_fattime_cb fattime ) {
    memset ( vol, 0, sizeof ( *vol ) );
    if ( !par || par->code_page != 852 || par->max_lfn < 12 || par->max_lfn > 255 ) return FR_INVALID_PARAMETER;
    if ( !host_root || !g_file_test ( host_root, G_FILE_TEST_IS_DIR ) ) return FR_NOT_READY;
    char *root = g_strdup ( host_root );
    size_t l = strlen ( root );
    while ( l > 1 && ( root[l - 1] == '/' || root[l - 1] == '\\' ) ) root[--l] = 0;
    vol->root = root;
    vol->cdir = g_strdup ( "" );
    vol->par = *par;
    vol->fattime = fattime;
    return FR_OK;
}


void unicard_ff_unmount ( st_UNICARD_FF *vol ) {
    if ( !vol ) return;
    g_free ( vol->root );
    g_free ( vol->cdir );
    vol->root = NULL;
    vol->cdir = NULL;
    vol->open_files = NULL;
}


/* ------------------------------------------------------------------------
 * Soubor
 * ------------------------------------------------------------------------ */

/** @brief Odebere soubor ze seznamu otevřených. @param fp Soubor. */
static void ff_unlink_open ( st_UNICARD_FF_FIL *fp ) {
    if ( !fp->fs ) return;
    st_UNICARD_FF_FIL **pp = &fp->fs->open_files;
    while ( *pp ) {
        if ( *pp == fp ) {
            *pp = fp->next_open;
            break;
        }
        pp = &( *pp )->next_open;
    }
    fp->next_open = NULL;
}


void unicard_ff_fil_forget ( st_UNICARD_FF_FIL *fp ) {
    if ( !fp ) return;
    ff_unlink_open ( fp );
    if ( fp->fh ) fclose ( fp->fh );
    g_free ( fp->host_path );
    memset ( fp, 0, sizeof ( *fp ) );
}


void unicard_ff_fil_abandon ( st_UNICARD_FF_FIL *fp ) {
    if ( !fp ) return;
    if ( !fp->fs || !( fp->flag & FA_MODIFIED ) ) {
        unicard_ff_fil_forget ( fp );
        return;
    }
    replay_hist_note_cut ( "unicard_sd" );
    ff_host_set_size ( fp->fh, fp->dir_size );
    char *path = g_strdup ( fp->host_path );
    uint16_t fd = fp->dir_fdate, ft = fp->dir_ftime;
    unicard_ff_fil_forget ( fp );
    if ( path && fd ) {
        time_t t = ff_fat_to_time ( fd, ft );
        if ( t != (time_t) -1 ) ff_host_set_mtime ( path, t );
    }
    g_free ( path );
}


/**
 * @brief Otevírá se obraz jednotky karty s Read-only SD (unicard_ff_open_unit()).
 *
 * 1 = podmínky režimu FA_READ | FA_WRITE platí (atribut jen pro čtení =
 * FR_DENIED), ale bez kontroly ochrany SD a soubor se otevře jen pro čtení.
 * Platí jen během volání unicard_ff_open() z unicard_ff_open_unit().
 */
static int s_ff_unit_ro = 0;


FRESULT unicard_ff_open_unit ( st_UNICARD_FF *vol, st_UNICARD_FF_FIL *fp, const char *path ) {
    if ( !unicard_test_readonly ( ) ) return unicard_ff_open ( vol, fp, path, FA_READ | FA_WRITE );
    s_ff_unit_ro = 1;
    FRESULT res = unicard_ff_open ( vol, fp, path, FA_READ | FA_WRITE );
    s_ff_unit_ro = 0;
    return res;
}


FRESULT unicard_ff_open ( st_UNICARD_FF *vol, st_UNICARD_FF_FIL *fp, const char *path, uint8_t mode ) {
    if ( !fp ) return FR_INVALID_OBJECT;
    if ( fp->fs ) unicard_ff_fil_forget ( fp );
    memset ( fp, 0, sizeof ( *fp ) );

    mode &= FA_READ | FA_WRITE | FA_CREATE_ALWAYS | FA_CREATE_NEW | FA_OPEN_ALWAYS | UNICARD_FF_FA_OPEN_APPEND;
    if ( ( mode & ~FA_READ ) && !s_ff_unit_ro ) {
        /* find_volume s režimem zápisu: chráněné médium vrací chybu dřív než cesta. */
        FRESULT wr = ff_write_access ( );
        if ( wr != FR_OK ) return wr;
    }

    st_FF_PATH r;
    FRESULT res = ff_follow ( vol, path, &r );
    if ( res == FR_OK && ( r.cf & NS_NONAME ) ) res = FR_INVALID_NAME;

    int created = 0, truncate = 0;
    char *abs = NULL;
    uint16_t old_fdate = 0, old_ftime = 0;

    if ( mode & ( FA_CREATE_ALWAYS | FA_OPEN_ALWAYS | FA_CREATE_NEW ) ) {
        if ( res != FR_OK ) {
            if ( res == FR_NO_FILE ) {
                char *hn = NULL;
                res = ff_register_name ( vol, &r, &hn );
                if ( res == FR_OK ) {
                    char *rel = ff_child ( r.dir_rel, hn );
                    abs = ff_abs ( vol, rel );
                    g_free ( rel );
                    created = 1;
                }
                g_free ( hn );
            }
            mode |= FA_CREATE_ALWAYS;
        } else {
            abs = ff_abs ( vol, r.obj_rel );
            uint8_t attr = 0;
            time_t mt = 0;
            ff_host_info ( abs, NULL, NULL, &mt, &attr );
            if ( r.is_dir || ( attr & UNICARD_FF_AM_RDO ) ) {
                res = FR_DENIED;
            } else if ( mode & FA_CREATE_NEW ) {
                res = FR_EXIST;
            }
            if ( res == FR_OK && ( mode & FA_CREATE_ALWAYS ) ) {
                truncate = 1;
                unicard_hostfs_time_to_fat ( mt, &old_fdate, &old_ftime );
            }
        }
    } else {
        if ( res == FR_OK ) {
            abs = ff_abs ( vol, r.obj_rel );
            uint8_t attr = 0;
            ff_host_info ( abs, NULL, NULL, NULL, &attr );
            if ( r.is_dir ) {
                res = FR_NO_FILE;
            } else if ( ( mode & FA_WRITE ) && ( attr & UNICARD_FF_AM_RDO ) ) {
                res = FR_DENIED;
            }
        }
    }

    if ( res == FR_OK ) {
        const char *fm = ( created || truncate ) ? "w+b" : ( ( ( mode & FA_WRITE ) && !s_ff_unit_ro ) ? "r+b" : "rb" );
        FILE *fh = g_fopen ( abs, fm );
        if ( !fh ) {
            res = FR_DISK_ERR;
        } else {
            uint32_t size = 0;
            time_t mt = 0;
            ff_host_info ( abs, NULL, &size, &mt, NULL );
            fp->fs = vol;
            fp->fh = fh;
            fp->host_path = abs;
            abs = NULL;
            fp->flag = s_ff_unit_ro ? FA_READ : ( mode & ( FA_READ | FA_WRITE ) );
            if ( mode & FA_CREATE_ALWAYS ) fp->flag |= FA_MODIFIED;
            fp->objsize = ( created || truncate ) ? 0 : size;
            fp->fptr = 0;
            fp->dir_size = fp->objsize;
            fp->dir_valid = 1;
            if ( created ) {
                /* nová položka: ModTime je v ní až po f_sync (dir_register ji nuluje) */
                fp->dir_fdate = 0;
                fp->dir_ftime = 0;
            } else if ( truncate ) {
                fp->dir_fdate = old_fdate;
                fp->dir_ftime = old_ftime;
            } else {
                unicard_hostfs_time_to_fat ( mt, &fp->dir_fdate, &fp->dir_ftime );
            }
            if ( ( mode & FA_SEEKEND ) && fp->objsize > 0 ) fp->fptr = fp->objsize;
            fp->next_open = vol->open_files;
            vol->open_files = fp;
        }
    }
    g_free ( abs );
    ff_path_free ( &r );
    if ( res != FR_OK ) memset ( fp, 0, sizeof ( *fp ) );
    return res;
}


FRESULT unicard_ff_sync ( st_UNICARD_FF_FIL *fp ) {
    if ( !fp || !fp->fs ) return FR_INVALID_OBJECT;
    if ( fp->flag & FA_MODIFIED ) {
        replay_hist_note_cut ( "unicard_sd" );
        /* chyba = FR_DISK_ERR a FA_MODIFIED zůstane (další f_sync to zkusí znovu) */
        if ( ff_host_set_size ( fp->fh, fp->objsize ) != 0 ) return FR_DISK_ERR;
        if ( s_ff_flush ( fp->fh ) != 0 ) return FR_DISK_ERR;
        uint16_t fd, ft;
        ff_fattime ( fp->fs, &fd, &ft );
        time_t t = ff_fat_to_time ( fd, ft );
        if ( t != (time_t) -1 ) ff_host_set_mtime ( fp->host_path, t );
        fp->dir_size = fp->objsize;
        fp->dir_fdate = fd;
        fp->dir_ftime = ft;
        fp->flag &= (uint8_t) ~FA_MODIFIED;
    }
    return FR_OK;
}


FRESULT unicard_ff_close ( st_UNICARD_FF_FIL *fp ) {
    if ( !fp || !fp->fs ) return FR_INVALID_OBJECT;
    FRESULT res = unicard_ff_sync ( fp );
    if ( res != FR_OK ) return res;
    unicard_ff_fil_forget ( fp );
    return FR_OK;
}


FRESULT unicard_ff_read ( st_UNICARD_FF_FIL *fp, void *buff, uint32_t btr, uint32_t *br ) {
    *br = 0;
    if ( !fp || !fp->fs ) return FR_INVALID_OBJECT;
    if ( !( fp->flag & FA_READ ) ) return FR_DENIED;
    uint32_t remain = ( fp->objsize > fp->fptr ) ? fp->objsize - fp->fptr : 0;
    if ( btr > remain ) btr = remain;
    if ( btr == 0 ) return FR_OK;
    size_t got = 0;
    if ( ff_host_seek ( fp->fh, fp->fptr ) == 0 ) got = fread ( buff, 1, btr, fp->fh );
    /* Za koncem souboru na hostiteli (prodloužení f_lseek, ještě bez f_sync) nuly. */
    if ( got < btr ) memset ( (uint8_t*) buff + got, 0, btr - got );
    fp->fptr += btr;
    *br = btr;
    return FR_OK;
}


FRESULT unicard_ff_write ( st_UNICARD_FF_FIL *fp, const void *buff, uint32_t btw, uint32_t *bw ) {
    *bw = 0;
    if ( !fp || !fp->fs ) return FR_INVALID_OBJECT;
    if ( !( fp->flag & FA_WRITE ) ) return FR_DENIED;
    if ( (uint32_t) ( fp->fptr + btw ) < fp->fptr ) btw = 0xFFFFFFFFu - fp->fptr;
    /* Rezerva volného místa: zvětšení souboru jen do rezervy, zbytek se
     * zkrátí (bw < btw = plná karta podle FatFs). Měří se každý zápis. */
    uint64_t fin = (uint64_t) fp->fptr + btw;
    if ( fin > fp->objsize ) {
        uint64_t grow = fin - fp->objsize, allowed = 0;
        if ( unicard_sd_reserve_allow ( fp->fs->root, grow, &allowed ) != FR_OK ) return FR_DISK_ERR;
        if ( allowed < grow ) {
            /* povolený konec = objsize + allowed; délka zápisu jen do něj
             * a nikdy delší než vstup, i kdyby fptr ležel za objsize
             * (porušený invariant, N01): 0 <= btw <= původní btw */
            uint64_t end = (uint64_t) fp->objsize + allowed;
            uint64_t avail = ( end > fp->fptr ) ? end - fp->fptr : 0;
            if ( avail < btw ) btw = (uint32_t) avail;
        }
    }
    if ( btw == 0 ) return FR_OK;
    replay_hist_note_cut ( "unicard_sd" );
    /* Chyba hostitele (pozice, zápis) = FR_DISK_ERR se skutečně zapsaným
     * počtem (N03); krátký zápis kvůli rezervě výše zůstává FR_OK s bw < btw.
     * fwrite vrací méně než btw jen při chybě zápisu. */
    if ( ff_host_seek ( fp->fh, fp->fptr ) != 0 ) return FR_DISK_ERR;
    size_t put = s_ff_fwrite ( buff, 1, btw, fp->fh );
    if ( put > btw ) put = btw;
    if ( put ) {
        fp->fptr += (uint32_t) put;
        if ( fp->fptr > fp->objsize ) fp->objsize = fp->fptr;
        fp->flag |= FA_MODIFIED;
    }
    *bw = (uint32_t) put;
    if ( put < btw ) {
        clearerr ( fp->fh );
        return FR_DISK_ERR;
    }
    return FR_OK;
}


FRESULT unicard_ff_lseek ( st_UNICARD_FF_FIL *fp, uint32_t ofs ) {
    if ( !fp || !fp->fs ) return FR_INVALID_OBJECT;
    if ( ofs > fp->objsize && !( fp->flag & FA_WRITE ) ) ofs = fp->objsize;
    if ( ofs > fp->objsize ) {
        /* Prodloužení jen do rezervy; ukazatel se zastaví na konci povoleného
         * místa (FatFs na plném disku obdobně). Soubor hostitele se prodlouží
         * hned (jako FatFs, které při f_lseek přidělí clustery): slíbené
         * místo tak nemůže započítat jiný soubor ani pozdější zápis a zápis
         * uvnitř prodloužené délky už místo nezabírá. */
        uint64_t grow = (uint64_t) ofs - fp->objsize, allowed = 0;
        if ( unicard_sd_reserve_allow ( fp->fs->root, grow, &allowed ) != FR_OK ) return FR_DISK_ERR;
        ofs = fp->objsize + (uint32_t) allowed;
        if ( allowed ) {
            replay_hist_note_cut ( "unicard_sd" );
            if ( ff_host_grow ( fp->fh, fp->objsize, ofs ) != 0 ) return FR_DISK_ERR;
        }
    }
    fp->fptr = ofs;
    if ( fp->fptr > fp->objsize ) {
        fp->objsize = fp->fptr;
        fp->flag |= FA_MODIFIED;
    }
    return FR_OK;
}


FRESULT unicard_ff_truncate ( st_UNICARD_FF_FIL *fp ) {
    if ( !fp || !fp->fs ) return FR_INVALID_OBJECT;
    if ( !( fp->flag & FA_WRITE ) ) return FR_DENIED;
    if ( fp->fptr < fp->objsize ) {
        replay_hist_note_cut ( "unicard_sd" );
        fp->objsize = fp->fptr;
        fp->flag |= FA_MODIFIED;
    }
    return FR_OK;
}


uint32_t unicard_ff_tell ( const st_UNICARD_FF_FIL *fp ) {
    return fp->fptr;
}


uint32_t unicard_ff_size ( const st_UNICARD_FF_FIL *fp ) {
    return fp->objsize;
}


int unicard_ff_eof ( const st_UNICARD_FF_FIL *fp ) {
    return fp->fptr == fp->objsize;
}


/* ------------------------------------------------------------------------
 * Adresář
 * ------------------------------------------------------------------------ */

void unicard_ff_closedir ( st_UNICARD_FF_DIR *dp ) {
    if ( !dp ) return;
    ff_ents_free ( dp->ents, dp->count );
    g_free ( dp->host_dir );
    memset ( dp, 0, sizeof ( *dp ) );
}


FRESULT unicard_ff_opendir ( st_UNICARD_FF *vol, st_UNICARD_FF_DIR *dp, const char *path ) {
    if ( !dp ) return FR_INVALID_OBJECT;
    unicard_ff_closedir ( dp );
    st_FF_PATH r;
    FRESULT res = ff_follow ( vol, path, &r );
    if ( res == FR_OK && !r.is_dir ) res = FR_NO_PATH;
    if ( res == FR_NO_FILE ) res = FR_NO_PATH;
    if ( res == FR_OK ) {
        char *abs = ff_abs ( vol, r.obj_rel );
        res = ff_scan ( vol, abs, &dp->ents, &dp->count );
        if ( res == FR_OK ) {
            dp->fs = vol;
            dp->host_dir = abs;
            dp->index = 0;
        } else {
            g_free ( abs );
        }
    }
    ff_path_free ( &r );
    return res;
}


FRESULT unicard_ff_readdir ( st_UNICARD_FF_DIR *dp, st_UNICARD_FF_FILINFO *fno ) {
    if ( !dp || !dp->fs ) return FR_INVALID_OBJECT;
    memset ( fno, 0, sizeof ( *fno ) );
    while ( dp->index < dp->count ) {
        st_UNICARD_FF_ENT *e = &dp->ents[dp->index++];
        char *abs = g_strconcat ( dp->host_dir, "/", e->host, NULL );
        int ok = ff_fill_info ( dp->fs, abs, fno );
        g_free ( abs );
        if ( !ok ) continue;   /* mezitím smazaná položka (na FAT značka DDEM) */
        ff_get_names ( dp->fs, e, fno );
        return FR_OK;
    }
    fno->fname[0] = 0;
    return FR_OK;
}


/* ------------------------------------------------------------------------
 * Operace se jmény
 * ------------------------------------------------------------------------ */

FRESULT unicard_ff_stat ( st_UNICARD_FF *vol, const char *path, st_UNICARD_FF_FILINFO *fno ) {
    st_FF_PATH r;
    FRESULT res = ff_follow ( vol, path, &r );
    if ( res == FR_OK ) {
        if ( r.cf & NS_NONAME ) {
            res = FR_INVALID_NAME;
        } else {
            res = ff_info_of ( vol, &r, fno );
        }
    }
    ff_path_free ( &r );
    return res;
}


FRESULT unicard_ff_host_path ( st_UNICARD_FF *vol, const char *path, char **host_path ) {
    *host_path = NULL;
    st_FF_PATH r;
    FRESULT res = ff_follow ( vol, path, &r );
    if ( res == FR_OK ) {
        if ( r.cf & NS_NONAME ) {
            res = FR_INVALID_NAME;
        } else if ( r.is_dir ) {
            res = FR_NO_FILE;
        } else {
            *host_path = ff_abs ( vol, r.obj_rel );
        }
    }
    ff_path_free ( &r );
    return res;
}


FRESULT unicard_ff_unlink ( st_UNICARD_FF *vol, const char *path ) {
    FRESULT res = ff_write_access ( );
    if ( res != FR_OK ) return res;
    st_FF_PATH r;
    res = ff_follow ( vol, path, &r );
    if ( res == FR_OK && ( r.cf & NS_DOT ) ) res = FR_INVALID_NAME;
    if ( res == FR_OK ) {
        if ( r.cf & NS_NONAME ) {
            res = FR_INVALID_NAME;
        } else {
            char *abs = ff_abs ( vol, r.obj_rel );
            uint8_t attr = 0;
            ff_host_info ( abs, NULL, NULL, NULL, &attr );
            if ( attr & UNICARD_FF_AM_RDO ) {
                res = FR_DENIED;
            } else if ( r.is_dir ) {
                if ( 0 == strcmp ( r.obj_rel, vol->cdir ) ) {
                    res = FR_DENIED;
                } else {
                    GDir *dh = g_dir_open ( abs, 0, NULL );
                    if ( !dh ) {
                        res = FR_DISK_ERR;
                    } else {
                        if ( g_dir_read_name ( dh ) != NULL ) res = FR_DENIED;
                        g_dir_close ( dh );
                    }
                    if ( res == FR_OK && g_rmdir ( abs ) != 0 ) res = FR_DENIED;
                }
            } else {
                if ( g_remove ( abs ) != 0 ) res = FR_DENIED;
            }
            g_free ( abs );
        }
    }
    ff_path_free ( &r );
    return res;
}


FRESULT unicard_ff_mkdir ( st_UNICARD_FF *vol, const char *path ) {
    FRESULT res = ff_write_access ( );
    if ( res != FR_OK ) return res;
    st_FF_PATH r;
    res = ff_follow ( vol, path, &r );
    if ( res == FR_OK ) res = FR_EXIST;
    if ( res == FR_NO_FILE && ( r.cf & NS_DOT ) ) res = FR_INVALID_NAME;
    if ( res == FR_NO_FILE ) {
        char *hn = NULL;
        res = ff_register_name ( vol, &r, &hn );
        if ( res == FR_OK ) {
            char *rel = ff_child ( r.dir_rel, hn );
            char *abs = ff_abs ( vol, rel );
            if ( g_mkdir ( abs, 0775 ) != 0 ) {
                res = FR_DENIED;
            } else {
                uint16_t fd, ft;
                ff_fattime ( vol, &fd, &ft );
                time_t t = ff_fat_to_time ( fd, ft );
                if ( t != (time_t) -1 ) ff_host_set_mtime ( abs, t );
            }
            g_free ( abs );
            g_free ( rel );
        }
        g_free ( hn );
    }
    ff_path_free ( &r );
    return res;
}


FRESULT unicard_ff_rename ( st_UNICARD_FF *vol, const char *path_old, const char *path_new ) {
    FRESULT res = ff_write_access ( );
    if ( res != FR_OK ) return res;
    st_FF_PATH ro, rn;
    memset ( &rn, 0, sizeof ( rn ) );
    res = ff_follow ( vol, path_old, &ro );
    if ( res == FR_OK && ( ro.cf & ( NS_DOT | NS_NONAME ) ) ) res = FR_INVALID_NAME;
    if ( res == FR_OK ) {
        res = ff_follow ( vol, path_new, &rn );
        if ( res == FR_OK ) {
            /* Totéž jméno téhož objektu (jiná velikost písmen) je povolené. */
            res = ( rn.kind == FF_OBJ_ENTRY && 0 == strcmp ( rn.obj_rel, ro.obj_rel ) ) ? FR_NO_FILE : FR_EXIST;
        }
        if ( res == FR_NO_FILE ) {
            char *hn = NULL;
            res = ff_register_name ( vol, &rn, &hn );
            if ( res == FR_OK ) {
                char *rel = ff_child ( rn.dir_rel, hn );
                char *abs_new = ff_abs ( vol, rel );
                char *abs_old = ff_abs ( vol, ro.obj_rel );
                if ( g_rename ( abs_old, abs_new ) != 0 ) res = FR_DENIED;
                /* Pracovní adresář uvnitř přesunutého adresáře: na FAT zůstává
                 * stejný cluster, tady se přepíše cesta. */
                if ( res == FR_OK && ro.is_dir ) {
                    size_t ol = strlen ( ro.obj_rel );
                    if ( 0 == strncmp ( vol->cdir, ro.obj_rel, ol ) && ( vol->cdir[ol] == 0 || vol->cdir[ol] == '/' ) ) {
                        char *nc = g_strconcat ( rel, &vol->cdir[ol], NULL );
                        g_free ( vol->cdir );
                        vol->cdir = nc;
                    }
                }
                g_free ( abs_old );
                g_free ( abs_new );
                g_free ( rel );
            }
            g_free ( hn );
        }
    }
    ff_path_free ( &ro );
    ff_path_free ( &rn );
    return res;
}


FRESULT unicard_ff_chdir ( st_UNICARD_FF *vol, const char *path ) {
    st_FF_PATH r;
    FRESULT res = ff_follow ( vol, path, &r );
    if ( res == FR_OK ) {
        if ( r.is_dir ) {
            g_free ( vol->cdir );
            vol->cdir = g_strdup ( r.obj_rel );
        } else {
            res = FR_NO_PATH;
        }
    }
    if ( res == FR_NO_FILE ) res = FR_NO_PATH;
    ff_path_free ( &r );
    return res;
}


FRESULT unicard_ff_getcwd ( st_UNICARD_FF *vol, char *buff, unsigned len ) {
    if ( !buff || len == 0 ) return FR_INVALID_PARAMETER;
    buff[0] = 0;
    if ( !vol->root ) return FR_NOT_READY;
    char **comp = g_strsplit ( vol->cdir, "/", -1 );
    unsigned nc = 0;
    while ( comp[nc] && comp[nc][0] ) nc++;
    char *stack = g_malloc ( len );
    unsigned i = len;
    FRESULT res = FR_OK;
    /* Od pracovního adresáře nahoru: jméno adresáře v rodiči (get_fileinfo). */
    for ( int level = (int) nc - 1; level >= 0 && res == FR_OK; level-- ) {
        GString *parent = g_string_new ( "" );
        for ( int k = 0; k < level; k++ ) {
            if ( k ) g_string_append_c ( parent, '/' );
            g_string_append ( parent, comp[k] );
        }
        char *abs = ff_abs ( vol, parent->str );
        st_UNICARD_FF_ENT *ents;
        unsigned n;
        res = ff_scan ( vol, abs, &ents, &n );
        g_free ( abs );
        g_string_free ( parent, TRUE );
        if ( res != FR_OK ) {
            res = FR_INT_ERR;
            break;
        }
        int idx = -1;
        for ( unsigned k = 0; k < n; k++ ) {
            if ( 0 == strcmp ( ents[k].host, comp[level] ) ) {
                idx = (int) k;
                break;
            }
        }
        if ( idx < 0 ) {
            res = FR_INT_ERR;   /* "It cannot be 'not found'" */
            ff_ents_free ( ents, n );
            break;
        }
        st_UNICARD_FF_FILINFO fno;
        ff_get_names ( vol, &ents[idx], &fno );
        ff_ents_free ( ents, n );
        unsigned k = (unsigned) strlen ( fno.fname );
        if ( i < k + 3 ) {
            res = FR_NOT_ENOUGH_CORE;
            break;
        }
        while ( k ) stack[--i] = fno.fname[--k];
        stack[--i] = '/';
    }
    if ( res == FR_OK ) {
        char *tp = buff;
        if ( i == len ) {
            *tp++ = '/';
        } else {
            do {
                *tp++ = stack[i++];
            } while ( i < len );
        }
        *tp = 0;
    }
    g_free ( stack );
    g_strfreev ( comp );
    return res;
}


FRESULT unicard_ff_utime ( st_UNICARD_FF *vol, const char *path, uint16_t fdate, uint16_t ftime ) {
    FRESULT res = ff_write_access ( );
    if ( res != FR_OK ) return res;
    st_FF_PATH r;
    res = ff_follow ( vol, path, &r );
    if ( res == FR_OK && ( r.cf & ( NS_DOT | NS_NONAME ) ) ) res = FR_INVALID_NAME;
    if ( res == FR_OK ) {
        char *abs = ff_abs ( vol, r.obj_rel );
        time_t t = ff_fat_to_time ( fdate, ftime );
        if ( t == (time_t) -1 || !ff_host_set_mtime ( abs, t ) ) res = FR_DISK_ERR;
        st_UNICARD_FF_FIL *f = ff_open_file_for ( vol, abs );
        if ( res == FR_OK && f ) {
            f->dir_fdate = fdate;
            f->dir_ftime = ftime;
        }
        g_free ( abs );
    }
    ff_path_free ( &r );
    return res;
}


FRESULT unicard_ff_chmod ( st_UNICARD_FF *vol, const char *path, uint8_t attr, uint8_t mask ) {
    FRESULT res = ff_write_access ( );
    if ( res != FR_OK ) return res;
    st_FF_PATH r;
    res = ff_follow ( vol, path, &r );
    if ( res == FR_OK && ( r.cf & ( NS_DOT | NS_NONAME ) ) ) res = FR_INVALID_NAME;
    if ( res == FR_OK ) {
        mask &= UNICARD_FF_AM_RDO | UNICARD_FF_AM_HID | UNICARD_FF_AM_SYS | UNICARD_FF_AM_ARC;
        char *abs = ff_abs ( vol, r.obj_rel );
#ifdef _WIN32
        gunichar2 *w = g_utf8_to_utf16 ( abs, -1, NULL, NULL, NULL );
        DWORD wa = w ? GetFileAttributesW ( (LPCWSTR) w ) : INVALID_FILE_ATTRIBUTES;
        if ( wa == INVALID_FILE_ATTRIBUTES ) {
            res = FR_DISK_ERR;
        } else {
            wa = ( wa & ~(DWORD) mask ) | ( attr & mask );
            if ( !SetFileAttributesW ( (LPCWSTR) w, wa ) ) res = FR_DISK_ERR;
        }
        g_free ( w );
#else
        if ( mask & UNICARD_FF_AM_RDO ) {
            GStatBuf st;
            if ( g_stat ( abs, &st ) != 0 ) {
                res = FR_DISK_ERR;
            } else {
                mode_t m = st.st_mode & 07777;
                if ( attr & UNICARD_FF_AM_RDO ) m &= ~( S_IWUSR | S_IWGRP | S_IWOTH );
                else m |= S_IWUSR;
                if ( g_chmod ( abs, m ) != 0 ) res = FR_DISK_ERR;
            }
        }
#endif
        g_free ( abs );
    }
    ff_path_free ( &r );
    return res;
}


FRESULT unicard_ff_getfree ( st_UNICARD_FF *vol, uint32_t *tot_sect, uint32_t *fre_sect ) {
    *tot_sect = 0;
    *fre_sect = 0;
    if ( !vol->root ) return FR_NOT_READY;
    /* volné místo = dostupné tomuto procesu (kvóty) minus rezerva */
    return unicard_sd_free_sectors ( vol->root, tot_sect, fre_sect );
}


/* ------------------------------------------------------------------------
 * Stav pro snapshot
 * ------------------------------------------------------------------------ */

/** @brief Verze záznamu souboru a adresáře v bloku stavu. */
#define FF_STATE_VER 1


/**
 * @brief Cesta relativně ke kořeni svazku (bez úvodního oddělovače).
 * @param vol Svazek.
 * @param abs Úplná cesta na hostiteli.
 * @return Ukazatel do `abs` (kořen = ""), `abs` mimo kořen beze změny.
 */
static const char* ff_rel_of ( const st_UNICARD_FF *vol, const char *abs ) {
    size_t n = ( vol && vol->root ) ? strlen ( vol->root ) : 0;
    if ( n && 0 == strncmp ( abs, vol->root, n ) ) {
        abs += n;
        while ( *abs == '/' || *abs == 0x5C ) abs++;   /* '/' nebo zpětné lomítko */
    }
    return abs;
}


/**
 * @brief Skutečná (kanonická) cesta objektu na hostiteli po rozvinutí všech odkazů.
 *
 * Windows: otevře objekt bez přístupových práv (CreateFileW,
 * FILE_FLAG_BACKUP_SEMANTICS kvůli adresářům) a vezme
 * GetFinalPathNameByHandleW (rozvine symbolické odkazy i adresářová
 * propojení, junction, i v mezilehlých adresářích); předpona `\\?\` se
 * odstraní, `\\?\UNC\` se převede na `\\`. Jinde realpath().
 * @param path Cesta (UTF-8).
 * @return Nově alokovaná cesta v UTF-8 (g_free), NULL = objekt neexistuje
 *         nebo cestu nejde zjistit.
 */
static char* ff_host_final_path ( const char *path ) {
#ifdef _WIN32
    gunichar2 *w = g_utf8_to_utf16 ( path, -1, NULL, NULL, NULL );
    if ( !w ) return NULL;
    HANDLE h = CreateFileW ( (LPCWSTR) w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL );
    g_free ( w );
    if ( h == INVALID_HANDLE_VALUE ) return NULL;
    char *res = NULL;
    DWORD n = GetFinalPathNameByHandleW ( h, NULL, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS );
    if ( n > 0 ) {
        wchar_t *buf = g_new ( wchar_t, n + 1 );
        DWORD m = GetFinalPathNameByHandleW ( h, buf, n + 1, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS );
        if ( m > 0 && m <= n ) res = g_utf16_to_utf8 ( (const gunichar2*) buf, m, NULL, NULL, NULL );
        g_free ( buf );
    }
    CloseHandle ( h );
    if ( res && g_str_has_prefix ( res, "\\\\?\\UNC\\" ) ) {
        char *u = g_strconcat ( "\\\\", res + 8, NULL );
        g_free ( res );
        res = u;
    } else if ( res && g_str_has_prefix ( res, "\\\\?\\" ) ) {
        memmove ( res, res + 4, strlen ( res + 4 ) + 1 );
    }
    return res;
#else
    char *r = realpath ( path, NULL );
    if ( !r ) return NULL;
    char *res = g_strdup ( r );
    free ( r );
    return res;
#endif
}


/**
 * @brief Identita objektu na hostiteli: svazek a číslo souboru.
 *
 * Dva objekty jsou totožné, právě když se shodují oba členy (Windows:
 * sériové číslo svazku a 128bitové ID souboru FileIdInfo, na svazcích bez
 * něj 64bitový index z GetFileInformationByHandle; jinde `st_dev`
 * a `st_ino` ze stat()).
 */
typedef struct st_FF_HOST_ID {
    uint64_t dev;           /**< Svazek (Windows VolumeSerialNumber, jinde st_dev). */
    uint8_t ino[16];        /**< Číslo souboru (Windows FileId / index, jinde st_ino), zbytek nuly. */
} st_FF_HOST_ID;


/**
 * @brief Zjistí identitu objektu na hostiteli (po rozvinutí odkazů).
 * @param path Cesta (UTF-8).
 * @param id Výstup.
 * @return 1 zjištěno, 0 objekt neexistuje nebo identitu nejde zjistit.
 */
static int ff_host_id ( const char *path, st_FF_HOST_ID *id ) {
    memset ( id, 0, sizeof ( *id ) );
#ifdef _WIN32
    gunichar2 *w = g_utf8_to_utf16 ( path, -1, NULL, NULL, NULL );
    if ( !w ) return 0;
    HANDLE h = CreateFileW ( (LPCWSTR) w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL );
    g_free ( w );
    if ( h == INVALID_HANDLE_VALUE ) return 0;
    int ok = 0;
    FILE_ID_INFO fid;
    BY_HANDLE_FILE_INFORMATION fi;
    if ( GetFileInformationByHandleEx ( h, FileIdInfo, &fid, sizeof ( fid ) ) ) {
        id->dev = fid.VolumeSerialNumber;
        memcpy ( id->ino, &fid.FileId, sizeof ( fid.FileId ) < sizeof ( id->ino ) ? sizeof ( fid.FileId ) : sizeof ( id->ino ) );
        ok = 1;
    } else if ( GetFileInformationByHandle ( h, &fi ) ) {
        id->dev = fi.dwVolumeSerialNumber;
        uint64_t idx = ( (uint64_t) fi.nFileIndexHigh << 32 ) | fi.nFileIndexLow;
        memcpy ( id->ino, &idx, sizeof ( idx ) );
        ok = 1;
    }
    CloseHandle ( h );
    return ok;
#else
    struct stat st;
    if ( stat ( path, &st ) != 0 ) return 0;
    id->dev = (uint64_t) st.st_dev;
    uint64_t ino = (uint64_t) st.st_ino;
    memcpy ( id->ino, &ino, sizeof ( ino ) );
    return 1;
#endif
}


/**
 * @brief Rodičovský adresář úplné kanonické cesty (na místě).
 *
 * Windows: oddělovač je jen zpětné lomítko; kořen disku zůstane `C:\`,
 * u UNC se dojde až k `\\server` (ten už otevřít nejde). Jinde jen `/`;
 * kořen `/`.
 * @param p Cesta z ff_host_final_path(); zkrátí se.
 * @return 1 zkráceno na rodiče, 0 rodič není (kořen).
 */
static int ff_host_parent ( char *p ) {
#ifdef _WIN32
    char *s = strrchr ( p, 0x5C );
    if ( !s || s <= p + 1 ) return 0;
    if ( s == p + 2 && p[1] == ':' ) {
        if ( s[1] == 0 ) return 0;
        s[1] = 0;
        return 1;
    }
    *s = 0;
    return 1;
#else
    char *s = strrchr ( p, '/' );
    if ( !s || ( s == p && p[1] == 0 ) ) return 0;
    if ( s == p ) p[1] = 0;
    else *s = 0;
    return 1;
#endif
}


/**
 * @brief Leží skutečný cíl @p path v kořeni svazku?
 *
 * O příslušnosti nerozhoduje porovnání textu cest (oddělovače a velikost
 * písmen se mezi hostiteli i adresáři liší), ale identita souborů
 * (ff_host_id()): z kanonické cesty cíle po rozvinutí všech odkazů
 * (ff_host_final_path()) se postupně berou rodičovské adresáře a cíl leží
 * v kořeni, právě když je kořen (po rozvinutí odkazů) cílem samým nebo
 * jedním z jeho předků. Když identitu kořene, cíle nebo některého předka nejde zjistit,
 * odpoví 0 (obnova se odmítne). Odkaz dovnitř kořene tak projde, ven ne.
 * Mez: časové okno mezi touto kontrolou a otevřením (souběžná změna
 * adresářů na hostiteli) se nehlídá.
 * @param vol Svazek.
 * @param path Úplná cesta na hostiteli.
 * @return 1 = uvnitř kořene, 0 = mimo nebo nejde zjistit.
 */
static int ff_host_within_root ( const st_UNICARD_FF *vol, const char *path ) {
    st_FF_HOST_ID root, cur;
    if ( !ff_host_id ( vol->root, &root ) ) return 0;
    char *real = ff_host_final_path ( path );
    if ( !real ) return 0;
    int ok = 0;
    do {
        if ( !ff_host_id ( real, &cur ) ) break;
        if ( 0 == memcmp ( &cur, &root, sizeof ( cur ) ) ) {
            ok = 1;
            break;
        }
    } while ( ff_host_parent ( real ) );
    g_free ( real );
    return ok;
}


char* unicard_ff_state_host_path ( const st_UNICARD_FF *vol, const char *rel, int want_dir ) {
    if ( !vol || !vol->root || !rel ) return NULL;
    if ( !rel[0] ) return want_dir ? g_strdup ( vol->root ) : NULL;
    /* jen relativní cesta s '/' (jak ji zapisuje ff_rel_of()): žádné zpětné
     * lomítko, dvojtečka (disk Windows), lomítko na začátku ani na konci */
    if ( strchr ( rel, 0x5C ) || strchr ( rel, ':' ) || rel[0] == '/' ) return NULL;
    gchar **parts = g_strsplit ( rel, "/", -1 );
    char *cur = g_strdup ( vol->root );
    int ok = 1;
    for ( unsigned i = 0; ok && parts[i]; i++ ) {
        const char *c = parts[i];
        int last = ( parts[i + 1] == NULL );
        if ( !c[0] || 0 == strcmp ( c, "." ) || 0 == strcmp ( c, ".." ) ) {
            ok = 0;
            break;
        }
        /* položka musí být vidět jako při běžném přístupu karty (ff_scan:
         * jména, která FAT mít může, bez kolizí); ".." ani cizí cesta tam není */
        st_UNICARD_FF_ENT *ents = NULL;
        unsigned n = 0;
        if ( ff_scan ( vol, cur, &ents, &n ) != FR_OK ) {
            ok = 0;
            break;
        }
        int found = 0;
        for ( unsigned k = 0; k < n; k++ ) {
            if ( 0 == strcmp ( ents[k].host, c ) ) {
                found = ( last && !want_dir ) ? !ents[k].is_dir : ents[k].is_dir;
                break;
            }
        }
        ff_ents_free ( ents, n );
        if ( !found ) {
            ok = 0;
            break;
        }
        char *next = g_strconcat ( cur, "/", c, NULL );
        g_free ( cur );
        cur = next;
    }
    g_strfreev ( parts );
    /* jména jsou v pořádku; skutečný cíl (po odkazech a propojeních hostitele,
     * i v mezilehlých adresářích) ale musí ležet v kořeni SD (R02) */
    if ( ok && !ff_host_within_root ( vol, cur ) ) ok = 0;
    if ( !ok ) {
        g_free ( cur );
        return NULL;
    }
    return cur;
}


void unicard_ff_state_save_fil ( const st_UNICARD_FF_FIL *fp, GByteArray *out ) {
    unicard_state_put_u8 ( out, FF_STATE_VER );
    int open = ( fp && fp->fs && fp->host_path ) ? 1 : 0;
    unicard_state_put_u8 ( out, (uint8_t) open );
    if ( !open ) return;
    unicard_state_put_str ( out, ff_rel_of ( fp->fs, fp->host_path ) );
    unicard_state_put_u8 ( out, fp->flag );
    unicard_state_put_u32 ( out, fp->fptr );
    unicard_state_put_u32 ( out, fp->objsize );
    unicard_state_put_u32 ( out, fp->dir_size );
    unicard_state_put_u16 ( out, fp->dir_fdate );
    unicard_state_put_u16 ( out, fp->dir_ftime );
    unicard_state_put_u8 ( out, fp->dir_valid );
}


FRESULT unicard_ff_state_load_fil ( st_UNICARD_FF *vol, st_UNICARD_FF_FIL *fp, st_UNICARD_STATE_R *r ) {
    unicard_ff_fil_forget ( fp );
    if ( unicard_state_get_u8 ( r ) != FF_STATE_VER ) return FR_INT_ERR;
    if ( !unicard_state_get_u8 ( r ) ) return r->err ? FR_INT_ERR : FR_OK;
    char *rel = unicard_state_get_str ( r );
    uint8_t flag = unicard_state_get_u8 ( r );
    uint32_t fptr = unicard_state_get_u32 ( r );
    uint32_t objsize = unicard_state_get_u32 ( r );
    uint32_t dir_size = unicard_state_get_u32 ( r );
    uint16_t fdate = unicard_state_get_u16 ( r );
    uint16_t ftime = unicard_state_get_u16 ( r );
    uint8_t dir_valid = unicard_state_get_u8 ( r );
    if ( r->err || !rel || !vol || !vol->root ) {
        g_free ( rel );
        return FR_INT_ERR;
    }
    /* stav jen takový, jaký může vzniknout běžným přístupem karty (N01):
     * režim jen FA_READ, FA_WRITE a příznak změny, ukazatel nejvýš na konci
     * souboru (f_lseek i f_read ho tam drží), dir_valid 0 nebo 1;
     * nekonzistentní blok se odmítne dřív, než se cokoliv otevře */
    if ( ( flag & (uint8_t) ~( FA_READ | FA_WRITE | FA_MODIFIED ) ) || fptr > objsize || dir_valid > 1 ) {
        g_free ( rel );
        return FR_INT_ERR;
    }
    /* jen soubor uvnitř svazku, viditelný jako při běžném přístupu karty */
    char *abs = unicard_ff_state_host_path ( vol, rel, 0 );
    g_free ( rel );
    if ( !abs ) return FR_NO_FILE;
    /* s Read-only SD (a když zápis na hostiteli nejde) jen pro čtení: zápis
     * pak skončí FR_DENIED, ne tichou ztrátou dat */
    int wr = ( flag & FA_WRITE ) && !unicard_test_readonly ( );
    FILE *fh = g_fopen ( abs, wr ? "r+b" : "rb" );
    if ( !fh && wr ) {
        fh = g_fopen ( abs, "rb" );
        wr = 0;
    }
    if ( !fh ) {
        g_free ( abs );
        return FR_NO_FILE;
    }
    if ( !wr ) flag &= (uint8_t) ~( FA_WRITE | FA_MODIFIED );
    fp->fs = vol;
    fp->fh = fh;
    fp->host_path = abs;
    fp->flag = flag;
    fp->fptr = fptr;
    fp->objsize = objsize;
    fp->dir_size = dir_size;
    fp->dir_fdate = fdate;
    fp->dir_ftime = ftime;
    fp->dir_valid = dir_valid;
    fp->next_open = vol->open_files;
    vol->open_files = fp;
    return FR_OK;
}


void unicard_ff_state_save_dir ( const st_UNICARD_FF_DIR *dp, GByteArray *out ) {
    unicard_state_put_u8 ( out, FF_STATE_VER );
    int open = ( dp && dp->fs && dp->host_dir ) ? 1 : 0;
    unicard_state_put_u8 ( out, (uint8_t) open );
    if ( !open ) return;
    unicard_state_put_str ( out, ff_rel_of ( dp->fs, dp->host_dir ) );
    unicard_state_put_u32 ( out, dp->index );
}


FRESULT unicard_ff_state_load_dir ( st_UNICARD_FF *vol, st_UNICARD_FF_DIR *dp, st_UNICARD_STATE_R *r ) {
    unicard_ff_closedir ( dp );
    if ( unicard_state_get_u8 ( r ) != FF_STATE_VER ) return FR_INT_ERR;
    if ( !unicard_state_get_u8 ( r ) ) return r->err ? FR_INT_ERR : FR_OK;
    char *rel = unicard_state_get_str ( r );
    uint32_t index = unicard_state_get_u32 ( r );
    if ( r->err || !rel || !vol || !vol->root ) {
        g_free ( rel );
        return FR_INT_ERR;
    }
    char *abs = unicard_ff_state_host_path ( vol, rel, 1 );
    g_free ( rel );
    FRESULT res = abs ? ff_scan ( vol, abs, &dp->ents, &dp->count ) : FR_NO_PATH;
    if ( res != FR_OK ) {
        g_free ( abs );
        memset ( dp, 0, sizeof ( *dp ) );
        return res;
    }
    dp->fs = vol;
    dp->host_dir = abs;
    dp->index = ( index > dp->count ) ? dp->count : index;
    return FR_OK;
}
