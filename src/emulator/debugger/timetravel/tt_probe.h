/**
 * @file   tt_probe.h
 * @brief  Hledače zpětných příkazů: zpětný Step Over, Step Out a Run to Cursor.
 *
 * Hledač je čistý stavový automat bez přístupu k emulátoru. Dostává proud
 * hranic mezi kroky (číslo kroku, čas, PC, SP, slovo na adrese SP, čítač
 * přijatých přerušení a první bajty instrukce na PC) po úsecích osy:
 * nejdřív úsek končící výchozím bodem `now`, pak starší úseky. Uvnitř úseku
 * jdou hranice vpřed; úsek končí hranicí `end` (u prvního úseku `now`,
 * u staršího první hranice novějšího úseku). Po každém úseku hledač řekne,
 * zda kandidáta našel, zda potřebuje starší úsek, nebo zda kandidát
 * existovat nemůže.
 *
 * Pravidla (S = SP ve výchozím bodě, P = PC ve výchozím bodě; krok z hranice
 * B je instrukce na B, případně i s přijetím přerušení):
 *
 * - **addr:** poslední hranice před `now` s PC == adresa.
 * - **out:** poslední událost typu volání (CALL nebo RST, který proběhl,
 *   přijetí přerušení) se slotem návratové adresy >= S, po které žádná
 *   hranice až do `now` neměla SP > slot. Kandidát je hranice B, z níž
 *   krok volání vyšel (u přerušení hranice přerušené instrukce).
 * - **over:** podle posledního kroku `prev -> now`:
 *   - návrat (RET, RET cc, RETI, RETN, který proběhl: SP vzrostl o 2 a P je
 *     slovo, které leželo na SP v `prev`): poslední událost volání, která
 *     uložila P do slotu S - 2, po níž žádná hranice až do `prev` neměla
 *     SP > S - 2;
 *   - `prev` je DJNZ na P - 2 nebo opakující se bloková instrukce ED na
 *     P - 2 (LDIR, LDDR, CPIR, CPDR, INIR, INDR, OTIR, OTDR): nejstarší
 *     hranice téže instrukce se SP == S v souvislé řadě hranic, která do
 *     `prev` vede (DJNZ: hranice se SP == S v rozsahu smyčky, nebo hlubší
 *     SP; bloková instrukce: hranice téže instrukce se SP == S, nebo hlubší
 *     SP). Zrcadlo dopředného Step Over, který jede na adresu za instrukcí;
 *   - jinak `prev` (obyčejný krok zpět).
 *
 * Program, který přepíná zásobníky nebo upravuje návratové adresy, pravidla
 * obelstí; řízení operace proto má mez a výsledek nese příznaky.
 *
 * Vlákna: jedna instance patří jednomu volajícímu (emu vlákno); funkce
 * nejsou reentrantní pro tutéž instanci.
 *
 * Návrh: emu-experiments step-back, plans/ARCHITEKTURA.md 6.3 a plans/E4-finders.md.
 */

#ifndef TT_PROBE_H
#define TT_PROBE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Hranice mezi kroky, jak ji vidí hledač. */
    typedef struct st_TT_BOUNDARY
    {
        uint64_t step;       /**< Číslo kroku (g_mzarch_main.step_count). */
        uint64_t ticks;      /**< Čas GDG hranice. */
        uint32_t acks;       /**< Čítač přijatých přerušení (g_mzarch_main.int_ack_count). */
        uint16_t pc;         /**< PC = adresa instrukce, která se z hranice provede. */
        uint16_t sp;         /**< SP na hranici. */
        uint16_t word_at_sp; /**< Slovo v paměti na adrese SP (little endian), čteno bez vedlejších efektů. */
        uint8_t op[4];       /**< První čtyři bajty instrukce na PC (bez vedlejších efektů). */
    } st_TT_BOUNDARY;

    /** @brief Druh hledače. */
    typedef enum en_TT_PROBE_KIND
    {
        TT_PROBE_ADDR = 0, /**< Zpětný Run to Cursor: poslední průchod adresou. */
        TT_PROBE_OVER,     /**< Zpětný Step Over. */
        TT_PROBE_OUT       /**< Zpětný Step Out. */
    } en_TT_PROBE_KIND;

    /** @brief Výsledek po úseku (tt_probe_segment_end()). */
    typedef enum en_TT_PROBE_RESULT
    {
        TT_PROBE_CONTINUE = 0, /**< Kandidát zatím není; potřeba starší úsek. */
        TT_PROBE_FOUND,        /**< Kandidát nalezen (tt_probe_candidate()). */
        TT_PROBE_NONE          /**< Kandidát existovat nemůže (rámec opuštěn); u over platí `prev`. */
    } en_TT_PROBE_RESULT;

    /** @brief Příznaky výsledku (bity). */
#define TT_PROBE_F_OVER_CALL       0x01u /**< over: přeskočeno volání (návrat z podprogramu). */
#define TT_PROBE_F_SKIPPED_INT     0x02u /**< over nebo out: rámec bylo přijetí přerušení (přistání před přerušenou instrukcí). */
#define TT_PROBE_F_SERIES          0x04u /**< over: přeskočena řada kroků DJNZ nebo blokové instrukce. */
#define TT_PROBE_F_PLAIN           0x08u /**< over: poslední krok nebyl návrat ani konec řady, kandidát je `prev`. */
#define TT_PROBE_F_STACK_OVERFLOW  0x10u /**< Zásobník událostí volání přetekl, nejstarší události zahozeny. */

    /** @brief Kapacita zásobníku událostí volání v jednom úseku. */
#define TT_PROBE_STACK_MAX 16384u

    /** @brief Událost typu volání (interní pro hledač). */
    typedef struct st_TT_CALL_EVENT
    {
        uint64_t step;  /**< Hranice, z níž krok volání vyšel. */
        uint16_t slot;  /**< Adresa slotu návratové adresy. */
        uint16_t word;  /**< Uložená návratová adresa. */
        bool is_int;    /**< Přijetí přerušení (jinak CALL / RST). */
    } st_TT_CALL_EVENT;

    /** @brief Sledování souvislé řady (DJNZ nebo bloková instrukce) v úseku (interní). */
    typedef struct st_TT_SERIES
    {
        bool active;          /**< Řada se sleduje (instrukce na P - 2 tohoto druhu). */
        uint16_t addr;        /**< Adresa instrukce. */
        uint16_t lo;          /**< DJNZ: nejnižší adresa smyčky; blok: addr. */
        uint16_t hi;          /**< DJNZ: addr; blok: addr. */
        bool open;            /**< Poslední hranice úseku leží v řadě. */
        bool broken;          /**< V úseku byla hranice mimo řadu. */
        bool have_first;      /**< Řada v úseku má kvalifikující hranici. */
        uint64_t first_step;  /**< Nejstarší kvalifikující hranice otevřené řady v úseku. */
        bool have_carry;      /**< Novější úseky už mají kvalifikující hranici řady. */
        uint64_t carry_step;  /**< Nejstarší kvalifikující hranice řady v novějších úsecích. */
    } st_TT_SERIES;

    /** @brief Režim hledače over po prvním úseku. */
    typedef enum en_TT_OVER_MODE
    {
        TT_OVER_UNDECIDED = 0, /**< První úsek ještě neskončil. */
        TT_OVER_RET,           /**< Poslední krok byl návrat: hledá se volání. */
        TT_OVER_DJNZ,          /**< Konec řady DJNZ. */
        TT_OVER_BLOCK,         /**< Konec řady blokové instrukce. */
        TT_OVER_PLAIN          /**< Obyčejný krok zpět. */
    } en_TT_OVER_MODE;

    /**
     * @brief Stav hledače.
     *
     * Invarianty: `stack_len` <= TT_PROBE_STACK_MAX; zásobník obsahuje jen
     * události aktuálního úseku, seřazené podle kroku, a žádná nemá slot
     * menší než SP poslední zpracované hranice.
     * Vlastnictví: `stack` alokuje tt_probe_init() a uvolní tt_probe_free().
     */
    typedef struct st_TT_PROBE
    {
        en_TT_PROBE_KIND kind;    /**< Druh. */
        st_TT_BOUNDARY now;       /**< Výchozí bod. */
        uint16_t addr;            /**< addr: hledaná adresa. */
        bool first_segment;       /**< Zpracovává se první úsek. */
        bool have_last;           /**< `last` je platná hranice tohoto úseku. */
        st_TT_BOUNDARY last;      /**< Poslední zpracovaná hranice úseku. */
        bool have_seg_first;      /**< `seg_first` je platná. */
        st_TT_BOUNDARY seg_first; /**< První hranice úseku (konec staršího úseku). */
        bool have_prev;           /**< `prev` je platná (po prvním úseku). */
        st_TT_BOUNDARY prev;      /**< Hranice před `now`. */
        uint16_t seg_maxsp;       /**< Nejvyšší SP hranic úseku (bez `end`). */
        bool have_seg_maxsp;      /**< `seg_maxsp` platí. */
        uint32_t newer_maxsp;     /**< Nejvyšší SP hranic novějších úseků (0 = žádná). */
        st_TT_CALL_EVENT *stack;  /**< Zásobník událostí volání úseku. */
        uint32_t stack_len;       /**< Počet událostí. */
        bool have_addr_match;     /**< addr: úsek má shodu. */
        uint64_t addr_match;      /**< addr: poslední shoda v úseku. */
        en_TT_OVER_MODE over_mode; /**< over: režim. */
        st_TT_SERIES djnz;        /**< over: řada DJNZ (instrukce na P - 2). */
        st_TT_SERIES block;       /**< over: řada blokové instrukce (na P - 2). */
        uint64_t candidate;       /**< Kandidát (TT_PROBE_FOUND). */
        unsigned flags;           /**< Příznaky (TT_PROBE_F_*). */
    } st_TT_PROBE;

    /**
     * @brief Připraví hledač.
     *
     * @param p     Stav (přepíše se).
     * @param kind  Druh.
     * @param now   Výchozí bod (hranice, v níž je stroj).
     * @param addr  Hledaná adresa (jen TT_PROBE_ADDR).
     * @param mem_at_p_minus2 Dva bajty paměti na P - 2 a P - 1 (over: rozpoznání
     *              DJNZ s posunem skoku a blokové instrukce ED před P), jinak
     *              smí být NULL.
     * @return false = nedostatek paměti (stav nepoužitelný).
     * @post tt_probe_segment_begin() lze volat.
     */
    bool tt_probe_init(st_TT_PROBE *p, en_TT_PROBE_KIND kind, const st_TT_BOUNDARY *now, uint16_t addr,
                       const uint8_t *mem_at_p_minus2);

    /** @brief Uvolní paměť hledače (smí se volat opakovaně). */
    void tt_probe_free(st_TT_PROBE *p);

    /**
     * @brief Začátek úseku: zahodí rozpracovaný stav úseku (zásobník, poslední hranici).
     * @pre Po tt_probe_init() nebo po tt_probe_segment_end() s TT_PROBE_CONTINUE.
     */
    void tt_probe_segment_begin(st_TT_PROBE *p);

    /**
     * @brief Další hranice úseku (vpřed, bez `end`).
     * @param p Stav.
     * @param b Hranice; číslo kroku roste o 1 proti předchozí hranici úseku.
     */
    void tt_probe_feed(st_TT_PROBE *p, const st_TT_BOUNDARY *b);

    /**
     * @brief Konec úseku hranicí @p end.
     *
     * U prvního úseku je @p end výchozí bod `now`; u staršího první hranice
     * novějšího úseku (tt_probe_segment_first()).
     *
     * @return TT_PROBE_FOUND (kandidát v tt_probe_candidate()), TT_PROBE_CONTINUE
     *         (potřeba starší úsek), TT_PROBE_NONE (kandidát být nemůže;
     *         u over je pak kandidátem `prev` s příznakem TT_PROBE_F_PLAIN
     *         a výsledkem TT_PROBE_FOUND, NONE vrací over jen bez `prev`).
     */
    en_TT_PROBE_RESULT tt_probe_segment_end(st_TT_PROBE *p, const st_TT_BOUNDARY *end);

    /**
     * @brief První hranice posledního úseku (= `end` dalšího, staršího úseku).
     * @param p Stav.
     * @param[out] out Hranice.
     * @return false = úsek neměl žádnou hranici.
     */
    bool tt_probe_segment_first(const st_TT_PROBE *p, st_TT_BOUNDARY *out);

    /** @brief Hranice `prev` (over po prvním úseku); false = není. */
    bool tt_probe_prev(const st_TT_PROBE *p, st_TT_BOUNDARY *out);

    /** @brief Kandidát (číslo kroku) po TT_PROBE_FOUND. */
    uint64_t tt_probe_candidate(const st_TT_PROBE *p);

    /** @brief Příznaky (TT_PROBE_F_*). */
    unsigned tt_probe_flags(const st_TT_PROBE *p);

    /**
     * @brief Je opkód (bajty instrukce) návrat (RET, RET cc, RETI, RETN)?
     * @param op Alespoň dva bajty instrukce.
     */
    bool tt_probe_is_ret(const uint8_t *op);

#ifdef __cplusplus
}
#endif

#endif /* TT_PROBE_H */
