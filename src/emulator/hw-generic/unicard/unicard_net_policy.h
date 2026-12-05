/**
 * @file unicard_net_policy.h
 * @brief Pravidla sítě karty Unicard: profily, vlastní pravidla, třídy adres, limity četnosti.
 *
 * Čistá logika bez soketů a bez globálního stavu: rozbor nastavení z INI
 * (`[UNICARD] net_profile`, `net_allow`, `net_deny`), rozhodnutí o cíli TCP
 * (unicard_net_policy_check()), o systémovém překladu jména
 * (unicard_net_policy_check_dns()) a token bucket pro četnost pokusů.
 * Používá ji vrstva hostitele (unicard_net_host.h) pro TCP karty, cloud
 * i relay; GUI a MCP jí kontrolují zápis pravidel.
 *
 * Pořadí vyhodnocení cíle TCP (plans/E17-sit-pravidla.md oddíl 3):
 * profil `off`, strop režimu offline (jen 127.0.0.0/8), pevné zákazy
 * (adresy 0/8, 224/4, 240/4, dokumentační sítě, služby metadat cloudu,
 * port 0 a port MCP), `net_deny`, `net_allow`, profil. Kabel a limity
 * četnosti řeší vrstva hostitele (kabel před, limity za tímto rozhodnutím).
 *
 * Vlákna: funkce jsou čisté (bez sdíleného stavu), smí je volat kterékoli vlákno.
 *
 * Licence: GPLv3
 */

#ifndef UNICARD_NET_POLICY_H
#define UNICARD_NET_POLICY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <glib.h>

    /**
     * @brief Profil sítě (`[UNICARD] net_profile`).
     */
    typedef enum en_UNICARD_NET_PROFILE {
        UNICARD_NET_PROFILE_INTERNET = 0,  /**< `internet` (výchozí): veřejné IPv4, TCP porty 80 a 443. */
        UNICARD_NET_PROFILE_INTERNET_LAN,  /**< `internet_lan`: navíc soukromé sítě RFC 1918, porty 80 a 443. */
        UNICARD_NET_PROFILE_CUSTOM,        /**< `custom`: jen dvojice z `net_allow`. */
        UNICARD_NET_PROFILE_LOOPBACK,      /**< `loopback`: jen 127.0.0.0/8, všechny porty, bez systémového překladu jmen. */
        UNICARD_NET_PROFILE_ALL,           /**< `all`: vše kromě pevných zákazů a `net_deny`. */
        UNICARD_NET_PROFILE_OFF,           /**< `off`: žádné živé spojení ani překlad jmen. */
        UNICARD_NET_PROFILE_COUNT          /**< Počet profilů (není profil). */
    } en_UNICARD_NET_PROFILE;

    /** @brief Výchozí profil (INI bez `net_profile`). */
#define UNICARD_NET_PROFILE_DEFAULT UNICARD_NET_PROFILE_INTERNET

    /** @brief Nejvíc položek v jednom seznamu pravidel (`net_allow` nebo `net_deny`). */
#define UNICARD_NET_RULES_MAX 64

    /**
     * @brief Jedno pravidlo `cíl:port`.
     *
     * Invariant: `is_public` 1 => `net` a `mask` 0; jinak `net & ~mask` = 0
     * (hostitelské bity nulové); 1 <= `port_lo` <= `port_hi` <= 65535.
     */
    typedef struct st_UNICARD_NET_RULE {
        uint8_t is_public;  /**< 1 = cíl `public` (veřejné adresy podle profilu `internet`). */
        uint32_t net;       /**< Síť IPv4 (hostitelské pořadí bajtů). */
        uint32_t mask;      /**< Maska sítě (prefix 0 = 0, 32 = FFFFFFFFh). */
        uint16_t port_lo;   /**< Nejnižší port (včetně). */
        uint16_t port_hi;   /**< Nejvyšší port (včetně). */
    } st_UNICARD_NET_RULE;

    /** @brief Seznam pravidel (`count` <= UNICARD_NET_RULES_MAX). */
    typedef struct st_UNICARD_NET_RULES {
        unsigned count;                             /**< Počet platných položek. */
        st_UNICARD_NET_RULE r[UNICARD_NET_RULES_MAX]; /**< Pravidla v pořadí zápisu. */
    } st_UNICARD_NET_RULES;

    /**
     * @brief Účinná konfigurace pravidel sítě (výsledek unicard_net_policy_cfg_parse()).
     *
     * Hodnotová struktura bez ukazatelů: kopíruje se přiřazením.
     */
    typedef struct st_UNICARD_NET_POLICY_CFG {
        en_UNICARD_NET_PROFILE profile; /**< Profil. */
        st_UNICARD_NET_RULES allow;     /**< `net_allow`. */
        st_UNICARD_NET_RULES deny;      /**< `net_deny`. */
    } st_UNICARD_NET_POLICY_CFG;

    /**
     * @brief Třída adresy IPv4 pro pravidla.
     */
    typedef enum en_UNICARD_NET_ADDR_CLASS {
        UNICARD_NET_ADDR_PUBLIC = 0,    /**< Žádná z tříd níže. */
        UNICARD_NET_ADDR_INVALID,       /**< 0.0.0.0/8, 224.0.0.0/4 (multicast), 240.0.0.0/4 (i 255.255.255.255): pevný zákaz. */
        UNICARD_NET_ADDR_DOCUMENTATION, /**< 192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24 (RFC 5737): pevný zákaz. */
        UNICARD_NET_ADDR_METADATA,      /**< Služby metadat cloudu (tabulka v unicard_net_policy.c): pevný zákaz. */
        UNICARD_NET_ADDR_LOOPBACK,      /**< 127.0.0.0/8. */
        UNICARD_NET_ADDR_PRIVATE,       /**< RFC 1918: 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16. */
        UNICARD_NET_ADDR_SPECIAL        /**< 100.64.0.0/10, 169.254.0.0/16, 198.18.0.0/15 (jen výjimkou nebo `all`). */
    } en_UNICARD_NET_ADDR_CLASS;

    /**
     * @brief Výsledek kontroly cíle nebo překladu jména.
     *
     * Kromě UNICARD_NET_POLICY_OK jde vždy o zákaz; vrstva hostitele ho
     * programu na MZ ohlásí jako UNICARD_NET_FAIL_BLOCKED (TCP) nebo DNS_FAIL.
     */
    typedef enum en_UNICARD_NET_POLICY {
        UNICARD_NET_POLICY_OK = 0,          /**< Povoleno. */
        UNICARD_NET_POLICY_NO_CABLE,        /**< Kabel vytažený (vrstva hostitele). */
        UNICARD_NET_POLICY_OFF,             /**< Profil `off`. */
        UNICARD_NET_POLICY_OFFLINE,         /**< Režim offline (`MZ800EMU_UNICARD_NET=offline`): jen 127.0.0.0/8, bez systémového resolveru. */
        UNICARD_NET_POLICY_ADDR,            /**< Pevný zákaz: adresa není použitelný cíl unicast (UNICARD_NET_ADDR_INVALID). */
        UNICARD_NET_POLICY_DOCUMENTATION,   /**< Pevný zákaz: dokumentační síť. */
        UNICARD_NET_POLICY_METADATA,        /**< Pevný zákaz: služba metadat cloudu. */
        UNICARD_NET_POLICY_PORT,            /**< Pevný zákaz: port 0 nebo port MCP tohoto procesu. */
        UNICARD_NET_POLICY_DENY,            /**< Shoda s `net_deny`. */
        UNICARD_NET_POLICY_PROFILE_ADDR,    /**< Adresa mimo profil a mimo `net_allow`. */
        UNICARD_NET_POLICY_PROFILE_PORT,    /**< Adresa v profilu, port mimo profil a mimo `net_allow`. */
        UNICARD_NET_POLICY_RATE,            /**< Vyčerpaný limit četnosti pokusů (vrstva hostitele). */
        UNICARD_NET_POLICY_DNS_NAME,        /**< Jméno jednosložkové nebo v `.local` (profily `internet` a `internet_lan`). */
        UNICARD_NET_POLICY_DNS_PROFILE      /**< Profil bez systémového resolveru (`loopback`). */
    } en_UNICARD_NET_POLICY;

    /**
     * @brief Převede text `a.b.c.d` (desítkově, bez úvodních nul kromě samotné 0) na adresu IPv4.
     *
     * Sdílí ho vrstva hostitele (unicard_net_host_parse_ipv4()) i rozbor pravidel.
     * @param text Text adresy (NULL = neplatný).
     * @param ip Výstup: adresa v pořadí hostitele (smí být NULL).
     * @return 1 = platná adresa, 0 = ne.
     */
    extern int unicard_net_policy_parse_ipv4 ( const char *text, uint32_t *ip );

    /**
     * @brief Jméno profilu v INI.
     * @param p Profil.
     * @return Statický řetězec (`internet`, ...), u neplatné hodnoty `?`.
     */
    extern const char *unicard_net_profile_name ( en_UNICARD_NET_PROFILE p );

    /**
     * @brief Rozebere jméno profilu (mezery kolem se ignorují, velikost písmen musí sedět).
     * @param text Text z INI (NULL nebo prázdný = výchozí profil).
     * @param[out] out Profil.
     * @return 0 = platné, -1 = neznámé jméno (`out` beze změny).
     */
    extern int unicard_net_profile_parse ( const char *text, en_UNICARD_NET_PROFILE *out );

    /**
     * @brief Rozebere seznam pravidel `cíl:port, ...`.
     *
     * Cíl: IPv4 (přísný desítkový zápis), IPv4/prefix (0 až 32, hostitelské
     * bity nulové) nebo `public`. Port: 1 až 65535, interval `a-b` (a <= b)
     * nebo `*`. Položky oddělené čárkou, mezery kolem položek povolené,
     * prázdný text = žádné pravidlo, prázdná položka je chyba.
     * @param text Text (NULL = prázdný).
     * @param[out] out Pravidla (při chybě obsah nedefinovaný).
     * @param[out] err Při chybě nový text anglicky s chybnou položkou (g_free); smí být NULL.
     * @return 0 = platné, -1 = chyba.
     */
    extern int unicard_net_rules_parse ( const char *text, st_UNICARD_NET_RULES *out, char **err );

    /**
     * @brief Rozebere celou konfiguraci (profil a oba seznamy) najednou.
     *
     * Chyba kteréhokoli klíče = chyba celku; text chyby jmenuje klíč INI
     * (`[UNICARD] net_profile` ...) a položku.
     * @param profile Text `net_profile`.
     * @param allow Text `net_allow`.
     * @param deny Text `net_deny`.
     * @param[out] out Konfigurace (při chybě obsah nedefinovaný).
     * @param[out] err Při chybě nový text anglicky (g_free); smí být NULL.
     * @return 0 = platné, -1 = chyba.
     */
    extern int unicard_net_policy_cfg_parse ( const char *profile, const char *allow, const char *deny,
                                              st_UNICARD_NET_POLICY_CFG *out, char **err );

    /**
     * @brief Ověří hodnotu jednoho klíče INI pravidel sítě (GUI, MCP před zápisem).
     * @param key Jméno prvku v sekci `[UNICARD]`: `net_profile`, `net_allow` nebo `net_deny`.
     * @param value Nová hodnota (NULL = prázdná).
     * @param[out] err Při chybě nový text anglicky se jménem klíče a položkou (g_free); smí být NULL.
     * @return 0 = platné, -1 = neplatná hodnota, -2 = klíč nepatří k pravidlům sítě.
     */
    extern int unicard_net_policy_check_key ( const char *key, const char *value, char **err );

    /**
     * @brief Výchozí konfigurace (profil `internet`, prázdné seznamy).
     * @param[out] out Konfigurace.
     */
    extern void unicard_net_policy_cfg_default ( st_UNICARD_NET_POLICY_CFG *out );

    /**
     * @brief Třída adresy IPv4.
     * @param ip Adresa (hostitelské pořadí bajtů).
     * @return Třída (služby metadat mají přednost před nadřazeným rozsahem).
     */
    extern en_UNICARD_NET_ADDR_CLASS unicard_net_addr_class ( uint32_t ip );

    /**
     * @brief Rozhodne o cíli TCP (bez kabelu a limitů četnosti).
     * @param cfg Konfigurace.
     * @param ip Cíl (hostitelské pořadí bajtů).
     * @param port Port cíle.
     * @param offline 1 = režim offline (strop 127.0.0.0/8).
     * @param mcp_port Port MCP tohoto procesu (0 = žádný), zakázaný na každé adrese.
     * @return UNICARD_NET_POLICY_OK nebo důvod zákazu.
     */
    extern en_UNICARD_NET_POLICY unicard_net_policy_check ( const st_UNICARD_NET_POLICY_CFG *cfg, uint32_t ip,
                                                            uint16_t port, int offline, int mcp_port );

    /**
     * @brief Smí jméno k systémovému resolveru hostitele?
     *
     * Volá se až po textu adresy a testovací tabulce jmen (ty síť nepoužijí).
     * Profil `off` = UNICARD_NET_POLICY_OFF, offline = UNICARD_NET_POLICY_OFFLINE,
     * `loopback` = UNICARD_NET_POLICY_DNS_PROFILE; v `internet`
     * a `internet_lan` jednosložkové jméno nebo jméno v `.local`
     * (i s tečkou na konci) = UNICARD_NET_POLICY_DNS_NAME.
     * @param cfg Konfigurace.
     * @param name Jméno.
     * @param offline 1 = režim offline.
     * @return UNICARD_NET_POLICY_OK nebo důvod zákazu.
     */
    extern en_UNICARD_NET_POLICY unicard_net_policy_check_dns ( const st_UNICARD_NET_POLICY_CFG *cfg, const char *name,
                                                                int offline );

    /**
     * @brief Stabilní klíčové slovo důvodu (MCP, log), anglicky.
     * @param p Výsledek kontroly.
     * @return Statický řetězec (`ok`, `no_cable`, `off`, `offline`, `address`, ...).
     */
    extern const char *unicard_net_policy_reason_name ( en_UNICARD_NET_POLICY p );

    /**
     * @brief Krátký popis důvodu pro hlášení (anglicky, nepřekládá se - log a MCP).
     * @param p Výsledek kontroly.
     * @param ip Cíl (pro třídu adresy u zákazu profilem), 0 u DNS.
     * @return Statický řetězec.
     */
    extern const char *unicard_net_policy_reason_text ( en_UNICARD_NET_POLICY p, uint32_t ip );

    /**
     * @brief Token bucket pro četnost pokusů (monotónní čas v us dodává volající).
     *
     * Rozpočet se vede celočíselně v mikrosekundách (jeden pokus stojí
     * `cost_us`), aby doplnění nezáviselo na zaokrouhlení.
     * Invariant: 0 <= `credit_us` <= `cap_us` = špička * `cost_us`;
     * `last_us` = čas posledního doplnění.
     */
    typedef struct st_UNICARD_NET_BUCKET {
        gint64 credit_us;   /**< Naspořený čas (pokusů = credit_us / cost_us). */
        gint64 cost_us;     /**< Cena jednoho pokusu (60 s / pokusů za minutu). */
        gint64 cap_us;      /**< Strop rozpočtu (špička * cost_us). */
        gint64 last_us;     /**< Čas posledního doplnění. */
        int started;        /**< 0 = první unicard_net_bucket_take() nastaví `last_us`. */
    } st_UNICARD_NET_BUCKET;

    /**
     * @brief Nastaví bucket (plný).
     * @param b Bucket.
     * @param per_minute Pokusů za minutu (1 až 60000000).
     * @param burst Špička (počet pokusů hned za sebou, >= 1).
     */
    extern void unicard_net_bucket_init ( st_UNICARD_NET_BUCKET *b, unsigned per_minute, unsigned burst );

    /**
     * @brief Odebere jeden pokus.
     * @param b Bucket.
     * @param now_us Monotónní čas v us (g_get_monotonic_time(), v testech injektovaný).
     * @return 1 = pokus povolen, 0 = limit vyčerpán (nic se neodebere).
     */
    extern int unicard_net_bucket_take ( st_UNICARD_NET_BUCKET *b, gint64 now_us );

#ifdef __cplusplus
}
#endif

#endif /* UNICARD_NET_POLICY_H */
