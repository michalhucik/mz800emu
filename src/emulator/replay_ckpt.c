/**
 * @file   replay_ckpt.c
 * @brief  Buffer checkpointů záznamu a přehrání vstupů, stropy a ředění (viz replay_ckpt.h).
 */

#include <string.h>

#include "replay_ckpt.h"


/** @brief Položka podle pořadí (0 = nejstarší), bez kontroly rozsahu. */
static st_REPLAY_CKPT *replay_ckpt_at(const st_REPLAY_CKPT_RING *ring, guint i)
{
    return &ring->items[i];
}


/**
 * @brief Porovná polohu dvou checkpointů: krok, pak čas GDG, pak snímek.
 *
 * Ve skutečném běhu rozhoduje krok (každá hranice má jiný). Čas a snímek
 * rozliší checkpointy tam, kde krok stojí (testy, které posouvají snímky
 * bez instrukcí).
 *
 * @return < 0, 0, > 0 jako strcmp().
 */
static int replay_ckpt_cmp(const st_REPLAY_CKPT *a, const st_REPLAY_CKPT *b)
{
    if (a->step != b->step) return (a->step < b->step) ? -1 : 1;
    if (a->ticks != b->ticks) return (a->ticks < b->ticks) ? -1 : 1;
    if (a->frame != b->frame) return (a->frame < b->frame) ? -1 : 1;
    return 0;
}


/** @brief Velikost vlastních dat položky (počítá se do st_REPLAY_CKPT_RING::bytes). */
static size_t replay_ckpt_own(const st_REPLAY_CKPT *c)
{
    return c->snap_size + c->aux_size + c->dbg_size;
}


/** @brief Uvolní stav, doplňková data a stav debuggeru položky (bez úpravy součtu velikostí). */
static void replay_ckpt_free_data(const st_REPLAY_CKPT *c)
{
    if (c->snap)
    {
        if (c->snap_free) c->snap_free(c->snap);
        else g_free(c->snap);
    };
    if (c->aux)
    {
        if (c->aux_free) c->aux_free(c->aux);
        else g_free(c->aux);
    };
    if (c->dbg)
    {
        if (c->dbg_free) c->dbg_free(c->dbg);
        else g_free(c->dbg);
    };
}


/** @brief Uvolní položku na pořadí @p i a posune novější (součet velikostí se sníží). */
static void replay_ckpt_remove(st_REPLAY_CKPT_RING *ring, guint i)
{
    st_REPLAY_CKPT *c = replay_ckpt_at(ring, i);
    ring->bytes -= replay_ckpt_own(c);
    replay_ckpt_free_data(c);
    if (i + 1 < ring->count) memmove(c, c + 1, (ring->count - i - 1) * sizeof(*c));
    ring->count--;
    memset(replay_ckpt_at(ring, ring->count), 0, sizeof(*c));
}


void replay_ckpt_ring_init(st_REPLAY_CKPT_RING *ring, guint capacity)
{
    if (capacity < 1) capacity = 1;
    if (capacity > REPLAY_CKPT_MAX_COUNT) capacity = REPLAY_CKPT_MAX_COUNT;
    memset(ring, 0, sizeof(*ring));
    /* +1: nová položka se nejdřív vloží a teprve pak se vynutí strop */
    ring->items = g_new0(st_REPLAY_CKPT, capacity + 1u);
    ring->page_bytes = g_new0(size_t, 1);
    ring->capacity = capacity;
    ring->dense = REPLAY_CKPT_DENSE;
}


size_t replay_ckpt_ring_total_bytes(const st_REPLAY_CKPT_RING *ring)
{
    return ring->bytes + (ring->page_bytes ? *ring->page_bytes : 0);
}


/** @brief Počet krátkých checkpointů (REPLAY_CKPT_F_SHORT) v bufferu. */
static guint replay_ckpt_short_count(const st_REPLAY_CKPT_RING *ring)
{
    guint n = 0;
    for (guint i = 0; i < ring->count; i++)
    {
        if (replay_ckpt_at(ring, i)->flags & REPLAY_CKPT_F_SHORT) n++;
    };
    return n;
}


/**
 * @brief Vynutí stropy počtu, krátkých checkpointů a paměti ředěním.
 *
 * Paměť se vynucuje, dokud zbývají aspoň dvě položky: strop tak buffer
 * překročí nejvýš o jeden checkpoint.
 */
static void replay_ckpt_enforce(st_REPLAY_CKPT_RING *ring)
{
    while (ring->count > ring->capacity || replay_ckpt_short_count(ring) > REPLAY_CKPT_MAX_SHORT
           || (ring->budget && ring->count > 1 && replay_ckpt_ring_total_bytes(ring) > ring->budget))
    {
        guint v = replay_ckpt_pick_victim(ring->items, ring->count, ring->dense);
        if (v >= ring->count) v = 0;
        replay_ckpt_remove(ring, v);
    };
}


void replay_ckpt_ring_set_limits(st_REPLAY_CKPT_RING *ring, size_t budget, guint dense)
{
    ring->budget = budget;
    ring->dense = dense;
    if (ring->capacity) replay_ckpt_enforce(ring);
}


void replay_ckpt_ring_clear(st_REPLAY_CKPT_RING *ring)
{
    if (!ring->capacity) return;
    while (ring->count) replay_ckpt_remove(ring, ring->count - 1);
    ring->bytes = 0;
}


void replay_ckpt_ring_free(st_REPLAY_CKPT_RING *ring)
{
    replay_ckpt_ring_clear(ring);
    g_free(ring->items);
    /* stránky už nedrží žádný checkpoint: čítač je volný */
    g_free(ring->page_bytes);
    memset(ring, 0, sizeof(*ring));
}


void replay_ckpt_ring_truncate_after(st_REPLAY_CKPT_RING *ring, guint i)
{
    while (ring->count > i + 1) replay_ckpt_remove(ring, ring->count - 1);
}


/** @brief Vloží položku na pořadí @p k (posune novější), nastaví pořadí použití. */
static void replay_ckpt_put(st_REPLAY_CKPT_RING *ring, guint k, const st_REPLAY_CKPT *c)
{
    st_REPLAY_CKPT *slot = replay_ckpt_at(ring, k);
    if (k < ring->count) memmove(slot + 1, slot, (ring->count - k) * sizeof(*slot));
    *slot = *c;
    slot->last_used = ++ring->use_seq;
    ring->count++;
    ring->bytes += replay_ckpt_own(c);
}


void replay_ckpt_ring_push(st_REPLAY_CKPT_RING *ring, const st_REPLAY_CKPT *c)
{
    /* Pořadí podle kroku musí růst: novější checkpoint téhož nebo
     * pozdějšího kroku (po rewindu) nahradí. */
    while (ring->count && replay_ckpt_cmp(replay_ckpt_at(ring, ring->count - 1), c) >= 0)
    {
        replay_ckpt_remove(ring, ring->count - 1);
    };
    replay_ckpt_put(ring, ring->count, c);
    replay_ckpt_enforce(ring);
}


const st_REPLAY_CKPT *replay_ckpt_ring_get(const st_REPLAY_CKPT_RING *ring, guint i)
{
    if (i >= ring->count) return NULL;
    return replay_ckpt_at(ring, i);
}


void replay_ckpt_ring_touch(st_REPLAY_CKPT_RING *ring, guint i)
{
    if (i < ring->count) replay_ckpt_at(ring, i)->last_used = ++ring->use_seq;
}


bool replay_ckpt_ring_insert(st_REPLAY_CKPT_RING *ring, const st_REPLAY_CKPT *c)
{
    /* Pozice: první položka s krokem >= nový. */
    guint k = 0;
    while (k < ring->count && replay_ckpt_cmp(replay_ckpt_at(ring, k), c) < 0) k++;
    if (k < ring->count && replay_ckpt_cmp(replay_ckpt_at(ring, k), c) == 0) replay_ckpt_remove(ring, k);
    replay_ckpt_put(ring, k, c);
    void *mine = c->snap;
    replay_ckpt_enforce(ring);
    for (guint i = 0; i < ring->count; i++)
    {
        if (replay_ckpt_at(ring, i)->snap == mine) return true;
    };
    return false;
}


bool replay_ckpt_ring_has_frame(const st_REPLAY_CKPT_RING *ring, uint32_t frame)
{
    for (guint k = 0; k < ring->count; k++)
    {
        const st_REPLAY_CKPT *c = replay_ckpt_at(ring, k);
        if ((c->flags & REPLAY_CKPT_F_AT_FRAME) && c->frame == frame) return true;
    };
    return false;
}


en_REPLAY_CKPT_FIND replay_ckpt_ring_find(const st_REPLAY_CKPT_RING *ring, uint32_t max_frame,
                                          uint32_t media_writes, guint *out_index)
{
    for (guint k = ring->count; k > 0; k--)
    {
        const st_REPLAY_CKPT *c = replay_ckpt_at(ring, k - 1);
        if (!(c->flags & REPLAY_CKPT_F_AT_FRAME) || c->frame > max_frame) continue;
        if (out_index) *out_index = k - 1;
        return (c->media_writes == media_writes) ? REPLAY_CKPT_FOUND : REPLAY_CKPT_MEDIA_WRITTEN;
    };
    return REPLAY_CKPT_NONE;
}


en_REPLAY_CKPT_FIND replay_ckpt_ring_find_step(const st_REPLAY_CKPT_RING *ring, uint64_t max_step,
                                               uint32_t media_writes,
                                               bool (*accept)(const st_REPLAY_CKPT *c, void *user), void *user,
                                               guint *out_index)
{
    for (guint k = ring->count; k > 0; k--)
    {
        const st_REPLAY_CKPT *c = replay_ckpt_at(ring, k - 1);
        if (c->step > max_step) continue;
        if (accept && !accept(c, user)) continue;
        if (out_index) *out_index = k - 1;
        return (c->media_writes == media_writes) ? REPLAY_CKPT_FOUND : REPLAY_CKPT_MEDIA_WRITTEN;
    };
    return REPLAY_CKPT_NONE;
}


/** @brief Index nejdéle nepoužitého krátkého checkpointu, `count` = žádný. */
static guint replay_ckpt_lru_short(const st_REPLAY_CKPT *items, guint count)
{
    guint best = count;
    for (guint i = 0; i < count; i++)
    {
        if (!(items[i].flags & REPLAY_CKPT_F_SHORT)) continue;
        if (best == count || items[i].last_used < items[best].last_used) best = i;
    };
    return best;
}


guint replay_ckpt_pick_victim(const st_REPLAY_CKPT *items, guint count, guint dense)
{
    if (count < 2) return count;

    /* 1. nadbytečné krátké checkpointy */
    guint shorts = 0;
    for (guint i = 0; i < count; i++)
    {
        if (items[i].flags & REPLAY_CKPT_F_SHORT) shorts++;
    };
    if (shorts > REPLAY_CKPT_MAX_SHORT) return replay_ckpt_lru_short(items, count);

    /* 2. běžné checkpointy: indexy do items, v pořadí kroku */
    guint *reg = g_new(guint, count);
    guint m = 0;
    for (guint i = 0; i < count; i++)
    {
        if (!(items[i].flags & REPLAY_CKPT_F_SHORT)) reg[m++] = i;
    };

    guint victim = count;
    if (m > dense + 1u)
    {
        /* kandidáti j = 1 .. m - dense - 1 (první = začátek osy, posledních dense chráněno) */
        const double newest = (double)items[reg[m - 1]].frame;
        double best_ok = 0.0, best_any = 0.0;
        guint pick_ok = count, pick_any = count;
        for (guint j = 1; j + dense < m; j++)
        {
            double gap = (double)items[reg[j + 1]].frame - (double)items[reg[j - 1]].frame;
            double newer = (j + 2 < m) ? ((double)items[reg[j + 2]].frame - (double)items[reg[j + 1]].frame) : gap;
            double age = newest - (double)items[reg[j]].frame + 1.0;
            double score = gap / age;
            if (pick_any == count || score < best_any)
            {
                best_any = score;
                pick_any = reg[j];
            };
            if (gap <= 2.0 * newer && (pick_ok == count || score < best_ok))
            {
                best_ok = score;
                pick_ok = reg[j];
            };
        };
        victim = (pick_ok != count) ? pick_ok : pick_any;
    };

    /* 3. bez kandidáta: krátký, nejstarší z hustých, nakonec začátek osy */
    if (victim == count && shorts) victim = replay_ckpt_lru_short(items, count);
    if (victim == count && m >= 3) victim = reg[1];
    if (victim == count && m >= 1) victim = reg[0];
    g_free(reg);
    return victim;
}
