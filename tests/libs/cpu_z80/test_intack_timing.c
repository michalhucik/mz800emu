/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_intack_timing.c
 * @brief Unit test T-stavu přístupů při přijetí přerušení (z80_process_interrupt).
 *
 * Přijetí INT a NMI není instrukce, ale vlastní sled M-cyklů. Zilog UM0080
 * (Z80 CPU User Manual, oddíl Interrupt Response, Mode 2): "This mode of
 * response requires 19 clock periods to complete (seven to fetch the lower
 * eight bits from the interrupting device, six to save the program counter,
 * and six to obtain the jump address)". Cyklus potvrzení INT je zvláštní M1
 * se dvěma automatickými čekacími takty (UM0080, Interrupt Request/Acknowledge
 * Cycle), včetně vnitřního taktu 7 T. Z toho:
 *
 *   IM 2  19 T = 7, 3, 3, 3, 3: zápisy PC na zásobník končí v T10 a T13,
 *         čtení adresy z tabulky v T16 a T19,
 *   IM 1  13 T = 7, 3, 3: zápisy v T10 a T13 (délka 13 T podle UM0080,
 *         rozdělení stejné jako u IM 2),
 *   IM 0  s RST na sběrnici 13 T = 7, 3, 3 (jako IM 1),
 *   NMI   11 T = 5, 3, 3: zápisy v T8 a T11 (UM0080: odezva "podobná
 *         běžnému čtení paměti", délka 11 T; rozdělení jako u RST 5, 3, 3).
 *
 * Callback zápisu a čtení vidí v cpu->op_tstate konec svého přístupu (jako
 * u instrukcí, test_mcycle_timing.c). Čekací takty přidané v callbacku
 * (z80_add_wait_states) posunou další přístupy a přičtou se k délce přijetí,
 * kterou vrací z80_process_interrupt(). Čekací takty přidané v intack_cb
 * (cyklus potvrzení) posunou všechny přístupy přijetí.
 *
 * Na skutečném MZ-800 rozdělení M-cyklů přijetí neměřeno `[neověřeno]`;
 * délky 11, 13 a 19 T jsou z UM0080.
 *
 * Standalone test - cpu-z80 bez emulátoru, paměť simulovaná v testu.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "libs/cpu-z80/z80.h"


/** Plná 64 KB paměť testu. */
static uint8_t g_mem[0x10000];

/** Největší počet zaznamenaných přístupů. */
#define MAX_ACC 8

/** Druh ('R', 'W') a op_tstate každého přístupu v pořadí. */
static char g_kind[MAX_ACC];
static int g_tst[MAX_ACC];
static int g_nacc;

/** Čekací takty, které callback zápisu přidá při prvním zápisu (0 = žádné). */
static int g_wait_on_first_write;

static z80_t *g_cpu;

/** Čekací takty, které intack_cb přidá (0 = žádné). */
static int g_wait_in_intack;

/** @brief intack_cb: přidá g_wait_in_intack čekacích taktů (jednou). */
static void test_intack(struct z80_s *cpu, void *user_data)
{
    (void)user_data;
    if (g_wait_in_intack) z80_add_wait_states(cpu, g_wait_in_intack);
    g_wait_in_intack = 0;
}


static uint8_t test_mread(struct z80_s *cpu, uint16_t addr, int m1_state, void *user_data)
{
    (void)m1_state;
    (void)user_data;
    if (g_nacc < MAX_ACC) {
        g_kind[g_nacc] = 'R';
        g_tst[g_nacc] = cpu->op_tstate;
    }
    g_nacc++;
    return g_mem[addr];
}


static void test_mwrite(struct z80_s *cpu, uint16_t addr, uint8_t value, void *user_data)
{
    (void)user_data;
    if (g_nacc < MAX_ACC) {
        g_kind[g_nacc] = 'W';
        g_tst[g_nacc] = cpu->op_tstate;
    }
    g_nacc++;
    g_mem[addr] = value;
    if (g_wait_on_first_write) {
        z80_add_wait_states(cpu, g_wait_on_first_write);
        g_wait_on_first_write = 0;
    }
}


static uint8_t test_pread(struct z80_s *cpu, uint16_t port, void *user_data)
{
    (void)cpu;
    (void)port;
    (void)user_data;
    return 0xFF;
}


static void test_pwrite(struct z80_s *cpu, uint16_t port, uint8_t value, void *user_data)
{
    (void)cpu;
    (void)port;
    (void)value;
    (void)user_data;
}


static uint8_t test_intread(struct z80_s *cpu, void *user_data)
{
    (void)cpu;
    (void)user_data;
    return 0xFF;
}


void setUp(void)
{
    memset(g_mem, 0, sizeof(g_mem));
    g_nacc = 0;
    g_wait_on_first_write = 0;
    g_cpu = z80_create(test_mread, NULL, test_mwrite, NULL, test_pread, NULL, test_pwrite, NULL,
                       test_intread, NULL);
    TEST_ASSERT_NOT_NULL(g_cpu);
    z80_reset(g_cpu);
    z80_set_reg(g_cpu, Z80_REG_PC, 0x1234);
    z80_set_reg(g_cpu, Z80_REG_SP, 0x8000);
    g_cpu->external_int_handling = true;
}


void tearDown(void)
{
    z80_destroy(g_cpu);
    g_cpu = NULL;
}


/** @brief Ověří zaznamenané přístupy proti očekávanému sledu. */
static void check_accesses(const char *kinds, const int *tst, int n)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(n, g_nacc, "number of bus accesses");
    for (int i = 0; i < n; i++) {
        TEST_ASSERT_EQUAL_CHAR_MESSAGE(kinds[i], g_kind[i], "access kind");
        TEST_ASSERT_EQUAL_INT_MESSAGE(tst[i], g_tst[i], "op_tstate at the access");
    }
}


/** @brief NMI: 11 T = 5, 3, 3; zápisy v T8 a T11, nejdřív vyšší bajt PC. */
void test_nmi(void)
{
    static const int tst[] = { 8, 11 };
    z80_nmi(g_cpu);
    int cyc = z80_process_interrupt(g_cpu);
    TEST_ASSERT_EQUAL_INT(11, cyc);
    check_accesses("WW", tst, 2);
    TEST_ASSERT_EQUAL_HEX8(0x12, g_mem[0x7FFF]);
    TEST_ASSERT_EQUAL_HEX8(0x34, g_mem[0x7FFE]);
    TEST_ASSERT_EQUAL_HEX16(0x0066, z80_get_reg(g_cpu, Z80_REG_PC));
}


/** @brief IM 1: 13 T = 7, 3, 3; zápisy v T10 a T13. */
void test_im1(void)
{
    static const int tst[] = { 10, 13 };
    g_cpu->im = 1;
    g_cpu->iff1 = g_cpu->iff2 = 1;
    z80_int(g_cpu);
    int cyc = z80_process_interrupt(g_cpu);
    TEST_ASSERT_EQUAL_INT(13, cyc);
    check_accesses("WW", tst, 2);
    TEST_ASSERT_EQUAL_HEX16(0x0038, z80_get_reg(g_cpu, Z80_REG_PC));
}


/** @brief IM 0 s RST 38h na sběrnici: 13 T = 7, 3, 3; zápisy v T10 a T13. */
void test_im0(void)
{
    static const int tst[] = { 10, 13 };
    g_cpu->im = 0;
    g_cpu->iff1 = g_cpu->iff2 = 1;
    z80_irq(g_cpu, 0xFF);
    int cyc = z80_process_interrupt(g_cpu);
    TEST_ASSERT_EQUAL_INT(13, cyc);
    check_accesses("WW", tst, 2);
    TEST_ASSERT_EQUAL_HEX16(0x0038, z80_get_reg(g_cpu, Z80_REG_PC));
}


/** @brief IM 2: 19 T = 7, 3, 3, 3, 3; zápisy v T10 a T13, čtení tabulky v T16 a T19. */
void test_im2(void)
{
    static const int tst[] = { 10, 13, 16, 19 };
    g_cpu->im = 2;
    g_cpu->i = 0x50;
    g_cpu->iff1 = g_cpu->iff2 = 1;
    g_mem[0x5020] = 0xCD;
    g_mem[0x5021] = 0xAB;
    z80_irq(g_cpu, 0x20);
    int cyc = z80_process_interrupt(g_cpu);
    TEST_ASSERT_EQUAL_INT(19, cyc);
    check_accesses("WWRR", tst, 4);
    TEST_ASSERT_EQUAL_HEX16(0xABCD, z80_get_reg(g_cpu, Z80_REG_PC));
}


/** @brief IM 2 s čekáním 2 T v prvním zápisu: další přístupy o 2 T později, přijetí 21 T. */
void test_im2_wait(void)
{
    static const int tst[] = { 10, 15, 18, 21 };
    g_cpu->im = 2;
    g_cpu->i = 0x50;
    g_cpu->iff1 = g_cpu->iff2 = 1;
    g_wait_on_first_write = 2;
    z80_irq(g_cpu, 0x20);
    int cyc = z80_process_interrupt(g_cpu);
    TEST_ASSERT_EQUAL_INT(21, cyc);
    check_accesses("WWRR", tst, 4);
}


/** @brief Čekací takty z intack_cb prodlouží cyklus potvrzení: IM 1 zápisy
 *         v T12 a T15, přijetí 15 T. */
void test_im1_wait_in_intack(void)
{
    static const int tst[] = { 12, 15 };
    z80_set_intack(g_cpu, test_intack, NULL);
    g_wait_in_intack = 2;
    g_cpu->im = 1;
    g_cpu->iff1 = g_cpu->iff2 = 1;
    z80_irq(g_cpu, 0xFF);
    TEST_ASSERT_EQUAL_INT(15, z80_process_interrupt(g_cpu));
    check_accesses("WW", tst, 2);
}


/** @brief Totéž v IM 0 s RST 38h: zápisy v T12 a T15, přijetí 15 T. */
void test_im0_wait_in_intack(void)
{
    static const int tst[] = { 12, 15 };
    z80_set_intack(g_cpu, test_intack, NULL);
    g_wait_in_intack = 2;
    g_cpu->im = 0;
    g_cpu->iff1 = g_cpu->iff2 = 1;
    z80_irq(g_cpu, 0xFF);
    TEST_ASSERT_EQUAL_INT(15, z80_process_interrupt(g_cpu));
    check_accesses("WW", tst, 2);
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nmi);
    RUN_TEST(test_im1);
    RUN_TEST(test_im0);
    RUN_TEST(test_im2);
    RUN_TEST(test_im2_wait);
    RUN_TEST(test_im1_wait_in_intack);
    RUN_TEST(test_im0_wait_in_intack);
    return UNITY_END();
}
