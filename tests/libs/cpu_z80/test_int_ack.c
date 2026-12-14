/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_int_ack.c
 * @brief Výsledek přijetí INT nezávislý na nové žádosti z callbacku přijetí
 *        a čas (op_tstate), který callbacky přijetí vidí.
 *
 * Nová žádost zadaná v intack_cb (z80_int i z80_irq) patří dalšímu přijetí:
 * nesmí převzít vektor právě přijímané žádosti (dřív z80_int bez intread_cb
 * dostalo starý vektor 42h místo 00h, emu-experiments z80-redcode3, nález 1)
 * a nesmí změnit int_ack_vector, podle kterého hostitel zapisuje log
 * a rámec callstacku. Callbacky přijetí vidí op_tstate = 0 (začátek cyklu
 * potvrzení), ne čas předchozí instrukce (nález 3b).
 *
 * IM 2: I = 80h, tabulka 8000h -> 6000h, 8042h -> 7000h, 8010h -> 5000h.
 * Obsluhy 6000h, 7000h a 5000h: EI, NOP, NOP. Program 2000h: NOP (žádost
 * čeká už před prvním krokem, takže se přijme dřív, než se provede). SP =
 * F000h, IFF1 = IFF2 = 1, interní obsluha přerušení (přijetí v z80_step
 * nebo z80_execute).
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "libs/cpu-z80/z80.h"


static uint8_t g_mem[0x10000];

/** @brief Co zadá intack_cb při prvním potvrzení: 0 nic, 1 z80_int, 2 z80_irq. */
static int     g_req_kind;
static uint8_t g_req_vec;
static int     g_ack_n;

/** @brief Hodnota, kterou vrací intread_cb (jen u instance s callbackem). */
static uint8_t g_bus;

/** @brief op_tstate viděný v callbacích přijetí (-1 = nevoláno). */
static int g_ack_tstate;
static int g_read_tstate;

static uint8_t t_mread(struct z80_s *c, uint16_t a, int m1, void *u)
{ (void)c; (void)m1; (void)u; return g_mem[a]; }

static void t_mwrite(struct z80_s *c, uint16_t a, uint8_t v, void *u)
{ (void)c; (void)u; g_mem[a] = v; }

static uint8_t t_pread(struct z80_s *c, uint16_t p, void *u)
{ (void)c; (void)p; (void)u; return 0xFF; }

static void t_pwrite(struct z80_s *c, uint16_t p, uint8_t v, void *u)
{ (void)c; (void)p; (void)v; (void)u; }

static uint8_t t_intread(struct z80_s *c, void *u)
{
    (void)u;
    g_read_tstate = c->op_tstate;
    return g_bus;
}

/** @brief intack_cb: při prvním potvrzení zadá novou žádost (g_req_kind). */
static void t_intack(z80_t *c, void *u)
{
    (void)u;
    g_ack_tstate = c->op_tstate;
    if (g_ack_n++ != 0) return;
    if (g_req_kind == 1) z80_int(c);
    else if (g_req_kind == 2) z80_irq(c, g_req_vec);
}

/** @brief Zápis slova do paměti testu. */
static void put16(uint16_t a, uint16_t v)
{
    g_mem[a] = (uint8_t)v;
    g_mem[(uint16_t)(a + 1)] = (uint8_t)(v >> 8);
}

/** @brief Instance v IM 2 podle hlavičky; with_intread = připojit intread_cb. */
static z80_t *make_cpu(bool with_intread)
{
    z80_t *c = z80_create(t_mread, NULL, t_mwrite, NULL, t_pread, NULL,
                          t_pwrite, NULL, with_intread ? t_intread : NULL, NULL);
    TEST_ASSERT_NOT_NULL(c);
    z80_set_intack(c, t_intack, NULL);
    c->pc = 0x2000;
    c->sp = 0xF000;
    c->i = 0x80;
    c->im = 2;
    c->iff1 = 1;
    c->iff2 = 1;
    return c;
}

void setUp(void)
{
    memset(g_mem, 0, sizeof(g_mem));
    put16(0x8000, 0x6000);
    put16(0x8042, 0x7000);
    put16(0x8010, 0x5000);
    const uint16_t isr[] = { 0x6000, 0x7000, 0x5000 };
    for (int i = 0; i < 3; i++) g_mem[isr[i]] = 0xFB;   /* EI, pak NOP, NOP */
    g_req_kind = 0;
    g_req_vec = 0;
    g_ack_n = 0;
    g_bus = 0x00;
    g_ack_tstate = -1;
    g_read_tstate = -1;
}

void tearDown(void) { }

/** @brief Jeden krok: z80_step, nebo dávka s rozpočtem 1 T. */
static void run1(z80_t *c, bool batch)
{
    if (batch) z80_execute(c, 1);
    else z80_step(c);
}

/**
 * @brief Dvě přijetí: první z žádosti first (vec, explicitní / ze sběrnice),
 *        druhé z žádosti zadané v intack_cb. Ověří cíle a pole přijetí.
 */
static void two_accepts(bool with_intread, bool batch, bool first_explicit,
                        uint8_t first_vec, uint16_t want1, uint8_t ack1,
                        uint16_t want2, uint8_t ack2, bool explicit2)
{
    z80_t *c = make_cpu(with_intread);
    if (first_explicit) z80_irq(c, first_vec);
    else z80_int(c);

    /* Interní obsluha: krok žádost přijme na vstupu a provede první
     * instrukci obsluhy (EI). */
    run1(c, batch);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE((uint16_t)(want1 + 1), c->pc, "first target + EI");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(ack1, c->int_ack_vector, "first int_ack_vector");
    TEST_ASSERT_EQUAL_MESSAGE(first_explicit, c->int_ack_explicit, "first int_ack_explicit");
    TEST_ASSERT_TRUE_MESSAGE(c->int_pending, "second request pending");

    /* NOP (odklad po EI končí) a na jeho konci přijetí druhé žádosti. */
    run1(c, batch);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(want2, c->pc, "second target");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(ack2, c->int_ack_vector, "second int_ack_vector");
    TEST_ASSERT_EQUAL_MESSAGE(explicit2, c->int_ack_explicit, "second int_ack_explicit");
    /* Návrat z první obsluhy: za EI a NOP (want1 + 2). */
    TEST_ASSERT_EQUAL_HEX16((uint16_t)(want1 + 2),
                            (uint16_t)(g_mem[c->sp] | (g_mem[(uint16_t)(c->sp + 1)] << 8)));
    z80_destroy(c);
}

/** @test z80_irq(42h), v ACK z80_int bez intread_cb: druhé přijetí vektor 00h. */
void test_int_during_ack_without_intread(void)
{
    g_req_kind = 1;
    two_accepts(false, false, true, 0x42, 0x7000, 0x42, 0x6000, 0x00, false);
    setUp();
    g_req_kind = 1;
    two_accepts(false, true, true, 0x42, 0x7000, 0x42, 0x6000, 0x00, false);
}

/** @test z80_int bez intread_cb (00h), v ACK z80_irq(42h): druhé přijetí 42h. */
void test_irq_during_ack_after_bus_request(void)
{
    g_req_kind = 2;
    g_req_vec = 0x42;
    two_accepts(false, false, false, 0, 0x6000, 0x00, 0x7000, 0x42, true);
    setUp();
    g_req_kind = 2;
    g_req_vec = 0x42;
    two_accepts(false, true, false, 0, 0x6000, 0x00, 0x7000, 0x42, true);
}

/** @test Explicitní 00h, v ACK z80_irq(42h): první 00h, druhé 42h. */
void test_irq_during_ack_after_explicit_zero(void)
{
    g_req_kind = 2;
    g_req_vec = 0x42;
    two_accepts(true, false, true, 0x00, 0x6000, 0x00, 0x7000, 0x42, true);
    setUp();
    g_req_kind = 2;
    g_req_vec = 0x42;
    two_accepts(true, true, true, 0x00, 0x6000, 0x00, 0x7000, 0x42, true);
}

/** @test Zdroj s nenulovým bajtem (10h), v ACK z80_int: obě přijetí čtou zdroj. */
void test_int_during_ack_with_intread(void)
{
    g_req_kind = 1;
    g_bus = 0x10;
    two_accepts(true, false, false, 0, 0x5000, 0x10, 0x5000, 0x10, false);
    setUp();
    g_req_kind = 1;
    g_bus = 0x10;
    two_accepts(true, true, false, 0, 0x5000, 0x10, 0x5000, 0x10, false);
}

/** @test Bez nové žádosti zůstává int_vector po přijetí = použitý vektor. */
void test_int_vector_after_accept_unchanged_meaning(void)
{
    z80_t *c = make_cpu(true);
    g_bus = 0x42;
    z80_int(c);
    z80_step(c);                       /* přijetí a EI na 7000h */
    TEST_ASSERT_EQUAL_HEX16(0x7001, c->pc);
    TEST_ASSERT_EQUAL_HEX8(0x42, c->int_vector);
    TEST_ASSERT_EQUAL_HEX8(0x42, c->int_ack_vector);
    TEST_ASSERT_EQUAL_UINT8(2, c->int_ack_im);
    TEST_ASSERT_FALSE(c->int_pending);
    z80_destroy(c);
}

/** @brief Přijetí v IM 1 po instrukci op (externí obsluha), vrací T přijetí. */
static int ack_after(uint8_t op)
{
    z80_t *c = make_cpu(true);
    c->im = 1;
    c->external_int_handling = true;
    g_mem[0x2000] = op;
    z80_step(c);
    z80_int(c);
    int t = z80_process_interrupt(c);
    TEST_ASSERT_EQUAL_HEX16(0x0038, c->pc);
    z80_destroy(c);
    return t;
}

/** @test intack_cb a intread_cb vidí op_tstate = 0 po NOP i po LD BC,nn. */
void test_callbacks_see_start_of_ack(void)
{
    TEST_ASSERT_EQUAL_INT(13, ack_after(0x00));
    TEST_ASSERT_EQUAL_INT(0, g_ack_tstate);
    TEST_ASSERT_EQUAL_INT(0, g_read_tstate);
    setUp();
    TEST_ASSERT_EQUAL_INT(13, ack_after(0x01));
    TEST_ASSERT_EQUAL_INT(0, g_ack_tstate);
    TEST_ASSERT_EQUAL_INT(0, g_read_tstate);
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_int_during_ack_without_intread);
    RUN_TEST(test_irq_during_ack_after_bus_request);
    RUN_TEST(test_irq_during_ack_after_explicit_zero);
    RUN_TEST(test_int_during_ack_with_intread);
    RUN_TEST(test_int_vector_after_accept_unchanged_meaning);
    RUN_TEST(test_callbacks_see_start_of_ack);
    return UNITY_END();
}
