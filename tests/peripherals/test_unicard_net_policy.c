/**
 * @file test_unicard_net_policy.c
 * @brief Pravidla sítě karty Unicard (unicard_net_policy.h): čistá logika bez soketů.
 *
 *  - profily: jména, výchozí `internet`, neznámé jméno,
 *  - rozbor pravidel: platné tvary (IPv4, CIDR, `public`, port, interval, `*`,
 *    mezery), neplatné (jméno DNS, hostitelské bity, prefix, port 0, obrácený
 *    interval, prázdná položka), chyba jmenuje klíč a položku,
 *  - třídy adres podle registru IANA a služby metadat cloudu,
 *  - pořadí vyhodnocení: `off`, strop offline, pevné zákazy přebijí `all`
 *    i `net_allow`, `net_deny` přebije `net_allow`, profily,
 *  - jména pro systémový resolver (jednosložková, `.local`, profily),
 *  - token bucket s injektovaným časem.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <string.h>

#include "hw-generic/unicard/unicard_net_policy.h"


/** @brief Adresa a.b.c.d v pořadí hostitele. */
#define IP(a, b, c, d) ( ( (uint32_t) ( a ) << 24 ) | ( (uint32_t) ( b ) << 16 ) | ( (uint32_t) ( c ) << 8 ) | (uint32_t) ( d ) )


/** @brief Rozebere konfiguraci, která musí být platná. */
static st_UNICARD_NET_POLICY_CFG cfg_ok(const char *profile, const char *allow, const char *deny)
{
    st_UNICARD_NET_POLICY_CFG cfg;
    char *err = NULL;
    int rc = unicard_net_policy_cfg_parse(profile, allow, deny, &cfg, &err);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, err ? err : "");
    TEST_ASSERT_NULL(err);
    return cfg;
}


/** @brief Rozbor seznamu musí selhat a chyba obsahovat `needle`. */
static void rules_bad(const char *text, const char *needle)
{
    st_UNICARD_NET_RULES r;
    char *err = NULL;
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, unicard_net_rules_parse(text, &r, &err), text);
    TEST_ASSERT_NOT_NULL(err);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, needle), err);
    g_free(err);
}


void setUp(void)
{
}

void tearDown(void)
{
}


/**
 * @brief Profily: jména, výchozí, neznámé.
 */
void test_profiles(void)
{
    en_UNICARD_NET_PROFILE p = UNICARD_NET_PROFILE_OFF;
    TEST_ASSERT_EQUAL_INT(0, unicard_net_profile_parse(NULL, &p));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_PROFILE_INTERNET, p);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_profile_parse("  internet_lan ", &p));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_PROFILE_INTERNET_LAN, p);
    const char *names[] = { "internet", "internet_lan", "custom", "loopback", "all", "off" };
    for (int i = 0; i < 6; i++)
    {
        TEST_ASSERT_EQUAL_INT(0, unicard_net_profile_parse(names[i], &p));
        TEST_ASSERT_EQUAL_INT(i, p);
        TEST_ASSERT_EQUAL_STRING(names[i], unicard_net_profile_name(p));
    }
    p = UNICARD_NET_PROFILE_ALL;
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_profile_parse("Internet", &p));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_PROFILE_ALL, p);

    st_UNICARD_NET_POLICY_CFG cfg;
    char *err = NULL;
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_policy_cfg_parse("lan", "", "", &cfg, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "[UNICARD] net_profile"));
    TEST_ASSERT_NOT_NULL(strstr(err, "'lan'"));
    g_free(err);
}


/**
 * @brief Rozbor pravidel: platné tvary.
 */
void test_rules_parse_valid(void)
{
    st_UNICARD_NET_RULES r;
    char *err = NULL;
    TEST_ASSERT_EQUAL_INT(0, unicard_net_rules_parse("", &r, &err));
    TEST_ASSERT_EQUAL_UINT(0, r.count);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_rules_parse("   ", &r, &err));
    TEST_ASSERT_EQUAL_UINT(0, r.count);

    TEST_ASSERT_EQUAL_INT(0, unicard_net_rules_parse(" 192.168.1.50:6502 , public:23,10.0.0.0/8:6500-6510, 0.0.0.0/0:*,8.8.8.8/32:65535", &r, &err));
    TEST_ASSERT_NULL(err);
    TEST_ASSERT_EQUAL_UINT(5, r.count);
    TEST_ASSERT_EQUAL_HEX32(IP(192, 168, 1, 50), r.r[0].net);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, r.r[0].mask);
    TEST_ASSERT_EQUAL_UINT16(6502, r.r[0].port_lo);
    TEST_ASSERT_EQUAL_UINT16(6502, r.r[0].port_hi);
    TEST_ASSERT_EQUAL_UINT8(1, r.r[1].is_public);
    TEST_ASSERT_EQUAL_UINT16(23, r.r[1].port_lo);
    TEST_ASSERT_EQUAL_HEX32(IP(10, 0, 0, 0), r.r[2].net);
    TEST_ASSERT_EQUAL_HEX32(0xFF000000u, r.r[2].mask);
    TEST_ASSERT_EQUAL_UINT16(6500, r.r[2].port_lo);
    TEST_ASSERT_EQUAL_UINT16(6510, r.r[2].port_hi);
    TEST_ASSERT_EQUAL_HEX32(0, r.r[3].mask);
    TEST_ASSERT_EQUAL_UINT16(1, r.r[3].port_lo);
    TEST_ASSERT_EQUAL_UINT16(65535, r.r[3].port_hi);
    TEST_ASSERT_EQUAL_UINT16(65535, r.r[4].port_lo);

    /* 64 položek ano, 65 ne */
    GString *s = g_string_new(NULL);
    for (int i = 0; i < 64; i++) g_string_append_printf(s, "%s10.0.0.%d:80", i ? "," : "", i);
    TEST_ASSERT_EQUAL_INT(0, unicard_net_rules_parse(s->str, &r, &err));
    TEST_ASSERT_EQUAL_UINT(64, r.count);
    g_string_free(s, TRUE);
}


/**
 * @brief Rozbor pravidel: neplatné tvary, chyba jmenuje položku.
 */
void test_rules_parse_invalid(void)
{
    rules_bad("example.com:80", "'example.com:80'");
    rules_bad("example.com:80", "names are not allowed");
    rules_bad("192.168.1.1/24:80", "host bits");
    rules_bad("10.0.0.0/33:80", "prefix");
    rules_bad("10.0.0.0/:80", "prefix");
    rules_bad("10.0.0.0/08:80", "prefix");
    rules_bad("10.0.0.1", "target:port");
    rules_bad("10.0.0.1:0", "invalid port");
    rules_bad("10.0.0.1:65536", "invalid port");
    rules_bad("10.0.0.1:", "invalid port");
    rules_bad("10.0.0.1:080", "invalid port");
    rules_bad("10.0.0.1:20-10", "invalid port");
    rules_bad("10.0.0.1:0-10", "invalid port");
    rules_bad("10.0.0.1:1-", "port range");
    rules_bad("10.0.0.1:80,,10.0.0.2:80", "empty item");
    rules_bad("10.0.0.1:80,", "empty item");
    rules_bad("public/8:80", "IPv4");
    rules_bad("010.0.0.1:80", "IPv4");
    rules_bad("::1:80", "IPv4");

    GString *s = g_string_new(NULL);
    for (int i = 0; i < 65; i++) g_string_append_printf(s, "%s10.0.0.%d:80", i ? "," : "", i);
    rules_bad(s->str, "too many items");
    g_string_free(s, TRUE);

    st_UNICARD_NET_POLICY_CFG cfg;
    char *err = NULL;
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_policy_cfg_parse("internet", "", "1.2.3.4:x", &cfg, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "[UNICARD] net_deny"));
    TEST_ASSERT_NOT_NULL(strstr(err, "'1.2.3.4:x'"));
    g_free(err);
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_policy_cfg_parse("internet", "nas:80", "", &cfg, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "[UNICARD] net_allow"));
    g_free(err);

    /* kontrola jednoho klíče (GUI, MCP) */
    TEST_ASSERT_EQUAL_INT(0, unicard_net_policy_check_key("net_allow", "127.0.0.0/8:*", NULL));
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_policy_check_key("net_deny", "127.0.0.1/8:*", &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "net_deny"));
    g_free(err);
    TEST_ASSERT_EQUAL_INT(-1, unicard_net_policy_check_key("net_profile", "everything", NULL));
    TEST_ASSERT_EQUAL_INT(-2, unicard_net_policy_check_key("net_cable", "1", NULL));
}


/**
 * @brief Třídy adres (registr IANA, služby metadat).
 */
void test_addr_class(void)
{
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_INVALID, unicard_net_addr_class(IP(0, 0, 0, 0)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_INVALID, unicard_net_addr_class(IP(0, 255, 1, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_INVALID, unicard_net_addr_class(IP(224, 0, 0, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_INVALID, unicard_net_addr_class(IP(239, 255, 255, 255)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_INVALID, unicard_net_addr_class(IP(240, 0, 0, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_INVALID, unicard_net_addr_class(0xFFFFFFFFu));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_DOCUMENTATION, unicard_net_addr_class(IP(192, 0, 2, 7)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_DOCUMENTATION, unicard_net_addr_class(IP(198, 51, 100, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_DOCUMENTATION, unicard_net_addr_class(IP(203, 0, 113, 255)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_METADATA, unicard_net_addr_class(IP(169, 254, 169, 254)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_METADATA, unicard_net_addr_class(IP(169, 254, 170, 2)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_METADATA, unicard_net_addr_class(IP(100, 100, 100, 200)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_METADATA, unicard_net_addr_class(IP(168, 63, 129, 16)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_LOOPBACK, unicard_net_addr_class(IP(127, 1, 2, 3)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_PRIVATE, unicard_net_addr_class(IP(10, 1, 1, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_PRIVATE, unicard_net_addr_class(IP(172, 31, 255, 255)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_PUBLIC, unicard_net_addr_class(IP(172, 32, 0, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_PRIVATE, unicard_net_addr_class(IP(192, 168, 0, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_SPECIAL, unicard_net_addr_class(IP(100, 64, 0, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_SPECIAL, unicard_net_addr_class(IP(100, 127, 255, 255)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_PUBLIC, unicard_net_addr_class(IP(100, 128, 0, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_SPECIAL, unicard_net_addr_class(IP(169, 254, 1, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_SPECIAL, unicard_net_addr_class(IP(198, 19, 0, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_PUBLIC, unicard_net_addr_class(IP(198, 20, 0, 1)));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_ADDR_PUBLIC, unicard_net_addr_class(IP(8, 8, 8, 8)));
}


/**
 * @brief Profily bez vlastních pravidel.
 */
void test_check_profiles(void)
{
    st_UNICARD_NET_POLICY_CFG c = cfg_ok("internet", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 443, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_PORT, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 23, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(192, 168, 1, 1), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(127, 0, 0, 1), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(100, 64, 0, 1), 80, 0, 0));

    c = cfg_ok("internet_lan", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(192, 168, 1, 1), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_PORT, unicard_net_policy_check(&c, IP(192, 168, 1, 1), 6502, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(169, 254, 1, 1), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(127, 0, 0, 1), 443, 0, 0));

    c = cfg_ok("custom", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 80, 0, 0));

    c = cfg_ok("loopback", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(127, 0, 0, 1), 6502, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 80, 0, 0));

    c = cfg_ok("all", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(169, 254, 1, 1), 22, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(127, 0, 0, 1), 1, 0, 0));

    c = cfg_ok("off", "0.0.0.0/0:*", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFF, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 80, 0, 0));
}


/**
 * @brief Pořadí: pevné zákazy přebijí `all` i `net_allow`, deny přebije allow, offline strop.
 */
void test_check_order(void)
{
    st_UNICARD_NET_POLICY_CFG c = cfg_ok("all", "0.0.0.0/0:*", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_ADDR, unicard_net_policy_check(&c, IP(0, 0, 0, 0), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_ADDR, unicard_net_policy_check(&c, IP(224, 0, 0, 1), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_ADDR, unicard_net_policy_check(&c, 0xFFFFFFFFu, 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_DOCUMENTATION, unicard_net_policy_check(&c, IP(198, 51, 100, 9), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_METADATA, unicard_net_policy_check(&c, IP(169, 254, 169, 254), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PORT, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 0, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PORT, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 23801, 0, 23801));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PORT, unicard_net_policy_check(&c, IP(127, 0, 0, 1), 23801, 0, 23801));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 23802, 0, 23801));

    /* deny přebije allow i profil */
    c = cfg_ok("internet", "192.168.1.50:6502, public:23", "192.168.1.50:6502, 8.8.4.0/24:*");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_DENY, unicard_net_policy_check(&c, IP(192, 168, 1, 50), 6502, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_DENY, unicard_net_policy_check(&c, IP(8, 8, 4, 4), 443, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 23, 0, 0));
    /* `public` neotevírá soukromé ani zvláštní rozsahy */
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(10, 0, 0, 1), 23, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(198, 18, 0, 1), 23, 0, 0));

    /* výjimka otevře zvláštní rozsah, ne metadata */
    c = cfg_ok("custom", "169.254.0.0/16:80", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(169, 254, 1, 1), 80, 0, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_METADATA, unicard_net_policy_check(&c, IP(169, 254, 169, 254), 80, 0, 0));

    /* offline: strop 127/8, sám loopback nepovolí */
    c = cfg_ok("all", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFFLINE, unicard_net_policy_check(&c, IP(8, 8, 8, 8), 80, 1, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(127, 0, 0, 1), 80, 1, 0));
    c = cfg_ok("internet", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_PROFILE_ADDR, unicard_net_policy_check(&c, IP(127, 0, 0, 1), 80, 1, 0));
    c = cfg_ok("internet", "127.0.0.0/8:*", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check(&c, IP(127, 0, 0, 1), 6502, 1, 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFFLINE, unicard_net_policy_check(&c, IP(0, 0, 0, 0), 80, 1, 0));
}


/**
 * @brief Systémový resolver: profily, offline, jednosložková jména a `.local`.
 */
void test_check_dns(void)
{
    st_UNICARD_NET_POLICY_CFG c = cfg_ok("internet", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check_dns(&c, "example.com", 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check_dns(&c, "example.com.", 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_DNS_NAME, unicard_net_policy_check_dns(&c, "printer", 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_DNS_NAME, unicard_net_policy_check_dns(&c, "printer.", 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_DNS_NAME, unicard_net_policy_check_dns(&c, "nas.local", 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_DNS_NAME, unicard_net_policy_check_dns(&c, "nas.LOCAL.", 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check_dns(&c, "nas.localnet.org", 0));
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFFLINE, unicard_net_policy_check_dns(&c, "example.com", 1));

    c = cfg_ok("internet_lan", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_DNS_NAME, unicard_net_policy_check_dns(&c, "localhost", 0));

    c = cfg_ok("custom", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check_dns(&c, "localhost", 0));
    c = cfg_ok("all", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OK, unicard_net_policy_check_dns(&c, "nas.local", 0));
    c = cfg_ok("loopback", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_DNS_PROFILE, unicard_net_policy_check_dns(&c, "example.com", 0));
    c = cfg_ok("off", "", "");
    TEST_ASSERT_EQUAL_INT(UNICARD_NET_POLICY_OFF, unicard_net_policy_check_dns(&c, "example.com", 0));
}


/**
 * @brief Token bucket: špička, doplnění časem, strop, čas zpět.
 */
void test_bucket(void)
{
    st_UNICARD_NET_BUCKET b;
    unicard_net_bucket_init(&b, 60, 8);
    gint64 t = 1000000000;
    for (int i = 0; i < 8; i++) TEST_ASSERT_EQUAL_INT(1, unicard_net_bucket_take(&b, t));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_bucket_take(&b, t));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_bucket_take(&b, t + 999000));     /* 0,999 s: ještě ne */
    TEST_ASSERT_EQUAL_INT(1, unicard_net_bucket_take(&b, t + 1000000));    /* 1 s = 1 pokus */
    TEST_ASSERT_EQUAL_INT(0, unicard_net_bucket_take(&b, t + 1000000));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_bucket_take(&b, t + 500000));     /* čas zpět nic nedoplní */
    TEST_ASSERT_EQUAL_INT(1, unicard_net_bucket_take(&b, t + 2000000));
    /* hodina klidu: jen špička, ne 3600 */
    t += (gint64) 3600 * 1000000;
    int n = 0;
    while (unicard_net_bucket_take(&b, t)) n++;
    TEST_ASSERT_EQUAL_INT(8, n);

    unicard_net_bucket_init(&b, 30, 4);
    t = 5;
    for (int i = 0; i < 4; i++) TEST_ASSERT_EQUAL_INT(1, unicard_net_bucket_take(&b, t));
    TEST_ASSERT_EQUAL_INT(0, unicard_net_bucket_take(&b, t + 1999999));
    TEST_ASSERT_EQUAL_INT(1, unicard_net_bucket_take(&b, t + 2000000));    /* 30 za minutu = 1 za 2 s */
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_profiles);
    RUN_TEST(test_rules_parse_valid);
    RUN_TEST(test_rules_parse_invalid);
    RUN_TEST(test_addr_class);
    RUN_TEST(test_check_profiles);
    RUN_TEST(test_check_order);
    RUN_TEST(test_check_dns);
    RUN_TEST(test_bucket);
    int result = UNITY_END();

    mztest_teardown();
    return result;
}
