/**
 * @file unicard_net_policy.c
 * @brief Pravidla sítě karty Unicard: rozbor nastavení, třídy adres, rozhodnutí, token bucket.
 *
 * Rozsahy adres podle registru IANA IPv4 Special-Purpose Address Registry
 * (https://www.iana.org/assignments/iana-ipv4-special-registry/, ověřeno
 * 2026-12-04, stav registru 2025-10-09) a multicast 224.0.0.0 až
 * 239.255.255.255 podle registru IANA IPv4 Multicast Address Space (RFC 1112).
 * Služby metadat cloudu podle dokumentace poskytovatelů (ověřeno 2026-12-04):
 * AWS EC2 Instance Metadata 169.254.169.254, AWS ECS container credentials
 * 169.254.170.2, Alibaba Cloud ECS metadata 100.100.100.200, Azure platform
 * 168.63.129.16. Výběr profilů a pořadí vyhodnocení: plans/E17-sit-pravidla.md.
 *
 * Licence: GPLv3
 */

#include <string.h>
#include <stdlib.h>

#include "unicard_net_policy.h"


/** @brief Jména profilů v INI, index = en_UNICARD_NET_PROFILE. */
static const char *const s_profile_names[UNICARD_NET_PROFILE_COUNT] = {
    [UNICARD_NET_PROFILE_INTERNET] = "internet",
    [UNICARD_NET_PROFILE_INTERNET_LAN] = "internet_lan",
    [UNICARD_NET_PROFILE_CUSTOM] = "custom",
    [UNICARD_NET_PROFILE_LOOPBACK] = "loopback",
    [UNICARD_NET_PROFILE_ALL] = "all",
    [UNICARD_NET_PROFILE_OFF] = "off",
};


/**
 * @brief Rozsah adres IPv4 s třídou.
 *
 * Invariant: `net & ~mask` = 0.
 */
typedef struct st_UNET_RANGE {
    uint32_t net;                       /**< Síť. */
    uint32_t mask;                      /**< Maska. */
    en_UNICARD_NET_ADDR_CLASS cls;      /**< Třída. */
} st_UNET_RANGE;

/** @brief Maska prefixu @p p (0 až 32). */
#define UNET_MASK(p) ( ( p ) ? ( 0xFFFFFFFFu << ( 32 - ( p ) ) ) : 0u )
/** @brief Adresa a.b.c.d v hostitelském pořadí bajtů. */
#define UNET_IP(a, b, c, d) ( ( (uint32_t) ( a ) << 24 ) | ( (uint32_t) ( b ) << 16 ) | ( (uint32_t) ( c ) << 8 ) | (uint32_t) ( d ) )

/**
 * @brief Služby metadat cloudu (pevný zákaz i před profilem `all`).
 *
 * Kontrolují se před rozsahy (leží uvnitř 169.254.0.0/16 a 100.64.0.0/10).
 */
static const uint32_t s_metadata_ips[] = {
    UNET_IP ( 169, 254, 169, 254 ),     /* AWS EC2 Instance Metadata Service */
    UNET_IP ( 169, 254, 170, 2 ),       /* AWS ECS container credentials */
    UNET_IP ( 100, 100, 100, 200 ),     /* Alibaba Cloud ECS instance metadata */
    UNET_IP ( 168, 63, 129, 16 ),       /* Azure platform services (WireServer) */
};

/** @brief Rozsahy podle registru IANA (oddíl 3 plánu E17). */
static const st_UNET_RANGE s_ranges[] = {
    { UNET_IP ( 0, 0, 0, 0 ), UNET_MASK ( 8 ), UNICARD_NET_ADDR_INVALID },           /* "This network", RFC 791 */
    { UNET_IP ( 224, 0, 0, 0 ), UNET_MASK ( 4 ), UNICARD_NET_ADDR_INVALID },         /* multicast, RFC 1112 */
    { UNET_IP ( 240, 0, 0, 0 ), UNET_MASK ( 4 ), UNICARD_NET_ADDR_INVALID },         /* Reserved (i 255.255.255.255) */
    { UNET_IP ( 192, 0, 2, 0 ), UNET_MASK ( 24 ), UNICARD_NET_ADDR_DOCUMENTATION },  /* TEST-NET-1, RFC 5737 */
    { UNET_IP ( 198, 51, 100, 0 ), UNET_MASK ( 24 ), UNICARD_NET_ADDR_DOCUMENTATION }, /* TEST-NET-2, RFC 5737 */
    { UNET_IP ( 203, 0, 113, 0 ), UNET_MASK ( 24 ), UNICARD_NET_ADDR_DOCUMENTATION }, /* TEST-NET-3, RFC 5737 */
    { UNET_IP ( 127, 0, 0, 0 ), UNET_MASK ( 8 ), UNICARD_NET_ADDR_LOOPBACK },        /* Loopback, RFC 1122 */
    { UNET_IP ( 10, 0, 0, 0 ), UNET_MASK ( 8 ), UNICARD_NET_ADDR_PRIVATE },          /* RFC 1918 */
    { UNET_IP ( 172, 16, 0, 0 ), UNET_MASK ( 12 ), UNICARD_NET_ADDR_PRIVATE },       /* RFC 1918 */
    { UNET_IP ( 192, 168, 0, 0 ), UNET_MASK ( 16 ), UNICARD_NET_ADDR_PRIVATE },      /* RFC 1918 */
    { UNET_IP ( 100, 64, 0, 0 ), UNET_MASK ( 10 ), UNICARD_NET_ADDR_SPECIAL },       /* Shared Address Space, RFC 6598 */
    { UNET_IP ( 169, 254, 0, 0 ), UNET_MASK ( 16 ), UNICARD_NET_ADDR_SPECIAL },      /* Link Local, RFC 3927 */
    { UNET_IP ( 198, 18, 0, 0 ), UNET_MASK ( 15 ), UNICARD_NET_ADDR_SPECIAL },       /* Benchmarking, RFC 2544 */
};


int unicard_net_policy_parse_ipv4 ( const char *text, uint32_t *ip ) {
    if ( !text ) return 0;
    uint32_t out = 0;
    const char *p = text;
    for ( int part = 0; part < 4; part++ ) {
        if ( ( *p < '0' ) || ( *p > '9' ) ) return 0;
        /* úvodní nula jen u samotné 0 (jinak by šlo o osmičkový zápis inet_aton) */
        if ( ( p[0] == '0' ) && ( p[1] >= '0' ) && ( p[1] <= '9' ) ) return 0;
        unsigned v = 0;
        int digits = 0;
        while ( ( *p >= '0' ) && ( *p <= '9' ) ) {
            v = v * 10 + (unsigned) ( *p - '0' );
            if ( ++digits > 3 ) return 0;
            p++;
        };
        if ( v > 255 ) return 0;
        out = ( out << 8 ) | v;
        if ( part < 3 ) {
            if ( *p != '.' ) return 0;
            p++;
        };
    };
    if ( *p != '\0' ) return 0;
    if ( ip ) *ip = out;
    return 1;
}


const char *unicard_net_profile_name ( en_UNICARD_NET_PROFILE p ) {
    if ( ( (int) p < 0 ) || ( p >= UNICARD_NET_PROFILE_COUNT ) ) return "?";
    return s_profile_names[p];
}


/**
 * @brief Kopie textu bez mezer na začátku a konci.
 * @param s Text (NULL = prázdný).
 * @return Nový řetězec (g_free).
 */
static char *unet_trimmed ( const char *s ) {
    char *t = g_strdup ( s ? s : "" );
    return g_strstrip ( t );
}


int unicard_net_profile_parse ( const char *text, en_UNICARD_NET_PROFILE *out ) {
    char *t = unet_trimmed ( text );
    int res = -1;
    if ( t[0] == '\0' ) {
        *out = UNICARD_NET_PROFILE_DEFAULT;
        res = 0;
    } else {
        for ( int i = 0; i < UNICARD_NET_PROFILE_COUNT; i++ ) {
            if ( strcmp ( t, s_profile_names[i] ) == 0 ) {
                *out = (en_UNICARD_NET_PROFILE) i;
                res = 0;
                break;
            };
        };
    };
    g_free ( t );
    return res;
}


/**
 * @brief Přísně rozebere desítkové číslo bez znaménka a bez úvodních nul (kromě samotné 0).
 * @param s Text.
 * @param max Nejvyšší povolená hodnota.
 * @param[out] out Hodnota.
 * @return 0 = platné, -1 = chyba.
 */
static int unet_parse_uint ( const char *s, unsigned max, unsigned *out ) {
    if ( !s || !s[0] ) return -1;
    if ( ( s[0] == '0' ) && s[1] ) return -1;
    unsigned v = 0;
    for ( const char *p = s; *p; p++ ) {
        if ( ( *p < '0' ) || ( *p > '9' ) ) return -1;
        v = v * 10u + (unsigned) ( *p - '0' );
        if ( v > max ) return -1;
    };
    *out = v;
    return 0;
}


/**
 * @brief Rozebere jednu položku `cíl:port`.
 * @param item Položka bez okolních mezer.
 * @param[out] r Pravidlo.
 * @return NULL = platné, jinak statický popis chyby anglicky.
 */
static const char *unet_rule_parse ( const char *item, st_UNICARD_NET_RULE *r ) {
    const char *colon = strrchr ( item, ':' );
    if ( !colon ) return "expected target:port";
    char *target = g_strndup ( item, (gsize) ( colon - item ) );
    const char *port = colon + 1;
    const char *res = NULL;
    memset ( r, 0, sizeof ( *r ) );

    g_strstrip ( target );
    if ( strcmp ( target, "public" ) == 0 ) {
        r->is_public = 1;
    } else {
        char *slash = strchr ( target, '/' );
        unsigned prefix = 32;
        if ( slash ) {
            *slash = '\0';
            if ( unet_parse_uint ( slash + 1, 32, &prefix ) != 0 ) res = "invalid prefix (expected 0 to 32)";
        };
        uint32_t ip = 0;
        if ( !res && !unicard_net_policy_parse_ipv4 ( target, &ip ) ) res = "invalid IPv4 address (names are not allowed)";
        if ( !res ) {
            uint32_t mask = UNET_MASK ( prefix );
            if ( ip & ~mask ) res = "host bits of the network are not zero";
            r->net = ip;
            r->mask = mask;
        };
    };
    g_free ( target );
    if ( res ) return res;

    char *pt = unet_trimmed ( port );
    if ( strcmp ( pt, "*" ) == 0 ) {
        r->port_lo = 1;
        r->port_hi = 65535;
    } else {
        unsigned lo = 0, hi = 0;
        char *dash = strchr ( pt, '-' );
        if ( dash ) {
            *dash = '\0';
            if ( ( unet_parse_uint ( pt, 65535, &lo ) != 0 ) || ( unet_parse_uint ( dash + 1, 65535, &hi ) != 0 ) )
                res = "invalid port range";
        } else if ( unet_parse_uint ( pt, 65535, &lo ) != 0 ) {
            res = "invalid port (expected 1 to 65535, a range or *)";
        } else {
            hi = lo;
        };
        if ( !res && ( ( lo < 1 ) || ( hi < lo ) ) ) res = "invalid port (expected 1 to 65535, a range or *)";
        r->port_lo = (uint16_t) lo;
        r->port_hi = (uint16_t) hi;
    };
    g_free ( pt );
    return res;
}


int unicard_net_rules_parse ( const char *text, st_UNICARD_NET_RULES *out, char **err ) {
    if ( err ) *err = NULL;
    out->count = 0;
    char *all = unet_trimmed ( text );
    if ( all[0] == '\0' ) {
        g_free ( all );
        return 0;
    };
    char **items = g_strsplit ( all, ",", -1 );
    g_free ( all );
    int res = 0;
    for ( int i = 0; items[i]; i++ ) {
        char *item = g_strstrip ( items[i] );
        const char *why = NULL;
        if ( item[0] == '\0' ) {
            why = "empty item";
        } else if ( out->count >= UNICARD_NET_RULES_MAX ) {
            why = "too many items (at most 64)";
        } else {
            why = unet_rule_parse ( item, &out->r[out->count] );
        };
        if ( why ) {
            if ( err ) *err = g_strdup_printf ( "invalid item '%s': %s", item, why );
            res = -1;
            break;
        };
        out->count++;
    };
    g_strfreev ( items );
    return res;
}


int unicard_net_policy_check_key ( const char *key, const char *value, char **err ) {
    st_UNICARD_NET_POLICY_CFG cfg;
    if ( err ) *err = NULL;
    if ( !key ) return -2;
    if ( !strcmp ( key, "net_profile" ) ) return unicard_net_policy_cfg_parse ( value, NULL, NULL, &cfg, err );
    if ( !strcmp ( key, "net_allow" ) ) return unicard_net_policy_cfg_parse ( NULL, value, NULL, &cfg, err );
    if ( !strcmp ( key, "net_deny" ) ) return unicard_net_policy_cfg_parse ( NULL, NULL, value, &cfg, err );
    return -2;
}


void unicard_net_policy_cfg_default ( st_UNICARD_NET_POLICY_CFG *out ) {
    memset ( out, 0, sizeof ( *out ) );
    out->profile = UNICARD_NET_PROFILE_DEFAULT;
}


int unicard_net_policy_cfg_parse ( const char *profile, const char *allow, const char *deny,
                                   st_UNICARD_NET_POLICY_CFG *out, char **err ) {
    if ( err ) *err = NULL;
    unicard_net_policy_cfg_default ( out );
    if ( unicard_net_profile_parse ( profile, &out->profile ) != 0 ) {
        if ( err ) *err = g_strdup_printf ( "[UNICARD] net_profile: unknown profile '%s' "
                                            "(expected internet, internet_lan, custom, loopback, all or off)",
                                            profile ? profile : "" );
        return -1;
    };
    char *e = NULL;
    if ( unicard_net_rules_parse ( allow, &out->allow, &e ) != 0 ) {
        if ( err ) *err = g_strdup_printf ( "[UNICARD] net_allow: %s", e );
        g_free ( e );
        return -1;
    };
    if ( unicard_net_rules_parse ( deny, &out->deny, &e ) != 0 ) {
        if ( err ) *err = g_strdup_printf ( "[UNICARD] net_deny: %s", e );
        g_free ( e );
        return -1;
    };
    return 0;
}


en_UNICARD_NET_ADDR_CLASS unicard_net_addr_class ( uint32_t ip ) {
    for ( size_t i = 0; i < G_N_ELEMENTS ( s_metadata_ips ); i++ ) {
        if ( ip == s_metadata_ips[i] ) return UNICARD_NET_ADDR_METADATA;
    };
    for ( size_t i = 0; i < G_N_ELEMENTS ( s_ranges ); i++ ) {
        if ( ( ip & s_ranges[i].mask ) == s_ranges[i].net ) return s_ranges[i].cls;
    };
    return UNICARD_NET_ADDR_PUBLIC;
}


/**
 * @brief Shoduje se cíl s některým pravidlem seznamu?
 * @param rules Seznam.
 * @param ip Cíl.
 * @param cls Třída cíle (unicard_net_addr_class()).
 * @param port Port.
 * @return 1 = shoda, 0 = ne.
 */
static int unet_rules_match ( const st_UNICARD_NET_RULES *rules, uint32_t ip, en_UNICARD_NET_ADDR_CLASS cls, uint16_t port ) {
    for ( unsigned i = 0; i < rules->count; i++ ) {
        const st_UNICARD_NET_RULE *r = &rules->r[i];
        if ( ( port < r->port_lo ) || ( port > r->port_hi ) ) continue;
        if ( r->is_public ? ( cls == UNICARD_NET_ADDR_PUBLIC ) : ( ( ip & r->mask ) == r->net ) ) return 1;
    };
    return 0;
}


/** @brief Port povolený profily `internet` a `internet_lan`. @param port Port. @return 1 ano. */
static int unet_web_port ( uint16_t port ) {
    return ( port == 80 ) || ( port == 443 );
}


en_UNICARD_NET_POLICY unicard_net_policy_check ( const st_UNICARD_NET_POLICY_CFG *cfg, uint32_t ip,
                                                 uint16_t port, int offline, int mcp_port ) {
    /* 2. profil off a strop offline */
    if ( cfg->profile == UNICARD_NET_PROFILE_OFF ) return UNICARD_NET_POLICY_OFF;
    en_UNICARD_NET_ADDR_CLASS cls = unicard_net_addr_class ( ip );
    if ( offline && ( cls != UNICARD_NET_ADDR_LOOPBACK ) ) return UNICARD_NET_POLICY_OFFLINE;
    /* 3. pevné zákazy */
    if ( cls == UNICARD_NET_ADDR_INVALID ) return UNICARD_NET_POLICY_ADDR;
    if ( cls == UNICARD_NET_ADDR_DOCUMENTATION ) return UNICARD_NET_POLICY_DOCUMENTATION;
    if ( cls == UNICARD_NET_ADDR_METADATA ) return UNICARD_NET_POLICY_METADATA;
    if ( ( port == 0 ) || ( ( mcp_port > 0 ) && ( (int) port == mcp_port ) ) ) return UNICARD_NET_POLICY_PORT;
    /* 4. a 5. vlastní pravidla */
    if ( unet_rules_match ( &cfg->deny, ip, cls, port ) ) return UNICARD_NET_POLICY_DENY;
    if ( unet_rules_match ( &cfg->allow, ip, cls, port ) ) return UNICARD_NET_POLICY_OK;
    /* 6. profil */
    switch ( cfg->profile ) {
        case UNICARD_NET_PROFILE_ALL:
            return UNICARD_NET_POLICY_OK;
        case UNICARD_NET_PROFILE_LOOPBACK:
            return ( cls == UNICARD_NET_ADDR_LOOPBACK ) ? UNICARD_NET_POLICY_OK : UNICARD_NET_POLICY_PROFILE_ADDR;
        case UNICARD_NET_PROFILE_INTERNET:
        case UNICARD_NET_PROFILE_INTERNET_LAN:
        {
            int addr_ok = ( cls == UNICARD_NET_ADDR_PUBLIC )
                || ( ( cfg->profile == UNICARD_NET_PROFILE_INTERNET_LAN ) && ( cls == UNICARD_NET_ADDR_PRIVATE ) );
            if ( !addr_ok ) return UNICARD_NET_POLICY_PROFILE_ADDR;
            return unet_web_port ( port ) ? UNICARD_NET_POLICY_OK : UNICARD_NET_POLICY_PROFILE_PORT;
        }
        default:
            return UNICARD_NET_POLICY_PROFILE_ADDR;
    };
}


en_UNICARD_NET_POLICY unicard_net_policy_check_dns ( const st_UNICARD_NET_POLICY_CFG *cfg, const char *name,
                                                     int offline ) {
    if ( cfg->profile == UNICARD_NET_PROFILE_OFF ) return UNICARD_NET_POLICY_OFF;
    if ( offline ) return UNICARD_NET_POLICY_OFFLINE;
    if ( cfg->profile == UNICARD_NET_PROFILE_LOOPBACK ) return UNICARD_NET_POLICY_DNS_PROFILE;
    if ( ( cfg->profile == UNICARD_NET_PROFILE_INTERNET ) || ( cfg->profile == UNICARD_NET_PROFILE_INTERNET_LAN ) ) {
        if ( !name ) return UNICARD_NET_POLICY_DNS_NAME;
        /* tečka na konci (absolutní jméno) se nepočítá */
        gsize len = strlen ( name );
        while ( ( len > 0 ) && ( name[len - 1] == '.' ) ) len--;
        if ( len == 0 ) return UNICARD_NET_POLICY_DNS_NAME;
        if ( !memchr ( name, '.', len ) ) return UNICARD_NET_POLICY_DNS_NAME;
        if ( ( len >= 6 ) && ( g_ascii_strncasecmp ( &name[len - 6], ".local", 6 ) == 0 ) ) return UNICARD_NET_POLICY_DNS_NAME;
    };
    return UNICARD_NET_POLICY_OK;
}


const char *unicard_net_policy_reason_name ( en_UNICARD_NET_POLICY p ) {
    switch ( p ) {
        case UNICARD_NET_POLICY_OK: return "ok";
        case UNICARD_NET_POLICY_NO_CABLE: return "no_cable";
        case UNICARD_NET_POLICY_OFF: return "off";
        case UNICARD_NET_POLICY_OFFLINE: return "offline";
        case UNICARD_NET_POLICY_ADDR: return "address";
        case UNICARD_NET_POLICY_DOCUMENTATION: return "documentation";
        case UNICARD_NET_POLICY_METADATA: return "metadata";
        case UNICARD_NET_POLICY_PORT: return "port";
        case UNICARD_NET_POLICY_DENY: return "deny_rule";
        case UNICARD_NET_POLICY_PROFILE_ADDR: return "profile_address";
        case UNICARD_NET_POLICY_PROFILE_PORT: return "profile_port";
        case UNICARD_NET_POLICY_RATE: return "rate_limit";
        case UNICARD_NET_POLICY_DNS_NAME: return "dns_name";
        case UNICARD_NET_POLICY_DNS_PROFILE: return "dns_profile";
        default: return "?";
    };
}


const char *unicard_net_policy_reason_text ( en_UNICARD_NET_POLICY p, uint32_t ip ) {
    switch ( p ) {
        case UNICARD_NET_POLICY_OK: return "allowed";
        case UNICARD_NET_POLICY_NO_CABLE: return "the network cable is unplugged";
        case UNICARD_NET_POLICY_OFF: return "network profile off";
        case UNICARD_NET_POLICY_OFFLINE: return "offline mode (MZ800EMU_UNICARD_NET)";
        case UNICARD_NET_POLICY_ADDR: return "not a unicast address";
        case UNICARD_NET_POLICY_DOCUMENTATION: return "documentation network";
        case UNICARD_NET_POLICY_METADATA: return "cloud metadata service";
        case UNICARD_NET_POLICY_PORT: return "port reserved for the emulator";
        case UNICARD_NET_POLICY_DENY: return "net_deny rule";
        case UNICARD_NET_POLICY_PROFILE_ADDR:
            switch ( unicard_net_addr_class ( ip ) ) {
                case UNICARD_NET_ADDR_LOOPBACK: return "loopback, not allowed by the profile";
                case UNICARD_NET_ADDR_PRIVATE: return "local network, not allowed by the profile";
                case UNICARD_NET_ADDR_SPECIAL: return "special address range, not allowed by the profile";
                default: return "address not allowed by the profile";
            };
        case UNICARD_NET_POLICY_PROFILE_PORT: return "port not allowed by the profile";
        case UNICARD_NET_POLICY_RATE: return "too many attempts (rate limit)";
        case UNICARD_NET_POLICY_DNS_NAME: return "single-label or .local name";
        case UNICARD_NET_POLICY_DNS_PROFILE: return "the profile does not use the system resolver";
        default: return "?";
    };
}


void unicard_net_bucket_init ( st_UNICARD_NET_BUCKET *b, unsigned per_minute, unsigned burst ) {
    if ( per_minute < 1 ) per_minute = 1;
    if ( burst < 1 ) burst = 1;
    b->cost_us = (gint64) 60 * G_USEC_PER_SEC / per_minute;
    if ( b->cost_us < 1 ) b->cost_us = 1;
    b->cap_us = b->cost_us * burst;
    b->credit_us = b->cap_us;
    b->last_us = 0;
    b->started = 0;
}


int unicard_net_bucket_take ( st_UNICARD_NET_BUCKET *b, gint64 now_us ) {
    if ( !b->started ) {
        b->started = 1;
        b->last_us = now_us;
    } else if ( now_us > b->last_us ) {
        gint64 add = now_us - b->last_us;
        b->credit_us = ( add >= b->cap_us - b->credit_us ) ? b->cap_us : b->credit_us + add;
        b->last_us = now_us;
    };
    if ( b->credit_us < b->cost_us ) return 0;
    b->credit_us -= b->cost_us;
    return 1;
}
