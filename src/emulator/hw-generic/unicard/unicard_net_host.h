/*
 * File:   unicard_net_host.h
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
 * @file unicard_net_host.h
 * @brief Síť karty Unicard přes sokety hostitele: TCP klient a překlad jmen.
 *
 * Společná vrstva pro moduly firmwaru, bez znalosti verze firmwaru
 * i protokolů karty (WebSocket, HTTP a další si modul skládá sám nad TCP).
 * Modul volá dolů (otevřít, poslat, okno příjmu, zavřít, zrušit, přeložit
 * jméno), vrstva mu odpovídá jen **fakty** (st_UNICARD_NET_FACT) přes
 * zaregistrovaný příjemce (unicard_net_host_set_sink()).
 *
 * Fakta se do modulu doručují jen v bodě hranice snímku B_f
 * (unicard_net_host_on_frame_boundary(), volá hlavní smyčka emulátoru
 * v per-event bloku hned za bodem B_f záznamu vstupů). Odpověď na volání
 * přijde nejdřív v příštím B_f, i když je známá hned (odmítnutí, testovací
 * tabulka jmen); stav karty se tak mění jen v deterministických bodech.
 * Sokety a výsledky překladu se vybírají také jen v B_f.
 *
 * Politika (obrana do hloubky, platí bez ohledu na modul):
 *  - kabel (unicard_net_host_set_cable()) 0 = každé otevření a překlad se
 *    odmítne, otevřená spojení stojí (nic se neposílá ani nečte);
 *  - pravidla sítě (unicard_net_host_set_policy(), unicard_net_policy.h):
 *    profil, `net_allow`, `net_deny` a pevné zákazy (0.0.0.0/8, 224.0.0.0/4,
 *    240.0.0.0/4 včetně 255.255.255.255, dokumentační sítě, služby metadat
 *    cloudu, port 0); cíl 127.0.0.0/8 jen profilem `loopback`, `all` nebo
 *    výjimkou v `net_allow`;
 *  - port MCP vlastního procesu (unicard_net_host_set_blocked_port()) vždy
 *    zakázán, na libovolné adrese (server MCP smí poslouchat i na 0.0.0.0);
 *  - režim offline (proměnná prostředí `MZ800EMU_UNICARD_NET=offline`):
 *    žádný resolver ani soket mimo stroj; jména jen z testovací tabulky
 *    (jinak NXDOMAIN), spojení jen na loopback (a jen s povoleným
 *    loopbackem). Testy (`cmake/AddMzTest.cmake`) běží všechny offline;
 *  - limity četnosti nových pokusů (UNICARD_NET_HOST_RATE_*), v testech
 *    vypnuté proměnnou UNICARD_NET_HOST_ENV_RATE.
 *
 * Testovací tabulka jmen: proměnná prostředí `MZ800EMU_UNICARD_NET_HOSTS`
 * ve tvaru `jméno=a.b.c.d[,jméno=a.b.c.d...]` (načte se při
 * unicard_net_host_init()), nebo unicard_net_host_hosts_add(). Známé jméno
 * se přeloží bez resolveru hostitele (i online).
 *
 * Adresa IPv4 je všude `uint32_t` v pořadí hostitele: a.b.c.d =
 * (a << 24) | (b << 16) | (c << 8) | d.
 *
 * Záznam vstupů (`.mzr`): každý doručený fakt se zapíše jako událost
 * `unicard_net` (replay_unicard_net_log()). Při přehrávání
 * (unicard_net_host_play_begin() až unicard_net_host_play_end()) vrstva
 * neotvírá sokety, nepoužívá politiku ani resolver a doručuje jen fakty ze
 * záznamu (unicard_net_host_replay_push()); volání modulu jen přidělují
 * čísla a vedou seznam spojení. Odpovědi vrstvy modulu (čísla spojení
 * a dotazů, výsledek unicard_net_host_tcp_send(), linka
 * unicard_net_host_get_link()) závisí jen na tom, co modul volal a co mu
 * bylo doručeno, takže záznam i přehrání dají modulu tytéž odpovědi.
 * Stav vrstvy pro start záznamu a checkpointy: unicard_net_host_state_save()
 * a unicard_net_host_state_restore().
 *
 * Osa historie kroku zpět používá cesty záznamu a přehrávání: živě se
 * doručené fakty zapíšou do osy, checkpointy osy nesou stav vrstvy. Krok
 * zpět živý stav (sokety, čekající dotazy a fakty) odloží
 * (unicard_net_host_hist_park()) a v minulosti vrstva přehrává fakty z osy.
 * Návrat do přítomnosti (unicard_net_host_hist_unpark()) živý stav vrátí,
 * když stroj stojí v bodě odložení, jinak (pokračování z minulosti) platí
 * pravidlo výpadku. Síť osu nepřeruší (řez jen při překročení stropu dat).
 *
 * Vlákna: všechny funkce jen emulátorové vlákno, kromě
 * unicard_net_host_set_blocked_port() a unicard_net_host_get_last_blocked()
 * (libovolné vlákno). Překlad jmen běží
 * ve vlastních vláknech, jejich výsledky si emulátorové vlákno vyzvedne v B_f.
 */

#ifndef UNICARD_NET_HOST_H
#define UNICARD_NET_HOST_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

#include "unicard_net_policy.h"

/** @brief Proměnná prostředí režimu sítě (hodnota `offline` = režim offline). */
#define UNICARD_NET_HOST_ENV_MODE "MZ800EMU_UNICARD_NET"

/** @brief Proměnná prostředí testovací tabulky jmen (`jméno=a.b.c.d[,...]`). */
#define UNICARD_NET_HOST_ENV_HOSTS "MZ800EMU_UNICARD_NET_HOSTS"

/**
 * @brief Proměnná prostředí limitů četnosti: `off` je vypne (testy ctestu, AddMzTest.cmake).
 *
 * Jiná hodnota nebo žádná = limity zapnuté (UNICARD_NET_HOST_RATE_TCP_*,
 * UNICARD_NET_HOST_RATE_DNS_*).
 */
#define UNICARD_NET_HOST_ENV_RATE "MZ800EMU_UNICARD_NET_RATE"

/** @brief Nových pokusů o spojení TCP za minutu (celý proces, monotónní čas hostitele). */
#define UNICARD_NET_HOST_RATE_TCP_PER_MIN 60
/** @brief Špička pokusů o spojení TCP hned za sebou. */
#define UNICARD_NET_HOST_RATE_TCP_BURST 8
/** @brief Systémových překladů jmen za minutu. */
#define UNICARD_NET_HOST_RATE_DNS_PER_MIN 30
/** @brief Špička systémových překladů hned za sebou. */
#define UNICARD_NET_HOST_RATE_DNS_BURST 4

/** @brief Nejvíc současně otevřených spojení; další otevření skončí UNICARD_NET_FAIL_BLOCKED. */
#define UNICARD_NET_HOST_MAX_CONNS 16

/** @brief Nejvíc současně čekajících překladů jmen; další skončí UNICARD_NET_FAIL_TIMEOUT. */
#define UNICARD_NET_HOST_MAX_RESOLVES 16

/**
 * @brief Nejvíc současně běžících vláken překladu (getaddrinfo).
 *
 * Zrušený dotaz (unicard_net_host_resolve_cancel(), výpadek, vypnutí vrstvy)
 * z čekajících zmizí hned, ale jeho odpojené vlákno doběhne až s resolverem
 * hostitele. Nad touto mezí další dotaz hned skončí UNICARD_NET_FAIL_TIMEOUT,
 * takže pomalý resolver nenahromadí neomezeně vláken.
 */
#define UNICARD_NET_HOST_MAX_RESOLVE_THREADS 16

/**
 * @brief Nejvíc bajtů, které vrstva podrží k odeslání za jedno spojení (unicard_net_host_tcp_send()).
 *
 * Jen pojistka proti chybě modulu: modul drží odeslaná, ještě nepotvrzená
 * data (UNICARD_NET_FACT_TCP_SENT) nejvýš ve velikosti bufferu karty, jako
 * lwIP `TCP_SND_BUF`.
 */
#define UNICARD_NET_HOST_MAX_PENDING_TX ( 1024u * 1024u )

/** @brief Nejvíc bajtů přijatých z jednoho spojení v jednom bodě B_f (strop nad oknem modulu). */
#define UNICARD_NET_HOST_MAX_RX_PER_FRAME ( 64u * 1024u )

/** @brief Nejdelší překládané jméno (bez ukončovací nuly). */
#define UNICARD_NET_HOST_MAX_NAME 255

    /**
     * @brief Druh faktu, který vrstva doručí modulu.
     */
    typedef enum en_UNICARD_NET_FACT {
        UNICARD_NET_FACT_LINK = 0,          /**< Kabel zapojen / vytažen; `value` 1 / 0, `id` 0. */
        UNICARD_NET_FACT_TCP_CONNECTED,     /**< Spojení `id` navázané. */
        UNICARD_NET_FACT_TCP_FAILED,        /**< Spojení `id` skončilo chybou; `value` = en_UNICARD_NET_FAIL. Vrstva ho už nevede. */
        UNICARD_NET_FACT_TCP_DATA,          /**< Ze spojení `id` přišly bajty `data`, `len` (nejvýš okno modulu). */
        UNICARD_NET_FACT_TCP_PEER_CLOSED,   /**< Protistrana spojení `id` zavřela (všechna data už doručena). */
        UNICARD_NET_FACT_DNS_OK,            /**< Dotaz `id` přeložen; `value` = adresa IPv4. */
        UNICARD_NET_FACT_DNS_FAIL,          /**< Dotaz `id` nepřeložen; `value` = en_UNICARD_NET_FAIL. */
        UNICARD_NET_FACT_TCP_SENT           /**< Ze spojení `id` odešlo `value` bajtů k protistraně (soket hostitele je převzal); obdoba potvrzení (ACK). */
    } en_UNICARD_NET_FACT;

    /**
     * @brief Důvod selhání ve faktech UNICARD_NET_FACT_TCP_FAILED a UNICARD_NET_FACT_DNS_FAIL.
     */
    typedef enum en_UNICARD_NET_FAIL {
        UNICARD_NET_FAIL_REFUSED = 0,   /**< TCP: protistrana spojení odmítla (RST na SYN). */
        UNICARD_NET_FAIL_TIMEOUT,       /**< TCP: bez odpovědi nebo nedosažitelné; DNS: chyba resolveru, ne NXDOMAIN. */
        UNICARD_NET_FAIL_RESET,         /**< TCP: spojení přerušené (RST, chyba soketu, výpadek unicard_net_host_outage()). */
        UNICARD_NET_FAIL_NXDOMAIN,      /**< DNS: jméno neexistuje (i jméno mimo tabulku v režimu offline). */
        UNICARD_NET_FAIL_BLOCKED        /**< Odmítla politika vrstvy (kabel, pravidla sítě, port MCP, adresa, limity, strop). */
    } en_UNICARD_NET_FAIL;

    /**
     * @brief Poslední zákaz politiky sítě (unicard_net_host_get_last_blocked()).
     *
     * Hodnotová kopie; `op` je statický řetězec (`tcp` = otevření spojení,
     * `dns` = překlad jména, `policy` = otevřené spojení ukončené změnou pravidel).
     */
    typedef struct st_UNICARD_NET_BLOCKED {
        int valid;                      /**< 0 = zatím žádný zákaz. */
        const char *op;                 /**< Operace (`tcp`, `dns`, `policy`). */
        uint32_t ip;                    /**< Cíl (0 u DNS). */
        uint16_t port;                  /**< Port (0 u DNS). */
        en_UNICARD_NET_POLICY reason;   /**< Důvod. */
        uint32_t count;                 /**< Počet zákazů od startu vrstvy (všech cílů). */
    } st_UNICARD_NET_BLOCKED;

    /**
     * @brief Jeden fakt ze sítě pro modul firmwaru.
     *
     * Vlastnictví: `data` patří vrstvě a platí jen po dobu volání příjemce;
     * modul si bajty zkopíruje. Mimo UNICARD_NET_FACT_TCP_DATA je `data`
     * NULL a `len` 0.
     */
    typedef struct st_UNICARD_NET_FACT {
        en_UNICARD_NET_FACT kind;   /**< Druh faktu. */
        uint32_t id;                /**< Číslo spojení (TCP) nebo dotazu (DNS); u LINK 0. */
        uint32_t value;             /**< LINK 0/1, DNS_OK adresa IPv4, *_FAIL / *_FAILED en_UNICARD_NET_FAIL, jinak 0. */
        const uint8_t *data;        /**< TCP_DATA: přijaté bajty. */
        uint32_t len;               /**< TCP_DATA: počet bajtů (> 0). */
    } st_UNICARD_NET_FACT;

    /**
     * @brief Příjemce faktů (modul firmwaru).
     *
     * Volá se jen z unicard_net_host_on_frame_boundary() na emulátorovém
     * vlákně. Smí volat funkce vrstvy (poslat, okno, zavřít, otevřít,
     * přeložit); odpovědi na ně přijdou až v dalším B_f. Po zavření nebo
     * zrušení spojení (a zrušení dotazu) už žádný fakt s tím číslem nepřijde,
     * ani z dávky, která se právě doručuje.
     * @param fact Fakt (platí jen po dobu volání).
     * @param ctx Kontext z unicard_net_host_set_sink().
     */
    typedef void ( *unicard_net_host_sink_fn ) ( const st_UNICARD_NET_FACT *fact, void *ctx );

    /**
     * @brief Nenulové = v příštím bodě B_f je co dělat (otevřená spojení, čekající překlady nebo fakty).
     *
     * Čte ho callback konce snímku (mzarch.c); bez sítě jedno čtení.
     * @invariant Píše ho jen emulátorové vlákno.
     */
    extern int g_unicard_net_host_frame_hook;

    /** @brief true = hlavní smyčka má v příštím bodě B_f zavolat unicard_net_host_on_frame_boundary(). */
#define unicard_net_host_frame_hook_wanted() ( g_unicard_net_host_frame_hook != 0 )

    /**
     * @brief Inicializace vrstvy: režim z prostředí, testovací tabulka jmen z prostředí.
     *
     * Režim offline zapne `MZ800EMU_UNICARD_NET=offline`; jiná neprázdná hodnota
     * než `online` zapne také režim offline (s varováním), aby překlep nevedl
     * na internet. Kabel po inicializaci 0, loopback zakázaný; nastavení
     * z INI dodá unicard_init().
     * @pre Emu vlákno (nebo start před ním); voláno jednou (další volání nejdřív vrstvu ukončí).
     * @post Žádné spojení ani dotaz; příjemce NULL.
     */
    extern void unicard_net_host_init ( void );

    /**
     * @brief Ukončení vrstvy: zavře všechna spojení (i odložená krokem zpět) a zapomene dotazy (bez faktů).
     *
     * Vlákna překladu, která ještě běží, doběhnou sama; jejich výsledek se zahodí.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_exit ( void );

    /**
     * @brief Zaregistruje příjemce faktů (modul firmwaru), nebo ho zruší.
     *
     * Změna příjemce (i na NULL) zavře všechna spojení a zapomene dotazy
     * a čekající fakty bez doručení: spojení patřila předchozímu modulu.
     * Mimo přehrávání vstupů se linka (unicard_net_host_get_link()) srovná
     * se skutečným kabelem.
     * @param fn Příjemce, NULL = žádný (fakty se zahazují, otevření se odmítá).
     * @param ctx Kontext předávaný příjemci.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_set_sink ( unicard_net_host_sink_fn fn, void *ctx );

    /**
     * @brief Zapojí nebo vytáhne kabel.
     *
     * Změna hodnoty zařadí fakt UNICARD_NET_FACT_LINK (je-li příjemce).
     * Vytažení otevřená spojení nezavírá (rozhodne modul jako karta),
     * jen je zastaví: data k odeslání čekají ve vrstvě, příjem stojí.
     * @param cable 0 = vytažený, jinak zapojený.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_set_cable ( int cable );

    /** @brief Stav kabelu (1 zapojený, 0 vytažený). @return 1 zapojený, 0 vytažený. @pre Libovolné vlákno (jedno čtení int). */
    extern int unicard_net_host_get_cable ( void );

    /**
     * @brief Nastaví pravidla sítě (profil, `net_allow`, `net_deny`).
     *
     * Platí hned. Otevřená spojení, která novým pravidlům neprojdou, se
     * ukončí bez odeslání čekajících dat (RST, fakt TCP_FAILED s
     * UNICARD_NET_FAIL_RESET) a čekající překlady se zneplatní (DNS_FAIL
     * s UNICARD_NET_FAIL_BLOCKED). Za přehrávání vstupů a v minulosti kroku
     * zpět (živý stav odložený) se kontrola otevřených spojení provede až
     * při návratu odloženého stavu (unicard_net_host_hist_unpark() s `keep`).
     * Stejná pravidla = nic se neděje.
     * @param cfg Platná konfigurace (unicard_net_policy_cfg_parse()); vrstva si ji zkopíruje.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_set_policy ( const st_UNICARD_NET_POLICY_CFG *cfg );

    /**
     * @brief Účinná pravidla sítě.
     * @param[out] out Kopie.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_get_policy ( st_UNICARD_NET_POLICY_CFG *out );

    /**
     * @brief Zapne nebo vypne limity četnosti pokusů (UNICARD_NET_HOST_RATE_*).
     *
     * Výchozí stav určí při init proměnná UNICARD_NET_HOST_ENV_RATE. Zapnutí
     * rozpočet neobnoví (doplňuje se jen časem).
     * @param on 1 = zapnuté, 0 = vypnuté.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_set_rate_limit ( int on );

    /**
     * @brief Poslední zákaz politiky sítě (pro GUI).
     * @param[out] out Kopie (`valid` 0 = žádný zákaz).
     * @pre Libovolné vlákno (zámek uvnitř).
     */
    extern void unicard_net_host_get_last_blocked ( st_UNICARD_NET_BLOCKED *out );

    /**
     * @brief Nastaví port, na který se nikdy nesmí spojit (port serveru MCP vlastního procesu).
     * @param port Port 1 až 65535, 0 = žádný.
     * @pre Libovolné vlákno (atomický zápis; volá server MCP při startu a zastavení).
     */
    extern void unicard_net_host_set_blocked_port ( int port );

    /** @brief 1 = režim offline (bez resolveru a soketů mimo stroj). @return 1 offline, jinak 0. */
    extern int unicard_net_host_is_offline ( void );

    /**
     * @brief Přepne režim offline (jen testy; jinak platí proměnná prostředí z init).
     * @param offline 1 = offline, 0 = online.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_set_offline ( int offline );

    /**
     * @brief Přidá nebo přepíše jméno v testovací tabulce jmen.
     * @param name Jméno (velikost písmen nerozhoduje), neprázdné, nejvýš UNICARD_NET_HOST_MAX_NAME znaků.
     * @param ip Adresa IPv4 v pořadí hostitele.
     * @return 0 = přidáno, -1 = neplatné jméno.
     * @pre Emu vlákno.
     */
    extern int unicard_net_host_hosts_add ( const char *name, uint32_t ip );

    /** @brief Vyprázdní testovací tabulku jmen. @pre Emu vlákno. */
    extern void unicard_net_host_hosts_clear ( void );

    /**
     * @brief Převede text `a.b.c.d` (desítkově, bez úvodních nul kromě samotné 0) na adresu IPv4.
     * @param text Text adresy.
     * @param ip Výstup: adresa v pořadí hostitele (smí být NULL).
     * @return 1 = platná adresa, 0 = ne.
     */
    extern int unicard_net_host_parse_ipv4 ( const char *text, uint32_t *ip );

    /**
     * @brief Zkontroluje cíl spojení politikou vrstvy (kabel, pak unicard_net_policy_check() s účinnými pravidly,
     *        režimem offline a portem MCP; bez limitů četnosti).
     * @param ip Adresa IPv4.
     * @param port Port.
     * @return en_UNICARD_NET_POLICY (UNICARD_NET_POLICY_OK = smí ven).
     * @pre Emu vlákno.
     */
    extern en_UNICARD_NET_POLICY unicard_net_host_check_target ( uint32_t ip, uint16_t port );

    /**
     * @brief Otevře spojení TCP (neblokující).
     *
     * Vždy vrátí číslo spojení; výsledek přijde jako fakt v některém dalším
     * B_f: UNICARD_NET_FACT_TCP_CONNECTED, nebo UNICARD_NET_FACT_TCP_FAILED
     * (i odmítnutí politikou, UNICARD_NET_FAIL_BLOCKED, už v nejbližším B_f).
     * Časový limit navázání vrstva nemá: rozhoduje modul (časy karty)
     * zrušením spojení, nebo operační systém (UNICARD_NET_FAIL_TIMEOUT).
     * Na POSIXu soket s deskriptorem od FD_SETSIZE výš (select() ho neumí)
     * skončí UNICARD_NET_FAIL_RESET.
     * @param ip Adresa IPv4 cíle.
     * @param port Port cíle.
     * @return Číslo spojení (> 0).
     * @pre Emu vlákno. Bez zaregistrovaného příjemce se nic neotevře a žádný fakt nepřijde.
     * @post Okno příjmu spojení je 0 (modul ho otevře unicard_net_host_tcp_window()).
     */
    extern uint32_t unicard_net_host_tcp_open ( uint32_t ip, uint16_t port );

    /**
     * @brief Zařadí bajty k odeslání; odejdou v B_f (s kabelem), pořadí se zachová.
     * @param id Číslo spojení.
     * @param data Bajty (vrstva si je zkopíruje).
     * @param len Počet bajtů.
     * Spojení, které modul zná (otevřené a ještě mu nebyl doručen
     * TCP_FAILED, nezavřené), bajty přijme vždy: u spojení, jehož soket už
     * hostitel zavřel (fakt TCP_FAILED čeká), a při přehrávání vstupů
     * propadnou. Bajty, které soket hostitele převezme, ohlásí vrstva
     * v B_f faktem UNICARD_NET_FACT_TCP_SENT. Překročí-li čekající bajty
     * pojistku UNICARD_NET_HOST_MAX_PENDING_TX (chyba modulu), spojení padá:
     * soket se zavře a v příštím B_f přijde TCP_FAILED (reset).
     * @return 0 = přijato, -1 = spojení modul nezná (zavřené, selhané, neznámé).
     * @pre Emu vlákno.
     */
    extern int unicard_net_host_tcp_send ( uint32_t id, const uint8_t *data, uint32_t len );

    /**
     * @brief Nastaví okno příjmu: kolik bajtů smí vrstva ze spojení doručit (souhrnně, ve faktech TCP_DATA).
     *
     * Každý doručený fakt TCP_DATA okno zmenší o svou délku; modul ho znovu
     * otevře, až data zpracuje (u karty volné místo bufferu).
     * @param id Číslo spojení (neznámé = nic).
     * @param n Nové okno v bajtech.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_tcp_window ( uint32_t id, uint32_t n );

    /**
     * @brief Zavře spojení (FIN): zkusí odeslat zbývající data a zavře soket.
     *
     * Žádný další fakt s tímto číslem nepřijde (ani čekající).
     * @param id Číslo spojení (neznámé = jen zahození čekajících faktů).
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_tcp_close ( uint32_t id );

    /**
     * @brief Zruší spojení (RST): data k odeslání zahodí, soket zavře hned.
     *
     * Žádný další fakt s tímto číslem nepřijde (ani čekající).
     * @param id Číslo spojení (neznámé = jen zahození čekajících faktů).
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_tcp_abort ( uint32_t id );

    /**
     * @brief Přeloží jméno na adresu IPv4.
     *
     * Text adresy a jméno z testovací tabulky odpoví v nejbližším B_f bez
     * resolveru. Jinak online: resolver hostitele ve vlastním vlákně (fakt
     * v B_f po jeho dokončení); offline: UNICARD_NET_FAIL_NXDOMAIN v nejbližším
     * B_f. Bez kabelu UNICARD_NET_FAIL_BLOCKED, bez příjemce žádný fakt. Časový limit
     * vrstva nemá (modul dotaz zruší unicard_net_host_resolve_cancel()).
     * Při UNICARD_NET_HOST_MAX_RESOLVES čekajících dotazech nebo
     * UNICARD_NET_HOST_MAX_RESOLVE_THREADS běžících vláknech překladu (i po
     * zrušených dotazech) skončí dotaz hned UNICARD_NET_FAIL_TIMEOUT.
     * @param name Jméno (nejvýš UNICARD_NET_HOST_MAX_NAME znaků; delší nebo prázdné = NXDOMAIN).
     * @return Číslo dotazu (> 0).
     * @pre Emu vlákno.
     */
    extern uint32_t unicard_net_host_resolve ( const char *name );

    /**
     * @brief Zruší dotaz; žádný fakt s jeho číslem už nepřijde.
     * @param id Číslo dotazu.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_resolve_cancel ( uint32_t id );

    /**
     * @brief Výpadek: stav karty přestal navazovat na skutečné sokety.
     *
     * Zavře sokety všech spojení a do příštího B_f zařadí fakty skutečné
     * poruchy sítě: každé spojení, které ještě nemá čekající TCP_FAILED,
     * dostane UNICARD_NET_FACT_TCP_FAILED (UNICARD_NET_FAIL_RESET) a jeho
     * dosud nedoručené fakty se zahodí; každý čekající dotaz
     * UNICARD_NET_FACT_DNS_FAIL (UNICARD_NET_FAIL_TIMEOUT). Spojení modul
     * zná, dokud mu TCP_FAILED není doručen. Volá ho načtení snapshotu mimo
     * záznam vstupů a strop dat sítě v záznamu. Při přehrávání vstupů nic
     * nedělá.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_outage ( void );

    /**
     * @brief Bod B_f: vybere sokety a výsledky překladu a doručí všechny zařazené fakty příjemci.
     *
     * Volá hlavní smyčka emulátoru, jen když unicard_net_host_frame_hook_wanted(),
     * a to hned za bodem B_f záznamu vstupů (ve stejném snímku i tehdy,
     * když háček nastavil teprve bod B_f záznamu, viz mzarch.c). Fakty
     * zařazené během doručování (volání z příjemce) přijdou až v příštím
     * B_f. Doručení aspoň jednoho faktu ukončí osu historie. Při záznamu
     * vstupů se doručované fakty zapisují (replay_unicard_net_log()), při
     * přehrávání se doručují jen fakty ze záznamu. V poloze minulosti osy
     * historie (replay_hist_in_past()) nedělá nic.
     * @pre Emu vlákno, per-event blok hlavní smyčky (ne uvnitř instrukce).
     */
    extern void unicard_net_host_on_frame_boundary ( void );

    /** @brief Počet spojení se skutečným soketem hostitele (mrtvá a virtuální spojení se nepočítají). @return Počet spojení. */
    extern int unicard_net_host_get_conn_count ( void );

    /** @brief Počet čekajících dotazů na překlad jména (při přehrávání dotazy bez faktu ze záznamu). @return Počet dotazů. */
    extern int unicard_net_host_get_resolve_count ( void );

    /**
     * @brief Počet živých úloh vláken překladu jmen (alokovaných, dosud neuvolněných).
     *
     * Diagnostika úklidu pro testy: odmítnutý pokus (limit, pravidla, meze)
     * úlohu nealokuje, úloha spuštěného vlákna se uvolní na jeho konci.
     * @return Počet úloh (0 = žádné vlákno překladu neběží).
     * @note Bezpečné z libovolného vlákna (atomické čtení).
     */
    extern int unicard_net_host_get_resolve_jobs ( void );

    /**
     * @brief Linka, jak ji vidí modul: 1 zapojená, 0 vytažená.
     *
     * Na rozdíl od unicard_net_host_get_cable() (volba uživatele) se mění
     * jen doručením faktu UNICARD_NET_FACT_LINK (bez příjemce faktů hned
     * s kabelem) a při přehrávání vstupů ji určuje záznam. Modul ji čte
     * místo kabelu, aby záznam a přehrání viděly totéž.
     * @return 1 zapojená, 0 vytažená.
     */
    extern int unicard_net_host_get_link ( void );

    /** @brief 1 = vrstva přehrává fakty ze záznamu vstupů (unicard_net_host_play_begin()) nebo z osy historie (unicard_net_host_hist_park()). @return 1 přehrává, jinak 0. */
    extern int unicard_net_host_is_playing ( void );

    /**
     * @brief Zná vrstva spojení? (Modul ověřuje svá čísla po obnovení stavu ze snapshotu.)
     *
     * Spojení vrstva zná od otevření do doručení TCP_FAILED, zavření nebo
     * zrušení (i virtuální spojení při přehrávání vstupů).
     * @param id Číslo spojení.
     * @return 1 zná, 0 ne.
     * @pre Emu vlákno.
     */
    extern int unicard_net_host_tcp_known ( uint32_t id );

    /**
     * @brief Čeká dotaz na odpověď? (Modul ověřuje svá čísla po obnovení stavu ze snapshotu.)
     * @param id Číslo dotazu.
     * @return 1 čeká (DNS_OK ani DNS_FAIL ještě nebyl doručen), 0 ne.
     * @pre Emu vlákno.
     */
    extern int unicard_net_host_resolve_pending ( uint32_t id );

    /**
     * @brief Stav vrstvy pro záznam vstupů (start záznamu, checkpoint) jako blob.
     *
     * Blob nese poslední přidělená čísla spojení a dotazu, čísla spojení,
     * která modul zná, čekající dotazy a při přehrávání i fakty ze záznamu,
     * které čekají na doručení (checkpoint vzniká v bodě B_f záznamu vstupů
     * před doručením). Živé fakty blob nenese: do záznamu se dostanou až
     * doručením. Formát little-endian, verze 1 (jen pro tento proces
     * a soubory `.mzr`).
     * @param[out] link Linka modulu (unicard_net_host_get_link()), NULL = nezajímá.
     * @param[out] len Délka blobu.
     * @return Blob (g_malloc, uvolní volající g_free()); nikdy NULL.
     * @pre Emu vlákno.
     */
    extern uint8_t* unicard_net_host_state_save ( int *link, size_t *len );

    /**
     * @brief Nastaví stav vrstvy z blobu (unicard_net_host_state_save()).
     *
     * Při přehrávání vstupů stav přesně (spojení virtuální, fronta faktů ze
     * záznamu). Živě (návrat záznamu na checkpoint) jde o stav, na který
     * sokety hostitele nenavazují: sokety se zavřou bez faktů, spojení
     * z blobu dostanou v příštím B_f TCP_FAILED (reset), dotazy DNS_FAIL
     * (timeout) a liší-li se linka od kabelu, fakt LINK s kabelem.
     * @param link Linka modulu.
     * @param blob Blob, NULL = prázdný stav (čísla spojení a dotazů od 0).
     * @param len Délka blobu.
     * @return 0 = obnoveno, -1 = vadný blob (nastaví se prázdný stav).
     * @pre Emu vlákno; stav modulu už odpovídá blobu (načtený snapshot).
     */
    extern int unicard_net_host_state_restore ( int link, const uint8_t *blob, size_t len );

    /**
     * @brief Začátek přehrávání vstupů: sokety (i odložené krokem zpět) zavře bez faktů a nastaví stav ze záznamu.
     *
     * Od této chvíle vrstva sokety neotvírá a fakty bere jen ze záznamu
     * (unicard_net_host_replay_push()). Volá se i při opakovaném startu
     * přehrávání (seek na začátek).
     * @param link Linka ze záznamu (manifest `unicard_net_cable`, chybějící klíč = 0).
     * @param blob Stav ze záznamu (manifest `unicard_net_state`), NULL = prázdný.
     * @param len Délka blobu.
     * @return 0 = v pořádku, -1 = vadný blob (prázdný stav).
     * @pre Emu vlákno; startovní snapshot záznamu je načtený.
     * @post unicard_net_host_is_playing() == 1.
     */
    extern int unicard_net_host_play_begin ( int link, const uint8_t *blob, size_t len );

    /**
     * @brief Konec přehrávání vstupů: dál živě.
     *
     * Nedoručené fakty ze záznamu se zahodí; spojení a dotazy ze záznamu
     * padají jako při výpadku (unicard_net_host_outage()) a liší-li se
     * linka od skutečného kabelu, přijde fakt LINK s kabelem.
     * @pre Emu vlákno.
     * @post unicard_net_host_is_playing() == 0.
     */
    extern void unicard_net_host_play_end ( void );

    /**
     * @brief Přehrávání: zařadí fakt ze záznamu k doručení v nejbližším B_f.
     * @param kind Druh faktu.
     * @param id Číslo spojení nebo dotazu.
     * @param value Hodnota.
     * @param data TCP_DATA: bajty (vrstva si je zkopíruje), jinak NULL.
     * @param len TCP_DATA: počet bajtů (> 0), jinak 0.
     * @return 0 = zařazeno, -1 = vrstva nepřehrává nebo vadný fakt (nic nezařazeno).
     * @pre Emu vlákno.
     */
    extern int unicard_net_host_replay_push ( en_UNICARD_NET_FACT kind, uint32_t id, uint32_t value,
                                              const uint8_t *data, uint32_t len );

    /**
     * @brief Přehrávání: doručí hned fakty, které čekají ve frontě.
     *
     * Po načtení checkpointu přehrávání pořízeného v bodě B_f záznamu
     * vstupů: tam už byly fakty snímku zařazené, ale doručení (bod B_f
     * vrstvy) proběhlo až za checkpointem. Mimo přehrávání nic nedělá.
     * @pre Emu vlákno.
     */
    extern void unicard_net_host_play_flush ( void );

    /**
     * @brief Krok zpět: odloží živý stav vrstvy a přepne ji na přehrávání faktů osy historie.
     *
     * Spojení se sokety, čekající dotazy, nedoručené živé fakty, čítače čísel
     * a linka počkají (sokety zůstanou otevřené, přijatá data čekají v nich);
     * vrstva má prázdné seznamy a `s_play` 1, stav minulosti nastaví načtení
     * checkpointu osy (unicard_net_host_state_restore()). Za odložení vrstva
     * neotvírá sokety ani nevybírá výsledky překladu.
     * @return 1 = odloženo, 0 = nic (vrstva neběží, už přehrává nebo právě
     *         doručuje).
     * @pre Emu vlákno, osa historie běží, stroj ve stavu konce osy (před
     *      načtením checkpointu).
     * @post Při 1: unicard_net_host_hist_parked() == 1, unicard_net_host_is_playing() == 1.
     */
    extern int unicard_net_host_hist_park ( void );

    /** @brief 1 = živý stav je odložený (unicard_net_host_hist_park()). @return 1 odložený, jinak 0. */
    extern int unicard_net_host_hist_parked ( void );

    /**
     * @brief Návrat z minulosti osy historie: dál živě.
     *
     * @p keep 1 (stroj je zpět v bodě odložení a od něj modul vrstvu
     * nevolal): stav minulosti se zahodí a vrátí se odložený živý stav,
     * spojení pokračují. @p keep 0 (pokračování z jiného bodu, zánik osy):
     * odložené sokety se zavřou bez faktů, spojení a dotazy minulosti padají
     * jako při výpadku (TCP_FAILED reset, DNS_FAIL timeout v příštím B_f),
     * jako unicard_net_host_play_end(). V obou případech se linka srovná
     * s kabelem (fakt LINK, liší-li se). Bez odloženého stavu nic.
     * @param keep 1 = vrátit odložený stav, 0 = výpadek.
     * @pre Emu vlákno, mimo doručování faktů.
     * @post unicard_net_host_hist_parked() == 0; při odloženém stavu
     *       unicard_net_host_is_playing() == 0.
     */
    extern void unicard_net_host_hist_unpark ( int keep );

#ifdef __cplusplus
}
#endif

#endif /* UNICARD_NET_HOST_H */
