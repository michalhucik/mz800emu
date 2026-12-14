/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_prefix_chain.c
 * @brief Dlouhý řetěz prefixů DD/FD z paměti je jedna instrukce i přes
 *        strop kroku (64 prefixů).
 *
 * Jádro dělí řetěz delší než DDFD_CHAIN_MAX (64) do více kroků, aby paměť
 * plná DDh/FDh nezacyklila krok navždy. Na čipu je celý řetěz s instrukcí
 * jedna instrukce: INT ani NMI se uvnitř nepřijme (báze mz800-knowledge
 * cpu/z80/07-interrupts.md "Po DD a FD prefixu"). Dřív se po stropu bajt
 * vrátil (rPC--) a četl znovu: mezi kroky se přijalo přerušení, post_step
 * proběhl navíc a M1 jedné adresy se počítalo dvakrát (emu-experiments
 * z80-redcode3, nález 3a). Pokračování teď drží cpu->im0_seq =
 * Z80_IM0_SEQ_MEM a poslední prefix v cpu->im0_prefix.
 *
 * Program na 2000h: EI, N x DDh, INC B (04h), JR $ (18h FEh). IM 1, B = 0,
 * IFF1 = IFF2 = 0, čeká INT (z80_int). Obsluha na 0038h: JR $.
 * Očekávání pro každé N: INT se přijme až po INC B, B = 1 při vstupu do
 * obsluhy, uložený PC = adresa JR, délka EI + N x 4 + INC B + přijetí 13 T.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "libs/cpu-z80/z80.h"


static uint8_t g_mem[0x10000];
static int g_post_step_n;
/** @brief Adresa, jejíž M1 přidá 2 čekací takty (-1 = žádná). */
static int g_wait_addr;
static int g_wait_m1_n;

static uint8_t t_mread(struct z80_s *c, uint16_t a, int m1, void *u)
{
    (void)u;
    if (m1 && (int)a == g_wait_addr) {
        z80_add_wait_states(c, 2);
        g_wait_m1_n++;
    }
    return g_mem[a];
}

static void t_mwrite(struct z80_s *c, uint16_t a, uint8_t v, void *u)
{ (void)c; (void)u; g_mem[a] = v; }

static uint8_t t_pread(struct z80_s *c, uint16_t p, void *u)
{ (void)c; (void)p; (void)u; return 0xFF; }

static void t_pwrite(struct z80_s *c, uint16_t p, uint8_t v, void *u)
{ (void)c; (void)p; (void)v; (void)u; }

static void t_post_step(z80_t *c, void *u)
{ (void)c; (void)u; g_post_step_n++; }

/** @brief Způsob běhu: z80_step, dávka po 1 T, externí obsluha s krokem. */
typedef enum { RUN_STEP, RUN_BATCH1, RUN_EXTERNAL } run_mode_t;

/**
 * @brief Program EI, n prefixů (střídavě DD/FD, je-li alt), INC B, JR $.
 * @return Adresa za INC B (adresa JR).
 */
static uint16_t load_program(int n, bool alt)
{
    memset(g_mem, 0, sizeof(g_mem));
    uint16_t a = 0x2000;
    g_mem[a++] = 0xFB;
    for (int i = 0; i < n; i++) g_mem[a++] = (alt && (i & 1)) ? 0xFD : 0xDD;
    g_mem[a++] = 0x04;
    uint16_t jr = a;
    g_mem[a++] = 0x18;
    g_mem[a++] = 0xFE;
    g_mem[0x0038] = 0x18;
    g_mem[0x0039] = 0xFE;
    return jr;
}

static z80_t *make_cpu(run_mode_t mode, bool with_int)
{
    z80_t *c = z80_create(t_mread, NULL, t_mwrite, NULL, t_pread, NULL,
                          t_pwrite, NULL, NULL, NULL);
    TEST_ASSERT_NOT_NULL(c);
    z80_set_post_step(c, t_post_step, NULL);
    c->external_int_handling = (mode == RUN_EXTERNAL);
    c->pc = 0x2000;
    c->sp = 0xF000;
    c->im = 1;
    c->r = 0;
    c->bc.w = 0;
    if (with_int) z80_int(c);
    return c;
}

/** @brief Jeden krok podle režimu (u externí obsluhy i dotaz na přijetí). */
static void run1(z80_t *c, run_mode_t mode)
{
    if (mode == RUN_BATCH1) {
        z80_execute(c, 1);
    } else {
        z80_step(c);
        if (mode == RUN_EXTERNAL) z80_process_interrupt(c);
    }
}

void setUp(void)
{
    g_post_step_n = 0;
    g_wait_addr = -1;
    g_wait_m1_n = 0;
}

void tearDown(void) { }

/** @brief N prefixů s čekající INT: přijetí až po INC B. */
static void check_int_after_chain(int n, run_mode_t mode)
{
    uint16_t jr = load_program(n, false);
    setUp();
    z80_t *c = make_cpu(mode, true);
    for (int i = 0; i < 16 && c->pc != 0x0038; i++) {
        run1(c, mode);
        if (c->pc != 0x0038)
            TEST_ASSERT_TRUE_MESSAGE(c->int_pending, "INT accepted inside the prefix chain");
    }
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0038, c->pc, "INT accepted");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(1, c->bc.h, "INC B done before INT");
    uint16_t saved = (uint16_t)(g_mem[c->sp] | (g_mem[(uint16_t)(c->sp + 1)] << 8));
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(jr, saved, "return address after INC B");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE((uint32_t)(4 + 4 * n + 4 + 13), c->total_cycles, "T-states");
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, c->im0_seq);
    z80_destroy(c);
}

/** @test N = 63 až 66 s čekající INT: z80_step, dávka po 1 T, externí obsluha. */
void test_int_not_accepted_inside_chain(void)
{
    const run_mode_t modes[] = { RUN_STEP, RUN_BATCH1, RUN_EXTERNAL };
    for (int m = 0; m < 3; m++)
        for (int n = 63; n <= 66; n++) check_int_after_chain(n, modes[m]);
}

/** @test Bez INT: délka, R a post_step jen po EI a po INC B; WAIT jednou. */
void test_chain_timing_r_post_step(void)
{
    for (int n = 63; n <= 66; n++) {
        for (int w = 0; w < 2; w++) {
            uint16_t jr = load_program(n, false);
            setUp();
            /* M1 posledního prefixu (u N = 65 adresa 2041h, prefix za stropem). */
            if (w) g_wait_addr = 0x2000 + n;
            z80_t *c = make_cpu(RUN_STEP, false);
            for (int i = 0; i < 8 && c->pc != jr; i++) z80_step(c);
            TEST_ASSERT_EQUAL_HEX16(jr, c->pc);
            TEST_ASSERT_EQUAL_HEX8(1, c->bc.h);
            TEST_ASSERT_EQUAL_UINT32((uint32_t)(4 + 4 * n + 4 + (w ? 2 : 0)), c->total_cycles);
            TEST_ASSERT_EQUAL_INT_MESSAGE(w ? 1 : 0, g_wait_m1_n, "M1 of the last prefix read once");
            TEST_ASSERT_EQUAL_HEX8((uint8_t)(n + 2), c->r);
            TEST_ASSERT_EQUAL_INT_MESSAGE(2, g_post_step_n, "post_step after EI and INC B only");
            z80_destroy(c);
        }
    }
}

/** @test Rozdělený krok: im0_seq MEM, poslední prefix, PC za ním, 65 prefixů = 260 T. */
void test_split_state(void)
{
    load_program(70, false);
    z80_t *c = make_cpu(RUN_STEP, false);
    TEST_ASSERT_EQUAL_INT(4, z80_step(c));                      /* EI */
    TEST_ASSERT_EQUAL_INT(260, z80_step(c));                    /* 65 prefixů */
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_MEM, c->im0_seq);
    TEST_ASSERT_EQUAL_HEX8(0xDD, c->im0_prefix);
    TEST_ASSERT_EQUAL_HEX16(0x2000 + 1 + 65, c->pc);
    TEST_ASSERT_EQUAL_INT(0, z80_process_interrupt(c));         /* nic se nepřijme */
    TEST_ASSERT_EQUAL_INT(5 * 4 + 4, z80_step(c));              /* 5 prefixů a INC B */
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, c->im0_seq);
    TEST_ASSERT_EQUAL_HEX8(0, c->im0_prefix);
    TEST_ASSERT_EQUAL_HEX8(1, c->bc.h);
    z80_destroy(c);
}

/** @test Nekonečný proud DDh: INT ani NMI se nepřijme, kroky po 65 prefixech. */
void test_endless_stream_blocks_interrupts(void)
{
    memset(g_mem, 0xDD, sizeof(g_mem));
    g_mem[0x2000] = 0xFB;
    z80_t *c = make_cpu(RUN_STEP, true);
    z80_step(c);                                                /* EI */
    /* První úsek: prefix z DISPATCH a 64 dalších = 65 bajtů. */
    TEST_ASSERT_EQUAL_INT(260, z80_step(c));
    TEST_ASSERT_EQUAL_HEX16(0x2001 + 65, c->pc);
    /* NMI až uvnitř řetězu (na hranici před ním by se přijalo). */
    z80_nmi(c);
    for (int i = 0; i < 20; i++) {
        uint16_t pc = c->pc;
        /* Další úseky: čekající prefix je započtený, 64 nových bajtů. */
        TEST_ASSERT_EQUAL_INT(256, z80_step(c));
        TEST_ASSERT_EQUAL_HEX16((uint16_t)(pc + 64), c->pc);
        TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_MEM, c->im0_seq);
        TEST_ASSERT_TRUE(c->int_pending);
        TEST_ASSERT_TRUE(c->nmi_pending);
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_post_step_n, "post_step only after EI");
    z80_destroy(c);
}

/** @test Střídání DD a FD přes strop: platí poslední prefix (FD 21 = LD IY,nn). */
void test_alternating_last_prefix_wins(void)
{
    /* 66 prefixů DD FD ... FD (poslední FD), pak 21h 34h 12h. */
    memset(g_mem, 0, sizeof(g_mem));
    uint16_t a = 0x2000;
    for (int i = 0; i < 66; i++) g_mem[a++] = (i & 1) ? 0xFD : 0xDD;
    g_mem[a++] = 0x21;
    g_mem[a++] = 0x34;
    g_mem[a++] = 0x12;
    z80_t *c = make_cpu(RUN_STEP, false);
    c->hl.w = 0x1111;
    c->ix.w = 0x2222;
    c->iy.w = 0x3333;
    for (int i = 0; i < 4 && c->pc != a; i++) z80_step(c);
    TEST_ASSERT_EQUAL_HEX16(a, c->pc);
    TEST_ASSERT_EQUAL_HEX16(0x1234, c->iy.w);
    TEST_ASSERT_EQUAL_HEX16(0x2222, c->ix.w);
    TEST_ASSERT_EQUAL_HEX16(0x1111, c->hl.w);
    TEST_ASSERT_EQUAL_UINT32(65 * 4 + 14, c->total_cycles);
    z80_destroy(c);
}

/** @test Stav uprostřed řetězu přenesený do jiné instance pokračuje stejně. */
void test_split_state_copy_resumes(void)
{
    uint16_t jr = load_program(70, false);
    z80_t *c = make_cpu(RUN_STEP, true);
    z80_step(c);                                                /* EI */
    z80_step(c);                                                /* 65 prefixů */
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_MEM, c->im0_seq);
    z80_t *d = make_cpu(RUN_STEP, true);
    /* Jen pole, která ukládá snapshot (registry a skrytý stav). */
    d->pc = c->pc; d->r = c->r; d->bc = c->bc; d->iff1 = c->iff1; d->iff2 = c->iff2;
    d->im0_seq = c->im0_seq; d->im0_prefix = c->im0_prefix;
    d->total_cycles = c->total_cycles;
    z80_step(d);
    TEST_ASSERT_EQUAL_HEX16(0x0038, d->pc);
    TEST_ASSERT_EQUAL_HEX8(1, d->bc.h);
    uint16_t saved = (uint16_t)(g_mem[d->sp] | (g_mem[(uint16_t)(d->sp + 1)] << 8));
    TEST_ASSERT_EQUAL_HEX16(jr, saved);
    z80_destroy(c);
    z80_destroy(d);
}

/** @test Reset uprostřed řetězu pokračování zruší. */
void test_reset_clears_split(void)
{
    load_program(70, false);
    z80_t *c = make_cpu(RUN_STEP, false);
    z80_step(c);
    z80_step(c);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_MEM, c->im0_seq);
    z80_reset(c);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, c->im0_seq);
    TEST_ASSERT_EQUAL_HEX8(0, c->im0_prefix);
    z80_destroy(c);
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_int_not_accepted_inside_chain);
    RUN_TEST(test_chain_timing_r_post_step);
    RUN_TEST(test_split_state);
    RUN_TEST(test_endless_stream_blocks_interrupts);
    RUN_TEST(test_alternating_last_prefix_wins);
    RUN_TEST(test_split_state_copy_resumes);
    RUN_TEST(test_reset_clears_split);
    return UNITY_END();
}
