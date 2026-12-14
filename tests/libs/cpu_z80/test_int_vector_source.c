/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_int_vector_source.c
 * @brief Zdroj vektoru maskovaného přerušení: explicitní (z80_irq, i 00h)
 *        proti čtení ze sběrnice (z80_int, callback intread_cb).
 *
 * Dřív rozhodovala podmínka int_vector == 0, takže z80_irq(cpu, 0x00) četlo
 * vektor ze sběrnice (v emulátoru injekce IRQ z debuggeru s vektorem 00h
 * vzala ducha sběrnice nebo vektor PIO). Nově rozhoduje příznak
 * int_vector_valid.
 *
 * IM 2, I = 80h, na 8000h záznam 6000h, na 8042h záznam 7000h; callback
 * intread_cb počítá volání a vrací g_bus.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "libs/cpu-z80/z80.h"


static uint8_t g_mem[0x10000];
static uint8_t g_bus;           /**< Co vrátí intread_cb. */
static int     g_intread_calls;
static int     g_intack_calls;
static bool    g_irq_from_intack; /**< intack_cb jednou zadá z80_irq(0x42). */

static uint8_t test_mread(struct z80_s *cpu, uint16_t addr, int m1, void *u)
{ (void)cpu; (void)m1; (void)u; return g_mem[addr]; }

static void test_mwrite(struct z80_s *cpu, uint16_t addr, uint8_t v, void *u)
{ (void)cpu; (void)u; g_mem[addr] = v; }

static uint8_t test_pread(struct z80_s *cpu, uint16_t port, void *u)
{ (void)cpu; (void)port; (void)u; return 0xFF; }

static void test_pwrite(struct z80_s *cpu, uint16_t port, uint8_t v, void *u)
{ (void)cpu; (void)port; (void)v; (void)u; }

static uint8_t test_intread(struct z80_s *cpu, void *u)
{ (void)cpu; (void)u; g_intread_calls++; return g_bus; }

static void test_intack(struct z80_s *cpu, void *u)
{
    (void)u;
    g_intack_calls++;
    if (g_irq_from_intack) {
        g_irq_from_intack = false;
        z80_irq(cpu, 0x42);
    }
}


static z80_t *g_cpu;

void setUp(void)
{
    memset(g_mem, 0, sizeof(g_mem));
    g_bus = 0xFF;
    g_intread_calls = 0;
    g_intack_calls = 0;
    g_irq_from_intack = false;
    g_cpu = z80_create(test_mread, NULL, test_mwrite, NULL,
                       test_pread, NULL, test_pwrite, NULL,
                       test_intread, NULL);
    TEST_ASSERT_NOT_NULL(g_cpu);
    z80_set_intack(g_cpu, test_intack, NULL);
    g_cpu->external_int_handling = true;
    g_mem[0x8000] = 0x00; g_mem[0x8001] = 0x60;   /* vektor 00h -> 6000h */
    g_mem[0x8042] = 0x00; g_mem[0x8043] = 0x70;   /* vektor 42h -> 7000h */
    g_cpu->pc = 0x2000;
    g_cpu->sp = 0xF000;
    g_cpu->im = 2;
    g_cpu->i = 0x80;
    g_cpu->iff1 = 1;
    g_cpu->iff2 = 1;
}

void tearDown(void)
{
    z80_destroy(g_cpu);
    g_cpu = NULL;
}


/** @brief Přijme čekající žádost; ověří 19 T (IM 2) nebo 13 T (IM 1). */
static void accept(void)
{
    int t = z80_process_interrupt(g_cpu);
    TEST_ASSERT_EQUAL_INT(g_cpu->im == 2 ? 19 : 13, t);
}

/** @brief Řádek tabulky: žádost, co vrací sběrnice, počet volání, cíl. */
static void check_row(bool explicit_req, uint8_t vec, uint8_t bus,
                      int want_calls, uint16_t want_pc)
{
    g_bus = bus;
    if (explicit_req) z80_irq(g_cpu, vec); else z80_int(g_cpu);
    accept();
    TEST_ASSERT_EQUAL_INT_MESSAGE(want_calls, g_intread_calls, "intread_cb calls");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_intack_calls, "intack_cb calls");
    TEST_ASSERT_EQUAL_HEX16(want_pc, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(want_pc, g_cpu->wz.w);
    TEST_ASSERT_FALSE(g_cpu->int_pending);
    TEST_ASSERT_FALSE(g_cpu->int_vector_valid);
}

/** @test z80_irq(00h), sběrnice by dala 42h: callback se nevolá, cíl 6000h. */
void test_irq_00_is_explicit(void)
{
    check_row(true, 0x00, 0x42, 0, 0x6000);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_cpu->int_vector);   /* použitý vektor */
}

/** @test z80_irq(42h), sběrnice 00h: callback se nevolá, cíl 7000h. */
void test_irq_42_is_explicit(void) { check_row(true, 0x42, 0x00, 0, 0x7000); }

/** @test z80_int, sběrnice 42h: jedno čtení, cíl 7000h, int_vector = 42h. */
void test_int_reads_bus_42(void)
{
    check_row(false, 0, 0x42, 1, 0x7000);
    TEST_ASSERT_EQUAL_HEX8(0x42, g_cpu->int_vector);
}

/** @test z80_int, sběrnice 00h: jedno čtení, cíl 6000h. */
void test_int_reads_bus_00(void) { check_row(false, 0, 0x00, 1, 0x6000); }

/** @test IM 1 skončí na 0038h pro explicitní i čtený vektor. */
void test_im1_always_0038(void)
{
    g_cpu->im = 1;
    z80_irq(g_cpu, 0x00);
    accept();
    TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);

    g_cpu->iff1 = g_cpu->iff2 = 1;
    z80_int(g_cpu);
    accept();
    TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
    TEST_ASSERT_EQUAL_INT(2, g_intack_calls);
}

/** @test Přepis čekající žádosti: pozdější volání platí (irq -> int čte sběrnici). */
void test_override_irq_then_int(void)
{
    g_bus = 0x42;
    z80_irq(g_cpu, 0x00);
    z80_int(g_cpu);
    accept();
    TEST_ASSERT_EQUAL_INT(1, g_intread_calls);
    TEST_ASSERT_EQUAL_HEX16(0x7000, g_cpu->pc);
}

/** @test Přepis čekající žádosti: int -> irq(00h) je explicitní. */
void test_override_int_then_irq00(void)
{
    g_bus = 0x42;
    z80_int(g_cpu);
    z80_irq(g_cpu, 0x00);
    accept();
    TEST_ASSERT_EQUAL_INT(0, g_intread_calls);
    TEST_ASSERT_EQUAL_HEX16(0x6000, g_cpu->pc);
}

/** @test Dvě přerušení po sobě s různým zdrojem. */
void test_two_requests_different_source(void)
{
    g_bus = 0x42;
    z80_irq(g_cpu, 0x00);
    accept();
    TEST_ASSERT_EQUAL_HEX16(0x6000, g_cpu->pc);
    g_cpu->iff1 = g_cpu->iff2 = 1;
    z80_int(g_cpu);
    accept();
    TEST_ASSERT_EQUAL_HEX16(0x7000, g_cpu->pc);
    TEST_ASSERT_EQUAL_INT(1, g_intread_calls);
}

/** @test Reset smaže žádost i platnost vektoru. */
void test_reset_clears_request(void)
{
    z80_irq(g_cpu, 0x00);
    z80_reset(g_cpu);
    TEST_ASSERT_FALSE(g_cpu->int_pending);
    TEST_ASSERT_FALSE(g_cpu->int_vector_valid);
}

/** @test Při DI se žádost nepřijme a zůstane čekat i s platností vektoru. */
void test_di_keeps_request(void)
{
    g_cpu->iff1 = g_cpu->iff2 = 0;
    z80_irq(g_cpu, 0x00);
    TEST_ASSERT_EQUAL_INT(0, z80_process_interrupt(g_cpu));
    TEST_ASSERT_TRUE(g_cpu->int_pending);
    TEST_ASSERT_TRUE(g_cpu->int_vector_valid);
    g_cpu->iff1 = g_cpu->iff2 = 1;
    accept();
    TEST_ASSERT_EQUAL_HEX16(0x6000, g_cpu->pc);
    TEST_ASSERT_EQUAL_INT(0, g_intread_calls);
}

/** @test NMI má přednost; čekající explicitní žádost 00h se neztratí. */
void test_nmi_priority_keeps_request(void)
{
    g_bus = 0x42;
    z80_irq(g_cpu, 0x00);
    z80_nmi(g_cpu);
    TEST_ASSERT_EQUAL_INT(11, z80_process_interrupt(g_cpu));
    TEST_ASSERT_EQUAL_HEX16(0x0066, g_cpu->pc);
    TEST_ASSERT_EQUAL_INT(0, g_intack_calls);
    TEST_ASSERT_TRUE(g_cpu->int_pending);
    TEST_ASSERT_TRUE(g_cpu->int_vector_valid);
    g_cpu->iff1 = 1;                    /* jako po RETN */
    accept();
    TEST_ASSERT_EQUAL_HEX16(0x6000, g_cpu->pc);
    TEST_ASSERT_EQUAL_INT(0, g_intread_calls);
}

/**
 * @test Nová žádost z callbacku přijetí nezmění právě přijímanou žádost
 *       a sama zůstane čekat se svým vektorem.
 */
void test_request_from_intack_cb(void)
{
    g_bus = 0x42;
    g_irq_from_intack = true;
    z80_irq(g_cpu, 0x00);
    accept();
    TEST_ASSERT_EQUAL_HEX16(0x6000, g_cpu->pc);         /* první žádost: 00h */
    TEST_ASSERT_TRUE(g_cpu->int_pending);
    TEST_ASSERT_TRUE(g_cpu->int_vector_valid);
    TEST_ASSERT_EQUAL_HEX8(0x42, g_cpu->int_vector);
    g_cpu->iff1 = g_cpu->iff2 = 1;
    accept();
    TEST_ASSERT_EQUAL_HEX16(0x7000, g_cpu->pc);         /* druhá žádost: 42h */
    TEST_ASSERT_EQUAL_INT(0, g_intread_calls);
    TEST_ASSERT_EQUAL_INT(2, g_intack_calls);
}

/** @test Lichý vektor a přetečení tabulky z FFFFh na 0000h (I = FFh, vektor FFh). */
void test_odd_vector_table_wrap(void)
{
    g_cpu->i = 0xFF;
    g_mem[0xFFFF] = 0x34;
    g_mem[0x0000] = 0x12;
    z80_irq(g_cpu, 0xFF);
    accept();
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_cpu->pc);
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_irq_00_is_explicit);
    RUN_TEST(test_irq_42_is_explicit);
    RUN_TEST(test_int_reads_bus_42);
    RUN_TEST(test_int_reads_bus_00);
    RUN_TEST(test_im1_always_0038);
    RUN_TEST(test_override_irq_then_int);
    RUN_TEST(test_override_int_then_irq00);
    RUN_TEST(test_two_requests_different_source);
    RUN_TEST(test_reset_clears_request);
    RUN_TEST(test_di_keeps_request);
    RUN_TEST(test_nmi_priority_keeps_request);
    RUN_TEST(test_request_from_intack_cb);
    RUN_TEST(test_odd_vector_table_wrap);
    return UNITY_END();
}
