/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_ld_a_ir_int.c
 * @brief P/V po LD A,I a LD A,R, když CPU hned na konci instrukce přijme přerušení.
 *
 * LD A,I a LD A,R zapíší A a příznaky až během opcode fetch následující
 * instrukce (floooh, simulace netlistu, báze mz800-knowledge
 * manuals/chip/src/z80/floooh_z80_timing.html). Přijme-li CPU na konci
 * instrukce maskované přerušení, je tím cyklem M1 přijetí, kdy jsou IFF1
 * i IFF2 už vynulované: P/V = 0. Zilog UM0080 u obou instrukcí: "If an
 * interrupt occurs during execution of this instruction, the parity flag
 * contains a 0." Na MZ-800 (Sharp LH0080A) změřeno 2026-12-13
 * (emu-experiments z80-redcode/hwtest/VYSLEDKY1.md): P/V = 0, za další
 * instrukcí P/V = 1.
 *
 * Přijetí NMI P/V nemění (NMI IFF2 nenuluje; hypotéza, neměřeno).
 *
 * Testuje hlavně externí obsluhu (external_int_handling = true, cesta
 * emulátoru MZ: z80_step + z80_int + z80_process_interrupt), dřív se tam
 * značka ld_a_ir nezpracovala a visela přes další instrukce. Interní cesta
 * musí dál zvládnout EI; LD A,I s čekajícím INT (4 + 9 + 13 = 26 T, P/V = 0).
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "libs/cpu-z80/z80.h"


static uint8_t g_mem[0x10000];

static uint8_t test_mread(struct z80_s *cpu, uint16_t addr, int m1, void *u)
{ (void)cpu; (void)m1; (void)u; return g_mem[addr]; }

static void test_mwrite(struct z80_s *cpu, uint16_t addr, uint8_t v, void *u)
{ (void)cpu; (void)u; g_mem[addr] = v; }

static uint8_t test_pread(struct z80_s *cpu, uint16_t port, void *u)
{ (void)cpu; (void)port; (void)u; return 0xFF; }

static void test_pwrite(struct z80_s *cpu, uint16_t port, uint8_t v, void *u)
{ (void)cpu; (void)port; (void)v; (void)u; }

static uint8_t test_intread(struct z80_s *cpu, void *u)
{ (void)cpu; (void)u; return 0xFF; }


static z80_t *g_cpu;

void setUp(void)
{
    memset(g_mem, 0, sizeof(g_mem));
    g_cpu = z80_create(test_mread, NULL, test_mwrite, NULL,
                       test_pread, NULL, test_pwrite, NULL,
                       test_intread, NULL);
    TEST_ASSERT_NOT_NULL(g_cpu);
    g_cpu->external_int_handling = true;
}

void tearDown(void)
{
    z80_destroy(g_cpu);
    g_cpu = NULL;
}


/** @brief Příznak P/V v F (0 / 1). */
static int pv(void) { return (g_cpu->af.l & Z80_FLAG_PV) ? 1 : 0; }

/** @brief 16bitové slovo na adrese (LE). */
static uint16_t word_at(uint16_t a) { return (uint16_t)(g_mem[a] | g_mem[(uint16_t)(a + 1)] << 8); }

/**
 * @brief Výchozí stav podle zadání: IFF 1/1, IM 1, SP 9000h, I 40h, R 10h,
 *        carry 1; na 2000h ED op, pak NOP; na 0038h HALT.
 */
static void setup_ld(uint8_t op)
{
    g_mem[0x2000] = 0xED;
    g_mem[0x2001] = op;
    g_mem[0x2002] = 0x00;           /* NOP */
    g_mem[0x2003] = 0x00;           /* NOP */
    g_mem[0x0038] = 0x76;           /* HALT */
    g_cpu->pc = 0x2000;
    g_cpu->sp = 0x9000;
    g_cpu->im = 1;
    g_cpu->iff1 = 1;
    g_cpu->iff2 = 1;
    g_cpu->i = 0x40;
    g_cpu->r = 0x10;
    g_cpu->af.l = Z80_FLAG_C;
}

/** @brief Provede LD A,I / LD A,R a ověří výsledek instrukce (9 T, P/V = IFF2). */
static void step_ld(uint8_t op)
{
    int t = z80_step(g_cpu);
    TEST_ASSERT_EQUAL_INT(9, t);
    TEST_ASSERT_EQUAL_HEX16(0x2002, g_cpu->pc);
    /* LD A,R: dva M1 (ED, 5F) zvýší R na 12h dřív, než se R čte. */
    TEST_ASSERT_EQUAL_HEX8(op == 0x57 ? 0x40 : 0x12, g_cpu->af.h);
    TEST_ASSERT_EQUAL_INT(1, pv());
    TEST_ASSERT_TRUE(g_cpu->af.l & Z80_FLAG_C);
    TEST_ASSERT_TRUE(g_cpu->ld_a_ir);
}

/** @brief z80_int + z80_process_interrupt; vrací T přijetí. */
static int accept_int(void)
{
    z80_int(g_cpu);
    return z80_process_interrupt(g_cpu);
}

/** @brief INT hned za LD A,I / LD A,R: P/V = 0, 13 T, návrat 2002h. */
static void check_int_right_after(uint8_t op)
{
    setup_ld(op);
    step_ld(op);
    TEST_ASSERT_EQUAL_INT(13, accept_int());
    TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0x8FFE, g_cpu->sp);
    TEST_ASSERT_EQUAL_HEX16(0x2002, word_at(0x8FFE));
    TEST_ASSERT_EQUAL_INT(0, pv());
    TEST_ASSERT_TRUE(g_cpu->af.l & Z80_FLAG_C);
    TEST_ASSERT_FALSE(g_cpu->ld_a_ir);
    TEST_ASSERT_EQUAL_UINT8(0, g_cpu->iff1);
    TEST_ASSERT_EQUAL_UINT8(0, g_cpu->iff2);
}

/** @test LD A,I, hned INT: P/V = 0. */
void test_ldai_int_right_after(void) { check_int_right_after(0x57); }

/** @test LD A,R, hned INT: P/V = 0. */
void test_ldar_int_right_after(void) { check_int_right_after(0x5F); }

/** @test LD A,I, NOP, INT: značka zanikla, P/V = 1, návrat 2003h. */
void test_ldai_nop_then_int(void)
{
    setup_ld(0x57);
    step_ld(0x57);
    z80_step(g_cpu);                                /* NOP */
    TEST_ASSERT_FALSE(g_cpu->ld_a_ir);
    TEST_ASSERT_EQUAL_INT(13, accept_int());
    TEST_ASSERT_EQUAL_HEX16(0x2003, word_at(0x8FFE));
    TEST_ASSERT_EQUAL_INT(1, pv());
}

/** @test LD A,I, NOP bez přijetí: značka zanikne i bez z80_process_interrupt. */
void test_ldai_nop_no_accept(void)
{
    setup_ld(0x57);
    step_ld(0x57);
    z80_step(g_cpu);                                /* NOP */
    TEST_ASSERT_FALSE(g_cpu->ld_a_ir);
    TEST_ASSERT_EQUAL_INT(1, pv());
    TEST_ASSERT_EQUAL_HEX16(0x9000, g_cpu->sp);
}

/**
 * @test Kontrola bez žádosti (nic nepřijato) hranici nespotřebuje: skutečný
 *       INT na téže hranici pak dá P/V = 0.
 */
void test_ldai_empty_check_then_int(void)
{
    setup_ld(0x57);
    step_ld(0x57);
    TEST_ASSERT_EQUAL_INT(0, z80_process_interrupt(g_cpu));
    TEST_ASSERT_TRUE(g_cpu->ld_a_ir);
    TEST_ASSERT_EQUAL_INT(1, pv());
    TEST_ASSERT_EQUAL_INT(13, accept_int());
    TEST_ASSERT_EQUAL_INT(0, pv());
    TEST_ASSERT_FALSE(g_cpu->ld_a_ir);
}

/** @test NMI hned za LD A,I: P/V se nemění (IFF2 = 1), značka zanikne. */
void test_ldai_nmi_right_after(void)
{
    setup_ld(0x57);
    step_ld(0x57);
    z80_nmi(g_cpu);
    TEST_ASSERT_EQUAL_INT(11, z80_process_interrupt(g_cpu));
    TEST_ASSERT_EQUAL_HEX16(0x0066, g_cpu->pc);
    TEST_ASSERT_EQUAL_INT(1, pv());
    TEST_ASSERT_FALSE(g_cpu->ld_a_ir);
    TEST_ASSERT_EQUAL_UINT8(0, g_cpu->iff1);
    TEST_ASSERT_EQUAL_UINT8(1, g_cpu->iff2);
}

/** @test Dvě LD A,I/R za sebou, INT po druhé: platí značka druhé (P/V = 0). */
void test_two_ld_then_int(void)
{
    setup_ld(0x57);
    g_mem[0x2002] = 0xED;
    g_mem[0x2003] = 0x5F;           /* LD A,R */
    step_ld(0x57);
    z80_step(g_cpu);                /* LD A,R */
    TEST_ASSERT_TRUE(g_cpu->ld_a_ir);
    TEST_ASSERT_EQUAL_INT(1, pv());
    TEST_ASSERT_EQUAL_INT(13, accept_int());
    TEST_ASSERT_EQUAL_HEX16(0x2004, word_at(0x8FFE));
    TEST_ASSERT_EQUAL_INT(0, pv());
}

/** @test z80_reset značku smaže. */
void test_reset_clears_flag(void)
{
    setup_ld(0x57);
    step_ld(0x57);
    z80_reset(g_cpu);
    TEST_ASSERT_FALSE(g_cpu->ld_a_ir);
}

/**
 * @test Interní obsluha: EI; LD A,I s čekajícím INT. INT se přijme na konci
 *       LD A,I (ne po EI), celkem 4 + 9 + 13 = 26 T, P/V = 0, návrat 2003h.
 */
void test_internal_ei_ldai_pending_int(void)
{
    g_cpu->external_int_handling = false;
    setup_ld(0x57);
    g_cpu->pc = 0x1FFF;
    g_mem[0x1FFF] = 0xFB;           /* EI */
    g_cpu->iff1 = 0;
    g_cpu->iff2 = 0;
    z80_int(g_cpu);
    uint32_t t0 = g_cpu->total_cycles;

    z80_step(g_cpu);                /* EI, INT odložen */
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
    z80_step(g_cpu);                /* LD A,I + přijetí INT */
    TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
    TEST_ASSERT_EQUAL_UINT32(26, g_cpu->total_cycles - t0);
    TEST_ASSERT_EQUAL_HEX16(0x2002, word_at(0x8FFE));
    TEST_ASSERT_EQUAL_INT(0, pv());
    TEST_ASSERT_FALSE(g_cpu->ld_a_ir);
}

/**
 * @test Interní obsluha, žádost mezi kroky: vstupní kontrola dalšího kroku ji
 *       přijme ještě na hranici za LD A,I (P/V = 0, návrat 2002h). Po NOP už
 *       hranice za LD A,I minula (P/V = 1, návrat 2003h).
 */
void test_internal_int_between_steps(void)
{
    g_cpu->external_int_handling = false;
    setup_ld(0x57);
    z80_step(g_cpu);                /* LD A,I, nic nečeká */
    TEST_ASSERT_TRUE(g_cpu->ld_a_ir);
    z80_int(g_cpu);
    z80_step(g_cpu);                /* vstupní kontrola přijme INT */
    TEST_ASSERT_EQUAL_HEX16(0x2002, word_at(0x8FFE));
    TEST_ASSERT_EQUAL_INT(0, pv());

    tearDown();
    setUp();
    g_cpu->external_int_handling = false;
    setup_ld(0x57);
    z80_step(g_cpu);                /* LD A,I */
    z80_step(g_cpu);                /* NOP */
    TEST_ASSERT_FALSE(g_cpu->ld_a_ir);
    z80_int(g_cpu);
    z80_step(g_cpu);                /* vstupní kontrola přijme INT */
    TEST_ASSERT_EQUAL_HEX16(0x2003, word_at(0x8FFE));
    TEST_ASSERT_EQUAL_INT(1, pv());
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ldai_int_right_after);
    RUN_TEST(test_ldar_int_right_after);
    RUN_TEST(test_ldai_nop_then_int);
    RUN_TEST(test_ldai_nop_no_accept);
    RUN_TEST(test_ldai_empty_check_then_int);
    RUN_TEST(test_ldai_nmi_right_after);
    RUN_TEST(test_two_ld_then_int);
    RUN_TEST(test_reset_clears_flag);
    RUN_TEST(test_internal_ei_ldai_pending_int);
    RUN_TEST(test_internal_int_between_steps);
    return UNITY_END();
}
