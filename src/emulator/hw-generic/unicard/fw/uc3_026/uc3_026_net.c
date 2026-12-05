/*
 * File:   uc3_026_net.c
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
 * @file uc3_026_net.c
 * @brief Firmware 0.26: síť karty nad vrstvou hostitele (kontrakt v uc3_026_net.h).
 *
 * Přepis částí zdrojáku `0b8374c` (unicard-mk3b): main.c (INI_init,
 * ETH_filecfg, ETH_tagval, getip, INI_filecfg, INI_filecfg_radek,
 * INI_section, init_periferii, Eth_Link_ITHandler), stm32f4x7_eth_bsp.c
 * (ETH_link_callback), netconf.c (LwIP_Periodic_Handle), emu_TCP.c,
 * emu_DNS.c a z lwIP 1.4.1 tcp.c (tcp_alloc, tcp_kill_prio) a dns.c
 * (dns_gethostbyname, dns_lookup, dns_enqueue, dns_check_entry, dns_recv).
 * Model jednoho pcb je v uc3_026_net_pcb.c. Rozbor a rozhodnutí: oddíl 17
 * plánu E7b (E7b6-3 až E7b6-6: věrně podle zdroje).
 *
 * Linka: karta čte stav PHY jednou za asi 1 s; tady se v mřížce 1 s od
 * zapnutí karty čte linka vrstvy hostitele (unicard_net_host_get_link()).
 * Zapojení zvedne rozhraní lwIP se statickou adresou z `network.cfg`,
 * vytažení ho shodí (adresa zůstane). Verze 0.26 nemá DHCP ani NTP.
 *
 * Klient TCP (emu_TCP.c 0.26):
 *
 *  - uložené pcb (`pcb`) vzniká až v callbacku `connected`, tam se teprve
 *    zaregistrují `recv` a `err`; TCPSTATUS bajt 0 = uložené pcb != NULL,
 *    bajt 1 vždy 0; chyba navazování (RST, SYN bez odpovědi po 18 s) je
 *    pro program neviditelná;
 *  - TCPOPEN bez linky: `tcp_connect` = ERR_RTE, pcb z `tcp_new` se
 *    neuvolní; pool má `MEMP_NUM_TCP_PCB` 10 pcb, `tcp_alloc` při plném
 *    poolu zruší nejdéle nečinné živé pcb (`tcp_kill_prio`), ztracená pcb
 *    zrušit neumí, takže po deseti ztrátách TCPOPEN do vypnutí karty nic;
 *  - dva TCPOPEN během navazování: uloží se pcb, které se navázalo později,
 *    dřívější zůstane se zaregistrovanými callbacky ("sirotek"): jeho data
 *    jdou do téhož bufferu, jeho zavření protistranou nebo chyba zavře
 *    uložené spojení;
 *  - příjem: `tcp_recved` celé délky hned (okno se vrátí bez řízení toku),
 *    do bufferu 1024 B se vejde jen část, zbytek se ztratí (rozhodnutí O7:
 *    jen ztráta nad 1024 B, ne "jen první pbuf");
 *  - zavření protistranou a chyba: `app_close_conn` nad uloženým pcb
 *    (FIN, `pcb` = NULL), data v bufferu zůstanou, TCPRECV čte i bez spojení.
 *    Chyba uloženého pcb samého: lwIP ho už uvolnilo, model jen `pcb` = NULL
 *    [neověřeno: na kartě volá `tcp_close` nad uvolněným pcb].
 *
 * Zavřená pcb model zapomene hned (stavy FIN_WAIT, LAST_ACK a TIME_WAIT
 * nepočítá): odchylka jen pro krajní případ plného poolu.
 *
 * DNS (emu_DNS.c 0.26, lwIP dns.c bez dns_tmr, oddíl 17.3 plánu E7b):
 * dotaz se posílá jen jednou (`dns_check_entry` ve stavu NEW z
 * `dns_enqueue`); bez linky nikdy neodejde a položka zůstane ASKING navždy.
 * Karta se ptá vždy serveru ve slotu 0 (208.67.222.222), `network.cfg`
 * na to vliv nemá; emulátor přeloží jméno resolverem hostitele (odchylka).
 * Přeložené jméno (DONE) zůstane v tabulce do vypnutí karty (bez dns_tmr
 * se TTL nesnižuje) a další dotaz na ně je hotový hned (dns_lookup). Plná
 * tabulka bez volné položky přepíše nejstarší hotovou podle `seqno`.
 * Odpověď NXDOMAIN uvolní položku (stav 3); selhání resolveru bez odpovědi
 * (vypršení, politika) nechá položku ASKING navždy (odpověď karty nepřišla).
 *
 * Fakty vrstvy hostitele (spojení, dotazy) přijímá net_sink(). Stav se
 * dorovnává na emulovaný čas při každém síťovém příkazu karty a na konci
 * snímku.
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
#include "emulator/mzarch/mzarch_platform.h"
#include "uc3_026_net.h"
#include "uc3_026_net_int.h"


/* ------------------------------------------------------------------------
 * Stav
 * ------------------------------------------------------------------------ */

st_UC3_026_NET g_uc3_026_net;

/** @brief Krátké jméno stavu rozhraní v tomto souboru. */
#define s_net g_uc3_026_net

/** @brief Velikost poolu pcb (`MEMP_NUM_TCP_PCB`, lwipopts.h). */
#define MEMP_NUM_TCP_PCB    10
/** @brief Buffer příjmu karty (`BUFMAX` v emu_TCP.c 0.26). */
#define TCP_BUFMAX          1024

/** @brief Počet položek tabulky DNS (lwIP 1.4.1 opt.h DNS_TABLE_SIZE 4, lwipopts.h ho nemění). */
#define DNS_TABLE_SIZE      4
/** @brief Nejdelší jméno (lwIP DNS_MAX_NAME_LENGTH). */
#define DNS_MAX_NAME_LENGTH 256

/** @brief Stavy položky tabulky DNS (lwIP dns.c; NEW se v modelu hned mění na ASKING). */
enum { DNS_STATE_UNUSED = 0, DNS_STATE_ASKING, DNS_STATE_DONE };

/** @brief Stavy DNSRES (emu_DNS.h). */
enum { DNS_IDLE = 0, DNS_NAME_RESOLVING, DNS_NAME_RESOLVED, DNS_UNKNOWN_HOST, DNS_BAD_ARGS };

/**
 * @brief Klient TCP (emu_TCP.c 0.26) a pool pcb lwIP.
 *
 * Invarianty: `cur` je -1, nebo index používaného navázaného pcb;
 * počet používaných pcb + `lost` <= MEMP_NUM_TCP_PCB; `len` <= TCP_BUFMAX.
 * Používané navázané pcb mají zaregistrované callbacky `recv` a `err`
 * (firmware je registruje v `connected`), pcb ve stavu SYN_SENT ne.
 */
static struct {
    uint8_t addr[4];                    /**< emuTCP_addr (pořadí na sběrnici). */
    uint16_t port;                      /**< emuTCP_port. */
    uint8_t buf[TCP_BUFMAX];            /**< tcp_buff. */
    uint32_t len;                       /**< tcp_len. */
    int8_t cur;                         /**< Uložené pcb (`pcb`), -1 = NULL. */
    uint8_t lost;                       /**< pcb ztracená po ERR_RTE (obsazují pool do vypnutí karty). */
    uint32_t ticks;                     /**< tcp_ticks (pomalé tiky od zapnutí karty). */
    uint32_t reg_seq;                   /**< Počítadlo pořadí zařazení pcb do `tcp_active_pcbs`. */
    st_UC3_026_PCB pcb[MEMP_NUM_TCP_PCB]; /**< Pool pcb. */
    uint32_t tmr[MEMP_NUM_TCP_PCB];     /**< pcb->tmr: tcp_ticks při vzniku a při posledním přijatém segmentu. */
    uint32_t reg[MEMP_NUM_TCP_PCB];     /**< Pořadí zařazení (menší = starší, `tcp_kill_prio` ho při shodě nečinnosti volí). */
} s_tcp;

/** @brief Spojení hostitele z doby před zapnutím karty nebo načtením stavu: zruší se, nedrží-li je nový stav. */
static uint32_t s_tcp_orphan[MEMP_NUM_TCP_PCB];

/**
 * @brief DNS (emu_DNS.c 0.26 a tabulka lwIP).
 *
 * Invariant: `qid` != 0 jen u položky ASKING, jejíž dotaz vrstva hostitele
 * ještě vyřizuje; ASKING s `qid` 0 už odpověď nedostane.
 */
static struct {
    uint8_t state;                      /**< state (emuDNSRES). */
    uint8_t addr[4];                    /**< dns_addr. */
    int req_cnt;                        /**< req_cnt (callback_arg dotazu). */
    uint8_t seqno;                      /**< dns_seqno (u8_t, přetéká). */
    struct {
        uint8_t st;                     /**< DNS_STATE_*. */
        uint8_t seqno;                  /**< seqno položky. */
        int arg;                        /**< callback_arg (req_cnt dotazu). */
        uint32_t qid;                   /**< Dotaz vrstvy hostitele, 0 = žádný. */
        uint8_t ip[4];                  /**< ipaddr (DONE). */
        char name[DNS_MAX_NAME_LENGTH]; /**< name. */
    } ent[DNS_TABLE_SIZE];              /**< Položky tabulky DNS, DNS_TABLE_SIZE (odvozeno z použití). */
} s_dns;

/** @brief Dotazy hostitele z doby před zapnutím karty nebo načtením stavu (zruší se, nedrží-li je nový stav). */
static uint32_t s_dns_orphan[DNS_TABLE_SIZE];

/** @brief Statická adresa z nastavení (IP_ADDR, NETMASK_ADDR, GW_ADDR), platí jen během zapnutí karty. */
static struct {
    uint8_t ip[4];          /**< IP_ADDR. */
    uint8_t mask[4];        /**< NETMASK_ADDR. */
    uint8_t gw[4];          /**< GW_ADDR. */
} s_cfg;

/** @brief Modul je zaregistrovaný jako příjemce faktů vrstvy hostitele. */
static int s_sink_on = 0;
/** @brief Po načtení stavu ověřit čísla spojení a dotazů u vrstvy hostitele (při příštím net_sync()). */
static int s_verify = 0;
/** @brief Probíhá net_sync() (ochrana proti vnoření). */
static int s_in_sync = 0;


uint64_t uc3_026_net_now_ms ( void ) {
    return ( (uint64_t) gdg_get_total_ticks ( ) * 1000ULL ) / (uint64_t) GDGCLK_BASE;
}


/* ------------------------------------------------------------------------
 * unicard.cfg a network.cfg (main.c 0.26)
 * ------------------------------------------------------------------------ */

/** @brief Sekce INI (main.c INI_SECTION_*). */
enum { INI_SECTION_MZ = 1, INI_SECTION_NONE = 2, INI_SECTION_NET = 3 };

/** @brief main.c is_alphanum (bajty nad 7Fh nejsou: char karty je bez znaménka). @param c Znak. @return 1 ano. */
static int is_alphanum ( char c ) {
    return ( ( c >= 'A' ) && ( c <= 'Z' ) ) || ( ( c >= 'a' ) && ( c <= 'z' ) ) || ( ( c >= '0' ) && ( c <= '9' ) ) || ( c == '_' );
}

/** @brief main.c is_comment. @param c Znak. @return 1 ano. */
static int is_comment ( char c ) {
    return ( c == '#' ) || ( c == ';' );
}

/**
 * @brief main.c getip: "a.b.c.d" na 4 bajty.
 * @param s Text.
 * @param[out] b 4 bajty.
 * @return 1 = platná adresa, 0 = 0FFFFFFFFh (neplatná, i text 255.255.255.255).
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
    if ( i != 4 ) return 0;
    /* (unsigned) res == 0xFFFFFFFF: firmware ji nerozezná od chyby */
    return !( ( b[0] == 0xFF ) && ( b[1] == 0xFF ) && ( b[2] == 0xFF ) && ( b[3] == 0xFF ) );
}

/**
 * @brief main.c ETH_tagval 0.26: klíč sekce NETWORK (porovnání strstr, pořadí větví rozhoduje).
 *
 * HWADDR (MAC), DNSADDR2 a DNSADDR program na MZ ve verzi 0.26 nevidí
 * (karta se ptá vždy serveru ve slotu 0, viz hlavička souboru): klíče se
 * přijmou bez účinku, ale v pořadí větví firmwaru, aby klíč padl do téže
 * větve. Klíče za TCPPORT (FTP_NAME a další) jsou bez účinku.
 * @param tag Klíč (velká písmena).
 * @param val Hodnota.
 */
static void eth_tagval ( const char *tag, const char *val ) {
    uint8_t ip[4];
    if ( strstr ( tag, "HWADDR" ) ) {
        /* MAC_ADDR: program na MZ ji nevidí */
    } else if ( strstr ( tag, "IPADDR" ) ) {
        if ( getip ( val, ip ) ) memcpy ( s_cfg.ip, ip, 4 );
    } else if ( strstr ( tag, "NETMASK" ) ) {
        if ( getip ( val, ip ) ) memcpy ( s_cfg.mask, ip, 4 );
    } else if ( strstr ( tag, "GATEWAY" ) ) {
        if ( getip ( val, ip ) ) memcpy ( s_cfg.gw, ip, 4 );
    } else if ( strstr ( tag, "DNSADDR2" ) ) {
        /* DNS_ADDR[4..7]: dns_setserver do slotu, na který se dotaz nedostane */
    } else if ( strstr ( tag, "DNSADDR" ) ) {
        /* DNS_ADDR[0..3]: totéž */
    } else if ( strstr ( tag, "TCPADDR" ) ) {
        if ( getip ( val, ip ) ) memcpy ( s_tcp.addr, ip, 4 );
    } else if ( strstr ( tag, "TCPPORT" ) ) {
        s_tcp.port = (uint16_t) atoi ( val );
    }
}

/**
 * @brief main.c INI_section 0.26: `[MZ]` nebo jméno sestavení ("MZ700", "MZ1500") = sekce MZ.
 * @param s Jméno sekce (velkými písmeny).
 * @param section Výstup.
 */
static void ini_section ( const char *s, char *section ) {
    /* version.c: sestavení MZ700_ONLY "MZ700", MZ1500 "MZ1500" */
    const char *app = ( g_mzarch_platform_numeric == 1500 ) ? "MZ1500" : "MZ700";
    if ( *s ) {
        if ( !strcmp ( s, "MZ" ) ) *section = INI_SECTION_MZ;
        else if ( !strcmp ( s, app ) ) *section = INI_SECTION_MZ;
        else if ( !strcmp ( s, "NETWORK" ) ) *section = INI_SECTION_NET;
        else *section = INI_SECTION_NONE;
    } else {
        *section = INI_SECTION_NONE;
    }
}

/**
 * @brief main.c INI_filecfg_radek 0.26: řádek INI (mění řádek na místě); tady jen sekce NETWORK.
 *
 * Sekce MZ (INI_tagval: QD_CHANGE, hardware karty) čte repozitář modulu
 * zvlášť (uc3_026_repo.c qdc_ini_line()).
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
                ini_section ( tag, section );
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
 * @brief main.c INI_filecfg 0.26: soubor po bajtech, řádky do 255 znaků.
 *
 * Konec řádku CR nebo LF; poslední řádek bez CR/LF na konci souboru verze
 * 0.26 nezpracuje (opravené až ve 0.37).
 * @param vol Svazek SD.
 * @param sec Sekce na začátku souboru.
 * @param path Cesta na kartě.
 */
static void ini_file ( st_UNICARD_FF *vol, char sec, const char *path ) {
    char section = sec;
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    char line[256];
    int i = 0;
    uint32_t j;
    if ( FR_OK != unicard_ff_open ( vol, &f, path, FA_READ ) ) return;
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
    }
    unicard_ff_close ( &f );
}


/* ------------------------------------------------------------------------
 * Klient TCP (emu_TCP.c 0.26) a pool pcb (lwIP tcp.c)
 * ------------------------------------------------------------------------ */

/** @brief app_close_conn: uložené pcb `tcp_close` (FIN; uvolněné pcb nic) a `pcb` = NULL. */
static void app_close_conn ( void ) {
    if ( s_tcp.cur < 0 ) return;
    uc3_026_pcb_close ( &s_tcp.pcb[s_tcp.cur] );
    s_tcp.cur = -1;
}


/**
 * @brief Událost pcb `i` pro emu_TCP.c (callbacky lwIP).
 *
 * Callbacky `recv` a `err` má jen pcb navázané (registrace v `connected`);
 * chyba pcb bez nich (SYN_SENT) je tichá.
 * @param i Index pcb.
 * @param had_cb pcb mělo před událostí zaregistrované callbacky (bylo navázané).
 * @param ev Událost.
 * @param f Fakt s daty (jen UC3_026_PCB_EV_DATA), jinak NULL.
 */
static void tcp_pcb_event ( int i, int had_cb, en_UC3_026_PCB_EV ev, const st_UNICARD_NET_FACT *f ) {
    st_UC3_026_PCB *p = &s_tcp.pcb[i];
    switch ( ev ) {
        case UC3_026_PCB_EV_CONNECTED:
            /* tcp_callback_connected: recv, err, pcb = pcb_new (dřívější uložené zůstane jako sirotek) */
            s_tcp.cur = (int8_t) i;
            break;
        case UC3_026_PCB_EV_DATA:
        {
            /* tcp_callback_received: tcp_recved(tot_len) hned, kopie jen do volného místa */
            uint32_t n = f->len;
            if ( n > TCP_BUFMAX - s_tcp.len ) n = TCP_BUFMAX - s_tcp.len;
            memcpy ( &s_tcp.buf[s_tcp.len], f->data, n );
            s_tcp.len += n;
            uc3_026_pcb_recved ( p, f->len );
            uc3_026_pcb_output ( p );
            break;
        }
        case UC3_026_PCB_EV_PEER_CLOSED:
            /* recv s NULL: app_close_conn nad uloženým pcb (ne nad tím, které zavřelo) */
            app_close_conn ( );
            break;
        case UC3_026_PCB_EV_ERROR:
            /* tcp_callback_error: app_close_conn (je-li to uložené pcb, už je volné) */
            if ( had_cb ) app_close_conn ( );
            break;
        default:
            break;
    }
}


/**
 * @brief Volné místo v poolu pcb (memp_malloc MEMP_TCP_PCB).
 * @return Index volného pcb, -1 = pool plný (živá i ztracená pcb).
 */
static int tcp_pool_free ( void ) {
    int used = 0, freei = -1;
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        if ( s_tcp.pcb[i].used ) used++;
        else if ( freei < 0 ) freei = i;
    }
    if ( used + s_tcp.lost >= MEMP_NUM_TCP_PCB ) return -1;
    return freei;
}


/**
 * @brief tcp_kill_prio(TCP_PRIO_NORMAL): `tcp_abort` nejdéle nečinného živého pcb.
 *
 * Všechna pcb karty mají prioritu TCP_PRIO_NORMAL. Nečinnost = `tcp_ticks -
 * pcb->tmr`; při shodě vyhraje pcb dál v seznamu `tcp_active_pcbs` (lwIP
 * zařazuje na začátek, tedy dřív zařazené). Ztracená pcb v seznamu nejsou.
 */
static void tcp_kill_prio ( void ) {
    int victim = -1;
    uint32_t inactivity = 0;
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        if ( !s_tcp.pcb[i].used ) continue;
        uint32_t d = s_tcp.ticks - s_tcp.tmr[i];
        if ( ( victim < 0 ) || ( d > inactivity ) || ( ( d == inactivity ) && ( s_tcp.reg[i] < s_tcp.reg[victim] ) ) ) {
            victim = i;
            inactivity = d;
        }
    }
    if ( victim < 0 ) return;
    int had_cb = s_tcp.pcb[victim].est;
    uc3_026_pcb_abort ( &s_tcp.pcb[victim] );
    tcp_pcb_event ( victim, had_cb, UC3_026_PCB_EV_ERROR, NULL );
}


/**
 * @brief tcp_new (tcp_alloc): volné pcb, při plném poolu po `tcp_kill_prio`.
 *
 * `tcp_kill_timewait` se nemodeluje (model pcb ve stavu TIME_WAIT nedrží).
 * @return Index pcb, -1 = NULL.
 */
static int tcp_new ( void ) {
    int i = tcp_pool_free ( );
    if ( i >= 0 ) return i;
    tcp_kill_prio ( );
    return tcp_pool_free ( );
}


/** @brief Zapnutí karty: spojení hostitele dosavadních pcb na seznam sirotků, pool prázdný. */
static void tcp_power_on ( void ) {
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        uint32_t id = s_tcp.pcb[i].id;
        if ( !id ) continue;
        int k;
        for ( k = 0; k < MEMP_NUM_TCP_PCB && s_tcp_orphan[k] && ( s_tcp_orphan[k] != id ); k++ ) ;
        if ( k < MEMP_NUM_TCP_PCB ) s_tcp_orphan[k] = id;
        else unicard_net_host_tcp_abort ( id );
    }
    memset ( &s_tcp, 0, sizeof ( s_tcp ) );
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) uc3_026_pcb_init ( &s_tcp.pcb[i] );
    s_tcp.cur = -1;
}


/** @brief Drží pool spojení hostitele `id`? @param id Číslo spojení. @return 1 ano. */
static int tcp_holds ( uint32_t id ) {
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        if ( s_tcp.pcb[i].used && ( s_tcp.pcb[i].id == id ) ) return 1;
    }
    return 0;
}


/**
 * @brief Srovnání se vrstvou hostitele: sirotky zrušit, po načtení stavu spojení, která vrstva nezná, padají.
 * @param check_host 1 = ověřit čísla spojení (po načtení stavu).
 */
static void tcp_verify ( int check_host ) {
    for ( int k = 0; k < MEMP_NUM_TCP_PCB; k++ ) {
        if ( s_tcp_orphan[k] && !tcp_holds ( s_tcp_orphan[k] ) ) unicard_net_host_tcp_abort ( s_tcp_orphan[k] );
        s_tcp_orphan[k] = 0;
    }
    if ( !check_host ) return;
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        int had_cb = s_tcp.pcb[i].est;
        if ( uc3_026_pcb_check_host ( &s_tcp.pcb[i] ) == UC3_026_PCB_EV_ERROR ) tcp_pcb_event ( i, had_cb, UC3_026_PCB_EV_ERROR, NULL );
    }
}


/** @brief Odpojení: spojení hostitele zrušit (i sirotky), model stavu nechat. */
static void tcp_detach ( void ) {
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        if ( s_tcp.pcb[i].id ) unicard_net_host_tcp_abort ( s_tcp.pcb[i].id );
        s_tcp.pcb[i].id = 0;
    }
    for ( int k = 0; k < MEMP_NUM_TCP_PCB; k++ ) {
        if ( s_tcp_orphan[k] ) unicard_net_host_tcp_abort ( s_tcp_orphan[k] );
        s_tcp_orphan[k] = 0;
    }
}


/**
 * @brief Pomalý tik TCP (`tcp_slowtmr`): `++tcp_ticks`, zrušení SYN a opakování dat u každého pcb.
 * @param t Čas tiku v ms.
 */
static void tcp_slow_tick ( uint64_t t ) {
    s_tcp.ticks++;
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        int had_cb = s_tcp.pcb[i].est;
        if ( uc3_026_pcb_slow_tick ( &s_tcp.pcb[i], t ) == UC3_026_PCB_EV_ERROR ) tcp_pcb_event ( i, had_cb, UC3_026_PCB_EV_ERROR, NULL );
    }
}


/**
 * @brief Fakt vrstvy hostitele pro spojení (`tcp_input` pcb s tímto číslem).
 *
 * Přijatý segment (navázání, data, potvrzení, FIN) obnoví `pcb->tmr`.
 * @param f Fakt TCP_*.
 */
static void tcp_on_fact ( const st_UNICARD_NET_FACT *f ) {
    if ( !f->id ) return;
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        st_UC3_026_PCB *p = &s_tcp.pcb[i];
        if ( !p->used || ( p->id != f->id ) ) continue;
        if ( f->kind != UNICARD_NET_FACT_TCP_FAILED ) s_tcp.tmr[i] = s_tcp.ticks;
        int had_cb = p->est;
        tcp_pcb_event ( i, had_cb, uc3_026_pcb_on_fact ( p, f ), f );
        return;
    }
}


void uc3_026_net_tcp_set_addr ( const uint8_t ip[4] ) {
    memcpy ( s_tcp.addr, ip, 4 );
}


void uc3_026_net_tcp_set_port ( uint16_t port ) {
    s_tcp.port = port;
}


/** @brief Dorovná síť na emulovaný čas (deklarace pro příkazy karty). */
static void net_sync ( void );


void uc3_026_net_tcp_open ( void ) {
    net_sync ( );
    /* emuTCP_open: jen uložené (navázané) pcb se zavře */
    app_close_conn ( );
    s_tcp.len = 0;
    int i = tcp_new ( );
    if ( i < 0 ) return;        /* tcp_new NULL: LWIP_ASSERT je prázdný, return */
    st_UC3_026_PCB *p = &s_tcp.pcb[i];
    s_tcp.tmr[i] = s_tcp.ticks;
    if ( uc3_026_pcb_connect ( p, s_tcp.addr, s_tcp.port ) ) {
        /* ERR_RTE: výsledek se nekontroluje, pcb mimo seznamy lwIP se neuvolní */
        s_tcp.lost++;
        return;
    }
    s_tcp.reg[i] = ++s_tcp.reg_seq;
}


void uc3_026_net_tcp_close ( void ) {
    net_sync ( );
    app_close_conn ( );
}


void uc3_026_net_tcp_status ( uint8_t out[10] ) {
    net_sync ( );
    out[0] = ( s_tcp.cur >= 0 ) ? 1 : 0;    /* emuTCP_connected */
    out[1] = 0;                              /* rezerva */
    out[2] = (uint8_t) s_tcp.len;            /* emuTCP_received */
    out[3] = (uint8_t) ( s_tcp.len >> 8 );
    memcpy ( &out[4], s_tcp.addr, 4 );
    out[8] = (uint8_t) s_tcp.port;
    out[9] = (uint8_t) ( s_tcp.port >> 8 );
}


int uc3_026_net_tcp_recv ( uint8_t *out, int len ) {
    net_sync ( );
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
    return n;
}


void uc3_026_net_tcp_send ( const uint8_t *data, unsigned len, int now ) {
    net_sync ( );
    /* emuTCP_send: jen uložené pcb; chybu tcp_write firmware zahodí */
    if ( s_tcp.cur < 0 ) return;
    st_UC3_026_PCB *p = &s_tcp.pcb[s_tcp.cur];
    if ( len ) (void) uc3_026_pcb_write ( p, data, len );
    if ( now ) uc3_026_pcb_output ( p );
}


/* ------------------------------------------------------------------------
 * DNS (emu_DNS.c 0.26, lwIP dns.c bez dns_tmr)
 * ------------------------------------------------------------------------ */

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


/**
 * @brief dns_serverFound (emu_DNS.c 0.26): jen poslední dotaz mění stav.
 * @param arg callback_arg (req_cnt dotazu).
 * @param ip Adresa, NULL = nepřeloženo.
 */
static void dns_server_found ( int arg, const uint8_t *ip ) {
    if ( arg != s_dns.req_cnt ) return;
    if ( ip && ( ip[0] | ip[1] | ip[2] | ip[3] ) ) {
        memcpy ( s_dns.addr, ip, 4 );
        s_dns.state = DNS_NAME_RESOLVED;
    } else {
        s_dns.state = DNS_UNKNOWN_HOST;
    }
}


/** @brief Může karta poslat dotaz DNS (dns_send -> udp_sendto přes rozhraní nahoře)? @return 1 ano. */
static int dns_can_send ( void ) {
    /* bez adresy rozhraní by dotaz odešel ze 0.0.0.0 a odpověď by nepřišla */
    return s_net.link && !uc3_026_ip_is_zero ( s_net.netif_ip );
}


/**
 * @brief dns_enqueue + dns_check_entry (stav NEW): položka a jediný pokus o odeslání.
 *
 * Volná položka, jinak nejstarší hotová podle `seqno` (lwIP: `lseq` od 0,
 * porovnání `>`, `lseqi` od 0; položka 0 hotová se tedy vezme, i když je
 * stáří 0). Bez možnosti odeslat zůstane položka ASKING bez dotazu.
 * @param name Jméno (ne číselné, ne v tabulce).
 * @return 0 = ERR_INPROGRESS, -1 = ERR_MEM.
 */
static int dns_enqueue ( const char *name ) {
    uint8_t lseq = 0, lseqi = 0;
    int i;
    for ( i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( s_dns.ent[i].st == DNS_STATE_UNUSED ) break;
        if ( s_dns.ent[i].st == DNS_STATE_DONE ) {
            uint8_t age = (uint8_t) ( s_dns.seqno - s_dns.ent[i].seqno );
            if ( age > lseq ) {
                lseq = age;
                lseqi = (uint8_t) i;
            }
        }
    }
    if ( i == DNS_TABLE_SIZE ) {
        if ( s_dns.ent[lseqi].st != DNS_STATE_DONE ) return -1;
        i = lseqi;
    }
    s_dns.ent[i].st = DNS_STATE_ASKING;
    s_dns.ent[i].seqno = s_dns.seqno++;
    s_dns.ent[i].arg = s_dns.req_cnt;
    size_t n = strlen ( name );
    if ( n > DNS_MAX_NAME_LENGTH - 1 ) n = DNS_MAX_NAME_LENGTH - 1;
    memcpy ( s_dns.ent[i].name, name, n );
    s_dns.ent[i].name[n] = 0;
    memset ( s_dns.ent[i].ip, 0, 4 );
    s_dns.ent[i].qid = dns_can_send ( ) ? unicard_net_host_resolve ( name ) : 0;
    return 0;
}


void uc3_026_net_dns_req ( const char *name ) {
    net_sync ( );
    s_dns.state = DNS_IDLE;
    s_dns.req_cnt++;
    /* dns_gethostbyname */
    if ( !name[0] || ( strlen ( name ) >= DNS_MAX_NAME_LENGTH ) ) {
        s_dns.state = DNS_BAD_ARGS;
        return;
    }
    uint8_t ip[4];
    if ( ipaddr_aton ( name, ip ) && !( ( ip[0] == 0xFF ) && ( ip[1] == 0xFF ) && ( ip[2] == 0xFF ) && ( ip[3] == 0xFF ) ) ) {
        memcpy ( s_dns.addr, ip, 4 );
        s_dns.state = DNS_NAME_RESOLVED;
        return;
    }
    /* dns_lookup: hotová položka se stejným jménem (strcmp) */
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( ( s_dns.ent[i].st == DNS_STATE_DONE ) && !strcmp ( name, s_dns.ent[i].name ) ) {
            memcpy ( s_dns.addr, s_dns.ent[i].ip, 4 );
            s_dns.state = DNS_NAME_RESOLVED;
            return;
        }
    }
    if ( dns_enqueue ( name ) ) {
        s_dns.state = DNS_BAD_ARGS;     /* ERR_MEM -> emuDNSREQ default */
        return;
    }
    s_dns.state = DNS_NAME_RESOLVING;
}


uint8_t uc3_026_net_dns_res ( uint8_t ip[4] ) {
    net_sync ( );
    memcpy ( ip, s_dns.addr, 4 );
    return s_dns.state;
}


/**
 * @brief Fakt vrstvy hostitele pro dotaz DNS (dns_recv).
 *
 * DNS_OK: položka DONE (do vypnutí karty), callback s adresou. NXDOMAIN:
 * `responseerr`, callback s NULL, položka UNUSED. Jiné selhání: odpověď
 * nepřišla, položka zůstane ASKING navždy (bez dns_tmr).
 * @param f Fakt (DNS_OK, DNS_FAIL); číslo, které modul nezná, se ignoruje.
 */
static void dns_on_fact ( const st_UNICARD_NET_FACT *f ) {
    if ( !f->id ) return;
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( ( s_dns.ent[i].st != DNS_STATE_ASKING ) || ( s_dns.ent[i].qid != f->id ) ) continue;
        s_dns.ent[i].qid = 0;
        if ( f->kind == UNICARD_NET_FACT_DNS_OK ) {
            s_dns.ent[i].st = DNS_STATE_DONE;
            uc3_026_ip_from_host ( f->value, s_dns.ent[i].ip );
            dns_server_found ( s_dns.ent[i].arg, s_dns.ent[i].ip );
        } else if ( f->value == UNICARD_NET_FAIL_NXDOMAIN ) {
            s_dns.ent[i].st = DNS_STATE_UNUSED;
            dns_server_found ( s_dns.ent[i].arg, NULL );
        }
        return;
    }
}


/** @brief Zapnutí karty: dotazy hostitele na seznam sirotků, tabulka prázdná, `dns_seqno` 0. */
static void dns_power_on ( void ) {
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        uint32_t q = s_dns.ent[i].qid;
        if ( !q ) continue;
        int k;
        for ( k = 0; k < DNS_TABLE_SIZE && s_dns_orphan[k] && ( s_dns_orphan[k] != q ); k++ ) ;
        if ( k < DNS_TABLE_SIZE ) s_dns_orphan[k] = q;
        else unicard_net_host_resolve_cancel ( q );
    }
    memset ( &s_dns, 0, sizeof ( s_dns ) );
}


/** @brief Drží tabulka dotaz hostitele `q`? @param q Číslo dotazu. @return 1 ano. */
static int dns_holds ( uint32_t q ) {
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( ( s_dns.ent[i].st == DNS_STATE_ASKING ) && ( s_dns.ent[i].qid == q ) ) return 1;
    }
    return 0;
}


/**
 * @brief Srovnání se vrstvou hostitele: sirotky zrušit, po načtení stavu dotazy, které vrstva nevede, už odpověď nedostanou.
 * @param check_host 1 = ověřit čísla dotazů (po načtení stavu).
 */
static void dns_verify ( int check_host ) {
    for ( int k = 0; k < DNS_TABLE_SIZE; k++ ) {
        if ( s_dns_orphan[k] && !dns_holds ( s_dns_orphan[k] ) ) unicard_net_host_resolve_cancel ( s_dns_orphan[k] );
        s_dns_orphan[k] = 0;
    }
    if ( !check_host ) return;
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( s_dns.ent[i].qid && !unicard_net_host_resolve_pending ( s_dns.ent[i].qid ) ) s_dns.ent[i].qid = 0;
    }
}


/** @brief Odpojení: dotazy hostitele zrušit (i sirotky), model stavu nechat. */
static void dns_detach ( void ) {
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        if ( s_dns.ent[i].qid ) unicard_net_host_resolve_cancel ( s_dns.ent[i].qid );
        s_dns.ent[i].qid = 0;
        if ( s_dns_orphan[i] ) unicard_net_host_resolve_cancel ( s_dns_orphan[i] );
        s_dns_orphan[i] = 0;
    }
}


/* ------------------------------------------------------------------------
 * Linka, časovače, fakty
 * ------------------------------------------------------------------------ */

/**
 * @brief Kontrola linky (Eth_Link_ITHandler, ETH_link_callback): změna podle vrstvy hostitele.
 *
 * Zapojení: `netif_set_addr` se statickou adresou (táž jako dosud, spojení
 * se neruší) a `netif_set_up`; vytažení: `netif_set_down`, adresa zůstává.
 */
static void link_check ( void ) {
    int l = unicard_net_host_get_link ( ) ? 1 : 0;
    if ( l == s_net.link ) return;
    s_net.link = (uint8_t) l;
}


/**
 * @brief Časovače od posledního zpracovaného kroku do `now` (LwIP_Periodic_Handle, kontrola linky).
 *
 * Krok 250 ms od zapnutí karty: v násobcích 1 s kontrola linky, v 250 + 500k ms
 * pomalý tik TCP. Ve stejném čase nejdřív linka, pak TCP [neověřeno: pořadí
 * v hlavní smyčce karty].
 * @param now Čas v ms.
 */
static void net_advance ( uint64_t now ) {
    if ( now < s_net.origin_ms ) return;
    uint64_t target = ( now - s_net.origin_ms ) / UC3_026_NET_STEP_MS;
    while ( s_net.step_done < target ) {
        s_net.step_done++;
        uint64_t rel = s_net.step_done * UC3_026_NET_STEP_MS;
        if ( ( rel % UC3_026_LINK_CHECK_MS ) == 0 ) link_check ( );
        if ( ( rel % UC3_026_TCP_SLOW_MS ) == UC3_026_TCP_SLOW_PHASE_MS ) tcp_slow_tick ( s_net.origin_ms + rel );
    }
}


/**
 * @brief Dorovná síť na emulovaný čas: srovnání se vrstvou hostitele a časovače.
 *
 * Volá ho každý vstup do síťové části (příkazy karty, konec snímku, fakty
 * vrstvy hostitele), takže stav karty se mění v deterministických bodech.
 */
static void net_sync ( void ) {
    if ( s_in_sync ) return;
    s_in_sync = 1;
    int check = s_verify;
    s_verify = 0;
    tcp_verify ( check );
    dns_verify ( check );
    net_advance ( uc3_026_net_now_ms ( ) );
    s_in_sync = 0;
}


/**
 * @brief Příjemce faktů vrstvy hostitele (unicard_net_host_set_sink()).
 *
 * Linku modul nečte z faktu, ale při své kontrole (unicard_net_host_get_link()).
 * @param f Fakt.
 * @param ctx Nepoužito.
 */
static void net_sink ( const st_UNICARD_NET_FACT *f, void *ctx ) {
    (void) ctx;
    net_sync ( );
    switch ( f->kind ) {
        case UNICARD_NET_FACT_TCP_CONNECTED:
        case UNICARD_NET_FACT_TCP_FAILED:
        case UNICARD_NET_FACT_TCP_DATA:
        case UNICARD_NET_FACT_TCP_PEER_CLOSED:
        case UNICARD_NET_FACT_TCP_SENT:
            tcp_on_fact ( f );
            break;
        case UNICARD_NET_FACT_DNS_OK:
        case UNICARD_NET_FACT_DNS_FAIL:
            dns_on_fact ( f );
            break;
        default:
            break;
    }
}


void uc3_026_net_frame ( void ) {
    net_sync ( );
}


void uc3_026_net_detach ( void ) {
    tcp_detach ( );
    dns_detach ( );
    if ( s_sink_on ) unicard_net_host_set_sink ( NULL, NULL );
    s_sink_on = 0;
    s_verify = 0;
}


void uc3_026_net_power_on ( st_UNICARD_FF *vol ) {
    /* emu_TCP.c a emu_DNS.c: statické proměnné po startu nulové */
    tcp_power_on ( );
    dns_power_on ( );
    memset ( &s_net, 0, sizeof ( s_net ) );
    memset ( &s_cfg, 0, sizeof ( s_cfg ) );
    /* INI_init: unicard.cfg (začíná sekcí MZ); sekce [NETWORK] jde do ETH_tagval */
    ini_file ( vol, INI_SECTION_MZ, "/unicard/unicard.cfg" );
    /* init_periferii: MAC_ADDR, IP_ADDR, NETMASK_ADDR, GW_ADDR výchozí až po INI_init
     * (adresu z unicard.cfg přepíší; TCPADDR, TCPPORT a DNS zůstanou) */
    static const uint8_t ip[4] = { 192, 168, 1, 10 }, mask[4] = { 255, 255, 255, 0 }, gw[4] = { 192, 168, 1, 20 };
    memcpy ( s_cfg.ip, ip, 4 );
    memcpy ( s_cfg.mask, mask, 4 );
    memcpy ( s_cfg.gw, gw, 4 );
    /* ETH_filecfg: network.cfg (začíná sekcí NETWORK), i bez kabelu */
    ini_file ( vol, INI_SECTION_NET, "/unicard/network.cfg" );
    /* LwIP_Init: statická adresa, linka dole (první kontrola za 1 s);
     * emu_dns_init: dns_init (slot 0 208.67.222.222) */
    memcpy ( s_net.netif_ip, s_cfg.ip, 4 );
    memcpy ( s_net.netif_mask, s_cfg.mask, 4 );
    memcpy ( s_net.netif_gw, s_cfg.gw, 4 );
    s_net.link = 0;
    s_net.origin_ms = uc3_026_net_now_ms ( );
    s_net.step_done = 0;
    s_verify = 0;
    if ( !s_sink_on ) {
        unicard_net_host_set_sink ( net_sink, NULL );
        s_sink_on = 1;
    }
}


/* ------------------------------------------------------------------------
 * Stav pro snapshot
 * ------------------------------------------------------------------------ */

void uc3_026_net_state_save ( GByteArray *out ) {
    unicard_state_put_bytes ( out, s_net.netif_ip, 4 );
    unicard_state_put_bytes ( out, s_net.netif_mask, 4 );
    unicard_state_put_bytes ( out, s_net.netif_gw, 4 );
    unicard_state_put_u8 ( out, s_net.link );
    unicard_state_put_u64 ( out, s_net.origin_ms );
    unicard_state_put_u64 ( out, s_net.step_done );

    unicard_state_put_bytes ( out, s_tcp.addr, 4 );
    unicard_state_put_u16 ( out, s_tcp.port );
    unicard_state_put_u32 ( out, s_tcp.len );
    unicard_state_put_bytes ( out, s_tcp.buf, s_tcp.len );
    unicard_state_put_u8 ( out, (uint8_t) s_tcp.cur );
    unicard_state_put_u8 ( out, s_tcp.lost );
    unicard_state_put_u32 ( out, s_tcp.ticks );
    unicard_state_put_u32 ( out, s_tcp.reg_seq );
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        uc3_026_pcb_state_save ( &s_tcp.pcb[i], out );
        unicard_state_put_u32 ( out, s_tcp.tmr[i] );
        unicard_state_put_u32 ( out, s_tcp.reg[i] );
    }

    unicard_state_put_u8 ( out, s_dns.state );
    unicard_state_put_bytes ( out, s_dns.addr, 4 );
    unicard_state_put_u32 ( out, (uint32_t) s_dns.req_cnt );
    unicard_state_put_u8 ( out, s_dns.seqno );
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        unicard_state_put_u8 ( out, s_dns.ent[i].st );
        unicard_state_put_u8 ( out, s_dns.ent[i].seqno );
        unicard_state_put_u32 ( out, (uint32_t) s_dns.ent[i].arg );
        unicard_state_put_u32 ( out, s_dns.ent[i].qid );
        unicard_state_put_bytes ( out, s_dns.ent[i].ip, 4 );
        unicard_state_put_str ( out, s_dns.ent[i].name );
    }
}


void uc3_026_net_state_load ( st_UNICARD_STATE_R *r ) {
    unicard_state_get_bytes ( r, s_net.netif_ip, 4 );
    unicard_state_get_bytes ( r, s_net.netif_mask, 4 );
    unicard_state_get_bytes ( r, s_net.netif_gw, 4 );
    s_net.link = unicard_state_get_u8 ( r ) ? 1 : 0;
    s_net.origin_ms = unicard_state_get_u64 ( r );
    s_net.step_done = unicard_state_get_u64 ( r );

    unicard_state_get_bytes ( r, s_tcp.addr, 4 );
    s_tcp.port = unicard_state_get_u16 ( r );
    s_tcp.len = unicard_state_get_u32 ( r );
    if ( s_tcp.len > TCP_BUFMAX ) {
        r->err = 1;
        s_tcp.len = 0;
    }
    unicard_state_get_bytes ( r, s_tcp.buf, s_tcp.len );
    s_tcp.cur = (int8_t) unicard_state_get_u8 ( r );
    s_tcp.lost = unicard_state_get_u8 ( r );
    s_tcp.ticks = unicard_state_get_u32 ( r );
    s_tcp.reg_seq = unicard_state_get_u32 ( r );
    int used = 0;
    for ( int i = 0; i < MEMP_NUM_TCP_PCB; i++ ) {
        uc3_026_pcb_state_load ( &s_tcp.pcb[i], r );
        s_tcp.tmr[i] = unicard_state_get_u32 ( r );
        s_tcp.reg[i] = unicard_state_get_u32 ( r );
        if ( s_tcp.pcb[i].used ) used++;
    }
    if ( ( s_tcp.cur < -1 ) || ( s_tcp.cur >= MEMP_NUM_TCP_PCB ) || ( ( s_tcp.cur >= 0 ) && !s_tcp.pcb[s_tcp.cur].est )
         || ( used + s_tcp.lost > MEMP_NUM_TCP_PCB ) ) {
        r->err = 1;
        s_tcp.cur = -1;
        s_tcp.lost = 0;
    }

    s_dns.state = unicard_state_get_u8 ( r );
    unicard_state_get_bytes ( r, s_dns.addr, 4 );
    s_dns.req_cnt = (int) unicard_state_get_u32 ( r );
    s_dns.seqno = unicard_state_get_u8 ( r );
    for ( int i = 0; i < DNS_TABLE_SIZE; i++ ) {
        s_dns.ent[i].st = unicard_state_get_u8 ( r );
        s_dns.ent[i].seqno = unicard_state_get_u8 ( r );
        s_dns.ent[i].arg = (int) unicard_state_get_u32 ( r );
        s_dns.ent[i].qid = unicard_state_get_u32 ( r );
        unicard_state_get_bytes ( r, s_dns.ent[i].ip, 4 );
        char *name = unicard_state_get_str ( r );
        g_strlcpy ( s_dns.ent[i].name, name ? name : "", sizeof ( s_dns.ent[i].name ) );
        g_free ( name );
        if ( s_dns.ent[i].st > DNS_STATE_DONE ) {
            r->err = 1;
            s_dns.ent[i].st = DNS_STATE_UNUSED;
        }
        if ( s_dns.ent[i].st != DNS_STATE_ASKING ) s_dns.ent[i].qid = 0;
    }

    /* spojení a dotazy ověřit u vrstvy hostitele až při příštím vstupu do sítě:
     * záznam vstupů obnoví stav vrstvy až po načtení snapshotu */
    s_verify = 1;
}
