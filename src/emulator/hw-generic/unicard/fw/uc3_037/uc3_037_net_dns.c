/*
 * File:   uc3_037_net_dns.c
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
 * @file uc3_037_net_dns.c
 * @brief Firmware 0.37: DNSREQ / DNSRES (`emu_DNS.c` nad lwIP `dns.c`) s resolverem hostitele.
 *
 * Tabulka lwIP má 4 položky (`DNS_TABLE_SIZE`); plná tabulka bez hotové
 * položky = stav 4. Číselné jméno je hotové hned (stav 2). Dotaz na jméno
 * jde přes vrstvu hostitele (unicard_net_host_resolve()), když by ho karta
 * mohla poslat (uc3_037_net_dns_can_send()). Odpověď:
 *
 *  - adresa (DNS_OK): stav 2 v bodě doručení;
 *  - NXDOMAIN: stav 3 v bodě doručení (lwIP `dns_recv` s chybou v odpovědi);
 *  - jiné selhání hostitele nebo žádná odpověď: stav 3 až v čase, kdy dotaz
 *    vzdá karta (`dns_check_entry`: 7 průchodů `dns_tmr` po 1 s na server).
 *
 * Položku může zabrat i relay NET, cloud a NTP (uc3_037_dns_gethostbyname(),
 * `dns_gethostbyname` s vlastním callbackem v `emu_NET.c`, `emu_CLOUD.c`
 * a `emu_DNS.c` ntp_dns_found): výsledek dostane callback vlastníka, stav
 * DNSRES se nemění.
 *
 * Bez cache (O6): hotová položka se uvolní hned (lwIP ji smí přepsat jako
 * nejstarší hotovou), takže další dotaz na totéž jméno je zase aspoň jednou
 * ve stavu 1. Servery DNS z `network.cfg` a z DHCP jsou jen v STATUS; dotaz
 * přeloží resolver hostitele bez ohledu na ně (odchylka).
 *
 * Vlákna: jen emulátorové vlákno.
 */

#include <string.h>
#include <ctype.h>

#include "uc3_037_net.h"
#include "uc3_037_net_int.h"


/** @brief Počet položek tabulky DNS (lwIP DNS_TABLE_SIZE, výchozí 4). */
#define DNS_TABLE_SIZE  4
/** @brief Nejdelší jméno (lwIP DNS_MAX_NAME_LENGTH). */
#define DNS_MAX_NAME_LENGTH 256
/** @brief Perioda dns_tmr v ms (DNS_TMR_INTERVAL, netconf.c). */
#define DNS_TMR_MS      1000
/** @brief Průchodů `dns_tmr` na server do vzdání (tmr 1, 1, 2, 3 pro DNS_MAX_RETRIES 4). */
#define DNS_TMR_PER_SERVER 7

/** @brief Callback položky tabulky: `emu_DNS.c` (DNSREQ / DNSRES). */
#define DNS_OWNER_DNSREQ    0

/** @brief Stavy DNSRES (emu_DNS.h). */
enum { DNS_IDLE = 0, DNS_NAME_RESOLVING, DNS_NAME_RESOLVED, DNS_UNKNOWN_HOST, DNS_BAD_ARGS };

/**
 * @brief DNS (emu_DNS.c a tabulka lwIP).
 *
 * Invariant: `qid` != 0 jen u použité položky; `host_failed` = hostitel
 * odpověděl selháním jiným než NXDOMAIN (položka čeká na `done_ms`).
 */
static struct {
    uint8_t state;                      /**< state (emuDNSRES). */
    uint8_t addr[4];                    /**< dns_addr. */
    int req_cnt;                        /**< req_cnt. */
    uint64_t origin_ms;                 /**< Počátek mřížky dns_tmr (start karty). */
    struct {
        int used;                       /**< Položka ASKING. */
        int arg;                        /**< req_cnt dotazu. */
        uint64_t done_ms;               /**< Kdy dns_check_entry ohlásí neúspěch. */
        uint32_t qid;                   /**< Dotaz vrstvy hostitele, 0 = žádný. */
        uint8_t host_failed;            /**< Hostitel selhal (bez NXDOMAIN): čeká na done_ms. */
        uint8_t owner;                  /**< Callback položky: DNS_OWNER_DNSREQ, UC3_037_DNS_OWNER_NET, UC3_037_DNS_OWNER_CLOUD, UC3_037_DNS_OWNER_NTP. */
    } ent[DNS_TABLE_SIZE];              /**< Položky tabulky DNS, DNS_TABLE_SIZE (odvozeno z použití). */
} s_dns;

/** @brief Dotazy hostitele z doby před zapnutím karty nebo načtením stavu (zruší se, nedrží-li je nový stav). */
static uint32_t s_dns_orphan[DNS_TABLE_SIZE];


/**
 * @brief lwIP ipaddr_aton: jméno v číselném tvaru (a, a.b, a.b.c, a.b.c.d; 0x, 0).
 * @param cp Text.
 * @param[out] out 4 bajty v síťovém pořadí.
 * @return 1 = číselné, 0 = ne.
 */
static int ipaddr_aton ( const char *cp, uint8_t out[4] ) {
    uint32_t val;
    uint8_t base;
    char c;
    uint32_t parts[4];
    uint32_t *pp = parts;
    c = *cp;
    for (;; ) {
        if ( !isdigit ( (unsigned char) c ) ) return 0;
        val = 0;
        base = 10;
        if ( c == '0' ) {
            c = *++cp;
            if ( c == 'x' || c == 'X' ) {
                base = 16;
                c = *++cp;
            } else {
                base = 8;
            }
        }
        for (;; ) {
            if ( isdigit ( (unsigned char) c ) ) {
                val = ( val * base ) + (uint32_t) ( c - '0' );
                c = *++cp;
            } else if ( base == 16 && isxdigit ( (unsigned char) c ) ) {
                val = ( val << 4 ) | (uint32_t) ( c + 10 - ( islower ( (unsigned char) c ) ? 'a' : 'A' ) );
                c = *++cp;
            } else {
                break;
            }
        }
        if ( c == '.' ) {
            if ( pp >= parts + 3 ) return 0;
            *pp++ = val;
            c = *++cp;
        } else {
            break;
        }
    }
    if ( c != '\0' && !isspace ( (unsigned char) c ) ) return 0;
    switch ( pp - parts + 1 ) {
        case 1:
            break;
        case 2:
            if ( val > 0xffffffUL ) return 0;
            val |= parts[0] << 24;
            break;
        case 3:
            if ( val > 0xffff ) return 0;
            val |= ( parts[0] << 24 ) | ( parts[1] << 16 );
            break;
        case 4:
            if ( val > 0xff ) return 0;
            val |= ( parts[0] << 24 ) | ( parts[1] << 16 ) | ( parts[2] << 8 );
            break;
        default:
            return 0;
    }
    out[0] = (uint8_t) ( val >> 24 );
    out[1] = (uint8_t) ( val >> 16 );
    out[2] = (uint8_t) ( val >> 8 );
    out[3] = (uint8_t) val;
    return 1;
}


int uc3_037_ipaddr_aton ( const char *cp, uint8_t out[4] ) {
    return ipaddr_aton ( cp, out );
}


/**
 * @brief Callback lwIP `dns_found` položky relay NET, cloudu nebo NTP.
 * @param owner UC3_037_DNS_OWNER_NET, UC3_037_DNS_OWNER_CLOUD nebo UC3_037_DNS_OWNER_NTP.
 * @param addr Adresa, NULL = jméno nepřeloženo.
 */
static void dns_owner_found ( uint8_t owner, const uint8_t *addr ) {
    if ( owner == UC3_037_DNS_OWNER_CLOUD ) uc3_037_cloud_dns_found ( addr );
    else if ( owner == UC3_037_DNS_OWNER_NTP ) uc3_037_net_ntp_dns_found ( addr );
    else uc3_037_netgame_dns_found ( addr );
}


/**
 * @brief Uvolní položku tabulky s neúspěchem (callback s NULL: stav 3, je-li to poslední dotaz).
 * @param i Index položky.
 */
static void dns_entry_done_fail ( int i ) {
    s_dns.ent[i].used = 0;
    s_dns.ent[i].qid = 0;
    s_dns.ent[i].host_failed = 0;
    if ( s_dns.ent[i].owner != DNS_OWNER_DNSREQ ) {
        dns_owner_found ( s_dns.ent[i].owner, NULL );
    } else if ( s_dns.ent[i].arg == s_dns.req_cnt ) {
        s_dns.state = DNS_UNKNOWN_HOST;
    }
}


void uc3_037_dns_power_on ( uint64_t now_ms ) {
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        uint32_t q = s_dns.ent[i].qid;
        if ( !q ) continue;
        /* volné místo pro sirotka (dřívější sirotek se stejným číslem nevadí) */
        int k;
        for ( k = 0; k < DNS_TABLE_SIZE && s_dns_orphan[k] && s_dns_orphan[k] != q; k++ ) ;
        if ( k < DNS_TABLE_SIZE ) {
            s_dns_orphan[k] = q;
        } else {
            unicard_net_host_resolve_cancel ( q );
        }
    }
    memset ( &s_dns, 0, sizeof ( s_dns ) );
    s_dns.origin_ms = now_ms;
}


void uc3_037_dns_detach ( void ) {
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( s_dns.ent[i].qid ) unicard_net_host_resolve_cancel ( s_dns.ent[i].qid );
        s_dns.ent[i].qid = 0;
        if ( s_dns_orphan[i] ) unicard_net_host_resolve_cancel ( s_dns_orphan[i] );
        s_dns_orphan[i] = 0;
    }
}


/** @brief Drží tabulka dotaz hostitele `q`? @param q Číslo dotazu. @return 1 ano. */
static int dns_holds ( uint32_t q ) {
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( s_dns.ent[i].used && ( s_dns.ent[i].qid == q ) ) return 1;
    }
    return 0;
}


void uc3_037_dns_verify ( int check_host ) {
    for ( int k = 0; k < DNS_TABLE_SIZE; k++ ) {
        if ( s_dns_orphan[k] && !dns_holds ( s_dns_orphan[k] ) ) unicard_net_host_resolve_cancel ( s_dns_orphan[k] );
        s_dns_orphan[k] = 0;
    }
    if ( !check_host ) return;
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( s_dns.ent[i].used && s_dns.ent[i].qid && !unicard_net_host_resolve_pending ( s_dns.ent[i].qid ) ) {
            /* pravidlo výpadku: odpověď nepřijde, karta dotaz vzdá ve svém čase */
            s_dns.ent[i].qid = 0;
            s_dns.ent[i].host_failed = 1;
        }
    }
}


void uc3_037_dns_tick ( uint64_t now_ms ) {
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( s_dns.ent[i].used && now_ms >= s_dns.ent[i].done_ms ) {
            if ( s_dns.ent[i].qid ) unicard_net_host_resolve_cancel ( s_dns.ent[i].qid );
            dns_entry_done_fail ( i );
        }
    }
}


void uc3_037_dns_on_fact ( const st_UNICARD_NET_FACT *f, uint64_t now_ms ) {
    (void) now_ms;
    if ( !f->id ) return;
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( !s_dns.ent[i].used || ( s_dns.ent[i].qid != f->id ) ) continue;
        if ( f->kind == UNICARD_NET_FACT_DNS_OK ) {
            /* dns_recv -> dns_found: callback s adresou, položka hotová (bez cache uvolněná) */
            s_dns.ent[i].used = 0;
            s_dns.ent[i].qid = 0;
            if ( s_dns.ent[i].owner != DNS_OWNER_DNSREQ ) {
                uint8_t a[4];
                uc3_037_ip_from_host ( f->value, a );
                dns_owner_found ( s_dns.ent[i].owner, f->value ? a : NULL );
            } else if ( s_dns.ent[i].arg == s_dns.req_cnt ) {
                if ( f->value ) {
                    uc3_037_ip_from_host ( f->value, s_dns.addr );
                    s_dns.state = DNS_NAME_RESOLVED;
                } else {
                    s_dns.state = DNS_UNKNOWN_HOST;
                }
            }
        } else if ( f->kind == UNICARD_NET_FACT_DNS_FAIL ) {
            if ( f->value == UNICARD_NET_FAIL_NXDOMAIN ) {
                /* odpověď serveru s chybou: callback s NULL hned */
                dns_entry_done_fail ( i );
            } else {
                /* odpověď nepřišla: karta dotaz vzdá ve svém čase */
                s_dns.ent[i].qid = 0;
                s_dns.ent[i].host_failed = 1;
            }
        }
        return;
    }
}


/**
 * @brief dns_enqueue a dns_check_entry: volná položka tabulky a dotaz.
 *
 * Hotové položky se uvolňují hned (bez cache), plná tabulka = ERR_MEM.
 * Průchody dns_tmr: mřížka po 1 s od startu karty [neověřeno: fáze časovače
 * LocalTime proti emulovanému času]; 7 průchodů na server (tmr 1, 1, 2, 3 =
 * DNS_MAX_RETRIES 4).
 * @param name Jméno (ne číselné).
 * @param owner Callback položky (DNS_OWNER_DNSREQ, UC3_037_DNS_OWNER_*).
 * @param arg `req_cnt` dotazu (jen DNS_OWNER_DNSREQ).
 * @return 0 = ERR_INPROGRESS, -1 = ERR_MEM.
 */
static int dns_enqueue ( const char *name, uint8_t owner, int arg ) {
    uint64_t now_ms = uc3_037_net_now_ms ( );
    int i;
    for ( i = 0; i < DNS_TABLE_SIZE && s_dns.ent[i].used; i++ ) ;
    if ( i == DNS_TABLE_SIZE ) return -1;
    int servers = uc3_037_ip_is_zero ( g_uc3_037_net.dns_servers[1] ) ? 1 : 2;
    uint64_t since = ( now_ms > s_dns.origin_ms ) ? now_ms - s_dns.origin_ms : 0;
    uint64_t next_tick = ( since / DNS_TMR_MS + 1 ) * DNS_TMR_MS;
    s_dns.ent[i].used = 1;
    s_dns.ent[i].arg = arg;
    s_dns.ent[i].owner = owner;
    s_dns.ent[i].done_ms = s_dns.origin_ms + next_tick + (uint64_t) ( DNS_TMR_PER_SERVER * servers - 1 ) * DNS_TMR_MS;
    s_dns.ent[i].qid = 0;
    s_dns.ent[i].host_failed = 0;
    if ( uc3_037_net_dns_can_send ( ) ) s_dns.ent[i].qid = unicard_net_host_resolve ( name );
    return 0;
}


/**
 * @brief dns_gethostbyname: kontroly jména a číselný tvar (ipaddr_addr: 255.255.255.255 není adresa).
 * @param name Jméno.
 * @param[out] ip Adresa číselného jména.
 * @return 0 = číselné (ERR_OK), 1 = jméno k dotazu, -1 = ERR_ARG.
 */
static int dns_check_name ( const char *name, uint8_t ip[4] ) {
    if ( !name[0] || strlen ( name ) >= DNS_MAX_NAME_LENGTH ) return -1;
    if ( ipaddr_aton ( name, ip ) && !( ip[0] == 0xFF && ip[1] == 0xFF && ip[2] == 0xFF && ip[3] == 0xFF ) ) return 0;
    return 1;
}


void uc3_037_dns_req ( const char *name ) {
    uc3_037_net_sync ( );
    s_dns.state = DNS_IDLE;
    s_dns.req_cnt++;
    uint8_t ip[4];
    int r = dns_check_name ( name, ip );
    if ( r < 0 ) {
        s_dns.state = DNS_BAD_ARGS;
        return;
    }
    if ( r == 0 ) {
        memcpy ( s_dns.addr, ip, 4 );
        s_dns.state = DNS_NAME_RESOLVED;
        return;
    }
    if ( dns_enqueue ( name, DNS_OWNER_DNSREQ, s_dns.req_cnt ) ) {
        s_dns.state = DNS_BAD_ARGS;
        return;
    }
    s_dns.state = DNS_NAME_RESOLVING;
}


int uc3_037_dns_gethostbyname ( const char *name, uint8_t addr[4], uint8_t owner ) {
    int r = dns_check_name ( name, addr );
    if ( r <= 0 ) return r;
    return dns_enqueue ( name, owner, 0 ) ? -1 : 1;
}


uint8_t uc3_037_dns_res ( uint8_t ip[4] ) {
    uc3_037_net_sync ( );
    memcpy ( ip, s_dns.addr, 4 );
    return s_dns.state;
}


void uc3_037_dns_state_save ( GByteArray *out ) {
    unicard_state_put_u8 ( out, s_dns.state );
    unicard_state_put_bytes ( out, s_dns.addr, 4 );
    unicard_state_put_u32 ( out, (uint32_t) s_dns.req_cnt );
    unicard_state_put_u64 ( out, s_dns.origin_ms );
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        unicard_state_put_u32 ( out, (uint32_t) s_dns.ent[i].used );
        unicard_state_put_u32 ( out, (uint32_t) s_dns.ent[i].arg );
        unicard_state_put_u64 ( out, s_dns.ent[i].done_ms );
        unicard_state_put_u32 ( out, s_dns.ent[i].qid );
        unicard_state_put_u8 ( out, s_dns.ent[i].host_failed );
        unicard_state_put_u8 ( out, s_dns.ent[i].owner );
    }
}


void uc3_037_dns_state_load ( st_UNICARD_STATE_R *r ) {
    s_dns.state = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, s_dns.addr, 4 );
    s_dns.req_cnt = (int) unicard_state_get_u32 ( r );
    s_dns.origin_ms = unicard_state_get_u64 ( r );
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        s_dns.ent[i].used = (int) unicard_state_get_u32 ( r );
        s_dns.ent[i].arg = (int) unicard_state_get_u32 ( r );
        s_dns.ent[i].done_ms = unicard_state_get_u64 ( r );
        s_dns.ent[i].qid = unicard_state_get_u32 ( r );
        s_dns.ent[i].host_failed = unicard_state_get_u8 ( r );
        s_dns.ent[i].owner = unicard_state_get_u8 ( r );
        if ( !s_dns.ent[i].used ) s_dns.ent[i].qid = 0;
    }
}
