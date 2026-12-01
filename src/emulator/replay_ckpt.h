/**
 * @file   replay_ckpt.h
 * @brief  Buffer checkpointů záznamu a přehrání vstupů (rewind, seek, krok zpět).
 *
 * Checkpoint = surový stav stroje (snapshot_checkpoint_save()) na hranici
 * snímku, nebo krátký checkpoint kdekoli ve snímku (krok zpět)
 * + stav záznamu nebo přehrávání v tom bodě (délky seznamů, kurzory, poslední
 * vstupy) + počítadlo zápisů na média (media_writes.h). Obsah médií checkpoint
 * nenese: použít ho jde jen tehdy, když se od něj na médium nic nezapsalo
 * (replay_ckpt_ring_find()).
 *
 * Modul jen spravuje data (bez stavu emulátoru); používá ho replay.c v emu
 * vlákně.
 */

#ifndef REPLAY_CKPT_H
#define REPLAY_CKPT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <glib.h>

#include "replay_format.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Výchozí interval checkpointů ve snímcích (1 s při 50 Hz). */
#define REPLAY_CKPT_DEFAULT_INTERVAL 50

    /** @brief Výchozí strop počtu uchovaných checkpointů (při překročení se ředí). */
#define REPLAY_CKPT_DEFAULT_COUNT 60

    /** @brief Největší počet uchovaných checkpointů. */
#define REPLAY_CKPT_MAX_COUNT 1000

    /** @brief Výchozí rozpočet paměti checkpointů v MB. */
#define REPLAY_CKPT_DEFAULT_BUDGET_MB 64

    /** @brief Největší rozpočet paměti checkpointů v MB. */
#define REPLAY_CKPT_MAX_BUDGET_MB 4096

    /** @brief Počet nejnovějších běžných checkpointů, které ředění neuvolní (husté u polohy). */
#define REPLAY_CKPT_DENSE 16

    /** @brief Největší počet krátkých checkpointů v bufferu (nejdéle nepoužitý odchází první). */
#define REPLAY_CKPT_MAX_SHORT 4

    /** @brief Volby checkpointu (st_REPLAY_CKPT::flags, bitová maska). */
    typedef enum en_REPLAY_CKPT_FLAGS
    {
        REPLAY_CKPT_F_AT_FRAME = 1u,     /**< Leží na hranici snímku (bod B_f, start); jen takový hledá seek a rewind. */
        REPLAY_CKPT_F_SHORT = 2u,        /**< Krátký checkpoint u polohy (krok zpět), kdekoli ve snímku. */
        REPLAY_CKPT_F_FRAMEBUFFER = 4u   /**< Nese framebuffer (obraz rozpracovaného snímku). */
    } en_REPLAY_CKPT_FLAGS;

    /**
     * @brief Jeden checkpoint.
     *
     * @invariant `snap` != NULL; `snap_size` jsou bajty, které drží jen tento
     *            checkpoint (sdílené stránky surového obrazu počítá
     *            st_REPLAY_CKPT_RING::page_bytes).
     */
    typedef struct st_REPLAY_CKPT
    {
        uint32_t frame;          /**< Snímek od startu (u F_AT_FRAME bod B_f po jeho krocích, jinak rozpracovaný snímek). */
        uint64_t ticks;          /**< gdg_get_total_ticks() v bodě checkpointu. */
        uint64_t step;           /**< Číslo kroku (g_mzarch_main.step_count); klíč řazení a hledání kroku zpět. */
        uint64_t boundary_ticks; /**< Čas GDG posledního bodu B_f (u F_AT_FRAME = `ticks`). */
        unsigned flags;          /**< Maska en_REPLAY_CKPT_FLAGS. */
        uint64_t last_used;      /**< Pořadí posledního použití (ředění krátkých: nejmenší odchází). */
        void *snap;              /**< Stav stroje (surový obraz st_SNAPSHOT_RAW, v testech libovolná data). */
        void (*snap_free)(void *snap); /**< Uvolní `snap` (NULL = g_free()). */
        size_t snap_size;        /**< Bajty, které drží jen tento checkpoint (bez sdílených stránek). */
        uint32_t media_writes;   /**< g_media_writes v bodě checkpointu. */
        int tape_block;          /**< Aktuální blok vložené pásky, -1 = bez pásky (snapshot blok nenese). */
        void *aux;               /**< Doplňková data checkpointu mimo snapshot (páska, kopie nahrávání), NULL = žádná; vlastní je buffer. */
        void (*aux_free)(void *aux); /**< Uvolní `aux` (NULL = g_free()). */
        size_t aux_size;         /**< Velikost `aux` v bajtech (počítá se do `bytes`). */
        void *dbg;               /**< Stav debuggeru u checkpointu (kopie stínového callstacku), NULL = žádný; vlastní je buffer. */
        void (*dbg_free)(void *dbg); /**< Uvolní `dbg` (NULL = g_free()). */
        size_t dbg_size;         /**< Velikost `dbg` v bajtech (počítá se do `bytes`). */

        /* Stav záznamu */
        guint events_len;        /**< Počet událostí záznamu. */
        guint hashes_len;        /**< Počet řádků hashů záznamu. */
        guint media_len;         /**< Počet médií záznamu (soubory CMT hacku přibývají). */
        int cmthack_count;       /**< Počet výběrů CMT hacku. */
        uint8_t last_kbd[REPLAY_KBD_COLS];  /**< Poslední zapsaná matice klávesnice. */
        uint8_t last_joy[REPLAY_JOY_PORTS]; /**< Poslední zapsaný stav joysticků. */

        /* Stav přehrávání */
        guint ev_cursor;         /**< Další událost k přehrání. */
        guint hash_cursor;       /**< Další řádek hashů k ověření. */
        guint cmthack_cursor;    /**< Další událost `cmthack`. */
        int record_count;        /**< Počet nahrávání na kazetu (jméno dočasného souboru). */
        uint8_t play_kbd[REPLAY_KBD_COLS];  /**< Aktuální matice přehrávání. */
        uint8_t play_joy[REPLAY_JOY_PORTS]; /**< Aktuální stav joysticků přehrávání. */
        bool deviated;           /**< Přehrávání bylo odchýlené. */
    } st_REPLAY_CKPT;

    /**
     * @brief Buffer checkpointů seřazených podle čísla kroku (nejstarší první).
     *
     * Hlídá dva stropy: počet (`capacity`) a paměť (`budget`, 0 = bez stropu).
     * Při překročení uvolní checkpoint, který vybere ředění
     * (replay_ckpt_pick_victim()); paměť tak strop překročí nejvýš
     * o jeden checkpoint (zůstane-li jediný).
     *
     * @invariant `count` <= `capacity`; položky `0 .. count-1` mají rostoucí
     *            polohu (krok, pak čas GDG, pak snímek) a neklesající `frame`; `bytes` = součet `snap_size`,
     *            `aux_size` a `dbg_size`; `*page_bytes` = bajty stránek
     *            surových obrazů, které drží aspoň jeden checkpoint.
     * @note Stránky ukazují na čítač `*page_bytes` (na haldě, vlastní ho
     *       buffer od replay_ckpt_ring_init() do replay_ckpt_ring_free()):
     *       strukturu bufferu lze přesunout hodnotou (řetěz os historie),
     *       čítač zůstane na místě.
     */
    typedef struct st_REPLAY_CKPT_RING
    {
        st_REPLAY_CKPT *items;   /**< Pole `capacity` + 1 položek (g_new0), platné `0 .. count-1`. */
        guint capacity;          /**< Strop počtu položek (0 = neinicializováno). */
        guint count;             /**< Počet platných položek. */
        size_t bytes;            /**< Součet velikostí vlastních dat checkpointů. */
        size_t *page_bytes;      /**< Čítač bajtů sdílených stránek surových obrazů pro snapshot_checkpoint_save() (na haldě; NULL u neinicializovaného). */
        size_t budget;           /**< Strop paměti (`bytes` + `*page_bytes`) v bajtech, 0 = bez stropu. */
        guint dense;             /**< Počet nejnovějších běžných checkpointů, které ředění neuvolní. */
        uint64_t use_seq;        /**< Čítač pro st_REPLAY_CKPT::last_used. */
    } st_REPLAY_CKPT_RING;

    /**
     * @brief Výsledek hledání checkpointu.
     */
    typedef enum en_REPLAY_CKPT_FIND
    {
        REPLAY_CKPT_FOUND = 0,     /**< Nalezen použitelný checkpoint. */
        REPLAY_CKPT_NONE,          /**< Žádný checkpoint nevyhovuje. */
        REPLAY_CKPT_MEDIA_WRITTEN  /**< Nejbližší checkpoint (a tím i všechny starší) je za zápisem na médium. */
    } en_REPLAY_CKPT_FIND;

    /**
     * @brief Inicializace prázdného bufferu (bez stropu paměti, REPLAY_CKPT_DENSE).
     * @param ring     Buffer (obsah se přepíše, předchozí data se neuvolní).
     * @param capacity Strop počtu položek, ořízne se na 1 .. REPLAY_CKPT_MAX_COUNT.
     */
    void replay_ckpt_ring_init(st_REPLAY_CKPT_RING *ring, guint capacity);

    /**
     * @brief Nastaví strop paměti a počet hustých checkpointů a hned je vynutí.
     * @param ring   Inicializovaný buffer.
     * @param budget Strop v bajtech (0 = bez stropu).
     * @param dense  Počet nejnovějších běžných checkpointů chráněných před ředěním.
     */
    void replay_ckpt_ring_set_limits(st_REPLAY_CKPT_RING *ring, size_t budget, guint dense);

    /**
     * @brief Paměť všech checkpointů (vlastní data + sdílené stránky) v bajtech.
     * @param ring Buffer.
     * @return `bytes` + `*page_bytes`.
     */
    size_t replay_ckpt_ring_total_bytes(const st_REPLAY_CKPT_RING *ring);

    /**
     * @brief Uvolní všechny checkpointy a pole; buffer je pak neinicializovaný.
     * @param ring Buffer (neinicializovaný = nic).
     */
    void replay_ckpt_ring_free(st_REPLAY_CKPT_RING *ring);

    /**
     * @brief Odebere všechny checkpointy (stropy zůstávají).
     * @param ring Buffer.
     */
    void replay_ckpt_ring_clear(st_REPLAY_CKPT_RING *ring);

    /**
     * @brief Přidá checkpoint na konec; novější nebo stejný krok nejdřív odebere.
     *
     * Checkpointy se stejnou nebo pozdější polohou (krok, čas, snímek; po
     * rewindu záznamu) se uvolní,
     * nový se připojí a pak se vynutí stropy (ředění).
     *
     * @param ring Inicializovaný buffer.
     * @param c    Checkpoint; buffer převezme `c->snap`, `c->aux` a `c->dbg`.
     */
    void replay_ckpt_ring_push(st_REPLAY_CKPT_RING *ring, const st_REPLAY_CKPT *c);

    /**
     * @brief Checkpoint podle pořadí.
     * @param ring Buffer.
     * @param i    0 = nejstarší, `count - 1` = nejnovější.
     * @return Položka (vlastní ji buffer), NULL mimo rozsah.
     */
    const st_REPLAY_CKPT *replay_ckpt_ring_get(const st_REPLAY_CKPT_RING *ring, guint i);

    /**
     * @brief Označí checkpoint jako právě použitý (ředění krátkých).
     * @param ring Buffer.
     * @param i    Pořadí (mimo rozsah = nic).
     */
    void replay_ckpt_ring_touch(st_REPLAY_CKPT_RING *ring, guint i);

    /**
     * @brief Najde nejnovější checkpoint na hranici snímku se snímkem <= @p max_frame.
     *
     * Krátké checkpointy (bez REPLAY_CKPT_F_AT_FRAME) přeskočí: seek a rewind
     * pracují se snímky.
     *
     * @param ring         Buffer.
     * @param max_frame    Nejvyšší přípustný snímek.
     * @param media_writes Aktuální g_media_writes.
     * @param[out] out_index Pořadí nalezeného (nebo nejbližšího zablokovaného) checkpointu; smí být NULL.
     * @return REPLAY_CKPT_FOUND; REPLAY_CKPT_NONE, nebo REPLAY_CKPT_MEDIA_WRITTEN,
     *         když se od nejbližšího takového checkpointu zapsalo na médium.
     *         Počítadlo jen roste, takže starší checkpoint pak také nejde použít.
     */
    en_REPLAY_CKPT_FIND replay_ckpt_ring_find(const st_REPLAY_CKPT_RING *ring, uint32_t max_frame,
                                              uint32_t media_writes, guint *out_index);

    /**
     * @brief Najde nejnovější checkpoint (i krátký) s krokem <= @p max_step, který vyhoví @p accept.
     *
     * @param ring         Buffer.
     * @param max_step     Nejvyšší přípustné číslo kroku.
     * @param media_writes Aktuální g_media_writes.
     * @param accept       Dodatečná podmínka (NULL = každý); nevyhovující se přeskočí.
     * @param user         Data pro @p accept.
     * @param[out] out_index Pořadí nalezeného checkpointu; smí být NULL.
     * @return REPLAY_CKPT_FOUND; REPLAY_CKPT_NONE; REPLAY_CKPT_MEDIA_WRITTEN,
     *         když nejbližší vyhovující checkpoint leží před zápisem na médium.
     */
    en_REPLAY_CKPT_FIND replay_ckpt_ring_find_step(const st_REPLAY_CKPT_RING *ring, uint64_t max_step,
                                                   uint32_t media_writes,
                                                   bool (*accept)(const st_REPLAY_CKPT *c, void *user), void *user,
                                                   guint *out_index);

    /**
     * @brief Vloží checkpoint podle polohy (krok, čas, snímek) a novější ponechá.
     *
     * Na rozdíl od replay_ckpt_ring_push() (záznam, rewind) nic novějšího
     * nemaže: použití při přehrávání bez odchýlení (deterministické), kdy
     * vzniká checkpoint mezi uloženými (goto s checkpointem v cíli, krátký
     * checkpoint kroku zpět). Checkpoint téže polohy nahradí. Pak vynutí
     * stropy; ředění smí uvolnit i nový checkpoint.
     *
     * @param ring Inicializovaný buffer.
     * @param c    Checkpoint; buffer převezme `c->snap`, `c->aux` a `c->dbg` (i při zahození je uvolní).
     * @return true = vložen a zůstal, false = ředění ho hned uvolnilo.
     */
    bool replay_ckpt_ring_insert(st_REPLAY_CKPT_RING *ring, const st_REPLAY_CKPT *c);

    /**
     * @brief Je v bufferu checkpoint na hranici snímku @p frame?
     *
     * @param ring  Buffer.
     * @param frame Snímek.
     * @return true, když některý checkpoint s REPLAY_CKPT_F_AT_FRAME má přesně snímek @p frame.
     */
    bool replay_ckpt_ring_has_frame(const st_REPLAY_CKPT_RING *ring, uint32_t frame);

    /**
     * @brief Uvolní checkpointy novější než pořadí @p i (po rewindu nebo seeku zpět).
     * @param ring Buffer.
     * @param i    Pořadí posledního ponechaného.
     */
    void replay_ckpt_ring_truncate_after(st_REPLAY_CKPT_RING *ring, guint i);

    /**
     * @brief Ředění: vybere checkpoint k uvolnění (čistá funkce).
     *
     * Pravidla (v tomto pořadí):
     * 1. Krátkých checkpointů (REPLAY_CKPT_F_SHORT) je víc než
     *    REPLAY_CKPT_MAX_SHORT: nejdéle nepoužitý krátký.
     * 2. Mezi běžnými (ne krátkými) chrání první (začátek osy) a @p dense
     *    nejnovějších. Z ostatních vybere ten, jehož odebráním vznikne
     *    nejmenší mezera vzhledem ke stáří (mezera sousedů ve snímcích děleno
     *    vzdáleností od nejnovějšího běžného); přednost mají kandidáti, u
     *    nichž nová mezera nepřekročí dvojnásobek mezery směrem k přítomnosti.
     *    Rozestup tak do minulosti roste zhruba geometricky.
     * 3. Bez kandidáta: nejdéle nepoužitý krátký, pak nejstarší z hustých,
     *    a až nakonec začátek osy (posune se dopředu).
     *
     * @param items Checkpointy seřazené podle kroku.
     * @param count Počet.
     * @param dense Počet chráněných nejnovějších běžných.
     * @return Index checkpointu k uvolnění; `count` = nic (méně než 2 položky).
     */
    guint replay_ckpt_pick_victim(const st_REPLAY_CKPT *items, guint count, guint dense);

#ifdef __cplusplus
}
#endif

#endif /* REPLAY_CKPT_H */
