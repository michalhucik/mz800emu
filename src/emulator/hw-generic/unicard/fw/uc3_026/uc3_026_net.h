/*
 * File:   uc3_026_net.h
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
 * @file uc3_026_net.h
 * @brief Firmware 0.26: síť karty nad vrstvou hostitele (unicard_net_host.h).
 *
 * Model toho, co program na MZ ze síťové části firmwaru `0b8374c` vidí:
 * nastavení z `/unicard/unicard.cfg` (sekce `[NETWORK]`) a
 * `/unicard/network.cfg` (main.c ETH_tagval, INI_filecfg), linka a rozhraní
 * lwIP (kabel vrstvy hostitele, kontrola asi po 1 s, jen statická adresa),
 * klient TCP (emu_TCP.c nad lwIP, spojení přes vrstvu hostitele) a DNS
 * dotaz (emu_DNS.c, lwIP dns_gethostbyname bez dns_tmr, resolver
 * hostitele). Karta má čip PHY (`PHY_ETH_OK` = 1).
 *
 * Modul se při zapnutí karty zaregistruje jako příjemce faktů vrstvy
 * hostitele a při odpojení karty (uc3_026_net_detach()) se odregistruje.
 * Stav sítě se dorovnává na emulovaný čas při každém síťovém příkazu karty
 * a na konci snímku (uc3_026_net_frame()).
 *
 * Vlákna: jen emulátorové vlákno.
 */

#ifndef UC3_026_NET_H
#define UC3_026_NET_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#include <glib.h>

#include "unicard/unicard_ff.h"
#include "unicard/unicard_state.h"


    /**
     * @brief Zapnutí karty: stav sítě po zapnutí a nastavení ze souborů karty.
     *
     * Pořadí jako `init_periferii` (main.c 0.26): sekce `[NETWORK]`
     * z `/unicard/unicard.cfg` (INI_init), výchozí MAC, adresa, maska a brána,
     * `/unicard/network.cfg` (ETH_filecfg), rozhraní lwIP dole (první kontrola
     * linky za 1 s), prázdná tabulka DNS. Dosavadní spojení a dotazy vrstvy
     * hostitele se zruší (při příštím dorovnání, nedrží-li je nový stav).
     * Modul se zaregistruje jako příjemce faktů vrstvy hostitele.
     * @param vol Svazek SD karty (připojený nebo nepřipojený; bez souborů platí výchozí hodnoty).
     */
    extern void uc3_026_net_power_on ( st_UNICARD_FF *vol );

    /**
     * @brief Odpojení modulu od vrstvy hostitele (odpojení karty, jiný stav).
     *
     * Spojení a dotazy vrstvy hostitele se zruší, příjemce faktů se odregistruje;
     * model stavu karty zůstane.
     */
    extern void uc3_026_net_detach ( void );

    /** @brief Konec snímku: dorovnání sítě na emulovaný čas (linka, časovače TCP). */
    extern void uc3_026_net_frame ( void );

    /** @brief TCPIP (emuTCP_set_addr). @param ip Adresa (4 B, pořadí na sběrnici). */
    extern void uc3_026_net_tcp_set_addr ( const uint8_t ip[4] );

    /** @brief TCPPORT (emuTCP_set_port). @param port Port. */
    extern void uc3_026_net_tcp_set_port ( uint16_t port );

    /**
     * @brief TCPOPEN (emuTCP_open): zavře uložené spojení, vyprázdní buffer, `tcp_new` + `tcp_connect`.
     *
     * Bez linky se pcb ztratí (ERR_RTE, firmware ho neuvolní); po deseti
     * ztrátách už `tcp_new` nedá pcb do vypnutí karty. Spojení se uloží až
     * po navázání (callback `connected`).
     */
    extern void uc3_026_net_tcp_open ( void );

    /** @brief TCPCLOSE (emuTCP_close): zavře jen uložené spojení (rozpracované pokusy a sirotci zůstanou). */
    extern void uc3_026_net_tcp_close ( void );

    /**
     * @brief TCPSTATUS: {pcb != NULL, 0, přijato (2 B LE), adresa (4 B), port (2 B LE)}.
     * @param[out] out 10 bajtů.
     */
    extern void uc3_026_net_tcp_status ( uint8_t out[10] );

    /**
     * @brief TCPRECV (emuTCP_recv): přečte z bufferu karty (i bez spojení).
     * @param[out] out Cíl.
     * @param len Požadovaný počet bajtů.
     * @return Přečteno bajtů.
     */
    extern int uc3_026_net_tcp_recv ( uint8_t *out, int len );

    /**
     * @brief TCPSEND (emuTCP_send): jen s uloženým spojením; plná fronta tiše zahodí.
     * @param data Bajty.
     * @param len Počet.
     * @param now 1 = `tcp_output` hned (bit 15 délky).
     */
    extern void uc3_026_net_tcp_send ( const uint8_t *data, unsigned len, int now );

    /**
     * @brief DNSREQ (emuDNSREQ): číselné jméno nebo jméno v tabulce hned, jinak dotaz.
     * @param name Jméno (ukončené nulou).
     */
    extern void uc3_026_net_dns_req ( const char *name );

    /**
     * @brief DNSRES (emuDNSRES).
     * @param[out] ip Poslední adresa (4 B).
     * @return Stav (0 klid, 1 dotaz běží, 2 přeloženo, 3 neznámé jméno, 4 chybné argumenty).
     */
    extern uint8_t uc3_026_net_dns_res ( uint8_t ip[4] );

    /** @brief Uloží stav sítě do bloku karty. @param out Výstup. */
    extern void uc3_026_net_state_save ( GByteArray *out );

    /**
     * @brief Načte stav sítě z bloku karty.
     *
     * Spojení a dotazy vrstvy hostitele se ověří při příštím dorovnání (ty,
     * které vrstva nezná, padají jako po výpadku).
     * @pre uc3_026_net_power_on() proběhlo (příjemce faktů zaregistrovaný).
     * @param r Kurzor bloku (při poškozeném bloku nastaví `r->err`).
     */
    extern void uc3_026_net_state_load ( st_UNICARD_STATE_R *r );

#ifdef __cplusplus
}
#endif

#endif /* UC3_026_NET_H */
