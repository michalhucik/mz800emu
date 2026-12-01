/**
 * @file   timetravel.h
 * @brief  Krokování zpět: řízení operace návratu stavu stroje v čase.
 *
 * Krok zpět je přesná inverze kroku vpřed (Step Into). Hranice mezi kroky
 * se adresuje číslem kroku (g_mzarch_main.step_count, mzarch.h). Operace
 * načte nejbližší uložený stav osy s číslem kroku <= cíl
 * (replay_tt_load_at_or_before()) a deterministicky dojede vpřed na cílové
 * číslo (run_control_stop_at_step_arm()). Navenek je to jeden běh: jedno
 * `run_seq`, jeden záznam zastavení s důvodem `step_back`.
 *
 * Osou je přehrávání záznamu vstupů `.mzr` nebo osa historie (replay.h).
 * Během operace jsou uživatelské breakpointy potlačené
 * (g_debugger.bp_suppress), emulace běží v MAX SPEED a okna debuggeru se
 * podle timetravel_busy() neobnovují.
 *
 * Zpětný Step Over, Step Out a Run to Cursor (timetravel_start() s režimem
 * jiným než INTO) hledají kandidáta po úsecích osy (hledače tt_probe.h):
 * úsek od nejbližšího checkpointu k výchozímu bodu, pak starší úseky, do
 * meze `max_frames` prohledané osy (a `timeout_ms` hostitele). Pak dojedou
 * na kandidáta. Mezilehlá zastavení se navenek neprojeví (K3): obsluha
 * pauzy volá timetravel_on_pause() jako první a při pokračování operace
 * se vrátí bez záznamu zastavení. Zrušené nebo neúspěšné hledání vrátí
 * stroj do výchozího bodu (K8).
 *
 * Běh zpět k breakpointu (REVERSE) a dotaz "kdo naposledy zapsal"
 * (LAST_WRITE) procházejí úseky stejně; breakpointy se v průchodu
 * vyhodnocují tiše (DEBUGGER_BP_SUPPRESS_RECORD, debugger.h): bez akcí, bez
 * změny čítačů a hran, zásah ohlásí timetravel_note_bp_hit(), zápis
 * timetravel_note_write(). Zásah ve výchozím bodě se nepočítá.
 *
 * Vlákna: timetravel_step_back_start() a timetravel_on_pause() volá jen
 * emu vlákno; timetravel_busy() a timetravel_last_result() smí kterékoli
 * vlákno.
 *
 * Návrh: emu-experiments step-back, plans/ARCHITEKTURA.md (6.1, 6.2) a
 * devdoc/timetravel.md.
 */

#ifndef TIMETRAVEL_H
#define TIMETRAVEL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Výsledek spuštění operace (timetravel_step_back_start()). */
    typedef enum en_TIMETRAVEL_START
    {
        TIMETRAVEL_START_RUNNING = 0, /**< Stav načten, běh k cíli spuštěn; výsledek po zastavení. */
        TIMETRAVEL_START_DONE,        /**< Hotovo bez běhu (stav na cíli, nebo se nedá pohnout); výsledek je hned. */
        TIMETRAVEL_START_BUSY,        /**< Jiná operace ještě běží, nic se nestalo. */
        TIMETRAVEL_START_NOT_PAUSED,  /**< Emulace běží; krok zpět jen v pauze. */
        TIMETRAVEL_START_ERROR        /**< Načtení stavu selhalo; text ve výsledku. */
    } en_TIMETRAVEL_START;

    /** @brief Nejvyšší počet kroků jedné operace kroku zpět. */
#define TIMETRAVEL_MAX_COUNT 1000000u

    /** @brief Výchozí mez hledání: snímků prohledané osy (ARCHITEKTURA 11.3, `max_frames`). */
#define TIMETRAVEL_DEFAULT_MAX_FRAMES 500u

    /** @brief Výchozí mez běhu zpět a dotazu last_write: snímků prohledané osy. */
#define TIMETRAVEL_REVERSE_DEFAULT_MAX_FRAMES 3000u

    /** @brief Režim operace. */
    typedef enum en_TIMETRAVEL_MODE
    {
        TIMETRAVEL_MODE_INTO = 0, /**< Krok zpět o `count` kroků (inverze Step Into). */
        TIMETRAVEL_MODE_OVER,     /**< Zpětný Step Over. */
        TIMETRAVEL_MODE_OUT,      /**< Zpětný Step Out. */
        TIMETRAVEL_MODE_TO_ADDR,  /**< Zpětný Run to Cursor: poslední průchod adresou `addr`. */
        TIMETRAVEL_MODE_REVERSE,  /**< Reverse Continue: poslední zásah breakpointu před výchozím bodem. */
        TIMETRAVEL_MODE_LAST_WRITE, /**< Dotaz: poslední zápis na `addr` .. `addr_end` (stroj se vrátí, `seek` přistane). */
        TIMETRAVEL_MODE_GOTO,      /**< Přistání na kroku `step` osy (i dopředu v minulosti, přes řetěz os): záložka. */
        TIMETRAVEL_MODE_BACK       /**< Návrat na polohu před poslední operací, která pohnula stroj (zásobník poloh). */
    } en_TIMETRAVEL_MODE;

    /** @brief Požadavek na operaci (timetravel_start()). */
    typedef struct st_TIMETRAVEL_REQ
    {
        en_TIMETRAVEL_MODE mode; /**< Režim. */
        uint32_t count;          /**< INTO: počet kroků (0 = 1). */
        uint16_t addr;           /**< TO_ADDR: adresa. */
        uint32_t max_frames;     /**< Mez hledání ve snímcích prohledané osy (0 = TIMETRAVEL_DEFAULT_MAX_FRAMES). */
        uint32_t timeout_ms;     /**< Mez hledání v ms hostitele (0 = bez meze). */
        uint16_t addr_end;       /**< LAST_WRITE: poslední adresa rozsahu (< `addr` = jen `addr`). */
        bool only_changes;       /**< LAST_WRITE: zápis téže hodnoty se nepočítá. */
        bool seek;               /**< LAST_WRITE: po nálezu přistát před zapisující instrukcí. */
        bool force_scan;         /**< LAST_WRITE: nehledat v ramlogu, vždy průchod. */
        uint64_t before_step;    /**< LAST_WRITE: jen zápisy před tímto krokem (0 = výchozí bod). */
        uint64_t step;           /**< GOTO: cílový krok. */
    } st_TIMETRAVEL_REQ;

    /** @brief Příznaky výsledku (bity `flags`). */
#define TIMETRAVEL_F_OVER_CALL      0x01u /**< over: přeskočeno volání (přistání na instrukci volání). */
#define TIMETRAVEL_F_SKIPPED_INT    0x02u /**< over, out: rámcem bylo přijetí přerušení (přistání před přerušenou instrukcí). */
#define TIMETRAVEL_F_SERIES         0x04u /**< over: přeskočena řada DJNZ nebo blokové instrukce. */
#define TIMETRAVEL_F_PLAIN          0x08u /**< over: poslední krok nebyl návrat ani konec řady (obyčejný krok zpět). */
#define TIMETRAVEL_F_STACK_OVERFLOW 0x10u /**< Hledač zahodil nejstarší události volání (přetečení). */
#define TIMETRAVEL_F_FALLBACK_STEP  0x20u /**< over: kandidát se do meze nebo do začátku osy nenašel, obyčejný krok zpět. */
#define TIMETRAVEL_F_LIMIT          0x40u /**< reverse, last_write: hledání skončilo na mezi (`max_frames`, `timeout_ms`), ne na začátku osy. */
#define TIMETRAVEL_F_CROSSED        0x80u /**< Stroj skončil na jiné ose řetězu historie než začal (přešel měkkou hranici, zásah v pauze; replay_tt_axis_id()). */

    /**
     * @brief Zásah breakpointu (REVERSE) nebo nalezený zápis (LAST_WRITE).
     *
     * Krok a čas patří hranici před instrukcí, při níž zásah nastal (u IRQ
     * a SP_THRESHOLD před instrukcí, po které se přerušení přijalo nebo SP
     * klesl). Invariant: `found` = ostatní položky platí.
     */
    typedef struct st_TIMETRAVEL_HIT
    {
        bool found;            /**< Zásah nalezen. */
        int bp_id;             /**< REVERSE: id breakpointu; LAST_WRITE: -1. */
        int bp_type;           /**< en_BPT_TYPE (breakpoints.h); LAST_WRITE: BPT_TYPE_MEM_W. */
        uint16_t addr;         /**< Adresa přístupu (PC_EXEC a GLOBAL: PC). */
        uint16_t pc;           /**< Adresa instrukce, při níž zásah nastal. */
        uint8_t value_before;  /**< MEM_W a LAST_WRITE: hodnota buňky před zápisem; jinak 0. */
        uint8_t value_after;   /**< MEM_W a LAST_WRITE: zapisovaná hodnota; jinak hodnota přístupu. */
        uint64_t step;         /**< Číslo kroku (0 u odpovědi z ramlogu). */
        uint64_t ticks;        /**< Čas v taktech GDG (gdg_get_total_ticks()). */
        uint32_t frame;        /**< Snímek (total_elapsed.screens). */
    } st_TIMETRAVEL_HIT;

    /**
     * @brief Okno krátkého checkpointu v krocích (ARCHITEKTURA 6.2, brána G3).
     *
     * Leží-li načtený checkpoint dál od cíle, sonda dojíždění pořídí krátký
     * checkpoint na první hranici s číslem kroku >= cíl - okno; další kroky
     * zpět pak dojíždějí nejvýš asi tolik kroků. Okno 4 řádků rastru
     * z plánu se nepoužívá: čas cíle krok zpět předem nezná.
     */
#define TIMETRAVEL_SHORT_WINDOW_STEPS 2000u

    /**
     * @brief Výsledek poslední operace.
     *
     * Invarianty: `landed_step` <= `from_step`; `moved` = (`landed_step` !=
     * `from_step`); u `stop_reason` "step_back" a "history_begin" je stroj na
     * `landed_step` == `target_step`.
     */
    typedef struct st_TIMETRAVEL_RESULT
    {
        uint64_t op_seq;          /**< Pořadové číslo operace (od 1). */
        const char *mode;         /**< "into", "over", "out", "to_addr". Statický řetězec. */
        const char *stop_reason;  /**< "step_back" (na cíli), "history_begin" (cíl oříznut na začátek osy,
                                       nebo se nedá pohnout; hledání došlo na začátek osy a stroj je zpět
                                       ve výchozím bodě), "interrupted" (dojetí kroku zpět zastavil dřív
                                       jiný důvod), "tt_timeout" (hledání vyčerpalo mez, stroj ve výchozím
                                       bodě), "tt_interrupted" (hledání zrušené pauzou, stroj ve výchozím
                                       bodě), "diverged" (přistání za cílem), "breakpoint" (REVERSE přistál
                                       na zásahu), "last_write" (LAST_WRITE hotov: stroj ve výchozím bodě,
                                       u `seek` s nálezem na zápisu), "no_previous" (BACK: zásobník poloh
                                       je prázdný nebo jen s neplatnými polohami), "error". Statický řetězec. */
        const char *history_reason; /**< U "history_begin" proč: "no_history", "deviated", "start". Jinak "". */
        bool moved;               /**< Stav stroje se pohnul. */
        uint64_t from_step;       /**< Číslo kroku na začátku operace. */
        uint64_t target_step;     /**< Cílové číslo kroku (po oříznutí na začátek osy). */
        uint64_t landed_step;     /**< Číslo kroku po operaci. */
        uint64_t begin_step;      /**< Začátek osy. */
        uint64_t replayed_steps;  /**< Kroků přehraných dojetím (od načteného stavu k cíli). */
        bool int_ack;             /**< Vrácený úsek obsahoval přijetí přerušení (u count = 1: krok byl
                                       instrukce + přijetí přerušení). */
        int64_t elapsed_us;       /**< Doba operace v hostiteli (od spuštění po přistání). */
        bool short_checkpoint;    /**< Dojetí pořídilo krátký checkpoint (TIMETRAVEL_SHORT_WINDOW_STEPS). */
        unsigned flags;           /**< Příznaky TIMETRAVEL_F_*. */
        uint32_t passes;          /**< Počet průchodů úseky při hledání (0 u INTO). */
        uint32_t frames_scanned;  /**< Snímků prohledané osy (takty / délka snímku). */
        st_TIMETRAVEL_HIT hit;    /**< REVERSE a LAST_WRITE: zásah nebo zápis (`hit.found`). */
        const char *source;       /**< LAST_WRITE: "ramlog" nebo "scan"; jinak "". Statický řetězec. */
        uint64_t searched_from_step;  /**< REVERSE a LAST_WRITE průchodem: nejstarší prohledaný krok. */
        uint64_t searched_to_step;    /**< REVERSE a LAST_WRITE průchodem: hledáno před tímto krokem. */
        uint64_t searched_from_ticks; /**< Nejstarší prohledaný čas (takty GDG; u ramlogu nejstarší záznam). */
        uint64_t searched_to_ticks;   /**< Hledáno před tímto časem (takty GDG). */
        char error[128];          /**< Text chyby u "error" (anglicky), jinak "". */
    } st_TIMETRAVEL_RESULT;

    /**
     * @brief Spustí krok zpět o @p count kroků.
     *
     * Cíl = aktuální číslo kroku - @p count, oříznutý na začátek osy.
     * Načte stav osy s číslem kroku <= cíl; je-li načtený stav už na cíli,
     * operace skončí hned, jinak nastaví zastavení na kroku, potlačí
     * uživatelské breakpointy, zapne MAX SPEED a emulaci rozběhne
     * (emulator_pause(false)). Vyprázdní historii instrukcí a stack history
     * a callstack označí jako neúplný (stav z doby po skoku nepatří k nové
     * poloze).
     *
     * @param count       Počet kroků (1 .. TIMETRAVEL_MAX_COUNT).
     * @param[out] result Při TIMETRAVEL_START_DONE a _ERROR hotový výsledek
     *                    (také uložený pro timetravel_last_result()); jinak
     *                    vyplněné `op_seq`, `from_step`, `target_step`.
     * @return Viz en_TIMETRAVEL_START.
     * @pre Emu vlákno, emulace v pauze (příkaz fronty dbgapi).
     * @post Při TIMETRAVEL_START_RUNNING je timetravel_busy() true až do
     *       zastavení (timetravel_on_pause()).
     */
    en_TIMETRAVEL_START timetravel_step_back_start(uint32_t count, st_TIMETRAVEL_RESULT *result);

    /**
     * @brief Spustí operaci podle požadavku (krok zpět, zpětný Step Over, Step Out, Run to Cursor).
     *
     * INTO jako timetravel_step_back_start(). Ostatní režimy zachytí výchozí
     * bod, načtou checkpoint před ním a projedou úsek se sondou hledače;
     * další úseky a přistání řídí timetravel_on_pause(). Mez hledání:
     * `max_frames` prohledané osy a `timeout_ms` hostitele (kontrola po
     * úsecích). Po vyčerpání meze nebo na začátku osy over přistane na
     * obyčejném kroku zpět (TIMETRAVEL_F_FALLBACK_STEP), out a to_addr se
     * vrátí do výchozího bodu (`tt_timeout`, `history_begin`).
     *
     * @param req         Požadavek.
     * @param[out] result Jako u timetravel_step_back_start().
     * @return Viz en_TIMETRAVEL_START.
     * @pre Emu vlákno, emulace v pauze.
     * @post Při TIMETRAVEL_START_RUNNING je timetravel_busy() true až do konce operace.
     */
    en_TIMETRAVEL_START timetravel_start(const st_TIMETRAVEL_REQ *req, st_TIMETRAVEL_RESULT *result);

    /**
     * @brief Konec běhu fáze operace: volá se jako první při každém vstupu do pauzy.
     *
     * Bez běžící operace nic nedělá. Po úseku hledání načte další úsek nebo
     * kandidáta a emulaci znovu rozběhne (emulator_pause(false)): pak vrátí
     * true a volající obsluhu pauzy opustí bez záznamu zastavení, bez
     * nového čísla běhu a bez obnovy oken (K3). Jinak vrátí rychlost
     * a potlačení breakpointů, zruší zastavení na kroku, ověří přistání
     * (číslo kroku proti cíli) a uloží výsledek.
     *
     * @return true = operace pokračuje další fází (emulace běží), false =
     *         operace skončila nebo žádná neběží.
     * @pre Emu vlákno, vstup do smyčky pauzy, před run_control_on_stop().
     */
    bool timetravel_on_pause(void);

    /**
     * @brief Běží operace kroku zpět (dojíždění)?
     * @return true = okna debuggeru se nemají obnovovat a krokovací příkazy
     *         se nepřijímají.
     * @note Atomické čtení, kterékoli vlákno.
     */
    bool timetravel_busy(void);

    /**
     * @brief Tichý zásah breakpointu v průchodu běhu zpět (volá breakpoints.c).
     *
     * Mimo průchod REVERSE nic nedělá. Zapamatuje si poslední zásah úseku
     * s krokem před výchozím bodem a před koncem úseku.
     *
     * @param bp_id      Id breakpointu.
     * @param bp_type    en_BPT_TYPE.
     * @param addr       Adresa přístupu (PC_EXEC: PC).
     * @param before     MEM_W: hodnota buňky před zápisem.
     * @param after      Hodnota přístupu (MEM_W: zapisovaná).
     * @param pc         Adresa instrukce.
     * @param after_step true = háček běží až po přičtení kroku (IRQ,
     *                   SP_THRESHOLD): zásah patří kroku step_count - 1.
     * @pre Emu vlákno, g_debugger.bp_suppress == DEBUGGER_BP_SUPPRESS_RECORD.
     */
    void timetravel_note_bp_hit(int bp_id, int bp_type, uint16_t addr, uint8_t before, uint8_t after, uint16_t pc,
                                bool after_step);

    /**
     * @brief Zápis CPU do paměti v průchodu dotazu LAST_WRITE (volá breakpoints_enforce_mem_w()).
     *
     * Mimo průchod LAST_WRITE nic nedělá; jinak si zapamatuje poslední zápis
     * do hledaného rozsahu (s `only_changes` jen se změnou hodnoty).
     *
     * @param addr  CPU adresa.
     * @param value Zapisovaná hodnota (buňka ještě drží starou).
     * @pre Emu vlákno, před vlastním zápisem.
     */
    void timetravel_note_write(uint16_t addr, uint8_t value);

    /** @brief Nejvýš tolik záložek poloh. */
#define TIMETRAVEL_BOOKMARK_MAX 32
    /** @brief Délka jména záložky včetně koncové nuly. */
#define TIMETRAVEL_BOOKMARK_NAME 32
    /** @brief Hloubka zásobníku předchozích poloh (TIMETRAVEL_MODE_BACK). */
#define TIMETRAVEL_BACK_DEPTH 32

    /**
     * @brief Záložka polohy na ose (krok a id osy, replay_tt_axis_id()).
     *
     * Záložka nedrží stav stroje: skok na ni je TIMETRAVEL_MODE_GOTO (dojetí
     * od checkpointu). Řez, který osu zahodí, ji zneplatní (`valid`).
     */
    typedef struct st_TIMETRAVEL_BOOKMARK
    {
        char name[TIMETRAVEL_BOOKMARK_NAME]; /**< Jméno (jedinečné). */
        uint64_t step;                       /**< Číslo kroku. */
        uint64_t ticks;                      /**< Čas GDG polohy. */
        uint32_t axis_id;                    /**< Osa (replay_tt_axis_id()). */
        bool valid;                          /**< Při výpisu: na polohu jde přistát (replay_tt_position_valid()). */
    } st_TIMETRAVEL_BOOKMARK;

    /** @brief Výsledek operace se záložkou. */
    typedef enum en_TIMETRAVEL_BM_STATUS
    {
        TIMETRAVEL_BM_OK = 0,      /**< Hotovo. */
        TIMETRAVEL_BM_NOT_FOUND,   /**< Záložka toho jména není. */
        TIMETRAVEL_BM_FULL,        /**< Záložek je TIMETRAVEL_BOOKMARK_MAX. */
        TIMETRAVEL_BM_NO_HISTORY,  /**< Historie neběží, poloha nejde zapamatovat. */
        TIMETRAVEL_BM_BAD_NAME     /**< Prázdné nebo příliš dlouhé jméno. */
    } en_TIMETRAVEL_BM_STATUS;

    /**
     * @brief Pojmenuje aktuální polohu (stejné jméno přepíše starou záložku).
     * @param name Jméno, 1 .. TIMETRAVEL_BOOKMARK_NAME - 1 znaků.
     * @param[out] out Uložená záložka, smí být NULL.
     * @return en_TIMETRAVEL_BM_STATUS.
     * @pre Emu vlákno v pauze (fronta dbgapi).
     */
    en_TIMETRAVEL_BM_STATUS timetravel_bookmark_set(const char *name, st_TIMETRAVEL_BOOKMARK *out);

    /**
     * @brief Smaže záložku.
     * @return TIMETRAVEL_BM_OK nebo TIMETRAVEL_BM_NOT_FOUND.
     * @pre Emu vlákno.
     */
    en_TIMETRAVEL_BM_STATUS timetravel_bookmark_delete(const char *name);

    /**
     * @brief Záložka podle jména (s vyplněným `valid`).
     * @return TIMETRAVEL_BM_OK nebo TIMETRAVEL_BM_NOT_FOUND.
     * @pre Emu vlákno.
     */
    en_TIMETRAVEL_BM_STATUS timetravel_bookmark_get(const char *name, st_TIMETRAVEL_BOOKMARK *out);

    /**
     * @brief Výpis záložek v pořadí založení (s vyplněným `valid`).
     * @param[out] out Pole aspoň @p max položek.
     * @return Počet vypsaných.
     * @pre Emu vlákno.
     */
    unsigned timetravel_bookmark_list(st_TIMETRAVEL_BOOKMARK *out, unsigned max);

    /**
     * @brief Počet platných předchozích poloh v zásobníku (TIMETRAVEL_MODE_BACK).
     * @pre Emu vlákno.
     */
    unsigned timetravel_back_depth(void);

    /**
     * @brief Kopie záložek a hloubky zásobníku poloh pro jiná vlákna (okno Replay Control).
     *
     * Zveřejní se při každé změně záložek a na konci každé operace. `valid`
     * v kopii platí k okamžiku zveřejnění (řez mezi tím ji nezmění);
     * skok na záložku platnost ověří znovu.
     *
     * @param[out] out        Pole aspoň @p max položek.
     * @param max             Kapacita @p out.
     * @param[out] back_depth Platné předchozí polohy, smí být NULL.
     * @return Počet záložek.
     * @note Kterékoli vlákno (pod zámkem).
     */
    unsigned timetravel_bookmark_snapshot(st_TIMETRAVEL_BOOKMARK *out, unsigned max, unsigned *back_depth);

    /**
     * @brief Výsledek poslední dokončené operace.
     * @param[out] out Kopie výsledku.
     * @return false = žádná operace ještě neskončila.
     * @note Kterékoli vlákno (pod zámkem).
     */
    bool timetravel_last_result(st_TIMETRAVEL_RESULT *out);

#ifdef __cplusplus
}
#endif

#endif /* TIMETRAVEL_H */
