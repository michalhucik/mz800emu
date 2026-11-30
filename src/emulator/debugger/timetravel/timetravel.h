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
 * Osou je zatím jen přehrávání záznamu vstupů `.mzr` (replay.h). Během
 * dojíždění jsou uživatelské breakpointy potlačené (g_debugger.bp_suppress),
 * emulace běží v MAX SPEED a okna debuggeru se podle timetravel_busy()
 * neobnovují.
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
        const char *stop_reason;  /**< "step_back" (na cíli), "history_begin" (cíl oříznut na začátek osy,
                                       nebo se nedá pohnout), "interrupted" (běh zastavil dřív jiný důvod),
                                       "diverged" (přistání za cílem), "error". Statický řetězec. */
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
     * @brief Konec běhu operace: volá se při každém vstupu do pauzy.
     *
     * Bez běžící operace nic nedělá. Jinak vrátí rychlost a potlačení
     * breakpointů, zruší zastavení na kroku, ověří přistání (číslo kroku
     * proti cíli) a uloží výsledek.
     *
     * @pre Emu vlákno, vstup do smyčky pauzy, před run_control_on_stop()
     *      (výsledek je hotový dřív, než se zveřejní záznam zastavení).
     */
    void timetravel_on_pause(void);

    /**
     * @brief Běží operace kroku zpět (dojíždění)?
     * @return true = okna debuggeru se nemají obnovovat a krokovací příkazy
     *         se nepřijímají.
     * @note Atomické čtení, kterékoli vlákno.
     */
    bool timetravel_busy(void);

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
