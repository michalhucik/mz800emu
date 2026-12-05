/*
 * File:   uc3_037_net.h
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
 * @file uc3_037_net.h
 * @brief Firmware 0.37: síť karty nad vrstvou hostitele (unicard_net_host.h).
 *
 * Model toho, co program na MZ ze síťové části firmwaru `2feaff1` vidí:
 * nastavení z `/unicard/network.cfg` (main.c ETH_tagval, INI_filecfg_radek),
 * linka a rozhraní lwIP (kabel vrstvy hostitele, kontrola asi po 1 s), adresa
 * statická nebo z DHCP (virtuální server podle INI `net_dhcp_*`), servery DNS
 * (emu_DNS.c emu_dns_servers, lwIP dns_init, DHCP), stav NTP (emu_DNS.c),
 * klient TCP (emu_TCP.c nad lwIP, spojení přes vrstvu hostitele), DNS dotaz
 * (lwIP dns_gethostbyname a dns_check_entry, resolver hostitele), NET
 * (emu_NET.c, relay síťové hry přes JSON řádky nebo WebSocket nad TCP
 * vrstvy hostitele) a svazek `cloud:` (emu_CLOUD.c, HTTP GET na `CLOUDHOST`,
 * kontrola serveru na pozadí po 60 s). Karta má čip PHY (`PHY_ETH_OK` = 1).
 *
 * Modul se při zapnutí karty zaregistruje jako příjemce faktů vrstvy hostitele
 * a při odpojení karty (uc3_037_net_detach()) se odregistruje. Stav sítě se
 * dorovnává na emulovaný čas při každém příkazu karty a na konci snímku
 * (uc3_037_net_frame()).
 *
 * Vlákna: jen emulátorové vlákno.
 */

#ifndef UC3_037_NET_H
#define UC3_037_NET_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#include "unicard/unicard_ff.h"


/** @brief NET: první kód příkazu (NETSTATUS). */
#define UC3_037_NET_CMD_FIRST   0xA0
/** @brief NET: poslední kód příkazu (NETRECV). */
#define UC3_037_NET_CMD_LAST    0xA9
/** @brief NET: nejdelší výstup příkazu (NETRECV, emu_NET.h NET_OUT_MAX). */
#define UC3_037_NET_OUT_MAX     34
/** @brief INFO bajt 3: NET k dispozici (emu_NET.h NET_INFO_FEATURE). */
#define UC3_037_NET_INFO_FEATURE 0x08

    /**
     * @brief Start karty: výchozí síť, `network.cfg`, servery DNS, NTP (main.c init_periferii).
     *
     * MAC adresa je pevná (00:1C:EE:00:00:00, odchylka: karta ji počítá z čísla
     * čipu STM32), klíč HWADDR v `network.cfg` ji přepíše jako na kartě. Linka je
     * po startu dole, první kontrola linky za 1 s. Počátek mřížek časovačů je
     * emulovaný čas volání. Modul se zaregistruje jako příjemce faktů vrstvy
     * hostitele (je-li odregistrovaný). Spojení a dotazy hostitele předchozího
     * stavu, které nový stav nedrží, se zruší při příštím dorovnání.
     * @param vol Svazek SD (čtení `network.cfg`).
     */
    extern void uc3_037_net_power_on ( st_UNICARD_FF *vol );

    /**
     * @brief Odpojení karty: zrušit spojení a dotazy hostitele, odregistrovat příjemce faktů.
     *
     * Volá se při odpojení karty a při načtení stavu "karta odpojená" nebo
     * jiného firmwaru. Model stavu sítě zůstane (další zapnutí ho přepíše).
     */
    extern void uc3_037_net_detach ( void );

    /** @brief Konec snímku: dorovnání časovačů sítě na emulovaný čas (linka, DHCP, TCP, DNS, NTP). */
    extern void uc3_037_net_frame ( void );

    /**
     * @brief Znovu načíst `network.cfg` a použít ho (ETH_reload + LwIP_Apply_Config).
     *
     * Volá SETCONFIG NETWORK a RESTART. MAC zůstává. Nová adresa rozhraní
     * zruší spojení TCP vázané na starou; s DHCP začne DHCP znovu (s linkou).
     * @param vol Svazek SD.
     */
    extern void uc3_037_net_reload ( st_UNICARD_FF *vol );

    /** @brief Reset MZ: emuNET_reset (zavřít spojení s relay, opustit místnost, vynulovat stav NET). */
    extern void uc3_037_net_mz_reset ( void );

    /**
     * @brief Zapíše stav sítě (nastavení z network.cfg a ETH_defaults, TCP, DNS, NET) do bloku stavu.
     * @param out Výstup.
     */
    extern void uc3_037_net_state_save ( GByteArray *out );

    /**
     * @brief Načte stav sítě z bloku (uc3_037_net_state_save()).
     *
     * Čísla spojení a dotazů vrstvy hostitele se ověří při příštím dorovnání
     * (záznam vstupů obnovuje stav vrstvy až po snapshotu): spojení, které
     * vrstva nezná, je ve stavu 3, dotaz, na který nečeká, skončí v čase karty.
     * @param r Kurzor bloku (při poškozeném bloku nastaví `r->err`).
     */
    extern void uc3_037_net_state_load ( st_UNICARD_STATE_R *r );

    /**
     * @brief Řádky STATUS od IPADDR po DHCP (cfg_status, `KLÍČ=hodnota` a LF).
     * @param out Výstup (aspoň 256 B).
     * @return Délka textu.
     */
    extern int uc3_037_net_status_lines ( char *out );

    /** @brief Stav NTP pro STATUS (emu_ntp_state). @return Text. */
    extern const char* uc3_037_net_ntp_state ( void );

    /**
     * @brief Stav cloudu pro STATUS (emuCLOUD_health).
     * @return "OFF" bez linky, "WAIT" ještě neověřeno, "OK" server odpověděl (i 404), "FAIL" neodpověděl.
     */
    extern const char* uc3_037_net_cloud_health ( void );

    /** @brief INFO bajt 3 (NET 08h, NTP 10h, cloud 01h). @return Bajt. */
    extern uint8_t uc3_037_net_info_byte3 ( void );

    /** @brief Cloud dostupný (emuCLOUD_available: linka, rozhraní, server). @return 1 ano. */
    extern int uc3_037_net_cloud_available ( void );

    /* --- svazek cloud: (uc3_037_cloud.c, emu_CLOUD.h) --- */

/** @brief CLOUD_ERR_NOT_CONNECTED: bez sítě, DNS nebo spojení selhalo. */
#define UC3_037_CLOUD_ERR_NOT_CONNECTED 1
/** @brief CLOUD_ERR_TIMEOUT: server 10 s neposlal data. */
#define UC3_037_CLOUD_ERR_TIMEOUT       2
/** @brief CLOUD_ERR_FAILED: odpověď není 200 (např. 404), spojení přerušené. */
#define UC3_037_CLOUD_ERR_FAILED        3
/** @brief CLOUD_ERR_TOO_LARGE: výpis adresáře se nevejde do 8 KB. */
#define UC3_037_CLOUD_ERR_TOO_LARGE     4
/** @brief CLOUD_ERR_BUSY: už běží jiný požadavek. */
#define UC3_037_CLOUD_ERR_BUSY          5
/** @brief CLOUD_ERR_INVALID: špatná odpověď, neúplný MZF, dlouhá cesta. */
#define UC3_037_CLOUD_ERR_INVALID       7
/** @brief CLOUD_ERR_FS: chyba zápisu na SD, FRESULT vrátí uc3_037_cloud_fresult(). */
#define UC3_037_CLOUD_ERR_FS            0x80
/** @brief CLOUD_RUNNING: požadavek běží. */
#define UC3_037_CLOUD_RUNNING           ( -1 )
/** @brief CLOUD_LIST_MAX: výpis adresáře jako text FILELIST. */
#define UC3_037_CLOUD_LIST_MAX          8192

    /** @brief emuCLOUD_is_path: cesta začíná `cloud:` (bez ohledu na velikost písmen). @param path Cesta. @return 1 ano. */
    extern int uc3_037_cloud_is_path ( const char *path );

    /**
     * @brief emuCLOUD_list: spustí výpis adresáře na pozadí (kontrolu na pozadí přeruší).
     * @param path Cesta `cloud:/...`.
     * @return 0 = běží, jinak UC3_037_CLOUD_ERR_* (BUSY, NOT_CONNECTED, INVALID).
     */
    extern int uc3_037_cloud_list ( const char *path );

    /**
     * @brief emuCLOUD_get: spustí stažení souboru do otevřeného souboru na pozadí.
     * @param path Cesta `cloud:/...`.
     * @param out Soubor otevřený pro zápis (vlastník volající; musí zůstat otevřený do výsledku).
     * @return 0 = běží, jinak UC3_037_CLOUD_ERR_*.
     */
    extern int uc3_037_cloud_get ( const char *path, st_UNICARD_FF_FIL *out );

    /**
     * @brief emuCLOUD_result: výsledek požadavku; po výsledku je modul volný a stav cloudu podle odpovědi.
     * @return UC3_037_CLOUD_RUNNING, 0 = hotovo, jinak UC3_037_CLOUD_ERR_* (bez požadavku FAILED).
     */
    extern int uc3_037_cloud_result ( void );

    /** @brief emuCLOUD_fresult: FRESULT zápisu při UC3_037_CLOUD_ERR_FS. @return FRESULT. */
    extern uint8_t uc3_037_cloud_fresult ( void );

    /** @brief emuCLOUD_percent: průběh stahování 0 až 99 (podle hlavičky MZF nebo Content-Length). @return Procenta. */
    extern uint8_t uc3_037_cloud_percent ( void );

    /** @brief emuCLOUD_cancel (STORNO, RESET): zavře spojení, modul volný. */
    extern void uc3_037_cloud_cancel ( void );

    /**
     * @brief emuCLOUD_list_text: výpis po uc3_037_cloud_list() (`jméno[/]` 0Dh `velikost` 0Dh).
     * @param[out] len Délka textu.
     * @return Text (statický buffer modulu, platí do dalšího výpisu).
     */
    extern const char* uc3_037_cloud_list_text ( uint16_t *len );

    /** @brief TCPIP: adresa serveru. @param ip 4 bajty (pořadí na sběrnici). */
    extern void uc3_037_tcp_set_addr ( const uint8_t ip[4] );
    /** @brief TCPPORT: port serveru. @param port Port. */
    extern void uc3_037_tcp_set_port ( uint16_t port );
    /**
     * @brief TCPOPEN (emuTCP_open): zavře předchozí spojení, stav 1 a navázání přes hostitele.
     *
     * Bez linky hned stav 3 (ERR_RTE); s adresou rozhraní 0.0.0.0 SYN bez
     * odpovědi (stav 3 za 18 s, nebo dřív při změně adresy).
     */
    extern void uc3_037_tcp_open ( void );
    /** @brief TCPCLOSE (emuTCP_close): zavře spojení (RST při nepřečtených datech, jinak FIN), stav NONE; přijatá data zůstanou. */
    extern void uc3_037_tcp_close ( void );
    /**
     * @brief TCPSEND (emuTCP_send): zařadí data k odeslání, jen ve stavu 2.
     *
     * Co se nevejde do bufferu odesílání (5840 B) nebo fronty (8 pbuf), karta
     * tiše zahodí (výsledek `tcp_write` firmware nekontroluje). Bez `now`
     * data čekají na příští odeslání (příchozí segment, uvolnění okna).
     * @param data Bajty.
     * @param len Počet bajtů (bez bitu 15).
     * @param now Bit 15 délky: hned odeslat (`tcp_output`).
     */
    extern void uc3_037_tcp_send ( const uint8_t *data, unsigned len, int now );
    /**
     * @brief TCPSTATUS: 10 bajtů (připojeno, stav, bajty k přečtení, IP, port).
     * @param out Výstup 10 B.
     */
    extern void uc3_037_tcp_status ( uint8_t out[10] );
    /**
     * @brief TCPRECV (emuTCP_recv): přijatá data; přečtené místo uvolní okno příjmu.
     * @param out Data.
     * @param len Nejvýš bajtů.
     * @return Počet bajtů.
     */
    extern int uc3_037_tcp_recv ( uint8_t *out, int len );

    /**
     * @brief DNSREQ (emuDNSREQ nad lwIP dns_gethostbyname, jméno přeloží resolver hostitele).
     * @param name Jméno (ukončené nulou).
     */
    extern void uc3_037_dns_req ( const char *name );
    /**
     * @brief DNSRES: stav dotazu a adresa.
     * @param[out] ip Poslední přeložená adresa (4 B).
     * @return Stav 0 nic, 1 překládá, 2 hotovo, 3 neznámé jméno, 4 špatný parametr.
     */
    extern uint8_t uc3_037_dns_res ( uint8_t ip[4] );

    /**
     * @brief Formát parametrů příkazu NET (emuNET_param_format).
     * @param cmd Kód A0h až A9h.
     * @return Formát pro InputParams, "" = bez parametrů.
     */
    extern const char* uc3_037_net_param_format ( uint8_t cmd );

    /**
     * @brief Vykoná příkaz NET (emuNET_exec).
     *
     * NETCREATE a NETJOIN otevřou spojení s relay a čekají na její odpověď
     * (návrat -1, výsledek přes uc3_037_net_async_poll()).
     * @param cmd Kód.
     * @param p Parametry.
     * @param out Výstup (UC3_037_NET_OUT_MAX).
     * @param[out] out_len Délka výstupu.
     * @return 0 = OK, -1 = čeká na relay, jinak kód chyby NET (8 NOROOM,
     *         9 NOLINK, 10 PARAM, 11 FULL).
     * @note Vedlejší efekty: volání vrstvy hostitele (spojení s relay).
     */
    extern int uc3_037_net_exec ( uint8_t cmd, const uint8_t *p, uint8_t *out, int *out_len );

    /**
     * @brief Dokončení čekajícího NETCREATE / NETJOIN (emuNET_async_poll, při čtení stavu).
     * @param out Výstup (UC3_037_NET_OUT_MAX).
     * @param[out] out_len Délka výstupu.
     * @return 0 = stále čeká, 1 = hotovo (výstup vyplněn, i bez čekajícího
     *         příkazu), > 1 = kód chyby NET.
     */
    extern int uc3_037_net_async_poll ( uint8_t *out, int *out_len );

    /** @brief Nový příkaz ruší čekající NETCREATE / NETJOIN (emuNET_cancel); spojení s relay zůstane. */
    extern void uc3_037_net_cancel ( void );

#ifdef __cplusplus
}
#endif

#endif /* UC3_037_NET_H */
