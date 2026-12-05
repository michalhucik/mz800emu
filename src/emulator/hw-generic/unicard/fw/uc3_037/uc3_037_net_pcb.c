/*
 * File:   uc3_037_net_pcb.c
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
 * @file uc3_037_net_pcb.c
 * @brief Firmware 0.37: model pcb lwIP 1.4.1 (klient TCP) nad spojením vrstvy hostitele.
 *
 * Společný model pro všechna spojení, která karta otevírá jako klient: TCP
 * karty (`emu_TCP.c`, uc3_037_net_tcp.c) a spojení NET s relay (`emu_NET.c`,
 * uc3_037_netgame.c). Podle zdroje karty `2feaff1` a jeho lwIP:
 *
 *  - `tcp_write` (`tcp_out.c`): `len > snd_buf` nebo `snd_queuelen` přes
 *    `TCP_SND_QUEUELEN` = ERR_MEM (`TCP_SND_BUF` 5840, `TCP_SND_QUEUELEN` 8,
 *    Nagle vypnutý, každé `tcp_write` s kopií je aspoň jeden nový pbuf);
 *  - `tcp_output` odešle všechno, co čeká (volá ho uživatel pcb, příchozí
 *    segment, zvětšení okna o `TCP_WND_UPDATE_THRESHOLD` a zavření);
 *  - okno příjmu: pravý okraj ohlášeného okna se posune, až když volné místo
 *    naroste aspoň o min(`TCP_WND` / 2, MSS) (`tcp_update_rcv_ann_wnd`);
 *  - `tcp_close` s nepřečtenými daty pošle RST (`tcp_close_shutdown`),
 *    jinak FIN po odeslání všeho, co čeká; SYN_SENT jen uvolní;
 *  - navázání: bez rozhraní `tcp_connect` = ERR_RTE, SYN vzdá v 18 s od
 *    prvního pomalého tiku (`TCP_SYNMAXRTX` 6, `rto` 6 tiků);
 *  - vytažený kabel: spojení zůstává, odeslaná data čekají na opakování
 *    (`rto` b = 3 tiky, zdvojování podle `tcp_backoff`, po `TCP_MAXRTX` 12
 *    opakováních zrušení); spojení bez dat k odeslání nezanikne;
 *  - změna adresy rozhraní zruší pcb vázané na starou adresu
 *    (`netif_set_ipaddr`, `tcp_abort`).
 *
 * Potvrzení (ACK) protistrany modeluje fakt vrstvy UNICARD_NET_FACT_TCP_SENT
 * (bajty převzal soket hostitele). Odchylky: okno zahlcení (`cwnd`) a okno
 * protistrany se nemodelují (vše, co čeká, se předá najednou), opakování
 * dat jen po odeslání bez linky, MSS protistrany pevně 1460.
 *
 * Vlákna: jen emulátorové vlákno.
 */

#include <string.h>

#include "uc3_037_net.h"
#include "uc3_037_net_int.h"


/** @brief MSS (`TCP_MSS`, lwipopts.h; protistrana na Ethernetu nabízí totéž). */
#define TCP_MSS             1460
/** @brief O kolik musí volné místo narůst, aby se ohlásilo větší okno (min(`TCP_WND` / 2, MSS), tcp.c). */
#define TCP_ANN_STEP        1460
/** @brief Zvětšení okna, které pošle ACK hned (`TCP_WND_UPDATE_THRESHOLD` = `TCP_WND` / 4). */
#define TCP_WND_UPDATE_THRESHOLD 730
/** @brief Od prvního pomalého tiku po navázání do zrušení SYN v ms (oddíl 10.1 plánu E7b). */
#define TCP_SYN_TIMEOUT_MS  18000
/** @brief Opakování dat před zrušením spojení (`TCP_MAXRTX`, opt.h). */
#define TCP_MAXRTX          12
/** @brief Základ `rto` v pomalých ticích pro data (b = (sa >> 3) + sv po měření RTT na rychlé síti; pevně). */
#define TCP_RTO_B           3

/** @brief lwIP `tcp_backoff[]` (tcp.c). */
static const uint8_t c_tcp_backoff[13] = { 1, 2, 3, 4, 5, 6, 7, 7, 7, 7, 7, 7, 7 };


/** @brief Vyprázdní frontu odesílání a zastaví časovač opakování. @param p pcb. */
static void pcb_tx_clear ( st_UC3_037_PCB *p ) {
    p->tx_len = 0;
    p->tx_out = 0;
    p->tx_void = 0;
    p->seg_n = 0;
    p->queuelen = 0;
    p->rtime = -1;
    p->rto = TCP_RTO_B;
    p->nrtx = 0;
}


/** @brief Zapomene spojení hostitele i pcb (po chybě nebo zavření). @param p pcb. */
static void pcb_drop ( st_UC3_037_PCB *p ) {
    p->used = 0;
    p->est = 0;
    p->id = 0;
    p->syn_dead = 0;
    pcb_tx_clear ( p );
}


/**
 * @brief lwIP pcb zrušilo (tcp_abort, vypršení): pcb volné.
 * @param p pcb.
 * @param host_abort 1 = spojení hostitele zrušit (lwIP ruší samo, hostitel o tom neví).
 * @return UC3_037_PCB_EV_ERROR.
 */
static en_UC3_037_PCB_EV pcb_error ( st_UC3_037_PCB *p, int host_abort ) {
    if ( host_abort && p->id ) unicard_net_host_tcp_abort ( p->id );
    pcb_drop ( p );
    return UC3_037_PCB_EV_ERROR;
}


void uc3_037_pcb_init ( st_UC3_037_PCB *p ) {
    memset ( p, 0, sizeof ( *p ) );
    pcb_tx_clear ( p );
}


/**
 * @brief Čas prvního pomalého tiku TCP po čase `now`.
 * @param now Čas v ms.
 * @return Čas tiku v ms.
 */
static uint64_t tcp_next_slow_tick ( uint64_t now ) {
    uint64_t o = g_uc3_037_net.origin_ms + UC3_037_TCP_SLOW_PHASE_MS;
    if ( now < o ) return o;
    return o + ( ( now - o ) / UC3_037_TCP_SLOW_MS + 1 ) * UC3_037_TCP_SLOW_MS;
}


int uc3_037_pcb_connect ( st_UC3_037_PCB *p, const uint8_t ip[4], uint16_t port ) {
    uc3_037_pcb_init ( p );
    /* tcp_new projde; tcp_connect bez rozhraní (ip_route) = ERR_RTE */
    if ( !g_uc3_037_net.link ) return -1;
    p->used = 1;
    memcpy ( p->local_ip, g_uc3_037_net.netif_ip, 4 );
    p->syn_deadline = tcp_next_slow_tick ( uc3_037_net_now_ms ( ) ) + TCP_SYN_TIMEOUT_MS;
    p->ann_edge = UC3_037_TCP_WND;
    if ( uc3_037_ip_is_zero ( p->local_ip ) ) {
        /* SYN ze zdrojové adresy 0.0.0.0 (DHCP ještě nepřidělil): odpověď nepřijde */
        p->syn_dead = 1;
        return 0;
    }
    p->id = unicard_net_host_tcp_open ( uc3_037_ip_to_host ( ip ), port );
    unicard_net_host_tcp_window ( p->id, UC3_037_TCP_WND );
    return 0;
}


uint32_t uc3_037_pcb_sndbuf ( const st_UC3_037_PCB *p ) {
    return UC3_037_TCP_SND_BUF - p->tx_len;
}


/*
 * S linkou a bez dat čekajících na opakování se bajty předají hostiteli.
 * Bez linky (nebo za daty čekajícími na opakování, aby se nepředběhla)
 * odejdou "do prázdna" (lwIP je přesune do `unacked`, `ip_output` selže)
 * a spustí časovač opakování.
 */
void uc3_037_pcb_output ( st_UC3_037_PCB *p ) {
    if ( !p->used || !p->est ) return;
    uint32_t unsent = p->tx_len - p->tx_out;
    if ( !unsent ) return;
    for ( int i = 0; i < p->seg_n; i++ ) p->seg[i].out = 1;
    if ( !g_uc3_037_net.link || p->tx_void || !p->id ) {
        p->tx_void += unsent;
        if ( p->rtime < 0 ) p->rtime = 0;
    } else {
        (void) unicard_net_host_tcp_send ( p->id, &p->tx[p->tx_out], unsent );
    }
    p->tx_out = p->tx_len;
}


/**
 * @brief Potvrzení `n` bajtů (tcp_receive: snd_buf += acked, uvolnění celých segmentů).
 * @param p pcb.
 * @param n Bajtů, které převzal soket hostitele (nejvýš odeslané hostiteli).
 */
static void pcb_ack ( st_UC3_037_PCB *p, uint32_t n ) {
    uint32_t host_out = p->tx_out - p->tx_void;
    if ( n > host_out ) n = host_out;
    if ( !n ) return;
    memmove ( p->tx, &p->tx[n], p->tx_len - n );
    p->tx_len -= n;
    p->tx_out -= n;
    while ( n && p->seg_n ) {
        st_UC3_037_TCP_SEG *s = &p->seg[0];
        uint32_t rem = (uint32_t) ( s->len - s->acked );
        if ( n >= rem ) {
            n -= rem;
            p->queuelen = (uint8_t) ( p->queuelen - s->npbuf );
            memmove ( &p->seg[0], &p->seg[1], ( p->seg_n - 1 ) * sizeof ( p->seg[0] ) );
            p->seg_n--;
        } else {
            s->acked = (uint16_t) ( s->acked + n );
            n = 0;
        }
    }
}


void uc3_037_pcb_close ( st_UC3_037_PCB *p ) {
    if ( !p->used ) return;
    if ( p->id ) {
        if ( p->est ) {
            if ( p->rx_total != p->read_total ) {
                /* rcv_wnd != TCP_WND: tcp_close_shutdown pošle RST, fronta propadne */
                unicard_net_host_tcp_abort ( p->id );
            } else {
                uc3_037_pcb_output ( p );
                unicard_net_host_tcp_close ( p->id );
            }
        } else {
            /* SYN_SENT: tcp_close pcb jen uvolní */
            unicard_net_host_tcp_abort ( p->id );
        }
    }
    pcb_drop ( p );
}


void uc3_037_pcb_abort ( st_UC3_037_PCB *p ) {
    if ( !p->used ) return;
    (void) pcb_error ( p, 1 );
}


void uc3_037_pcb_recved ( st_UC3_037_PCB *p, uint32_t n ) {
    p->read_total += n;
    uint32_t right = p->read_total + UC3_037_TCP_WND;
    if ( right >= p->ann_edge + TCP_ANN_STEP ) {
        uint32_t inflation = right - p->ann_edge;
        p->ann_edge = right;
        if ( p->id ) unicard_net_host_tcp_window ( p->id, p->ann_edge - p->rx_total );
        /* tcp_ack_now + tcp_output: odejde i čekající fronta */
        if ( inflation >= TCP_WND_UPDATE_THRESHOLD ) uc3_037_pcb_output ( p );
    }
}


/*
 * Nagle je vypnutý (bez rezervy TCP_OVERSIZE): kus do posledního
 * neodeslaného segmentu je nový pbuf, zbytek nové segmenty po MSS, každý
 * jeden pbuf.
 */
int uc3_037_pcb_write ( st_UC3_037_PCB *p, const uint8_t *data, unsigned len ) {
    /* tcp_write_checks */
    if ( len > (unsigned) ( UC3_037_TCP_SND_BUF - p->tx_len ) ) return -1;
    if ( p->queuelen >= UC3_037_TCP_SND_QUEUELEN ) return -1;
    st_UC3_037_TCP_SEG *last = p->seg_n ? &p->seg[p->seg_n - 1] : NULL;
    unsigned take = 0;
    unsigned pbufs = 0;
    if ( last && !last->out && ( last->len < TCP_MSS ) ) {
        take = TCP_MSS - last->len;
        if ( take > len ) take = len;
        pbufs++;
    }
    unsigned rest = len - take;
    pbufs += ( rest + TCP_MSS - 1 ) / TCP_MSS;
    if ( p->queuelen + pbufs > UC3_037_TCP_SND_QUEUELEN ) return -1;
    memcpy ( &p->tx[p->tx_len], data, len );
    p->tx_len += len;
    if ( take ) {
        last->len = (uint16_t) ( last->len + take );
        last->npbuf++;     /* pbuf_cat: další pbuf v řetězu segmentu */
    }
    while ( rest ) {
        unsigned l = ( rest > TCP_MSS ) ? TCP_MSS : rest;
        st_UC3_037_TCP_SEG *sg = &p->seg[p->seg_n++];
        sg->len = (uint16_t) l;
        sg->acked = 0;
        sg->npbuf = 1;
        sg->out = 0;
        rest -= l;
    }
    p->queuelen = (uint8_t) ( p->queuelen + pbufs );
    return 0;
}


en_UC3_037_PCB_EV uc3_037_pcb_on_fact ( st_UC3_037_PCB *p, const st_UNICARD_NET_FACT *f ) {
    if ( !f->id || ( f->id != p->id ) || !p->used ) return UC3_037_PCB_EV_NONE;
    switch ( f->kind ) {
        case UNICARD_NET_FACT_TCP_CONNECTED:
            if ( p->est ) return UC3_037_PCB_EV_NONE;
            p->est = 1;
            uc3_037_pcb_output ( p );
            return UC3_037_PCB_EV_CONNECTED;
        case UNICARD_NET_FACT_TCP_FAILED:
            /* hostitel spojení zapomněl */
            p->id = 0;
            if ( !p->est && ( f->value != UNICARD_NET_FAIL_REFUSED ) && ( f->value != UNICARD_NET_FAIL_RESET ) ) {
                /* bez odpovědi (vypršení, politika): karta vzdá SYN až ve svém čase */
                p->syn_dead = 1;
                return UC3_037_PCB_EV_NONE;
            }
            return pcb_error ( p, 0 );
        case UNICARD_NET_FACT_TCP_DATA:
            if ( !p->est ) return UC3_037_PCB_EV_NONE;
            p->rx_total += f->len;
            return UC3_037_PCB_EV_DATA;
        case UNICARD_NET_FACT_TCP_SENT:
            pcb_ack ( p, f->value );
            uc3_037_pcb_output ( p );
            return UC3_037_PCB_EV_NONE;
        case UNICARD_NET_FACT_TCP_PEER_CLOSED:
            if ( !p->est ) return UC3_037_PCB_EV_NONE;
            return UC3_037_PCB_EV_PEER_CLOSED;
        default:
            return UC3_037_PCB_EV_NONE;
    }
}


en_UC3_037_PCB_EV uc3_037_pcb_slow_tick ( st_UC3_037_PCB *p, uint64_t t ) {
    if ( !p->used ) return UC3_037_PCB_EV_NONE;
    if ( !p->est ) {
        /* tcp_slowtmr: SYN_SENT a nrtx == TCP_SYNMAXRTX -> pcb pryč, chyba */
        if ( t >= p->syn_deadline ) return pcb_error ( p, 1 );
        return UC3_037_PCB_EV_NONE;
    }
    if ( !p->tx_void ) return UC3_037_PCB_EV_NONE;
    if ( p->nrtx >= TCP_MAXRTX ) return pcb_error ( p, 1 );
    p->rtime++;
    if ( p->rtime < (int16_t) p->rto ) return UC3_037_PCB_EV_NONE;
    p->rto = (uint16_t) ( TCP_RTO_B << c_tcp_backoff[p->nrtx] );
    p->rtime = 0;
    p->nrtx++;
    /* tcp_rexmit_rto: s linkou data konečně odejdou (hostitel je převezme) */
    if ( g_uc3_037_net.link && p->id ) {
        (void) unicard_net_host_tcp_send ( p->id, &p->tx[p->tx_out - p->tx_void], p->tx_void );
        p->tx_void = 0;
        p->rtime = -1;
        p->rto = TCP_RTO_B;
        p->nrtx = 0;
    }
    return UC3_037_PCB_EV_NONE;
}


en_UC3_037_PCB_EV uc3_037_pcb_addr_changed ( st_UC3_037_PCB *p, const uint8_t old_ip[4] ) {
    if ( p->used && !memcmp ( p->local_ip, old_ip, 4 ) ) return pcb_error ( p, 1 );
    return UC3_037_PCB_EV_NONE;
}


en_UC3_037_PCB_EV uc3_037_pcb_check_host ( st_UC3_037_PCB *p ) {
    if ( p->used && p->id && !unicard_net_host_tcp_known ( p->id ) ) {
        p->id = 0;
        return pcb_error ( p, 0 );
    }
    return UC3_037_PCB_EV_NONE;
}


void uc3_037_pcb_state_save ( const st_UC3_037_PCB *p, GByteArray *out ) {
    unicard_state_put_u8 ( out, p->used );
    unicard_state_put_u8 ( out, p->est );
    unicard_state_put_bytes ( out, p->local_ip, 4 );
    unicard_state_put_u32 ( out, p->id );
    unicard_state_put_u8 ( out, p->syn_dead );
    unicard_state_put_u64 ( out, p->syn_deadline );
    unicard_state_put_u32 ( out, p->rx_total );
    unicard_state_put_u32 ( out, p->read_total );
    unicard_state_put_u32 ( out, p->ann_edge );
    unicard_state_put_u32 ( out, p->tx_len );
    unicard_state_put_bytes ( out, p->tx, p->tx_len );
    unicard_state_put_u32 ( out, p->tx_out );
    unicard_state_put_u32 ( out, p->tx_void );
    unicard_state_put_u8 ( out, p->seg_n );
    for ( int i = 0; i < p->seg_n; i++ ) {
        unicard_state_put_u16 ( out, p->seg[i].len );
        unicard_state_put_u16 ( out, p->seg[i].acked );
        unicard_state_put_u8 ( out, p->seg[i].npbuf );
        unicard_state_put_u8 ( out, p->seg[i].out );
    }
    unicard_state_put_u8 ( out, p->queuelen );
    unicard_state_put_u16 ( out, (uint16_t) p->rtime );
    unicard_state_put_u16 ( out, p->rto );
    unicard_state_put_u8 ( out, p->nrtx );
}


/**
 * @brief Kontrola fronty odesílání načtené ze stavu (invarianty st_UC3_037_TCP_SEG).
 *
 * Segment: `acked` <= `len` <= TCP_MSS, aspoň jeden pbuf; součet `len - acked`
 * = `tx_len`; `queuelen` = součet `npbuf` <= UC3_037_TCP_SND_QUEUELEN.
 * Počet segmentů (`seg_n`) už omezilo načtení.
 * @param p pcb s načtenou frontou.
 * @return 1 = fronta odpovídá invariantům, 0 = poškozený nebo cizí stav.
 */
static int pcb_queue_valid ( const st_UC3_037_PCB *p ) {
    uint32_t bytes = 0;
    unsigned pbufs = 0;
    for ( int i = 0; i < p->seg_n; i++ ) {
        const st_UC3_037_TCP_SEG *s = &p->seg[i];
        if ( ( s->acked > s->len ) || ( s->len > TCP_MSS ) || ( s->npbuf == 0 ) ) return 0;
        bytes += (uint32_t) ( s->len - s->acked );
        pbufs += s->npbuf;
    }
    if ( bytes != p->tx_len ) return 0;
    if ( ( pbufs != p->queuelen ) || ( p->queuelen > UC3_037_TCP_SND_QUEUELEN ) ) return 0;
    return 1;
}


void uc3_037_pcb_state_load ( st_UC3_037_PCB *p, st_UNICARD_STATE_R *r ) {
    uc3_037_pcb_init ( p );
    p->used = unicard_state_get_u8 ( r );
    p->est = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, p->local_ip, 4 );
    p->id = unicard_state_get_u32 ( r );
    p->syn_dead = unicard_state_get_u8 ( r );
    p->syn_deadline = unicard_state_get_u64 ( r );
    p->rx_total = unicard_state_get_u32 ( r );
    p->read_total = unicard_state_get_u32 ( r );
    p->ann_edge = unicard_state_get_u32 ( r );
    p->tx_len = unicard_state_get_u32 ( r );
    if ( p->tx_len > UC3_037_TCP_SND_BUF ) {
        r->err = 1;
        p->tx_len = 0;
    }
    unicard_state_get_bytes ( r, p->tx, p->tx_len );
    p->tx_out = unicard_state_get_u32 ( r );
    p->tx_void = unicard_state_get_u32 ( r );
    p->seg_n = unicard_state_get_u8 ( r );
    if ( p->seg_n > UC3_037_TCP_SND_QUEUELEN ) {
        r->err = 1;
        p->seg_n = 0;
    }
    for ( int i = 0; i < p->seg_n; i++ ) {
        p->seg[i].len = unicard_state_get_u16 ( r );
        p->seg[i].acked = unicard_state_get_u16 ( r );
        p->seg[i].npbuf = unicard_state_get_u8 ( r );
        p->seg[i].out = unicard_state_get_u8 ( r );
    }
    p->queuelen = unicard_state_get_u8 ( r );
    p->rtime = (int16_t) unicard_state_get_u16 ( r );
    p->rto = unicard_state_get_u16 ( r );
    p->nrtx = unicard_state_get_u8 ( r );
    if ( ( p->tx_out > p->tx_len ) || ( p->tx_void > p->tx_out ) || ( p->nrtx > TCP_MAXRTX )
         || !pcb_queue_valid ( p ) ) {
        r->err = 1;
        pcb_drop ( p );
    }
    if ( !p->used ) pcb_drop ( p );
}
