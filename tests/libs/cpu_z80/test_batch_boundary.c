/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_batch_boundary.c
 * @brief Hranice instrukcí v dávce z80_execute() proti z80_step(): odklad
 *        po EI, přijetí žádosti z callbacku, post_step po instrukci a
 *        čekací takty z post_step započtené jednou.
 *
 * Dřív dávka kontrolovala přerušení a volala post_step jen po vyčerpání
 * rozpočtu a odklad po EI mazala i při návratu. Výsledek (B, návratová
 * adresa) proto závisel na velikosti dávky: dvě dávky po 4 T přijaly INT
 * hned po EI, jedna dávka 16 T až po třech instrukcích. Čekací takty
 * přidané v post_step se započetly dvakrát (i v z80_step).
 *
 * Výchozí stav: 64 KiB nulové RAM (obsluha na 0038h = NOP), PC = 2000h,
 * SP = F000h, B = 0, IM 1, IFF1 = IFF2 = 1, interní přijetí přerušení
 * (external_int_handling = false), pokud test neurčí jinak. Zdroj: zadání
 * Codexu v emu-experiments z80-redcode (codex-reports/codex-mz800emu.md,
 * body 3 a 4).
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>

#include "libs/cpu-z80/z80.h"


/** @brief Co udělá zápis na port nebo do paměti 3000h. */
typedef enum {
    TRIG_NONE = 0,  /**< nic */
    TRIG_IRQ,       /**< z80_irq(cpu, 0xFF) */
    TRIG_INT,       /**< z80_int(cpu) (vektor ze sběrnice) */
    TRIG_NMI,       /**< z80_nmi(cpu) */
} en_TRIG;

static uint8_t g_mem[0x10000];
static en_TRIG g_trig_out;      /**< Spouštěč při OUT (jednou). */
static en_TRIG g_trig_mem;      /**< Spouštěč při zápisu na 3000h (jednou). */
static en_TRIG g_trig_post;     /**< Spouštěč v prvním post_step. */
static int     g_post_wait;     /**< WAIT přidaný v prvním post_step. */
static int     g_post_calls;
static uint16_t g_post_pc[16];  /**< PC při jednotlivých voláních post_step. */

static void fire(z80_t *cpu, en_TRIG *t)
{
    switch (*t) {
        case TRIG_IRQ: z80_irq(cpu, 0xFF); break;
        case TRIG_INT: z80_int(cpu); break;
        case TRIG_NMI: z80_nmi(cpu); break;
        default: break;
    }
    *t = TRIG_NONE;
}

static uint8_t test_mread(struct z80_s *cpu, uint16_t addr, int m1, void *u)
{ (void)cpu; (void)m1; (void)u; return g_mem[addr]; }

static void test_mwrite(struct z80_s *cpu, uint16_t addr, uint8_t v, void *u)
{
    (void)u;
    g_mem[addr] = v;
    if (addr == 0x3000) fire(cpu, &g_trig_mem);
}

static uint8_t test_pread(struct z80_s *cpu, uint16_t port, void *u)
{ (void)cpu; (void)port; (void)u; return 0xFF; }

static void test_pwrite(struct z80_s *cpu, uint16_t port, uint8_t v, void *u)
{ (void)port; (void)v; (void)u; fire(cpu, &g_trig_out); }

static uint8_t test_intread(struct z80_s *cpu, void *u)
{ (void)cpu; (void)u; return 0xFF; }

static void test_post_step(z80_t *cpu, void *u)
{
    (void)u;
    if (g_post_calls < 16) g_post_pc[g_post_calls] = z80_get_reg(cpu, Z80_REG_PC);
    if (g_post_calls == 0) {
        if (g_post_wait) z80_add_wait_states(cpu, g_post_wait);
        fire(cpu, &g_trig_post);
    }
    g_post_calls++;
}


static z80_t *g_cpu;

void setUp(void)
{
    memset(g_mem, 0, sizeof(g_mem));
    g_trig_out = g_trig_mem = g_trig_post = TRIG_NONE;
    g_post_wait = 0;
    g_post_calls = 0;
    g_cpu = z80_create(test_mread, NULL, test_mwrite, NULL,
                       test_pread, NULL, test_pwrite, NULL,
                       test_intread, NULL);
    TEST_ASSERT_NOT_NULL(g_cpu);
    g_cpu->external_int_handling = false;
    g_cpu->pc = 0x2000;
    g_cpu->sp = 0xF000;
    g_cpu->bc.w = 0x0000;
    g_cpu->im = 1;
    g_cpu->iff1 = 1;
    g_cpu->iff2 = 1;
}

void tearDown(void)
{
    z80_destroy(g_cpu);
    g_cpu = NULL;
}


/** @brief Uloží program od 2000h. */
static void load(const uint8_t *code, size_t n)
{
    memcpy(&g_mem[0x2000], code, n);
}

/**
 * @brief Běží, dokud total_cycles nedosáhne want_total.
 *
 * budget > 0: opakované z80_execute(budget); budget == 0: z80_step;
 * budget < 0: střídání z80_step a z80_execute(-budget).
 */
static void run_until(int budget, uint32_t want_total)
{
    int i = 0;
    while (g_cpu->total_cycles < want_total) {
        if (budget > 0) z80_execute(g_cpu, budget);
        else if (budget == 0 || (i & 1) == 0) z80_step(g_cpu);
        else z80_execute(g_cpu, -budget);
        i++;
        TEST_ASSERT_TRUE_MESSAGE(i < 1000, "run_until does not end");
    }
}

/** @brief Uložená návratová adresa na vrcholu zásobníku. */
static uint16_t stacked(void)
{
    return (uint16_t)(g_mem[g_cpu->sp] | (g_mem[(uint16_t)(g_cpu->sp + 1)] << 8));
}

/** @brief Rozpočty dávky pro testy odkladu (0 = z80_step, < 0 = střídání). */
static const int k_budgets[] = { 0, 1, 4, 5, 7, 8, 16, -1, -5, -16 };
#define N_BUDGETS ((int)(sizeof(k_budgets) / sizeof(k_budgets[0])))


/* ===== Bod 3: odklad po EI nezávislý na velikosti dávky ===== */

/** @test EI a tři INC B, INT čeká od začátku: vždy právě jedno INC B, 21 T. */
void test_ei_inc_b_any_budget(void)
{
    static const uint8_t code[] = { 0xFB, 0x04, 0x04, 0x04 };
    for (int k = 0; k < N_BUDGETS; k++) {
        tearDown(); setUp();
        load(code, sizeof(code));
        g_cpu->iff1 = g_cpu->iff2 = 0;
        z80_irq(g_cpu, 0xFF);
        run_until(k_budgets[k], 21);
        char msg[32];
        snprintf(msg, sizeof(msg), "budget %d", k_budgets[k]);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(21, g_cpu->total_cycles, msg);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(1, g_cpu->bc.h, msg);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0038, g_cpu->pc, msg);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(0xEFFE, g_cpu->sp, msg);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x2002, stacked(), msg);
    }
}

/** @test Dávka končící hned po EI odklad nemaže. */
void test_batch_ei_delay_survives_end(void)
{
    static const uint8_t code[] = { 0xFB, 0x00 };
    load(code, sizeof(code));
    g_cpu->iff1 = g_cpu->iff2 = 0;
    z80_execute(g_cpu, 4);
    TEST_ASSERT_TRUE(g_cpu->ei_delay);
    TEST_ASSERT_EQUAL_HEX16(0x2001, g_cpu->pc);
}

/** @test EI EI INC B: druhé EI odklad obnoví, návrat 2003h, B = 1. */
void test_ei_ei_inc_b(void)
{
    static const uint8_t code[] = { 0xFB, 0xFB, 0x04, 0x04 };
    for (int k = 0; k < N_BUDGETS; k++) {
        tearDown(); setUp();
        load(code, sizeof(code));
        g_cpu->iff1 = g_cpu->iff2 = 0;
        z80_irq(g_cpu, 0xFF);
        run_until(k_budgets[k], 25);
        TEST_ASSERT_EQUAL_UINT32(25, g_cpu->total_cycles);
        TEST_ASSERT_EQUAL_HEX8(1, g_cpu->bc.h);
        TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
        TEST_ASSERT_EQUAL_HEX16(0x2003, stacked());
    }
}

/** @test EI DI: INT se nepřijme a zůstane čekat (program končí HALT). */
void test_ei_di(void)
{
    static const uint8_t code[] = { 0xFB, 0xF3, 0x04, 0x04, 0x04, 0x76 };
    for (int k = 0; k < N_BUDGETS; k++) {
        tearDown(); setUp();
        load(code, sizeof(code));
        g_cpu->iff1 = g_cpu->iff2 = 0;
        z80_irq(g_cpu, 0xFF);
        run_until(k_budgets[k], 24);
        TEST_ASSERT_TRUE(z80_is_halted(g_cpu));
        TEST_ASSERT_EQUAL_HEX8(3, g_cpu->bc.h);
        TEST_ASSERT_TRUE(g_cpu->int_pending);
        TEST_ASSERT_EQUAL_UINT8(0, g_cpu->iff1);
        TEST_ASSERT_EQUAL_HEX16(0xF000, g_cpu->sp);
    }
}

/** @test EI HALT: INT po HALT, návratová adresa za HALT (2002h). */
void test_ei_halt(void)
{
    static const uint8_t code[] = { 0xFB, 0x76 };
    for (int k = 0; k < N_BUDGETS; k++) {
        tearDown(); setUp();
        load(code, sizeof(code));
        g_cpu->iff1 = g_cpu->iff2 = 0;
        z80_irq(g_cpu, 0xFF);
        run_until(k_budgets[k], 21);
        TEST_ASSERT_EQUAL_UINT32(21, g_cpu->total_cycles);
        TEST_ASSERT_FALSE(z80_is_halted(g_cpu));
        TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
        TEST_ASSERT_EQUAL_HEX16(0x2002, stacked());
    }
}

/** @test EI LD SP,9000h (SP = C000h): návrat 2004h na 8FFEh, BFFEh nedotčené. */
void test_ei_ld_sp(void)
{
    static const uint8_t code[] = { 0xFB, 0x31, 0x00, 0x90, 0x00 };
    for (int k = 0; k < N_BUDGETS; k++) {
        tearDown(); setUp();
        load(code, sizeof(code));
        g_cpu->sp = 0xC000;
        g_cpu->iff1 = g_cpu->iff2 = 0;
        z80_irq(g_cpu, 0xFF);
        run_until(k_budgets[k], 27);
        TEST_ASSERT_EQUAL_UINT32(27, g_cpu->total_cycles);
        TEST_ASSERT_EQUAL_HEX16(0x8FFE, g_cpu->sp);
        TEST_ASSERT_EQUAL_HEX8(0x04, g_mem[0x8FFE]);
        TEST_ASSERT_EQUAL_HEX8(0x20, g_mem[0x8FFF]);
        TEST_ASSERT_EQUAL_HEX8(0x00, g_mem[0xBFFE]);
        TEST_ASSERT_EQUAL_HEX8(0x00, g_mem[0xBFFF]);
    }
}

/** @test Ignorovaný prefix DD před INC B: INT až za celou instrukcí (2003h). */
void test_ei_ignored_prefix(void)
{
    static const uint8_t code[] = { 0xFB, 0xDD, 0x04, 0x04 };
    for (int k = 0; k < N_BUDGETS; k++) {
        tearDown(); setUp();
        load(code, sizeof(code));
        g_cpu->iff1 = g_cpu->iff2 = 0;
        z80_irq(g_cpu, 0xFF);
        run_until(k_budgets[k], 25);
        TEST_ASSERT_EQUAL_UINT32(25, g_cpu->total_cycles);
        TEST_ASSERT_EQUAL_HEX8(1, g_cpu->bc.h);
        TEST_ASSERT_EQUAL_HEX16(0x2003, stacked());
    }
}

/** @test Platný prefix: EI LD IX,1234h, INT za LD IX (2005h). */
void test_ei_valid_prefix(void)
{
    static const uint8_t code[] = { 0xFB, 0xDD, 0x21, 0x34, 0x12, 0x04 };
    for (int k = 0; k < N_BUDGETS; k++) {
        tearDown(); setUp();
        load(code, sizeof(code));
        g_cpu->iff1 = g_cpu->iff2 = 0;
        z80_irq(g_cpu, 0xFF);
        run_until(k_budgets[k], 31);
        TEST_ASSERT_EQUAL_UINT32(31, g_cpu->total_cycles);
        TEST_ASSERT_EQUAL_HEX16(0x1234, g_cpu->ix.w);
        TEST_ASSERT_EQUAL_HEX16(0x2005, stacked());
    }
}

/**
 * @test EI LDIR s BC = 3 a čekajícím INT: přijetí po prvním opakování,
 *       návrat na LDIR (2001h). (Bez EI by interní režim přijal INT už na
 *       vstupu před LDIR.)
 */
void test_ldir_interruptible(void)
{
    static const uint8_t code[] = { 0xFB, 0xED, 0xB0 };
    for (int k = 0; k < N_BUDGETS; k++) {
        tearDown(); setUp();
        load(code, sizeof(code));
        g_cpu->hl.w = 0x4000;
        g_cpu->de.w = 0x5000;
        g_cpu->bc.w = 0x0003;
        g_cpu->iff1 = g_cpu->iff2 = 0;
        z80_irq(g_cpu, 0xFF);
        run_until(k_budgets[k], 4 + 21 + 13);
        TEST_ASSERT_EQUAL_UINT32(4 + 21 + 13, g_cpu->total_cycles);
        TEST_ASSERT_EQUAL_HEX16(0x0002, g_cpu->bc.w);
        TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
        TEST_ASSERT_EQUAL_HEX16(0x2001, stacked());
    }
}


/* ===== Bod 4: žádost z callbacku, post_step, WAIT jednou ===== */

static const uint8_t k_out_prog[] = { 0xD3, 0x10, 0x04, 0x04, 0x04 };

/** @test OUT vyvolá INT: dávka 23 T přijme hned za OUT (11 + 13 = 24 T, návrat 2002h). */
void test_irq_from_out_batch(void)
{
    load(k_out_prog, sizeof(k_out_prog));
    g_trig_out = TRIG_IRQ;
    TEST_ASSERT_EQUAL_INT(24, z80_execute(g_cpu, 23));
    TEST_ASSERT_EQUAL_HEX8(0, g_cpu->bc.h);
    TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0x2002, stacked());
}

/** @test Zápis do paměti vyvolá INT: LD (3000h),A + přijetí = 13 + 13 T. */
void test_irq_from_mem_batch(void)
{
    static const uint8_t code[] = { 0x32, 0x00, 0x30, 0x04, 0x04 };
    load(code, sizeof(code));
    g_trig_mem = TRIG_IRQ;
    TEST_ASSERT_EQUAL_INT(26, z80_execute(g_cpu, 23));
    TEST_ASSERT_EQUAL_HEX8(0, g_cpu->bc.h);
    TEST_ASSERT_EQUAL_HEX16(0x2003, stacked());
}

/** @test post_step zadá INT po OUT: přijetí na téže hranici. */
void test_irq_from_post_step_batch(void)
{
    load(k_out_prog, sizeof(k_out_prog));
    z80_set_post_step(g_cpu, test_post_step, NULL);
    g_trig_post = TRIG_IRQ;
    TEST_ASSERT_EQUAL_INT(24, z80_execute(g_cpu, 23));
    TEST_ASSERT_EQUAL_HEX8(0, g_cpu->bc.h);
    TEST_ASSERT_EQUAL_HEX16(0x2002, stacked());
    TEST_ASSERT_EQUAL_INT(1, g_post_calls);
}

/** @test OUT vyvolá NMI: 11 + 11 T, PC 0066h, návrat 2002h. */
void test_nmi_from_out_batch(void)
{
    load(k_out_prog, sizeof(k_out_prog));
    g_trig_out = TRIG_NMI;
    TEST_ASSERT_EQUAL_INT(22, z80_execute(g_cpu, 20));
    TEST_ASSERT_EQUAL_HEX16(0x0066, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0x2002, stacked());
}

/** @test Maskovaný INT z OUT dávku nepřeruší: tři INC B, žádost čeká. */
void test_masked_irq_from_out_batch(void)
{
    load(k_out_prog, sizeof(k_out_prog));
    g_cpu->iff1 = g_cpu->iff2 = 0;
    g_trig_out = TRIG_IRQ;
    TEST_ASSERT_EQUAL_INT(23, z80_execute(g_cpu, 23));
    TEST_ASSERT_EQUAL_HEX8(3, g_cpu->bc.h);
    TEST_ASSERT_TRUE(g_cpu->int_pending);
}

/** @test post_step po každé instrukci dávky: čtyři NOP, čtyři volání, PC 2001h až 2004h. */
void test_post_step_per_instruction(void)
{
    z80_set_post_step(g_cpu, test_post_step, NULL);
    TEST_ASSERT_EQUAL_INT(16, z80_execute(g_cpu, 16));
    TEST_ASSERT_EQUAL_INT(4, g_post_calls);
    for (int i = 0; i < 4; i++) TEST_ASSERT_EQUAL_HEX16(0x2001 + i, g_post_pc[i]);
}

/** @test Přijetí přerušení post_step nevolá: OUT + INT = jedno volání (dávka 1 T). */
void test_post_step_not_for_accept(void)
{
    load(k_out_prog, sizeof(k_out_prog));
    z80_set_post_step(g_cpu, test_post_step, NULL);
    g_trig_out = TRIG_IRQ;
    TEST_ASSERT_EQUAL_INT(24, z80_execute(g_cpu, 1));
    TEST_ASSERT_EQUAL_INT(1, g_post_calls);
}

/** @test WAIT z post_step jen v prvním kroku: z80_step 6 T a pak 4 T, wait_cycles 0. */
void test_post_step_wait_once_step(void)
{
    z80_set_post_step(g_cpu, test_post_step, NULL);
    g_post_wait = 2;
    TEST_ASSERT_EQUAL_INT(6, z80_step(g_cpu));
    TEST_ASSERT_EQUAL_INT(0, g_cpu->wait_cycles);
    TEST_ASSERT_EQUAL_INT(4, z80_step(g_cpu));
    TEST_ASSERT_EQUAL_INT(0, g_cpu->wait_cycles);
    TEST_ASSERT_EQUAL_UINT32(10, g_cpu->total_cycles);
}

/** @test WAIT z post_step a INT z OUT v jednom kroku: 11 + 2 + 13 = 26 T. */
void test_post_step_wait_with_int_step(void)
{
    load(k_out_prog, sizeof(k_out_prog));
    z80_set_post_step(g_cpu, test_post_step, NULL);
    g_post_wait = 2;
    g_trig_out = TRIG_IRQ;
    TEST_ASSERT_EQUAL_INT(26, z80_step(g_cpu));
    TEST_ASSERT_EQUAL_INT(0, g_cpu->wait_cycles);
    TEST_ASSERT_EQUAL_HEX16(0x2002, stacked());
}

/** @test Totéž v dávce: 26 T a další instrukce obsluhy bez WAIT navíc. */
void test_post_step_wait_with_int_batch(void)
{
    load(k_out_prog, sizeof(k_out_prog));
    z80_set_post_step(g_cpu, test_post_step, NULL);
    g_post_wait = 2;
    g_trig_out = TRIG_IRQ;
    TEST_ASSERT_EQUAL_INT(26, z80_execute(g_cpu, 26));
    TEST_ASSERT_EQUAL_INT(30, 26 + z80_execute(g_cpu, 1));   /* NOP na 0038h */
    TEST_ASSERT_EQUAL_UINT32(30, g_cpu->total_cycles);
    TEST_ASSERT_EQUAL_INT(0, g_cpu->wait_cycles);
}


/* ===== Externí dávka: jádro žádost nepotvrdí, vrátí řízení hostiteli ===== */

/** @test Externí dávka: INT z OUT ukončí dávku za OUT bez přijetí. */
void test_external_batch_returns_on_request(void)
{
    load(k_out_prog, sizeof(k_out_prog));
    g_cpu->external_int_handling = true;
    g_trig_out = TRIG_INT;
    TEST_ASSERT_EQUAL_INT(11, z80_execute(g_cpu, 100));
    TEST_ASSERT_EQUAL_HEX16(0x2002, g_cpu->pc);
    TEST_ASSERT_TRUE(g_cpu->int_pending);
    TEST_ASSERT_EQUAL_UINT8(1, g_cpu->iff1);
    TEST_ASSERT_EQUAL_HEX16(0xF000, g_cpu->sp);
    TEST_ASSERT_EQUAL_INT(13, z80_process_interrupt(g_cpu));
    TEST_ASSERT_EQUAL_HEX16(0x2002, stacked());
}

/** @test Externí dávka po EI: vrátí se až za instrukcí po EI (8 T, PC 2002h), s odkladem smazaným. */
void test_external_batch_ei(void)
{
    static const uint8_t code[] = { 0xFB, 0x00, 0x00, 0x00 };
    load(code, sizeof(code));
    g_cpu->external_int_handling = true;
    g_cpu->iff1 = g_cpu->iff2 = 0;
    z80_int(g_cpu);
    TEST_ASSERT_EQUAL_INT(8, z80_execute(g_cpu, 100));
    TEST_ASSERT_EQUAL_HEX16(0x2002, g_cpu->pc);
    TEST_ASSERT_FALSE(g_cpu->ei_delay);
    TEST_ASSERT_TRUE(g_cpu->int_pending);
}

/** @test Externí dávka: maskovaný INT dávku nepřeruší. */
void test_external_batch_masked(void)
{
    g_cpu->external_int_handling = true;
    g_cpu->iff1 = g_cpu->iff2 = 0;
    z80_int(g_cpu);
    TEST_ASSERT_EQUAL_INT(16, z80_execute(g_cpu, 16));
    TEST_ASSERT_EQUAL_HEX16(0x2004, g_cpu->pc);
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ei_inc_b_any_budget);
    RUN_TEST(test_batch_ei_delay_survives_end);
    RUN_TEST(test_ei_ei_inc_b);
    RUN_TEST(test_ei_di);
    RUN_TEST(test_ei_halt);
    RUN_TEST(test_ei_ld_sp);
    RUN_TEST(test_ei_ignored_prefix);
    RUN_TEST(test_ei_valid_prefix);
    RUN_TEST(test_ldir_interruptible);
    RUN_TEST(test_irq_from_out_batch);
    RUN_TEST(test_irq_from_mem_batch);
    RUN_TEST(test_irq_from_post_step_batch);
    RUN_TEST(test_nmi_from_out_batch);
    RUN_TEST(test_masked_irq_from_out_batch);
    RUN_TEST(test_post_step_per_instruction);
    RUN_TEST(test_post_step_not_for_accept);
    RUN_TEST(test_post_step_wait_once_step);
    RUN_TEST(test_post_step_wait_with_int_step);
    RUN_TEST(test_post_step_wait_with_int_batch);
    RUN_TEST(test_external_batch_returns_on_request);
    RUN_TEST(test_external_batch_ei);
    RUN_TEST(test_external_batch_masked);
    return UNITY_END();
}
