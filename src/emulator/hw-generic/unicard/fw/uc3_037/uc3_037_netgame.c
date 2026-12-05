/*
 * File:   uc3_037_netgame.c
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
 * @file uc3_037_netgame.c
 * @brief Firmware 0.37: NET, síťová hra přes relay (`emu_NET.c`, příkazy A0h až A9h).
 *
 * Přepis `src/emu_NET.c` firmwaru `2feaff1` (unicard-mk3b) nad modelem pcb
 * lwIP (uc3_037_net_pcb.c) a spojením vrstvy hostitele. Dvě cesty k relay
 * podle `network.cfg`:
 *
 *  - WebSocket (výchozí, `NETRELAY`, `ws://api.mzpico.com:80/net`): dotaz
 *    DNS na jméno relay (tabulka lwIP sdílená s DNSREQ), požadavek Upgrade
 *    `GET /net?game=G&create=1` nebo `&code=C`, odpověď se pozná jen podle
 *    začátku `HTTP/1.1 101` (Accept se neověřuje), maskované textové rámce
 *    s JSON, ping -> pong se stejnými daty, close -> odpověď close a zavření;
 *    maska a klíč z `rnd()` (xorshift s `LocalTime`);
 *  - JSON řádky přes TCP (`NETRELAYADDR`, port 8766 nebo `NETRELAYPORT`).
 *
 * Program na MZ vidí stav místnosti (NETSTATUS), vstupy hráčů po snímcích
 * (okno 128 snímků, 4 sloty po 4 bajtech), zprávy (fronta 4 x 32 B)
 * a výsledek CREATE / JOIN přes bit 6 stavu (čekání na relay, nejdéle 15 s).
 * Chyby jako na kartě: bez spojení s relay 9, mimo místnost 8, chybný
 * parametr 10, NETSEND bez odeslání 11, kód z odpovědi `error` relay.
 *
 * Odchylka (rozhodnutí Michala, plán E7b O11): hlavička požadavku Upgrade
 * `User-Agent: Unicard (mz800emu)` místo `User-Agent: Unicard`, aby provozovatel
 * relay emulátor rozlišil. Odpovědi relay modul dostává jen v bodech hranice
 * snímku (B_f) jako fakty vrstvy hostitele; `LocalTime` je emulovaný čas od
 * zapnutí karty, takže maska, klíč i časový limit jsou deterministické.
 *
 * Vlákna: jen emulátorové vlákno.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "uc3_037_net.h"
#include "uc3_037_net_int.h"


/** @brief Krátké jméno stavu sítě (nastavení relay). */
#define s_net g_uc3_037_net

/** @brief NETSTATUS stav: bez spojení (linka, relay nebo rozhraní chybí). */
#define stNOLINK        0
/** @brief NETSTATUS stav: připraveno (linka a relay, mimo místnost). */
#define stREADY         1
/** @brief NETSTATUS stav: v místnosti. */
#define stINROOM        2
/** @brief NETSTATUS stav: hra běží. */
#define stRUNNING       3
/** @brief NETSTATUS stav: relay ohlásila rozjetí (`desync`). */
#define stDESYNC        4
/** @brief NETSTATUS stav: spojení s relay ztraceno nebo relay ohlásila `dropped`. */
#define stDROPPED       5
/** @brief NETSTATUS stav: divák. */
#define stSPECTATOR     6

/** @brief Okno uchovaných snímků. */
#define FRAMES          128
/** @brief Nejvíc slotů (hráčů). */
#define MAX_SLOTS       4
/** @brief Nejvíc bajtů vstupu na slot a snímek. */
#define MAX_BYTES       4
/** @brief Délka nastavení hry. */
#define SETTINGS_LEN    16
/** @brief Délka zprávy. */
#define MSG_LEN         32
/** @brief Fronta zpráv. */
#define MSG_QUEUE       4

/** @brief Nejdelší JSON řádek (odesílání i příjem); jméno bez střetu s `LINE_MAX` z `<limits.h>` (POSIX). */
#define NG_LINE_MAX        192
/** @brief Čekání na odpověď relay při CREATE / JOIN v ms (s DNS a navázáním WebSocketu). */
#define PENDING_TIMEOUT 15000

/** @brief Výchozí port relay.py (JSON řádky). */
#define DEFAULT_TCP_PORT 8766
/** @brief Výchozí port WebSocketu (bez TLS). */
#define DEFAULT_WS_PORT 80

/** @brief Spojení s relay: žádné. */
#define CONN_NONE       0
/** @brief Spojení s relay: WebSocket čeká na DNS. */
#define CONN_RESOLVING  1
/** @brief Spojení s relay: SYN. */
#define CONN_CONNECTING 2
/** @brief Spojení s relay: WebSocket poslal Upgrade, čeká na `HTTP/1.1 101`. */
#define CONN_HANDSHAKE  3
/** @brief Spojení s relay: otevřené. */
#define CONN_OPEN       4

/** @brief Příkazy NET (emu_NET.h). */
enum {
    cmdNETSTATUS = 0xA0, cmdNETCREATE, cmdNETJOIN, cmdNETLEAVE, cmdNETREADY,
    cmdNETSEND, cmdNETPOLL, cmdNETHASH, cmdNETMSG, cmdNETRECV
};

/** @brief NET chyba: nejsme v místnosti. */
#define NET_ERR_NOROOM  8
/** @brief NET chyba: bez spojení s relay. */
#define NET_ERR_NOLINK  9
/** @brief NET chyba: chybný parametr. */
#define NET_ERR_PARAM   10
/** @brief NET chyba: plný buffer (NETSEND neodešel). */
#define NET_ERR_FULL    11

/**
 * @brief Spojení s relay (proměnné `emu_NET.c` kolem `pcb`).
 *
 * Invarianty: `pcb.used` jen ve stavech CONN_CONNECTING, CONN_HANDSHAKE,
 * CONN_OPEN; `tx_len`, `rx_len` < NG_LINE_MAX; `ws_status_n` < sizeof(ws_status).
 */
static struct {
    uint8_t conn;               /**< conn (CONN_*). */
    char ws_path[48];           /**< ws_path: /net?game=... */
    uint8_t ws_hdr;             /**< ws_hdr: 0 první bajt, 1 délka, 2 a 3 délka 16 b, 4 data. */
    uint8_t ws_fin;             /**< ws_fin: poslední rámec zprávy. */
    uint8_t ws_fop;             /**< ws_fop: opcode rámce. */
    uint8_t ws_mop;             /**< ws_mop: opcode zprávy (1 text, 2 binární). */
    uint16_t ws_need;           /**< ws_need: délka dat rámce. */
    uint16_t ws_got;            /**< ws_got: přijato dat rámce. */
    uint8_t ws_ctl[125];        /**< ws_ctl: data řídicího rámce. */
    char ws_status[13];         /**< ws_status: začátek odpovědi na Upgrade. */
    uint8_t ws_status_n;        /**< ws_status_n. */
    uint32_t ws_tail;           /**< ws_tail: poslední 4 bajty odpovědi. */
    uint32_t rnd_state;         /**< rnd_state: maska rámců a klíč Upgrade. */
    char tx_buf[NG_LINE_MAX];      /**< tx_buf: řádky čekající na navázání spojení. */
    int tx_len;                 /**< tx_len. */
    char rx_line[NG_LINE_MAX];     /**< rx_line: skládání přijatého řádku. */
    int rx_len;                 /**< rx_len. */
    uint8_t rx_skip;            /**< rx_skip: řádek přes NG_LINE_MAX, zahazuje se do konce. */
    st_UC3_037_PCB pcb;         /**< pcb lwIP spojení s relay. */
} s_rl;

/** @brief Zpráva od jiného hráče (net_msg_t). */
typedef struct st_NETMSG {
    uint8_t from;               /**< Slot odesílatele (0FFh neznámý). */
    uint8_t len;                /**< Délka dat. */
    uint8_t data[MSG_LEN];      /**< Data. */
} st_NETMSG;

/** @brief Stav viditelný z MZ (`net` v emu_NET.c). */
static struct {
    uint8_t state;              /**< Stav st* (odvozeno z použití). */
    uint8_t slot;               /**< Vlastní slot, 0FFh divák (odvozeno z použití). */
    uint8_t members;            /**< Počet hráčů v místnosti (odvozeno z použití). */
    uint8_t ready_mask;         /**< Maska připravených hráčů (odvozeno z použití). */
    uint8_t last_error;         /**< Poslední NET_ERR_*, stav bajt 7 (odvozeno z použití). */
    uint8_t slots;              /**< Počet slotů místnosti, 1 až MAX_SLOTS (odvozeno z použití). */
    uint8_t nbytes;             /**< Bajtů vstupu na slot a snímek, 1 až MAX_BYTES (odvozeno z použití). */
    uint8_t full_mask;          /**< Sloty, které hrají (zpráva start), 0 = všechny (komentář emu_NET.c). */
    uint8_t settings[SETTINGS_LEN]; /**< Nastavení hry z místnosti (JSON "settings", hex; odvozeno z použití). */
    uint8_t settings_len;       /**< Platná délka settings (odvozeno z použití). */
    uint16_t seed;              /**< Semínko ze zprávy start (odvozeno z použití). */
    uint16_t start_frame;       /**< Číslo prvního snímku hry ze zprávy start (odvozeno z použití). */
    uint8_t started;            /**< 1 = hra běží (zpráva start; odvozeno z použití). */
    char code[8];               /**< Kód místnosti (JSON "code"; NETCREATE vrací první 4 znaky; odvozeno z použití). */
    uint32_t base;              /**< Nejstarší snímek v okně have / data (odvozeno z použití). */
    uint8_t have[FRAMES];       /**< Maska slotů, jejichž vstup snímku dorazil (index snímek mod FRAMES; odvozeno z použití). */
    uint8_t data[FRAMES][MAX_SLOTS][MAX_BYTES]; /**< Vstupy hráčů po snímcích a slotech (odvozeno z použití). */
    st_NETMSG msgs[MSG_QUEUE];  /**< Fronta zpráv od jiných hráčů (odvozeno z použití). */
    uint8_t msg_head;           /**< Zápis do fronty msgs, počet zpráv = msg_head - msg_tail (odvozeno z použití). */
    uint8_t msg_tail;           /**< Čtení z fronty msgs (odvozeno z použití). */
    uint8_t pending_cmd;        /**< Příkaz NETCREATE / NETJOIN čekající na odpověď relay, 0 = žádný (odvozeno z použití). */
    uint8_t pending_done;       /**< 1 = odpověď na pending_cmd dorazila nebo selhala (odvozeno z použití). */
    uint8_t pending_err;        /**< Chyba čekajícího příkazu NET_ERR_*, 0 = bez chyby (odvozeno z použití). */
    uint8_t pending_out[4 + SETTINGS_LEN]; /**< Výstup čekajícího příkazu (odvozeno z použití). */
    int pending_len;            /**< Délka pending_out (odvozeno z použití). */
    uint32_t pending_t0;        /**< Čas vložení příkazu pro PENDING_TIMEOUT (local_time(); odvozeno z použití). */
} s_ng;

/** @brief Spojení hostitele z doby před zapnutím karty nebo načtením stavu: zruší se, pokud ho nový stav nedrží. */
static uint32_t s_rl_orphan = 0;


/** @brief LocalTime karty: ms od zapnutí karty (emulovaný čas). @return Čas. */
static uint32_t local_time ( void ) {
    uint64_t now = uc3_037_net_now_ms ( );
    return ( now > s_net.origin_ms ) ? (uint32_t) ( now - s_net.origin_ms ) : 0;
}


/* ------------------------------------------------------------------------
 * JSON (jen ploché objekty)
 * ------------------------------------------------------------------------ */

/**
 * @brief json_find: hodnota klíče (strstr na `"klíč"`, pak mezery a dvojtečky).
 * @param s Řádek.
 * @param key Klíč.
 * @return Začátek hodnoty, NULL = klíč chybí.
 */
static const char* json_find ( const char *s, const char *key ) {
    char pat[20];
    const char *p;
    int n = (int) strlen ( key );
    if ( n > (int) sizeof ( pat ) - 3 ) return NULL;
    pat[0] = '"';
    memcpy ( &pat[1], key, (size_t) n );
    pat[n + 1] = '"';
    pat[n + 2] = 0;
    p = strstr ( s, pat );
    if ( !p ) return NULL;
    p += n + 2;
    while ( *p == ' ' || *p == ':' ) p++;
    return p;
}


/** @brief json_int. @param s Řádek. @param key Klíč. @param def Výchozí. @return Hodnota (strtol). */
static long json_int ( const char *s, const char *key, long def ) {
    const char *p = json_find ( s, key );
    return p ? strtol ( p, NULL, 10 ) : def;
}


/**
 * @brief json_str: text v uvozovkách (bez escape).
 * @param s Řádek.
 * @param key Klíč.
 * @param out Výstup.
 * @param n Velikost výstupu.
 * @return Délka, 0 = chybí.
 */
static int json_str ( const char *s, const char *key, char *out, int n ) {
    const char *p = json_find ( s, key );
    int i = 0;
    if ( !p || *p != '"' ) {
        out[0] = 0;
        return 0;
    }
    p++;
    while ( *p && *p != '"' && i < n - 1 ) out[i++] = *p++;
    out[i] = 0;
    return i;
}


/** @brief json_bool. @param s Řádek. @param key Klíč. @return 1 = `true`. */
static int json_bool ( const char *s, const char *key ) {
    const char *p = json_find ( s, key );
    return p && !strncmp ( p, "true", 4 );
}


/** @brief hexval (neplatná číslice = 0). @param c Znak. @return Hodnota. */
static int hexval ( char c ) {
    if ( c >= '0' && c <= '9' ) return c - '0';
    if ( c >= 'a' && c <= 'f' ) return c - 'a' + 10;
    if ( c >= 'A' && c <= 'F' ) return c - 'A' + 10;
    return 0;
}


/** @brief hex_decode (po dvojicích znaků). @param hex Text. @param out Výstup. @param max Nejvíc bajtů. @return Počet bajtů. */
static int hex_decode ( const char *hex, uint8_t *out, int max ) {
    int n = 0;
    while ( hex[0] && hex[1] && n < max ) {
        out[n++] = (uint8_t) ( ( hexval ( hex[0] ) << 4 ) | hexval ( hex[1] ) );
        hex += 2;
    }
    return n;
}


/** @brief hex_encode (malá písmena). @param in Bajty. @param n Počet. @param out Výstup (2n + 1). */
static void hex_encode ( const uint8_t *in, int n, char *out ) {
    static const char d[] = "0123456789abcdef";
    while ( n-- > 0 ) {
        *out++ = d[*in >> 4];
        *out++ = d[*in & 15];
        in++;
    }
    *out = 0;
}


/* ------------------------------------------------------------------------
 * Spojení s relay
 * ------------------------------------------------------------------------ */

static void handle_line ( const char *l );
static void link_lost ( void );
static int ws_byte ( uint8_t b );


/** @brief port_of_transport. @return Port relay. */
static uint16_t port_of_transport ( void ) {
    if ( s_net.relay_port ) return s_net.relay_port;
    return s_net.relay_tcp ? DEFAULT_TCP_PORT : DEFAULT_WS_PORT;
}


/** @brief rnd: xorshift se stavem a LocalTime. @return Další náhodné číslo. */
static uint32_t rnd ( void ) {
    uint32_t x = s_rl.rnd_state ^ local_time ( );
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rl.rnd_state = x ? x : 0x2545F491;
    return s_rl.rnd_state;
}


/** @brief ws_reset. */
static void ws_reset ( void ) {
    s_rl.ws_hdr = 0;
    s_rl.ws_fin = 0;
    s_rl.ws_fop = 0;
    s_rl.ws_mop = 0;
    s_rl.ws_need = 0;
    s_rl.ws_got = 0;
    s_rl.ws_status_n = 0;
    s_rl.ws_tail = 0;
}


/** @brief relay_close: zavřít spojení (tcp_close), zahodit rozpracované řádky. */
static void relay_close ( void ) {
    uc3_037_pcb_close ( &s_rl.pcb );
    s_rl.conn = CONN_NONE;
    s_rl.tx_len = 0;
    s_rl.rx_len = 0;
    s_rl.rx_skip = 0;
    ws_reset ( );
}


/** @brief relay_drop: zavření z callbacku lwIP (konec od relay, chyba protokolu). */
static void relay_drop ( void ) {
    uc3_037_pcb_close ( &s_rl.pcb );
    relay_close ( );
    link_lost ( );
}


/** @brief relay_err: lwIP spojení zrušilo (pcb už volné). */
static void relay_err ( void ) {
    relay_close ( );
    link_lost ( );
}


/**
 * @brief relay_put: zápis do spojení (i Upgrade a rámce při navazování).
 * @param data Bajty.
 * @param len Počet.
 * @return 1 zapsáno, 0 = bez pcb, malý `tcp_sndbuf` nebo ERR_MEM.
 */
static int relay_put ( const char *data, int len ) {
    if ( !s_rl.pcb.used ) return 0;
    if ( uc3_037_pcb_sndbuf ( &s_rl.pcb ) < (uint32_t) len ) return 0;
    if ( uc3_037_pcb_write ( &s_rl.pcb, (const uint8_t *) data, (unsigned) len ) ) return 0;
    uc3_037_pcb_output ( &s_rl.pcb );
    return 1;
}


/** @brief relay_write: zápis jen do otevřeného spojení. @param data Bajty. @param len Počet. @return 1 zapsáno. */
static int relay_write ( const char *data, int len ) {
    if ( s_rl.conn != CONN_OPEN ) return 0;
    return relay_put ( data, len );
}


/**
 * @brief ws_send_frame: jeden maskovaný rámec (FIN), celý jedním tcp_write.
 * @param op Opcode.
 * @param data Data.
 * @param len Délka (nejvýš NG_LINE_MAX).
 * @return 1 zapsáno.
 */
static int ws_send_frame ( uint8_t op, const uint8_t *data, int len ) {
    uint8_t buf[NG_LINE_MAX + 8];
    uint32_t m = rnd ( );
    int h = 0, i;
    if ( len > NG_LINE_MAX ) return 0;
    buf[h++] = (uint8_t) ( 0x80 | op );
    if ( len < 126 ) {
        buf[h++] = (uint8_t) ( 0x80 | len );
    } else {
        buf[h++] = 0x80 | 126;
        buf[h++] = (uint8_t) ( len >> 8 );
        buf[h++] = (uint8_t) len;
    }
    buf[h++] = (uint8_t) m;
    buf[h++] = (uint8_t) ( m >> 8 );
    buf[h++] = (uint8_t) ( m >> 16 );
    buf[h++] = (uint8_t) ( m >> 24 );
    for ( i = 0; i < len; i++ ) buf[h + i] = data[i] ^ buf[h - 4 + ( i & 3 )];
    return relay_put ( (char *) buf, h + len );
}


/** @brief ws_flush_tx: řádky nasbírané během navazování, každý jako textový rámec. */
static void ws_flush_tx ( void ) {
    int s = 0, i;
    for ( i = 0; i < s_rl.tx_len; i++ ) {
        if ( s_rl.tx_buf[i] == '\n' ) {
            ws_send_frame ( 1, (const uint8_t *) &s_rl.tx_buf[s], i - s );
            s = i + 1;
        }
    }
    s_rl.tx_len = 0;
}


/**
 * @brief ws_byte: další přijatý bajt (odpověď na Upgrade, pak rámce).
 * @param b Bajt.
 * @return 1 dál, 0 = spojení zavřít (odmítnutí, close, chyba rámce).
 */
static int ws_byte ( uint8_t b ) {
    if ( s_rl.conn == CONN_HANDSHAKE ) {
        if ( s_rl.ws_status_n < sizeof ( s_rl.ws_status ) - 1 ) s_rl.ws_status[s_rl.ws_status_n++] = (char) b;
        s_rl.ws_tail = ( s_rl.ws_tail << 8 ) | b;
        if ( s_rl.ws_tail != 0x0d0a0d0a ) return 1;    /* hlavičky odpovědi nás nezajímají */
        s_rl.ws_status[s_rl.ws_status_n] = 0;
        if ( strncmp ( s_rl.ws_status, "HTTP/1.1 101", 12 ) != 0 ) return 0;   /* relay odmítla */
        s_rl.conn = CONN_OPEN;
        s_rl.ws_hdr = 0;
        ws_flush_tx ( );
        return 1;
    }
    if ( s_rl.conn != CONN_OPEN ) return 1;
    switch ( s_rl.ws_hdr ) {
        case 0:
            s_rl.ws_fin = ( b & 0x80 ) != 0;
            s_rl.ws_fop = b & 0x0f;
            if ( s_rl.ws_fop == 1 || s_rl.ws_fop == 2 ) {     /* nová zpráva */
                s_rl.ws_mop = s_rl.ws_fop;
                s_rl.rx_len = 0;
                s_rl.rx_skip = 0;
            }
            s_rl.ws_hdr = 1;
            return 1;
        case 1:
            if ( b & 0x80 ) return 0;       /* maskovaný rámec od serveru: chyba protokolu */
            b &= 0x7f;
            s_rl.ws_got = 0;
            if ( b == 126 ) {
                s_rl.ws_hdr = 2;
                return 1;
            }
            if ( b == 127 ) return 0;       /* 64bitová délka: relay posílá jen krátké zprávy */
            s_rl.ws_need = b;
            s_rl.ws_hdr = 4;
            break;
        case 2:
            s_rl.ws_need = (uint16_t) ( b << 8 );
            s_rl.ws_hdr = 3;
            return 1;
        case 3:
            s_rl.ws_need |= b;
            s_rl.ws_hdr = 4;
            break;
        default:
            if ( s_rl.ws_fop >= 8 ) {
                if ( s_rl.ws_got < sizeof ( s_rl.ws_ctl ) ) s_rl.ws_ctl[s_rl.ws_got] = b;
            } else if ( s_rl.ws_mop == 1 && !s_rl.rx_skip ) {
                if ( s_rl.rx_len < NG_LINE_MAX - 1 ) s_rl.rx_line[s_rl.rx_len++] = (char) b;
                else s_rl.rx_skip = 1;
            }
            s_rl.ws_got++;
            break;
    }
    if ( s_rl.ws_got < s_rl.ws_need ) return 1;
    /* konec rámce */
    s_rl.ws_hdr = 0;
    if ( s_rl.ws_fop == 9 ) {                                   /* ping -> pong se stejnými daty */
        ws_send_frame ( 10, s_rl.ws_ctl, s_rl.ws_got < sizeof ( s_rl.ws_ctl ) ? s_rl.ws_got : sizeof ( s_rl.ws_ctl ) );
    } else if ( s_rl.ws_fop == 8 ) {                            /* close: odpovědět a zavřít */
        ws_send_frame ( 8, s_rl.ws_ctl, s_rl.ws_got >= 2 ? 2 : 0 );
        return 0;
    } else if ( s_rl.ws_fop <= 2 && s_rl.ws_fin ) {             /* celá zpráva */
        if ( s_rl.ws_mop == 1 && !s_rl.rx_skip && s_rl.rx_len ) {
            s_rl.rx_line[s_rl.rx_len] = 0;
            handle_line ( s_rl.rx_line );
        }
        s_rl.rx_len = 0;
        s_rl.rx_skip = 0;
    }
    return 1;
}


/**
 * @brief relay_recv s daty: `tcp_recved` celého pbuf, pak bajty (WebSocket nebo řádky).
 * @param data Bajty.
 * @param len Počet.
 */
static void relay_recv ( const uint8_t *data, uint32_t len ) {
    uc3_037_pcb_recved ( &s_rl.pcb, len );
    for ( uint32_t i = 0; i < len; i++ ) {
        char c = (char) data[i];
        if ( !s_net.relay_tcp ) {
            if ( !ws_byte ( (uint8_t) c ) ) {   /* konec spojení (odmítnutí, close, chyba rámce) */
                relay_drop ( );
                return;
            }
        } else if ( c == '\n' ) {
            if ( !s_rl.rx_skip && s_rl.rx_len ) {
                s_rl.rx_line[s_rl.rx_len] = 0;
                handle_line ( s_rl.rx_line );
            }
            s_rl.rx_len = 0;
            s_rl.rx_skip = 0;
        } else if ( c != '\r' && !s_rl.rx_skip ) {
            if ( s_rl.rx_len < NG_LINE_MAX - 1 ) s_rl.rx_line[s_rl.rx_len++] = c;
            else s_rl.rx_skip = 1;
        }
    }
    /* konec tcp_input: tcp_output */
    uc3_037_pcb_output ( &s_rl.pcb );
}


/** @brief relay_connected: Upgrade (WebSocket), nebo odeslání nasbíraných řádků (TCP). */
static void relay_connected ( void ) {
    if ( !s_net.relay_tcp ) {
        /* požadavek Upgrade; klíč Sec-WebSocket-Key = 16 náhodných bajtů v base64 (Accept se neověřuje) */
        static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        char key[25], req[400];
        uint8_t raw[18];
        int i, o = 0, n;
        uint16_t port = port_of_transport ( );
        for ( i = 0; i < 16; i++ ) raw[i] = (uint8_t) rnd ( );
        raw[16] = raw[17] = 0;
        for ( i = 0; i < 16; i += 3 ) {
            uint32_t v = ( (uint32_t) raw[i] << 16 ) | ( (uint32_t) raw[i + 1] << 8 ) | raw[i + 2];
            key[o++] = b64[( v >> 18 ) & 63];
            key[o++] = b64[( v >> 12 ) & 63];
            key[o++] = b64[( v >> 6 ) & 63];
            key[o++] = b64[v & 63];
        }
        key[22] = '=';
        key[23] = '=';
        key[24] = 0;
        if ( port == 80 )
            n = sprintf ( req, "GET %s HTTP/1.1\r\nHost: %s\r\n", s_rl.ws_path, s_net.relay_host );
        else
            n = sprintf ( req, "GET %s HTTP/1.1\r\nHost: %s:%u\r\n", s_rl.ws_path, s_net.relay_host, (unsigned) port );
        /* User-Agent: odchylka, karta posílá "Unicard" (rozhodnutí O11) */
        n += sprintf ( &req[n], "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
                       "Sec-WebSocket-Version: 13\r\nUser-Agent: Unicard (mz800emu)\r\n\r\n", key );
        s_rl.conn = CONN_HANDSHAKE;
        ws_reset ( );
        if ( !relay_put ( req, n ) ) {
            uc3_037_pcb_abort ( &s_rl.pcb );
            relay_close ( );
            link_lost ( );
        }
        return;
    }
    s_rl.conn = CONN_OPEN;
    if ( s_rl.tx_len ) {
        relay_write ( s_rl.tx_buf, s_rl.tx_len );
        s_rl.tx_len = 0;
    }
}


/** @brief relay_connect: tcp_new a tcp_connect na adresu relay. @return 1 = SYN odešel, 0 = chyba. */
static int relay_connect ( void ) {
    s_rl.conn = CONN_CONNECTING;
    if ( uc3_037_pcb_connect ( &s_rl.pcb, s_net.relay_addr, port_of_transport ( ) ) ) {
        relay_close ( );
        return 0;
    }
    return 1;
}


void uc3_037_netgame_dns_found ( const uint8_t *addr ) {
    if ( s_rl.conn != CONN_RESOLVING ) return;      /* mezitím zrušeno */
    if ( !addr ) {
        s_rl.conn = CONN_NONE;
        link_lost ( );
        return;
    }
    memcpy ( s_net.relay_addr, addr, 4 );
    if ( !relay_connect ( ) ) link_lost ( );
}


/**
 * @brief relay_open: otevření spojení s relay.
 * @param path Cesta URL pro WebSocket (místnost).
 * @return 1 = probíhá, 0 = chyba.
 */
static int relay_open ( const char *path ) {
    relay_close ( );
    if ( s_net.relay_tcp ) return relay_connect ( );
    uint8_t a[4];
    strncpy ( s_rl.ws_path, path, sizeof ( s_rl.ws_path ) - 1 );
    s_rl.ws_path[sizeof ( s_rl.ws_path ) - 1] = 0;
    s_rl.conn = CONN_RESOLVING;
    int r = uc3_037_dns_gethostbyname ( s_net.relay_host, a, UC3_037_DNS_OWNER_NET );
    if ( r == 0 ) {
        memcpy ( s_net.relay_addr, a, 4 );
        return relay_connect ( );
    }
    if ( r != 1 ) {
        s_rl.conn = CONN_NONE;
        return 0;
    }
    return 1;
}


/**
 * @brief relay_send: jeden JSON řádek; při navazování se uloží do tx_buf.
 * @param line Řádek bez konce.
 * @return 1 odesláno nebo uloženo, 0 ne.
 */
static int relay_send ( const char *line ) {
    int len = (int) strlen ( line );
    if ( s_rl.conn != CONN_NONE && s_rl.conn != CONN_OPEN ) {
        if ( s_rl.tx_len + len + 1 > NG_LINE_MAX ) return 0;
        memcpy ( &s_rl.tx_buf[s_rl.tx_len], line, (size_t) len );
        s_rl.tx_buf[s_rl.tx_len + len] = '\n';
        s_rl.tx_len += len + 1;
        return 1;
    }
    if ( s_rl.conn != CONN_OPEN || len >= NG_LINE_MAX ) return 0;
    if ( !s_net.relay_tcp ) return ws_send_frame ( 1, (const uint8_t *) line, len );
    /* řádek i s '\n' jedním tcp_write = jeden pbuf */
    char buf[NG_LINE_MAX + 1];
    memcpy ( buf, line, (size_t) len );
    buf[len] = '\n';
    return relay_write ( buf, len + 1 );
}


/** @brief relay_leave: poslední zpráva, u WebSocketu rámec close 1000, pak zavřít. */
static void relay_leave ( void ) {
    relay_send ( "{\"op\":\"leave\"}" );
    if ( !s_net.relay_tcp && s_rl.conn == CONN_OPEN ) {
        static const uint8_t normal[2] = { 0x03, 0xe8 };   /* 1000: normální zavření */
        ws_send_frame ( 8, normal, 2 );
    }
    relay_close ( );
}


/* ------------------------------------------------------------------------
 * Stav
 * ------------------------------------------------------------------------ */

int uc3_037_netgame_relay_set ( void ) {
    if ( s_net.relay_tcp ) return !uc3_037_ip_is_zero ( s_net.relay_addr );
    return s_net.relay_host[0] != 0;
}


/** @brief linked: PHY_ETH_OK (karta ho má vždy), relay nastavená, rozhraní nahoře. @return 1 ano. */
static int linked ( void ) {
    return uc3_037_netgame_relay_set ( ) && s_net.link;
}


/** @brief frames_clear. */
static void frames_clear ( void ) {
    s_ng.base = 0;
    memset ( s_ng.have, 0, sizeof ( s_ng.have ) );
    memset ( s_ng.data, 0, sizeof ( s_ng.data ) );
}


/** @brief link_lost: v místnosti stav DROPPED, čekající příkaz chyba 9. */
static void link_lost ( void ) {
    if ( s_ng.state >= stINROOM && s_ng.state != stDROPPED ) s_ng.state = stDROPPED;
    s_ng.started = 0;
    if ( s_ng.pending_cmd ) {
        s_ng.pending_err = NET_ERR_NOLINK;
        s_ng.pending_done = 1;
    }
}


/**
 * @brief store_input: vstup slotu pro snímek (jen v okně).
 * @param frame Snímek.
 * @param slot Slot.
 * @param hex Data v hex.
 */
static void store_input ( uint32_t frame, int slot, const char *hex ) {
    uint32_t idx;
    if ( slot < 0 || slot >= MAX_SLOTS ) return;
    if ( frame < s_ng.base || frame >= s_ng.base + FRAMES ) return;
    idx = frame % FRAMES;
    hex_decode ( hex, s_ng.data[idx][slot], MAX_BYTES );
    s_ng.have[idx] |= (uint8_t) ( 1 << slot );
}


/** @brief handle_line: zpráva od relay. @param l JSON řádek. */
static void handle_line ( const char *l ) {
    char op[16];
    json_str ( l, "op", op, sizeof ( op ) );

    if ( !strcmp ( op, "room" ) ) {
        int slot = (int) json_int ( l, "slot", -1 );
        char hex[2 * SETTINGS_LEN + 1];
        json_str ( l, "code", s_ng.code, sizeof ( s_ng.code ) );
        s_ng.slots = (uint8_t) json_int ( l, "slots", s_ng.slots );
        s_ng.nbytes = (uint8_t) json_int ( l, "bytes", s_ng.nbytes );
        if ( s_ng.slots < 1 || s_ng.slots > MAX_SLOTS ) s_ng.slots = MAX_SLOTS;
        if ( s_ng.nbytes < 1 || s_ng.nbytes > MAX_BYTES ) s_ng.nbytes = 1;
        if ( json_str ( l, "settings", hex, sizeof ( hex ) ) ) s_ng.settings_len = (uint8_t) hex_decode ( hex, s_ng.settings, SETTINGS_LEN );
        if ( json_bool ( l, "spectator" ) || slot < 0 ) {
            s_ng.slot = 0xff;
            s_ng.state = stSPECTATOR;
        } else {
            s_ng.slot = (uint8_t) slot;
            s_ng.state = stINROOM;
        }
        s_ng.members = 1;
        s_ng.ready_mask = 0;
        s_ng.started = 0;
        s_ng.full_mask = 0;
        frames_clear ( );
        if ( s_ng.pending_cmd == cmdNETCREATE ) {
            memcpy ( s_ng.pending_out, s_ng.code, 4 );
            s_ng.pending_out[4] = 0x0d;
            s_ng.pending_out[5] = s_ng.slot;
            s_ng.pending_len = 6;
            s_ng.pending_done = 1;
        } else if ( s_ng.pending_cmd == cmdNETJOIN ) {
            s_ng.pending_out[0] = s_ng.slot;
            s_ng.pending_out[1] = s_ng.slots;
            s_ng.pending_out[2] = s_ng.nbytes;
            s_ng.pending_out[3] = s_ng.settings_len;
            memcpy ( &s_ng.pending_out[4], s_ng.settings, SETTINGS_LEN );
            s_ng.pending_len = 4 + SETTINGS_LEN;
            s_ng.pending_done = 1;
        }
    } else if ( !strcmp ( op, "members" ) ) {
        s_ng.members = (uint8_t) json_int ( l, "count", s_ng.members );
        s_ng.ready_mask = (uint8_t) json_int ( l, "ready", s_ng.ready_mask );
    } else if ( !strcmp ( op, "start" ) ) {
        s_ng.seed = (uint16_t) json_int ( l, "seed", 0 );
        s_ng.start_frame = (uint16_t) json_int ( l, "frame", 0 );
        s_ng.started = 1;
        s_ng.full_mask = (uint8_t) json_int ( l, "mask", ( 1 << s_ng.slots ) - 1 );
        if ( s_ng.state != stSPECTATOR ) s_ng.state = stRUNNING;
        frames_clear ( );
        s_ng.base = s_ng.start_frame;
    } else if ( !strcmp ( op, "input" ) ) {
        char hex[2 * MAX_BYTES + 1];
        json_str ( l, "data", hex, sizeof ( hex ) );
        store_input ( (uint32_t) json_int ( l, "frame", 0 ), (int) json_int ( l, "slot", -1 ), hex );
    } else if ( !strcmp ( op, "desync" ) ) {
        s_ng.state = stDESYNC;
    } else if ( !strcmp ( op, "dropped" ) ) {
        s_ng.state = stDROPPED;
        s_ng.started = 0;
    } else if ( !strcmp ( op, "msg" ) ) {
        if ( (uint8_t) ( s_ng.msg_head - s_ng.msg_tail ) < MSG_QUEUE ) {
            char hex[2 * MSG_LEN + 1];
            st_NETMSG *m = &s_ng.msgs[s_ng.msg_head % MSG_QUEUE];
            json_str ( l, "data", hex, sizeof ( hex ) );
            m->from = (uint8_t) json_int ( l, "from", 0xff );
            memset ( m->data, 0, MSG_LEN );
            m->len = (uint8_t) hex_decode ( hex, m->data, MSG_LEN );
            s_ng.msg_head++;
        }
    } else if ( !strcmp ( op, "error" ) ) {
        s_ng.last_error = (uint8_t) json_int ( l, "code", NET_ERR_PARAM );
        if ( s_ng.pending_cmd ) {
            s_ng.pending_err = s_ng.last_error;
            s_ng.pending_done = 1;
        }
    }
}


/**
 * @brief avail_frame: nejvyšší snímek se vstupy všech hrajících slotů (i všech předchozích).
 *
 * Posouvá začátek okna (`base`) a uvolňuje místo pro nové snímky.
 * @return Snímek, 0FFFFh = žádný.
 */
static uint32_t avail_frame ( void ) {
    uint8_t full = s_ng.full_mask ? s_ng.full_mask : (uint8_t) ( ( 1 << s_ng.slots ) - 1 );
    while ( s_ng.base < 0xffff && ( s_ng.have[s_ng.base % FRAMES] & full ) == full ) {
        uint32_t next = s_ng.base + 1;
        s_ng.have[( next + FRAMES - 1 ) % FRAMES] = 0;   /* místo, které vstupuje do okna, je volné */
        s_ng.base = next;
    }
    return s_ng.base ? s_ng.base - 1 : 0xffff;
}


/** @brief Stav NET po zapnutí a po resetu MZ (memset `net`, 4 sloty, 1 bajt). */
static void net_clear ( void ) {
    memset ( &s_ng, 0, sizeof ( s_ng ) );
    s_ng.slots = MAX_SLOTS;
    s_ng.nbytes = 1;
}


/* ------------------------------------------------------------------------
 * Rozhraní pro síťovou část modulu
 * ------------------------------------------------------------------------ */

void uc3_037_netgame_power_on ( void ) {
    if ( s_rl.pcb.id ) {
        if ( s_rl_orphan && ( s_rl_orphan != s_rl.pcb.id ) ) unicard_net_host_tcp_abort ( s_rl_orphan );
        s_rl_orphan = s_rl.pcb.id;
    }
    /* emuNET_init: pcb = NULL bez zavírání (paměť karty po zapnutí) */
    memset ( &s_rl, 0, sizeof ( s_rl ) );
    uc3_037_pcb_init ( &s_rl.pcb );
    s_rl.rnd_state = 0x9E3779B9;
    s_rl.conn = CONN_NONE;
    ws_reset ( );
    net_clear ( );
}


void uc3_037_netgame_mz_reset ( void ) {
    relay_close ( );
    net_clear ( );
}


void uc3_037_netgame_detach ( void ) {
    if ( s_rl.pcb.id ) unicard_net_host_tcp_abort ( s_rl.pcb.id );
    if ( s_rl_orphan && ( s_rl_orphan != s_rl.pcb.id ) ) unicard_net_host_tcp_abort ( s_rl_orphan );
    s_rl_orphan = 0;
    s_rl.pcb.id = 0;
}


void uc3_037_netgame_verify ( int check_host ) {
    if ( s_rl_orphan ) {
        if ( s_rl_orphan != s_rl.pcb.id ) unicard_net_host_tcp_abort ( s_rl_orphan );
        s_rl_orphan = 0;
    }
    /* pravidlo výpadku: spojení, které hostitel nezná, padá jako po RST */
    if ( check_host && ( uc3_037_pcb_check_host ( &s_rl.pcb ) == UC3_037_PCB_EV_ERROR ) ) relay_err ( );
}


void uc3_037_netgame_on_fact ( const st_UNICARD_NET_FACT *f ) {
    switch ( uc3_037_pcb_on_fact ( &s_rl.pcb, f ) ) {
        case UC3_037_PCB_EV_CONNECTED:
            relay_connected ( );
            break;
        case UC3_037_PCB_EV_ERROR:
            relay_err ( );
            break;
        case UC3_037_PCB_EV_DATA:
            relay_recv ( f->data, f->len );
            break;
        case UC3_037_PCB_EV_PEER_CLOSED:
            /* relay_recv s p == NULL: relay zavřela spojení */
            relay_drop ( );
            break;
        default:
            break;
    }
}


void uc3_037_netgame_slow_tick ( uint64_t t ) {
    if ( uc3_037_pcb_slow_tick ( &s_rl.pcb, t ) == UC3_037_PCB_EV_ERROR ) relay_err ( );
}


void uc3_037_netgame_addr_changed ( const uint8_t old_ip[4] ) {
    if ( uc3_037_pcb_addr_changed ( &s_rl.pcb, old_ip ) == UC3_037_PCB_EV_ERROR ) relay_err ( );
}


void uc3_037_netgame_poll ( void ) {
    if ( s_ng.pending_cmd && !s_ng.pending_done && ( local_time ( ) - s_ng.pending_t0 ) > PENDING_TIMEOUT ) {
        relay_close ( );
        link_lost ( );
    }
}


/* ------------------------------------------------------------------------
 * Příkazy (rozhraní pro repozitář)
 * ------------------------------------------------------------------------ */

const char* uc3_037_net_param_format ( uint8_t cmd ) {
    switch ( cmd ) {
        case cmdNETCREATE: return "BBBBBBBBBBBBBBBBBBBBBBB";   /* game, build, slots, bytes, len, 16 B nastavení */
        case cmdNETJOIN: return "BBBBS";                        /* game, build, kód */
        case cmdNETREADY: return "B";
        case cmdNETSEND: return "BBBBBB";                       /* snímek, 4 B vstup */
        case cmdNETPOLL: return "BB";
        case cmdNETHASH: return "BBBB";
        case cmdNETMSG: return "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB";   /* komu, délka, 32 B */
        default: return "";
    }
}


/**
 * @brief start_pending: otevřít spojení s relay, poslat řádek, čekat na odpověď.
 * @param cmd Příkaz (NETCREATE, NETJOIN).
 * @param line JSON řádek.
 * @param path Cesta URL (WebSocket).
 * @return -1 = čeká, NET_ERR_NOLINK = spojení nejde otevřít.
 */
static int start_pending ( uint8_t cmd, const char *line, const char *path ) {
    if ( !relay_open ( path ) ) {
        s_ng.last_error = NET_ERR_NOLINK;
        return NET_ERR_NOLINK;
    }
    relay_send ( line );
    s_ng.pending_cmd = cmd;
    s_ng.pending_done = 0;
    s_ng.pending_err = 0;
    s_ng.pending_len = 0;
    s_ng.pending_t0 = local_time ( );
    return -1;
}


int uc3_037_net_exec ( uint8_t cmd, const uint8_t *p, uint8_t *out, int *out_len ) {
    char line[NG_LINE_MAX];
    *out_len = 0;
    uc3_037_net_sync ( );

    switch ( cmd ) {
        case cmdNETSTATUS:
        {
            uint32_t av = ( s_ng.state == stRUNNING || s_ng.state == stSPECTATOR ) ? avail_frame ( ) : 0xffff;
            out[0] = linked ( ) ? s_ng.state : (uint8_t) stNOLINK;
            if ( linked ( ) && s_ng.state == stNOLINK ) out[0] = stREADY;
            out[1] = s_ng.slot;
            out[2] = s_ng.members;
            out[3] = s_ng.ready_mask;
            out[4] = 0;     /* rtt / 10 ms: karta neměří */
            out[5] = ( av == 0xffff ) ? 0 : (uint8_t) ( ( av + 1 > s_ng.start_frame ) ? ( av + 1 - s_ng.start_frame ) & 0xff : 0 );
            out[6] = (uint8_t) ( s_ng.msg_head - s_ng.msg_tail );
            out[7] = s_ng.last_error;
            *out_len = 8;
            return 0;
        }

        case cmdNETCREATE:
        {
            char hex[2 * SETTINGS_LEN + 1], path[48];
            int len = p[6] > SETTINGS_LEN ? SETTINGS_LEN : p[6];
            if ( !linked ( ) ) {
                s_ng.last_error = NET_ERR_NOLINK;
                return NET_ERR_NOLINK;
            }
            if ( p[4] < 1 || p[4] > MAX_SLOTS || p[5] < 1 || p[5] > MAX_BYTES ) return NET_ERR_PARAM;
            hex_encode ( &p[7], len, hex );
            snprintf ( line, sizeof ( line ), "{\"op\":\"create\",\"game\":%u,\"build\":%u,\"slots\":%u,\"bytes\":%u,\"settings\":\"%s\"}",
                       (unsigned) ( p[0] | ( p[1] << 8 ) ), (unsigned) ( p[2] | ( p[3] << 8 ) ), (unsigned) p[4], (unsigned) p[5], hex );
            snprintf ( path, sizeof ( path ), "/net?game=%u&create=1", (unsigned) ( p[0] | ( p[1] << 8 ) ) );
            return start_pending ( cmd, line, path );
        }

        case cmdNETJOIN:
        {
            char code[8], path[48];
            const char *s = (const char *) &p[4];
            int i;
            if ( !linked ( ) ) {
                s_ng.last_error = NET_ERR_NOLINK;
                return NET_ERR_NOLINK;
            }
            /* kód místnosti: jen písmena a číslice, ať se nerozbije JSON */
            for ( i = 0; s[i] && i < (int) sizeof ( code ) - 1; i++ ) {
                char c = s[i];
                if ( !( ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) ) ) return NET_ERR_PARAM;
                code[i] = c;
            }
            code[i] = 0;
            snprintf ( line, sizeof ( line ), "{\"op\":\"join\",\"game\":%u,\"build\":%u,\"code\":\"%s\"}",
                       (unsigned) ( p[0] | ( p[1] << 8 ) ), (unsigned) ( p[2] | ( p[3] << 8 ) ), code );
            snprintf ( path, sizeof ( path ), "/net?game=%u&code=%s", (unsigned) ( p[0] | ( p[1] << 8 ) ), code );
            return start_pending ( cmd, line, path );
        }

        case cmdNETLEAVE:
            if ( s_ng.state < stINROOM ) return NET_ERR_NOROOM;
            relay_leave ( );
            s_ng.state = linked ( ) ? stREADY : stNOLINK;
            s_ng.started = 0;
            s_ng.members = 0;
            s_ng.ready_mask = 0;
            s_ng.full_mask = 0;
            return 0;

        case cmdNETREADY:
            if ( s_ng.state != stINROOM && s_ng.state != stRUNNING ) return NET_ERR_NOROOM;
            snprintf ( line, sizeof ( line ), "{\"op\":\"ready\",\"ready\":%u}", p[0] ? 1u : 0u );
            relay_send ( line );
            if ( s_ng.started ) {
                out[0] = (uint8_t) s_ng.seed;
                out[1] = (uint8_t) ( s_ng.seed >> 8 );
                out[2] = (uint8_t) s_ng.start_frame;
                out[3] = (uint8_t) ( s_ng.start_frame >> 8 );
            } else {
                memset ( out, 0xff, 4 );
            }
            *out_len = 4;
            return 0;

        case cmdNETSEND:
        {
            uint32_t frame = (uint32_t) ( p[0] | ( p[1] << 8 ) );
            char hex[2 * MAX_BYTES + 1];
            if ( s_ng.state != stRUNNING ) return NET_ERR_NOROOM;
            hex_encode ( &p[2], s_ng.nbytes, hex );
            store_input ( frame, s_ng.slot, hex );
            snprintf ( line, sizeof ( line ), "{\"op\":\"input\",\"frame\":%u,\"data\":\"%s\"}", (unsigned) frame, hex );
            return relay_send ( line ) ? 0 : NET_ERR_FULL;
        }

        case cmdNETPOLL:
        {
            uint32_t frame = (uint32_t) ( p[0] | ( p[1] << 8 ) ), av;
            int s;
            if ( s_ng.state != stRUNNING && s_ng.state != stSPECTATOR ) return NET_ERR_NOROOM;
            av = avail_frame ( );
            out[0] = (uint8_t) av;
            out[1] = (uint8_t) ( av >> 8 );
            memset ( &out[2], 0, MAX_SLOTS * MAX_BYTES );
            if ( av != 0xffff && frame <= av && frame + FRAMES > s_ng.base )
                for ( s = 0; s < s_ng.slots; s++ ) memcpy ( &out[2 + s * s_ng.nbytes], s_ng.data[frame % FRAMES][s], s_ng.nbytes );
            *out_len = 2 + s_ng.slots * s_ng.nbytes;
            return 0;
        }

        case cmdNETHASH:
            if ( s_ng.state != stRUNNING ) return NET_ERR_NOROOM;
            snprintf ( line, sizeof ( line ), "{\"op\":\"hash\",\"frame\":%u,\"hash\":%u}",
                       (unsigned) ( p[0] | ( p[1] << 8 ) ), (unsigned) ( p[2] | ( p[3] << 8 ) ) );
            relay_send ( line );
            return 0;

        case cmdNETMSG:
        {
            char hex[2 * MSG_LEN + 1];
            int len = p[1] > MSG_LEN ? MSG_LEN : p[1];
            if ( s_ng.state < stINROOM ) return NET_ERR_NOROOM;
            hex_encode ( &p[2], len, hex );
            snprintf ( line, sizeof ( line ), "{\"op\":\"msg\",\"to\":%d,\"data\":\"%s\"}", p[0] == 0xff ? -1 : (int) p[0], hex );
            relay_send ( line );
            return 0;
        }

        case cmdNETRECV:
            memset ( out, 0, 2 + MSG_LEN );
            if ( s_ng.msg_head != s_ng.msg_tail ) {
                st_NETMSG *m = &s_ng.msgs[s_ng.msg_tail % MSG_QUEUE];
                out[0] = m->from;
                out[1] = m->len;
                memcpy ( &out[2], m->data, MSG_LEN );
                s_ng.msg_tail++;
            } else {
                out[0] = 0xff;
            }
            *out_len = 2 + MSG_LEN;
            return 0;
    }
    return NET_ERR_PARAM;
}


int uc3_037_net_async_poll ( uint8_t *out, int *out_len ) {
    uc3_037_net_sync ( );
    *out_len = 0;
    if ( !s_ng.pending_cmd ) return 1;
    if ( !s_ng.pending_done ) return 0;
    s_ng.pending_cmd = 0;
    if ( s_ng.pending_err ) return s_ng.pending_err;
    memcpy ( out, s_ng.pending_out, (size_t) s_ng.pending_len );
    *out_len = s_ng.pending_len;
    return 1;
}


void uc3_037_net_cancel ( void ) {
    s_ng.pending_cmd = 0;
    s_ng.pending_done = 0;
}


/* ------------------------------------------------------------------------
 * Stav pro snapshot
 * ------------------------------------------------------------------------ */

void uc3_037_netgame_state_save ( GByteArray *out ) {
    unicard_state_put_u8 ( out, s_rl.conn );
    unicard_state_put_bytes ( out, s_rl.ws_path, sizeof ( s_rl.ws_path ) );
    unicard_state_put_u8 ( out, s_rl.ws_hdr );
    unicard_state_put_u8 ( out, s_rl.ws_fin );
    unicard_state_put_u8 ( out, s_rl.ws_fop );
    unicard_state_put_u8 ( out, s_rl.ws_mop );
    unicard_state_put_u16 ( out, s_rl.ws_need );
    unicard_state_put_u16 ( out, s_rl.ws_got );
    unicard_state_put_bytes ( out, s_rl.ws_ctl, sizeof ( s_rl.ws_ctl ) );
    unicard_state_put_bytes ( out, s_rl.ws_status, sizeof ( s_rl.ws_status ) );
    unicard_state_put_u8 ( out, s_rl.ws_status_n );
    unicard_state_put_u32 ( out, s_rl.ws_tail );
    unicard_state_put_u32 ( out, s_rl.rnd_state );
    unicard_state_put_u16 ( out, (uint16_t) s_rl.tx_len );
    unicard_state_put_bytes ( out, s_rl.tx_buf, sizeof ( s_rl.tx_buf ) );
    unicard_state_put_u16 ( out, (uint16_t) s_rl.rx_len );
    unicard_state_put_bytes ( out, s_rl.rx_line, sizeof ( s_rl.rx_line ) );
    unicard_state_put_u8 ( out, s_rl.rx_skip );
    uc3_037_pcb_state_save ( &s_rl.pcb, out );

    unicard_state_put_u8 ( out, s_ng.state );
    unicard_state_put_u8 ( out, s_ng.slot );
    unicard_state_put_u8 ( out, s_ng.members );
    unicard_state_put_u8 ( out, s_ng.ready_mask );
    unicard_state_put_u8 ( out, s_ng.last_error );
    unicard_state_put_u8 ( out, s_ng.slots );
    unicard_state_put_u8 ( out, s_ng.nbytes );
    unicard_state_put_u8 ( out, s_ng.full_mask );
    unicard_state_put_bytes ( out, s_ng.settings, SETTINGS_LEN );
    unicard_state_put_u8 ( out, s_ng.settings_len );
    unicard_state_put_u16 ( out, s_ng.seed );
    unicard_state_put_u16 ( out, s_ng.start_frame );
    unicard_state_put_u8 ( out, s_ng.started );
    unicard_state_put_bytes ( out, s_ng.code, sizeof ( s_ng.code ) );
    unicard_state_put_u32 ( out, s_ng.base );
    unicard_state_put_bytes ( out, s_ng.have, sizeof ( s_ng.have ) );
    unicard_state_put_bytes ( out, s_ng.data, sizeof ( s_ng.data ) );
    for ( int i = 0; i < MSG_QUEUE; i++ ) {
        unicard_state_put_u8 ( out, s_ng.msgs[i].from );
        unicard_state_put_u8 ( out, s_ng.msgs[i].len );
        unicard_state_put_bytes ( out, s_ng.msgs[i].data, MSG_LEN );
    }
    unicard_state_put_u8 ( out, s_ng.msg_head );
    unicard_state_put_u8 ( out, s_ng.msg_tail );
    unicard_state_put_u8 ( out, s_ng.pending_cmd );
    unicard_state_put_u8 ( out, s_ng.pending_done );
    unicard_state_put_u8 ( out, s_ng.pending_err );
    unicard_state_put_bytes ( out, s_ng.pending_out, sizeof ( s_ng.pending_out ) );
    unicard_state_put_u8 ( out, (uint8_t) s_ng.pending_len );
    unicard_state_put_u32 ( out, s_ng.pending_t0 );
}


/**
 * @brief Kontrola fronty zpráv NETRECV načtené ze stavu.
 * @return 1 = délky všech zpráv jsou nejvýš MSG_LEN, 0 = poškozený nebo cizí stav.
 */
static int msgs_valid ( void ) {
    for ( int i = 0; i < MSG_QUEUE; i++ ) {
        if ( s_ng.msgs[i].len > MSG_LEN ) return 0;
    }
    return 1;
}


void uc3_037_netgame_state_load ( st_UNICARD_STATE_R *r ) {
    s_rl.conn = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, s_rl.ws_path, sizeof ( s_rl.ws_path ) );
    s_rl.ws_path[sizeof ( s_rl.ws_path ) - 1] = 0;
    s_rl.ws_hdr = unicard_state_get_u8 ( r );
    s_rl.ws_fin = unicard_state_get_u8 ( r );
    s_rl.ws_fop = unicard_state_get_u8 ( r );
    s_rl.ws_mop = unicard_state_get_u8 ( r );
    s_rl.ws_need = unicard_state_get_u16 ( r );
    s_rl.ws_got = unicard_state_get_u16 ( r );
    unicard_state_get_bytes ( r, s_rl.ws_ctl, sizeof ( s_rl.ws_ctl ) );
    unicard_state_get_bytes ( r, s_rl.ws_status, sizeof ( s_rl.ws_status ) );
    s_rl.ws_status_n = unicard_state_get_u8 ( r );
    s_rl.ws_tail = unicard_state_get_u32 ( r );
    s_rl.rnd_state = unicard_state_get_u32 ( r );
    s_rl.tx_len = unicard_state_get_u16 ( r );
    unicard_state_get_bytes ( r, s_rl.tx_buf, sizeof ( s_rl.tx_buf ) );
    s_rl.rx_len = unicard_state_get_u16 ( r );
    unicard_state_get_bytes ( r, s_rl.rx_line, sizeof ( s_rl.rx_line ) );
    s_rl.rx_skip = unicard_state_get_u8 ( r );
    uc3_037_pcb_state_load ( &s_rl.pcb, r );
    if ( ( s_rl.conn > CONN_OPEN ) || ( s_rl.tx_len >= NG_LINE_MAX ) || ( s_rl.rx_len >= NG_LINE_MAX )
         || ( s_rl.ws_status_n >= sizeof ( s_rl.ws_status ) ) ) {
        r->err = 1;
        s_rl.conn = CONN_NONE;
        s_rl.tx_len = 0;
        s_rl.rx_len = 0;
        s_rl.ws_status_n = 0;
    }

    s_ng.state = unicard_state_get_u8 ( r );
    s_ng.slot = unicard_state_get_u8 ( r );
    s_ng.members = unicard_state_get_u8 ( r );
    s_ng.ready_mask = unicard_state_get_u8 ( r );
    s_ng.last_error = unicard_state_get_u8 ( r );
    s_ng.slots = unicard_state_get_u8 ( r );
    s_ng.nbytes = unicard_state_get_u8 ( r );
    s_ng.full_mask = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, s_ng.settings, SETTINGS_LEN );
    s_ng.settings_len = unicard_state_get_u8 ( r );
    s_ng.seed = unicard_state_get_u16 ( r );
    s_ng.start_frame = unicard_state_get_u16 ( r );
    s_ng.started = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, s_ng.code, sizeof ( s_ng.code ) );
    s_ng.code[sizeof ( s_ng.code ) - 1] = 0;
    s_ng.base = unicard_state_get_u32 ( r );
    unicard_state_get_bytes ( r, s_ng.have, sizeof ( s_ng.have ) );
    unicard_state_get_bytes ( r, s_ng.data, sizeof ( s_ng.data ) );
    for ( int i = 0; i < MSG_QUEUE; i++ ) {
        s_ng.msgs[i].from = unicard_state_get_u8 ( r );
        s_ng.msgs[i].len = unicard_state_get_u8 ( r );
        unicard_state_get_bytes ( r, s_ng.msgs[i].data, MSG_LEN );
    }
    s_ng.msg_head = unicard_state_get_u8 ( r );
    s_ng.msg_tail = unicard_state_get_u8 ( r );
    s_ng.pending_cmd = unicard_state_get_u8 ( r );
    s_ng.pending_done = unicard_state_get_u8 ( r );
    s_ng.pending_err = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, s_ng.pending_out, sizeof ( s_ng.pending_out ) );
    s_ng.pending_len = unicard_state_get_u8 ( r );
    s_ng.pending_t0 = unicard_state_get_u32 ( r );
    if ( ( s_ng.slots < 1 ) || ( s_ng.slots > MAX_SLOTS ) || ( s_ng.nbytes < 1 ) || ( s_ng.nbytes > MAX_BYTES )
         || ( s_ng.pending_len > (int) sizeof ( s_ng.pending_out ) ) || ( s_ng.settings_len > SETTINGS_LEN )
         || ( (uint8_t) ( s_ng.msg_head - s_ng.msg_tail ) > MSG_QUEUE ) || !msgs_valid ( ) ) {
        r->err = 1;
        net_clear ( );
    }
}
