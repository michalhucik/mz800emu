/**
 * @file test_unicard_uc3_037_net.c
 * @brief Síť modulu firmwaru uc3-0.37 nad vrstvou hostitele (E7b-3) přes porty karty.
 *
 * Očekávané hodnoty jsou podle zdrojáku vydaného firmwaru 0.37 (unicard-mk3b
 * `2feaff1`: main.c, eth_bsp.c, netconf.c, emu_TCP.c, emu_DNS.c) a jeho lwIP
 * (tcp.c tcp_slowtmr, tcp_out.c tcp_write, dhcp.c, netif.c, lwipopts.h):
 *
 *  - linka: první kontrola za 1 s od zapnutí karty, statická adresa hned,
 *    STATUS LINK podle kabelu vrstvy hostitele; NTP s platným pásmem KEPT
 *    (hodiny karty nastavené),
 *  - DHCP s virtuálním serverem (INI `net_dhcp_*`, výchozí 192.168.1.100):
 *    adresa za 1 s po lince (DISCOVER, dvě kontroly ARP po 500 ms), servery
 *    DNS z nabídky; bez serveru statická adresa po pátém DISCOVER (31 s),
 *  - TCP bez linky hned stav 3; cíl, který politika hostitele nepustí, stav 1
 *    a stav 3 po 18 s (SYN bez odpovědi),
 *  - TCP přes echo server na 127.0.0.1: data tam i zpět, přeplnění fronty
 *    odesílání (8 pbuf) karta tiše zahodí a spojení žije; po převzetí
 *    soketem hostitele (fakt TCP_SENT) se fronta uvolní,
 *  - vytažený kabel: spojení zůstane (stav 2), data čekají na opakování
 *    a po zapojení odejdou; bez kabelu spojení s neodeslanými daty padá po
 *    12 opakováních; s DHCP nová adresa po zapojení spojení zruší,
 *  - DNS přes testovací tabulku jmen hostitele, neznámé jméno v režimu
 *    offline stav 3, bez linky dotaz na server neodejde (stav 1, pak 3),
 *  - stav karty (snapshot, krok zpět) nese adresu z DHCP i rozpracovanou
 *    nabídku: obnova s jiným INI `net_dhcp_*` adresu nezmění, nové
 *    nastavení platí až od dalšího DHCP (zapojení kabelu).
 *
 * Čas karty se posouvá počítadlem snímků GDG; fakty vrstvy hostitele se
 * doručují v unicard_net_host_on_frame_boundary(). Testy běží v režimu
 * offline (nastaví ho setUp, ctest také), echo server jen na 127.0.0.1 ve vlákně testu.
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET test_sock_t;
#define TEST_INVALID_SOCK INVALID_SOCKET
#define test_closesocket(s) closesocket(s)
typedef int test_socklen_t;
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
typedef int test_sock_t;
#define TEST_INVALID_SOCK (-1)
#define test_closesocket(s) close(s)
typedef socklen_t test_socklen_t;
#endif

#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_net_host.h"
#include "hw-generic/gdg/gdg.h"
#include "emulator/mzarch/mzarch_platform.h"
#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"


#define P_CMD   0x50
#define P_DATA  0x51

/** @brief Firmware pod testem. */
#define TEST_FW     unicard_fw_find("uc3-0.37")

/** @brief 127.0.0.1 v pořadí hostitele. */
#define LOOPBACK_IP 0x7F000001u

/** @brief Nejdelší čekání na skutečný soket (ms). */
#define WAIT_MS 10000

/** @brief TCPSTATUS bajt 1: stavy emuTCP_state. */
enum { TCP_NONE = 0, TCP_CONNECTING = 1, TCP_CONNECTED = 2, TCP_FAILED = 3, TCP_CLOSED = 4 };

/** @brief Dočasný kořen SD. */
static char *s_root = NULL;


/* --- echo server na 127.0.0.1 --- */

/** @brief Echo server testu: přijme jedno spojení a vrací přijaté bajty, dokud klient nezavře. */
typedef struct {
    test_sock_t ls;     /**< Naslouchající soket. */
    uint16_t port;      /**< Port na 127.0.0.1. */
    GThread *thread;    /**< Vlákno serveru. */
    volatile int got;   /**< Počet přijatých bajtů. */
} st_SRV;


/** @brief Vlákno echo serveru. */
static gpointer srv_thread ( gpointer data ) {
    st_SRV *srv = (st_SRV*) data;
    test_sock_t c = accept ( srv->ls, NULL, NULL );
    if ( c == TEST_INVALID_SOCK ) return NULL;
    char buf[512];
    for (;; ) {
        int n = (int) recv ( c, buf, sizeof ( buf ), 0 );
        if ( n <= 0 ) break;
        srv->got += n;
        send ( c, buf, n, 0 );
    }
    test_closesocket ( c );
    return NULL;
}


/** @brief Spustí echo server na volném portu 127.0.0.1. */
static void srv_start ( st_SRV *srv ) {
    memset ( srv, 0, sizeof ( *srv ) );
    srv->ls = socket ( AF_INET, SOCK_STREAM, IPPROTO_TCP );
    TEST_ASSERT_TRUE ( srv->ls != TEST_INVALID_SOCK );
    struct sockaddr_in sa;
    memset ( &sa, 0, sizeof ( sa ) );
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl ( LOOPBACK_IP );
    TEST_ASSERT_EQUAL_INT ( 0, bind ( srv->ls, (struct sockaddr*) &sa, sizeof ( sa ) ) );
    TEST_ASSERT_EQUAL_INT ( 0, listen ( srv->ls, 1 ) );
    test_socklen_t len = sizeof ( sa );
    TEST_ASSERT_EQUAL_INT ( 0, getsockname ( srv->ls, (struct sockaddr*) &sa, &len ) );
    srv->port = ntohs ( sa.sin_port );
    srv->thread = g_thread_new ( "test-echo", srv_thread, srv );
}


/** @brief Zastaví server (spojení už musí být zavřené). */
static void srv_stop ( st_SRV *srv ) {
    g_thread_join ( srv->thread );
    test_closesocket ( srv->ls );
}


/* --- karta --- */

/** @brief Rekurzivní smazání. @param path Cesta. */
static void rmtree ( const char *path ) {
    if ( g_file_test ( path, G_FILE_TEST_IS_DIR ) ) {
        GDir *d = g_dir_open ( path, 0, NULL );
        if ( d ) {
            const gchar *n;
            while ( ( n = g_dir_read_name ( d ) ) != NULL ) {
                char *c = g_build_filename ( path, n, NULL );
                rmtree ( c );
                g_free ( c );
            }
            g_dir_close ( d );
        }
        g_rmdir ( path );
    } else {
        g_remove ( path );
    }
}


/**
 * @brief Nastaví prvek INI `[UNICARD] <name>` (virtuální server DHCP).
 * @param name Klíč.
 * @param val Hodnota.
 */
static void ini_set ( const char *name, const char *val ) {
    st_CFGMODULE *m = cfgroot_get_module_by_name ( g_cfgmain, "UNICARD" );
    TEST_ASSERT_NOT_NULL ( m );
    st_CFGELEMENT *e = cfgmodule_get_element_by_name ( m, (char*) name );
    TEST_ASSERT_NOT_NULL ( e );
    cfgelement_set_text_value ( e, (char*) val );
}


/**
 * @brief Pravidla sítě: profil `internet` s výjimkou `127.0.0.0/8:*` (dřívější net_allow_loopback) nebo bez ní.
 * @param on 1 = s výjimkou.
 */
static void test_net_loopback ( int on ) {
    st_UNICARD_NET_POLICY_CFG cfg;
    TEST_ASSERT_EQUAL_INT ( 0, unicard_net_policy_cfg_parse ( "internet", on ? UNICARD_NET_LOOPBACK_RULE : "", "", &cfg, NULL ) );
    unicard_net_host_set_policy ( &cfg );
}


void setUp ( void ) {
    if ( TEST_FW == NULL ) TEST_IGNORE_MESSAGE ( "firmware module uc3-0.37 is not in this build" );
    s_root = g_dir_make_tmp ( "mztest-uc3-037-net-XXXXXX", NULL );
    TEST_ASSERT_NOT_NULL ( s_root );
    g_rmdir ( s_root );
    g_mzarch_platform_numeric = 800;
    unicard_set_readonly ( 0 );
    unicard_set_sd_root_dirpath ( s_root );
    unicard_set_sd_min_free_mb ( 0 );       /* zápis na SD nesmí záviset na zaplnění disku hostitele */
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    unicard_set_net_cable ( 1 );
    test_net_loopback ( 1 );
    unicard_net_host_set_offline ( 1 );     /* jako v ctestu i při ručním spuštění */
    unicard_net_host_hosts_clear ( );
    unicard_net_host_on_frame_boundary ( );
    unicard_set_fw ( TEST_FW );
    unicard_set_connected ( UNICARD_CONNECTION_CONNECTED );
    TEST_ASSERT_TRUE ( UNICARD_TEST_IS_CONNECTED );
}


void tearDown ( void ) {
    unicard_set_sd_min_free_mb ( UNICARD_SD_MIN_FREE_MB_DEFAULT );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    unicard_net_host_on_frame_boundary ( );
    unicard_set_net_cable ( 1 );
    test_net_loopback ( 0 );
    unicard_net_host_hosts_clear ( );
    ini_set ( "net_dhcp_ip", "192.168.1.100" );
    if ( s_root ) {
        rmtree ( s_root );
        g_free ( s_root );
        s_root = NULL;
    }
}


/**
 * @brief Zapíše `/unicard/network.cfg` a kartu znovu připojí (zapnutí karty ho přečte).
 * @param text Obsah (řádky CR LF).
 */
static void reconnect_with_cfg ( const char *text ) {
    char *dir = g_build_filename ( s_root, "unicard", NULL );
    g_mkdir_with_parents ( dir, 0755 );
    char *p = g_build_filename ( dir, "network.cfg", NULL );
    TEST_ASSERT_TRUE ( g_file_set_contents ( p, text, -1, NULL ) );
    g_free ( p );
    g_free ( dir );
    unicard_set_connected ( UNICARD_CONNECTION_DISCONNECTED );
    unicard_set_connected ( UNICARD_CONNECTION_CONNECTED );
    TEST_ASSERT_TRUE ( UNICARD_TEST_IS_CONNECTED );
}


static void cmd ( uint8_t c ) { unicard_write_byte ( P_CMD, c ); }
static void dat ( uint8_t d ) { unicard_write_byte ( P_DATA, d ); }
static uint8_t get ( void ) { return unicard_read_byte ( P_DATA ); }

/** @brief Řetězec a ukončení 0Dh. */
static void str ( const char *s ) {
    while ( *s ) dat ( (uint8_t) *s++ );
    dat ( 0x0d );
}


/** @brief Posun emulovaného času o `frames` snímků a bod B_f vrstvy hostitele. */
static void frames ( unsigned n ) {
    g_gdg.total_elapsed.screens += n;
    unicard_net_host_on_frame_boundary ( );
}


/**
 * @brief Hodnota klíče z GETCONFIG STATUS.
 * @param key Klíč.
 * @return Hodnota (g_free), NULL = klíč chybí.
 */
static char* status ( const char *key ) {
    uint8_t st[4], rec[80];
    char *val = NULL;
    cmd ( 0x92 );
    str ( "status" );
    for (;; ) {
        cmd ( 0x03 );
        for ( int i = 0; i < 4; i++ ) st[i] = unicard_read_byte ( P_CMD );
        if ( !( st[0] & 0x04 ) ) break;
        for ( int i = 0; i < 80; i++ ) rec[i] = get ( );
        if ( !val && ( 0 == strcmp ( (char*) rec, key ) ) ) val = g_strdup ( (char*) &rec[16] );
    }
    return val;
}


/** @brief Ověří hodnotu klíče STATUS. */
static void status_is ( const char *key, const char *expect ) {
    char *v = status ( key );
    TEST_ASSERT_NOT_NULL_MESSAGE ( v, key );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( expect, v, key );
    g_free ( v );
}


/** @brief TCPIP a TCPPORT. */
static void tcp_target ( uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint16_t port ) {
    cmd ( 0x81 );
    dat ( a );
    dat ( b );
    dat ( c );
    dat ( d );
    cmd ( 0x82 );
    dat ( (uint8_t) port );
    dat ( (uint8_t) ( port >> 8 ) );
}


/** @brief TCPSTATUS. @param[out] rx Bajtů k přečtení (NULL = nezajímá). @return Stav. */
static int tcp_state ( unsigned *rx ) {
    uint8_t b[10];
    cmd ( 0x80 );
    for ( int i = 0; i < 10; i++ ) b[i] = get ( );
    if ( rx ) *rx = (unsigned) ( b[2] | ( b[3] << 8 ) );
    return b[1];
}


/** @brief TCPSEND. @param data Bajty. @param len Počet (1 až 200). @param now Hned odeslat (bit 15). */
static void tcp_send ( const uint8_t *data, unsigned len, int now ) {
    cmd ( 0x85 );
    dat ( (uint8_t) len );
    dat ( (uint8_t) ( ( len >> 8 ) | ( now ? 0x80 : 0 ) ) );
    for ( unsigned i = 0; i < len; i++ ) dat ( data[i] );
}


/** @brief TCPRECV nejvýš `max` bajtů (do 200). @return Počet přečtených. */
static unsigned tcp_recv ( uint8_t *out, unsigned max ) {
    cmd ( 0x86 );
    dat ( (uint8_t) max );
    dat ( (uint8_t) ( max >> 8 ) );
    unsigned n = get ( );
    n |= (unsigned) get ( ) << 8;
    for ( unsigned i = 0; i < n; i++ ) out[i] = get ( );
    return n;
}


/**
 * @brief Po snímcích (s krátkou pauzou kvůli soketu) čte data, dokud jich není `want`.
 * @param out Výstup.
 * @param want Počet bajtů.
 * @return Přečteno.
 */
static unsigned recv_all ( uint8_t *out, unsigned want ) {
    unsigned got = 0;
    gint64 end = g_get_monotonic_time ( ) + (gint64) WAIT_MS * 1000;
    while ( ( got < want ) && ( g_get_monotonic_time ( ) < end ) ) {
        frames ( 1 );
        unsigned chunk = want - got;
        if ( chunk > 200 ) chunk = 200;
        got += tcp_recv ( &out[got], chunk );
        if ( got < want ) g_usleep ( 1000 );
    }
    return got;
}


/** @brief Po snímcích čeká na stav spojení (nejvýš WAIT_MS reálného času). @return Stav na konci. */
static int wait_state ( int st ) {
    gint64 end = g_get_monotonic_time ( ) + (gint64) WAIT_MS * 1000;
    int s;
    while ( ( ( s = tcp_state ( NULL ) ) != st ) && ( g_get_monotonic_time ( ) < end ) ) {
        frames ( 1 );
        g_usleep ( 1000 );
    }
    return s;
}


/** @brief Spojení na echo server: linka nahoře (1 s), TCPOPEN, stav 2. */
static void open_echo ( st_SRV *srv ) {
    srv_start ( srv );
    frames ( 55 );
    tcp_target ( 127, 0, 0, 1, srv->port );
    cmd ( 0x83 );
    TEST_ASSERT_EQUAL_INT ( TCP_CONNECTED, wait_state ( TCP_CONNECTED ) );
}


/** @brief Zavře spojení a počká na konec serveru. */
static void close_echo ( st_SRV *srv ) {
    cmd ( 0x84 );
    frames ( 1 );
    srv_stop ( srv );
}


/* --- testy --- */

/* Linka po 1 s, statická adresa hned, DNS server = brána, NTP s pásmem KEPT. */
void test_uc3_037_net_link_static_ntp ( void ) {
    reconnect_with_cfg ( "TIMEZONE=CET-1\r\n" );
    status_is ( "LINK", "0" );
    status_is ( "IPADDR", "192.168.1.10" );
    status_is ( "DNSADDR", "192.168.1.20" );
    status_is ( "NTP", "WAIT" );
    frames ( 40 );
    status_is ( "LINK", "0" );
    frames ( 15 );
    status_is ( "LINK", "1" );
    status_is ( "NTP", "KEPT" );
    /* kabel vytažený: linka dolů až při kontrole karty */
    unicard_set_net_cable ( 0 );
    frames ( 1 );
    status_is ( "LINK", "1" );
    frames ( 50 );
    status_is ( "LINK", "0" );
    status_is ( "IPADDR", "192.168.1.10" );
}


/* TCP bez linky hned stav 3; cíl mimo politiku stav 1 a po 18 s stav 3. */
void test_uc3_037_net_tcp_no_link_and_syn_timeout ( void ) {
    tcp_target ( 10, 0, 0, 1, 80 );
    cmd ( 0x83 );
    TEST_ASSERT_EQUAL_INT ( TCP_FAILED, tcp_state ( NULL ) );
    frames ( 55 );
    cmd ( 0x83 );
    frames ( 1 );
    TEST_ASSERT_EQUAL_INT ( TCP_CONNECTING, tcp_state ( NULL ) );
    frames ( 850 );     /* 17 s */
    TEST_ASSERT_EQUAL_INT ( TCP_CONNECTING, tcp_state ( NULL ) );
    frames ( 100 );     /* 19 s */
    TEST_ASSERT_EQUAL_INT ( TCP_FAILED, tcp_state ( NULL ) );
}


/* DHCP s virtuálním serverem: adresa za 1 s po lince, DNS z nabídky. */
void test_uc3_037_net_dhcp_virtual_server ( void ) {
    reconnect_with_cfg ( "DHCP=1\r\n" );
    status_is ( "DHCP", "1" );
    status_is ( "IPADDR", "0.0.0.0" );
    frames ( 75 );      /* 1,5 s: linka, DISCOVER, nabídka, první kontrola ARP */
    status_is ( "LINK", "1" );
    status_is ( "IPADDR", "0.0.0.0" );
    frames ( 35 );      /* 2,2 s: vazba */
    status_is ( "IPADDR", "192.168.1.100" );
    status_is ( "NETMASK", "255.255.255.0" );
    status_is ( "GATEWAY", "192.168.1.1" );
    status_is ( "DNSADDR", "192.168.1.1" );
}


/* DHCP bez serveru: po pátém DISCOVER (31 s od zapnutí) statická adresa. */
void test_uc3_037_net_dhcp_no_server_static ( void ) {
    ini_set ( "net_dhcp_ip", "0.0.0.0" );
    reconnect_with_cfg ( "DHCP=1\r\nIPADDR=10.1.2.3\r\n" );
    frames ( 1525 );    /* 30,5 s */
    status_is ( "LINK", "1" );
    status_is ( "IPADDR", "0.0.0.0" );
    frames ( 50 );      /* 31,5 s */
    status_is ( "IPADDR", "10.1.2.3" );
}


/* Echo: data tam i zpět; přeplnění fronty karta tiše zahodí, spojení žije. */
void test_uc3_037_net_tcp_echo_overflow ( void ) {
    st_SRV srv;
    open_echo ( &srv );
    uint8_t blk[200], back[2000], expect[2000];
    unsigned n = 0;
    /* 9 x 200 B bez odeslání: do fronty se vejde 7 (segment 1400 B ze 7 pbuf),
     * 8. a 9. by potřebovaly 2 pbuf (konec segmentu a nový) = ERR_MEM */
    for ( int i = 0; i < 9; i++ ) {
        memset ( blk, 0x30 + i, sizeof ( blk ) );
        tcp_send ( blk, 200, 0 );
        if ( i < 7 ) {
            memcpy ( &expect[n], blk, 200 );
            n += 200;
        }
    }
    /* 50 B s odesláním: doplní segment (8. pbuf) */
    memset ( blk, 'z', 50 );
    tcp_send ( blk, 50, 1 );
    memcpy ( &expect[n], blk, 50 );
    n += 50;
    TEST_ASSERT_EQUAL_UINT ( n, recv_all ( back, n ) );
    TEST_ASSERT_EQUAL_MEMORY ( expect, back, n );
    TEST_ASSERT_EQUAL_INT ( TCP_CONNECTED, tcp_state ( NULL ) );
    /* fronta se po převzetí soketem uvolnila */
    memset ( blk, 'q', 200 );
    tcp_send ( blk, 200, 1 );
    TEST_ASSERT_EQUAL_UINT ( 200, recv_all ( back, 200 ) );
    TEST_ASSERT_EQUAL_MEMORY ( blk, back, 200 );
    TEST_ASSERT_EQUAL_INT ( (int) ( n + 200 ), srv.got );
    close_echo ( &srv );
    TEST_ASSERT_EQUAL_INT ( TCP_NONE, tcp_state ( NULL ) );
}


/* Vytažený kabel: spojení stojí, data po zapojení odejdou opakováním. */
void test_uc3_037_net_tcp_unplug_replug ( void ) {
    st_SRV srv;
    open_echo ( &srv );
    unicard_set_net_cable ( 0 );
    frames ( 55 );
    status_is ( "LINK", "0" );
    tcp_send ( (const uint8_t*) "0123456789", 10, 1 );
    frames ( 1 );
    g_usleep ( 100 * 1000 );
    frames ( 1 );
    TEST_ASSERT_EQUAL_INT ( 0, srv.got );
    TEST_ASSERT_EQUAL_INT ( TCP_CONNECTED, tcp_state ( NULL ) );
    unicard_set_net_cable ( 1 );
    frames ( 55 );
    status_is ( "LINK", "1" );
    frames ( 250 );     /* časovač opakování (3 a 6 tiků po 500 ms) */
    uint8_t back[16];
    TEST_ASSERT_EQUAL_UINT ( 10, recv_all ( back, 10 ) );
    TEST_ASSERT_EQUAL_MEMORY ( "0123456789", back, 10 );
    TEST_ASSERT_EQUAL_INT ( TCP_CONNECTED, tcp_state ( NULL ) );
    close_echo ( &srv );
}


/* Bez kabelu spojení s neodeslanými daty padá po 12 opakováních; bez dat žije. */
void test_uc3_037_net_tcp_unplug_retransmit_abort ( void ) {
    st_SRV srv;
    open_echo ( &srv );
    unicard_set_net_cable ( 0 );
    frames ( 55 );
    frames ( 30000 );   /* 10 min bez dat */
    TEST_ASSERT_EQUAL_INT ( TCP_CONNECTED, tcp_state ( NULL ) );
    tcp_send ( (const uint8_t*) "x", 1, 1 );
    frames ( 30000 );   /* 10 min */
    TEST_ASSERT_EQUAL_INT ( TCP_CONNECTED, tcp_state ( NULL ) );
    frames ( 60000 );   /* dalších 20 min */
    TEST_ASSERT_EQUAL_INT ( TCP_FAILED, tcp_state ( NULL ) );
    /* spojení hostitele zrušené (server dostane konec) */
    srv_stop ( &srv );
    TEST_ASSERT_EQUAL_INT ( 0, srv.got );
}


/* S DHCP nová adresa po zapojení kabelu (netif_set_ipaddr) spojení zruší. */
void test_uc3_037_net_tcp_dhcp_replug_aborts ( void ) {
    reconnect_with_cfg ( "DHCP=1\r\n" );
    frames ( 60 );      /* adresa za 2 s: open_echo přidá 1,1 s */
    st_SRV srv;
    open_echo ( &srv );
    status_is ( "IPADDR", "192.168.1.100" );
    unicard_set_net_cable ( 0 );
    frames ( 55 );
    status_is ( "LINK", "0" );
    TEST_ASSERT_EQUAL_INT ( TCP_CONNECTED, tcp_state ( NULL ) );
    unicard_set_net_cable ( 1 );
    frames ( 55 );
    status_is ( "LINK", "1" );
    TEST_ASSERT_EQUAL_INT ( TCP_FAILED, tcp_state ( NULL ) );
    srv_stop ( &srv );
}


/**
 * @brief Uloží stav karty, změní INI `net_dhcp_ip` a stav obnoví (jako načtení snapshotu).
 * @param new_ip Nová hodnota `net_dhcp_ip`.
 */
static void state_roundtrip_with_ini ( const char *new_ip ) {
    GByteArray *blob = unicard_state_blob ( );
    TEST_ASSERT_NOT_NULL ( blob );
    ini_set ( "net_dhcp_ip", new_ip );
    TEST_ASSERT_EQUAL_INT ( 0, unicard_state_apply ( TEST_FW, UNICARD_CONNECTION_CONNECTED, blob->data, blob->len ) );
    g_byte_array_unref ( blob );
}


/* Snapshot s DHCP: adresu i nabídku nese stav karty, INI platí až od dalšího DHCP. */
void test_uc3_037_net_dhcp_state_keeps_address ( void ) {
    ini_set ( "net_dhcp_ip", "10.1.2.3" );
    reconnect_with_cfg ( "DHCP=1\r\n" );
    frames ( 110 );
    status_is ( "IPADDR", "10.1.2.3" );
    state_roundtrip_with_ini ( "10.9.9.9" );
    frames ( 60 );
    status_is ( "IPADDR", "10.1.2.3" );
    /* nový DHCP: zapojení kabelu */
    unicard_set_net_cable ( 0 );
    frames ( 55 );
    unicard_set_net_cable ( 1 );
    frames ( 110 );
    status_is ( "IPADDR", "10.9.9.9" );

    /* stav s nabídkou, ještě bez vazby: vazba na adresu z nabídky */
    ini_set ( "net_dhcp_ip", "10.1.2.3" );
    reconnect_with_cfg ( "DHCP=1\r\n" );
    frames ( 75 );
    status_is ( "IPADDR", "0.0.0.0" );
    state_roundtrip_with_ini ( "10.9.9.9" );
    frames ( 35 );
    status_is ( "IPADDR", "10.1.2.3" );
}


/* DNS přes tabulku jmen hostitele, neznámé jméno, dotaz bez linky. */
void test_uc3_037_net_dns ( void ) {
    uint8_t r[5];
    TEST_ASSERT_EQUAL_INT ( 0, unicard_net_host_hosts_add ( "echo.test", 0x0A000105u ) );
    /* bez linky dotaz na server neodejde: stav 1, pak 3 */
    cmd ( 0x88 );
    str ( "ECHO.TEST" );
    cmd ( 0x89 );
    for ( int i = 0; i < 5; i++ ) r[i] = get ( );
    TEST_ASSERT_EQUAL_HEX8 ( 1, r[0] );
    frames ( 600 );     /* 12 s */
    cmd ( 0x89 );
    for ( int i = 0; i < 5; i++ ) r[i] = get ( );
    TEST_ASSERT_EQUAL_HEX8 ( 3, r[0] );
    /* s linkou přes hostitele */
    cmd ( 0x88 );
    str ( "ECHO.TEST" );
    frames ( 1 );
    cmd ( 0x89 );
    for ( int i = 0; i < 5; i++ ) r[i] = get ( );
    TEST_ASSERT_EQUAL_HEX8 ( 2, r[0] );
    TEST_ASSERT_EQUAL_HEX8 ( 10, r[1] );
    TEST_ASSERT_EQUAL_HEX8 ( 0, r[2] );
    TEST_ASSERT_EQUAL_HEX8 ( 1, r[3] );
    TEST_ASSERT_EQUAL_HEX8 ( 5, r[4] );
    /* neznámé jméno (offline: NXDOMAIN) */
    cmd ( 0x88 );
    str ( "NOPE.TEST" );
    frames ( 1 );
    cmd ( 0x89 );
    for ( int i = 0; i < 5; i++ ) r[i] = get ( );
    TEST_ASSERT_EQUAL_HEX8 ( 3, r[0] );
}


/* --- NTP (E7b-6) --- */

/**
 * @brief Snímek po snímku: posun času, bod B_f vrstvy hostitele a konec snímku karty.
 *
 * Konec snímku (unicard_on_screen_done(), jako hlavní smyčka emulátoru)
 * dorovná síť a spustí emu_ntp_poll i bez faktů a příkazů karty.
 * @param n Počet snímků.
 */
static void frames_each ( unsigned n ) {
    for ( unsigned i = 0; i < n; i++ ) {
        frames ( 1 );
        unicard_on_screen_done ( );
    }
}

/** @brief RTCSETD: hodiny karty na 1. 1. 2000 (rok 2000 = nenastavené, emu_DNS.c ntp_rtc_unset). */
static void rtc_set_2000 ( void ) {
    cmd ( 0x60 );
    dat ( 1 );
    dat ( 1 );
    dat ( 2000 - 1980 );
}


/**
 * @brief RTCGETD a RTCGETT.
 * @param[out] y Rok. @param[out] sod Sekunda dne.
 */
static void rtc_get ( int *y, int *sod ) {
    uint8_t d[3], t[3];
    cmd ( 0x62 );
    for ( int i = 0; i < 3; i++ ) d[i] = get ( );
    cmd ( 0x63 );
    for ( int i = 0; i < 3; i++ ) t[i] = get ( );
    *y = 1980 + d[2];
    *sod = t[0] * 3600 + t[1] * 60 + t[2];
}


/**
 * @brief Hodiny karty po NTP: rok UTC hostitele a sekunda dne UTC + `shift_s` (nejvýš o 10 s jinak).
 * @param shift_s Posun pásma `TIMEZONE` v s.
 */
static void rtc_is_utc_plus ( int shift_s ) {
    int y, sod;
    rtc_get ( &y, &sod );
    gint64 now = g_get_real_time ( ) / G_USEC_PER_SEC + shift_s;
    GDateTime *u = g_date_time_new_from_unix_utc ( now );
    int want_y = g_date_time_get_year ( u );
    int want_sod = g_date_time_get_hour ( u ) * 3600 + g_date_time_get_minute ( u ) * 60 + g_date_time_get_second ( u );
    g_date_time_unref ( u );
    int diff = ( want_sod - sod + 86400 ) % 86400;
    if ( diff > 43200 ) diff = 86400 - diff;
    TEST_ASSERT_TRUE_MESSAGE ( diff <= 10, "card clock = host UTC + TIMEZONE offset" );
    if ( want_sod > 20 && want_sod < 86380 ) TEST_ASSERT_EQUAL_INT ( want_y, y );
}


/*
 * NTP bez odpovědi (offline, jméno mimo tabulku jmen: NXDOMAIN): bez kabelu
 * WAIT, pak 4 pokusy po 5 s a FAIL; hodiny zůstanou v roce 2000.
 */
void test_uc3_037_net_ntp_fail ( void ) {
    unicard_set_net_cable ( 0 );
    reconnect_with_cfg ( "TIMEZONE=CET-1CEST,M3.5.0,M10.5.0/3\r\nNTP_SERVER=nope.test\r\n" );
    rtc_set_2000 ( );
    frames_each ( 200 );
    status_is ( "LINK", "0" );
    status_is ( "NTP", "WAIT" );
    unicard_set_net_cable ( 1 );
    frames_each ( 55 );             /* linka nahoře, první pokus (DNS), NXDOMAIN: pokus 1 */
    status_is ( "NTP", "WAIT" );
    frames_each ( 2 * 250 + 10 );   /* pokusy 2 a 3 po 5 s */
    status_is ( "NTP", "WAIT" );
    frames_each ( 250 );            /* pokus 4 */
    status_is ( "NTP", "FAIL" );
    int y, sod;
    rtc_get ( &y, &sod );
    TEST_ASSERT_EQUAL_INT ( 2000, y );
}


/*
 * NTP se jménem z tabulky jmen: SET a hodiny = UTC hostitele + pásmo
 * TIMEZONE (bez letního času, posun +5 h, liší se od pásma hostitele
 * i od UTC); pak číselný NTP_SERVER (bez DNS) a pásmo UTC0.
 */
void test_uc3_037_net_ntp_set ( void ) {
    TEST_ASSERT_EQUAL_INT ( 0, unicard_net_host_hosts_add ( "ntp.test", LOOPBACK_IP ) );
    reconnect_with_cfg ( "TIMEZONE=ABC-5\r\nNTP_SERVER=ntp.test\r\n" );
    rtc_set_2000 ( );
    frames_each ( 45 );
    status_is ( "NTP", "WAIT" );
    frames_each ( 20 );             /* linka, dotaz DNS, odpověď DNS, po 50 ms "odpověď" serveru */
    status_is ( "NTP", "SET" );
    rtc_is_utc_plus ( 5 * 3600 );

    reconnect_with_cfg ( "TIMEZONE=UTC0\r\nNTP_SERVER=127.0.0.1\r\n" );
    rtc_set_2000 ( );
    frames_each ( 60 );
    status_is ( "NTP", "SET" );
    rtc_is_utc_plus ( 0 );
}


int main ( int argc, char *argv[] ) {
    mztest_parse_args ( argc, argv );
    mztest_init ( );

    UNITY_BEGIN ( );
    RUN_TEST ( test_uc3_037_net_link_static_ntp );
    RUN_TEST ( test_uc3_037_net_tcp_no_link_and_syn_timeout );
    RUN_TEST ( test_uc3_037_net_dhcp_virtual_server );
    RUN_TEST ( test_uc3_037_net_dhcp_no_server_static );
    RUN_TEST ( test_uc3_037_net_tcp_echo_overflow );
    RUN_TEST ( test_uc3_037_net_tcp_unplug_replug );
    RUN_TEST ( test_uc3_037_net_tcp_unplug_retransmit_abort );
    RUN_TEST ( test_uc3_037_net_tcp_dhcp_replug_aborts );
    RUN_TEST ( test_uc3_037_net_dns );
    RUN_TEST ( test_uc3_037_net_dhcp_state_keeps_address );
    /* NTP mění hodiny karty (posun drží proces): až na konec */
    RUN_TEST ( test_uc3_037_net_ntp_fail );
    RUN_TEST ( test_uc3_037_net_ntp_set );
    return UNITY_END ( );
}
