/*
 * File:   unicard_net_host.c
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
 * @file unicard_net_host.c
 * @brief Síť karty Unicard přes sokety hostitele (unicard_net_host.h).
 *
 * Neblokující sokety TCP se vybírají jen v bodě B_f (select() s nulovým
 * časem na jeden soket), překlad jmen běží v odpojených vláknech
 * (getaddrinfo, AF_INET), jejichž výsledky čekají ve frontě GAsyncQueue,
 * kterou si emulátorové vlákno vybere v B_f. Fakty pro modul se řadí do
 * fronty a doručují se celé v B_f.
 *
 * Pravidla sítě (unicard_net_policy.h) se kontrolují při každém otevření
 * spojení a před každým systémovým překladem jména; za nimi limity četnosti
 * (token bucket nad monotónním časem hostitele, celý proces, reset MZ ani
 * snapshot je neobnoví). Zákazy se hlásí do logu (první výskyt cíle a souhrn
 * opakování), do události MCP `unicard.network_blocked` (agregovaně, bez
 * obsahu přenosu) a jako poslední zákaz pro GUI.
 */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>

#ifdef _WIN32
/* winsock2.h musí být před windows.h, aby se nedotahoval starý winsock.h. */
#include <winsock2.h>
#include <ws2tcpip.h>
/** @brief Soket hostitele. */
typedef SOCKET unet_sock_t;
/** @brief Neplatný soket. */
#define UNET_INVALID_SOCK INVALID_SOCKET
/** @brief Délka argumentu getsockopt(). */
typedef int unet_optlen_t;
/** @brief Zavře soket hostitele @p s. */
#define unet_closesocket(s) closesocket(s)
/** @brief Kód poslední chyby soketové vrstvy. */
#define unet_errno() WSAGetLastError()
/** @brief Režim shutdown(): konec odesílání. */
#define UNET_SHUT_WR SD_SEND
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
/** @brief Soket hostitele. */
typedef int unet_sock_t;
/** @brief Neplatný soket. */
#define UNET_INVALID_SOCK (-1)
/** @brief Délka argumentu getsockopt(). */
typedef socklen_t unet_optlen_t;
/** @brief Zavře soket hostitele @p s. */
#define unet_closesocket(s) close(s)
/** @brief Kód poslední chyby soketové vrstvy. */
#define unet_errno() (errno)
/** @brief Režim shutdown(): konec odesílání. */
#define UNET_SHUT_WR SHUT_WR
#endif

/* send() na POSIXu by při zavřené protistraně poslal SIGPIPE; MSG_NOSIGNAL
 * ho potlačí (macOS ho nemá, tam SO_NOSIGPIPE při vytvoření soketu). */
#ifndef MSG_NOSIGNAL
/** @brief Příznak send() bez SIGPIPE; kde ho platforma nemá, 0 (bez účinku). */
#define MSG_NOSIGNAL 0
#endif

#include "replay.h"
#include "unicard_net_host.h"
#include "unicard_net_policy.h"

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) && defined(MZ800EMU_CFG_MCP_SERVER_ENABLED)
#include "mcp/event_bus.h"
#define UNET_HAVE_EVENT_BUS 1
#endif


/* ====================================================================== */
/* Stav vrstvy                                                             */
/* ====================================================================== */

/** @brief Stav spojení, které vrstva vede. */
typedef enum en_UNET_CONN_STATE {
    UNET_CONN_CONNECTING = 0,   /**< connect() běží, čeká se na zápisovatelnost soketu. */
    UNET_CONN_OPEN,             /**< Navázané; posílá se i přijímá. */
    UNET_CONN_PEER_CLOSED       /**< Protistrana zavřela (FIN); jen se posílá, dokud modul nezavře. */
} en_UNET_CONN_STATE;

/**
 * @brief Jedno spojení TCP, jak ho vidí modul (záznam v s_conns).
 *
 * Záznam vznikne voláním unicard_net_host_tcp_open() (s příjemcem faktů)
 * a zanikne jen deterministicky: doručením faktu TCP_FAILED, zavřením nebo
 * zrušením modulem, změnou příjemce. Návratová hodnota
 * unicard_net_host_tcp_send() tak závisí jen na tom, co modul viděl, a ne
 * na tom, kdy hostitel zjistil chybu soketu; záznam a přehrání vstupů
 * dávají modulu tytéž odpovědi.
 *
 * Tři podoby záznamu:
 *  - živé spojení: `sock` platný, `dead` 0;
 *  - mrtvé spojení: soket už zavřený (chyba, odmítnutí, výpadek, strop),
 *    `sock` UNET_INVALID_SOCK, `dead` 1, fakt TCP_FAILED čeká ve frontě
 *    nebo v dávce; záznam zanikne jeho doručením;
 *  - virtuální spojení (přehrávání vstupů, unicard_net_host_play_begin()):
 *    `sock` UNET_INVALID_SOCK, `dead` 0, fakty přicházejí ze záznamu.
 *
 * Vlastnictví: pole s_conns; soket i `tx` uvolní unet_conn_free().
 * @invariant `dead` 1 => `sock` == UNET_INVALID_SOCK.
 */
typedef struct st_UNET_CONN {
    uint32_t id;                /**< Číslo spojení (> 0, v rámci procesu se neopakuje). */
    unet_sock_t sock;           /**< Neblokující soket, UNET_INVALID_SOCK u mrtvého a virtuálního spojení. */
    en_UNET_CONN_STATE state;   /**< Stav (jen živé spojení). */
    GByteArray *tx;             /**< Bajty čekající na odeslání (nejvýš UNICARD_NET_HOST_MAX_PENDING_TX). */
    uint32_t window;            /**< Okno příjmu: kolik bajtů smí vrstva ještě doručit. */
    int dead;                   /**< 1 = soket zavřený, fakt TCP_FAILED čeká na doručení. */
    uint32_t ip;                /**< Cíl (živé spojení; kontrola pravidel po jejich změně). */
    uint16_t port;              /**< Port cíle. */
} st_UNET_CONN;

/**
 * @brief Fakt ve frontě k doručení.
 *
 * Vlastnictví: `data` (g_malloc) patří frontě; uvolní ho unet_qfact_clear().
 * Zahozený fakt (zavřené spojení, zrušený dotaz) má `dropped` 1.
 */
typedef struct st_UNET_QFACT {
    en_UNICARD_NET_FACT kind;   /**< Druh. */
    uint32_t id;                /**< Číslo spojení nebo dotazu. */
    uint32_t value;             /**< Hodnota (st_UNICARD_NET_FACT.value). */
    uint8_t *data;              /**< TCP_DATA: bajty, jinak NULL. */
    uint32_t len;               /**< TCP_DATA: počet bajtů. */
    int dropped;                /**< 1 = nedoručovat. */
} st_UNET_QFACT;

/**
 * @brief Výsledek vlákna překladu jména.
 *
 * Vlastnictví: vlákno ho alokuje (g_new0) a vloží do s_res_queue,
 * emulátorové vlákno ho po vyzvednutí uvolní.
 */
typedef struct st_UNET_RESOLVE_RESULT {
    uint32_t id;    /**< Číslo dotazu. */
    guint gen;      /**< Generace dotazů při zadání (s_res_gen); jiná = výsledek patří zapomenutému dotazu. */
    int ok;         /**< 1 = přeloženo. */
    uint32_t ip;    /**< Adresa (ok 1). */
    uint32_t fail;  /**< en_UNICARD_NET_FAIL (ok 0). */
} st_UNET_RESOLVE_RESULT;

/** @brief Úloha vlákna překladu (vlastní ji vlákno, uvolní ji po dokončení). */
typedef struct st_UNET_RESOLVE_JOB {
    uint32_t id;    /**< Číslo dotazu. */
    guint gen;      /**< Generace dotazů při zadání (s_res_gen). */
    char *name;     /**< Jméno (g_strdup). */
} st_UNET_RESOLVE_JOB;

int g_unicard_net_host_frame_hook = 0;

/** @brief Počet živých úloh překladu (st_UNET_RESOLVE_JOB), atomicky; kontrola úklidu v testech. */
static gint s_resolve_jobs = 0;

/** @brief Spojení (st_UNET_CONN*), v pořadí otevření. */
static GPtrArray *s_conns = NULL;
/**
 * @brief Čísla čekajících dotazů (uint32_t), v pořadí zadání.
 *
 * Živě dotazy, jejichž vlákno překladu ještě běží; při přehrávání vstupů
 * dotazy, kterým ze záznamu ještě nepřišel fakt DNS_OK ani DNS_FAIL.
 */
static GArray *s_resolves = NULL;
/**
 * @brief Počet běžících vláken překladu (i zrušených dotazů); atomicky.
 *
 * Zvyšuje vlákno emulátoru před startem vlákna, snižuje vlákno překladu
 * po odevzdání výsledku. Mez UNICARD_NET_HOST_MAX_RESOLVE_THREADS.
 */
static gint s_resolve_threads = 0;
/** @brief Fakty k doručení v příštím B_f (st_UNET_QFACT). */
static GArray *s_facts = NULL;
/** @brief Dávka, která se právě doručuje (st_UNET_QFACT); NULL mimo doručování. */
static GArray *s_batch = NULL;
/** @brief Index právě doručovaného faktu v s_batch. */
static guint s_batch_pos = 0;
/**
 * @brief Výsledky vláken překladu.
 *
 * Vlastnictví: vznikne při prvním unicard_net_host_init() a už se
 * neuvolní, protože odpojená vlákna do ní smí psát i po ukončení vrstvy.
 */
static GAsyncQueue *s_res_queue = NULL;
/** @brief Testovací tabulka jmen: malými písmeny -> GUINT_TO_POINTER(adresa). */
static GHashTable *s_hosts = NULL;

/** @brief Příjemce faktů (NULL = žádný). */
static unicard_net_host_sink_fn s_sink = NULL;
/** @brief Kontext příjemce. */
static void *s_sink_ctx = NULL;

/** @brief Kabel: 1 zapojený, 0 vytažený (volba uživatele, skutečný stav hostitele). */
static int s_cable = 0;
/**
 * @brief Linka, jak ji vidí modul: 1 zapojená, 0 vytažená.
 *
 * Mění se doručením faktu LINK (a bez příjemce faktů přímo s kabelem); při
 * přehrávání vstupů ji určuje záznam (manifest, fakty LINK), ne s_cable.
 */
static int s_link = 0;
/** @brief 1 = přehrávání vstupů: žádné sokety ani politika, fakty jen ze záznamu. */
static int s_play = 0;
/**
 * @brief Generace dotazů: zvýší se, když vrstva zapomene čekající dotazy.
 *
 * Výsledek vlákna překladu s jinou generací se zahodí; čísla dotazů se
 * po obnovení stavu (unicard_net_host_state_restore()) mohou opakovat.
 */
static guint s_res_gen = 0;
/** @brief Účinná pravidla sítě (unicard_net_host_set_policy()). */
static st_UNICARD_NET_POLICY_CFG s_policy;
/** @brief 1 = pravidla se změnila za odloženého živého stavu: zkontrolovat spojení při návratu. */
static int s_policy_recheck = 0;
/** @brief 1 = limity četnosti zapnuté. */
static int s_rate_on = 1;
/** @brief 1 = buckety nastavené (jednou za proces; init vrstvy rozpočet neobnoví). */
static int s_rate_ready = 0;
/** @brief Limit nových pokusů o spojení TCP. */
static st_UNICARD_NET_BUCKET s_rate_tcp;
/** @brief Limit systémových překladů jmen. */
static st_UNICARD_NET_BUCKET s_rate_dns;

/** @brief Nejvíc různých zakázaných cílů, které si hlášení pamatuje (log a události). */
#define UNET_BLOCK_KEYS 32
/** @brief Nejkratší odstup událostí MCP o opakovaném zákazu téhož cíle [us]. */
#define UNET_BLOCK_EVENT_GAP_US ( 1000 * 1000 )

/**
 * @brief Počítadlo zákazů jednoho cíle (operace, adresa, port, důvod).
 *
 * Invariant: `count` >= `reported`; `reported` = počet zákazů, které už
 * nese poslední událost MCP.
 */
typedef struct st_UNET_BLOCK_KEY {
    const char *op;                 /**< Operace (statický řetězec). */
    uint32_t ip;                    /**< Cíl. */
    uint16_t port;                  /**< Port. */
    en_UNICARD_NET_POLICY reason;   /**< Důvod. */
    uint32_t count;                 /**< Počet zákazů. */
    uint32_t reported;              /**< Počet zákazů v poslední události. */
    gint64 last_event_us;           /**< Čas poslední poslané události. */
    uint8_t event_sent;             /**< 1 = pro cíl už odešla událost MCP (odběratel byl přihlášený). */
} st_UNET_BLOCK_KEY;

/**
 * @brief Hlášení zákazů: poslední zákaz (GUI) a počítadla cílů (log, MCP).
 *
 * Zapisuje emu vlákno, `last` čte i vlákno UI (pod `lock`).
 */
static struct {
    GMutex lock;                            /**< Chrání `last`. */
    st_UNICARD_NET_BLOCKED last;            /**< Poslední zákaz. */
    st_UNET_BLOCK_KEY keys[UNET_BLOCK_KEYS]; /**< Počítadla cílů (prvních UNET_BLOCK_KEYS různých). */
    unsigned nkeys;                         /**< Počet platných `keys`. */
    uint32_t untracked;                     /**< Zákazy cílů, které se do `keys` nevešly. */
} s_block;
/** @brief 1 = režim offline. */
static int s_offline = 0;
/** @brief Port MCP vlastního procesu (0 = žádný); atomicky. */
static gint s_blocked_port = 0;

/** @brief Poslední přidělené číslo spojení. */
static uint32_t s_last_conn_id = 0;
/** @brief Poslední přidělené číslo dotazu. */
static uint32_t s_last_query_id = 0;

#ifdef _WIN32
/** @brief 1 = WSAStartup proběhl (WSACleanup se nevolá, WinSock počítá volání). */
static int s_wsa_ready = 0;
#endif

/**
 * @brief Živý stav vrstvy odložený po dobu kroku zpět (unicard_net_host_hist_park()).
 *
 * V minulosti osy historie vrstva přehrává fakty z osy (`s_play` 1) nad
 * vlastními (virtuálními) seznamy; skutečná spojení, čekající dotazy
 * a nedoručené živé fakty počkají tady. Návrat do přítomnosti je vrátí
 * (unicard_net_host_hist_unpark() s `keep` 1), nebo zavře jako výpadek.
 *
 * Vlastnictví: pole patří vrstvě; uvolní je unicard_net_host_hist_unpark()
 * nebo unicard_net_host_exit().
 * @invariant `active` 1 => `conns`, `resolves`, `facts` platné a `s_play` 1.
 */
static struct {
    int active;                 /**< 1 = živý stav je odložený. */
    GPtrArray *conns;           /**< Spojení se sokety (st_UNET_CONN*). */
    GArray *resolves;           /**< Čekající dotazy (uint32_t). */
    GArray *facts;              /**< Nedoručené živé fakty (st_UNET_QFACT). */
    uint32_t last_conn_id;      /**< Poslední přidělené číslo spojení. */
    uint32_t last_query_id;     /**< Poslední přidělené číslo dotazu. */
    int link;                   /**< Linka modulu. */
    guint res_gen;              /**< Generace dotazů (výsledky vláken k odloženým dotazům). */
} s_park;


/* ====================================================================== */
/* Pomocné funkce                                                          */
/* ====================================================================== */

/** @brief Přepočítá příznak g_unicard_net_host_frame_hook. */
static void unet_update_hook ( void ) {
    g_unicard_net_host_frame_hook = ( ( s_conns && s_conns->len ) || ( s_resolves && s_resolves->len )
                                      || ( s_facts && s_facts->len ) ) ? 1 : 0;
}


/**
 * @brief Další číslo (> 0) z čítače, přeskočí 0 po přetečení.
 * @param counter Čítač (s_last_conn_id nebo s_last_query_id), zvýší se.
 * @return Nové číslo.
 */
static uint32_t unet_next_id ( uint32_t *counter ) {
    ( *counter )++;
    if ( *counter == 0 ) ( *counter )++;
    return *counter;
}


/**
 * @brief Uvolní data faktu z fronty (clear func polí s_facts a dávky).
 * @param p Ukazatel na st_UNET_QFACT.
 */
static void unet_qfact_clear ( gpointer p ) {
    st_UNET_QFACT *f = (st_UNET_QFACT*) p;
    g_free ( f->data );
    f->data = NULL;
}


/**
 * @brief Zařadí fakt k doručení v příštím B_f.
 * @param kind Druh faktu.
 * @param id Číslo spojení nebo dotazu (LINK 0).
 * @param value Hodnota (st_UNICARD_NET_FACT.value).
 * @param data TCP_DATA: bajty, které fronta převezme (g_malloc), jinak NULL.
 * @param len TCP_DATA: počet bajtů, jinak 0.
 * @pre unicard_net_host_init() proběhl (s_facts existuje).
 */
static void unet_queue_fact ( en_UNICARD_NET_FACT kind, uint32_t id, uint32_t value, uint8_t *data, uint32_t len ) {
    st_UNET_QFACT f;
    f.kind = kind;
    f.id = id;
    f.value = value;
    f.data = data;
    f.len = len;
    f.dropped = 0;
    g_array_append_val ( s_facts, f );
    unet_update_hook ( );
}


/** @brief Týká se druh faktu spojení? @param kind Druh. @return 1 ano (ne dotaz ani linka), 0 ne. */
static int unet_fact_is_tcp ( en_UNICARD_NET_FACT kind ) {
    return ( kind == UNICARD_NET_FACT_TCP_CONNECTED ) || ( kind == UNICARD_NET_FACT_TCP_FAILED )
        || ( kind == UNICARD_NET_FACT_TCP_DATA ) || ( kind == UNICARD_NET_FACT_TCP_PEER_CLOSED )
        || ( kind == UNICARD_NET_FACT_TCP_SENT );
}


/** @brief Týká se druh faktu dotazu DNS? @param kind Druh. @return 1 ano, 0 ne. */
static int unet_fact_is_dns ( en_UNICARD_NET_FACT kind ) {
    return ( kind == UNICARD_NET_FACT_DNS_OK ) || ( kind == UNICARD_NET_FACT_DNS_FAIL );
}


/**
 * @brief Zahodí čekající fakty spojení nebo dotazu (ve frontě i ve zbytku doručované dávky).
 * @param id Číslo spojení nebo dotazu.
 * @param tcp 1 = fakty spojení, 0 = fakty dotazu.
 */
static void unet_drop_facts ( uint32_t id, int tcp ) {
    GArray *arrs[2] = { s_facts, s_batch };
    for ( int a = 0; a < 2; a++ ) {
        GArray *arr = arrs[a];
        if ( !arr ) continue;
        guint from = ( arr == s_batch ) ? s_batch_pos + 1 : 0;
        for ( guint i = from; i < arr->len; i++ ) {
            st_UNET_QFACT *f = &g_array_index ( arr, st_UNET_QFACT, i );
            if ( f->id != id ) continue;
            if ( tcp ? unet_fact_is_tcp ( f->kind ) : unet_fact_is_dns ( f->kind ) ) f->dropped = 1;
        };
    };
}


/** @brief Najde spojení podle čísla. @param id Číslo spojení. @return Index v s_conns, -1 = není. */
static int unet_conn_find ( uint32_t id ) {
    if ( !s_conns || id == 0 ) return -1;
    for ( guint i = 0; i < s_conns->len; i++ ) {
        st_UNET_CONN *c = (st_UNET_CONN*) g_ptr_array_index ( s_conns, i );
        if ( c->id == id ) return (int) i;
    };
    return -1;
}


/** @brief Nastaví soket do neblokujícího režimu. @param s Soket. @return 0 = OK, -1 = chyba. */
static int unet_set_nonblocking ( unet_sock_t s ) {
#ifdef _WIN32
    u_long mode = 1;
    return ( ioctlsocket ( s, FIONBIO, &mode ) == 0 ) ? 0 : -1;
#else
    int fl = fcntl ( s, F_GETFL, 0 );
    if ( fl < 0 ) return -1;
    return ( fcntl ( s, F_SETFL, fl | O_NONBLOCK ) == 0 ) ? 0 : -1;
#endif
}


/** @brief Znamená chyba "zatím nic" (neblokující operace by čekala)? @param err Kód chyby soketu. @return 1 ano, 0 ne. */
static int unet_err_would_block ( int err ) {
#ifdef _WIN32
    return ( err == WSAEWOULDBLOCK ) || ( err == WSAEINPROGRESS ) || ( err == WSAEALREADY );
#else
    return ( err == EAGAIN ) || ( err == EWOULDBLOCK ) || ( err == EINPROGRESS ) || ( err == EALREADY ) || ( err == EINTR );
#endif
}


/** @brief Převede chybu soketu na důvod selhání spojení. @param err Kód chyby soketu. @return en_UNICARD_NET_FAIL. */
static uint32_t unet_err_to_fail ( int err ) {
#ifdef _WIN32
    if ( err == WSAECONNREFUSED ) return UNICARD_NET_FAIL_REFUSED;
    if ( ( err == WSAETIMEDOUT ) || ( err == WSAEHOSTUNREACH ) || ( err == WSAENETUNREACH ) ) return UNICARD_NET_FAIL_TIMEOUT;
#else
    if ( err == ECONNREFUSED ) return UNICARD_NET_FAIL_REFUSED;
    if ( ( err == ETIMEDOUT ) || ( err == EHOSTUNREACH ) || ( err == ENETUNREACH ) ) return UNICARD_NET_FAIL_TIMEOUT;
#endif
    return UNICARD_NET_FAIL_RESET;
}


/**
 * @brief select() s nulovým časem na jeden soket.
 * @param s Soket.
 * @param want_write 1 = ptát se i na zápis a výjimku (navazování spojení).
 * @param rd Výstup: čitelný. @param wr Výstup: zapisovatelný. @param ex Výstup: výjimka.
 * @return 0 = OK, -1 = chyba select() nebo (POSIX) deskriptor mimo fd_set.
 *
 * Na POSIXu je fd_set bitová mapa do FD_SETSIZE: FD_SET s větším
 * deskriptorem by zapsal za konec pole. Takový soket odmítne už
 * unicard_net_host_tcp_open(); kontrola tady je obranná. Ve Windows je
 * fd_set pole soketů a mez neplatí.
 */
static int unet_select_one ( unet_sock_t s, int want_write, int *rd, int *wr, int *ex ) {
#ifndef _WIN32
    if ( ( s < 0 ) || ( s >= FD_SETSIZE ) ) return -1;
#endif
    fd_set r, w, e;
    FD_ZERO ( &r );
    FD_ZERO ( &w );
    FD_ZERO ( &e );
    FD_SET ( s, &r );
    if ( want_write ) {
        FD_SET ( s, &w );
        FD_SET ( s, &e );
    };
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    int n = select ( (int) ( s + 1 ), &r, want_write ? &w : NULL, want_write ? &e : NULL, &tv );
    if ( n < 0 ) return -1;
    *rd = FD_ISSET ( s, &r ) ? 1 : 0;
    *wr = want_write && FD_ISSET ( s, &w ) ? 1 : 0;
    *ex = want_write && FD_ISSET ( s, &e ) ? 1 : 0;
    return 0;
}


/** @brief Chyba čekající na soketu (SO_ERROR). @param s Soket. @return Kód chyby, 0 = žádná. */
static int unet_sock_error ( unet_sock_t s ) {
    int err = 0;
    unet_optlen_t len = sizeof ( err );
    if ( getsockopt ( s, SOL_SOCKET, SO_ERROR, (char*) &err, &len ) != 0 ) return unet_errno ( );
    return err;
}


/**
 * @brief Pošle z `tx` spojení, kolik soket přijme.
 * @param c Spojení.
 * @param err Výstup: kód chyby soketu (jen při návratu -1).
 * @param sent Výstup: k hodnotě se přičte počet převzatých bajtů (NULL = nezajímá).
 * @return 0 = OK (i částečně), -1 = chyba soketu (číslo v *err).
 */
static int unet_conn_flush ( st_UNET_CONN *c, int *err, uint32_t *sent ) {
    while ( c->tx->len ) {
        int chunk = ( c->tx->len > 65536 ) ? 65536 : (int) c->tx->len;
        int n = (int) send ( c->sock, (const char*) c->tx->data, chunk, MSG_NOSIGNAL );
        if ( n > 0 ) {
            g_byte_array_remove_range ( c->tx, 0, (guint) n );
            if ( sent ) *sent += (uint32_t) n;
            continue;
        };
        int e = unet_errno ( );
        if ( unet_err_would_block ( e ) ) return 0;
        *err = e;
        return -1;
    };
    return 0;
}


/** @brief Zavře soket a uvolní spojení. @param c Spojení (po návratu neplatné). @param rst 1 = zrušit (RST), 0 = zavřít (FIN). */
static void unet_conn_free ( st_UNET_CONN *c, int rst ) {
    if ( c->sock != UNET_INVALID_SOCK ) {
        if ( rst ) {
            struct linger lg;
            lg.l_onoff = 1;
            lg.l_linger = 0;
            setsockopt ( c->sock, SOL_SOCKET, SO_LINGER, (const char*) &lg, sizeof ( lg ) );
        } else {
            /* Nepřečtená příchozí data by při zavření vyvolala RST místo FIN:
             * dočíst a zahodit, co už čeká. */
            char drain[512];
            for ( int i = 0; i < 64; i++ ) {
                int n = (int) recv ( c->sock, drain, sizeof ( drain ), 0 );
                if ( n <= 0 ) break;
            };
            shutdown ( c->sock, UNET_SHUT_WR );
        };
        unet_closesocket ( c->sock );
    };
    g_byte_array_unref ( c->tx );
    g_free ( c );
}


/** @brief Odebere spojení z s_conns a uvolní ho. @param idx Index v s_conns. @param rst 1 = RST, 0 = FIN. */
static void unet_conn_remove ( guint idx, int rst ) {
    st_UNET_CONN *c = (st_UNET_CONN*) g_ptr_array_index ( s_conns, idx );
    g_ptr_array_remove_index ( s_conns, idx );
    unet_conn_free ( c, rst );
    unet_update_hook ( );
}


/**
 * @brief Zavře soket spojení (RST) a označí ho jako mrtvé; záznam zůstane v s_conns.
 * @param c Spojení.
 * @post `c->dead` 1, `c->sock` UNET_INVALID_SOCK, `c->tx` prázdné. Fakt
 *       TCP_FAILED zařadí volající.
 */
static void unet_conn_kill ( st_UNET_CONN *c ) {
    if ( c->sock != UNET_INVALID_SOCK ) {
        struct linger lg;
        lg.l_onoff = 1;
        lg.l_linger = 0;
        setsockopt ( c->sock, SOL_SOCKET, SO_LINGER, (const char*) &lg, sizeof ( lg ) );
        unet_closesocket ( c->sock );
        c->sock = UNET_INVALID_SOCK;
    };
    g_byte_array_set_size ( c->tx, 0 );
    c->dead = 1;
}


/**
 * @brief Přidá záznam spojení bez soketu.
 * @param id Číslo spojení.
 * @param dead 1 = mrtvé (volající zařadí TCP_FAILED), 0 = virtuální (přehrávání).
 */
static void unet_conn_add_nosock ( uint32_t id, int dead ) {
    st_UNET_CONN *c = g_new0 ( st_UNET_CONN, 1 );
    c->id = id;
    c->sock = UNET_INVALID_SOCK;
    c->state = UNET_CONN_OPEN;
    c->tx = g_byte_array_new ( );
    c->dead = dead;
    g_ptr_array_add ( s_conns, c );
    unet_update_hook ( );
}


/**
 * @brief Přidá mrtvé spojení a zařadí jeho TCP_FAILED (odmítnuté nebo nepovedené otevření).
 * @param id Číslo spojení.
 * @param fail Důvod (en_UNICARD_NET_FAIL).
 */
static void unet_conn_add_failed ( uint32_t id, uint32_t fail ) {
    unet_conn_add_nosock ( id, 1 );
    unet_queue_fact ( UNICARD_NET_FACT_TCP_FAILED, id, fail, NULL, 0 );
}


/** @brief Počet spojení se skutečným soketem hostitele. @return Počet. */
static int unet_live_sock_count ( void ) {
    int n = 0;
    if ( !s_conns ) return 0;
    for ( guint i = 0; i < s_conns->len; i++ ) {
        if ( ( (st_UNET_CONN*) g_ptr_array_index ( s_conns, i ) )->sock != UNET_INVALID_SOCK ) n++;
    };
    return n;
}


/**
 * @brief Zavře všechna spojení, zapomene dotazy a fakty (bez doručení).
 *
 * Zvýší generaci dotazů: výsledky vláken překladu k zapomenutým dotazům se
 * při vyzvednutí zahodí, i kdyby se číslo dotazu později opakovalo.
 */
static void unet_forget_all ( void ) {
    if ( s_conns ) {
        while ( s_conns->len ) unet_conn_remove ( s_conns->len - 1, 1 );
    };
    if ( s_resolves ) g_array_set_size ( s_resolves, 0 );
    if ( s_facts ) g_array_set_size ( s_facts, 0 );
    if ( s_batch ) {
        for ( guint i = s_batch_pos + 1; i < s_batch->len; i++ ) g_array_index ( s_batch, st_UNET_QFACT, i ).dropped = 1;
    };
    /* výsledky vláken k zapomenutým dotazům se zahodí při vyzvednutí */
    s_res_gen++;
    unet_update_hook ( );
}


/**
 * @brief Uvolní seznamy vrstvy mimo s_conns / s_resolves / s_facts (sokety zavře RST).
 * @param conns Spojení (st_UNET_CONN*), NULL = nic.
 * @param resolves Dotazy, NULL = nic.
 * @param facts Fakty (uvolní je funkce pole unet_qfact_clear()), NULL = nic.
 */
static void unet_lists_free ( GPtrArray *conns, GArray *resolves, GArray *facts ) {
    if ( conns ) {
        for ( guint i = 0; i < conns->len; i++ ) unet_conn_free ( (st_UNET_CONN*) g_ptr_array_index ( conns, i ), 1 );
        g_ptr_array_free ( conns, TRUE );
    };
    if ( resolves ) g_array_free ( resolves, TRUE );
    if ( facts ) g_array_free ( facts, TRUE );
}


/**
 * @brief Zahodí odložený živý stav (s_park) bez faktů: sokety zavře, dotazy zapomene.
 *
 * Volá se, když odložený stav už nikdy nenaváže (start přehrávání `.mzr`,
 * konec vrstvy). `s_play` nemění.
 */
static void unet_park_discard ( void ) {
    if ( !s_park.active ) return;
    unet_lists_free ( s_park.conns, s_park.resolves, s_park.facts );
    memset ( &s_park, 0, sizeof ( s_park ) );
    /* výsledky vláken k odloženým dotazům se zahodí */
    s_res_gen++;
}


/** @brief Zapamatuje dotaz jako čekající. @param id Číslo dotazu. */
static void unet_resolve_add ( uint32_t id ) {
    g_array_append_val ( s_resolves, id );
    unet_update_hook ( );
}


/** @brief Odebere čekající dotaz. @param id Číslo dotazu. @return 1 = byl čekající, 0 = nebyl. */
static int unet_resolve_remove ( uint32_t id ) {
    for ( guint i = 0; i < s_resolves->len; i++ ) {
        if ( g_array_index ( s_resolves, uint32_t, i ) == id ) {
            g_array_remove_index ( s_resolves, i );
            unet_update_hook ( );
            return 1;
        };
    };
    return 0;
}


/* ====================================================================== */
/* Hlášení zákazů pravidel sítě                                            */
/* ====================================================================== */

/**
 * @brief Pošle událost MCP `unicard.network_blocked` (bez obsahu přenosu a bez jména DNS).
 * @param k Počítadlo cíle (`count` = počet zákazů včetně tohoto).
 * @return 1 = poslána, 0 = bez odběratele (nebo bez sběrnice událostí).
 */
static int unet_block_event ( st_UNET_BLOCK_KEY *k ) {
#ifdef UNET_HAVE_EVENT_BUS
    if ( !event_bus_has_subscriber ( "unicard.network_blocked" ) ) return 0;
    JsonObject *o = json_object_new ( );
    char ip[16];
    snprintf ( ip, sizeof ( ip ), "%u.%u.%u.%u", k->ip >> 24, ( k->ip >> 16 ) & 0xFF, ( k->ip >> 8 ) & 0xFF, k->ip & 0xFF );
    json_object_set_string_member ( o, "op", k->op );
    json_object_set_string_member ( o, "ip", k->ip ? ip : "" );
    json_object_set_int_member ( o, "port", k->port );
    json_object_set_string_member ( o, "reason", unicard_net_policy_reason_name ( k->reason ) );
    json_object_set_string_member ( o, "profile", unicard_net_profile_name ( s_policy.profile ) );
    json_object_set_int_member ( o, "count", k->count );
    event_bus_emit ( "unicard.network_blocked", o );
    return 1;
#else
    (void) k;
    return 0;
#endif
}


/**
 * @brief Zaznamená zákaz: poslední zákaz pro GUI, log (první výskyt cíle) a událost MCP.
 *
 * Událost MCP přijde při prvním zákazu cíle, který zastihne odběratele,
 * hned, při opakování nejvýš jednou za UNET_BLOCK_EVENT_GAP_US od poslední
 * poslané události, s počtem zákazů od startu. Cíle nad
 * UNET_BLOCK_KEYS se jen počítají (jedno hlášení v logu).
 * @param op Operace (`tcp`, `dns`, `policy`), statický řetězec.
 * @param ip Cíl (0 u DNS).
 * @param port Port (0 u DNS).
 * @param reason Důvod.
 * @param name Jméno u DNS (jen do logu), jinak NULL.
 * @pre Emu vlákno.
 */
static void unet_note_blocked ( const char *op, uint32_t ip, uint16_t port, en_UNICARD_NET_POLICY reason, const char *name ) {
    g_mutex_lock ( &s_block.lock );
    s_block.last.valid = 1;
    s_block.last.op = op;
    s_block.last.ip = ip;
    s_block.last.port = port;
    s_block.last.reason = reason;
    s_block.last.count++;
    g_mutex_unlock ( &s_block.lock );

    st_UNET_BLOCK_KEY *k = NULL;
    for ( unsigned i = 0; i < s_block.nkeys; i++ ) {
        st_UNET_BLOCK_KEY *c = &s_block.keys[i];
        if ( ( c->op == op ) && ( c->ip == ip ) && ( c->port == port ) && ( c->reason == reason ) ) {
            k = c;
            break;
        };
    };
    gint64 now = g_get_monotonic_time ( );
    if ( !k ) {
        if ( s_block.nkeys >= UNET_BLOCK_KEYS ) {
            if ( s_block.untracked++ == 0 )
                g_message ( "Unicard network: more than %d blocked targets, further ones are not logged", UNET_BLOCK_KEYS );
            return;
        };
        k = &s_block.keys[s_block.nkeys++];
        memset ( k, 0, sizeof ( *k ) );
        k->op = op;
        k->ip = ip;
        k->port = port;
        k->reason = reason;
        if ( ip ) {
            g_message ( "Unicard network: blocked %s to %u.%u.%u.%u:%u (%s, profile %s)", op,
                        ip >> 24, ( ip >> 16 ) & 0xFF, ( ip >> 8 ) & 0xFF, ip & 0xFF, port,
                        unicard_net_policy_reason_text ( reason, ip ), unicard_net_profile_name ( s_policy.profile ) );
        } else {
            g_message ( "Unicard network: blocked %s '%s' (%s, profile %s)", op, name ? name : "",
                        unicard_net_policy_reason_text ( reason, 0 ), unicard_net_profile_name ( s_policy.profile ) );
        };
    };
    k->count++;
    /* odstup se počítá od poslané události: zákaz bez odběratele odběratele,
     * který se přihlásí potom, o první událost cíle nepřipraví */
    if ( !k->event_sent || ( now - k->last_event_us >= UNET_BLOCK_EVENT_GAP_US ) ) {
        if ( unet_block_event ( k ) ) {
            k->last_event_us = now;
            k->event_sent = 1;
            k->reported = k->count;
        };
    };
}


/**
 * @brief Souhrn opakovaných zákazů do logu a vynulování počítadel cílů.
 *
 * Volá se při změně pravidel a při ukončení vrstvy.
 * @pre Emu vlákno.
 */
static void unet_block_summary ( void ) {
    for ( unsigned i = 0; i < s_block.nkeys; i++ ) {
        st_UNET_BLOCK_KEY *k = &s_block.keys[i];
        if ( k->count < 2 ) continue;
        if ( k->ip ) {
            g_message ( "Unicard network: %s to %u.%u.%u.%u:%u blocked %u times (%s)", k->op,
                        k->ip >> 24, ( k->ip >> 16 ) & 0xFF, ( k->ip >> 8 ) & 0xFF, k->ip & 0xFF, k->port, k->count,
                        unicard_net_policy_reason_text ( k->reason, k->ip ) );
        } else {
            g_message ( "Unicard network: %s blocked %u times (%s)", k->op, k->count,
                        unicard_net_policy_reason_text ( k->reason, 0 ) );
        };
    };
    if ( s_block.untracked ) g_message ( "Unicard network: %u more blocked attempts to other targets", s_block.untracked );
    s_block.nkeys = 0;
    s_block.untracked = 0;
}


/**
 * @brief Rozhodnutí pravidel o cíli bez kabelu (kontrola po změně pravidel i při otevření).
 * @param ip Cíl.
 * @param port Port.
 * @return Výsledek unicard_net_policy_check() s účinnými pravidly.
 */
static en_UNICARD_NET_POLICY unet_policy_target ( uint32_t ip, uint16_t port ) {
    return unicard_net_policy_check ( &s_policy, ip, port, s_offline, g_atomic_int_get ( &s_blocked_port ) );
}


/**
 * @brief Odebere pokus z bucketu, pokud jsou limity zapnuté.
 * @param b Bucket.
 * @return 1 = pokus povolen, 0 = limit vyčerpán.
 */
static int unet_rate_take ( st_UNICARD_NET_BUCKET *b ) {
    if ( !s_rate_on ) return 1;
    return unicard_net_bucket_take ( b, g_get_monotonic_time ( ) );
}


/* ====================================================================== */
/* Vlákno překladu jmen                                                    */
/* ====================================================================== */

/**
 * @brief Tělo vlákna překladu: getaddrinfo(AF_INET), výsledek do s_res_queue.
 *
 * Vlákno je odpojené (g_thread_unref hned po startu); úlohu uvolní samo
 * a na konci sníží s_resolve_threads.
 * Jméno bez adresy IPv4 a EAI_NONAME (EAI_NODATA) = NXDOMAIN, jiná chyba
 * resolveru = UNICARD_NET_FAIL_TIMEOUT.
 * @param data st_UNET_RESOLVE_JOB (vlastnictví přechází na vlákno).
 * @return NULL.
 */
static gpointer unet_resolve_thread ( gpointer data ) {
    st_UNET_RESOLVE_JOB *job = (st_UNET_RESOLVE_JOB*) data;
    st_UNET_RESOLVE_RESULT *res = g_new0 ( st_UNET_RESOLVE_RESULT, 1 );
    res->id = job->id;
    res->gen = job->gen;

    struct addrinfo hints;
    memset ( &hints, 0, sizeof ( hints ) );
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *ai = NULL;
    int rc = getaddrinfo ( job->name, NULL, &hints, &ai );
    if ( ( rc == 0 ) && ai && ai->ai_addr && ( ai->ai_family == AF_INET ) ) {
        const struct sockaddr_in *sin = (const struct sockaddr_in*) ai->ai_addr;
        res->ok = 1;
        res->ip = ntohl ( sin->sin_addr.s_addr );
    } else {
        res->ok = 0;
#ifdef EAI_NODATA
        res->fail = ( ( rc == EAI_NONAME ) || ( rc == EAI_NODATA ) ) ? UNICARD_NET_FAIL_NXDOMAIN : UNICARD_NET_FAIL_TIMEOUT;
#else
        res->fail = ( rc == EAI_NONAME ) ? UNICARD_NET_FAIL_NXDOMAIN : UNICARD_NET_FAIL_TIMEOUT;
#endif
        /* jméno bez adresy IPv4 (jen IPv6) = karta by ho nepřeložila */
        if ( rc == 0 ) res->fail = UNICARD_NET_FAIL_NXDOMAIN;
    };
    if ( ai ) freeaddrinfo ( ai );

    g_async_queue_push ( s_res_queue, res );
    g_free ( job->name );
    g_free ( job );
    (void) g_atomic_int_dec_and_test ( &s_resolve_jobs );
    (void) g_atomic_int_dec_and_test ( &s_resolve_threads );
    return NULL;
}


/* ====================================================================== */
/* Veřejné API                                                             */
/* ====================================================================== */

int unicard_net_host_parse_ipv4 ( const char *text, uint32_t *ip ) {
    return unicard_net_policy_parse_ipv4 ( text, ip );
}


/** @brief Načte testovací tabulku jmen z proměnné prostředí (`jméno=a.b.c.d[,...]`). */
static void unet_hosts_from_env ( void ) {
    const char *spec = g_getenv ( UNICARD_NET_HOST_ENV_HOSTS );
    if ( !spec || !spec[0] ) return;
    gchar **items = g_strsplit ( spec, ",", -1 );
    for ( int i = 0; items[i]; i++ ) {
        gchar *item = g_strstrip ( items[i] );
        if ( !item[0] ) continue;
        gchar *eq = strchr ( item, '=' );
        uint32_t ip = 0;
        if ( !eq || !unicard_net_host_parse_ipv4 ( g_strstrip ( eq + 1 ), &ip ) ) {
            g_warning ( "Unicard network: invalid entry '%s' in %s (expected name=a.b.c.d)", item, UNICARD_NET_HOST_ENV_HOSTS );
            continue;
        };
        *eq = '\0';
        if ( unicard_net_host_hosts_add ( g_strstrip ( item ), ip ) != 0 ) {
            g_warning ( "Unicard network: invalid name in %s", UNICARD_NET_HOST_ENV_HOSTS );
        };
    };
    g_strfreev ( items );
}


void unicard_net_host_init ( void ) {
    if ( s_conns ) unicard_net_host_exit ( );

#ifdef _WIN32
    if ( !s_wsa_ready ) {
        WSADATA wsa;
        if ( WSAStartup ( MAKEWORD ( 2, 2 ), &wsa ) == 0 ) {
            s_wsa_ready = 1;
        } else {
            g_warning ( "Unicard network: WSAStartup failed, network of the card is not available" );
        };
    };
#endif

    if ( !s_res_queue ) s_res_queue = g_async_queue_new ( );
    s_conns = g_ptr_array_new ( );
    s_resolves = g_array_new ( FALSE, FALSE, sizeof ( uint32_t ) );
    s_facts = g_array_new ( FALSE, FALSE, sizeof ( st_UNET_QFACT ) );
    g_array_set_clear_func ( s_facts, unet_qfact_clear );
    s_hosts = g_hash_table_new_full ( g_str_hash, g_str_equal, g_free, NULL );
    s_batch = NULL;
    s_batch_pos = 0;
    s_sink = NULL;
    s_sink_ctx = NULL;
    s_cable = 0;
    s_link = 0;
    s_play = 0;
    unicard_net_policy_cfg_default ( &s_policy );
    s_policy_recheck = 0;
    /* buckety jednou za proces: nové zapnutí vrstvy rozpočet neobnoví */
    if ( !s_rate_ready ) {
        unicard_net_bucket_init ( &s_rate_tcp, UNICARD_NET_HOST_RATE_TCP_PER_MIN, UNICARD_NET_HOST_RATE_TCP_BURST );
        unicard_net_bucket_init ( &s_rate_dns, UNICARD_NET_HOST_RATE_DNS_PER_MIN, UNICARD_NET_HOST_RATE_DNS_BURST );
        s_rate_ready = 1;
    };
    const char *rate = g_getenv ( UNICARD_NET_HOST_ENV_RATE );
    s_rate_on = !( rate && !g_ascii_strcasecmp ( rate, "off" ) );

    const char *mode = g_getenv ( UNICARD_NET_HOST_ENV_MODE );
    s_offline = 0;
    if ( mode && mode[0] ) {
        if ( !g_ascii_strcasecmp ( mode, "offline" ) ) {
            s_offline = 1;
        } else if ( g_ascii_strcasecmp ( mode, "online" ) != 0 ) {
            s_offline = 1;
            g_warning ( "Unicard network: unknown %s='%s' (expected offline or online), using offline", UNICARD_NET_HOST_ENV_MODE, mode );
        };
    };
    unet_hosts_from_env ( );
    unet_update_hook ( );
}


void unicard_net_host_exit ( void ) {
    if ( !s_conns ) return;
    unet_block_summary ( );
    unet_park_discard ( );
    unet_forget_all ( );
    g_ptr_array_free ( s_conns, TRUE );
    s_conns = NULL;
    g_array_free ( s_resolves, TRUE );
    s_resolves = NULL;
    g_array_free ( s_facts, TRUE );
    s_facts = NULL;
    g_hash_table_destroy ( s_hosts );
    s_hosts = NULL;
    s_sink = NULL;
    s_sink_ctx = NULL;
    s_play = 0;
    /* výsledky v s_res_queue patří zapomenutým dotazům */
    st_UNET_RESOLVE_RESULT *r;
    while ( ( r = (st_UNET_RESOLVE_RESULT*) g_async_queue_try_pop ( s_res_queue ) ) != NULL ) g_free ( r );
    g_unicard_net_host_frame_hook = 0;
}


void unicard_net_host_set_sink ( unicard_net_host_sink_fn fn, void *ctx ) {
    if ( !s_conns ) return;
    unet_forget_all ( );
    s_sink = fn;
    s_sink_ctx = ctx;
    /* nový modul začíná se skutečným kabelem; při přehrávání určuje linku záznam */
    if ( !s_play ) s_link = s_cable;
}


void unicard_net_host_set_cable ( int cable ) {
    cable = cable ? 1 : 0;
    if ( cable == s_cable ) return;
    s_cable = cable;
    /* při přehrávání vidí modul linku ze záznamu; rozdíl dorovná konec přehrávání */
    if ( s_play ) return;
    if ( s_conns && s_sink ) {
        unet_queue_fact ( UNICARD_NET_FACT_LINK, 0, (uint32_t) cable, NULL, 0 );
    } else {
        s_link = cable;
    };
}


int unicard_net_host_get_cable ( void ) {
    return s_cable;
}


/**
 * @brief Ukončí živá spojení, která účinným pravidlům neprojdou, a zneplatní čekající překlady.
 *
 * Spojení: čekající fakty zahodit, soket zavřít RST bez odeslání dat
 * (unet_conn_kill(), ne tcp_close), zařadit TCP_FAILED s UNICARD_NET_FAIL_RESET
 * a ohlásit zákaz (`policy`). Mrtvá a virtuální spojení (bez soketu) beze
 * změny. Dotazy: všechny čekající padají DNS_FAIL s UNICARD_NET_FAIL_BLOCKED.
 * @pre Emu vlákno, živý stav (`s_play` 0).
 */
static void unet_policy_recheck ( void ) {
    s_policy_recheck = 0;
    for ( guint i = 0; i < s_conns->len; i++ ) {
        st_UNET_CONN *c = (st_UNET_CONN*) g_ptr_array_index ( s_conns, i );
        if ( c->dead || ( c->sock == UNET_INVALID_SOCK ) ) continue;
        en_UNICARD_NET_POLICY pol = unet_policy_target ( c->ip, c->port );
        if ( pol == UNICARD_NET_POLICY_OK ) continue;
        unet_drop_facts ( c->id, 1 );
        unet_conn_kill ( c );
        if ( s_sink ) unet_queue_fact ( UNICARD_NET_FACT_TCP_FAILED, c->id, UNICARD_NET_FAIL_RESET, NULL, 0 );
        unet_note_blocked ( "policy", c->ip, c->port, pol, NULL );
    };
    while ( s_resolves->len ) {
        uint32_t id = g_array_index ( s_resolves, uint32_t, 0 );
        g_array_remove_index ( s_resolves, 0 );
        unet_drop_facts ( id, 0 );
        if ( s_sink ) unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_BLOCKED, NULL, 0 );
    };
    unet_update_hook ( );
}


void unicard_net_host_set_policy ( const st_UNICARD_NET_POLICY_CFG *cfg ) {
    if ( !cfg ) return;
    if ( memcmp ( cfg, &s_policy, sizeof ( s_policy ) ) == 0 ) return;
    unet_block_summary ( );
    s_policy = *cfg;
    g_message ( "Unicard network: profile %s, %u allow and %u deny rules", unicard_net_profile_name ( s_policy.profile ),
                s_policy.allow.count, s_policy.deny.count );
    if ( !s_conns ) return;
    if ( s_play ) {
        /* přehrávání nebo minulost kroku zpět: živý stav je odložený */
        if ( s_park.active ) s_policy_recheck = 1;
        return;
    };
    unet_policy_recheck ( );
}


void unicard_net_host_get_policy ( st_UNICARD_NET_POLICY_CFG *out ) {
    *out = s_policy;
}


void unicard_net_host_set_rate_limit ( int on ) {
    s_rate_on = on ? 1 : 0;
}


void unicard_net_host_get_last_blocked ( st_UNICARD_NET_BLOCKED *out ) {
    g_mutex_lock ( &s_block.lock );
    *out = s_block.last;
    g_mutex_unlock ( &s_block.lock );
}


void unicard_net_host_set_blocked_port ( int port ) {
    g_atomic_int_set ( &s_blocked_port, ( port > 0 && port < 65536 ) ? port : 0 );
}


int unicard_net_host_is_offline ( void ) {
    return s_offline;
}


void unicard_net_host_set_offline ( int offline ) {
    s_offline = offline ? 1 : 0;
}


int unicard_net_host_hosts_add ( const char *name, uint32_t ip ) {
    if ( !s_hosts || !name || !name[0] || strlen ( name ) > UNICARD_NET_HOST_MAX_NAME ) return -1;
    g_hash_table_replace ( s_hosts, g_ascii_strdown ( name, -1 ), GUINT_TO_POINTER ( ip ) );
    return 0;
}


void unicard_net_host_hosts_clear ( void ) {
    if ( s_hosts ) g_hash_table_remove_all ( s_hosts );
}


en_UNICARD_NET_POLICY unicard_net_host_check_target ( uint32_t ip, uint16_t port ) {
    if ( !s_cable ) return UNICARD_NET_POLICY_NO_CABLE;
    return unet_policy_target ( ip, port );
}


uint32_t unicard_net_host_tcp_open ( uint32_t ip, uint16_t port ) {
    uint32_t id = unet_next_id ( &s_last_conn_id );
    if ( !s_conns ) return id;
    if ( s_park.active ) replay_hist_net_note_call ( );

    if ( !s_sink ) {
        return id;
    };
    if ( s_play ) {
        /* přehrávání: virtuální spojení, fakty přijdou ze záznamu */
        unet_conn_add_nosock ( id, 0 );
        return id;
    };
    en_UNICARD_NET_POLICY pol = unicard_net_host_check_target ( ip, port );
    if ( pol == UNICARD_NET_POLICY_NO_CABLE ) {
        unet_conn_add_failed ( id, UNICARD_NET_FAIL_BLOCKED );
        return id;
    };
    if ( pol != UNICARD_NET_POLICY_OK ) {
        unet_note_blocked ( "tcp", ip, port, pol, NULL );
        unet_conn_add_failed ( id, UNICARD_NET_FAIL_BLOCKED );
        return id;
    };
    if ( unet_live_sock_count ( ) >= UNICARD_NET_HOST_MAX_CONNS ) {
        unet_conn_add_failed ( id, UNICARD_NET_FAIL_BLOCKED );
        return id;
    };
    if ( !unet_rate_take ( &s_rate_tcp ) ) {
        unet_note_blocked ( "tcp", ip, port, UNICARD_NET_POLICY_RATE, NULL );
        unet_conn_add_failed ( id, UNICARD_NET_FAIL_BLOCKED );
        return id;
    };
#ifdef _WIN32
    if ( !s_wsa_ready ) {
        unet_conn_add_failed ( id, UNICARD_NET_FAIL_RESET );
        return id;
    };
#endif

    unet_sock_t s = socket ( AF_INET, SOCK_STREAM, IPPROTO_TCP );
    if ( s == UNET_INVALID_SOCK ) {
        unet_conn_add_failed ( id, UNICARD_NET_FAIL_RESET );
        return id;
    };
#ifndef _WIN32
    /* select() v unet_select_one() pojme jen deskriptory pod FD_SETSIZE */
    if ( s >= FD_SETSIZE ) {
        unet_closesocket ( s );
        unet_conn_add_failed ( id, UNICARD_NET_FAIL_RESET );
        return id;
    };
#endif
#ifdef SO_NOSIGPIPE
    {
        int one = 1;
        setsockopt ( s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof ( one ) );
    }
#endif
    if ( unet_set_nonblocking ( s ) != 0 ) {
        unet_closesocket ( s );
        unet_conn_add_failed ( id, UNICARD_NET_FAIL_RESET );
        return id;
    };

    struct sockaddr_in sa;
    memset ( &sa, 0, sizeof ( sa ) );
    sa.sin_family = AF_INET;
    sa.sin_port = htons ( port );
    sa.sin_addr.s_addr = htonl ( ip );

    st_UNET_CONN *c = g_new0 ( st_UNET_CONN, 1 );
    c->id = id;
    c->sock = s;
    c->state = UNET_CONN_CONNECTING;
    c->tx = g_byte_array_new ( );
    c->window = 0;
    c->ip = ip;
    c->port = port;

    if ( connect ( s, (const struct sockaddr*) &sa, sizeof ( sa ) ) != 0 ) {
        int err = unet_errno ( );
        if ( !unet_err_would_block ( err ) ) {
            unet_conn_free ( c, 1 );
            unet_conn_add_failed ( id, unet_err_to_fail ( err ) );
            return id;
        };
    };
    /* i hned navázané spojení (loopback) potvrdí až výběr v B_f */
    g_ptr_array_add ( s_conns, c );
    unet_update_hook ( );
    return id;
}


int unicard_net_host_tcp_send ( uint32_t id, const uint8_t *data, uint32_t len ) {
    int idx = unet_conn_find ( id );
    if ( idx < 0 ) return -1;
    st_UNET_CONN *c = (st_UNET_CONN*) g_ptr_array_index ( s_conns, idx );
    if ( len == 0 ) return 0;
    if ( s_park.active ) replay_hist_net_note_call ( );
    /* mrtvé a virtuální spojení: bajty propadnou, výsledek je týž jako živě */
    if ( c->sock == UNET_INVALID_SOCK ) return 0;
    if ( ( (uint64_t) c->tx->len + len ) > UNICARD_NET_HOST_MAX_PENDING_TX ) {
        /* pojistka: modul drží nepotvrzená data nejvýš ve velikosti bufferu karty */
        unet_conn_kill ( c );
        unet_queue_fact ( UNICARD_NET_FACT_TCP_FAILED, id, UNICARD_NET_FAIL_RESET, NULL, 0 );
        return 0;
    };
    g_byte_array_append ( c->tx, data, len );
    return 0;
}


void unicard_net_host_tcp_window ( uint32_t id, uint32_t n ) {
    int idx = unet_conn_find ( id );
    if ( idx < 0 ) return;
    if ( s_park.active ) replay_hist_net_note_call ( );
    ( (st_UNET_CONN*) g_ptr_array_index ( s_conns, idx ) )->window = n;
}


void unicard_net_host_tcp_close ( uint32_t id ) {
    if ( !s_conns ) return;
    unet_drop_facts ( id, 1 );
    int idx = unet_conn_find ( id );
    if ( idx < 0 ) return;
    if ( s_park.active ) replay_hist_net_note_call ( );
    st_UNET_CONN *c = (st_UNET_CONN*) g_ptr_array_index ( s_conns, idx );
    int err = 0;
    /* s kabelem zbytek dat ještě odejde; co se do soketu nevejde, propadne */
    if ( s_cable && ( c->sock != UNET_INVALID_SOCK ) && ( c->state != UNET_CONN_CONNECTING ) ) (void) unet_conn_flush ( c, &err, NULL );
    unet_conn_remove ( (guint) idx, ( c->state == UNET_CONN_CONNECTING ) ? 1 : 0 );
}


void unicard_net_host_tcp_abort ( uint32_t id ) {
    if ( !s_conns ) return;
    unet_drop_facts ( id, 1 );
    int idx = unet_conn_find ( id );
    if ( idx < 0 ) return;
    if ( s_park.active ) replay_hist_net_note_call ( );
    unet_conn_remove ( (guint) idx, 1 );
}


uint32_t unicard_net_host_resolve ( const char *name ) {
    uint32_t id = unet_next_id ( &s_last_query_id );
    if ( !s_conns ) return id;
    if ( s_park.active ) replay_hist_net_note_call ( );
    if ( !s_sink ) return id;
    if ( s_play ) {
        /* přehrávání: výsledek přijde ze záznamu */
        unet_resolve_add ( id );
        return id;
    };

    if ( !s_cable ) {
        unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_BLOCKED, NULL, 0 );
        return id;
    };
    if ( !name || !name[0] || strlen ( name ) > UNICARD_NET_HOST_MAX_NAME ) {
        unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_NXDOMAIN, NULL, 0 );
        return id;
    };

    uint32_t ip = 0;
    if ( unicard_net_host_parse_ipv4 ( name, &ip ) ) {
        unet_queue_fact ( UNICARD_NET_FACT_DNS_OK, id, ip, NULL, 0 );
        return id;
    };
    gchar *low = g_ascii_strdown ( name, -1 );
    gpointer val = NULL;
    gboolean known = g_hash_table_lookup_extended ( s_hosts, low, NULL, &val );
    g_free ( low );
    if ( known ) {
        unet_queue_fact ( UNICARD_NET_FACT_DNS_OK, id, GPOINTER_TO_UINT ( val ), NULL, 0 );
        return id;
    };
    en_UNICARD_NET_POLICY pol = unicard_net_policy_check_dns ( &s_policy, name, s_offline );
    if ( pol == UNICARD_NET_POLICY_OFFLINE ) {
        /* offline: jméno mimo tabulku neexistuje (bez hlášení, běžný stav testů) */
        unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_NXDOMAIN, NULL, 0 );
        return id;
    };
    if ( pol != UNICARD_NET_POLICY_OK ) {
        unet_note_blocked ( "dns", 0, 0, pol, name );
        unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id,
                          ( pol == UNICARD_NET_POLICY_DNS_NAME ) ? UNICARD_NET_FAIL_NXDOMAIN : UNICARD_NET_FAIL_BLOCKED, NULL, 0 );
        return id;
    };
    if ( ( s_resolves->len >= UNICARD_NET_HOST_MAX_RESOLVES )
         || ( g_atomic_int_get ( &s_resolve_threads ) >= UNICARD_NET_HOST_MAX_RESOLVE_THREADS ) ) {
        unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_TIMEOUT, NULL, 0 );
        return id;
    };
#ifdef _WIN32
    if ( !s_wsa_ready ) {
        unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_TIMEOUT, NULL, 0 );
        return id;
    };
#endif

    /* limit četnosti před alokací úlohy: odmítnutý pokus nic nedrží */
    if ( !unet_rate_take ( &s_rate_dns ) ) {
        unet_note_blocked ( "dns", 0, 0, UNICARD_NET_POLICY_RATE, name );
        unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_BLOCKED, NULL, 0 );
        return id;
    };
    st_UNET_RESOLVE_JOB *job = g_new0 ( st_UNET_RESOLVE_JOB, 1 );
    job->id = id;
    job->gen = s_res_gen;
    job->name = g_strdup ( name );
    g_atomic_int_inc ( &s_resolve_jobs );
    g_atomic_int_inc ( &s_resolve_threads );
    GThread *t = g_thread_try_new ( "unicard-dns", unet_resolve_thread, job, NULL );
    if ( !t ) {
        (void) g_atomic_int_dec_and_test ( &s_resolve_threads );
        (void) g_atomic_int_dec_and_test ( &s_resolve_jobs );
        g_free ( job->name );
        g_free ( job );
        unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_TIMEOUT, NULL, 0 );
        return id;
    };
    g_thread_unref ( t );
    unet_resolve_add ( id );
    return id;
}


void unicard_net_host_resolve_cancel ( uint32_t id ) {
    if ( !s_conns ) return;
    unet_drop_facts ( id, 0 );
    (void) unet_resolve_remove ( id );
}


/**
 * @brief Výpadek nad všemi spojeními a dotazy, jak je vidí modul.
 *
 * Spojení, které ještě není mrtvé: čekající fakty zahodit (i ve zbytku
 * doručované dávky), soket zavřít (RST), zařadit TCP_FAILED (reset).
 * Čekající dotaz: DNS_FAIL (timeout). Mrtvá spojení už svůj TCP_FAILED
 * mají a zůstanou beze změny.
 */
static void unet_outage_all ( void ) {
    for ( guint i = 0; i < s_conns->len; i++ ) {
        st_UNET_CONN *c = (st_UNET_CONN*) g_ptr_array_index ( s_conns, i );
        if ( c->dead ) continue;
        unet_drop_facts ( c->id, 1 );
        unet_conn_kill ( c );
        if ( s_sink ) unet_queue_fact ( UNICARD_NET_FACT_TCP_FAILED, c->id, UNICARD_NET_FAIL_RESET, NULL, 0 );
    };
    while ( s_resolves->len ) {
        uint32_t id = g_array_index ( s_resolves, uint32_t, 0 );
        g_array_remove_index ( s_resolves, 0 );
        unet_drop_facts ( id, 0 );
        if ( s_sink ) unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_TIMEOUT, NULL, 0 );
    };
    unet_update_hook ( );
}


void unicard_net_host_outage ( void ) {
    if ( !s_conns || s_play ) return;
    unet_outage_all ( );
}


/** @brief B_f: vyzvedne výsledky vláken překladu k čekajícím dotazům. */
static void unet_collect_resolves ( void ) {
    st_UNET_RESOLVE_RESULT *r;
    while ( ( r = (st_UNET_RESOLVE_RESULT*) g_async_queue_try_pop ( s_res_queue ) ) != NULL ) {
        if ( ( r->gen == s_res_gen ) && unet_resolve_remove ( r->id ) && s_sink ) {
            if ( r->ok ) {
                unet_queue_fact ( UNICARD_NET_FACT_DNS_OK, r->id, r->ip, NULL, 0 );
            } else {
                unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, r->id, r->fail, NULL, 0 );
            };
        };
        g_free ( r );
    };
}


/**
 * @brief B_f: obslouží jedno spojení (navázání, odeslání, příjem do okna).
 * @param c Spojení (s kabelem zapojeným).
 * @return 1 = spojení skončilo (fakt TCP_FAILED zařazen), volající ho označí jako mrtvé (unet_conn_kill()).
 */
static int unet_poll_conn ( st_UNET_CONN *c ) {
    int rd = 0, wr = 0, ex = 0;

    if ( c->state == UNET_CONN_CONNECTING ) {
        if ( unet_select_one ( c->sock, 1, &rd, &wr, &ex ) != 0 ) return 0;
        if ( !wr && !ex ) return 0;
        int err = unet_sock_error ( c->sock );
        if ( ( err == 0 ) && wr ) {
            c->state = UNET_CONN_OPEN;
            unet_queue_fact ( UNICARD_NET_FACT_TCP_CONNECTED, c->id, 0, NULL, 0 );
            /* data a příjem až od příštího B_f: modul se o spojení dozví teprve teď */
            return 0;
        };
        unet_queue_fact ( UNICARD_NET_FACT_TCP_FAILED, c->id, unet_err_to_fail ( err ? err : -1 ), NULL, 0 );
        return 1;
    };

    int err = 0;
    uint32_t sent = 0;
    int frc = unet_conn_flush ( c, &err, &sent );
    /* převzaté bajty = obdoba potvrzení (modul podle něj uvolní místo pro odesílání) */
    if ( sent ) unet_queue_fact ( UNICARD_NET_FACT_TCP_SENT, c->id, sent, NULL, 0 );
    if ( frc != 0 ) {
        unet_queue_fact ( UNICARD_NET_FACT_TCP_FAILED, c->id, UNICARD_NET_FAIL_RESET, NULL, 0 );
        return 1;
    };
    if ( ( c->state != UNET_CONN_OPEN ) || ( c->window == 0 ) ) return 0;

    uint32_t want = c->window;
    if ( want > UNICARD_NET_HOST_MAX_RX_PER_FRAME ) want = UNICARD_NET_HOST_MAX_RX_PER_FRAME;
    uint8_t *buf = (uint8_t*) g_malloc ( want );
    uint32_t got = 0;
    int peer_closed = 0;
    int failed = 0;
    while ( got < want ) {
        int n = (int) recv ( c->sock, (char*) buf + got, (int) ( want - got ), 0 );
        if ( n > 0 ) {
            got += (uint32_t) n;
            continue;
        };
        if ( n == 0 ) {
            peer_closed = 1;
            break;
        };
        int e = unet_errno ( );
        if ( !unet_err_would_block ( e ) ) failed = 1;
        break;
    };
    if ( got ) {
        c->window -= got;
        unet_queue_fact ( UNICARD_NET_FACT_TCP_DATA, c->id, 0, buf, got );
    } else {
        g_free ( buf );
    };
    if ( failed ) {
        unet_queue_fact ( UNICARD_NET_FACT_TCP_FAILED, c->id, UNICARD_NET_FAIL_RESET, NULL, 0 );
        return 1;
    };
    if ( peer_closed ) {
        c->state = UNET_CONN_PEER_CLOSED;
        unet_queue_fact ( UNICARD_NET_FACT_TCP_PEER_CLOSED, c->id, 0, NULL, 0 );
    };
    return 0;
}


/** @brief Projeví doručovaný fakt ve stavu vrstvy (linka, konec spojení, konec dotazu). @param q Fakt. */
static void unet_fact_apply ( const st_UNET_QFACT *q ) {
    switch ( q->kind ) {
        case UNICARD_NET_FACT_LINK:
            s_link = q->value ? 1 : 0;
            break;
        case UNICARD_NET_FACT_TCP_FAILED:
        {
            int idx = unet_conn_find ( q->id );
            if ( idx >= 0 ) unet_conn_remove ( (guint) idx, 1 );
            break;
        };
        case UNICARD_NET_FACT_DNS_OK:
        case UNICARD_NET_FACT_DNS_FAIL:
            (void) unet_resolve_remove ( q->id );
            break;
        default:
            break;
    };
}


/**
 * @brief Doručí frontu faktů modulu (jedna dávka).
 *
 * Živě se každý fakt před doručením zapíše do záznamu vstupů
 * (replay_unicard_net_log(); mimo záznam nic nedělá). Když záznam data
 * odmítne (strop dat sítě), fakt se nedoručí a nastane výpadek
 * (unet_outage_all()): modul uvidí pád všech spojení v dalším B_f.
 * Při přehrávání se fakty ze záznamu jen doručí.
 *
 * Fakty zařazené během doručování patří až dalšímu doručení.
 */
static void unet_deliver_queue ( void ) {
    if ( !s_facts->len ) {
        unet_update_hook ( );
        return;
    };

    GArray *batch = s_facts;
    s_facts = g_array_new ( FALSE, FALSE, sizeof ( st_UNET_QFACT ) );
    g_array_set_clear_func ( s_facts, unet_qfact_clear );
    s_batch = batch;
    for ( s_batch_pos = 0; s_batch_pos < batch->len; s_batch_pos++ ) {
        st_UNET_QFACT *q = &g_array_index ( batch, st_UNET_QFACT, s_batch_pos );
        if ( q->dropped || !s_sink ) continue;
        if ( !s_play && !replay_unicard_net_log ( (int) q->kind, q->id, q->value, q->data, q->len ) ) {
            unet_outage_all ( );
            continue;
        };
        unet_fact_apply ( q );
        st_UNICARD_NET_FACT f;
        f.kind = q->kind;
        f.id = q->id;
        f.value = q->value;
        f.data = q->data;
        f.len = q->len;
        s_sink ( &f, s_sink_ctx );
        /* příjemce smí zavolat unicard_net_host_exit() / set_sink(): dávka zůstává platná */
        if ( !s_conns ) break;
    };
    s_batch = NULL;
    s_batch_pos = 0;
    g_array_free ( batch, TRUE );

    if ( s_conns ) unet_update_hook ( );
}


void unicard_net_host_on_frame_boundary ( void ) {
    if ( !s_conns ) return;

    /* Krok zpět v minulosti: s odloženým živým stavem vrstva přehrává fakty
     * z osy (s_play). Živě v poloze past (za koncem osy, odložený stav už
     * vrácený) sokety a fakty počkají na přepnutí osy do přítomnosti, které
     * proběhne v bodě B_f záznamu vstupů těsně před tímto. */
    if ( !s_play && replay_hist_in_past ( ) ) return;

    if ( !s_play ) {
        unet_collect_resolves ( );

        /* s vytaženým kabelem spojení stojí (nic se neposílá ani nečte) */
        if ( s_cable ) {
            for ( guint i = 0; i < s_conns->len; i++ ) {
                st_UNET_CONN *c = (st_UNET_CONN*) g_ptr_array_index ( s_conns, i );
                if ( c->sock == UNET_INVALID_SOCK ) continue;
                if ( unet_poll_conn ( c ) ) unet_conn_kill ( c );
            };
        };
    };

    unet_deliver_queue ( );
}


int unicard_net_host_get_conn_count ( void ) {
    return unet_live_sock_count ( );
}


int unicard_net_host_get_resolve_count ( void ) {
    return s_resolves ? (int) s_resolves->len : 0;
}


int unicard_net_host_get_resolve_jobs ( void ) {
    return g_atomic_int_get ( &s_resolve_jobs );
}


int unicard_net_host_get_link ( void ) {
    return s_link;
}


int unicard_net_host_is_playing ( void ) {
    return s_play;
}


int unicard_net_host_tcp_known ( uint32_t id ) {
    return ( unet_conn_find ( id ) >= 0 ) ? 1 : 0;
}


int unicard_net_host_resolve_pending ( uint32_t id ) {
    if ( !s_resolves || id == 0 ) return 0;
    for ( guint i = 0; i < s_resolves->len; i++ ) {
        if ( g_array_index ( s_resolves, uint32_t, i ) == id ) return 1;
    };
    /* výsledek známý hned (tabulka jmen, offline) čeká ve frontě na B_f */
    GArray *q[2] = { s_facts, s_batch };
    for ( int k = 0; k < 2; k++ ) {
        if ( !q[k] ) continue;
        for ( guint i = ( q[k] == s_batch ) ? s_batch_pos + 1 : 0; i < q[k]->len; i++ ) {
            const st_UNET_QFACT *f = &g_array_index ( q[k], st_UNET_QFACT, i );
            if ( !f->dropped && ( f->id == id ) && unet_fact_is_dns ( f->kind ) ) return 1;
        };
    };
    return 0;
}


/* ====================================================================== */
/* Stav vrstvy pro záznam vstupů (manifest, checkpointy)                   */
/* ====================================================================== */

/** @brief Značka prvního bajtu blobu stavu. */
#define UNET_STATE_MAGIC 0x55u
/** @brief Verze formátu blobu stavu. */
#define UNET_STATE_VERSION 1u
/** @brief Nejvyšší délka dat jednoho faktu v blobu (ochrana při čtení). */
#define UNET_STATE_MAX_FACT_LEN ( 64u * 1024u * 1024u )

/** @brief Připojí uint32_t v pořadí little-endian. @param b Buffer. @param v Hodnota. */
static void unet_put_u32 ( GByteArray *b, uint32_t v ) {
    uint8_t x[4];
    x[0] = (uint8_t) v;
    x[1] = (uint8_t) ( v >> 8 );
    x[2] = (uint8_t) ( v >> 16 );
    x[3] = (uint8_t) ( v >> 24 );
    g_byte_array_append ( b, x, 4 );
}


/** @brief Čtecí kurzor blobu stavu (`ok` 0 = blob skončil dřív nebo je vadný). */
typedef struct st_UNET_RD {
    const uint8_t *p;   /**< Další nepřečtený bajt. */
    size_t left;        /**< Zbývající bajty. */
    int ok;             /**< 1 = zatím bez chyby. */
} st_UNET_RD;


/** @brief Přečte uint32_t little-endian. @param r Kurzor. @return Hodnota (0 při chybě, r->ok 0). */
static uint32_t unet_get_u32 ( st_UNET_RD *r ) {
    if ( !r->ok || r->left < 4 ) {
        r->ok = 0;
        return 0;
    };
    uint32_t v = (uint32_t) r->p[0] | ( (uint32_t) r->p[1] << 8 ) | ( (uint32_t) r->p[2] << 16 ) | ( (uint32_t) r->p[3] << 24 );
    r->p += 4;
    r->left -= 4;
    return v;
}


uint8_t* unicard_net_host_state_save ( int *link, size_t *len ) {
    GByteArray *b = g_byte_array_new ( );
    uint8_t head[2] = { UNET_STATE_MAGIC, UNET_STATE_VERSION };
    g_byte_array_append ( b, head, 2 );
    unet_put_u32 ( b, s_last_conn_id );
    unet_put_u32 ( b, s_last_query_id );
    unet_put_u32 ( b, s_conns ? s_conns->len : 0 );
    for ( guint i = 0; s_conns && i < s_conns->len; i++ ) {
        unet_put_u32 ( b, ( (st_UNET_CONN*) g_ptr_array_index ( s_conns, i ) )->id );
    };
    unet_put_u32 ( b, s_resolves ? s_resolves->len : 0 );
    for ( guint i = 0; s_resolves && i < s_resolves->len; i++ ) {
        unet_put_u32 ( b, g_array_index ( s_resolves, uint32_t, i ) );
    };
    /* Fronta jen při přehrávání (fakty ze záznamu před doručením); živé
     * fakty se zapíšou do záznamu až doručením. */
    guint nf = 0;
    if ( s_play && s_facts ) {
        for ( guint i = 0; i < s_facts->len; i++ ) {
            if ( !g_array_index ( s_facts, st_UNET_QFACT, i ).dropped ) nf++;
        };
    };
    unet_put_u32 ( b, nf );
    for ( guint i = 0; nf && i < s_facts->len; i++ ) {
        const st_UNET_QFACT *q = &g_array_index ( s_facts, st_UNET_QFACT, i );
        if ( q->dropped ) continue;
        unet_put_u32 ( b, (uint32_t) q->kind );
        unet_put_u32 ( b, q->id );
        unet_put_u32 ( b, q->value );
        unet_put_u32 ( b, q->len );
        if ( q->len ) g_byte_array_append ( b, q->data, q->len );
    };
    if ( link ) *link = s_link;
    if ( len ) *len = b->len;
    return g_byte_array_free ( b, FALSE );
}


/**
 * @brief Ověří blob stavu bez změny vrstvy.
 * @param blob Blob (unicard_net_host_state_save()), NULL = prázdný stav.
 * @param len Délka.
 * @return 1 = platný, 0 = vadný.
 */
static int unet_state_check ( const uint8_t *blob, size_t len ) {
    if ( !blob || !len ) return 1;
    if ( len < 2 || blob[0] != UNET_STATE_MAGIC || blob[1] != UNET_STATE_VERSION ) return 0;
    st_UNET_RD r = { blob + 2, len - 2, 1 };
    (void) unet_get_u32 ( &r );
    (void) unet_get_u32 ( &r );
    uint32_t n = unet_get_u32 ( &r );
    if ( !r.ok || (uint64_t) n * 4 > r.left ) return 0;
    for ( uint32_t i = 0; i < n; i++ ) if ( unet_get_u32 ( &r ) == 0 ) return 0;
    n = unet_get_u32 ( &r );
    if ( !r.ok || (uint64_t) n * 4 > r.left ) return 0;
    for ( uint32_t i = 0; i < n; i++ ) if ( unet_get_u32 ( &r ) == 0 ) return 0;
    n = unet_get_u32 ( &r );
    if ( !r.ok || (uint64_t) n * 16 > r.left ) return 0;
    for ( uint32_t i = 0; i < n; i++ ) {
        uint32_t kind = unet_get_u32 ( &r );
        (void) unet_get_u32 ( &r );
        (void) unet_get_u32 ( &r );
        uint32_t flen = unet_get_u32 ( &r );
        if ( !r.ok || kind > UNICARD_NET_FACT_TCP_SENT ) return 0;
        if ( ( kind == UNICARD_NET_FACT_TCP_DATA ) != ( flen > 0 ) ) return 0;
        if ( flen > UNET_STATE_MAX_FACT_LEN || flen > r.left ) return 0;
        r.p += flen;
        r.left -= flen;
    };
    return r.ok && r.left == 0;
}


/**
 * @brief Nastaví stav vrstvy z ověřeného blobu (unet_state_check()).
 *
 * Při přehrávání (s_play) se spojení obnoví jako virtuální, dotazy jako
 * čekající a fakty jako fronta. Živě jde o pokračování z jiného stavu než
 * sokety hostitele: spojení vzniknou mrtvá s faktem TCP_FAILED (reset),
 * dotazy dostanou DNS_FAIL (timeout) a fronta z blobu se zahodí.
 *
 * @param blob Blob, NULL = prázdný stav (čísla od 0).
 * @param len Délka.
 * @pre unet_forget_all() proběhl (žádná spojení, dotazy ani fakty).
 */
static void unet_state_apply ( const uint8_t *blob, size_t len ) {
    s_last_conn_id = 0;
    s_last_query_id = 0;
    if ( !blob || !len ) return;
    st_UNET_RD r = { blob + 2, len - 2, 1 };
    s_last_conn_id = unet_get_u32 ( &r );
    s_last_query_id = unet_get_u32 ( &r );
    uint32_t n = unet_get_u32 ( &r );
    for ( uint32_t i = 0; i < n; i++ ) {
        uint32_t id = unet_get_u32 ( &r );
        if ( !s_sink ) continue;
        if ( s_play ) {
            unet_conn_add_nosock ( id, 0 );
        } else {
            unet_conn_add_failed ( id, UNICARD_NET_FAIL_RESET );
        };
    };
    n = unet_get_u32 ( &r );
    for ( uint32_t i = 0; i < n; i++ ) {
        uint32_t id = unet_get_u32 ( &r );
        if ( !s_sink ) continue;
        if ( s_play ) {
            unet_resolve_add ( id );
        } else {
            unet_queue_fact ( UNICARD_NET_FACT_DNS_FAIL, id, UNICARD_NET_FAIL_TIMEOUT, NULL, 0 );
        };
    };
    n = unet_get_u32 ( &r );
    for ( uint32_t i = 0; i < n; i++ ) {
        uint32_t kind = unet_get_u32 ( &r );
        uint32_t id = unet_get_u32 ( &r );
        uint32_t value = unet_get_u32 ( &r );
        uint32_t flen = unet_get_u32 ( &r );
        const uint8_t *data = r.p;
        r.p += flen;
        r.left -= flen;
        if ( !s_play || !s_sink ) continue;
        uint8_t *copy = NULL;
        if ( flen ) {
            copy = (uint8_t*) g_malloc ( flen );
            memcpy ( copy, data, flen );
        };
        unet_queue_fact ( (en_UNICARD_NET_FACT) kind, id, value, copy, flen );
    };
}


/**
 * @brief Živě: linka modulu jiná než kabel hostitele -> fakt LINK s kabelem.
 *
 * Bez příjemce faktů se linka srovná rovnou.
 */
static void unet_link_follow_cable ( void ) {
    if ( s_link == s_cable ) return;
    if ( s_sink ) {
        unet_queue_fact ( UNICARD_NET_FACT_LINK, 0, (uint32_t) s_cable, NULL, 0 );
    } else {
        s_link = s_cable;
    };
}


int unicard_net_host_state_restore ( int link, const uint8_t *blob, size_t len ) {
    if ( !s_conns ) return 0;
    int ok = unet_state_check ( blob, len );
    unet_forget_all ( );
    unet_state_apply ( ok ? blob : NULL, ok ? len : 0 );
    s_link = link ? 1 : 0;
    if ( !s_play ) unet_link_follow_cable ( );
    unet_update_hook ( );
    return ok ? 0 : -1;
}


int unicard_net_host_play_begin ( int link, const uint8_t *blob, size_t len ) {
    if ( !s_conns ) return 0;
    /* skutečné sokety a čekající fakty patří živému stavu před přehráním */
    unet_park_discard ( );
    unet_forget_all ( );
    s_play = 1;
    return unicard_net_host_state_restore ( link, blob, len );
}


void unicard_net_host_play_end ( void ) {
    if ( !s_play ) return;
    s_play = 0;
    if ( !s_conns ) return;
    /* fakty ze záznamu, které se už nedoručí; virtuální spojení a dotazy
     * padají jako při výpadku, linka dorovná skutečný kabel */
    g_array_set_size ( s_facts, 0 );
    unet_outage_all ( );
    unet_link_follow_cable ( );
    unet_update_hook ( );
}


int unicard_net_host_replay_push ( en_UNICARD_NET_FACT kind, uint32_t id, uint32_t value, const uint8_t *data, uint32_t len ) {
    if ( !s_conns || !s_play ) return -1;
    if ( (uint32_t) kind > UNICARD_NET_FACT_TCP_SENT ) return -1;
    if ( ( kind == UNICARD_NET_FACT_TCP_DATA ) != ( len > 0 ) || ( len && !data ) ) return -1;
    uint8_t *copy = NULL;
    if ( len ) {
        copy = (uint8_t*) g_malloc ( len );
        memcpy ( copy, data, len );
    };
    unet_queue_fact ( kind, id, value, copy, len );
    return 0;
}


void unicard_net_host_play_flush ( void ) {
    if ( !s_conns || !s_play ) return;
    unet_deliver_queue ( );
}


int unicard_net_host_hist_park ( void ) {
    if ( !s_conns || s_play || s_batch ) return 0;
    s_park.conns = s_conns;
    s_park.resolves = s_resolves;
    s_park.facts = s_facts;
    s_park.last_conn_id = s_last_conn_id;
    s_park.last_query_id = s_last_query_id;
    s_park.link = s_link;
    s_park.res_gen = s_res_gen;
    s_park.active = 1;
    s_conns = g_ptr_array_new ( );
    s_resolves = g_array_new ( FALSE, FALSE, sizeof ( uint32_t ) );
    s_facts = g_array_new ( FALSE, FALSE, sizeof ( st_UNET_QFACT ) );
    g_array_set_clear_func ( s_facts, unet_qfact_clear );
    s_play = 1;
    unet_update_hook ( );
    return 1;
}


int unicard_net_host_hist_parked ( void ) {
    return s_park.active;
}


void unicard_net_host_hist_unpark ( int keep ) {
    if ( !s_park.active ) return;
    if ( keep ) {
        /* virtuální stav minulosti odpovídá odloženému: dál skutečné sokety */
        unet_lists_free ( s_conns, s_resolves, s_facts );
        s_conns = s_park.conns;
        s_resolves = s_park.resolves;
        s_facts = s_park.facts;
        s_last_conn_id = s_park.last_conn_id;
        s_last_query_id = s_park.last_query_id;
        s_link = s_park.link;
        /* generace se od odložení jen zvyšovala; dotazy se za odložení
         * nezadávaly, výsledky vláken k odloženým dotazům tak zase platí */
        s_res_gen = s_park.res_gen;
        memset ( &s_park, 0, sizeof ( s_park ) );
        s_play = 0;
        /* pravidla změněná v minulosti platí i pro vrácená spojení */
        if ( s_policy_recheck ) unet_policy_recheck ( );
    } else {
        /* pokračování z jiného stavu: sokety budoucnosti zavřít, spojení
         * a dotazy minulosti padají jako při výpadku (jako konec přehrávání) */
        unet_park_discard ( );
        s_play = 0;
        s_policy_recheck = 0;
        g_array_set_size ( s_facts, 0 );
        unet_outage_all ( );
    };
    unet_link_follow_cable ( );
    unet_update_hook ( );
}
