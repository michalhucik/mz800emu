/**
 * @file test_replay_ckpt.c
 * @brief Unit testy bufferu checkpointů (stropy, ředění) (replay_ckpt.c)
 *        a zkrácení záznamu při rewindu (replay_data_truncate()).
 *
 * Pokrývá: přidání a ředění při plném bufferu a při rozpočtu (součet
 * velikostí), náhradu checkpointu téhož nebo pozdějšího snímku, hledání
 * nejnovějšího checkpointu do snímku, blokaci zápisem na médium (i pro
 * starší checkpointy), odebrání novějších po rewindu, zkrácení událostí,
 * hashů a médií záznamu včetně příznaku událostí debuggeru.
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <string.h>

#include "emulator/replay_ckpt.h"
#include "emulator/replay_format.h"

void setUp(void) {}
void tearDown(void) {}


/** @brief Checkpoint snímku @p frame se snapshotem velikosti @p size. */
static st_REPLAY_CKPT make(uint32_t frame, size_t size, uint32_t media_writes)
{
    st_REPLAY_CKPT c;
    memset(&c, 0, sizeof(c));
    c.frame = frame;
    c.step = (uint64_t)frame * 1000u;
    c.ticks = (uint64_t)frame * 354432u;
    c.flags = REPLAY_CKPT_F_AT_FRAME;
    c.snap = g_malloc0(size);
    c.snap_size = size;
    c.media_writes = media_writes;
    return c;
}


/** @test Plný buffer: začátek osy zůstane, uvolní se nejstarší z hustých; součet velikostí sedí. */
static void test_ring_evicts_oldest(void)
{
    st_REPLAY_CKPT_RING r;
    replay_ckpt_ring_init(&r, 3);
    for (uint32_t f = 0; f < 5; f++)
    {
        st_REPLAY_CKPT c = make(f * 250, 100 + f, 0);
        replay_ckpt_ring_push(&r, &c);
    };
    TEST_ASSERT_EQUAL_UINT(3, r.count);
    TEST_ASSERT_EQUAL_UINT32(0, replay_ckpt_ring_get(&r, 0)->frame);
    TEST_ASSERT_EQUAL_UINT32(750, replay_ckpt_ring_get(&r, 1)->frame);
    TEST_ASSERT_EQUAL_UINT32(1000, replay_ckpt_ring_get(&r, 2)->frame);
    TEST_ASSERT_NULL(replay_ckpt_ring_get(&r, 3));
    TEST_ASSERT_EQUAL_UINT(100 + 103 + 104, r.bytes);
    replay_ckpt_ring_free(&r);
    TEST_ASSERT_EQUAL_UINT(0, r.capacity);
}


/** @test Checkpoint téhož nebo staršího snímku nahradí novější (po rewindu). */
static void test_ring_replaces_newer(void)
{
    st_REPLAY_CKPT_RING r;
    replay_ckpt_ring_init(&r, 10);
    for (uint32_t f = 0; f < 4; f++)
    {
        st_REPLAY_CKPT c = make(f * 250, 10, 0);
        replay_ckpt_ring_push(&r, &c);
    };
    st_REPLAY_CKPT c = make(500, 20, 0);
    replay_ckpt_ring_push(&r, &c);
    TEST_ASSERT_EQUAL_UINT(3, r.count);
    TEST_ASSERT_EQUAL_UINT32(500, replay_ckpt_ring_get(&r, 2)->frame);
    TEST_ASSERT_EQUAL_UINT(10 + 10 + 20, r.bytes);
    replay_ckpt_ring_free(&r);
}


/** @test Dotaz na checkpoint konkrétního snímku. */
static void test_ring_has_frame(void)
{
    st_REPLAY_CKPT_RING r;
    replay_ckpt_ring_init(&r, 10);
    for (uint32_t f = 1; f <= 3; f++)
    {
        st_REPLAY_CKPT c = make(f * 250, 1, 0);
        replay_ckpt_ring_push(&r, &c);
    };
    TEST_ASSERT_TRUE(replay_ckpt_ring_has_frame(&r, 250));
    TEST_ASSERT_TRUE(replay_ckpt_ring_has_frame(&r, 750));
    TEST_ASSERT_FALSE(replay_ckpt_ring_has_frame(&r, 500 + 1));
    TEST_ASSERT_FALSE(replay_ckpt_ring_has_frame(&r, 0));
    replay_ckpt_ring_clear(&r);
    TEST_ASSERT_FALSE(replay_ckpt_ring_has_frame(&r, 250));
    replay_ckpt_ring_free(&r);
}


/** @test Vložení podle snímku: novější zůstanou, týž snímek nahradí, plný buffer. */
static void test_ring_insert(void)
{
    st_REPLAY_CKPT_RING r;
    replay_ckpt_ring_init(&r, 4);
    st_REPLAY_CKPT a = make(0, 1, 0), b = make(250, 1, 0), c = make(500, 1, 0);
    replay_ckpt_ring_push(&r, &a);
    replay_ckpt_ring_push(&r, &b);
    replay_ckpt_ring_push(&r, &c);
    st_REPLAY_CKPT m = make(300, 2, 0);
    TEST_ASSERT_TRUE(replay_ckpt_ring_insert(&r, &m));
    TEST_ASSERT_EQUAL_UINT(4, r.count);
    TEST_ASSERT_EQUAL_UINT32(300, replay_ckpt_ring_get(&r, 2)->frame);
    TEST_ASSERT_EQUAL_UINT32(500, replay_ckpt_ring_get(&r, 3)->frame);
    TEST_ASSERT_EQUAL_UINT(1 + 1 + 2 + 1, r.bytes);
    /* Týž snímek nahradí (velikost se přepočte). */
    st_REPLAY_CKPT m2 = make(300, 5, 0);
    TEST_ASSERT_TRUE(replay_ckpt_ring_insert(&r, &m2));
    TEST_ASSERT_EQUAL_UINT(4, r.count);
    TEST_ASSERT_EQUAL_UINT(1 + 1 + 5 + 1, r.bytes);
    /* Plný buffer: začátek osy (0) zůstane, uvolní se nejstarší z hustých (250). */
    st_REPLAY_CKPT n = make(400, 1, 0);
    TEST_ASSERT_TRUE(replay_ckpt_ring_insert(&r, &n));
    TEST_ASSERT_EQUAL_UINT(4, r.count);
    TEST_ASSERT_EQUAL_UINT32(0, replay_ckpt_ring_get(&r, 0)->frame);
    TEST_ASSERT_EQUAL_UINT32(300, replay_ckpt_ring_get(&r, 1)->frame);
    TEST_ASSERT_EQUAL_UINT32(400, replay_ckpt_ring_get(&r, 2)->frame);
    TEST_ASSERT_EQUAL_UINT32(500, replay_ckpt_ring_get(&r, 3)->frame);
    /* Plný buffer a nový hned za začátkem: ředění uvolní právě jeho. */
    st_REPLAY_CKPT o = make(100, 1, 0);
    TEST_ASSERT_FALSE(replay_ckpt_ring_insert(&r, &o));
    TEST_ASSERT_EQUAL_UINT32(300, replay_ckpt_ring_get(&r, 1)->frame);
    TEST_ASSERT_EQUAL_UINT(1 + 5 + 1 + 1, r.bytes);
    /* Nový za všemi = jako push. */
    st_REPLAY_CKPT z = make(900, 1, 0);
    TEST_ASSERT_TRUE(replay_ckpt_ring_insert(&r, &z));
    TEST_ASSERT_EQUAL_UINT32(900, replay_ckpt_ring_get(&r, 3)->frame);
    TEST_ASSERT_EQUAL_UINT32(0, replay_ckpt_ring_get(&r, 0)->frame);
    TEST_ASSERT_EQUAL_UINT32(400, replay_ckpt_ring_get(&r, 1)->frame);
    replay_ckpt_ring_free(&r);
}


/** @test Hledání do snímku a blokace zápisem na médium. */
static void test_ring_find(void)
{
    st_REPLAY_CKPT_RING r;
    replay_ckpt_ring_init(&r, 10);
    st_REPLAY_CKPT c0 = make(0, 1, 5);
    st_REPLAY_CKPT c1 = make(250, 1, 5);
    st_REPLAY_CKPT c2 = make(500, 1, 7);
    replay_ckpt_ring_push(&r, &c0);
    replay_ckpt_ring_push(&r, &c1);
    replay_ckpt_ring_push(&r, &c2);

    guint i = 99;
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_FOUND, replay_ckpt_ring_find(&r, 600, 7, &i));
    TEST_ASSERT_EQUAL_UINT(2, i);
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_FOUND, replay_ckpt_ring_find(&r, 499, 5, &i));
    TEST_ASSERT_EQUAL_UINT(1, i);
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_FOUND, replay_ckpt_ring_find(&r, 0, 5, &i));
    TEST_ASSERT_EQUAL_UINT(0, i);
    /* Zápis na médium po 500: nejbližší i starší nejdou použít. */
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_MEDIA_WRITTEN, replay_ckpt_ring_find(&r, 600, 8, &i));
    TEST_ASSERT_EQUAL_UINT(2, i);
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_MEDIA_WRITTEN, replay_ckpt_ring_find(&r, 300, 7, &i));
    TEST_ASSERT_EQUAL_UINT(1, i);

    replay_ckpt_ring_truncate_after(&r, 0);
    TEST_ASSERT_EQUAL_UINT(1, r.count);
    TEST_ASSERT_EQUAL_UINT(1, r.bytes);
    replay_ckpt_ring_clear(&r);
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_NONE, replay_ckpt_ring_find(&r, 1000, 5, NULL));
    replay_ckpt_ring_free(&r);
}


/**
 * @test Ředění při rozpočtu: paměť pod stropem, začátek osy a husté
 *       checkpointy zůstanou, rozestup do minulosti roste, sousední mezery
 *       se liší nejvýš dvojnásobně.
 */
static void test_ring_dilution_budget(void)
{
    st_REPLAY_CKPT_RING r;
    replay_ckpt_ring_init(&r, REPLAY_CKPT_MAX_COUNT);
    const guint dense = 4;
    replay_ckpt_ring_set_limits(&r, 20u * 1000u, dense);
    for (uint32_t i = 0; i < 400; i++)
    {
        st_REPLAY_CKPT c = make(i * 50u, 1000, 0);
        replay_ckpt_ring_push(&r, &c);
        TEST_ASSERT_TRUE(replay_ckpt_ring_total_bytes(&r) <= r.budget);
    };
    TEST_ASSERT_EQUAL_UINT(20, r.count);
    TEST_ASSERT_EQUAL_UINT32(0, replay_ckpt_ring_get(&r, 0)->frame);
    for (guint k = 0; k < dense; k++)
    {
        TEST_ASSERT_EQUAL_UINT32((399u - k) * 50u, replay_ckpt_ring_get(&r, r.count - 1 - k)->frame);
    };
    /* mezery od nejnovější: neklesají do minulosti a rostou nejvýš 2x
     * (mezi začátkem osy a druhým nejstarším se neměří: začátek se neředí) */
    uint32_t prev_gap = 0;
    for (guint k = r.count - 1; k >= 2; k--)
    {
        uint32_t gap = replay_ckpt_ring_get(&r, k)->frame - replay_ckpt_ring_get(&r, k - 1)->frame;
        TEST_ASSERT_TRUE(gap >= prev_gap);
        if (prev_gap) TEST_ASSERT_TRUE(gap <= 2u * prev_gap);
        prev_gap = gap;
    };
    TEST_ASSERT_TRUE(prev_gap >= 8u * 50u);
    replay_ckpt_ring_free(&r);
}


/** @test Krátké checkpointy: nejvýš REPLAY_CKPT_MAX_SHORT, nejdéle nepoužitý odchází. */
static void test_ring_short_lru(void)
{
    st_REPLAY_CKPT_RING r;
    replay_ckpt_ring_init(&r, 100);
    for (uint32_t f = 0; f < 3; f++)
    {
        st_REPLAY_CKPT c = make(f * 50u, 1, 0);
        replay_ckpt_ring_push(&r, &c);
    };
    for (uint32_t k = 0; k < REPLAY_CKPT_MAX_SHORT; k++)
    {
        st_REPLAY_CKPT s = make(10u + k * 10u, 1, 0);
        s.flags = REPLAY_CKPT_F_SHORT;
        TEST_ASSERT_TRUE(replay_ckpt_ring_insert(&r, &s));
    };
    TEST_ASSERT_EQUAL_UINT(3 + REPLAY_CKPT_MAX_SHORT, r.count);
    /* první krátký (snímek 10) použít: nejdéle nepoužitý je pak snímek 20 */
    guint i = 99;
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_FOUND, replay_ckpt_ring_find_step(&r, 10u * 1000u, 0, NULL, NULL, &i));
    TEST_ASSERT_EQUAL_UINT32(10, replay_ckpt_ring_get(&r, i)->frame);
    replay_ckpt_ring_touch(&r, i);
    st_REPLAY_CKPT s = make(60, 1, 0);
    s.flags = REPLAY_CKPT_F_SHORT;
    TEST_ASSERT_TRUE(replay_ckpt_ring_insert(&r, &s));
    TEST_ASSERT_EQUAL_UINT(3 + REPLAY_CKPT_MAX_SHORT, r.count);
    bool has20 = false, has10 = false;
    for (guint k = 0; k < r.count; k++)
    {
        if (replay_ckpt_ring_get(&r, k)->frame == 20) has20 = true;
        if (replay_ckpt_ring_get(&r, k)->frame == 10) has10 = true;
    };
    TEST_ASSERT_FALSE(has20);
    TEST_ASSERT_TRUE(has10);
    /* seek a rewind krátké nevidí: snímek 15 najde jen 0 */
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_FOUND, replay_ckpt_ring_find(&r, 15, 0, &i));
    TEST_ASSERT_EQUAL_UINT32(0, replay_ckpt_ring_get(&r, i)->frame);
    TEST_ASSERT_FALSE(replay_ckpt_ring_has_frame(&r, 10));
    replay_ckpt_ring_free(&r);
}


/** @brief Podmínka pro replay_ckpt_ring_find_step(): jen checkpointy na hranici snímku. */
static bool accept_at_frame(const st_REPLAY_CKPT *c, void *user)
{
    (void)user;
    return (c->flags & REPLAY_CKPT_F_AT_FRAME) != 0;
}


/** @test Hledání podle kroku: krátký i běžný, podmínka, blokace médiem. */
static void test_ring_find_step(void)
{
    st_REPLAY_CKPT_RING r;
    replay_ckpt_ring_init(&r, 10);
    st_REPLAY_CKPT a = make(0, 1, 3), b = make(50, 1, 3);
    replay_ckpt_ring_push(&r, &a);
    replay_ckpt_ring_push(&r, &b);
    st_REPLAY_CKPT s = make(70, 1, 3);
    s.flags = REPLAY_CKPT_F_SHORT;
    TEST_ASSERT_TRUE(replay_ckpt_ring_insert(&r, &s));
    guint i = 99;
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_FOUND, replay_ckpt_ring_find_step(&r, 80u * 1000u, 3, NULL, NULL, &i));
    TEST_ASSERT_EQUAL_UINT32(70, replay_ckpt_ring_get(&r, i)->frame);
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_FOUND,
                          replay_ckpt_ring_find_step(&r, 80u * 1000u, 3, accept_at_frame, NULL, &i));
    TEST_ASSERT_EQUAL_UINT32(50, replay_ckpt_ring_get(&r, i)->frame);
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_FOUND, replay_ckpt_ring_find_step(&r, 50u * 1000u, 3, NULL, NULL, &i));
    TEST_ASSERT_EQUAL_UINT32(50, replay_ckpt_ring_get(&r, i)->frame);
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_MEDIA_WRITTEN, replay_ckpt_ring_find_step(&r, 80u * 1000u, 4, NULL, NULL, &i));
    replay_ckpt_ring_clear(&r);
    TEST_ASSERT_EQUAL_INT(REPLAY_CKPT_NONE, replay_ckpt_ring_find_step(&r, 80u * 1000u, 3, NULL, NULL, &i));
    replay_ckpt_ring_free(&r);
}


/** @test Kapacita se ořízne na 1 .. REPLAY_CKPT_MAX_COUNT. */
static void test_ring_capacity_clamp(void)
{
    st_REPLAY_CKPT_RING r;
    replay_ckpt_ring_init(&r, 0);
    TEST_ASSERT_EQUAL_UINT(1, r.capacity);
    replay_ckpt_ring_free(&r);
    replay_ckpt_ring_init(&r, REPLAY_CKPT_MAX_COUNT + 5);
    TEST_ASSERT_EQUAL_UINT(REPLAY_CKPT_MAX_COUNT, r.capacity);
    replay_ckpt_ring_free(&r);
}


/** @test Zkrácení záznamu: události, hashe, média a příznak debuggeru. */
static void test_data_truncate(void)
{
    st_REPLAY_DATA *d = replay_data_new();
    st_REPLAY_EVENT ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = REPLAY_EV_AUTOTYPE;
    ev.text = (char *)"LOAD";
    replay_data_add_event(d, &ev);
    memset(&ev, 0, sizeof(ev));
    ev.kind = REPLAY_EV_DBG;
    ev.frame = 300;
    ev.cmd = (char *)"mem_write";
    ev.args_json = (char *)"{}";
    replay_data_add_event(d, &ev);
    TEST_ASSERT_TRUE(d->has_debugger_events);
    st_REPLAY_HASH_ROW row;
    memset(&row, 0, sizeof(row));
    replay_data_add_hash(d, &row);
    row.frame = 300;
    replay_data_add_hash(d, &row);
    static const uint8_t data[4] = { 1, 2, 3, 4 };
    TEST_ASSERT_EQUAL_INT(0, replay_data_add_media(d, "fdc0.0", "a.dsk", data, 4, NULL, false));
    TEST_ASSERT_EQUAL_INT(1, replay_data_add_media(d, "cmthack.0", "b.mzf", data, 4, NULL, true));

    replay_data_truncate(d, 1, 1, 1);
    TEST_ASSERT_EQUAL_UINT(1, d->events->len);
    TEST_ASSERT_EQUAL_STRING("LOAD", g_array_index(d->events, st_REPLAY_EVENT, 0).text);
    TEST_ASSERT_FALSE(d->has_debugger_events);
    TEST_ASSERT_EQUAL_UINT(1, d->hashes->len);
    TEST_ASSERT_EQUAL_UINT(1, d->media->len);
    TEST_ASSERT_NULL(replay_data_find_media(d, "cmthack.0"));
    TEST_ASSERT_NOT_NULL(replay_data_find_media(d, "fdc0.0"));

    /* Větší délky než obsah = beze změny. */
    replay_data_truncate(d, 10, 10, 10);
    TEST_ASSERT_EQUAL_UINT(1, d->events->len);
    replay_data_free(d);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_ring_evicts_oldest);
    RUN_TEST(test_ring_replaces_newer);
    RUN_TEST(test_ring_has_frame);
    RUN_TEST(test_ring_insert);
    RUN_TEST(test_ring_find);
    RUN_TEST(test_ring_dilution_budget);
    RUN_TEST(test_ring_short_lru);
    RUN_TEST(test_ring_find_step);
    RUN_TEST(test_ring_capacity_clamp);
    RUN_TEST(test_data_truncate);
    int result = UNITY_END();
    mztest_teardown();
    return result;
}
