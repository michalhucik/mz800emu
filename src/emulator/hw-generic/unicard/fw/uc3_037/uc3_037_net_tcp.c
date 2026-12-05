/*
 * File:   uc3_037_net_tcp.c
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
 * @file uc3_037_net_tcp.c
 * @brief Firmware 0.37: klient TCP karty (`emu_TCP.c` nad lwIP 1.4.1) nad vrstvou hostitele.
 *
 * Model toho, co z klienta TCP vidí program na MZ (TCPSTATUS, TCPRECV,
 * TCPSEND), podle zdroje karty `2feaff1` (`emu_TCP.c`): jedno spojení,
 * stavy 0 až 4, buffer příjmu 3072 B, `tcp_recved` jen o přečtené bajty,
 * `emuTCP_send` jen ve stavu 2 s návratovou hodnotou `tcp_write` zahozenou
 * (přeplnění fronty odesílání karta **tiše zahodí**), `tcp_output` jen při
 * bitu 15 délky TCPSEND, TCPCLOSE buffer nenuluje. Chování pcb lwIP
 * (fronta odesílání, okno, navázání, opakování, zrušení při změně adresy)
 * je ve společném modelu uc3_037_net_pcb.c.
 *
 * Vlákna: jen emulátorové vlákno.
 */

#include <string.h>

#include "uc3_037_net.h"
#include "uc3_037_net_int.h"


/** @brief Buffer příjmu karty (`BUFMAX` v emu_TCP.c). */
#define TCP_BUFMAX          3072

/** @brief Stavy TCPSTATUS bajt 1 (emu_TCP.h). */
enum { TCP_ST_NONE = 0, TCP_ST_CONNECTING, TCP_ST_CONNECTED, TCP_ST_FAILED, TCP_ST_CLOSED };

/**
 * @brief Klient TCP (emu_TCP.c a jeho pcb lwIP).
 *
 * Invarianty: `pcb.used` jen ve stavech CONNECTING (SYN_SENT) a CONNECTED
 * (ESTABLISHED); `len` <= TCP_BUFMAX.
 */
static struct {
    uint8_t addr[4];            /**< emuTCP_addr. */
    uint16_t port;              /**< emuTCP_port. */
    uint8_t state;              /**< tcp_state (TCP_ST_*). */
    uint8_t buf[TCP_BUFMAX];    /**< tcp_buff. */
    uint32_t len;               /**< tcp_len. */
    st_UC3_037_PCB pcb;         /**< pcb lwIP. */
} s_tcp;

/** @brief Spojení hostitele z doby před zapnutím karty nebo načtením stavu: zruší se, pokud ho nový stav nedrží. */
static uint32_t s_tcp_orphan = 0;


/** @brief tcp_callback_error: lwIP spojení zrušilo (RST, vypršení, tcp_abort) - stav 3. */
static void tcp_error ( void ) {
    s_tcp.state = TCP_ST_FAILED;
}


void uc3_037_tcp_power_on ( void ) {
    if ( s_tcp.pcb.id ) {
        /* dřívější sirotek už nikomu nepatří */
        if ( s_tcp_orphan && ( s_tcp_orphan != s_tcp.pcb.id ) ) unicard_net_host_tcp_abort ( s_tcp_orphan );
        s_tcp_orphan = s_tcp.pcb.id;
    }
    memset ( &s_tcp, 0, sizeof ( s_tcp ) );
    uc3_037_pcb_init ( &s_tcp.pcb );
}


void uc3_037_tcp_detach ( void ) {
    if ( s_tcp.pcb.id ) unicard_net_host_tcp_abort ( s_tcp.pcb.id );
    if ( s_tcp_orphan && ( s_tcp_orphan != s_tcp.pcb.id ) ) unicard_net_host_tcp_abort ( s_tcp_orphan );
    s_tcp_orphan = 0;
    s_tcp.pcb.id = 0;
}


uint32_t uc3_037_tcp_host_id ( void ) {
    return s_tcp.pcb.id;
}


void uc3_037_tcp_verify ( int check_host ) {
    if ( s_tcp_orphan ) {
        if ( s_tcp_orphan != s_tcp.pcb.id ) unicard_net_host_tcp_abort ( s_tcp_orphan );
        s_tcp_orphan = 0;
    }
    /* pravidlo výpadku: spojení, které hostitel nezná, padá jako po RST */
    if ( check_host && ( uc3_037_pcb_check_host ( &s_tcp.pcb ) == UC3_037_PCB_EV_ERROR ) ) tcp_error ( );
}


void uc3_037_tcp_set_addr ( const uint8_t ip[4] ) {
    memcpy ( s_tcp.addr, ip, 4 );
}


void uc3_037_tcp_set_port ( uint16_t port ) {
    s_tcp.port = port;
}


void uc3_037_tcp_set_cfg ( const uint8_t *ip, int port ) {
    if ( ip ) memcpy ( s_tcp.addr, ip, 4 );
    if ( port >= 0 ) s_tcp.port = (uint16_t) port;
}


void uc3_037_tcp_open ( void ) {
    uc3_037_net_sync ( );
    /* emuTCP_open: předchozí spojení i rozpracované navazování zavřít */
    uc3_037_pcb_close ( &s_tcp.pcb );
    s_tcp.len = 0;
    s_tcp.state = TCP_ST_NONE;
    if ( uc3_037_pcb_connect ( &s_tcp.pcb, s_tcp.addr, s_tcp.port ) ) {
        s_tcp.state = TCP_ST_FAILED;
        return;
    }
    s_tcp.state = TCP_ST_CONNECTING;
}


void uc3_037_tcp_close ( void ) {
    uc3_037_net_sync ( );
    uc3_037_pcb_close ( &s_tcp.pcb );
    s_tcp.state = TCP_ST_NONE;
}


void uc3_037_tcp_status ( uint8_t out[10] ) {
    uc3_037_net_sync ( );
    out[0] = ( s_tcp.state == TCP_ST_CONNECTED ) ? 1 : 0;   /* emuTCP_connected */
    out[1] = s_tcp.state;                                   /* emuTCP_state */
    out[2] = (uint8_t) s_tcp.len;                           /* emuTCP_received */
    out[3] = (uint8_t) ( s_tcp.len >> 8 );
    memcpy ( &out[4], s_tcp.addr, 4 );
    out[8] = (uint8_t) s_tcp.port;
    out[9] = (uint8_t) ( s_tcp.port >> 8 );
}


int uc3_037_tcp_recv ( uint8_t *out, int len ) {
    uc3_037_net_sync ( );
    int n = len;
    if ( n < 0 ) return 0;
    if ( n > TCP_BUFMAX ) n = TCP_BUFMAX;
    if ( n > (int) s_tcp.len ) n = (int) s_tcp.len;
    memcpy ( out, s_tcp.buf, (size_t) n );
    if ( n < (int) s_tcp.len ) {
        memmove ( &s_tcp.buf[0], &s_tcp.buf[n], s_tcp.len - (uint32_t) n );
        s_tcp.len -= (uint32_t) n;
    } else {
        s_tcp.len = 0;
    }
    if ( n && s_tcp.pcb.used && ( s_tcp.state == TCP_ST_CONNECTED ) ) uc3_037_pcb_recved ( &s_tcp.pcb, (uint32_t) n );
    return n;
}


void uc3_037_tcp_send ( const uint8_t *data, unsigned len, int now ) {
    uc3_037_net_sync ( );
    /* emuTCP_send: jen pcb ve stavu spojeno; chybu tcp_write firmware zahodí */
    if ( !s_tcp.pcb.used || ( s_tcp.state != TCP_ST_CONNECTED ) ) return;
    if ( len ) (void) uc3_037_pcb_write ( &s_tcp.pcb, data, len );
    if ( now ) uc3_037_pcb_output ( &s_tcp.pcb );
}


void uc3_037_tcp_on_fact ( const st_UNICARD_NET_FACT *f ) {
    switch ( uc3_037_pcb_on_fact ( &s_tcp.pcb, f ) ) {
        case UC3_037_PCB_EV_CONNECTED:
            s_tcp.state = TCP_ST_CONNECTED;
            break;
        case UC3_037_PCB_EV_ERROR:
            tcp_error ( );
            break;
        case UC3_037_PCB_EV_DATA:
        {
            uint32_t n = f->len;
            /* okno hostitele zaručuje, že se data vejdou (BUFMAX >= TCP_WND) */
            if ( n > TCP_BUFMAX - s_tcp.len ) n = TCP_BUFMAX - s_tcp.len;
            memcpy ( &s_tcp.buf[s_tcp.len], f->data, n );
            s_tcp.len += n;
            uc3_037_pcb_output ( &s_tcp.pcb );
            break;
        }
        case UC3_037_PCB_EV_PEER_CLOSED:
            /* tcp_callback_received s p == NULL: app_close_conn, stav 4, data zůstanou */
            uc3_037_pcb_close ( &s_tcp.pcb );
            s_tcp.state = TCP_ST_CLOSED;
            break;
        default:
            break;
    }
}


void uc3_037_tcp_slow_tick ( uint64_t t ) {
    if ( uc3_037_pcb_slow_tick ( &s_tcp.pcb, t ) == UC3_037_PCB_EV_ERROR ) tcp_error ( );
}


void uc3_037_tcp_addr_changed ( const uint8_t old_ip[4] ) {
    if ( uc3_037_pcb_addr_changed ( &s_tcp.pcb, old_ip ) == UC3_037_PCB_EV_ERROR ) tcp_error ( );
}


void uc3_037_tcp_state_save ( GByteArray *out ) {
    unicard_state_put_bytes ( out, s_tcp.addr, 4 );
    unicard_state_put_u16 ( out, s_tcp.port );
    unicard_state_put_u8 ( out, s_tcp.state );
    unicard_state_put_u32 ( out, s_tcp.len );
    unicard_state_put_bytes ( out, s_tcp.buf, s_tcp.len );
    uc3_037_pcb_state_save ( &s_tcp.pcb, out );
}


void uc3_037_tcp_state_load ( st_UNICARD_STATE_R *r ) {
    unicard_state_get_bytes ( r, s_tcp.addr, 4 );
    s_tcp.port = unicard_state_get_u16 ( r );
    s_tcp.state = unicard_state_get_u8 ( r );
    s_tcp.len = unicard_state_get_u32 ( r );
    if ( s_tcp.len > TCP_BUFMAX ) {
        r->err = 1;
        s_tcp.len = 0;
    }
    unicard_state_get_bytes ( r, s_tcp.buf, s_tcp.len );
    uc3_037_pcb_state_load ( &s_tcp.pcb, r );
}
