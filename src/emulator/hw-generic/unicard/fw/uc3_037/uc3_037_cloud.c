/*
 * File:   uc3_037_cloud.c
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
 * @file uc3_037_cloud.c
 * @brief Firmware 0.37: svazek `cloud:` (`emu_CLOUD.c`), HTTP/1.1 GET nad modelem pcb lwIP.
 *
 * Přepis `src/emu_CLOUD.c` firmwaru `2feaff1` (unicard-mk3b). Jeden požadavek
 * najednou na server `CLOUDHOST` (výchozí `api.mzpico.com:80`), bez TLS:
 *
 *  - `/list?path=...`: odpověď JSON `{"folders":[..],"files":[{"name":..,"size":..}]}`
 *    se rovnou převádí na text FILELIST (`jméno[/]` 0Dh `velikost` 0Dh) do
 *    bufferu 8 KB (přes 8 KB chyba 4),
 *  - `/download?path=...`: tělo se zapisuje po kusech rovnou do otevřeného
 *    souboru na SD (soubor otevírá repozitář, `g_copy_out`); u `.mzf`, `.mzt`,
 *    `.m12` se délka kontroluje podle hlavičky MZF (neúplný MZF chyba 7),
 *  - tělo v kódování chunked i bez `Transfer-Encoding` (tělo, které začíná
 *    šestnáctkovou číslicí, je chunked; `api.mzpico.com` posílá chunked
 *    i s `Content-Length`), do zavření spojení i podle `Content-Length`,
 *  - kontrola na pozadí: jakmile je síť nahoře, za 2 s a pak každých 60 s
 *    `GET /list?path=/` (stačí stavový řádek) a podle výsledku stav
 *    `CLOUD` (OFF, WAIT, OK, FAIL) pro STATUS; požadavek programu ji přeruší.
 *
 * Chyby (CLOUD_ERR_*, ve stavu bajt 3 s kódem 7): 1 bez sítě, DNS nebo
 * spojení, 2 bez dat 10 s, 3 odpověď není 200 nebo spojení přerušené,
 * 4 výpis přes 8 KB, 5 jiný požadavek běží, 7 špatná odpověď nebo neúplný MZF,
 * 80h chyba zápisu na SD (FRESULT v uc3_037_cloud_fresult()).
 *
 * Odchylky: hlavička `User-Agent: Unicard (mz800emu)` místo `Unicard`
 * (rozhodnutí Michala, plán E7b O11); odpovědi serveru modul dostává jen
 * v bodech hranice snímku (B_f) jako fakty vrstvy hostitele a časový limit
 * i kontrola se dorovnávají při příkazu karty a na konci snímku (nejvýš
 * o 20 ms později než na kartě). `LocalTime` = emulovaný čas od zapnutí karty.
 *
 * Vlákna: jen emulátorové vlákno.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "uc3_037_net.h"
#include "uc3_037_net_int.h"
#include "uc3_037_repo.h"


/** @brief Krátké jméno stavu sítě. */
#define s_net g_uc3_037_net

/** @brief Výchozí server (`DEFAULT_HOST`). */
#define DEFAULT_HOST        "api.mzpico.com"
/** @brief Výchozí port (`DEFAULT_PORT`). */
#define DEFAULT_PORT        80
/** @brief Nejdelší jméno serveru i s nulou (`HOST_MAX`). */
#define HOST_MAX            64
/** @brief Nejdelší URL s procentovým kódováním i s nulou (`URL_MAX`). */
#define URL_MAX             200
/** @brief Čas bez dat od serveru do chyby 2 v ms (`IDLE_TIMEOUT`). */
#define IDLE_TIMEOUT        10000
/** @brief Řádek hlavičky odpovědi i s nulou; delší se zkrátí (`LINE_MAX` v `emu_CLOUD.c`; jméno bez střetu s `LINE_MAX` z `<limits.h>`, POSIX). */
#define CL_LINE_MAX            96

/** @brief Žádný požadavek. */
#define OP_NONE             0
/** @brief Výpis adresáře (FILELIST, READDIR). */
#define OP_LIST             1
/** @brief Stažení souboru (OPEN, COPY). */
#define OP_GET              2
/** @brief Kontrola cloudu na pozadí: jen stavový řádek odpovědi. */
#define OP_CHECK            3

/** @brief ms mezi kontrolami cloudu (`CHECK_PERIOD`). */
#define CHECK_PERIOD        60000u
/** @brief ms po zapnutí sítě do první kontroly (`CHECK_FIRST`). */
#define CHECK_FIRST         2000u

/** @brief Stav cloudu: bez sítě nebo serveru. */
#define H_OFF               0
/** @brief Stav cloudu: ještě neověřeno. */
#define H_WAIT              1
/** @brief Stav cloudu: server odpověděl. */
#define H_OK                2
/** @brief Stav cloudu: neodpověděl. */
#define H_FAIL              3

/** @brief Požadavek stojí. */
#define ST_IDLE             0
/** @brief Dotaz DNS na jméno serveru. */
#define ST_RESOLVING        1
/** @brief Navazování spojení. */
#define ST_CONNECTING       2
/** @brief Stavový řádek odpovědi. */
#define ST_STATUS           3
/** @brief Hlavičky odpovědi. */
#define ST_HEADERS          4
/** @brief Tělo odpovědi. */
#define ST_BODY             5
/** @brief Hotovo, výsledek v `result`. */
#define ST_DONE             6

/** @brief chunked: číslice velikosti kusu. */
#define CH_SIZE             0
/** @brief chunked: rozšíření za velikostí do konce řádku. */
#define CH_EXT              1
/** @brief chunked: data kusu. */
#define CH_DATA             2
/** @brief chunked: CRLF za daty. */
#define CH_CRLF             3

/** @brief Nejdelší klíč JSON i s nulou. */
#define J_KEY_MAX           16
/** @brief Nejdelší řetězec JSON i s nulou (jméno souboru). */
#define J_STR_MAX           64

/** @brief `content_len` neznámá. */
#define LEN_UNKNOWN         0xffffffffu

/**
 * @brief Stav klienta cloudu (statické proměnné `emu_CLOUD.c`).
 *
 * Invarianty: `op` = OP_NONE => `st` = ST_IDLE; `line_len` < CL_LINE_MAX;
 * `list_len` <= UC3_037_CLOUD_LIST_MAX; `j_str_len` < J_STR_MAX;
 * `j_name_len` < J_STR_MAX. Spojení s serverem drží `pcb`.
 */
static struct {
    char host[HOST_MAX];        /**< Server (`CLOUDHOST` nebo výchozí). */
    uint16_t port;              /**< Port serveru. */
    uint8_t health;             /**< H_*. */
    uint32_t t_check;           /**< LocalTime poslední kontroly. */
    uint8_t op;                 /**< OP_*. */
    uint8_t st;                 /**< ST_*. */
    int result;                 /**< Výsledek (0 nebo CLOUD_ERR_*). */
    uint8_t fres;               /**< FRESULT zápisu na SD. */
    st_UC3_037_PCB pcb;         /**< Spojení se serverem. */
    uint8_t addr[4];            /**< Adresa serveru. */
    char url[URL_MAX];          /**< Cesta požadavku. */
    uint32_t t_last;            /**< LocalTime posledních dat. */
    char line[CL_LINE_MAX];        /**< Řádek hlavičky. */
    uint8_t line_len;           /**< Délka řádku. */
    uint16_t http_code;         /**< Kód ze stavového řádku. */
    uint8_t chunked;            /**< Tělo chunked. */
    uint8_t body_started;       /**< První bajt těla rozhodl o chunked. */
    uint32_t content_len;       /**< Content-Length, LEN_UNKNOWN = neznámá. */
    uint32_t body_got;          /**< Bajty těla bez rámování chunked. */
    uint32_t raw_got;           /**< Bajty těla včetně rámování. */
    uint8_t ch_st;              /**< CH_*. */
    uint32_t ch_left;           /**< Zbytek kusu. */
    uint8_t ch_digits;          /**< Číslice velikosti kusu. */
    uint8_t mzf_head[20];       /**< Začátek MZF (délka těla v bajtech 18 a 19). */
    uint32_t expect_len;        /**< 128 + délka z hlavičky MZF, 0 = neznámá. */
    uint8_t is_mzf;             /**< .mzf, .mzt, .m12: kontrola délky. */
    uint16_t list_len;          /**< Délka textu výpisu. */
    uint8_t list_full;          /**< Výpis se nevešel. */
    uint8_t j_depth;            /**< Hloubka JSON (1 = hlavní objekt). */
    uint8_t j_arr;              /**< 1 = folders, 2 = files: pole na úrovni 2. */
    uint8_t j_in_str;           /**< V řetězci. */
    uint8_t j_esc;              /**< Po zpětném lomítku. */
    uint8_t j_u;                /**< Zbývající číslice `\uXXXX`. */
    uint16_t j_uval;            /**< Hodnota `\uXXXX`. */
    char j_str[J_STR_MAX];      /**< Řetězec. */
    uint8_t j_str_len;          /**< Délka řetězce. */
    uint8_t j_after_key;        /**< Řetězec byl klíč (následuje ':'). */
    char j_key[J_KEY_MAX];      /**< Poslední klíč. */
    uint8_t j_num;              /**< Čte se číslo. */
    uint32_t j_numval;          /**< Hodnota čísla. */
    char j_name[J_STR_MAX];     /**< Jméno souboru v objektu. */
    uint8_t j_name_len;         /**< Délka jména. */
    uint32_t j_size;            /**< Velikost souboru v objektu. */
    uint8_t j_expect_key;       /**< V objektu se čeká klíč. */
} s_cl;

/** @brief Text výpisu FILELIST (`list_buf`, CCM 8 KB). */
static char s_list_buf[UC3_037_CLOUD_LIST_MAX];

/** @brief Soubor stahování (`out`, vlastník repozitář); NULL mimo OP_GET. */
static st_UNICARD_FF_FIL *s_out = NULL;

/** @brief Spojení hostitele z doby před zapnutím karty nebo načtením stavu: zruší se, pokud ho nový stav nedrží. */
static uint32_t s_cl_orphan = 0;

static void finish ( int res );


/** @brief LocalTime karty: ms od zapnutí karty (emulovaný čas). @return Čas. */
static uint32_t local_time ( void ) {
    uint64_t now = uc3_037_net_now_ms ( );
    return ( now > s_net.origin_ms ) ? (uint32_t) ( now - s_net.origin_ms ) : 0;
}


/* ------------------------------------------------------------------------
 * Cesta
 * ------------------------------------------------------------------------ */

int uc3_037_cloud_is_path ( const char *path ) {
    return ( ( path[0] == 'c' ) || ( path[0] == 'C' ) ) && !strncasecmp ( path, "cloud:", 6 );
}


/**
 * @brief make_url: `cloud:/a b/x.mzf` -> `/list?path=/a%20b/x.mzf`.
 * @param what `list` nebo `download`.
 * @param path Cesta (s předponou `cloud:` nebo bez ní).
 * @return 1 = hotovo, 0 = cesta je moc dlouhá.
 */
static int make_url ( const char *what, const char *path ) {
    static const char hex[] = "0123456789ABCDEF";
    int n = snprintf ( s_cl.url, sizeof ( s_cl.url ), "/%s?path=", what );
    const unsigned char *p = (const unsigned char *) path;
    if ( uc3_037_cloud_is_path ( path ) ) p += 6;
    if ( *p != '/' ) s_cl.url[n++] = '/';
    for (; *p; p++ ) {
        if ( n > URL_MAX - 4 ) return 0;
        if ( ( *p >= 'A' && *p <= 'Z' ) || ( *p >= 'a' && *p <= 'z' ) || ( *p >= '0' && *p <= '9' ) ||
             *p == '/' || *p == '.' || *p == '_' || *p == '-' || *p == '~' ) {
            s_cl.url[n++] = (char) *p;
        } else {
            s_cl.url[n++] = '%';
            s_cl.url[n++] = hex[*p >> 4];
            s_cl.url[n++] = hex[*p & 15];
        }
    }
    s_cl.url[n] = 0;
    return 1;
}


/* ------------------------------------------------------------------------
 * Výpis: JSON -> FILELIST
 * ------------------------------------------------------------------------ */

/**
 * @brief list_add: záznam `jméno[/]` 0Dh `velikost` 0Dh; co se nevejde, nastaví `list_full`.
 * @param name Jméno.
 * @param len Délka jména (0 = nic).
 * @param dir 1 = složka.
 * @param size Velikost.
 */
static void list_add ( const char *name, uint8_t len, int dir, uint32_t size ) {
    char num[12];
    int nl;
    if ( !len || s_cl.list_full ) return;
    nl = snprintf ( num, sizeof ( num ), "%lu", (unsigned long) size );
    if ( s_cl.list_len + len + 1 + 1 + nl + 1 > UC3_037_CLOUD_LIST_MAX ) {
        s_cl.list_full = 1;
        return;
    }
    memcpy ( &s_list_buf[s_cl.list_len], name, len );
    s_cl.list_len += len;
    if ( dir ) s_list_buf[s_cl.list_len++] = '/';
    s_list_buf[s_cl.list_len++] = 0x0d;
    memcpy ( &s_list_buf[s_cl.list_len], num, nl );
    s_cl.list_len += nl;
    s_list_buf[s_cl.list_len++] = 0x0d;
}


/** @brief j_str_add: znak do řetězce (řídicí znaky = '_', delší řetězec se zkrátí). @param c Znak. */
static void j_str_add ( uint8_t c ) {
    if ( c < 0x20 ) c = '_';
    if ( s_cl.j_str_len < J_STR_MAX - 1 ) s_cl.j_str[s_cl.j_str_len++] = (char) c;
}


/** @brief j_str_end: dokončený řetězec je klíč, jméno složky, nebo jméno souboru. */
static void j_str_end ( void ) {
    s_cl.j_str[s_cl.j_str_len] = 0;
    if ( s_cl.j_expect_key ) {
        strncpy ( s_cl.j_key, s_cl.j_str, J_KEY_MAX - 1 );
        s_cl.j_key[J_KEY_MAX - 1] = 0;
        s_cl.j_after_key = 1;
        return;
    }
    if ( s_cl.j_depth == 2 && s_cl.j_arr == 1 ) {
        list_add ( s_cl.j_str, s_cl.j_str_len, 1, 0 );
    } else if ( s_cl.j_depth == 3 && s_cl.j_arr == 2 && !strcmp ( s_cl.j_key, "name" ) ) {
        memcpy ( s_cl.j_name, s_cl.j_str, s_cl.j_str_len );
        s_cl.j_name_len = s_cl.j_str_len;
    }
}


/** @brief j_num_end: dokončené číslo (velikost souboru). */
static void j_num_end ( void ) {
    s_cl.j_num = 0;
    if ( s_cl.j_depth == 3 && s_cl.j_arr == 2 && !strcmp ( s_cl.j_key, "size" ) ) s_cl.j_size = s_cl.j_numval;
}


/** @brief json_byte: jeden bajt JSON výpisu (zjednodušený rozbor jako na kartě). @param c Bajt. */
static void json_byte ( uint8_t c ) {
    if ( s_cl.j_in_str ) {
        if ( s_cl.j_u ) {
            /* \uXXXX: znak do UTF-8 */
            int v = ( c >= '0' && c <= '9' ) ? c - '0' : ( ( c | 0x20 ) >= 'a' && ( c | 0x20 ) <= 'f' ) ? ( c | 0x20 ) - 'a' + 10 : -1;
            if ( v < 0 ) {
                s_cl.j_u = 0;
                return;
            }
            s_cl.j_uval = (uint16_t) ( ( s_cl.j_uval << 4 ) | v );
            if ( --s_cl.j_u ) return;
            if ( s_cl.j_uval < 0x80 ) {
                j_str_add ( (uint8_t) s_cl.j_uval );
            } else if ( s_cl.j_uval < 0x800 ) {
                j_str_add ( (uint8_t) ( 0xc0 | ( s_cl.j_uval >> 6 ) ) );
                j_str_add ( (uint8_t) ( 0x80 | ( s_cl.j_uval & 0x3f ) ) );
            } else {
                j_str_add ( (uint8_t) ( 0xe0 | ( s_cl.j_uval >> 12 ) ) );
                j_str_add ( (uint8_t) ( 0x80 | ( ( s_cl.j_uval >> 6 ) & 0x3f ) ) );
                j_str_add ( (uint8_t) ( 0x80 | ( s_cl.j_uval & 0x3f ) ) );
            }
            return;
        }
        if ( s_cl.j_esc ) {
            s_cl.j_esc = 0;
            switch ( c ) {
                case 'u':
                    s_cl.j_u = 4;
                    s_cl.j_uval = 0;
                    break;
                case 'n': case 'r': case 't': case 'b': case 'f':
                    j_str_add ( '_' );
                    break;
                default:
                    j_str_add ( c );    /* \" \\ \/ */
                    break;
            }
            return;
        }
        if ( c == '\\' ) {
            s_cl.j_esc = 1;
            return;
        }
        if ( c == '"' ) {
            s_cl.j_in_str = 0;
            j_str_end ( );
            return;
        }
        j_str_add ( c );
        return;
    }
    if ( s_cl.j_num ) {
        if ( c >= '0' && c <= '9' ) {
            s_cl.j_numval = s_cl.j_numval * 10 + ( c - '0' );
            return;
        }
        j_num_end ( );
    }
    switch ( c ) {
        case '"':
            s_cl.j_in_str = 1;
            s_cl.j_esc = 0;
            s_cl.j_u = 0;
            s_cl.j_str_len = 0;
            break;
        case ':':
            if ( s_cl.j_after_key ) {
                s_cl.j_after_key = 0;
                s_cl.j_expect_key = 0;
            }
            break;
        case ',':
            if ( s_cl.j_depth == 1 || s_cl.j_depth == 3 ) s_cl.j_expect_key = 1;    /* další člen objektu */
            break;
        case '{':
            s_cl.j_depth++;
            s_cl.j_expect_key = 1;
            if ( s_cl.j_depth == 3 ) {
                s_cl.j_name_len = 0;
                s_cl.j_size = 0;
                s_cl.j_key[0] = 0;
            }
            break;
        case '}':
            if ( s_cl.j_depth == 3 && s_cl.j_arr == 2 ) list_add ( s_cl.j_name, s_cl.j_name_len, 0, s_cl.j_size );
            if ( s_cl.j_depth ) s_cl.j_depth--;
            s_cl.j_expect_key = ( s_cl.j_depth == 1 || s_cl.j_depth == 3 );
            break;
        case '[':
            s_cl.j_depth++;
            if ( s_cl.j_depth == 2 ) s_cl.j_arr = !strcmp ( s_cl.j_key, "folders" ) ? 1 : !strcmp ( s_cl.j_key, "files" ) ? 2 : 0;
            s_cl.j_expect_key = 0;
            break;
        case ']':
            if ( s_cl.j_depth ) s_cl.j_depth--;
            if ( s_cl.j_depth == 1 ) s_cl.j_arr = 0;
            s_cl.j_expect_key = ( s_cl.j_depth == 1 || s_cl.j_depth == 3 );
            break;
        default:
            if ( c >= '0' && c <= '9' ) {
                s_cl.j_num = 1;
                s_cl.j_numval = c - '0';
            }
            break;
    }
}


/* ------------------------------------------------------------------------
 * Tělo odpovědi
 * ------------------------------------------------------------------------ */

/**
 * @brief body_data: bajty těla (bez rámování chunked) do výpisu nebo do souboru na SD.
 *
 * Zápis jde přes unicard_ff_write() (Read-only SD = FR_WRITE_PROTECTED,
 * zápis ukončí osu historie). Neúplný zápis (plná karta) = FR_DENIED.
 * @param d Data.
 * @param n Počet.
 * @return 1 = pokračovat, 0 = zápis selhal (`fres`).
 */
static int body_data ( const uint8_t *d, uint32_t n ) {
    uint32_t i;
    if ( !n ) return 1;
    if ( s_cl.op == OP_LIST ) {
        for ( i = 0; i < n; i++ ) json_byte ( d[i] );
    } else {
        uint32_t bw = 0;
        FRESULT fr;
        for ( i = 0; i < n && s_cl.body_got + i < sizeof ( s_cl.mzf_head ); i++ ) s_cl.mzf_head[s_cl.body_got + i] = d[i];
        if ( s_cl.is_mzf && s_cl.body_got < sizeof ( s_cl.mzf_head ) && s_cl.body_got + n >= sizeof ( s_cl.mzf_head ) )
            s_cl.expect_len = 128 + ( s_cl.mzf_head[18] | ( s_cl.mzf_head[19] << 8 ) );
        fr = s_out ? unicard_ff_write ( s_out, d, n, &bw ) : FR_INVALID_OBJECT;
        if ( FR_OK == fr && bw != n ) fr = FR_DENIED;     /* plná karta */
        s_cl.fres = (uint8_t) fr;
        if ( FR_OK != fr ) return 0;
    }
    s_cl.body_got += n;
    return 1;
}


/** @brief is_hex. @param c Znak. @return 1 = šestnáctková číslice. */
static int is_hex ( uint8_t c ) {
    return ( c >= '0' && c <= '9' ) || ( ( c | 0x20 ) >= 'a' && ( c | 0x20 ) <= 'f' );
}


/**
 * @brief body: úsek těla.
 * @param d Data.
 * @param n Počet.
 * @return 1 = pokračovat, 0 = konec (výsledek nastavený).
 */
static int body ( const uint8_t *d, uint32_t n ) {
    uint32_t i = 0;
    if ( !s_cl.body_started && n ) {
        s_cl.body_started = 1;
        if ( !s_cl.chunked && is_hex ( d[0] ) ) s_cl.chunked = 1;     /* chunked s Content-Length (api.mzpico.com) */
    }
    s_cl.raw_got += n;
    if ( !s_cl.chunked ) {
        if ( s_cl.content_len != LEN_UNKNOWN && s_cl.body_got + n > s_cl.content_len ) n = s_cl.content_len - s_cl.body_got;
        if ( !body_data ( d, n ) ) {
            finish ( UC3_037_CLOUD_ERR_FS );
            return 0;
        }
        if ( s_cl.content_len != LEN_UNKNOWN && s_cl.body_got >= s_cl.content_len ) {
            finish ( 0 );
            return 0;
        }
        return 1;
    }
    while ( i < n ) {
        uint8_t c = d[i];
        switch ( s_cl.ch_st ) {
            case CH_SIZE:
                if ( is_hex ( c ) ) {
                    if ( s_cl.ch_digits++ >= 7 ) {
                        finish ( UC3_037_CLOUD_ERR_INVALID );
                        return 0;
                    }
                    s_cl.ch_left = ( s_cl.ch_left << 4 ) | (uint32_t) ( ( c <= '9' ) ? c - '0' : ( c | 0x20 ) - 'a' + 10 );
                    i++;
                    break;
                }
                if ( !s_cl.ch_digits ) {
                    finish ( UC3_037_CLOUD_ERR_INVALID );
                    return 0;
                }
                s_cl.ch_st = CH_EXT;
                /* fall through */
            case CH_EXT:
                i++;
                if ( c == '\n' ) {
                    if ( !s_cl.ch_left ) {
                        finish ( 0 );   /* poslední kus, trailery nás nezajímají */
                        return 0;
                    }
                    s_cl.ch_st = CH_DATA;
                }
                break;
            case CH_DATA:
            {
                uint32_t k = n - i;
                if ( k > s_cl.ch_left ) k = s_cl.ch_left;
                if ( !body_data ( &d[i], k ) ) {
                    finish ( UC3_037_CLOUD_ERR_FS );
                    return 0;
                }
                i += k;
                s_cl.ch_left -= k;
                if ( !s_cl.ch_left ) s_cl.ch_st = CH_CRLF;
                break;
            }
            default:    /* CH_CRLF */
                i++;
                if ( c == '\n' ) {
                    s_cl.ch_st = CH_SIZE;
                    s_cl.ch_digits = 0;
                    s_cl.ch_left = 0;
                }
                break;
        }
    }
    return 1;
}


/**
 * @brief header_line: jeden řádek hlavičky (bez CRLF) v `line`.
 * @return 1 = pokračovat, 0 = konec (výsledek nastavený).
 */
static int header_line ( void ) {
    s_cl.line[s_cl.line_len] = 0;
    if ( s_cl.st == ST_STATUS ) {
        /* "HTTP/1.1 200 OK" */
        if ( strncmp ( s_cl.line, "HTTP/1.", 7 ) || s_cl.line_len < 12 ) {
            finish ( UC3_037_CLOUD_ERR_INVALID );
            return 0;
        }
        s_cl.http_code = (uint16_t) atoi ( &s_cl.line[9] );
        if ( OP_CHECK == s_cl.op ) {
            finish ( ( 200 == s_cl.http_code ) ? 0 : UC3_037_CLOUD_ERR_FAILED );    /* kontrole stačí */
            return 0;
        }
        if ( 200 != s_cl.http_code ) {
            finish ( UC3_037_CLOUD_ERR_FAILED );
            return 0;
        }
        s_cl.st = ST_HEADERS;
        return 1;
    }
    if ( !s_cl.line_len ) {
        /* prázdný řádek: tělo */
        s_cl.st = ST_BODY;
        if ( s_cl.content_len == 0 ) {
            finish ( 0 );
            return 0;
        }
        return 1;
    }
    if ( !strncasecmp ( s_cl.line, "content-length:", 15 ) ) s_cl.content_len = (uint32_t) strtoul ( &s_cl.line[15], NULL, 10 );
    else if ( !strncasecmp ( s_cl.line, "transfer-encoding:", 18 ) && strstr ( &s_cl.line[18], "chunked" ) ) s_cl.chunked = 1;
    return 1;
}


/* ------------------------------------------------------------------------
 * Spojení
 * ------------------------------------------------------------------------ */

/** @brief conn_close: zavře spojení (tcp_close, při chybě tcp_abort). */
static void conn_close ( void ) {
    uc3_037_pcb_close ( &s_cl.pcb );
}


/**
 * @brief finish: konec požadavku, výsledek (spojení zavírá volající).
 * @param res 0 nebo CLOUD_ERR_*.
 */
static void finish ( int res ) {
    if ( s_cl.st == ST_DONE || s_cl.op == OP_NONE ) return;
    if ( !res && s_cl.op == OP_LIST && s_cl.list_full ) res = UC3_037_CLOUD_ERR_TOO_LARGE;
    if ( !res && s_cl.op == OP_GET && s_cl.is_mzf && ( s_cl.body_got < 20 || s_cl.body_got < s_cl.expect_len ) ) res = UC3_037_CLOUD_ERR_INVALID;     /* neúplný MZF */
    if ( !res && s_cl.op == OP_GET && !s_cl.chunked && s_cl.content_len != LEN_UNKNOWN && s_cl.body_got < s_cl.content_len ) res = UC3_037_CLOUD_ERR_FAILED;
    s_cl.result = res;
    s_cl.st = ST_DONE;
}


/** @brief cloud_err: lwIP pcb zrušilo (RST, vypršení, tcp_abort); pcb je už volné. */
static void cloud_err ( void ) {
    finish ( UC3_037_CLOUD_ERR_FAILED );
}


/**
 * @brief cloud_recv s daty: `tcp_recved` celého pbuf, `t_last`, řádky hlavičky a tělo; po výsledku `drop`.
 * @param c Data.
 * @param len Počet.
 */
static void cloud_recv ( const uint8_t *c, uint32_t len ) {
    uint32_t i = 0;
    uc3_037_pcb_recved ( &s_cl.pcb, len );
    s_cl.t_last = local_time ( );
    while ( i < len && s_cl.st != ST_DONE ) {
        if ( s_cl.st == ST_BODY ) {
            body ( &c[i], len - i );
            break;
        }
        if ( c[i] == '\n' ) {
            if ( s_cl.line_len && s_cl.line[s_cl.line_len - 1] == '\r' ) s_cl.line_len--;
            header_line ( );
            s_cl.line_len = 0;
        } else if ( s_cl.line_len < CL_LINE_MAX - 1 ) {
            s_cl.line[s_cl.line_len++] = (char) c[i];
        }
        i++;
    }
    if ( s_cl.st == ST_DONE ) conn_close ( );
    else uc3_037_pcb_output ( &s_cl.pcb );
}


/** @brief cloud_recv s NULL: server zavřel spojení (Connection: close). */
static void cloud_peer_closed ( void ) {
    if ( s_cl.st == ST_BODY && !s_cl.chunked && s_cl.content_len == LEN_UNKNOWN ) finish ( 0 );     /* tělo do konce spojení */
    else finish ( UC3_037_CLOUD_ERR_FAILED );
    conn_close ( );
}


/** @brief cloud_connected: spojení navázané, požadavek GET. */
static void cloud_connected ( void ) {
    char req[URL_MAX + HOST_MAX + 128];
    int n;
    if ( s_cl.port == DEFAULT_PORT )
        n = snprintf ( req, sizeof ( req ), "GET %s HTTP/1.1\r\nHost: %s\r\n", s_cl.url, s_cl.host );
    else
        n = snprintf ( req, sizeof ( req ), "GET %s HTTP/1.1\r\nHost: %s:%u\r\n", s_cl.url, s_cl.host, (unsigned) s_cl.port );
    /* User-Agent: odchylka, karta posílá "Unicard" (rozhodnutí O11) */
    n += snprintf ( &req[n], sizeof ( req ) - (size_t) n, "User-Agent: Unicard (mz800emu)\r\nConnection: close\r\n\r\n" );
    s_cl.st = ST_STATUS;
    s_cl.t_last = local_time ( );
    if ( uc3_037_pcb_sndbuf ( &s_cl.pcb ) < (uint32_t) n || uc3_037_pcb_write ( &s_cl.pcb, (const uint8_t *) req, (unsigned) n ) ) {
        uc3_037_pcb_abort ( &s_cl.pcb );
        finish ( UC3_037_CLOUD_ERR_FAILED );
        return;
    }
    uc3_037_pcb_output ( &s_cl.pcb );
}


/** @brief connect_addr: tcp_new a tcp_connect na adresu serveru; bez cesty chyba 1. */
static void connect_addr ( void ) {
    s_cl.st = ST_CONNECTING;
    s_cl.t_last = local_time ( );
    if ( uc3_037_pcb_connect ( &s_cl.pcb, s_cl.addr, s_cl.port ) ) {
        conn_close ( );
        finish ( UC3_037_CLOUD_ERR_NOT_CONNECTED );
    }
}


void uc3_037_cloud_dns_found ( const uint8_t *addr ) {
    if ( s_cl.st != ST_RESOLVING ) return;      /* mezitím zrušeno */
    if ( !addr ) {
        finish ( UC3_037_CLOUD_ERR_NOT_CONNECTED );
        return;
    }
    memcpy ( s_cl.addr, addr, 4 );
    connect_addr ( );
}


/** @brief Dostupnost bez dorovnání sítě (emuCLOUD_available). @return 1 = linka, rozhraní a server. */
static int available ( void ) {
    /* PHY_ETH_OK && netif_is_up && host[0]; rozhraní je nahoře s linkou */
    return s_net.link && s_cl.host[0];
}


/**
 * @brief start: nový požadavek (kontrola na pozadí ustoupí požadavku programu).
 * @param o OP_*.
 * @param what `list` nebo `download`.
 * @param path Cesta.
 * @return 0 = běží (nebo už skončil), jinak CLOUD_ERR_*.
 */
static int start ( uint8_t o, const char *what, const char *path ) {
    int r;
    if ( OP_CHECK == s_cl.op && OP_CHECK != o ) {
        conn_close ( );
        s_cl.op = OP_NONE;
        s_cl.st = ST_IDLE;
    }
    if ( s_cl.op != OP_NONE && s_cl.st != ST_DONE ) return UC3_037_CLOUD_ERR_BUSY;
    if ( !available ( ) ) return UC3_037_CLOUD_ERR_NOT_CONNECTED;
    if ( !make_url ( what, path ) ) return UC3_037_CLOUD_ERR_INVALID;
    s_cl.op = o;
    s_cl.result = 0;
    s_cl.fres = FR_OK;
    s_cl.line_len = 0;
    s_cl.http_code = 0;
    s_cl.chunked = 0;
    s_cl.body_started = 0;
    s_cl.content_len = LEN_UNKNOWN;
    s_cl.body_got = 0;
    s_cl.raw_got = 0;
    s_cl.ch_st = CH_SIZE;
    s_cl.ch_left = 0;
    s_cl.ch_digits = 0;
    s_cl.expect_len = 0;
    if ( OP_CHECK != o ) {
        /* kontrola nesmí smazat výpis, který MZ právě čte */
        s_cl.list_len = 0;
        s_cl.list_full = 0;
    }
    s_cl.j_depth = 0;
    s_cl.j_arr = 0;
    s_cl.j_in_str = 0;
    s_cl.j_esc = 0;
    s_cl.j_u = 0;
    s_cl.j_after_key = 0;
    s_cl.j_expect_key = 0;
    s_cl.j_num = 0;
    s_cl.j_key[0] = 0;
    s_cl.st = ST_RESOLVING;
    s_cl.t_last = local_time ( );
    r = uc3_037_dns_gethostbyname ( s_cl.host, s_cl.addr, UC3_037_DNS_OWNER_CLOUD );
    if ( r == 0 ) connect_addr ( );
    else if ( r != 1 ) finish ( UC3_037_CLOUD_ERR_NOT_CONNECTED );
    return 0;
}


/* ------------------------------------------------------------------------
 * Rozhraní pro repozitář a STATUS
 * ------------------------------------------------------------------------ */

int uc3_037_net_cloud_available ( void ) {
    uc3_037_net_sync ( );
    return available ( );
}


int uc3_037_cloud_list ( const char *path ) {
    uc3_037_net_sync ( );
    s_cl.is_mzf = 0;
    s_out = NULL;
    return start ( OP_LIST, "list", path );
}


int uc3_037_cloud_get ( const char *path, st_UNICARD_FF_FIL *o ) {
    size_t n = strlen ( path );
    uc3_037_net_sync ( );
    s_out = o;
    s_cl.is_mzf = ( n > 4 ) && ( !strcasecmp ( &path[n - 4], ".mzf" ) || !strcasecmp ( &path[n - 4], ".mzt" ) ||
                                 !strcasecmp ( &path[n - 4], ".m12" ) );
    return start ( OP_GET, "download", path );
}


int uc3_037_cloud_result ( void ) {
    uc3_037_net_sync ( );
    if ( s_cl.op == OP_NONE ) return UC3_037_CLOUD_ERR_FAILED;
    if ( s_cl.st != ST_DONE ) return UC3_037_CLOUD_RUNNING;
    s_cl.health = ( s_cl.result && !s_cl.http_code ) ? H_FAIL : H_OK;   /* server odpověděl (i 404): cloud jde */
    s_cl.op = OP_NONE;
    s_cl.st = ST_IDLE;
    s_out = NULL;
    return s_cl.result;
}


uint8_t uc3_037_cloud_fresult ( void ) {
    return s_cl.fres;
}


uint8_t uc3_037_cloud_percent ( void ) {
    uint32_t total, p;
    uc3_037_net_sync ( );
    total = s_cl.expect_len ? s_cl.expect_len : ( ( s_cl.content_len != LEN_UNKNOWN && !s_cl.chunked ) ? s_cl.content_len : 0 );
    if ( s_cl.op != OP_GET || !total ) return 0;
    p = (uint32_t) ( ( (uint64_t) s_cl.body_got * 100 ) / total );
    return ( p > 99 ) ? 99 : (uint8_t) p;
}


void uc3_037_cloud_cancel ( void ) {
    conn_close ( );
    s_cl.op = OP_NONE;
    s_cl.st = ST_IDLE;
    s_out = NULL;
}


const char* uc3_037_net_cloud_health ( void ) {
    static const char * const txt[] = { "WAIT", "WAIT", "OK", "FAIL" };    /* H_OFF se sítí: ještě nebylo poll */
    uc3_037_net_sync ( );
    if ( !available ( ) ) return "OFF";
    return txt[s_cl.health & 3];
}


const char* uc3_037_cloud_list_text ( uint16_t *len ) {
    *len = s_cl.list_len;
    return s_list_buf;
}


/* ------------------------------------------------------------------------
 * Rozhraní pro síťovou část modulu
 * ------------------------------------------------------------------------ */

void uc3_037_cloud_defaults ( void ) {
    strcpy ( s_cl.host, DEFAULT_HOST );
    s_cl.port = DEFAULT_PORT;
}


void uc3_037_cloud_set_host ( const char *val ) {
    unsigned int n = 0;
    while ( *val && ( (unsigned char) *val <= ' ' ) ) val++;
    if ( !strncmp ( val, "http://", 7 ) ) val += 7;
    while ( (unsigned char) val[n] > ' ' && !strchr ( ":/;#", val[n] ) && ( n < sizeof ( s_cl.host ) - 1 ) ) n++;
    if ( !n ) {
        uc3_037_cloud_defaults ( );
        return;
    }
    memcpy ( s_cl.host, val, n );
    s_cl.host[n] = 0;
    s_cl.port = DEFAULT_PORT;
    if ( val[n] == ':' ) s_cl.port = (uint16_t) atoi ( &val[n + 1] );
    if ( !s_cl.port ) s_cl.port = DEFAULT_PORT;
}


void uc3_037_cloud_power_on ( void ) {
    if ( s_cl.pcb.id ) {
        if ( s_cl_orphan && ( s_cl_orphan != s_cl.pcb.id ) ) unicard_net_host_tcp_abort ( s_cl_orphan );
        s_cl_orphan = s_cl.pcb.id;
    }
    /* emuCLOUD_init: pcb = NULL bez zavírání (paměť karty po zapnutí) */
    memset ( &s_cl, 0, sizeof ( s_cl ) );
    uc3_037_pcb_init ( &s_cl.pcb );
    uc3_037_cloud_defaults ( );
    s_cl.op = OP_NONE;
    s_cl.st = ST_IDLE;
    s_cl.health = H_OFF;
    s_cl.t_check = 0;
    s_out = NULL;
}


void uc3_037_cloud_detach ( void ) {
    if ( s_cl.pcb.id ) unicard_net_host_tcp_abort ( s_cl.pcb.id );
    if ( s_cl_orphan && ( s_cl_orphan != s_cl.pcb.id ) ) unicard_net_host_tcp_abort ( s_cl_orphan );
    s_cl_orphan = 0;
    s_cl.pcb.id = 0;
}


void uc3_037_cloud_verify ( int check_host ) {
    if ( s_cl_orphan ) {
        if ( s_cl_orphan != s_cl.pcb.id ) unicard_net_host_tcp_abort ( s_cl_orphan );
        s_cl_orphan = 0;
    }
    /* pravidlo výpadku: spojení, které hostitel nezná, padá jako po RST */
    if ( check_host && ( uc3_037_pcb_check_host ( &s_cl.pcb ) == UC3_037_PCB_EV_ERROR ) ) cloud_err ( );
}


void uc3_037_cloud_on_fact ( const st_UNICARD_NET_FACT *f ) {
    switch ( uc3_037_pcb_on_fact ( &s_cl.pcb, f ) ) {
        case UC3_037_PCB_EV_CONNECTED:
            cloud_connected ( );
            break;
        case UC3_037_PCB_EV_ERROR:
            cloud_err ( );
            break;
        case UC3_037_PCB_EV_DATA:
            cloud_recv ( f->data, f->len );
            break;
        case UC3_037_PCB_EV_PEER_CLOSED:
            cloud_peer_closed ( );
            break;
        default:
            break;
    }
}


void uc3_037_cloud_slow_tick ( uint64_t t ) {
    if ( uc3_037_pcb_slow_tick ( &s_cl.pcb, t ) == UC3_037_PCB_EV_ERROR ) cloud_err ( );
}


void uc3_037_cloud_addr_changed ( const uint8_t old_ip[4] ) {
    if ( uc3_037_pcb_addr_changed ( &s_cl.pcb, old_ip ) == UC3_037_PCB_EV_ERROR ) cloud_err ( );
}


void uc3_037_cloud_poll ( void ) {
    uint32_t now = local_time ( );
    if ( s_cl.op != OP_NONE && s_cl.st != ST_DONE && s_cl.st != ST_IDLE && ( now - s_cl.t_last ) > IDLE_TIMEOUT ) {
        finish ( UC3_037_CLOUD_ERR_TIMEOUT );
        conn_close ( );
    }
    if ( OP_CHECK == s_cl.op && ST_DONE == s_cl.st ) {
        /* kontrola doběhla */
        s_cl.health = s_cl.result ? H_FAIL : H_OK;
        s_cl.op = OP_NONE;
        s_cl.st = ST_IDLE;
    }
    if ( !available ( ) ) {
        if ( OP_CHECK == s_cl.op ) {
            conn_close ( );
            s_cl.op = OP_NONE;
            s_cl.st = ST_IDLE;
        }
        s_cl.health = H_OFF;
        return;
    }
    if ( H_OFF == s_cl.health ) {
        /* síť právě nahoře: první kontrola za chvíli */
        s_cl.health = H_WAIT;
        s_cl.t_check = now - CHECK_PERIOD + CHECK_FIRST;
    }
    if ( OP_NONE == s_cl.op && ( now - s_cl.t_check ) >= CHECK_PERIOD ) {
        s_cl.t_check = now;
        start ( OP_CHECK, "list", "/" );
    }
}


/* ------------------------------------------------------------------------
 * Stav pro snapshot
 * ------------------------------------------------------------------------ */

void uc3_037_cloud_state_save ( GByteArray *out ) {
    unicard_state_put_bytes ( out, s_cl.host, sizeof ( s_cl.host ) );
    unicard_state_put_u16 ( out, s_cl.port );
    unicard_state_put_u8 ( out, s_cl.health );
    unicard_state_put_u32 ( out, s_cl.t_check );
    unicard_state_put_u8 ( out, s_cl.op );
    unicard_state_put_u8 ( out, s_cl.st );
    unicard_state_put_u32 ( out, (uint32_t) s_cl.result );
    unicard_state_put_u8 ( out, s_cl.fres );
    uc3_037_pcb_state_save ( &s_cl.pcb, out );
    unicard_state_put_bytes ( out, s_cl.addr, 4 );
    unicard_state_put_bytes ( out, s_cl.url, sizeof ( s_cl.url ) );
    unicard_state_put_u32 ( out, s_cl.t_last );
    unicard_state_put_bytes ( out, s_cl.line, sizeof ( s_cl.line ) );
    unicard_state_put_u8 ( out, s_cl.line_len );
    unicard_state_put_u16 ( out, s_cl.http_code );
    unicard_state_put_u8 ( out, s_cl.chunked );
    unicard_state_put_u8 ( out, s_cl.body_started );
    unicard_state_put_u32 ( out, s_cl.content_len );
    unicard_state_put_u32 ( out, s_cl.body_got );
    unicard_state_put_u32 ( out, s_cl.raw_got );
    unicard_state_put_u8 ( out, s_cl.ch_st );
    unicard_state_put_u32 ( out, s_cl.ch_left );
    unicard_state_put_u8 ( out, s_cl.ch_digits );
    unicard_state_put_bytes ( out, s_cl.mzf_head, sizeof ( s_cl.mzf_head ) );
    unicard_state_put_u32 ( out, s_cl.expect_len );
    unicard_state_put_u8 ( out, s_cl.is_mzf );
    unicard_state_put_u16 ( out, s_cl.list_len );
    unicard_state_put_bytes ( out, s_list_buf, s_cl.list_len );
    unicard_state_put_u8 ( out, s_cl.list_full );
    unicard_state_put_u8 ( out, s_cl.j_depth );
    unicard_state_put_u8 ( out, s_cl.j_arr );
    unicard_state_put_u8 ( out, s_cl.j_in_str );
    unicard_state_put_u8 ( out, s_cl.j_esc );
    unicard_state_put_u8 ( out, s_cl.j_u );
    unicard_state_put_u16 ( out, s_cl.j_uval );
    unicard_state_put_bytes ( out, s_cl.j_str, sizeof ( s_cl.j_str ) );
    unicard_state_put_u8 ( out, s_cl.j_str_len );
    unicard_state_put_u8 ( out, s_cl.j_after_key );
    unicard_state_put_bytes ( out, s_cl.j_key, sizeof ( s_cl.j_key ) );
    unicard_state_put_u8 ( out, s_cl.j_num );
    unicard_state_put_u32 ( out, s_cl.j_numval );
    unicard_state_put_bytes ( out, s_cl.j_name, sizeof ( s_cl.j_name ) );
    unicard_state_put_u8 ( out, s_cl.j_name_len );
    unicard_state_put_u32 ( out, s_cl.j_size );
    unicard_state_put_u8 ( out, s_cl.j_expect_key );
}


void uc3_037_cloud_state_load ( st_UNICARD_STATE_R *r ) {
    unicard_state_get_bytes ( r, s_cl.host, sizeof ( s_cl.host ) );
    s_cl.host[sizeof ( s_cl.host ) - 1] = 0;
    s_cl.port = unicard_state_get_u16 ( r );
    s_cl.health = unicard_state_get_u8 ( r );
    s_cl.t_check = unicard_state_get_u32 ( r );
    s_cl.op = unicard_state_get_u8 ( r );
    s_cl.st = unicard_state_get_u8 ( r );
    s_cl.result = (int) unicard_state_get_u32 ( r );
    s_cl.fres = unicard_state_get_u8 ( r );
    uc3_037_pcb_state_load ( &s_cl.pcb, r );
    unicard_state_get_bytes ( r, s_cl.addr, 4 );
    unicard_state_get_bytes ( r, s_cl.url, sizeof ( s_cl.url ) );
    s_cl.url[sizeof ( s_cl.url ) - 1] = 0;
    s_cl.t_last = unicard_state_get_u32 ( r );
    unicard_state_get_bytes ( r, s_cl.line, sizeof ( s_cl.line ) );
    s_cl.line_len = unicard_state_get_u8 ( r );
    s_cl.http_code = unicard_state_get_u16 ( r );
    s_cl.chunked = unicard_state_get_u8 ( r );
    s_cl.body_started = unicard_state_get_u8 ( r );
    s_cl.content_len = unicard_state_get_u32 ( r );
    s_cl.body_got = unicard_state_get_u32 ( r );
    s_cl.raw_got = unicard_state_get_u32 ( r );
    s_cl.ch_st = unicard_state_get_u8 ( r );
    s_cl.ch_left = unicard_state_get_u32 ( r );
    s_cl.ch_digits = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, s_cl.mzf_head, sizeof ( s_cl.mzf_head ) );
    s_cl.expect_len = unicard_state_get_u32 ( r );
    s_cl.is_mzf = unicard_state_get_u8 ( r );
    s_cl.list_len = unicard_state_get_u16 ( r );
    if ( s_cl.list_len > UC3_037_CLOUD_LIST_MAX ) {
        r->err = 1;
        s_cl.list_len = 0;
    }
    unicard_state_get_bytes ( r, s_list_buf, s_cl.list_len );
    s_cl.list_full = unicard_state_get_u8 ( r );
    s_cl.j_depth = unicard_state_get_u8 ( r );
    s_cl.j_arr = unicard_state_get_u8 ( r );
    s_cl.j_in_str = unicard_state_get_u8 ( r );
    s_cl.j_esc = unicard_state_get_u8 ( r );
    s_cl.j_u = unicard_state_get_u8 ( r );
    s_cl.j_uval = unicard_state_get_u16 ( r );
    unicard_state_get_bytes ( r, s_cl.j_str, sizeof ( s_cl.j_str ) );
    s_cl.j_str_len = unicard_state_get_u8 ( r );
    s_cl.j_after_key = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, s_cl.j_key, sizeof ( s_cl.j_key ) );
    s_cl.j_key[sizeof ( s_cl.j_key ) - 1] = 0;
    s_cl.j_num = unicard_state_get_u8 ( r );
    s_cl.j_numval = unicard_state_get_u32 ( r );
    unicard_state_get_bytes ( r, s_cl.j_name, sizeof ( s_cl.j_name ) );
    s_cl.j_name_len = unicard_state_get_u8 ( r );
    s_cl.j_size = unicard_state_get_u32 ( r );
    s_cl.j_expect_key = unicard_state_get_u8 ( r );
    if ( ( s_cl.op > OP_CHECK ) || ( s_cl.st > ST_DONE ) || ( s_cl.line_len >= CL_LINE_MAX ) || ( s_cl.health > H_FAIL )
         || ( s_cl.j_str_len >= J_STR_MAX ) || ( s_cl.j_name_len >= J_STR_MAX ) || ( s_cl.ch_st > CH_CRLF )
         || ( ( s_cl.op == OP_NONE ) != ( s_cl.st == ST_IDLE ) ) ) {
        r->err = 1;
        s_cl.op = OP_NONE;
        s_cl.st = ST_IDLE;
        s_cl.line_len = 0;
        s_cl.j_str_len = 0;
        s_cl.j_name_len = 0;
    }
    /* soubor stahování drží repozitář (OPEN i COPY jdou přes g_copy_out) */
    s_out = ( s_cl.op == OP_GET ) ? uc3_037_repo_cloud_fil ( ) : NULL;
}
