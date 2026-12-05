/*
 * File:   uc3_037_net_int.h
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
 * @file uc3_037_net_int.h
 * @brief Firmware 0.37: vnitřní rozhraní síťové části modulu (rozhraní lwIP, TCP, DNS).
 *
 * Síťová část modulu je rozdělená na soubory: `uc3_037_net.c` (nastavení
 * z `network.cfg`, linka, rozhraní lwIP, DHCP, NTP, STATUS, INFO, časovače,
 * příjem faktů vrstvy hostitele), `uc3_037_net_pcb.c` (model pcb lwIP pro
 * všechna spojení karty), `uc3_037_net_tcp.c` (klient TCP, `emu_TCP.c`),
 * `uc3_037_net_dns.c` (DNSREQ / DNSRES nad tabulkou lwIP),
 * `uc3_037_netgame.c` (NET, relay síťové hry, `emu_NET.c`) a
 * `uc3_037_cloud.c` (svazek `cloud:`, `emu_CLOUD.c`). Tento soubor
 * sdílí stav rozhraní a volání mezi nimi; mimo síťovou část modulu se nepoužívá.
 *
 * Časy lwIP jsou z kódu firmwaru `2feaff1` (lwIP 1.4.1, `lwipopts.h`,
 * `netconf.c`), na kartě neměřeno. Mřížky časovačů běží od zapnutí karty
 * (`LocalTime` = 0) [neověřeno: fáze časovačů karty proti emulovanému času].
 *
 * Vlákna: jen emulátorové vlákno.
 */

#ifndef UC3_037_NET_INT_H
#define UC3_037_NET_INT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#include <glib.h>

#include "unicard/unicard_state.h"
#include "unicard/unicard_net_host.h"


/** @brief Perioda kontroly linky (`Eth_Link_ITHandler` jednou za 50 snímků VGA karty, asi 1 s) v ms. */
#define UC3_037_LINK_CHECK_MS   1000
/** @brief Perioda jemného časovače DHCP (`DHCP_FINE_TIMER_MSECS`) v ms. */
#define UC3_037_DHCP_FINE_MS    500
/** @brief Perioda pomalého časovače TCP (`tcp_slowtmr` každé druhé `tcp_tmr` po 250 ms) v ms. */
#define UC3_037_TCP_SLOW_MS     500
/** @brief Fáze pomalého časovače TCP od zapnutí karty v ms (první `tcp_tmr` v 250 ms volá `tcp_slowtmr`). */
#define UC3_037_TCP_SLOW_PHASE_MS 250
/** @brief Krok smyčky časovačů v ms (nejmenší společný krok mřížek). */
#define UC3_037_NET_STEP_MS     250

/** @brief Stav `DHCP_state` z `netconf.c`: DHCP nepoužito (`DHCP=0`). */
#define UC3_037_DHCPS_NONE      0
/** @brief `DHCP_START`: v příštím jemném tiku `dhcp_start`. */
#define UC3_037_DHCPS_START     1
/** @brief `DHCP_WAIT_ADDRESS`: čeká na adresu. */
#define UC3_037_DHCPS_WAIT      2
/** @brief `DHCP_ADDRESS_ASSIGNED`: adresa od serveru. */
#define UC3_037_DHCPS_ASSIGNED  3
/** @brief `DHCP_TIMEOUT`: bez serveru, statická adresa z `network.cfg`. */
#define UC3_037_DHCPS_TIMEOUT   4
/** @brief `DHCP_LINK_DOWN`: linka dole. */
#define UC3_037_DHCPS_LINK_DOWN 5

/** @brief Stav klienta lwIP `dhcp->state` (zjednodušeně): vypnutý (`DHCP_OFF`, i před prvním `dhcp_start`). */
#define UC3_037_DHCPL_OFF       0
/** @brief `DHCP_SELECTING`: odeslán DISCOVER, čeká na nabídku. */
#define UC3_037_DHCPL_SELECTING 1
/** @brief `DHCP_CHECKING`: ARP kontrola nabídnuté adresy. */
#define UC3_037_DHCPL_CHECKING  2
/** @brief `DHCP_BOUND`: adresa přidělená. */
#define UC3_037_DHCPL_BOUND     3

    /**
     * @brief Stav síťové části karty viditelný napříč soubory (main.c, netconf.c, lwIP `gnetif`).
     *
     * Adresy jsou 4 bajty v pořadí na drátě (a.b.c.d). Invariant: `netif_up`
     * se rovná `link` (karta rozhraní zvedá a shazuje jen v `ETH_link_callback`).
     */
    typedef struct st_UC3_037_NET {
        uint8_t mac[6];             /**< MAC_ADDR. */
        uint8_t ip[4];              /**< IP_ADDR (statická adresa z `network.cfg`). */
        uint8_t mask[4];            /**< NETMASK_ADDR. */
        uint8_t gw[4];              /**< GW_ADDR. */
        uint8_t dns[8];             /**< DNS_ADDR (dva servery). */
        uint8_t dhcp;               /**< g_use_dhcp. */
        uint8_t ntp_cfg;            /**< 0 bez TIMEZONE, 1 platná, 2 chybná. */
        uint8_t ntp_state;          /**< Stav NTP (NTP_* v uc3_037_net.c, emu_DNS.c ntp_state). */
        char ntp_tz[64];            /**< Text klíče TIMEZONE (karta drží rozebrané pásmo ntp_tz; při ntp_cfg 1 platný řetězec POSIX TZ). */
        char ntp_server[40];        /**< ntp_server (NTP_SERVER, výchozí pool.ntp.org). */
        uint8_t ntp_tries;          /**< ntp_tries: pokusy od emu_ntp_restart (od 4 stav FAIL a pokus po 60 s). */
        uint8_t ntp_answered;       /**< Ve stavu SENT už přišla "odpověď" (model odpovídá jednou za pokus). */
        uint64_t ntp_t0;            /**< ntp_t0: čas posledního pokusu nebo přechodu v ms (emulovaný čas). */
        uint8_t ntp_addr[4];        /**< ntp_addr: adresa serveru NTP (jen informace, UDP se neposílá). */
        uint8_t netif_ip[4];        /**< gnetif.ip_addr. */
        uint8_t netif_mask[4];      /**< gnetif.netmask. */
        uint8_t netif_gw[4];        /**< gnetif.gw. */
        uint8_t dns_servers[2][4];  /**< lwIP dns_servers[] (DNS_MAX_SERVERS 2). */
        uint8_t relay_tcp;          /**< NET transport TR_TCP (NETRELAYADDR). */
        uint8_t relay_addr[4];      /**< NET relay_addr. */
        char relay_host[64];        /**< NET relay_host. */
        uint16_t relay_port;        /**< NET relay_port (NETRELAYPORT, port z NETRELAY), 0 = výchozí pro cestu. */
        uint8_t link;               /**< NETIF_FLAG_LINK_UP a zároveň netif_is_up (LINK ve STATUS). */
        uint8_t dhcp_state;         /**< DHCP_state z netconf.c (UC3_037_DHCPS_*). */
        uint8_t dhcp_lw;            /**< dhcp->state klienta lwIP (UC3_037_DHCPL_*). */
        uint8_t dhcp_tries;         /**< dhcp->tries. */
        uint16_t dhcp_req_timeout;  /**< dhcp->request_timeout v jemných ticích (0 = neběží). */
        uint8_t offer_ip[4];        /**< dhcp->offered_ip_addr (od virtuálního serveru). */
        uint8_t offer_mask[4];      /**< dhcp->offered_sn_mask. */
        uint8_t offer_gw[4];        /**< dhcp->offered_gw_addr (0 = nezadána). */
        uint64_t origin_ms;         /**< Emulovaný čas zapnutí karty (LocalTime 0). */
        uint64_t step_done;         /**< Počet zpracovaných kroků UC3_037_NET_STEP_MS od origin_ms. */
    } st_UC3_037_NET;

    /** @brief Stav síťové části (definice v uc3_037_net.c). */
    extern st_UC3_037_NET g_uc3_037_net;

    /** @brief Emulovaný čas v ms (osa takty GDG, reset stroje ji nenuluje). @return Čas. */
    extern uint64_t uc3_037_net_now_ms ( void );

    /**
     * @brief Dorovná síťovou část na emulovaný čas: srovnání se vrstvou hostitele,
     *        časovače linky, DHCP a TCP, konce dotazů DNS, NTP.
     *
     * Volá ho každý vstup do síťové části (příkazy karty, konec snímku, fakty
     * vrstvy hostitele), takže stav karty se mění v deterministických bodech.
     * Nesmí se volat z funkcí, které volá sama (časovače, fakty).
     */
    extern void uc3_037_net_sync ( void );

    /**
     * @brief Je adresa nulová?
     * @param a 4 bajty.
     * @return 1 = 0.0.0.0.
     */
    static inline int uc3_037_ip_is_zero ( const uint8_t a[4] ) {
        return !( a[0] | a[1] | a[2] | a[3] );
    }

    /** @brief 4 bajty adresy na adresu IPv4 vrstvy hostitele (pořadí hostitele). @param a Adresa. @return Adresa. */
    static inline uint32_t uc3_037_ip_to_host ( const uint8_t a[4] ) {
        return ( (uint32_t) a[0] << 24 ) | ( (uint32_t) a[1] << 16 ) | ( (uint32_t) a[2] << 8 ) | a[3];
    }

    /** @brief Adresa IPv4 vrstvy hostitele na 4 bajty. @param ip Adresa. @param a Výstup. */
    static inline void uc3_037_ip_from_host ( uint32_t ip, uint8_t a[4] ) {
        a[0] = (uint8_t) ( ip >> 24 );
        a[1] = (uint8_t) ( ip >> 16 );
        a[2] = (uint8_t) ( ip >> 8 );
        a[3] = (uint8_t) ip;
    }

    /* --- pcb lwIP (uc3_037_net_pcb.c) --- */

/** @brief Buffer odesílání (`TCP_SND_BUF` = 4 * `TCP_MSS`, lwipopts.h). */
#define UC3_037_TCP_SND_BUF         5840
/** @brief Nejvíc pbuf ve frontě odesílání (`TCP_SND_QUEUELEN`, lwipopts.h). */
#define UC3_037_TCP_SND_QUEUELEN    8
/** @brief Okno příjmu (`TCP_WND` = 2 * `TCP_MSS`, lwipopts.h). */
#define UC3_037_TCP_WND             2920

    /**
     * @brief Segment fronty odesílání (jen počty: data leží v st_UC3_037_PCB.tx).
     *
     * Invariant: součet `len - acked` všech segmentů = `tx_len` pcb; segmenty
     * jsou v pořadí bajtů; `out` = segment už odešel (hostiteli nebo do prázdna).
     */
    typedef struct st_UC3_037_TCP_SEG {
        uint16_t len;       /**< Bajtů v segmentu. */
        uint16_t acked;     /**< Z nich potvrzených (segment se uvolní až celý). */
        uint8_t npbuf;      /**< Počet pbuf (snd_queuelen). */
        uint8_t out;        /**< 1 = odeslaný (už se k němu nepřipojuje). */
    } st_UC3_037_TCP_SEG;

    /**
     * @brief Model jednoho pcb lwIP (`struct tcp_pcb` klienta) nad spojením vrstvy hostitele.
     *
     * Používají ho klient TCP karty (`emu_TCP.c`) i spojení NET s relay
     * (`emu_NET.c`). Stavy lwIP jen SYN_SENT (`est` = 0) a ESTABLISHED
     * (`est` = 1); po chybě nebo zavření je pcb volný (`used` = 0).
     *
     * Invarianty: `used` = 0 => `id` = 0 a prázdná fronta; `id` != 0 jen
     * s `used`; `tx_void` <= `tx_out` <= `tx_len` <= UC3_037_TCP_SND_BUF;
     * `read_total` <= `rx_total`. Vlastník: statická proměnná uživatele pcb.
     */
    typedef struct st_UC3_037_PCB {
        uint8_t used;               /**< pcb != NULL. */
        uint8_t est;                /**< 1 = ESTABLISHED, 0 = SYN_SENT. */
        uint8_t local_ip[4];        /**< pcb->local_ip (adresa rozhraní při navázání). */
        uint32_t id;                /**< Spojení vrstvy hostitele, 0 = žádné. */
        uint8_t syn_dead;           /**< Navazování bez odpovědi (hostitel selhal bez RST, nebo SYN z adresy 0.0.0.0): čeká na zrušení SYN. */
        uint64_t syn_deadline;      /**< Čas zrušení SYN v ms (SYN_SENT). */
        uint32_t rx_total;          /**< Přijaté bajty od navázání (rcv_nxt). */
        uint32_t read_total;        /**< Z nich potvrzené tcp_recved. */
        uint32_t ann_edge;          /**< Ohlášený pravý okraj okna (rcv_ann_right_edge) od navázání. */
        uint8_t tx[UC3_037_TCP_SND_BUF]; /**< Zapsané a nepotvrzené bajty. */
        uint32_t tx_len;            /**< Počet bajtů v tx (TCP_SND_BUF - snd_buf). */
        uint32_t tx_out;            /**< Z nich odeslané. */
        uint32_t tx_void;           /**< Z odeslaných odeslané bez linky (na konci odeslaných, čekají na opakování). */
        st_UC3_037_TCP_SEG seg[UC3_037_TCP_SND_QUEUELEN]; /**< Segmenty fronty. */
        uint8_t seg_n;              /**< Počet segmentů. */
        uint8_t queuelen;           /**< snd_queuelen. */
        int16_t rtime;              /**< Časovač opakování v pomalých ticích, -1 = neběží. */
        uint16_t rto;               /**< Mez časovače opakování v ticích. */
        uint8_t nrtx;               /**< Počet opakování. */
    } st_UC3_037_PCB;

    /**
     * @brief Událost pcb pro jeho uživatele (obdoba callbacků lwIP).
     */
    typedef enum en_UC3_037_PCB_EV {
        UC3_037_PCB_EV_NONE = 0,    /**< Nic pro uživatele. */
        UC3_037_PCB_EV_CONNECTED,   /**< `connected`: spojení navázané (pcb už ESTABLISHED, fronta odeslaná). */
        UC3_037_PCB_EV_DATA,        /**< `recv` s daty: `rx_total` už zvýšené, uživatel data zpracuje a zavolá uc3_037_pcb_output(). */
        UC3_037_PCB_EV_PEER_CLOSED, /**< `recv` s NULL: protistrana zavřela, pcb dál drží uživatel (obvykle ho zavře). */
        UC3_037_PCB_EV_ERROR        /**< `err`: lwIP pcb zrušilo (RST, vypršení, `tcp_abort`); pcb je už volné. */
    } en_UC3_037_PCB_EV;

    /** @brief pcb volné (po zapnutí karty), bez volání hostitele. @param p pcb. */
    extern void uc3_037_pcb_init ( st_UC3_037_PCB *p );

    /**
     * @brief `tcp_new` + `tcp_connect`: SYN na adresu a port.
     *
     * Bez rozhraní (`ip_route`) ERR_RTE a pcb zůstane volné. SYN ze zdrojové
     * adresy 0.0.0.0 (DHCP ještě nepřidělil) odpověď nedostane: spojení
     * hostitele se neotevře a pcb čeká na zrušení SYN (18 s).
     * @param p pcb (volné).
     * @param ip Cíl (4 B, pořadí na drátě).
     * @param port Port cíle.
     * @return 0 = SYN_SENT, -1 = ERR_RTE.
     * @post Při úspěchu okno příjmu hostitele UC3_037_TCP_WND.
     */
    extern int uc3_037_pcb_connect ( st_UC3_037_PCB *p, const uint8_t ip[4], uint16_t port );

    /** @brief `tcp_sndbuf`: volné místo bufferu odesílání. @param p pcb. @return Bajty. */
    extern uint32_t uc3_037_pcb_sndbuf ( const st_UC3_037_PCB *p );

    /**
     * @brief `tcp_write` s kopií: zařadí bajty do fronty, nebo vrátí ERR_MEM.
     * @param p pcb (používané).
     * @param data Bajty.
     * @param len Počet (> 0).
     * @return 0 zařazeno, -1 ERR_MEM (nic se nezařadilo).
     */
    extern int uc3_037_pcb_write ( st_UC3_037_PCB *p, const uint8_t *data, unsigned len );

    /** @brief `tcp_output`: odešle, co čeká ve frontě (jen ESTABLISHED). @param p pcb. */
    extern void uc3_037_pcb_output ( st_UC3_037_PCB *p );

    /**
     * @brief `tcp_recved`: aplikace zpracovala `n` bajtů; větší okno se ohlásí podle `tcp_update_rcv_ann_wnd`.
     * @param p pcb (ESTABLISHED).
     * @param n Bajty.
     */
    extern void uc3_037_pcb_recved ( st_UC3_037_PCB *p, uint32_t n );

    /**
     * @brief `tcp_close`: RST při nepřečtených datech, jinak FIN po odeslání fronty; SYN_SENT jen uvolní.
     * @param p pcb (volné = nic).
     * @post pcb volné.
     */
    extern void uc3_037_pcb_close ( st_UC3_037_PCB *p );

    /** @brief `tcp_abort`: RST, fronta propadne. @param p pcb (volné = nic). @post pcb volné. */
    extern void uc3_037_pcb_abort ( st_UC3_037_PCB *p );

    /**
     * @brief Fakt vrstvy hostitele pro spojení pcb (`tcp_input`).
     * @param p pcb.
     * @param f Fakt TCP_*; jiné číslo spojení než `p->id` = UC3_037_PCB_EV_NONE.
     * @return Událost pro uživatele.
     */
    extern en_UC3_037_PCB_EV uc3_037_pcb_on_fact ( st_UC3_037_PCB *p, const st_UNICARD_NET_FACT *f );

    /**
     * @brief Tik pomalého časovače TCP (`tcp_slowtmr`): zrušení SYN, opakování dat bez linky.
     * @param p pcb.
     * @param t Čas tiku v ms.
     * @return UC3_037_PCB_EV_ERROR = pcb zrušeno, jinak UC3_037_PCB_EV_NONE.
     */
    extern en_UC3_037_PCB_EV uc3_037_pcb_slow_tick ( st_UC3_037_PCB *p, uint64_t t );

    /**
     * @brief Rozhraní změnilo adresu (`netif_set_ipaddr`): pcb vázané na starou adresu `tcp_abort`.
     * @param p pcb.
     * @param old_ip Dosavadní adresa rozhraní.
     * @return UC3_037_PCB_EV_ERROR = pcb zrušeno, jinak UC3_037_PCB_EV_NONE.
     */
    extern en_UC3_037_PCB_EV uc3_037_pcb_addr_changed ( st_UC3_037_PCB *p, const uint8_t old_ip[4] );

    /**
     * @brief Po načtení stavu: spojení, které vrstva hostitele nezná, padá jako po RST (pravidlo výpadku).
     * @param p pcb.
     * @return UC3_037_PCB_EV_ERROR = pcb zrušeno, jinak UC3_037_PCB_EV_NONE.
     */
    extern en_UC3_037_PCB_EV uc3_037_pcb_check_host ( st_UC3_037_PCB *p );

    /** @brief Uloží pcb. @param p pcb. @param out Výstup. */
    extern void uc3_037_pcb_state_save ( const st_UC3_037_PCB *p, GByteArray *out );

    /**
     * @brief Načte pcb.
     *
     * Kontroluje meze a invarianty fronty odesílání (`tx_len`, `seg_n`,
     * `queuelen`, segmenty, `tx_void` <= `tx_out` <= `tx_len`, `nrtx`).
     * Chybné hodnoty = `r->err` 1 a volné pcb (celý stav karty se pak odmítne).
     * @param p pcb. @param r Kurzor bloku.
     */
    extern void uc3_037_pcb_state_load ( st_UC3_037_PCB *p, st_UNICARD_STATE_R *r );

    /* --- TCP (uc3_037_net_tcp.c) --- */

    /** @brief emuTCP_init: stav po zapnutí karty; dosavadní spojení hostitele se zruší. */
    extern void uc3_037_tcp_power_on ( void );

    /** @brief Odpojení modulu od vrstvy hostitele: spojení hostitele zrušit, model stavu nechat. */
    extern void uc3_037_tcp_detach ( void );

    /**
     * @brief Fakt vrstvy hostitele pro spojení TCP.
     * @param f Fakt (TCP_*); číslo, které modul nezná, se ignoruje.
     */
    extern void uc3_037_tcp_on_fact ( const st_UNICARD_NET_FACT *f );

    /**
     * @brief Tik pomalého časovače TCP (`tcp_slowtmr`): navázání (SYN) a opakování dat bez linky.
     * @param t Čas tiku v ms.
     */
    extern void uc3_037_tcp_slow_tick ( uint64_t t );

    /**
     * @brief Rozhraní změnilo adresu (`netif_set_ipaddr`): spojení vázané na starou adresu lwIP zruší (`tcp_abort`).
     * @param old_ip Dosavadní adresa rozhraní.
     */
    extern void uc3_037_tcp_addr_changed ( const uint8_t old_ip[4] );

    /**
     * @brief Srovná model se vrstvou hostitele (každé uc3_037_net_sync()).
     *
     * Spojení hostitele z doby před zapnutím karty nebo načtením stavu, které
     * nový stav nedrží, zruší. Po načtení stavu (`check_host`) spojení, které
     * vrstva hostitele nezná, selhalo jako po RST (pravidlo výpadku).
     * @param check_host 1 = ověřit číslo spojení u vrstvy hostitele.
     */
    extern void uc3_037_tcp_verify ( int check_host );

    /**
     * @brief Nastavení klienta TCP z `network.cfg` (klíče TCPADDR, TCPPORT).
     * @param ip Adresa (4 B), NULL = beze změny.
     * @param port Port, záporný = beze změny.
     */
    extern void uc3_037_tcp_set_cfg ( const uint8_t *ip, int port );

    /** @brief Uloží stav TCP. @param out Výstup. */
    extern void uc3_037_tcp_state_save ( GByteArray *out );

    /** @brief Načte stav TCP. @param r Kurzor bloku. */
    extern void uc3_037_tcp_state_load ( st_UNICARD_STATE_R *r );

    /** @brief Číslo spojení hostitele, které model drží (0 = žádné). @return Číslo. */
    extern uint32_t uc3_037_tcp_host_id ( void );

    /* --- DNS (uc3_037_net_dns.c) --- */

    /**
     * @brief Start karty: prázdná tabulka, počátek mřížky `dns_tmr`; dotazy hostitele se zruší.
     * @param now_ms Čas zapnutí.
     */
    extern void uc3_037_dns_power_on ( uint64_t now_ms );

    /** @brief Odpojení modulu od vrstvy hostitele: čekající dotazy zrušit. */
    extern void uc3_037_dns_detach ( void );

    /**
     * @brief Fakt vrstvy hostitele pro dotaz DNS.
     * @param f Fakt (DNS_OK, DNS_FAIL); číslo, které modul nezná, se ignoruje.
     * @param now_ms Čas doručení.
     */
    extern void uc3_037_dns_on_fact ( const st_UNICARD_NET_FACT *f, uint64_t now_ms );

    /**
     * @brief Vyhodnotí konce dotazů do času `now_ms` (`dns_check_entry` po `dns_tmr`).
     * @param now_ms Čas.
     */
    extern void uc3_037_dns_tick ( uint64_t now_ms );

    /**
     * @brief Srovná tabulku se vrstvou hostitele (každé uc3_037_net_sync()).
     *
     * Dotazy hostitele z doby před zapnutím karty nebo načtením stavu, které
     * nový stav nedrží, zruší. Po načtení stavu (`check_host`) dotaz, na
     * který vrstva hostitele nečeká, skončí neúspěchem v čase karty.
     * @param check_host 1 = ověřit čísla dotazů u vrstvy hostitele.
     */
    extern void uc3_037_dns_verify ( int check_host );

    /** @brief Uloží stav DNS. @param out Výstup. */
    extern void uc3_037_dns_state_save ( GByteArray *out );

    /** @brief Načte stav DNS. @param r Kurzor bloku. */
    extern void uc3_037_dns_state_load ( st_UNICARD_STATE_R *r );

    /** @brief Vlastník položky tabulky DNS: relay NET (callback uc3_037_netgame_dns_found()). */
#define UC3_037_DNS_OWNER_NET       1
    /** @brief Vlastník položky tabulky DNS: cloud (callback uc3_037_cloud_dns_found()). */
#define UC3_037_DNS_OWNER_CLOUD     2
    /** @brief Vlastník položky tabulky DNS: NTP (callback uc3_037_net_ntp_dns_found(), emu_DNS.c ntp_dns_found). */
#define UC3_037_DNS_OWNER_NTP       3

    /**
     * @brief emu_DNS.c ntp_dns_found: odpověď DNS na jméno serveru NTP.
     *
     * Mimo stav NTP_DNS se ignoruje (pozdní odpověď po vypršení 10 s).
     * Adresa = dotaz odeslán (SENT), NULL nebo 0.0.0.0 = pokus navíc a WAIT.
     * @param addr Adresa (pořadí na drátě), NULL = jméno nepřeloženo.
     */
    extern void uc3_037_net_ntp_dns_found ( const uint8_t *addr );

    /**
     * @brief lwIP ipaddr_aton: jméno v číselném tvaru (a, a.b, a.b.c, a.b.c.d; 0x, 0).
     *
     * Na rozdíl od kontroly jména v dns_gethostbyname bere i 255.255.255.255
     * (NTP karty volá ipaddr_aton přímo).
     * @param cp Text.
     * @param[out] out 4 bajty v pořadí na drátě.
     * @return 1 = číselné, 0 = ne.
     */
    extern int uc3_037_ipaddr_aton ( const char *cp, uint8_t out[4] );

    /**
     * @brief lwIP `dns_gethostbyname` pro relay NET, cloud a NTP.
     *
     * Číselné jméno je hotové hned; jinak položka tabulky (sdílené s DNSREQ)
     * a dotaz jako u DNSREQ, výsledek dostane callback vlastníka
     * (uc3_037_netgame_dns_found(), uc3_037_cloud_dns_found() nebo
     * uc3_037_net_ntp_dns_found()).
     * Stav DNSRES se nemění.
     * @param name Jméno.
     * @param[out] addr Adresa číselného jména (pořadí na drátě).
     * @param owner UC3_037_DNS_OWNER_NET, UC3_037_DNS_OWNER_CLOUD nebo UC3_037_DNS_OWNER_NTP.
     * @return 0 = ERR_OK (adresa v `addr`), 1 = ERR_INPROGRESS, -1 = ERR_ARG nebo ERR_MEM.
     */
    extern int uc3_037_dns_gethostbyname ( const char *name, uint8_t addr[4], uint8_t owner );

    /**
     * @brief Smí dotaz DNS na síť (`dns_send` dojde k serveru)?
     *
     * Rozhraní nahoře, nenulová adresa rozhraní a server ve slotu 0. Jinak
     * dotaz jen vyprší v čase karty (`udp_sendto` neodejde nebo se odpověď
     * nevrátí) [z kódu lwIP; adresa 0.0.0.0 jako podmínka (hypotéza)].
     * @return 1 ano.
     */
    extern int uc3_037_net_dns_can_send ( void );

    /* --- NET, relay síťové hry (uc3_037_netgame.c) --- */

    /** @brief emuNET_init (zapnutí karty): stav NET a spojení s relay od nuly; dosavadní spojení hostitele se zruší. */
    extern void uc3_037_netgame_power_on ( void );

    /** @brief emuNET_reset (reset MZ): zavřít spojení s relay, zapomenout místnost. */
    extern void uc3_037_netgame_mz_reset ( void );

    /** @brief Odpojení modulu od vrstvy hostitele: spojení hostitele zrušit, model stavu nechat. */
    extern void uc3_037_netgame_detach ( void );

    /**
     * @brief Fakt vrstvy hostitele pro spojení s relay.
     * @param f Fakt TCP_*; číslo, které modul nezná, se ignoruje.
     */
    extern void uc3_037_netgame_on_fact ( const st_UNICARD_NET_FACT *f );

    /** @brief Tik pomalého časovače TCP pro spojení s relay. @param t Čas tiku v ms. */
    extern void uc3_037_netgame_slow_tick ( uint64_t t );

    /** @brief Rozhraní změnilo adresu: spojení s relay vázané na starou adresu padá. @param old_ip Dosavadní adresa. */
    extern void uc3_037_netgame_addr_changed ( const uint8_t old_ip[4] );

    /**
     * @brief Srovná spojení s relay se vrstvou hostitele (jako uc3_037_tcp_verify()).
     * @param check_host 1 = ověřit číslo spojení u vrstvy hostitele.
     */
    extern void uc3_037_netgame_verify ( int check_host );

    /** @brief emuNET_poll (hlavní smyčka karty): časový limit čekajícího CREATE / JOIN. */
    extern void uc3_037_netgame_poll ( void );

    /**
     * @brief relay_dns_found: výsledek dotazu DNS na jméno relay.
     * @param addr Adresa (4 B), NULL = jméno se nepřeložilo.
     */
    extern void uc3_037_netgame_dns_found ( const uint8_t *addr );

    /** @brief emu_NET.c relay_set: je nastavená relay? @return 1 ano. */
    extern int uc3_037_netgame_relay_set ( void );

    /** @brief Uloží stav NET (místnost, snímky, zprávy, spojení s relay). @param out Výstup. */
    extern void uc3_037_netgame_state_save ( GByteArray *out );

    /** @brief Načte stav NET (meze a fronta zpráv; chyba = `r->err` 1 a prázdný stav). @param r Kurzor bloku. */
    extern void uc3_037_netgame_state_load ( st_UNICARD_STATE_R *r );

    /* --- cloud (uc3_037_cloud.c) --- */

    /** @brief emuCLOUD_defaults (ETH_defaults): server `api.mzpico.com:80`. */
    extern void uc3_037_cloud_defaults ( void );

    /**
     * @brief emuCLOUD_set_host (`CLOUDHOST` v network.cfg): jméno nebo IP, volitelně `:port`, volitelně `http://`.
     * @param val Hodnota; prázdná = výchozí server.
     */
    extern void uc3_037_cloud_set_host ( const char *val );

    /** @brief emuCLOUD_init (zapnutí karty): bez požadavku, stav OFF, výchozí server; dosavadní spojení hostitele se zruší. */
    extern void uc3_037_cloud_power_on ( void );

    /** @brief Odpojení modulu od vrstvy hostitele: spojení hostitele zrušit, model stavu nechat. */
    extern void uc3_037_cloud_detach ( void );

    /**
     * @brief Fakt vrstvy hostitele pro spojení se serverem cloudu.
     * @param f Fakt TCP_*; číslo, které modul nezná, se ignoruje.
     */
    extern void uc3_037_cloud_on_fact ( const st_UNICARD_NET_FACT *f );

    /** @brief Tik pomalého časovače TCP pro spojení se serverem. @param t Čas tiku v ms. */
    extern void uc3_037_cloud_slow_tick ( uint64_t t );

    /** @brief Rozhraní změnilo adresu: spojení vázané na starou adresu padá. @param old_ip Dosavadní adresa. */
    extern void uc3_037_cloud_addr_changed ( const uint8_t old_ip[4] );

    /**
     * @brief Srovná spojení se serverem se vrstvou hostitele (jako uc3_037_tcp_verify()).
     * @param check_host 1 = ověřit číslo spojení u vrstvy hostitele.
     */
    extern void uc3_037_cloud_verify ( int check_host );

    /** @brief emuCLOUD_poll (hlavní smyčka karty): časový limit 10 s, stav OFF bez sítě, kontrola po 2 s a 60 s. */
    extern void uc3_037_cloud_poll ( void );

    /**
     * @brief cloud_dns_found: výsledek dotazu DNS na jméno serveru.
     * @param addr Adresa (4 B), NULL = jméno se nepřeložilo (chyba 1).
     */
    extern void uc3_037_cloud_dns_found ( const uint8_t *addr );

    /** @brief Uloží stav cloudu (server, požadavek, rozbor odpovědi, výpis, spojení). @param out Výstup. */
    extern void uc3_037_cloud_state_save ( GByteArray *out );

    /**
     * @brief Načte stav cloudu; soubor stahování převezme od repozitáře (uc3_037_repo_cloud_fil()).
     * @param r Kurzor bloku (při poškozeném bloku nastaví `r->err`).
     */
    extern void uc3_037_cloud_state_load ( st_UNICARD_STATE_R *r );

#ifdef __cplusplus
}
#endif

#endif /* UC3_037_NET_INT_H */
