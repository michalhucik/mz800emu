/*
 * File:   uc3_037_net.c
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
 * @file uc3_037_net.c
 * @brief Firmware 0.37: síť karty nad vrstvou hostitele (kontrakt v uc3_037_net.h).
 *
 * Přepis částí zdrojáku `2feaff1` (unicard-mk3b): main.c (ETH_defaults,
 * ETH_tagval, getip, INI_filecfg, INI_filecfg_radek, INI_section,
 * Eth_Link_ITHandler), stm32f4x7_eth_bsp.c (ETH_link_callback), netconf.c
 * (LwIP_Init, LwIP_Apply_Config, LwIP_Periodic_Handle,
 * LwIP_DHCP_Process_Handle), emu_DNS.c (emu_dns_servers, TIMEZONE a stav
 * NTP, tz_parse, emu_ntp_poll), emu_NET.c (nastavení relay) a z lwIP 1.4.1 netif.c (netif_set_ipaddr) a dhcp.c
 * (dhcp_start, dhcp_discover, dhcp_check, dhcp_bind, dhcp_fine_tmr,
 * dhcp_timeout, dhcp_stop). Model pcb lwIP je v uc3_037_net_pcb.c, klient
 * TCP v uc3_037_net_tcp.c, DNS v uc3_037_net_dns.c, NET v uc3_037_netgame.c,
 * cloud (emu_CLOUD.c) v uc3_037_cloud.c.
 *
 * Linka: karta čte stav PHY jednou za asi 1 s; tady se v mřížce 1 s od
 * zapnutí karty čte linka vrstvy hostitele (unicard_net_host_get_link(),
 * kabel z INI nebo ze záznamu vstupů). Zapojení zvedne rozhraní lwIP
 * a nastaví statickou adresu nebo spustí DHCP, vytažení rozhraní shodí
 * (adresa zůstane, s DHCP `dhcp_stop`). DHCP obsluhuje virtuální server
 * s nastavením z INI `[UNICARD] net_dhcp_*` (unicard_get_net_dhcp()):
 * nabídka a potvrzení přijdou hned (odchylka: žádná doba odezvy LAN),
 * adresa platí po dvou ARP kontrolách (1 s), bez serveru (`net_dhcp_ip`
 * 0.0.0.0) statická adresa z `network.cfg` po 30 s. Pronájem se neobnovuje.
 *
 * Fakty vrstvy hostitele (spojení, dotazy) přijímá uc3_037_net_sink().
 *
 * NTP (emu_DNS.c emu_ntp_poll, rozhodnutí O5 a E7b6-1 plánu E7b): stavy,
 * pokusy a časy karty věrně, jméno `NTP_SERVER` přes tabulku DNS karty
 * (fakt vrstvy hostitele, v záznamu vstupů). Dotaz UDP se neposílá: ve
 * stavu SENT po NTP_REPLY_MS "odpověď" s časem UTC hostitele
 * (unicard_read_rtc_utc(), při záznamu a přehrání ze základu v manifestu),
 * z něj místní čas podle `TIMEZONE` karty (tz_offset) jako na kartě.
 * Odchylky: server nemusí NTP vůbec umět, doba odpovědi je pevná
 * [neověřeno: 50 ms zvolené, neměřené], přesnost na sekundy.
 *
 * Vlákna: jen emulátorové vlákno.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "unicard/unicard.h"
#include "gdg/gdg.h"
#include "gdg/gdgclk.h"
#include "uc3_037_net.h"
#include "uc3_037_net_int.h"
#include "uc3_037_repo.h"


/* ------------------------------------------------------------------------
 * Stav (main.c, emu_DNS.c, emu_TCP.c, emu_NET.c, emu_CLOUD.c)
 * ------------------------------------------------------------------------ */

st_UC3_037_NET g_uc3_037_net;

/** @brief Krátké jméno stavu sítě v tomto souboru. */
#define s_net g_uc3_037_net

/** @brief Stav NTP: vypnuto (bez TIMEZONE). */
#define NTP_OFF     0
/** @brief Stav NTP: chybné pásmo. */
#define NTP_BADTZ   1
/** @brief Stav NTP: čeká na síť nebo na další pokus. */
#define NTP_WAIT    2
/** @brief Stav NTP: čeká na odpověď DNS na jméno serveru. */
#define NTP_DNS     3
/** @brief Stav NTP: dotaz odeslán, čeká na odpověď serveru. */
#define NTP_SENT    4
/** @brief Stav NTP: hodiny karty nastavené z odpovědi. */
#define NTP_SET     5
/** @brief Stav NTP: hodiny karty už nastavené, NTP je nechá (emu_DNS.c NTP_KEPT). */
#define NTP_KEPT    6

/** @brief Výchozí server NTP (emu_ntp_defaults, prázdný NTP_SERVER). */
#define NTP_DEFAULT_SERVER  "pool.ntp.org"
/** @brief Bez odpovědi (DNS nebo serveru) zpět do WAIT po ms (emu_ntp_poll). */
#define NTP_TIMEOUT_MS      10000
/** @brief Další pokus po ms od posledního (pokusů < 4). */
#define NTP_RETRY_MS        5000
/** @brief Další pokus po ms od posledního (od 4. pokusu). */
#define NTP_RETRY_SLOW_MS   60000
/** @brief Pevná doba "odpovědi" serveru NTP v ms (O5; [neověřeno]: zvolené, neměřené). */
#define NTP_REPLY_MS        50

/** @brief Počet pokusů DHCP, po kterých karta vezme statickou adresu (`MAX_DHCP_TRIES`, netconf.h). */
#define MAX_DHCP_TRIES  4

/** @brief Modul je zaregistrovaný jako příjemce faktů vrstvy hostitele. */
static int s_sink_on = 0;
/** @brief Po načtení stavu ověřit čísla spojení a dotazů u vrstvy hostitele (při příštím uc3_037_net_sync()). */
static int s_verify = 0;
/** @brief Probíhá uc3_037_net_sync() (ochrana proti vnoření). */
static int s_in_sync = 0;

/* ------------------------------------------------------------------------
 * network.cfg (main.c)
 * ------------------------------------------------------------------------ */

/** @brief main.c is_alphanum (char se znaménkem: bajty nad 7Fh nejsou). @param c Znak. @return 1 ano. */
static int is_alphanum ( char c ) {
    return ( ( c >= 'A' ) && ( c <= 'Z' ) ) || ( ( c >= 'a' ) && ( c <= 'z' ) ) || ( ( c >= '0' ) && ( c <= '9' ) ) || ( c == '_' );
}

/** @brief main.c is_comment. @param c Znak. @return 1 ano. */
static int is_comment ( char c ) {
    return ( c == '#' ) || ( c == ';' );
}

/** @brief main.c is_hex: 100h + hodnota, 0 = není číslice. @param c Znak. @return Hodnota. */
static int is_hex ( char c ) {
    if ( ( c >= 'A' ) && ( c <= 'F' ) ) return 0x100 + 10 + c - 'A';
    if ( ( c >= 'a' ) && ( c <= 'f' ) ) return 0x100 + 10 + c - 'a';
    if ( ( c >= '0' ) && ( c <= '9' ) ) return 0x100 + c - '0';
    return 0;
}

/**
 * @brief main.c getip: "a.b.c.d" na 4 bajty.
 * @param s Text.
 * @param[out] b 4 bajty.
 * @return 1 = platná adresa, 0 = 0FFFFFFFFh (neplatná).
 */
static int getip ( const char *s, uint8_t b[4] ) {
    int i, cifer;
    for ( i = 0; i < 4; i++ ) {
        cifer = 0;
        b[i] = 0;
        while ( *s ) {
            if ( ( *s >= '0' ) && ( *s <= '9' ) ) {
                int x;
                if ( cifer == 3 ) break;
                x = b[i] * 10 + ( *s ) - '0';
                if ( x > 255 ) return 0;
                b[i] = (uint8_t) x;
                cifer++;
            }
            if ( *s == '.' ) {
                s++;
                break;
            }
            s++;
        }
        if ( !cifer ) break;
    }
    return ( i == 4 );
}

/* --- TZ (emu_DNS.c: řetězec POSIX TZ z TIMEZONE a převod UTC na místní čas) --- */

/** @brief Pravidlo přechodu letního času (emu_DNS.c tz_rule_t). */
typedef struct st_TZ_RULE {
    char type;          /**< 'M' (Mm.w.d), 'J' (Jn), 'N' (n). */
    uint8_t m;          /**< Mm.w.d: měsíc. */
    uint8_t w;          /**< Mm.w.d: týden 1 až 5 (5 = poslední). */
    uint8_t d;          /**< Mm.w.d: den, 0 = neděle. */
    uint16_t n;         /**< Jn (1 až 365 bez 29. 2.), n (0 až 365). */
    int32_t t;          /**< Čas přechodu v s (místní čas platný před přechodem), výchozí 02:00. */
} st_TZ_RULE;

/** @brief Pásmo (emu_DNS.c tz_t). */
typedef struct st_TZ {
    int32_t std;        /**< Místní standardní čas = UTC + std (s). */
    int32_t dst;        /**< Místní letní čas = UTC + dst (s). */
    uint8_t has_dst;    /**< 1 = pásmo má letní čas. */
    st_TZ_RULE r[2];    /**< Začátek a konec letního času. */
} st_TZ;

/** @brief emu_DNS.c tz_name. @param p Text. @return Za jménem, NULL = chyba. */
static const char* tz_name ( const char *p ) {
    const char *q = p;
    if ( '<' == *p ) {
        while ( *p && ( '>' != *p ) ) p++;
        return *p ? p + 1 : 0;
    }
    while ( ( ( *p >= 'A' ) && ( *p <= 'Z' ) ) || ( ( *p >= 'a' ) && ( *p <= 'z' ) ) ) p++;
    return ( ( p - q ) >= 3 ) ? p : 0;
}

/** @brief emu_DNS.c tz_uint. @param p Text. @param v Hodnota. @return Za číslem, NULL = chyba. */
static const char* tz_uint ( const char *p, int32_t *v ) {
    if ( ( *p < '0' ) || ( *p > '9' ) ) return 0;
    *v = 0;
    while ( ( *p >= '0' ) && ( *p <= '9' ) && ( *v < 100000 ) ) *v = *v * 10 + ( *p++ - '0' );
    return p;
}

/** @brief emu_DNS.c tz_time. @param p Text. @param sec Sekundy. @return Za časem, NULL = chyba. */
static const char* tz_time ( const char *p, int32_t *sec ) {
    int neg = 0;
    int32_t h, m = 0, s = 0;
    if ( ( '+' == *p ) || ( '-' == *p ) ) neg = ( '-' == *p++ );
    p = tz_uint ( p, &h );
    if ( !p || ( h > 167 ) ) return 0;
    if ( ':' == *p ) {
        p = tz_uint ( p + 1, &m );
        if ( !p || ( m > 59 ) ) return 0;
        if ( ':' == *p ) {
            p = tz_uint ( p + 1, &s );
            if ( !p || ( s > 59 ) ) return 0;
        }
    }
    *sec = h * 3600 + m * 60 + s;
    if ( neg ) *sec = -*sec;
    return p;
}

/**
 * @brief emu_DNS.c tz_rule: pravidlo přechodu (Mm.w.d, Jn, n, volitelně /čas).
 * @param p Text.
 * @param[out] r Pravidlo.
 * @return Za pravidlem, NULL = chyba.
 */
static const char* tz_rule ( const char *p, st_TZ_RULE *r ) {
    int32_t a, b, c;
    if ( 'M' == *p ) {
        p = tz_uint ( p + 1, &a );
        if ( !p || ( '.' != *p ) ) return 0;
        p = tz_uint ( p + 1, &b );
        if ( !p || ( '.' != *p ) ) return 0;
        p = tz_uint ( p + 1, &c );
        if ( !p || ( a < 1 ) || ( a > 12 ) || ( b < 1 ) || ( b > 5 ) || ( c > 6 ) ) return 0;
        r->type = 'M';
        r->m = (uint8_t) a;
        r->w = (uint8_t) b;
        r->d = (uint8_t) c;
    } else if ( 'J' == *p ) {
        p = tz_uint ( p + 1, &a );
        if ( !p || ( a < 1 ) || ( a > 365 ) ) return 0;
        r->type = 'J';
        r->n = (uint16_t) a;
    } else {
        p = tz_uint ( p, &a );
        if ( !p || ( a > 365 ) ) return 0;
        r->type = 'N';
        r->n = (uint16_t) a;
    }
    r->t = 7200;
    if ( '/' == *p ) p = tz_time ( p + 1, &r->t );
    return p;
}

/** @brief emu_DNS.c tz_rule_m: výchozí pravidlo Mm.w.0/2. @param r Pravidlo. @param m Měsíc. @param w Týden. */
static void tz_rule_m ( st_TZ_RULE *r, uint8_t m, uint8_t w ) {
    r->type = 'M';
    r->m = m;
    r->w = w;
    r->d = 0;
    r->t = 7200;
}

/**
 * @brief emu_DNS.c tz_parse: řetězec POSIX TZ.
 *
 * Formát: jméno posun [jméno [posun] [,začátek[/čas],konec[/čas]]]; letní
 * čas bez pravidel M3.2.0,M11.1.0 (jako glibc).
 * @param s Řetězec.
 * @param[out] tz Pásmo (při chybě částečně vyplněné, jako na kartě).
 * @return 0 platný, -1 chybný.
 */
static int tz_parse ( const char *s, st_TZ *tz ) {
    const char *p = tz_name ( s );
    int32_t o;
    if ( !p ) return -1;
    p = tz_time ( p, &o );
    if ( !p ) return -1;
    tz->std = -o;
    tz->dst = tz->std;
    tz->has_dst = 0;
    if ( 0 == *p ) return 0;
    p = tz_name ( p );
    if ( !p ) return -1;
    tz->has_dst = 1;
    tz->dst = tz->std + 3600;
    if ( *p && ( ',' != *p ) ) {
        p = tz_time ( p, &o );
        if ( !p ) return -1;
        tz->dst = -o;
    }
    if ( 0 == *p ) {
        tz_rule_m ( &tz->r[0], 3, 2 );
        tz_rule_m ( &tz->r[1], 11, 1 );
        return 0;
    }
    if ( ',' != *p++ ) return -1;
    p = tz_rule ( p, &tz->r[0] );
    if ( !p || ( ',' != *p++ ) ) return -1;
    p = tz_rule ( p, &tz->r[1] );
    if ( !p || *p ) return -1;
    return 0;
}

/** @brief emu_DNS.c tz_days: dny od 1. 1. 1970. @param y Rok. @param m Měsíc 1 až 12. @param d Den. @return Dny. */
static int32_t tz_days ( int32_t y, uint32_t m, uint32_t d ) {
    int32_t era;
    uint32_t yoe, doy, doe;
    if ( m <= 2 ) y--;
    era = ( ( y >= 0 ) ? y : y - 399 ) / 400;
    yoe = (uint32_t) ( y - era * 400 );
    doy = ( 153 * ( ( m > 2 ) ? m - 3 : m + 9 ) + 2 ) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int32_t) doe - 719468;
}

/**
 * @brief emu_DNS.c tz_civil: datum ze dnů od 1. 1. 1970.
 * @param z Dny. @param[out] y Rok. @param[out] m Měsíc 1 až 12. @param[out] d Den.
 */
static void tz_civil ( int32_t z, int32_t *y, uint32_t *m, uint32_t *d ) {
    int32_t era;
    uint32_t doe, yoe, doy, mp;
    z += 719468;
    era = ( ( z >= 0 ) ? z : z - 146096 ) / 146097;
    doe = (uint32_t) ( z - era * 146097 );
    yoe = ( doe - doe / 1460 + doe / 36524 - doe / 146096 ) / 365;
    doy = doe - ( 365 * yoe + yoe / 4 - yoe / 100 );
    mp = ( 5 * doy + 2 ) / 153;
    *d = doy - ( 153 * mp + 2 ) / 5 + 1;
    *m = ( mp < 10 ) ? mp + 3 : mp - 9;
    *y = (int32_t) yoe + era * 400 + ( ( *m <= 2 ) ? 1 : 0 );
}

/** @brief emu_DNS.c tz_leap. @param y Rok. @return 1 přestupný. */
static int tz_leap ( int32_t y ) {
    return ( ( 0 == ( y % 4 ) ) && ( 0 != ( y % 100 ) ) ) || ( 0 == ( y % 400 ) );
}

/** @brief emu_DNS.c tz_rule_day: den přechodu v roce. @param r Pravidlo. @param y Rok. @return Dny od 1. 1. 1970. */
static int32_t tz_rule_day ( const st_TZ_RULE *r, int32_t y ) {
    static const uint8_t dim[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int32_t first, day, last;
    first = tz_days ( y, 1, 1 );
    if ( 'J' == r->type ) return first + r->n - 1 + ( ( ( r->n >= 60 ) && tz_leap ( y ) ) ? 1 : 0 );
    if ( 'N' == r->type ) return first + r->n;
    first = tz_days ( y, r->m, 1 );
    day = 1 + ( (int32_t) r->d - ( ( first + 4 ) % 7 ) + 7 ) % 7 + ( (int32_t) r->w - 1 ) * 7;
    last = dim[r->m - 1] + ( ( ( 2 == r->m ) && tz_leap ( y ) ) ? 1 : 0 );
    while ( day > last ) day -= 7;
    return first + day - 1;
}

/**
 * @brief emu_DNS.c tz_offset: posun místního času proti UTC v okamžiku `t`.
 * @param tz Pásmo. @param t Sekundy od 1. 1. 1970 UTC.
 * @return Posun v s.
 */
static int32_t tz_offset ( const st_TZ *tz, long long t ) {
    int32_t y;
    uint32_t m, d;
    long long s, e;
    if ( !tz->has_dst ) return tz->std;
    tz_civil ( (int32_t) ( ( t + tz->std ) / 86400 ), &y, &m, &d );
    s = (long long) tz_rule_day ( &tz->r[0], y ) * 86400 + tz->r[0].t - tz->std;
    e = (long long) tz_rule_day ( &tz->r[1], y ) * 86400 + tz->r[1].t - tz->dst;
    if ( s < e ) return ( ( t >= s ) && ( t < e ) ) ? tz->dst : tz->std;
    return ( ( t >= s ) || ( t < e ) ) ? tz->dst : tz->std;   /* jižní polokoule */
}

/**
 * @brief emu_DNS.c ntp_copy: hodnota bez mezer na začátku a na konci, nejvýš `size` - 1 znaků.
 *
 * Mezera je jako na kartě každý `char` <= ' ' (char se znaménkem: i bajty nad 7Fh).
 * @param dst Cíl. @param val Hodnota. @param size Velikost cíle.
 */
static void ntp_copy ( char *dst, const char *val, unsigned size ) {
    unsigned n = 0;
    while ( *val && ( (signed char) *val <= ' ' ) ) val++;
    while ( val[n] && ( n < size - 1 ) ) n++;
    while ( n && ( (signed char) val[n - 1] <= ' ' ) ) n--;
    memcpy ( dst, val, n );
    dst[n] = 0;
}

/**
 * @brief emu_DNS.c emu_ntp_tz: klíč TIMEZONE.
 *
 * Karta drží rozebrané pásmo; model drží text (s_net.ntp_tz) a rozebere
 * ho při nastavení hodin znovu (týž výsledek, tz_parse je čistá funkce).
 * @param val Hodnota klíče.
 */
static void ntp_tz ( const char *val ) {
    st_TZ tz;
    ntp_copy ( s_net.ntp_tz, val, sizeof ( s_net.ntp_tz ) );
    if ( 0 == s_net.ntp_tz[0] ) s_net.ntp_cfg = 0;
    else s_net.ntp_cfg = tz_parse ( s_net.ntp_tz, &tz ) ? 2 : 1;
}

/** @brief emu_DNS.c emu_ntp_server: klíč NTP_SERVER (prázdný = pool.ntp.org). @param val Hodnota klíče. */
static void ntp_server ( const char *val ) {
    ntp_copy ( s_net.ntp_server, val, sizeof ( s_net.ntp_server ) );
    if ( 0 == s_net.ntp_server[0] ) strcpy ( s_net.ntp_server, NTP_DEFAULT_SERVER );
}

/**
 * @brief emu_NET.c emuNET_set_relay_host: jméno nebo IP, volitelně `ws://` a `:port` (cesta se nepoužívá).
 * @param val Hodnota klíče NETRELAY.
 */
static void relay_host ( const char *val ) {
    unsigned n = 0;
    while ( *val && ( (unsigned char) *val <= ' ' ) ) val++;
    if ( !strncmp ( val, "ws://", 5 ) ) val += 5;
    while ( (unsigned char) val[n] > ' ' && !strchr ( ":/;#", val[n] ) && ( n < sizeof ( s_net.relay_host ) - 1 ) ) n++;
    if ( !n ) {
        strcpy ( s_net.relay_host, "api.mzpico.com" );
        return;
    }
    memcpy ( s_net.relay_host, val, n );
    s_net.relay_host[n] = 0;
    if ( val[n] == ':' ) s_net.relay_port = (uint16_t) atoi ( &val[n + 1] );
}

/**
 * @brief main.c ETH_tagval: klíč sekce NETWORK (porovnání strstr, pořadí větví rozhoduje).
 *
 * Klíče FTP_NAME a FTP_PASSWORD (server FTP karty) se přijmou bez účinku.
 * @param tag Klíč (velká písmena; přepíše se jako na kartě u HWADDR).
 * @param val Hodnota.
 */
static void eth_tagval ( char *tag, const char *val ) {
    uint8_t ip[4];
    if ( strstr ( tag, "HWADDR" ) ) {
        int i = 0;
        const char *s = val;
        while ( *s ) {
            while ( ( *s ) && ( is_hex ( *s ) == 0 ) ) s++;
            if ( *s == 0 ) return;
            tag[i++] = *s++;
            if ( i == 12 ) break;
        }
        /* Pozn.: firmware píše číslice do bufferu klíče a pak bere 12 znaků,
         * i když jich nashromáždil méně (zbytek je původní text klíče). */
        for ( i = 0; i < 12; i += 2 ) {
            s_net.mac[i >> 1] = (uint8_t) ( ( ( is_hex ( tag[i] ) & 15 ) << 4 ) | ( is_hex ( tag[i + 1] ) & 15 ) );
        }
    } else if ( strstr ( tag, "IPADDR" ) ) {
        if ( getip ( val, ip ) ) memcpy ( s_net.ip, ip, 4 );
    } else if ( strstr ( tag, "NETMASK" ) ) {
        if ( getip ( val, ip ) ) memcpy ( s_net.mask, ip, 4 );
    } else if ( strstr ( tag, "GATEWAY" ) ) {
        if ( getip ( val, ip ) ) memcpy ( s_net.gw, ip, 4 );
    } else if ( strstr ( tag, "DNSADDR2" ) ) {
        if ( getip ( val, ip ) ) memcpy ( &s_net.dns[4], ip, 4 );
    } else if ( strstr ( tag, "DNSADDR" ) ) {
        if ( getip ( val, ip ) ) memcpy ( s_net.dns, ip, 4 );
    } else if ( strstr ( tag, "TCPADDR" ) ) {
        if ( getip ( val, ip ) ) uc3_037_tcp_set_cfg ( ip, -1 );
    } else if ( strstr ( tag, "TCPPORT" ) ) {
        uc3_037_tcp_set_cfg ( NULL, (uint16_t) atoi ( val ) );
    } else if ( strstr ( tag, "NETRELAYADDR" ) ) {
        if ( getip ( val, ip ) ) {
            memcpy ( s_net.relay_addr, ip, 4 );
            if ( ip[0] | ip[1] | ip[2] | ip[3] ) s_net.relay_tcp = 1;
        }
    } else if ( strstr ( tag, "NETRELAYPORT" ) ) {
        s_net.relay_port = (uint16_t) atoi ( val );
    } else if ( strstr ( tag, "NETRELAY" ) ) {
        relay_host ( val );
    } else if ( strstr ( tag, "CLOUDHOST" ) ) {
        uc3_037_cloud_set_host ( val );     /* server svazku cloud: (výchozí api.mzpico.com) */
    } else if ( strstr ( tag, "DHCP" ) ) {
        s_net.dhcp = ( atoi ( val ) == 1 ) ? 1 : 0;
    } else if ( strstr ( tag, "FTP_NAME" ) || strstr ( tag, "FTP_PASSWORD" ) ) {
        /* FTP server karty: program na MZ ho nevidí */
    } else if ( strstr ( tag, "TIMEZONE" ) ) {
        ntp_tz ( val );
    } else if ( strstr ( tag, "NTP_SERVER" ) ) {
        ntp_server ( val );
    }
}

/** @brief Sekce INI (main.c INI_SECTION_*). */
enum { INI_SECTION_MZ = 1, INI_SECTION_NONE = 2, INI_SECTION_NET = 3 };

/**
 * @brief main.c INI_filecfg_radek: řádek INI (mění řádek na místě).
 *
 * Sekce MZ (`[MZ]`, `[MZ800]`) nastavuje hardware karty (VGA, border...),
 * který program na MZ nevidí: v síťovém modelu bez účinku.
 * @param s Řádek (ukončený nulou).
 * @param section Aktuální sekce.
 */
static void ini_line ( char *s, char *section ) {
    char *tag, *tagk, *val;
    while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
    if ( *s == '[' ) {
        s++;
        while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
        tag = s;
        if ( is_alphanum ( *s ) ) {
            while ( is_alphanum ( *s ) ) {
                *s = (char) toupper ( (unsigned char) *s );
                s++;
            }
            if ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) *s++ = 0;
            while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
            if ( *s == ']' ) {
                *s = 0;
                if ( *tag ) {
                    if ( !strcmp ( tag, "MZ" ) || !strcmp ( tag, "MZ800" ) ) *section = INI_SECTION_MZ;
                    else if ( !strcmp ( tag, "NETWORK" ) ) *section = INI_SECTION_NET;
                    else *section = INI_SECTION_NONE;
                } else {
                    *section = INI_SECTION_NONE;
                }
                return;
            }
        }
        *section = INI_SECTION_NONE;
        return;
    }
    tag = s;
    if ( is_comment ( *s ) ) return;
    while ( is_alphanum ( *s ) ) {
        *s = (char) toupper ( (unsigned char) *s );
        s++;
    }
    tagk = s;
    while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
    if ( ( *s == 0 ) || ( is_comment ( *s ) ) ) return;
    if ( *s != '=' ) return;
    *tagk = 0;
    s++;
    while ( ( *s ) && ( (unsigned char) *s <= ' ' ) ) s++;
    val = s;
    while ( ( *s ) && ( !is_comment ( *s ) ) ) s++;
    *s = 0;
    if ( *section == INI_SECTION_NET ) eth_tagval ( tag, val );
}

/**
 * @brief main.c INI_filecfg: `/unicard/network.cfg` po bajtech, řádky do 255 znaků.
 * @param vol Svazek SD.
 */
static void eth_filecfg ( st_UNICARD_FF *vol ) {
    char section = INI_SECTION_NET;
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    char line[256];
    int i = 0;
    uint32_t j;
    if ( FR_OK != unicard_ff_open ( vol, &f, "/unicard/network.cfg", FA_READ ) ) return;
    if ( FR_OK == unicard_ff_read ( &f, &line[i], 1, &j ) ) {
        while ( j == 1 ) {
            if ( ( line[i] == 0x0D ) || ( line[i] == 0x0A ) ) {
                line[i] = 0;
                ini_line ( line, &section );
                i = -1;
            }
            if ( i < 255 ) i++;
            if ( FR_OK != unicard_ff_read ( &f, &line[i], 1, &j ) ) break;
        }
        if ( i > 0 ) {
            line[i] = 0;
            ini_line ( line, &section );
        }
    }
    unicard_ff_close ( &f );
}

/** @brief main.c ETH_defaults (+ emu_ntp_defaults, emuNET_defaults). */
static void eth_defaults ( void ) {
    static const uint8_t ip[4] = { 192, 168, 1, 10 }, mask[4] = { 255, 255, 255, 0 }, gw[4] = { 192, 168, 1, 20 };
    memcpy ( s_net.ip, ip, 4 );
    memcpy ( s_net.mask, mask, 4 );
    memcpy ( s_net.gw, gw, 4 );
    memset ( s_net.dns, 0, sizeof ( s_net.dns ) );
    s_net.dhcp = 0;
    s_net.ntp_cfg = 0;
    s_net.ntp_tz[0] = 0;
    strcpy ( s_net.ntp_server, NTP_DEFAULT_SERVER );
    s_net.relay_tcp = 0;
    memset ( s_net.relay_addr, 0, 4 );
    strcpy ( s_net.relay_host, "api.mzpico.com" );
    s_net.relay_port = 0;
    uc3_037_cloud_defaults ( );
}

/** @brief emu_DNS.c emu_dns_servers: servery DNS do slotů 0 a 1. */
static void dns_servers_apply ( void ) {
    const uint8_t *d = s_net.dns;
    if ( d[0] || d[1] || d[2] || d[3] ) {
        memcpy ( s_net.dns_servers[0], d, 4 );
        if ( d[4] || d[5] || d[6] || d[7] ) memcpy ( s_net.dns_servers[1], &d[4], 4 );
    } else if ( d[4] || d[5] || d[6] || d[7] ) {
        memcpy ( s_net.dns_servers[0], &d[4], 4 );
    } else {
        memcpy ( s_net.dns_servers[0], s_net.gw, 4 );
    }
}

/** @brief emu_DNS.c emu_ntp_restart: pokusy od nuly, platné pásmo čeká na síť (emu_ntp_poll). */
static void ntp_restart ( void ) {
    s_net.ntp_tries = 0;
    if ( 1 != s_net.ntp_cfg ) s_net.ntp_state = s_net.ntp_cfg ? NTP_BADTZ : NTP_OFF;
    else s_net.ntp_state = NTP_WAIT;
}


uint64_t uc3_037_net_now_ms ( void ) {
    return ( (uint64_t) gdg_get_total_ticks ( ) * 1000ULL ) / (uint64_t) GDGCLK_BASE;
}


/**
 * @brief lwIP netif_set_addr: nová adresa, maska a brána rozhraní.
 *
 * Změna adresy (netif_set_ipaddr) zruší spojení TCP i spojení s relay NET
 * vázaná na starou adresu (tcp_abort; TCP stav 3, NET jako ztráta spojení).
 * @param ip Adresa.
 * @param mask Maska.
 * @param gw Brána.
 */
static void netif_set_addr ( const uint8_t ip[4], const uint8_t mask[4], const uint8_t gw[4] ) {
    if ( memcmp ( s_net.netif_ip, ip, 4 ) ) {
        uint8_t old[4];
        memcpy ( old, s_net.netif_ip, 4 );
        memcpy ( s_net.netif_ip, ip, 4 );
        uc3_037_tcp_addr_changed ( old );
        uc3_037_netgame_addr_changed ( old );
        uc3_037_cloud_addr_changed ( old );
    }
    memcpy ( s_net.netif_mask, mask, 4 );
    memcpy ( s_net.netif_gw, gw, 4 );
}


/** @brief netif_set_addr s adresou 0.0.0.0 (DHCP čeká na adresu). */
static void netif_set_zero ( void ) {
    static const uint8_t z[4] = { 0, 0, 0, 0 };
    netif_set_addr ( z, z, z );
}


/** @brief netif_set_addr se statickou adresou z `network.cfg` (IP_ADDR, NETMASK_ADDR, GW_ADDR). */
static void netif_set_static ( void ) {
    netif_set_addr ( s_net.ip, s_net.mask, s_net.gw );
}


/** @brief Adresa rozhraní lwIP při startu (LwIP_Init): DHCP = 0.0.0.0, jinak statická; bez rušení spojení. */
static void netif_set_from_cfg ( void ) {
    if ( s_net.dhcp ) {
        memset ( s_net.netif_ip, 0, 4 );
        memset ( s_net.netif_mask, 0, 4 );
        memset ( s_net.netif_gw, 0, 4 );
    } else {
        memcpy ( s_net.netif_ip, s_net.ip, 4 );
        memcpy ( s_net.netif_mask, s_net.mask, 4 );
        memcpy ( s_net.netif_gw, s_net.gw, 4 );
    }
}


/* ------------------------------------------------------------------------
 * DHCP (lwIP dhcp.c, netconf.c) s virtuálním serverem
 * ------------------------------------------------------------------------ */

/**
 * @brief dhcp_set_state: nový stav klienta vynuluje pokusy i časovač.
 * @param st Stav (UC3_037_DHCPL_*).
 */
static void dhcp_set_state ( uint8_t st ) {
    if ( st != s_net.dhcp_lw ) {
        s_net.dhcp_lw = st;
        s_net.dhcp_tries = 0;
        s_net.dhcp_req_timeout = 0;
    }
}


/** @brief dhcp_stop: klient vypnutý (adresu rozhraní nemění). */
static void dhcp_stop ( void ) {
    dhcp_set_state ( UC3_037_DHCPL_OFF );
}


/** @brief dhcp_check: ARP kontrola nabídnuté adresy, časovač 500 ms. */
static void dhcp_check ( void ) {
    dhcp_set_state ( UC3_037_DHCPL_CHECKING );
    s_net.dhcp_tries++;
    s_net.dhcp_req_timeout = 1;
}


/**
 * @brief dhcp_discover (+ odpověď virtuálního serveru).
 *
 * Časovač pokusu (1 << tries) s. Virtuální server (net_dhcp_ip != 0)
 * nabídku i potvrzení pošle hned: dhcp_select, dhcp_handle_ack (servery DNS
 * do slotů 0 a 1 v pořadí z nabídky) a dhcp_check.
 */
static void dhcp_discover ( void ) {
    dhcp_set_state ( UC3_037_DHCPL_SELECTING );
    s_net.dhcp_tries++;
    unsigned ms = ( s_net.dhcp_tries < 6 ? ( 1u << s_net.dhcp_tries ) : 60u ) * 1000u;
    s_net.dhcp_req_timeout = (uint16_t) ( ( ms + UC3_037_DHCP_FINE_MS - 1 ) / UC3_037_DHCP_FINE_MS );

    st_UNICARD_NET_DHCP d;
    unicard_get_net_dhcp ( &d );
    if ( !d.ip ) return;    /* v síti není server: nabídka nepřijde */
    uc3_037_ip_from_host ( d.ip, s_net.offer_ip );
    uc3_037_ip_from_host ( d.netmask, s_net.offer_mask );
    uc3_037_ip_from_host ( d.gateway, s_net.offer_gw );
    /* dhcp_handle_ack: volba DNS se seznamem serverů (prázdný = bez volby) */
    if ( d.dns2 ) {
        uc3_037_ip_from_host ( d.dns, s_net.dns_servers[0] );
        uc3_037_ip_from_host ( d.dns2, s_net.dns_servers[1] );
    } else if ( d.dns ) {
        uc3_037_ip_from_host ( d.dns, s_net.dns_servers[0] );
    }
    dhcp_check ( );
}


/** @brief dhcp_bind: adresa z nabídky; brána 0 = první adresa sítě. */
static void dhcp_bind ( void ) {
    uint8_t gw[4];
    if ( uc3_037_ip_is_zero ( s_net.offer_gw ) ) {
        for ( int i = 0; i < 4; i++ ) gw[i] = (uint8_t) ( s_net.offer_ip[i] & s_net.offer_mask[i] );
        gw[3] |= 1;
    } else {
        memcpy ( gw, s_net.offer_gw, 4 );
    }
    netif_set_addr ( s_net.offer_ip, s_net.offer_mask, gw );
    dhcp_set_state ( UC3_037_DHCPL_BOUND );
}


/** @brief dhcp_timeout: vypršel časovač pokusu (znovu DISCOVER, druhá ARP kontrola, vazba). */
static void dhcp_timeout ( void ) {
    if ( s_net.dhcp_lw == UC3_037_DHCPL_SELECTING ) {
        dhcp_discover ( );
    } else if ( s_net.dhcp_lw == UC3_037_DHCPL_CHECKING ) {
        if ( s_net.dhcp_tries <= 1 ) {
            dhcp_check ( );
        } else {
            dhcp_bind ( );
        }
    }
}


/** @brief Jemný tik DHCP (LwIP_Periodic_Handle: dhcp_fine_tmr, pak LwIP_DHCP_Process_Handle). */
static void dhcp_fine_tick ( void ) {
    if ( !s_net.dhcp ) return;
    /* dhcp_fine_tmr */
    if ( s_net.dhcp_req_timeout > 1 ) {
        s_net.dhcp_req_timeout--;
    } else if ( s_net.dhcp_req_timeout == 1 ) {
        s_net.dhcp_req_timeout = 0;
        dhcp_timeout ( );
    }
    /* LwIP_DHCP_Process_Handle */
    switch ( s_net.dhcp_state ) {
        case UC3_037_DHCPS_START:
            s_net.dhcp_state = UC3_037_DHCPS_WAIT;
            /* dhcp_start: čistá struktura klienta, DISCOVER */
            s_net.dhcp_lw = UC3_037_DHCPL_OFF;
            s_net.dhcp_tries = 0;
            s_net.dhcp_req_timeout = 0;
            dhcp_discover ( );
            break;
        case UC3_037_DHCPS_WAIT:
            if ( !uc3_037_ip_is_zero ( s_net.netif_ip ) ) {
                s_net.dhcp_state = UC3_037_DHCPS_ASSIGNED;
            } else if ( s_net.dhcp_tries > MAX_DHCP_TRIES ) {
                s_net.dhcp_state = UC3_037_DHCPS_TIMEOUT;
                dhcp_stop ( );
                netif_set_static ( );
            }
            break;
        default:
            break;
    }
}


/* ------------------------------------------------------------------------
 * Linka (main.c Eth_Link_ITHandler, eth_bsp.c ETH_link_callback)
 * ------------------------------------------------------------------------ */

/** @brief Kontrola linky: změna podle vrstvy hostitele (zapojení / vytažení kabelu). */
static void link_check ( void ) {
    int l = unicard_net_host_get_link ( ) ? 1 : 0;
    if ( l == s_net.link ) return;
    s_net.link = (uint8_t) l;
    if ( l ) {
        /* ETH_link_callback: adresa (DHCP od nuly), netif_set_up */
        if ( s_net.dhcp ) {
            s_net.dhcp_state = UC3_037_DHCPS_START;
            netif_set_zero ( );
        } else {
            netif_set_static ( );
        }
    } else {
        /* ETH_Stop, dhcp_stop, netif_set_down; adresa zůstává */
        if ( s_net.dhcp ) {
            s_net.dhcp_state = UC3_037_DHCPS_LINK_DOWN;
            dhcp_stop ( );
        }
    }
}


/** @brief Síť nahoře pro NTP (emu_DNS.c ntp_net_up). @return 1 ano. */
static int ntp_net_up ( void ) {
    if ( !s_net.link || uc3_037_ip_is_zero ( s_net.netif_ip ) ) return 0;
    if ( s_net.dhcp && ( s_net.dhcp_state != UC3_037_DHCPS_ASSIGNED ) && ( s_net.dhcp_state != UC3_037_DHCPS_TIMEOUT ) ) return 0;
    return 1;
}


/**
 * @brief emu_DNS.c ntp_send: pokus, stav SENT, čas pokusu (dotaz UDP se v modelu neposílá).
 * @param now Čas v ms.
 */
static void ntp_send ( uint64_t now ) {
    s_net.ntp_tries++;
    s_net.ntp_t0 = now;
    s_net.ntp_state = NTP_SENT;
    s_net.ntp_answered = 0;
}


/**
 * @brief emu_DNS.c ntp_recv a ntp_set_rtc: "odpověď" serveru s časem UTC hostitele.
 *
 * Karta: čas ze serveru (UTC) + posun podle `TIMEZONE` v témže okamžiku,
 * mimo roky 2025 až 2099 odpověď zahodí (čeká na další, po 10 s nový
 * pokus); jinak nastaví RTC a stav SET.
 */
static void ntp_reply ( void ) {
    st_TZ tz;
    if ( tz_parse ( s_net.ntp_tz, &tz ) ) return;   /* nenastane: ntp_cfg 1 = platné pásmo */
    long long t = (long long) (uint32_t) unicard_read_rtc_utc ( );   /* s od 1970 (do roku 2106), jako (uint32_t) (ntp_s - 2208988800) */
    t += tz_offset ( &tz, t );
    int32_t days = (int32_t) ( t / 86400 );
    int32_t sod = (int32_t) ( t % 86400 );
    int32_t y;
    uint32_t m, d;
    tz_civil ( days, &y, &m, &d );
    if ( ( y < 2025 ) || ( y > 2099 ) ) return;
    uc3_037_repo_rtc_set ( y, (int) m, (int) d, sod / 3600, ( sod / 60 ) % 60, sod % 60 );
    s_net.ntp_state = NTP_SET;
}


void uc3_037_net_ntp_dns_found ( const uint8_t *addr ) {
    if ( NTP_DNS != s_net.ntp_state ) return;
    uint64_t now = uc3_037_net_now_ms ( );
    if ( addr && ( addr[0] | addr[1] | addr[2] | addr[3] ) ) {
        memcpy ( s_net.ntp_addr, addr, 4 );
        ntp_send ( now );
    } else {
        s_net.ntp_tries++;
        s_net.ntp_t0 = now;
        s_net.ntp_state = NTP_WAIT;
    }
}


/**
 * @brief emu_ntp_poll (hlavní smyčka karty, ETH_POOL_event).
 *
 * WAIT: po prodlevě od posledního pokusu (5 s, od 4. pokusu 60 s), se sítí
 * nahoře a s hodinami v roce 2000 číselný server hned SENT, jinak dotaz DNS
 * přes tabulku karty (NTP_DNS); hodiny už nastavené = KEPT. NTP_DNS a SENT:
 * po 10 s bez odpovědi zpět do WAIT. SENT: po NTP_REPLY_MS odpověď z hodin
 * hostitele, jen se sítí nahoře (jinak by se odpověď ztratila).
 */
static void ntp_poll ( void ) {
    uint64_t now = uc3_037_net_now_ms ( );
    switch ( s_net.ntp_state ) {
        case NTP_WAIT: {
            if ( s_net.ntp_tries && ( ( now - s_net.ntp_t0 ) < ( ( s_net.ntp_tries >= 4 ) ? NTP_RETRY_SLOW_MS : NTP_RETRY_MS ) ) ) return;
            if ( !ntp_net_up ( ) ) return;
            if ( !uc3_037_repo_rtc_unset ( ) ) {
                s_net.ntp_state = NTP_KEPT;
                return;
            }
            uint8_t a[4];
            if ( uc3_037_ipaddr_aton ( s_net.ntp_server, a ) ) {
                memcpy ( s_net.ntp_addr, a, 4 );
                ntp_send ( now );
                return;
            }
            s_net.ntp_state = NTP_DNS;
            s_net.ntp_t0 = now;
            int r = uc3_037_dns_gethostbyname ( s_net.ntp_server, a, UC3_037_DNS_OWNER_NTP );
            if ( 0 == r ) {
                memcpy ( s_net.ntp_addr, a, 4 );
                ntp_send ( now );
            } else if ( r < 0 ) {
                s_net.ntp_tries++;
                s_net.ntp_state = NTP_WAIT;
            }
            break;
        }
        case NTP_SENT:
            if ( !s_net.ntp_answered && ( ( now - s_net.ntp_t0 ) >= NTP_REPLY_MS ) ) {
                s_net.ntp_answered = 1;
                if ( ntp_net_up ( ) ) ntp_reply ( );
                if ( NTP_SENT != s_net.ntp_state ) break;
            }
            /* fall through */
        case NTP_DNS:
            if ( ( now - s_net.ntp_t0 ) >= NTP_TIMEOUT_MS ) {
                if ( NTP_DNS == s_net.ntp_state ) s_net.ntp_tries++;
                s_net.ntp_t0 = now;
                s_net.ntp_state = NTP_WAIT;
            }
            break;
        default:
            break;
    }
}


int uc3_037_net_dns_can_send ( void ) {
    return s_net.link && !uc3_037_ip_is_zero ( s_net.netif_ip ) && !uc3_037_ip_is_zero ( s_net.dns_servers[0] );
}


/**
 * @brief Časovače od posledního zpracovaného kroku do `now` (LwIP_Periodic_Handle, kontrola linky).
 *
 * Krok 250 ms od zapnutí karty: v násobcích 1 s kontrola linky, v 250 + 500k ms
 * pomalý tik TCP, v násobcích 500 ms jemný tik DHCP. Ve stejném čase nejdřív
 * linka, pak TCP, pak DHCP [neověřeno: pořadí v hlavní smyčce karty].
 * @param now Čas v ms.
 */
static void net_advance ( uint64_t now ) {
    if ( now < s_net.origin_ms ) return;
    uint64_t target = ( now - s_net.origin_ms ) / UC3_037_NET_STEP_MS;
    while ( s_net.step_done < target ) {
        s_net.step_done++;
        uint64_t rel = s_net.step_done * UC3_037_NET_STEP_MS;
        if ( ( rel % UC3_037_LINK_CHECK_MS ) == 0 ) link_check ( );
        if ( ( rel % UC3_037_TCP_SLOW_MS ) == UC3_037_TCP_SLOW_PHASE_MS ) {
            uc3_037_tcp_slow_tick ( s_net.origin_ms + rel );
            uc3_037_netgame_slow_tick ( s_net.origin_ms + rel );
            uc3_037_cloud_slow_tick ( s_net.origin_ms + rel );
        }
        if ( ( rel % UC3_037_DHCP_FINE_MS ) == 0 ) dhcp_fine_tick ( );
    }
}


void uc3_037_net_sync ( void ) {
    if ( s_in_sync ) return;
    s_in_sync = 1;
    uint64_t now = uc3_037_net_now_ms ( );
    int check = s_verify;
    s_verify = 0;
    uc3_037_tcp_verify ( check );
    uc3_037_netgame_verify ( check );
    uc3_037_cloud_verify ( check );
    uc3_037_dns_verify ( check );
    net_advance ( now );
    uc3_037_dns_tick ( now );
    /* ETH_POOL_event: emuNET_poll, emuCLOUD_poll, emu_ntp_poll */
    uc3_037_netgame_poll ( );
    uc3_037_cloud_poll ( );
    ntp_poll ( );
    s_in_sync = 0;
}


/**
 * @brief Příjemce faktů vrstvy hostitele (unicard_net_host_set_sink()).
 *
 * Linku modul nečte z faktu, ale při své kontrole (unicard_net_host_get_link()).
 * @param f Fakt.
 * @param ctx Nepoužito.
 */
static void uc3_037_net_sink ( const st_UNICARD_NET_FACT *f, void *ctx ) {
    (void) ctx;
    uc3_037_net_sync ( );
    switch ( f->kind ) {
        case UNICARD_NET_FACT_TCP_CONNECTED:
        case UNICARD_NET_FACT_TCP_FAILED:
        case UNICARD_NET_FACT_TCP_DATA:
        case UNICARD_NET_FACT_TCP_PEER_CLOSED:
        case UNICARD_NET_FACT_TCP_SENT:
            /* každý model reaguje jen na své číslo spojení */
            uc3_037_tcp_on_fact ( f );
            uc3_037_netgame_on_fact ( f );
            uc3_037_cloud_on_fact ( f );
            break;
        case UNICARD_NET_FACT_DNS_OK:
        case UNICARD_NET_FACT_DNS_FAIL:
            uc3_037_dns_on_fact ( f, uc3_037_net_now_ms ( ) );
            break;
        default:
            break;
    }
}


void uc3_037_net_frame ( void ) {
    uc3_037_net_sync ( );
}


void uc3_037_net_detach ( void ) {
    uc3_037_tcp_detach ( );
    uc3_037_netgame_detach ( );
    uc3_037_cloud_detach ( );
    uc3_037_dns_detach ( );
    if ( s_sink_on ) unicard_net_host_set_sink ( NULL, NULL );
    s_sink_on = 0;
    s_verify = 0;
}


void uc3_037_net_power_on ( st_UNICARD_FF *vol ) {
    uint64_t now_ms = uc3_037_net_now_ms ( );
    /* emuTCP_init, emuNET_init, emuCLOUD_init před ETH_filecfg */
    uc3_037_tcp_power_on ( );
    uc3_037_netgame_power_on ( );
    uc3_037_cloud_power_on ( );
    memset ( &s_net, 0, sizeof ( s_net ) );
    /* MAC: karta 00:1C:EE + 3 bajty z čísla čipu STM32; emulátor má pevné nuly
     * (vědomá odchylka, devdoc/unicard/firmware-moduly.md). */
    s_net.mac[0] = 0x00;
    s_net.mac[1] = 0x1C;
    s_net.mac[2] = 0xEE;
    eth_defaults ( );
    eth_filecfg ( vol );
    /* LwIP_Init: statická adresa nebo DHCP, linka dole (první kontrola za 1 s);
     * emu_dns_init: dns_init (slot 0 208.67.222.222, slot 1 nulový),
     * emu_dns_servers, emu_ntp_restart */
    netif_set_from_cfg ( );
    s_net.link = 0;
    s_net.dhcp_state = s_net.dhcp ? UC3_037_DHCPS_LINK_DOWN : UC3_037_DHCPS_NONE;
    s_net.dhcp_lw = UC3_037_DHCPL_OFF;
    s_net.origin_ms = now_ms;
    s_net.step_done = 0;
    uc3_037_dns_power_on ( now_ms );
    static const uint8_t opendns[4] = { 208, 67, 222, 222 };
    memcpy ( s_net.dns_servers[0], opendns, 4 );
    memset ( s_net.dns_servers[1], 0, 4 );
    dns_servers_apply ( );
    ntp_restart ( );
    s_verify = 0;
    if ( !s_sink_on ) {
        unicard_net_host_set_sink ( uc3_037_net_sink, NULL );
        s_sink_on = 1;
    }
}


void uc3_037_net_reload ( st_UNICARD_FF *vol ) {
    uc3_037_net_sync ( );
    uint8_t mac[6];
    memcpy ( mac, s_net.mac, 6 );
    eth_defaults ( );
    eth_filecfg ( vol );
    memcpy ( s_net.mac, mac, 6 );
    /* LwIP_Apply_Config */
    dhcp_stop ( );
    if ( s_net.dhcp ) {
        netif_set_zero ( );
        s_net.dhcp_state = s_net.link ? UC3_037_DHCPS_START : UC3_037_DHCPS_LINK_DOWN;
    } else {
        netif_set_static ( );
        s_net.dhcp_state = UC3_037_DHCPS_NONE;
    }
    dns_servers_apply ( );
    ntp_restart ( );
    ntp_poll ( );
}


void uc3_037_net_mz_reset ( void ) {
    uc3_037_netgame_mz_reset ( );
}


int uc3_037_net_status_lines ( char *out ) {
    uc3_037_net_sync ( );
    char *p = out;
    const uint8_t *a;
    a = s_net.netif_ip;
    p += sprintf ( p, "IPADDR=%d.%d.%d.%d\n", a[0], a[1], a[2], a[3] );
    a = s_net.netif_mask;
    p += sprintf ( p, "NETMASK=%d.%d.%d.%d\n", a[0], a[1], a[2], a[3] );
    a = s_net.netif_gw;
    p += sprintf ( p, "GATEWAY=%d.%d.%d.%d\n", a[0], a[1], a[2], a[3] );
    a = s_net.dns_servers[0];
    p += sprintf ( p, "DNSADDR=%d.%d.%d.%d\n", a[0], a[1], a[2], a[3] );
    a = s_net.dns_servers[1];
    p += sprintf ( p, "DNSADDR2=%d.%d.%d.%d\n", a[0], a[1], a[2], a[3] );
    a = s_net.mac;
    p += sprintf ( p, "HWADDR=%02X:%02X:%02X:%02X:%02X:%02X\n", a[0], a[1], a[2], a[3], a[4], a[5] );
    p += sprintf ( p, "LINK=%d\n", s_net.link );    /* PHY_ETH_OK a NETIF_FLAG_LINK_UP */
    p += sprintf ( p, "DHCP=%d\n", s_net.dhcp );
    return (int) ( p - out );
}


const char* uc3_037_net_ntp_state ( void ) {
    uc3_037_net_sync ( );
    switch ( s_net.ntp_state ) {
        case NTP_BADTZ: return "BAD TIMEZONE";
        case NTP_SET: return "SET";
        case NTP_KEPT: return "KEPT";
        case NTP_OFF: return "OFF";
        default: return ( s_net.ntp_tries >= 4 ) ? "FAIL" : "WAIT";
    }
}


uint8_t uc3_037_net_info_byte3 ( void ) {
    uc3_037_net_sync ( );
    uint8_t b = 0;
    if ( uc3_037_netgame_relay_set ( ) ) b |= UC3_037_NET_INFO_FEATURE;   /* emuNET_available: PHY_ETH_OK && relay_set */
    if ( 1 == s_net.ntp_cfg ) b |= 0x10;                  /* emu_ntp_enabled */
    if ( uc3_037_net_cloud_available ( ) ) b |= 0x01;
    return b;
}


/* ------------------------------------------------------------------------
 * Stav pro snapshot (E8)
 * ------------------------------------------------------------------------ */

void uc3_037_net_state_save ( GByteArray *out ) {
    unicard_state_put_bytes ( out, s_net.mac, 6 );
    unicard_state_put_bytes ( out, s_net.ip, 4 );
    unicard_state_put_bytes ( out, s_net.mask, 4 );
    unicard_state_put_bytes ( out, s_net.gw, 4 );
    unicard_state_put_bytes ( out, s_net.dns, 8 );
    unicard_state_put_u8 ( out, s_net.dhcp );
    unicard_state_put_u8 ( out, s_net.ntp_cfg );
    unicard_state_put_u8 ( out, s_net.ntp_state );
    unicard_state_put_str ( out, s_net.ntp_tz );
    unicard_state_put_str ( out, s_net.ntp_server );
    unicard_state_put_u8 ( out, s_net.ntp_tries );
    unicard_state_put_u8 ( out, s_net.ntp_answered );
    unicard_state_put_u64 ( out, s_net.ntp_t0 );
    unicard_state_put_bytes ( out, s_net.ntp_addr, 4 );
    unicard_state_put_bytes ( out, s_net.netif_ip, 4 );
    unicard_state_put_bytes ( out, s_net.netif_mask, 4 );
    unicard_state_put_bytes ( out, s_net.netif_gw, 4 );
    unicard_state_put_bytes ( out, s_net.dns_servers, 8 );
    unicard_state_put_u8 ( out, s_net.relay_tcp );
    unicard_state_put_bytes ( out, s_net.relay_addr, 4 );
    unicard_state_put_bytes ( out, s_net.relay_host, sizeof ( s_net.relay_host ) );
    unicard_state_put_u16 ( out, s_net.relay_port );
    unicard_state_put_u8 ( out, s_net.link );
    unicard_state_put_u8 ( out, s_net.dhcp_state );
    unicard_state_put_u8 ( out, s_net.dhcp_lw );
    unicard_state_put_u8 ( out, s_net.dhcp_tries );
    unicard_state_put_u16 ( out, s_net.dhcp_req_timeout );
    unicard_state_put_bytes ( out, s_net.offer_ip, 4 );
    unicard_state_put_bytes ( out, s_net.offer_mask, 4 );
    unicard_state_put_bytes ( out, s_net.offer_gw, 4 );
    unicard_state_put_u64 ( out, s_net.origin_ms );
    unicard_state_put_u64 ( out, s_net.step_done );

    uc3_037_tcp_state_save ( out );
    uc3_037_dns_state_save ( out );

    uc3_037_netgame_state_save ( out );
    uc3_037_cloud_state_save ( out );
}


/**
 * @brief Načte řetězec bloku do pole pevné délky (zkrácený, s nulou na konci).
 * @param r Kurzor bloku. @param dst Cíl. @param size Velikost cíle.
 */
static void ntp_state_get_str ( st_UNICARD_STATE_R *r, char *dst, size_t size ) {
    char *s = unicard_state_get_str ( r );
    g_strlcpy ( dst, s ? s : "", size );
    g_free ( s );
}


void uc3_037_net_state_load ( st_UNICARD_STATE_R *r ) {
    unicard_state_get_bytes ( r, s_net.mac, 6 );
    unicard_state_get_bytes ( r, s_net.ip, 4 );
    unicard_state_get_bytes ( r, s_net.mask, 4 );
    unicard_state_get_bytes ( r, s_net.gw, 4 );
    unicard_state_get_bytes ( r, s_net.dns, 8 );
    s_net.dhcp = unicard_state_get_u8 ( r );
    s_net.ntp_cfg = unicard_state_get_u8 ( r );
    s_net.ntp_state = unicard_state_get_u8 ( r );
    ntp_state_get_str ( r, s_net.ntp_tz, sizeof ( s_net.ntp_tz ) );
    ntp_state_get_str ( r, s_net.ntp_server, sizeof ( s_net.ntp_server ) );
    s_net.ntp_tries = unicard_state_get_u8 ( r );
    s_net.ntp_answered = unicard_state_get_u8 ( r );
    s_net.ntp_t0 = unicard_state_get_u64 ( r );
    unicard_state_get_bytes ( r, s_net.ntp_addr, 4 );
    unicard_state_get_bytes ( r, s_net.netif_ip, 4 );
    unicard_state_get_bytes ( r, s_net.netif_mask, 4 );
    unicard_state_get_bytes ( r, s_net.netif_gw, 4 );
    unicard_state_get_bytes ( r, s_net.dns_servers, 8 );
    s_net.relay_tcp = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, s_net.relay_addr, 4 );
    unicard_state_get_bytes ( r, s_net.relay_host, sizeof ( s_net.relay_host ) );
    s_net.relay_host[sizeof ( s_net.relay_host ) - 1] = 0;
    s_net.relay_port = unicard_state_get_u16 ( r );
    s_net.link = unicard_state_get_u8 ( r );
    s_net.dhcp_state = unicard_state_get_u8 ( r );
    s_net.dhcp_lw = unicard_state_get_u8 ( r );
    s_net.dhcp_tries = unicard_state_get_u8 ( r );
    s_net.dhcp_req_timeout = unicard_state_get_u16 ( r );
    unicard_state_get_bytes ( r, s_net.offer_ip, 4 );
    unicard_state_get_bytes ( r, s_net.offer_mask, 4 );
    unicard_state_get_bytes ( r, s_net.offer_gw, 4 );
    s_net.origin_ms = unicard_state_get_u64 ( r );
    s_net.step_done = unicard_state_get_u64 ( r );

    uc3_037_tcp_state_load ( r );
    uc3_037_dns_state_load ( r );

    uc3_037_netgame_state_load ( r );
    uc3_037_cloud_state_load ( r );

    /* spojení a dotazy ověřit u vrstvy hostitele až při příštím vstupu do sítě:
     * záznam vstupů obnoví stav vrstvy až po načtení snapshotu */
    s_verify = 1;
}
