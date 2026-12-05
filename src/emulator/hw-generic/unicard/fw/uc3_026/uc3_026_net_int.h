/*
 * File:   uc3_026_net_int.h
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
 * @file uc3_026_net_int.h
 * @brief Firmware 0.26: vnitřní rozhraní síťové části modulu (stav rozhraní lwIP, model pcb).
 *
 * Síťová část modulu je rozdělená na soubory: `uc3_026_net.c` (nastavení
 * z `network.cfg`, linka, rozhraní lwIP, klient TCP `emu_TCP.c`, DNS
 * `emu_DNS.c`, časovače, příjem faktů vrstvy hostitele) a
 * `uc3_026_net_pcb.c` (model pcb lwIP). Tento soubor sdílí stav rozhraní
 * a model pcb mezi nimi; mimo síťovou část modulu se nepoužívá.
 *
 * Časy lwIP jsou z kódu firmwaru `0b8374c` (lwIP 1.4.1, `lwipopts.h`,
 * `netconf.c`), na kartě neměřeno. Mřížky časovačů běží od zapnutí karty
 * (`LocalTime` = 0) [neověřeno: fáze časovačů karty proti emulovanému času].
 *
 * Vlákna: jen emulátorové vlákno.
 */

#ifndef UC3_026_NET_INT_H
#define UC3_026_NET_INT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#include <glib.h>

#include "unicard/unicard_state.h"
#include "unicard/unicard_net_host.h"


/** @brief Perioda kontroly linky (`phy_eth_timeout` 50 snímků VGA karty, `Eth_Link_ITHandler`, asi 1 s) v ms. */
#define UC3_026_LINK_CHECK_MS   1000
/** @brief Perioda pomalého časovače TCP (`tcp_slowtmr` každé druhé `tcp_tmr` po 250 ms) v ms. */
#define UC3_026_TCP_SLOW_MS     500
/** @brief Fáze pomalého časovače TCP od zapnutí karty v ms (první `tcp_tmr` v 250 ms volá `tcp_slowtmr`). */
#define UC3_026_TCP_SLOW_PHASE_MS 250
/** @brief Krok smyčky časovačů v ms (nejmenší společný krok mřížek). */
#define UC3_026_NET_STEP_MS     250

    /**
     * @brief Stav rozhraní lwIP karty viditelný napříč soubory (main.c, lwIP `gnetif`).
     *
     * Adresy jsou 4 bajty v pořadí na drátě (a.b.c.d). Invariant: rozhraní
     * je nahoře právě s `link` (karta ho zvedá a shazuje jen
     * v `ETH_link_callback`); adresa rozhraní je po zapnutí karty statická
     * z `network.cfg` a dál se nemění (0.26 nemá DHCP).
     */
    typedef struct st_UC3_026_NET {
        uint8_t netif_ip[4];        /**< gnetif.ip_addr (IP_ADDR). */
        uint8_t netif_mask[4];      /**< gnetif.netmask (NETMASK_ADDR). */
        uint8_t netif_gw[4];        /**< gnetif.gw (GW_ADDR). */
        uint8_t link;               /**< NETIF_FLAG_LINK_UP a zároveň netif_is_up. */
        uint64_t origin_ms;         /**< Emulovaný čas zapnutí karty (LocalTime 0). */
        uint64_t step_done;         /**< Počet zpracovaných kroků UC3_026_NET_STEP_MS od origin_ms. */
    } st_UC3_026_NET;

    /** @brief Stav rozhraní (definice v uc3_026_net.c). */
    extern st_UC3_026_NET g_uc3_026_net;

    /** @brief Emulovaný čas v ms (osa takty GDG, reset stroje ji nenuluje). @return Čas. */
    extern uint64_t uc3_026_net_now_ms ( void );

    /**
     * @brief Je adresa nulová?
     * @param a 4 bajty.
     * @return 1 = 0.0.0.0.
     */
    static inline int uc3_026_ip_is_zero ( const uint8_t a[4] ) {
        return !( a[0] | a[1] | a[2] | a[3] );
    }

    /** @brief 4 bajty adresy na adresu IPv4 vrstvy hostitele (pořadí hostitele). @param a Adresa. @return Adresa. */
    static inline uint32_t uc3_026_ip_to_host ( const uint8_t a[4] ) {
        return ( (uint32_t) a[0] << 24 ) | ( (uint32_t) a[1] << 16 ) | ( (uint32_t) a[2] << 8 ) | a[3];
    }

    /** @brief Adresa IPv4 vrstvy hostitele na 4 bajty. @param ip Adresa. @param a Výstup. */
    static inline void uc3_026_ip_from_host ( uint32_t ip, uint8_t a[4] ) {
        a[0] = (uint8_t) ( ip >> 24 );
        a[1] = (uint8_t) ( ip >> 16 );
        a[2] = (uint8_t) ( ip >> 8 );
        a[3] = (uint8_t) ip;
    }

    /* --- pcb lwIP (uc3_026_net_pcb.c) --- */

/** @brief Buffer odesílání (`TCP_SND_BUF` = 4 * `TCP_MSS`, lwipopts.h). */
#define UC3_026_TCP_SND_BUF         5840
/** @brief Nejvíc pbuf ve frontě odesílání (`TCP_SND_QUEUELEN`, lwipopts.h). */
#define UC3_026_TCP_SND_QUEUELEN    8
/** @brief Okno příjmu (`TCP_WND` = 2 * `TCP_MSS`, lwipopts.h). */
#define UC3_026_TCP_WND             2920

    /**
     * @brief Segment fronty odesílání (jen počty: data leží v st_UC3_026_PCB.tx).
     *
     * Invariant: součet `len - acked` všech segmentů = `tx_len` pcb; segmenty
     * jsou v pořadí bajtů; `out` = segment už odešel (hostiteli nebo do prázdna).
     */
    typedef struct st_UC3_026_TCP_SEG {
        uint16_t len;       /**< Bajtů v segmentu. */
        uint16_t acked;     /**< Z nich potvrzených (segment se uvolní až celý). */
        uint8_t npbuf;      /**< Počet pbuf (snd_queuelen). */
        uint8_t out;        /**< 1 = odeslaný (už se k němu nepřipojuje). */
    } st_UC3_026_TCP_SEG;

    /**
     * @brief Model jednoho pcb lwIP (`struct tcp_pcb` klienta) nad spojením vrstvy hostitele.
     *
     * Používá ho klient TCP karty (`emu_TCP.c`, pole pcb v uc3_026_net.c).
     * Stavy lwIP jen SYN_SENT (`est` = 0) a ESTABLISHED (`est` = 1); po
     * chybě nebo zavření je pcb volný (`used` = 0).
     *
     * Invarianty: `used` = 0 => `id` = 0 a prázdná fronta; `id` != 0 jen
     * s `used`; `tx_void` <= `tx_out` <= `tx_len` <= UC3_026_TCP_SND_BUF;
     * `read_total` <= `rx_total`. Vlastník: pole pcb v uc3_026_net.c.
     */
    typedef struct st_UC3_026_PCB {
        uint8_t used;               /**< pcb != NULL. */
        uint8_t est;                /**< 1 = ESTABLISHED, 0 = SYN_SENT. */
        uint8_t local_ip[4];        /**< pcb->local_ip (adresa rozhraní při navázání). */
        uint32_t id;                /**< Spojení vrstvy hostitele, 0 = žádné. */
        uint8_t syn_dead;           /**< Navazování bez odpovědi (hostitel selhal bez RST, nebo SYN z adresy 0.0.0.0): čeká na zrušení SYN. */
        uint64_t syn_deadline;      /**< Čas zrušení SYN v ms (SYN_SENT). */
        uint32_t rx_total;          /**< Přijaté bajty od navázání (rcv_nxt). */
        uint32_t read_total;        /**< Z nich potvrzené tcp_recved. */
        uint32_t ann_edge;          /**< Ohlášený pravý okraj okna (rcv_ann_right_edge) od navázání. */
        uint8_t tx[UC3_026_TCP_SND_BUF]; /**< Zapsané a nepotvrzené bajty. */
        uint32_t tx_len;            /**< Počet bajtů v tx (TCP_SND_BUF - snd_buf). */
        uint32_t tx_out;            /**< Z nich odeslané. */
        uint32_t tx_void;           /**< Z odeslaných odeslané bez linky (na konci odeslaných, čekají na opakování). */
        st_UC3_026_TCP_SEG seg[UC3_026_TCP_SND_QUEUELEN]; /**< Segmenty fronty. */
        uint8_t seg_n;              /**< Počet segmentů. */
        uint8_t queuelen;           /**< snd_queuelen. */
        int16_t rtime;              /**< Časovač opakování v pomalých ticích, -1 = neběží. */
        uint16_t rto;               /**< Mez časovače opakování v ticích. */
        uint8_t nrtx;               /**< Počet opakování. */
    } st_UC3_026_PCB;

    /**
     * @brief Událost pcb pro jeho uživatele (obdoba callbacků lwIP).
     */
    typedef enum en_UC3_026_PCB_EV {
        UC3_026_PCB_EV_NONE = 0,    /**< Nic pro uživatele. */
        UC3_026_PCB_EV_CONNECTED,   /**< `connected`: spojení navázané (pcb už ESTABLISHED, fronta odeslaná). */
        UC3_026_PCB_EV_DATA,        /**< `recv` s daty: `rx_total` už zvýšené, uživatel data zpracuje a zavolá uc3_026_pcb_output(). */
        UC3_026_PCB_EV_PEER_CLOSED, /**< `recv` s NULL: protistrana zavřela, pcb dál drží uživatel (obvykle ho zavře). */
        UC3_026_PCB_EV_ERROR        /**< `err`: lwIP pcb zrušilo (RST, vypršení, `tcp_abort`); pcb je už volné. */
    } en_UC3_026_PCB_EV;

    /** @brief pcb volné (po zapnutí karty), bez volání hostitele. @param p pcb. */
    extern void uc3_026_pcb_init ( st_UC3_026_PCB *p );

    /**
     * @brief `tcp_new` + `tcp_connect`: SYN na adresu a port.
     *
     * Bez rozhraní (`ip_route`) ERR_RTE a pcb zůstane volné. SYN ze zdrojové
     * adresy 0.0.0.0 (`IPADDR=0.0.0.0` v `network.cfg`) odpověď nedostane: spojení
     * hostitele se neotevře a pcb čeká na zrušení SYN (18 s).
     * @param p pcb (volné).
     * @param ip Cíl (4 B, pořadí na drátě).
     * @param port Port cíle.
     * @return 0 = SYN_SENT, -1 = ERR_RTE.
     * @post Při úspěchu okno příjmu hostitele UC3_026_TCP_WND.
     */
    extern int uc3_026_pcb_connect ( st_UC3_026_PCB *p, const uint8_t ip[4], uint16_t port );

    /** @brief `tcp_sndbuf`: volné místo bufferu odesílání. @param p pcb. @return Bajty. */
    extern uint32_t uc3_026_pcb_sndbuf ( const st_UC3_026_PCB *p );

    /**
     * @brief `tcp_write` s kopií: zařadí bajty do fronty, nebo vrátí ERR_MEM.
     * @param p pcb (používané).
     * @param data Bajty.
     * @param len Počet (> 0).
     * @return 0 zařazeno, -1 ERR_MEM (nic se nezařadilo).
     */
    extern int uc3_026_pcb_write ( st_UC3_026_PCB *p, const uint8_t *data, unsigned len );

    /** @brief `tcp_output`: odešle, co čeká ve frontě (jen ESTABLISHED). @param p pcb. */
    extern void uc3_026_pcb_output ( st_UC3_026_PCB *p );

    /**
     * @brief `tcp_recved`: aplikace zpracovala `n` bajtů; větší okno se ohlásí podle `tcp_update_rcv_ann_wnd`.
     * @param p pcb (ESTABLISHED).
     * @param n Bajty.
     */
    extern void uc3_026_pcb_recved ( st_UC3_026_PCB *p, uint32_t n );

    /**
     * @brief `tcp_close`: RST při nepřečtených datech, jinak FIN po odeslání fronty; SYN_SENT jen uvolní.
     * @param p pcb (volné = nic).
     * @post pcb volné.
     */
    extern void uc3_026_pcb_close ( st_UC3_026_PCB *p );

    /** @brief `tcp_abort`: RST, fronta propadne. @param p pcb (volné = nic). @post pcb volné. */
    extern void uc3_026_pcb_abort ( st_UC3_026_PCB *p );

    /**
     * @brief Fakt vrstvy hostitele pro spojení pcb (`tcp_input`).
     * @param p pcb.
     * @param f Fakt TCP_*; jiné číslo spojení než `p->id` = UC3_026_PCB_EV_NONE.
     * @return Událost pro uživatele.
     */
    extern en_UC3_026_PCB_EV uc3_026_pcb_on_fact ( st_UC3_026_PCB *p, const st_UNICARD_NET_FACT *f );

    /**
     * @brief Tik pomalého časovače TCP (`tcp_slowtmr`): zrušení SYN, opakování dat bez linky.
     * @param p pcb.
     * @param t Čas tiku v ms.
     * @return UC3_026_PCB_EV_ERROR = pcb zrušeno, jinak UC3_026_PCB_EV_NONE.
     */
    extern en_UC3_026_PCB_EV uc3_026_pcb_slow_tick ( st_UC3_026_PCB *p, uint64_t t );

    /**
     * @brief Po načtení stavu: spojení, které vrstva hostitele nezná, padá jako po RST (pravidlo výpadku).
     * @param p pcb.
     * @return UC3_026_PCB_EV_ERROR = pcb zrušeno, jinak UC3_026_PCB_EV_NONE.
     */
    extern en_UC3_026_PCB_EV uc3_026_pcb_check_host ( st_UC3_026_PCB *p );

    /** @brief Uloží pcb. @param p pcb. @param out Výstup. */
    extern void uc3_026_pcb_state_save ( const st_UC3_026_PCB *p, GByteArray *out );

    /**
     * @brief Načte pcb.
     *
     * Kontroluje meze a invarianty fronty odesílání (`tx_len`, `seg_n`,
     * `queuelen`, segmenty, `tx_void` <= `tx_out` <= `tx_len`, `nrtx`).
     * Chybné hodnoty = `r->err` 1 a volné pcb (celý stav karty se pak odmítne).
     * @param p pcb. @param r Kurzor bloku.
     */
    extern void uc3_026_pcb_state_load ( st_UC3_026_PCB *p, st_UNICARD_STATE_R *r );


#ifdef __cplusplus
}
#endif

#endif /* UC3_026_NET_INT_H */
