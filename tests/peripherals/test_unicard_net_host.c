/**
 * @file test_unicard_net_host.c
 * @brief Vrstva sítě hostitele karty Unicard (unicard_net_host.h) s falešným modulem.
 *
 * Falešný modul je příjemce faktů, který je ukládá; bod B_f test volá sám
 * (unicard_net_host_on_frame_boundary()). Servery jen na 127.0.0.1 ve vlákně
 * testu (echo, "pošli a zavři"), nic mimo stroj:
 *  - výchozí nastavení: kabel 1, loopback 0, DHCP z INI, režim offline z ctestu,
 *  - fakty jen v B_f, odpovědi známé hned (tabulka jmen, odmítnutí) v nejbližším B_f,
 *  - offline: jméno mimo tabulku NXDOMAIN, adresa mimo loopback odmítnutá,
 *  - politika: kabel, pravidla sítě (výjimka 127.0.0.0/8 v net_allow), port
 *    MCP, offline strop před pevnými zákazy, profil internet_lan online,
 *  - změna pravidel za běhu: otevřené spojení, které neprojde, se ukončí
 *    (TCP_FAILED reset, poslední zákaz `policy`), čekající překlad dostane
 *    DNS_FAIL (blocked); jména pro resolver podle profilu; limit četnosti
 *    nových spojení (špička 8),
 *  - echo: navázání, odeslání (fakt TCP_SENT s převzatými bajty), okno
 *    příjmu, zavření; unicard_net_host_tcp_known(); protistrana zavře;
 *    odmítnuté spojení; výpadek; zavření zahodí čekající fakty,
 *  - překlad ve vlákně (online, jméno `localhost`, bez sítě),
 *    unicard_net_host_resolve_pending(),
 *  - volba kabelu přes zásah (unicard_request_set_net_cable()): za záznamu
 *    vstupů se provede, při přehrávání odmítne,
 *  - spojení, které modul zná: odeslání vrací 0, dokud mu není doručen
 *    TCP_FAILED (i když soket už hostitel zavřel), pak -1,
 *  - přehrávání vstupů: bez soketů, čísla navazují na stav ze záznamu,
 *    fakty jen ze záznamu, linka ze záznamu, konec přehrávání jako výpadek,
 *  - stav vrstvy pro checkpoint: při přehrávání s frontou faktů (doručí
 *    unicard_net_host_play_flush()), živě obnovení jako výpadek s faktem LINK.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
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

#include "device_request.h"
#include "replay.h"
#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_request.h"
#include "hw-generic/unicard/unicard_net_host.h"

/** @brief 127.0.0.1 v pořadí hostitele. */
#define LOOPBACK_IP 0x7F000001u

/** @brief Nejdelší čekání na fakt ze skutečného soketu (ms). */
#define WAIT_MS 10000


/* ---------------------------------------------------------------------- */
/* Falešný modul                                                          */
/* ---------------------------------------------------------------------- */

/** @brief Uložený fakt (kopie dat). */
typedef struct {
    en_UNICARD_NET_FACT kind;   /**< Druh. */
    uint32_t id;                /**< Číslo spojení nebo dotazu. */
    uint32_t value;             /**< Hodnota. */
    GByteArray *data;           /**< TCP_DATA: kopie bajtů, jinak NULL. */
} st_SEEN;

/** @brief Fakty doručené falešnému modulu (st_SEEN). */
static GArray *s_seen = NULL;

/** @brief Spojení, kterému příjemce při TCP_CONNECTED pošle "ping" (0 = nic). */
static uint32_t s_send_on_connect = 0;


/** @brief Příjemce faktů falešného modulu. */
static void fake_sink(const st_UNICARD_NET_FACT *f, void *ctx)
{
    (void) ctx;
    st_SEEN s;
    s.kind = f->kind;
    s.id = f->id;
    s.value = f->value;
    s.data = NULL;
    if (f->kind == UNICARD_NET_FACT_TCP_DATA)
    {
        TEST_ASSERT_NOT_NULL(f->data);
        TEST_ASSERT_TRUE(f->len > 0);
        s.data = g_byte_array_new();
        g_byte_array_append(s.data, f->data, f->len);
    }
    else
    {
        TEST_ASSERT_NULL(f->data);
        TEST_ASSERT_EQUAL_UINT32(0, f->len);
    }
    g_array_append_val(s_seen, s);
    /* volání vrstvy z příjemce: odpověď až v dalším B_f */
    if (f->kind == UNICARD_NET_FACT_TCP_CONNECTED && f->id == s_send_on_connect)
    {
        TEST_ASSERT_EQUAL_INT(0, unicard_net_host_tcp_send(f->id, (const uint8_t *) "ping", 4));
    }
}


/** @brief Vyprázdní seznam doručených faktů. */
static void seen_clear(void)
{
    for (guint i = 0; i < s_seen->len; i++)
    {
        st_SEEN *s = &g_array_index(s_seen, st_SEEN, i);
        if (s->data) g_byte_array_unref(s->data);
    }
    g_array_set_size(s_seen, 0);
}


/** @brief Najde fakt druhu pro číslo. @return Index, -1 = není. */
static int seen_find(en_UNICARD_NET_FACT kind, uint32_t id)
{
    for (guint i = 0; i < s_seen->len; i++)
    {
        st_SEEN *s = &g_array_index(s_seen, st_SEEN, i);
        if (s->kind == kind && s->id == id) return (int) i;
    }
    return -1;
}


/** @brief Spojí data všech faktů TCP_DATA spojení do řetězce (g_free). */
static char *seen_data(uint32_t id)
{
    GString *out = g_string_new(NULL);
    for (guint i = 0; i < s_seen->len; i++)
    {
        st_SEEN *s = &g_array_index(s_seen, st_SEEN, i);
        if (s->kind == UNICARD_NET_FACT_TCP_DATA && s->id == id)
        {
            g_string_append_len(out, (const char *) s->data->data, (gssize) s->data->len);
        }
    }
    return g_string_free(out, FALSE);
}


/** @brief Body B_f s krátkou pauzou, dokud nepřijde fakt druhu pro číslo (nejvýš WAIT_MS). */
static int pump_until(en_UNICARD_NET_FACT kind, uint32_t id)
{
    gint64 end = g_get_monotonic_time() + (gint64) WAIT_MS * 1000;
    while (g_get_monotonic_time() < end)
    {
        unicard_net_host_on_frame_boundary();
        int idx = seen_find(kind, id);
        if (idx >= 0) return idx;
        g_usleep(1000);
    }
    return -1;
}


/** @brief Body B_f s krátkou pauzou, dokud spojení nedoručí aspoň `n` bajtů (nejvýš WAIT_MS). */
static char *pump_data(uint32_t id, size_t n)
{
    gint64 end = g_get_monotonic_time() + (gint64) WAIT_MS * 1000;
    for (;;)
    {
        unicard_net_host_on_frame_boundary();
        char *d = seen_data(id);
        if (strlen(d) >= n || g_get_monotonic_time() >= end) return d;
        g_free(d);
        g_usleep(1000);
    }
}


/** @brief Nastaví pravidla sítě vrstvy (konfigurace musí být platná). */
static void test_set_policy(const char *profile, const char *allow, const char *deny)
{
    st_UNICARD_NET_POLICY_CFG cfg;
    char *err = NULL;
    int rc = unicard_net_policy_cfg_parse(profile, allow, deny, &cfg, &err);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, err ? err : "");
    unicard_net_host_set_policy(&cfg);
}


/** @brief Výchozí profil `internet`, s výjimkou `127.0.0.0/8:*` (dřívější net_allow_loopback) nebo bez ní. */
static void test_allow_loopback(int on)
{
    test_set_policy("internet", on ? UNICARD_NET_LOOPBACK_RULE : "", "");
}


/* ---------------------------------------------------------------------- */
/* Server na 127.0.0.1                                                    */
/* ---------------------------------------------------------------------- */

/** @brief Chování serveru. */
typedef enum {
    SRV_ECHO = 0,       /**< Vrací přijaté bajty, dokud klient nezavře. */
    SRV_SEND_CLOSE      /**< Pošle "bye" a zavře. */
} en_SRV_MODE;

/** @brief Server testu. */
typedef struct {
    test_sock_t ls;     /**< Naslouchající soket. */
    uint16_t port;      /**< Port na 127.0.0.1. */
    en_SRV_MODE mode;   /**< Chování. */
    GThread *thread;    /**< Vlákno, které přijme jedno spojení. */
} st_SRV;


/** @brief Vlákno serveru: přijme jedno spojení a obslouží ho podle režimu. */
static gpointer srv_thread(gpointer data)
{
    st_SRV *srv = (st_SRV *) data;
    test_sock_t c = accept(srv->ls, NULL, NULL);
    if (c == TEST_INVALID_SOCK) return NULL;
    if (srv->mode == SRV_SEND_CLOSE)
    {
        send(c, "bye", 3, 0);
    }
    else
    {
        char buf[256];
        for (;;)
        {
            int n = (int) recv(c, buf, sizeof(buf), 0);
            if (n <= 0) break;
            send(c, buf, n, 0);
        }
    }
    test_closesocket(c);
    return NULL;
}


/** @brief Spustí server na volném portu 127.0.0.1. */
static void srv_start(st_SRV *srv, en_SRV_MODE mode)
{
    srv->mode = mode;
    srv->ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    TEST_ASSERT_TRUE(srv->ls != TEST_INVALID_SOCK);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(LOOPBACK_IP);
    sa.sin_port = 0;
    TEST_ASSERT_EQUAL_INT(0, bind(srv->ls, (struct sockaddr *) &sa, sizeof(sa)));
    TEST_ASSERT_EQUAL_INT(0, listen(srv->ls, 1));
    test_socklen_t len = sizeof(sa);
    TEST_ASSERT_EQUAL_INT(0, getsockname(srv->ls, (struct sockaddr *) &sa, &len));
    srv->port = ntohs(sa.sin_port);
    srv->thread = g_thread_new("test-srv", srv_thread, srv);
}


/** @brief Zastaví server (počká na vlákno; spojení už musí být obsloužené nebo zavřené). */
static void srv_stop(st_SRV *srv)
{
    g_thread_join(srv->thread);
    test_closesocket(srv->ls);
}


/** @brief Port na 127.0.0.1, na kterém nikdo nenaslouchá (bind a hned zavřít). */
static uint16_t closed_port(void)
{
    test_sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(LOOPBACK_IP);
    TEST_ASSERT_EQUAL_INT(0, bind(s, (struct sockaddr *) &sa, sizeof(sa)));
    test_socklen_t len = sizeof(sa);
    TEST_ASSERT_EQUAL_INT(0, getsockname(s, (struct sockaddr *) &sa, &len));
    test_closesocket(s);
    return ntohs(sa.sin_port);
}


/* ---------------------------------------------------------------------- */
/* Testy                                                                  */
/* ---------------------------------------------------------------------- */

void setUp(void)
{
    unicard_net_host_set_sink(fake_sink, NULL);
    unicard_net_host_set_offline(1);
    unicard_net_host_set_cable(1);
    test_allow_loopback(0);
    unicard_net_host_set_rate_limit(0);
    unicard_net_host_set_blocked_port(0);
    unicard_net_host_hosts_clear();
    unicard_net_host_on_frame_boundary();
    seen_clear();
    s_send_on_connect = 0;
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
}

void tearDown(void)
{
    unicard_net_host_play_end();
    unicard_net_host_set_sink(NULL, NULL);
    seen_clear();
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
}


/**
 * @brief Výchozí nastavení z INI a režim offline z prostředí ctestu.
 */
void test_defaults_and_offline_env(void)
{
    TEST_ASSERT_EQUAL_INT(1, unicard_get_net_cable());
    TEST_ASSERT_EQUAL_INT(0, unicard_get_net_allow_loopback());
    TEST_ASSERT_EQUAL_STRING("internet", unicard_get_net_rule("net_profile"));
    TEST_ASSERT_EQUAL_STRING("", unicard_get_net_rule("net_allow"));
    TEST_ASSERT_EQUAL_STRING("", unicard_get_net_rule("net_deny"));
    TEST_ASSERT_NULL(unicard_get_net_rules_error());
    TEST_ASSERT_EQUAL_UINT(1024, unicard_get_sd_min_free_mb());

    st_UNICARD_NET_DHCP d;
    unicard_get_net_dhcp(&d);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80164u, d.ip);       /* 192.168.1.100 */
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF00u, d.netmask);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, d.gateway);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, d.dns);
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, d.dns2);

    /* cmake/AddMzTest.cmake dává všem testům MZ800EMU_UNICARD_NET=offline;
     * unicard_init() ho přečetl při mztest_init() */
    const char *mode = g_getenv(UNICARD_NET_HOST_ENV_MODE);
    TEST_ASSERT_NOT_NULL_MESSAGE(mode, "run the test through ctest (MZ800EMU_UNICARD_NET=offline)");
    TEST_ASSERT_EQUAL_STRING("offline", mode);
    unicard_net_host_init();
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_is_offline());
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_cable());
    unicard_net_host_set_cable(unicard_get_net_cable());
}


/**
 * @brief Text adresy IPv4.
 */
void test_parse_ipv4(void)
{
    uint32_t ip = 0;
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_parse_ipv4("192.168.1.100", &ip));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80164u, ip);
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_parse_ipv4("0.0.0.0", &ip));
    TEST_ASSERT_EQUAL_HEX32(0, ip);
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_parse_ipv4("255.255.255.255", &ip));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, ip);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_parse_ipv4("256.1.1.1", NULL));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_parse_ipv4("1.2.3", NULL));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_parse_ipv4("1.2.3.4.5", NULL));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_parse_ipv4("01.2.3.4", NULL));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_parse_ipv4("1.2.3.4 ", NULL));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_parse_ipv4("", NULL));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_parse_ipv4(NULL, NULL));
}


/**
 * @brief Politika cíle: kabel, adresy, port MCP, loopback, offline.
 */
void test_policy(void)
{
    /* offline: strop 127/8 před pevnými zákazy; loopback jen výjimkou */
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFFLINE, unicard_net_host_check_target(0xC0000201u, 80));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_host_check_target(LOOPBACK_IP, 80));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFFLINE, unicard_net_host_check_target(0x00000000u, 80));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFFLINE, unicard_net_host_check_target(0xE0000001u, 80));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFFLINE, unicard_net_host_check_target(0xFFFFFFFFu, 80));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PORT, unicard_net_host_check_target(LOOPBACK_IP, 0));

    test_allow_loopback(1);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_host_check_target(LOOPBACK_IP, 80));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_host_check_target(0x7F000105u, 80));
    unicard_net_host_set_blocked_port(23801);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PORT, unicard_net_host_check_target(LOOPBACK_IP, 23801));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFFLINE, unicard_net_host_check_target(0xC0A80105u, 23801));

    /* online: profil internet LAN nepustí, internet_lan ano; pevné zákazy a port MCP dál ne */
    unicard_net_host_set_offline(0);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_host_check_target(0xC0A80105u, 80));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_host_check_target(0x08080808u, 443));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_ADDR, unicard_net_host_check_target(0x00000000u, 80));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_METADATA, unicard_net_host_check_target(0xA9FEA9FEu, 80));
    test_set_policy("internet_lan", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_host_check_target(0xC0A80105u, 80));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PORT, unicard_net_host_check_target(0xC0A80105u, 23801));
    unicard_net_host_set_offline(1);

    unicard_net_host_set_cable(0);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_NO_CABLE, unicard_net_host_check_target(LOOPBACK_IP, 80));
}


/**
 * @brief Režim offline: odpovědi jen v B_f, deterministicky v nejbližším; jména jen z tabulky.
 */
void test_offline_facts_at_boundary(void)
{
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_hosts_add("Relay.Test", LOOPBACK_IP));
    TEST_ASSERT_FALSE(unicard_net_host_frame_hook_wanted());

    uint32_t q_out = unicard_net_host_resolve("api.example.test");
    uint32_t q_tab = unicard_net_host_resolve("relay.test");
    uint32_t q_lit = unicard_net_host_resolve("10.1.2.3");
    uint32_t c_out = unicard_net_host_tcp_open(0xC0000201u, 80);   /* 192.0.2.1 */
    uint32_t c_lo = unicard_net_host_tcp_open(LOOPBACK_IP, 80);    /* loopback nepovolen */

    /* před bodem B_f nic, žádný soket ani vlákno */
    TEST_ASSERT_EQUAL_UINT(0, s_seen->len);
    TEST_ASSERT_TRUE(unicard_net_host_frame_hook_wanted());
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_conn_count());
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_resolve_count());

    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(5, s_seen->len);

    st_SEEN *f = &g_array_index(s_seen, st_SEEN, 0);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_DNS_FAIL, f->kind);
    TEST_ASSERT_EQUAL_UINT32(q_out, f->id);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_NXDOMAIN, f->value);
    f = &g_array_index(s_seen, st_SEEN, 1);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_DNS_OK, f->kind);
    TEST_ASSERT_EQUAL_UINT32(q_tab, f->id);
    TEST_ASSERT_EQUAL_HEX32(LOOPBACK_IP, f->value);
    f = &g_array_index(s_seen, st_SEEN, 2);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_DNS_OK, f->kind);
    TEST_ASSERT_EQUAL_UINT32(q_lit, f->id);
    TEST_ASSERT_EQUAL_HEX32(0x0A010203u, f->value);
    f = &g_array_index(s_seen, st_SEEN, 3);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_TCP_FAILED, f->kind);
    TEST_ASSERT_EQUAL_UINT32(c_out, f->id);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_BLOCKED, f->value);
    f = &g_array_index(s_seen, st_SEEN, 4);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_TCP_FAILED, f->kind);
    TEST_ASSERT_EQUAL_UINT32(c_lo, f->id);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_BLOCKED, f->value);

    TEST_ASSERT_FALSE(unicard_net_host_frame_hook_wanted());
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(5, s_seen->len);
}


/**
 * @brief Kabel: fakty LINK, bez kabelu odmítnuté otevření i překlad.
 */
void test_cable(void)
{
    unicard_net_host_set_cable(0);
    unicard_net_host_set_cable(0);  /* beze změny: žádný fakt */
    uint32_t q = unicard_net_host_resolve("10.0.0.1");
    test_allow_loopback(1);
    uint32_t c = unicard_net_host_tcp_open(LOOPBACK_IP, 80);
    unicard_net_host_set_cable(1);
    unicard_net_host_on_frame_boundary();

    TEST_ASSERT_EQUAL_UINT(4, s_seen->len);
    st_SEEN *f = &g_array_index(s_seen, st_SEEN, 0);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_LINK, f->kind);
    TEST_ASSERT_EQUAL_UINT32(0, f->value);
    f = &g_array_index(s_seen, st_SEEN, 1);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_DNS_FAIL, f->kind);
    TEST_ASSERT_EQUAL_UINT32(q, f->id);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_BLOCKED, f->value);
    f = &g_array_index(s_seen, st_SEEN, 2);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_TCP_FAILED, f->kind);
    TEST_ASSERT_EQUAL_UINT32(c, f->id);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_BLOCKED, f->value);
    f = &g_array_index(s_seen, st_SEEN, 3);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_LINK, f->kind);
    TEST_ASSERT_EQUAL_UINT32(1, f->value);
}


/**
 * @brief Echo na 127.0.0.1: navázání, odeslání z příjemce, okno příjmu, zavření.
 */
void test_echo_window(void)
{
    st_SRV srv;
    srv_start(&srv, SRV_ECHO);
    test_allow_loopback(1);

    uint32_t c = unicard_net_host_tcp_open(LOOPBACK_IP, srv.port);
    s_send_on_connect = c;
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_get_conn_count());
    TEST_ASSERT_TRUE(pump_until(UNICARD_NET_FACT_TCP_CONNECTED, c) >= 0);

    /* okno 0: echo "ping" čeká ve vrstvě */
    for (int i = 0; i < 50; i++)
    {
        unicard_net_host_on_frame_boundary();
        g_usleep(1000);
    }
    TEST_ASSERT_EQUAL_INT(-1, seen_find(UNICARD_NET_FACT_TCP_DATA, c));

    /* okno 3: přijdou právě 3 bajty, víc ne */
    unicard_net_host_tcp_window(c, 3);
    char *d = pump_data(c, 3);
    TEST_ASSERT_EQUAL_STRING("pin", d);
    g_free(d);
    for (int i = 0; i < 50; i++)
    {
        unicard_net_host_on_frame_boundary();
        g_usleep(1000);
    }
    d = seen_data(c);
    TEST_ASSERT_EQUAL_STRING("pin", d);
    g_free(d);

    unicard_net_host_tcp_window(c, 100);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_tcp_send(c, (const uint8_t *) "-pong", 5));
    d = pump_data(c, 9);
    TEST_ASSERT_EQUAL_STRING("ping-pong", d);
    g_free(d);

    /* soket převzal 4 + 5 bajtů: fakty TCP_SENT (obdoba ACK pro frontu modulu) */
    uint32_t sent = 0;
    for (guint i = 0; i < s_seen->len; i++)
    {
        st_SEEN *f = &g_array_index(s_seen, st_SEEN, i);
        if (f->kind == UNICARD_NET_FACT_TCP_SENT && f->id == c) sent += f->value;
    }
    TEST_ASSERT_EQUAL_UINT32(9, sent);
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_tcp_known(c));

    unicard_net_host_tcp_close(c);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_tcp_known(c));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_conn_count());
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_host_tcp_send(c, (const uint8_t *) "x", 1));
    srv_stop(&srv);     /* server skončí po zavření klientem (FIN) */
    TEST_ASSERT_EQUAL_INT(-1, seen_find(UNICARD_NET_FACT_TCP_FAILED, c));
}


/**
 * @brief Protistrana pošle data a zavře: data, pak TCP_PEER_CLOSED.
 */
void test_peer_close(void)
{
    st_SRV srv;
    srv_start(&srv, SRV_SEND_CLOSE);
    test_allow_loopback(1);

    uint32_t c = unicard_net_host_tcp_open(LOOPBACK_IP, srv.port);
    TEST_ASSERT_TRUE(pump_until(UNICARD_NET_FACT_TCP_CONNECTED, c) >= 0);
    unicard_net_host_tcp_window(c, 1000);
    int idx = pump_until(UNICARD_NET_FACT_TCP_PEER_CLOSED, c);
    TEST_ASSERT_TRUE(idx >= 0);
    char *d = seen_data(c);
    TEST_ASSERT_EQUAL_STRING("bye", d);
    g_free(d);
    int didx = seen_find(UNICARD_NET_FACT_TCP_DATA, c);
    TEST_ASSERT_TRUE(didx >= 0 && didx < idx);
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_get_conn_count());

    unicard_net_host_tcp_close(c);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_conn_count());
    srv_stop(&srv);
}


/**
 * @brief Nikdo nenaslouchá: TCP_FAILED (odmítnuto).
 */
void test_refused(void)
{
    test_allow_loopback(1);
    uint32_t c = unicard_net_host_tcp_open(LOOPBACK_IP, closed_port());
    int idx = pump_until(UNICARD_NET_FACT_TCP_FAILED, c);
    TEST_ASSERT_TRUE(idx >= 0);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_REFUSED, g_array_index(s_seen, st_SEEN, idx).value);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_conn_count());
}


/**
 * @brief Port MCP vlastního procesu je zakázaný i s povoleným loopbackem.
 */
void test_mcp_port_blocked(void)
{
    st_SRV srv;
    srv_start(&srv, SRV_ECHO);
    test_allow_loopback(1);
    unicard_net_host_set_blocked_port(srv.port);

    uint32_t c = unicard_net_host_tcp_open(LOOPBACK_IP, srv.port);
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(1, s_seen->len);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_TCP_FAILED, g_array_index(s_seen, st_SEEN, 0).kind);
    TEST_ASSERT_EQUAL_UINT32(c, g_array_index(s_seen, st_SEEN, 0).id);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_BLOCKED, g_array_index(s_seen, st_SEEN, 0).value);

    /* server se nedočkal: probudit accept spojením z testu */
    unicard_net_host_set_blocked_port(0);
    uint32_t c2 = unicard_net_host_tcp_open(LOOPBACK_IP, srv.port);
    TEST_ASSERT_TRUE(pump_until(UNICARD_NET_FACT_TCP_CONNECTED, c2) >= 0);
    unicard_net_host_tcp_close(c2);
    srv_stop(&srv);
}


/**
 * @brief Zavření a zrušení dotazu zahodí čekající fakty; výpadek dá TCP_FAILED (reset).
 */
void test_close_drops_and_outage(void)
{
    uint32_t c = unicard_net_host_tcp_open(0xC0000201u, 80);   /* odmítnuto, fakt čeká */
    uint32_t q = unicard_net_host_resolve("nowhere.test");     /* NXDOMAIN čeká */
    unicard_net_host_tcp_close(c);
    unicard_net_host_resolve_cancel(q);
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(0, s_seen->len);

    st_SRV srv;
    srv_start(&srv, SRV_ECHO);
    test_allow_loopback(1);
    uint32_t e = unicard_net_host_tcp_open(LOOPBACK_IP, srv.port);
    TEST_ASSERT_TRUE(pump_until(UNICARD_NET_FACT_TCP_CONNECTED, e) >= 0);
    seen_clear();

    unicard_net_host_outage();
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_conn_count());
    TEST_ASSERT_EQUAL_UINT(0, s_seen->len);
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(1, s_seen->len);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_TCP_FAILED, g_array_index(s_seen, st_SEEN, 0).kind);
    TEST_ASSERT_EQUAL_UINT32(e, g_array_index(s_seen, st_SEEN, 0).id);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_RESET, g_array_index(s_seen, st_SEEN, 0).value);
    srv_stop(&srv);     /* RST ukončí recv serveru */
}


/**
 * @brief Online: překlad ve vlákně resolveru hostitele (jméno `localhost`, bez sítě).
 */
void test_online_resolver_thread(void)
{
    unicard_net_host_set_offline(0);
    test_set_policy("custom", "", "");      /* jednosložkové jméno: ne v profilu internet */
    uint32_t q = unicard_net_host_resolve("localhost");
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_get_resolve_count());
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_resolve_pending(q));
    int idx = pump_until(UNICARD_NET_FACT_DNS_OK, q);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_resolve_pending(q));
    TEST_ASSERT_TRUE(idx >= 0);
    TEST_ASSERT_EQUAL_HEX32(LOOPBACK_IP, g_array_index(s_seen, st_SEEN, idx).value);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_resolve_count());

    /* zrušený dotaz: výsledek vlákna se zahodí */
    seen_clear();
    uint32_t q2 = unicard_net_host_resolve("localhost");
    unicard_net_host_resolve_cancel(q2);
    g_usleep(200 * 1000);
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(0, s_seen->len);
    unicard_net_host_set_offline(1);
}


/**
 * @brief Změna příjemce zavře spojení a zahodí fakty bez doručení.
 */
void test_set_sink_forgets(void)
{
    unicard_net_host_tcp_open(0xC0000201u, 80);
    unicard_net_host_set_sink(fake_sink, NULL);
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(0, s_seen->len);
    TEST_ASSERT_FALSE(unicard_net_host_frame_hook_wanted());
}


/**
 * @brief Volba kabelu zásahem až v poll (s faktem LINK); při replay se neprovede.
 */
void test_cable_request(void)
{
    st_DEVICE_REQ_RESULT res;

    unicard_request_set_net_cable(0);
    TEST_ASSERT_EQUAL_INT(1, unicard_get_net_cable());
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, unicard_get_net_cable());
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_cable());
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_DONE, res.status);
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_TRUE(seen_find(UNICARD_NET_FACT_LINK, 0) >= 0);

    /* za záznamu vstupů se zásah provede (modul uvidí fakt LINK) */
    g_replay_mode = REPLAY_MODE_RECORDING;
    unicard_request_set_net_cable(1);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(1, unicard_get_net_cable());
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_DONE, res.status);
    seen_clear();
    unicard_net_host_on_frame_boundary();
    int li = seen_find(UNICARD_NET_FACT_LINK, 0);
    TEST_ASSERT_TRUE(li >= 0);
    TEST_ASSERT_EQUAL_UINT32(1, g_array_index(s_seen, st_SEEN, li).value);
    unicard_set_net_cable(0);
    unicard_net_host_on_frame_boundary();

    g_replay_mode = REPLAY_MODE_PLAYING;
    unicard_request_set_net_cable(1);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, unicard_get_net_cable());
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_REJECTED_REPLAY, res.status);
    g_replay_mode = REPLAY_MODE_OFF;

    unicard_set_net_cable(1);
    TEST_ASSERT_EQUAL_INT(1, unicard_get_net_cable());
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_get_cable());
}


/**
 * @brief Spojení, které modul zná: odeslání vrací 0, dokud mu není doručen TCP_FAILED.
 */
void test_known_conn_send(void)
{
    uint32_t c = unicard_net_host_tcp_open(0xC0000201u, 80);   /* odmítnuto offline, fakt čeká */
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_conn_count());
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_tcp_send(c, (const uint8_t *) "x", 1));
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_TRUE(seen_find(UNICARD_NET_FACT_TCP_FAILED, c) >= 0);
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_host_tcp_send(c, (const uint8_t *) "x", 1));
    TEST_ASSERT_FALSE(unicard_net_host_frame_hook_wanted());
}


/**
 * @brief Přehrávání vstupů: bez soketů, čísla ze stavu záznamu, fakty jen ze záznamu, konec jako výpadek.
 */
void test_play_mode(void)
{
    uint8_t one = 1;
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_host_replay_push(UNICARD_NET_FACT_LINK, 0, 1, NULL, 0));

    uint32_t c0 = unicard_net_host_tcp_open(0xC0000201u, 80);
    unicard_net_host_on_frame_boundary();
    seen_clear();
    int link = -1;
    size_t len = 0;
    uint8_t *blob = unicard_net_host_state_save(&link, &len);
    TEST_ASSERT_EQUAL_INT(1, link);

    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_play_begin(0, blob, len));
    g_free(blob);
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_is_playing());
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_link());
    test_allow_loopback(0);
    uint32_t c = unicard_net_host_tcp_open(LOOPBACK_IP, 1);       /* politika se nepoužije */
    TEST_ASSERT_EQUAL_UINT32(c0 + 1, c);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_conn_count());
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_tcp_send(c, &one, 1));
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(0, s_seen->len);

    /* fakty ze záznamu; vadný fakt se odmítne */
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_host_replay_push(UNICARD_NET_FACT_TCP_DATA, c, 0, NULL, 0));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_replay_push(UNICARD_NET_FACT_TCP_CONNECTED, c, 0, NULL, 0));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_replay_push(UNICARD_NET_FACT_TCP_DATA, c, 0, (const uint8_t *) "abc", 3));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_replay_push(UNICARD_NET_FACT_LINK, 0, 1, NULL, 0));
    TEST_ASSERT_TRUE(unicard_net_host_frame_hook_wanted());

    /* checkpoint v bodě B_f před doručením: blob nese frontu */
    uint8_t *ck = unicard_net_host_state_save(&link, &len);
    TEST_ASSERT_EQUAL_INT(0, link);
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(3, s_seen->len);
    char *d = seen_data(c);
    TEST_ASSERT_EQUAL_STRING("abc", d);
    g_free(d);
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_get_link());

    /* návrat na checkpoint: fronta zpět, play_flush ji doručí hned */
    seen_clear();
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_state_restore(link, ck, len));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_link());
    unicard_net_host_play_flush();
    TEST_ASSERT_EQUAL_UINT(3, s_seen->len);
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_get_link());
    g_free(ck);
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_host_state_restore(0, &one, 1));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_play_begin(1, NULL, 0));
    c = unicard_net_host_tcp_open(LOOPBACK_IP, 1);
    TEST_ASSERT_EQUAL_UINT32(1, c);   /* prázdný stav: čísla od 0 */

    /* konec přehrávání: virtuální spojení padá jako při výpadku, linka sedí s kabelem */
    seen_clear();
    unicard_net_host_play_end();
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_is_playing());
    unicard_net_host_on_frame_boundary();
    int fi = seen_find(UNICARD_NET_FACT_TCP_FAILED, c);
    TEST_ASSERT_TRUE(fi >= 0);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_RESET, g_array_index(s_seen, st_SEEN, fi).value);
    TEST_ASSERT_TRUE(seen_find(UNICARD_NET_FACT_LINK, 0) < 0);
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_host_tcp_send(c, &one, 1));
}


/**
 * @brief Živé obnovení stavu (návrat záznamu na checkpoint): spojení padají, linka dorovná kabel.
 */
void test_live_restore(void)
{
    uint32_t c = unicard_net_host_tcp_open(0xC0000201u, 80);
    size_t len = 0;
    int link = -1;
    uint8_t *blob = unicard_net_host_state_save(&link, &len);
    unicard_net_host_on_frame_boundary();
    seen_clear();
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_state_restore(0, blob, len));
    g_free(blob);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_link());
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(2, s_seen->len);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_TCP_FAILED, g_array_index(s_seen, st_SEEN, 0).kind);
    TEST_ASSERT_EQUAL_UINT32(c, g_array_index(s_seen, st_SEEN, 0).id);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_RESET, g_array_index(s_seen, st_SEEN, 0).value);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_LINK, g_array_index(s_seen, st_SEEN, 1).kind);
    TEST_ASSERT_EQUAL_UINT32(1, g_array_index(s_seen, st_SEEN, 1).value);
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_get_link());
    /* další spojení dostane číslo navazující na obnovený stav */
    TEST_ASSERT_EQUAL_UINT32(c + 1, unicard_net_host_tcp_open(0xC0000201u, 80));
}


/**
 * @brief Zpřísnění pravidel za běhu ukončí otevřené spojení bez odeslání čekajících dat.
 */
void test_policy_tighten_kills(void)
{
    st_SRV srv;
    srv_start(&srv, SRV_ECHO);
    test_allow_loopback(1);
    uint32_t c = unicard_net_host_tcp_open(LOOPBACK_IP, srv.port);
    TEST_ASSERT_TRUE(pump_until(UNICARD_NET_FACT_TCP_CONNECTED, c) >= 0);
    seen_clear();

    /* data ve frontě vrstvy (odešlou se až v B_f), pak zpřísnění */
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_tcp_send(c, (const uint8_t *) "secret", 6));
    st_UNICARD_NET_BLOCKED before;
    unicard_net_host_get_last_blocked(&before);
    test_allow_loopback(0);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_conn_count());
    st_UNICARD_NET_BLOCKED b;
    unicard_net_host_get_last_blocked(&b);
    TEST_ASSERT_EQUAL_INT(1, b.valid);
    TEST_ASSERT_EQUAL_STRING("policy", b.op);
    TEST_ASSERT_EQUAL_HEX32(LOOPBACK_IP, b.ip);
    TEST_ASSERT_EQUAL_UINT16(srv.port, b.port);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, b.reason);
    TEST_ASSERT_EQUAL_UINT32(before.count + 1, b.count);

    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(1, s_seen->len);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_FACT_TCP_FAILED, g_array_index(s_seen, st_SEEN, 0).kind);
    TEST_ASSERT_EQUAL_UINT32(c, g_array_index(s_seen, st_SEEN, 0).id);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_RESET, g_array_index(s_seen, st_SEEN, 0).value);
    TEST_ASSERT_EQUAL_INT(-1, seen_find(UNICARD_NET_FACT_TCP_SENT, c));
    srv_stop(&srv);     /* RST ukončí recv serveru */

    /* stejná pravidla znovu: nic se neděje */
    test_allow_loopback(0);
    unicard_net_host_on_frame_boundary();
    TEST_ASSERT_EQUAL_UINT(1, s_seen->len);
}


/**
 * @brief Změna pravidel zneplatní čekající překlad; výsledek vlákna se zahodí.
 */
void test_policy_change_drops_resolve(void)
{
    unicard_net_host_set_offline(0);
    test_set_policy("custom", "", "");
    uint32_t q = unicard_net_host_resolve("localhost");
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_resolve_pending(q));
    TEST_ASSERT_EQUAL_INT(1, unicard_net_host_get_resolve_count());
    test_set_policy("off", "", "");
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_resolve_count());
    g_usleep(200 * 1000);
    unicard_net_host_on_frame_boundary();
    int idx = seen_find(UNICARD_NET_FACT_DNS_FAIL, q);
    TEST_ASSERT_TRUE(idx >= 0);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_BLOCKED, g_array_index(s_seen, st_SEEN, idx).value);
    TEST_ASSERT_EQUAL_INT(-1, seen_find(UNICARD_NET_FACT_DNS_OK, q));
    unicard_net_host_set_offline(1);
}


/**
 * @brief Jména pro resolver podle profilu (online, bez vlákna resolveru).
 */
void test_dns_policy(void)
{
    unicard_net_host_set_offline(0);
    uint32_t q1 = unicard_net_host_resolve("printer");
    uint32_t q2 = unicard_net_host_resolve("nas.local.");
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_resolve_count());
    test_set_policy("loopback", "", "");
    uint32_t q3 = unicard_net_host_resolve("example.com");
    unicard_net_host_hosts_add("myhost", LOOPBACK_IP);
    uint32_t q4 = unicard_net_host_resolve("myhost");          /* tabulka testů platí dál */
    test_set_policy("off", "", "");
    uint32_t q5 = unicard_net_host_resolve("example.com");
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_resolve_count());
    unicard_net_host_on_frame_boundary();

    int idx = seen_find(UNICARD_NET_FACT_DNS_FAIL, q1);
    TEST_ASSERT_TRUE(idx >= 0);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_NXDOMAIN, g_array_index(s_seen, st_SEEN, idx).value);
    idx = seen_find(UNICARD_NET_FACT_DNS_FAIL, q2);
    TEST_ASSERT_TRUE(idx >= 0);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_NXDOMAIN, g_array_index(s_seen, st_SEEN, idx).value);
    idx = seen_find(UNICARD_NET_FACT_DNS_FAIL, q3);
    TEST_ASSERT_TRUE(idx >= 0);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_BLOCKED, g_array_index(s_seen, st_SEEN, idx).value);
    idx = seen_find(UNICARD_NET_FACT_DNS_OK, q4);
    TEST_ASSERT_TRUE(idx >= 0);
    TEST_ASSERT_EQUAL_HEX32(LOOPBACK_IP, g_array_index(s_seen, st_SEEN, idx).value);
    idx = seen_find(UNICARD_NET_FACT_DNS_FAIL, q5);
    TEST_ASSERT_TRUE(idx >= 0);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_BLOCKED, g_array_index(s_seen, st_SEEN, idx).value);

    st_UNICARD_NET_BLOCKED b;
    unicard_net_host_get_last_blocked(&b);
    TEST_ASSERT_EQUAL_STRING("dns", b.op);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFF, b.reason);
    unicard_net_host_set_offline(1);
}


/**
 * @brief Limit četnosti nových spojení: po špičce 8 pokusů další odmítnutí jako zákaz.
 */
void test_rate_limit(void)
{
    test_allow_loopback(1);
    uint16_t port = closed_port();
    unicard_net_host_set_rate_limit(1);
    uint32_t ids[UNICARD_NET_HOST_RATE_TCP_BURST + 1];
    for (int i = 0; i <= UNICARD_NET_HOST_RATE_TCP_BURST; i++) ids[i] = unicard_net_host_tcp_open(LOOPBACK_IP, port);
    unicard_net_host_set_rate_limit(0);

    st_UNICARD_NET_BLOCKED b;
    unicard_net_host_get_last_blocked(&b);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_RATE, b.reason);
    TEST_ASSERT_EQUAL_STRING("tcp", b.op);
    TEST_ASSERT_EQUAL_UINT16(port, b.port);
    /* poslední pokus odmítnutý hned bez soketu (fakt v nejbližším B_f), ostatní soket mají */
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_HOST_RATE_TCP_BURST, unicard_net_host_get_conn_count());
    unicard_net_host_on_frame_boundary();
    int idx = seen_find(UNICARD_NET_FACT_TCP_FAILED, ids[UNICARD_NET_HOST_RATE_TCP_BURST]);
    TEST_ASSERT_TRUE(idx >= 0);
    TEST_ASSERT_EQUAL_UINT32(UNICARD_NET_FAIL_BLOCKED, g_array_index(s_seen, st_SEEN, idx).value);
    for (int i = 0; i <= UNICARD_NET_HOST_RATE_TCP_BURST; i++) unicard_net_host_tcp_abort(ids[i]);
}



/**
 * @brief Překlad odmítnutý limitem četnosti nealokuje úlohu (R08).
 *
 * Po vyčerpání špičky překladů je další pokus odmítnut (DNS_FAIL BLOCKED)
 * a počet živých úloh zůstane na počtu spuštěných vláken; po jejich
 * doběhnutí je nulový.
 */
void test_dns_rate_limit_no_leak(void)
{
    unicard_net_host_set_offline(0);
    test_set_policy("custom", "", "");      /* jednosložkové jméno projde jen v custom */
    unicard_net_host_set_rate_limit(1);
    /* rozpočet mohl načít dřívější test: pokusy do prvního odmítnutí */
    uint32_t ids[UNICARD_NET_HOST_RATE_DNS_BURST + 1];
    int started = 0, rejected = -1;
    for (int i = 0; i <= UNICARD_NET_HOST_RATE_DNS_BURST; i++) {
        int before = unicard_net_host_get_resolve_count();
        ids[i] = unicard_net_host_resolve("localhost");
        if (unicard_net_host_get_resolve_count() > before) {
            started++;
        } else {
            rejected = i;
            break;
        }
    }
    unicard_net_host_set_rate_limit(0);
    TEST_ASSERT_TRUE_MESSAGE(rejected >= 0, "the DNS burst is limited");
    TEST_ASSERT_TRUE(unicard_net_host_get_resolve_jobs() <= started);
    st_UNICARD_NET_BLOCKED b;
    unicard_net_host_get_last_blocked(&b);
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_RATE, b.reason);
    TEST_ASSERT_EQUAL_STRING("dns", b.op);
    for (int i = 0; i < started; i++) (void) pump_until(UNICARD_NET_FACT_DNS_OK, ids[i]);
    for (int k = 0; k < 100 && unicard_net_host_get_resolve_jobs() > 0; k++) g_usleep(10 * 1000);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_host_get_resolve_jobs());
    unicard_net_host_set_offline(1);
}


/** @brief 1 = vlákno "UI" drží device_state_lock(). */
static gint s_lock_held = 0;
/** @brief 1 = vlákno "UI" má zámek pustit. */
static gint s_lock_release = 0;
/** @brief 1 = změna pravidla doběhla. */
static gint s_rule_done = 0;
/** @brief Stav s_rule_done těsně před puštěním zámku (0 = změna čekala). */
static gint s_done_before_unlock = -1;


/** @brief Vlákno, které drží zámek stavu zařízení jako UI při vykreslení dialogu. */
static gpointer hold_lock_thread(gpointer data)
{
    (void) data;
    device_state_lock();
    g_atomic_int_set(&s_lock_held, 1);
    while (!g_atomic_int_get(&s_lock_release)) g_usleep(1000);
    g_atomic_int_set(&s_done_before_unlock, g_atomic_int_get(&s_rule_done));
    device_state_unlock();
    return NULL;
}


/** @brief Vlákno změny pravidla bez zámku (jako dbgapi SETTINGS_SET z MCP). */
static gpointer set_rule_thread(gpointer data)
{
    (void) data;
    int r = unicard_set_net_rule("net_deny", "10.0.0.0/8:*", NULL);
    g_atomic_int_set(&s_rule_done, (r == 0) ? 1 : 2);
    return NULL;
}


/**
 * @brief R05: změna pravidla sítě mimo zámek (cesta MCP) počká na zámek stavu zařízení.
 *
 * UI čte text pravidel a chybu jako vypůjčené ukazatele pod zámkem; změna
 * mimo zámek by je mohla uvolnit během vykreslení.
 */
void test_net_rule_set_waits_for_device_lock(void)
{
    g_atomic_int_set(&s_lock_held, 0);
    g_atomic_int_set(&s_lock_release, 0);
    g_atomic_int_set(&s_rule_done, 0);
    g_atomic_int_set(&s_done_before_unlock, -1);
    GThread *ui = g_thread_new("uilock", hold_lock_thread, NULL);
    while (!g_atomic_int_get(&s_lock_held)) g_usleep(1000);
    GThread *mcp = g_thread_new("mcpset", set_rule_thread, NULL);
    g_usleep(200 * 1000);
    g_atomic_int_set(&s_lock_release, 1);
    g_thread_join(ui);
    g_thread_join(mcp);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_atomic_int_get(&s_done_before_unlock), "rule changed while the UI held the lock");
    TEST_ASSERT_EQUAL_INT(1, g_atomic_int_get(&s_rule_done));
    TEST_ASSERT_EQUAL_STRING("10.0.0.0/8:*", unicard_get_net_rule("net_deny"));
    TEST_ASSERT_EQUAL_INT(0, unicard_set_net_rule("net_deny", "", NULL));
}


/** @brief Vlákno změny volby boot_srom bez zámku (jako dbgapi SETTINGS_SET z MCP). */
static gpointer set_boot_srom_thread(gpointer data)
{
    (void) data;
    unicard_set_boot_srom(1);
    g_atomic_int_set(&s_rule_done, 1);
    return NULL;
}


/**
 * @brief N02: změna volby boot_srom mimo zámek (cesta MCP) počká na zámek stavu zařízení.
 *
 * Menu karty čte volbu při vykreslení pod zámkem; zápis z MCP mimo něj by
 * s tímto čtením nebyl synchronizovaný.
 */
void test_boot_srom_set_waits_for_device_lock(void)
{
    unicard_set_boot_srom(0);
    g_atomic_int_set(&s_lock_held, 0);
    g_atomic_int_set(&s_lock_release, 0);
    g_atomic_int_set(&s_rule_done, 0);
    g_atomic_int_set(&s_done_before_unlock, -1);
    GThread *ui = g_thread_new("uilock", hold_lock_thread, NULL);
    while (!g_atomic_int_get(&s_lock_held)) g_usleep(1000);
    GThread *mcp = g_thread_new("mcpsrom", set_boot_srom_thread, NULL);
    g_usleep(200 * 1000);
    g_atomic_int_set(&s_lock_release, 1);
    g_thread_join(ui);
    g_thread_join(mcp);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_atomic_int_get(&s_done_before_unlock), "boot_srom changed while the UI held the lock");
    TEST_ASSERT_EQUAL_INT(1, unicard_get_boot_srom());
    unicard_set_boot_srom(0);
    TEST_ASSERT_EQUAL_INT(0, unicard_get_boot_srom());
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_seen = g_array_new(FALSE, FALSE, sizeof(st_SEEN));

    UNITY_BEGIN();
    RUN_TEST(test_defaults_and_offline_env);
    RUN_TEST(test_parse_ipv4);
    RUN_TEST(test_policy);
    RUN_TEST(test_offline_facts_at_boundary);
    RUN_TEST(test_cable);
    RUN_TEST(test_echo_window);
    RUN_TEST(test_peer_close);
    RUN_TEST(test_refused);
    RUN_TEST(test_mcp_port_blocked);
    RUN_TEST(test_close_drops_and_outage);
    RUN_TEST(test_online_resolver_thread);
    RUN_TEST(test_set_sink_forgets);
    RUN_TEST(test_cable_request);
    RUN_TEST(test_known_conn_send);
    RUN_TEST(test_play_mode);
    RUN_TEST(test_live_restore);
    RUN_TEST(test_policy_tighten_kills);
    RUN_TEST(test_policy_change_drops_resolve);
    RUN_TEST(test_dns_policy);
    RUN_TEST(test_rate_limit);
    RUN_TEST(test_dns_rate_limit_no_leak);
    RUN_TEST(test_net_rule_set_waits_for_device_lock);
    RUN_TEST(test_boot_srom_set_waits_for_device_lock);
    int result = UNITY_END();

    seen_clear();
    g_array_free(s_seen, TRUE);
    mztest_teardown();
    return result;
}
