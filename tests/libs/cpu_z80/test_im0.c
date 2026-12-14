/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_im0.c
 * @brief Přijetí maskovaného přerušení v IM 0: vektor je opkód libovolné
 *        instrukce, ne jen RST.
 *
 * Model podle měření na MZ-800 (emu-experiments z80-redcode/hwtest/
 * README-im0.md, 2026-12-13):
 *   - opkód (první bajt i bajt za prefixem CB, DD, ED, FD) dodá zdroj
 *     přerušení: intread_cb u žádosti z80_int, znovu vektor u z80_irq;
 *   - operandy se čtou z paměti na adrese PC a PC se nezvyšuje, CALL uloží
 *     PC přerušeného programu;
 *   - každý opkód ze zdroje +2 T (u bajtu za prefixem [neověřeno]);
 *   - řetěz DD/FD ze zdroje se dělí po prefixech (cpu->im0_seq), mezi nimi
 *     se nepřijme INT ani NMI.
 * Změřené jsou NOP, JP, CALL, CB a nekonečný řetěz DD; ostatní případy
 * (ED, LD (IX+d),n, HALT, LDIR, EI) testují důsledky modelu (hypotéza).
 *
 * Výchozí stav: PC = 2000h, SP = 0F000h, IM 0, IFF1 = IFF2 = 1, externí
 * obsluha přerušení (přijetí z80_process_interrupt jako v emulátoru).
 * Paměť 2000h = 34h, 2001h = 12h. Čtení paměti se zapisují do logu
 * (adresa, M1), intread_cb vrací bajty z fronty g_seq (poslední opakuje).
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "libs/cpu-z80/z80.h"


static uint8_t g_mem[0x10000];

/** @brief Fronta bajtů pro intread_cb; za koncem opakuje poslední. */
static uint8_t g_seq[16];
static int     g_seq_len;
static int     g_intread_calls;

/** @brief Log čtení paměti. */
static uint16_t g_rd_addr[64];
static int      g_rd_m1[64];
static int      g_rd_n;

/** @brief Čtení této adresy zavolá z80_set_reg(BC, 1234h) (-1 = vypnuto). */
static int g_setreg_addr;

static int g_call_cb_n;
static int g_ctrl_ev_n;
static int g_post_step_n;

static uint8_t test_mread(struct z80_s *cpu, uint16_t addr, int m1, void *u)
{
    (void)cpu; (void)u;
    if (g_rd_n < 64) { g_rd_addr[g_rd_n] = addr; g_rd_m1[g_rd_n] = m1; g_rd_n++; }
    if ((int)addr == g_setreg_addr) z80_set_reg(cpu, Z80_REG_BC, 0x1234);
    return g_mem[addr];
}

static void test_mwrite(struct z80_s *cpu, uint16_t addr, uint8_t v, void *u)
{ (void)cpu; (void)u; g_mem[addr] = v; }

static uint8_t test_pread(struct z80_s *cpu, uint16_t port, void *u)
{ (void)cpu; (void)port; (void)u; return 0xFF; }

static void test_pwrite(struct z80_s *cpu, uint16_t port, uint8_t v, void *u)
{ (void)cpu; (void)port; (void)v; (void)u; }

static uint8_t test_intread(struct z80_s *cpu, void *u)
{
    (void)cpu; (void)u;
    int i = g_intread_calls < g_seq_len ? g_intread_calls : g_seq_len - 1;
    g_intread_calls++;
    return g_seq[i];
}

static void test_call_cb(z80_t *cpu, uint16_t site, uint16_t target,
                         uint16_t ret, void *u)
{ (void)cpu; (void)site; (void)target; (void)ret; (void)u; g_call_cb_n++; }

static void test_ctrl_ev(z80_t *cpu, uint8_t ev, uint16_t pc, void *u)
{ (void)cpu; (void)ev; (void)pc; (void)u; g_ctrl_ev_n++; }

static void test_post_step(z80_t *cpu, void *u)
{ (void)cpu; (void)u; g_post_step_n++; }


static z80_t *g_cpu;

static z80_t *make_cpu(void)
{
    z80_t *c = z80_create(test_mread, NULL, test_mwrite, NULL,
                          test_pread, NULL, test_pwrite, NULL,
                          test_intread, NULL);
    TEST_ASSERT_NOT_NULL(c);
    c->external_int_handling = true;
    c->pc = 0x2000;
    c->sp = 0xF000;
    c->im = 0;
    c->iff1 = 1;
    c->iff2 = 1;
    c->r = 0x10;
    return c;
}

void setUp(void)
{
    memset(g_mem, 0, sizeof(g_mem));
    g_mem[0x2000] = 0x34;
    g_mem[0x2001] = 0x12;
    g_seq_len = 1;
    g_seq[0] = 0xFF;
    g_intread_calls = 0;
    g_rd_n = 0;
    g_setreg_addr = -1;
    g_call_cb_n = 0;
    g_ctrl_ev_n = 0;
    g_post_step_n = 0;
    g_cpu = make_cpu();
}

void tearDown(void)
{
    z80_destroy(g_cpu);
    g_cpu = NULL;
}

/** @brief Nastaví frontu intread_cb. */
static void set_seq(const uint8_t *b, int n)
{
    memcpy(g_seq, b, (size_t)n);
    g_seq_len = n;
}

/** @brief Žádost z80_int (opkódy z intread_cb), přijetí, vrací T-stavy. */
static int accept_bus(void)
{
    z80_int(g_cpu);
    g_rd_n = 0;
    return z80_process_interrupt(g_cpu);
}

/** @brief Žádost z80_irq(vec), přijetí, vrací T-stavy. */
static int accept_vec(uint8_t vec)
{
    z80_irq(g_cpu, vec);
    g_rd_n = 0;
    return z80_process_interrupt(g_cpu);
}

/** @brief Žádné čtení paměti v logu nebylo M1 (opkódy jdou ze zdroje). */
static void assert_no_m1_reads(void)
{
    for (int i = 0; i < g_rd_n; i++)
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_rd_m1[i], "memory M1 read in IM 0");
}

/** @brief Společný stav po přijetí: IFF zrušené, přijetí dokončené. */
static void assert_done_common(void)
{
    TEST_ASSERT_FALSE(g_cpu->int_pending);
    TEST_ASSERT_EQUAL_UINT8(0, g_cpu->iff1);
    TEST_ASSERT_EQUAL_UINT8(0, g_cpu->iff2);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, g_cpu->im0_seq);
}


/** @test RST z vektoru jako dřív: 13 T, uloží 2000h, R + 1, bez čtení paměti. */
void test_rst_explicit(void)
{
    TEST_ASSERT_EQUAL_INT(13, accept_vec(0xFF));
    assert_done_common();
    TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0xEFFE, g_cpu->sp);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_mem[0xEFFE]);
    TEST_ASSERT_EQUAL_HEX8(0x20, g_mem[0xEFFF]);
    TEST_ASSERT_EQUAL_HEX8(0x11, g_cpu->r);
    TEST_ASSERT_EQUAL_INT(0, g_rd_n);
    TEST_ASSERT_EQUAL_INT(0, g_intread_calls);
}

/** @test RST ze sběrnice (z80_int, duch F7h): jedno volání intread_cb, cíl 30h. */
void test_rst_bus(void)
{
    const uint8_t s[] = { 0xF7 };
    set_seq(s, 1);
    TEST_ASSERT_EQUAL_INT(13, accept_bus());
    TEST_ASSERT_EQUAL_HEX16(0x0030, g_cpu->pc);
    TEST_ASSERT_EQUAL_INT(1, g_intread_calls);
    TEST_ASSERT_EQUAL_HEX8(0xF7, g_cpu->int_vector);
}

/** @test NOP (00h, změřeno): 6 T, PC i SP beze změny, nic se neuloží. */
void test_nop(void)
{
    TEST_ASSERT_EQUAL_INT(6, accept_vec(0x00));
    assert_done_common();
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0xF000, g_cpu->sp);
    TEST_ASSERT_EQUAL_HEX8(0x11, g_cpu->r);
    TEST_ASSERT_EQUAL_INT(0, g_rd_n);
}

/** @test INC A (3Ch): A + 1, příznaky zapsané, Q = F (ne 0 jako u RST). */
void test_inc_a_sets_q(void)
{
    g_cpu->af.h = 0x7F;
    TEST_ASSERT_EQUAL_INT(6, accept_vec(0x3C));
    TEST_ASSERT_EQUAL_HEX8(0x80, g_cpu->af.h);
    TEST_ASSERT_EQUAL_HEX8(g_cpu->af.l, g_cpu->q);
    TEST_ASSERT_TRUE(g_cpu->af.l & 0x04);       /* P/V přetečení */
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
}

/** @test JP nn (změřeno): oba operandy z 2000h, cíl 3434h, 12 T. */
void test_jp_operands_from_pc(void)
{
    TEST_ASSERT_EQUAL_INT(12, accept_vec(0xC3));
    assert_done_common();
    TEST_ASSERT_EQUAL_HEX16(0x3434, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0x3434, g_cpu->wz.w);
    TEST_ASSERT_EQUAL_HEX16(0xF000, g_cpu->sp);
    TEST_ASSERT_EQUAL_INT(2, g_rd_n);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_rd_addr[0]);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_rd_addr[1]);
    assert_no_m1_reads();
}

/** @test CALL nn (změřeno): cíl 3434h, uloží 2000h (PC se nezvýšil), 19 T;
 *        call_cb se v IM 0 nevolá. */
void test_call_pushes_pc(void)
{
    z80_set_call(g_cpu, test_call_cb, NULL);
    TEST_ASSERT_EQUAL_INT(19, accept_vec(0xCD));
    assert_done_common();
    TEST_ASSERT_EQUAL_HEX16(0x3434, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0xEFFE, g_cpu->sp);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_mem[0xEFFE]);
    TEST_ASSERT_EQUAL_HEX8(0x20, g_mem[0xEFFF]);
    TEST_ASSERT_EQUAL_INT(0, g_call_cb_n);
    assert_no_m1_reads();
}

/** @test RST z IM 0 nehlásí cpu_ctrl_event (není to RST z programu). */
void test_rst_no_ctrl_event(void)
{
    z80_set_cpu_ctrl_event(g_cpu, test_ctrl_ev, NULL);
    accept_vec(0xEF);
    TEST_ASSERT_EQUAL_HEX16(0x0028, g_cpu->pc);
    TEST_ASSERT_EQUAL_INT(0, g_ctrl_ev_n);
}

/** @test CB (změřeno): bajt za CB jde znovu ze zdroje, CB CB = SET 1,E;
 *        2 volání intread_cb, 8 + 2 + 2 = 12 T, R + 2. */
void test_cb_second_byte_from_source(void)
{
    const uint8_t s[] = { 0xCB };
    set_seq(s, 1);
    g_cpu->de.l = 0x00;
    TEST_ASSERT_EQUAL_INT(12, accept_bus());
    assert_done_common();
    TEST_ASSERT_EQUAL_HEX8(0x02, g_cpu->de.l);
    TEST_ASSERT_EQUAL_INT(2, g_intread_calls);
    TEST_ASSERT_EQUAL_HEX8(0x12, g_cpu->r);
    TEST_ASSERT_EQUAL_INT(0, g_rd_n);
}

/** @test CB z explicitního vektoru: druhý bajt je znovu vektor (CB CB),
 *        intread_cb se nevolá. */
void test_cb_explicit_repeats_vector(void)
{
    g_cpu->de.l = 0x00;
    TEST_ASSERT_EQUAL_INT(12, accept_vec(0xCB));
    TEST_ASSERT_EQUAL_HEX8(0x02, g_cpu->de.l);
    TEST_ASSERT_EQUAL_INT(0, g_intread_calls);
}

/** @test ED (hypotéza podle CB): ED 47 = LD I,A, 9 + 4 = 13 T. */
void test_ed_second_byte_from_source(void)
{
    const uint8_t s[] = { 0xED, 0x47 };
    set_seq(s, 2);
    g_cpu->af.h = 0x5A;
    TEST_ASSERT_EQUAL_INT(13, accept_bus());
    assert_done_common();
    TEST_ASSERT_EQUAL_HEX8(0x5A, g_cpu->i);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
}

/** @test DD 36 d n (hypotéza): opkódy ze zdroje, d i n z 2000h:
 *        LD (IX+34h),34h, 19 + 4 = 23 T. */
void test_dd_displacement_from_pc(void)
{
    const uint8_t s[] = { 0xDD, 0x36 };
    set_seq(s, 2);
    g_cpu->ix.w = 0x8000;
    TEST_ASSERT_EQUAL_INT(23, accept_bus());
    assert_done_common();
    TEST_ASSERT_EQUAL_HEX8(0x34, g_mem[0x8034]);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
    assert_no_m1_reads();
}

/** @test Nekonečný řetěz DD (změřeno: stroj se zastaví): přijetí skončí za
 *        prefixem, im0_seq zůstane, každý krok další prefix 6 T, R + 1,
 *        PC a SP beze změny; INT ani NMI se mezi tím nepřijmou. */
void test_dd_chain_hangs(void)
{
    g_cpu->iff2 = 1;
    TEST_ASSERT_EQUAL_INT(6, accept_vec(0xDD));
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_VECTOR, g_cpu->im0_seq);
    TEST_ASSERT_EQUAL_HEX8(0x11, g_cpu->r);
    for (int i = 0; i < 100; i++) {
        TEST_ASSERT_EQUAL_INT(6, z80_step(g_cpu));
        TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_VECTOR, g_cpu->im0_seq);
    }
    TEST_ASSERT_EQUAL_HEX8((0x11 + 100) & 0x7F, g_cpu->r);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0xF000, g_cpu->sp);

    z80_nmi(g_cpu);
    TEST_ASSERT_EQUAL_INT(0, z80_process_interrupt(g_cpu));
    TEST_ASSERT_TRUE(g_cpu->nmi_pending);
    TEST_ASSERT_EQUAL_INT(6, z80_step(g_cpu));
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
}

/** @test Řetěz DD ze zdroje skončí instrukcí: DD DD 21 nn = LD IX,nn s nn
 *        z 2000h (3434h). Přijetí 6 T, krok 14 + 4 = 18 T, pak hotovo. */
void test_dd_chain_then_instruction(void)
{
    /* Volání: vektor DD, DD (prefix pro další krok, znovu se nečte), 21. */
    const uint8_t s[] = { 0xDD, 0xDD, 0x21 };
    set_seq(s, 3);
    TEST_ASSERT_EQUAL_INT(6, accept_bus());
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_BUS, g_cpu->im0_seq);
    TEST_ASSERT_EQUAL_HEX8(0xDD, g_cpu->im0_prefix);
    TEST_ASSERT_EQUAL_INT(2, g_intread_calls);
    g_rd_n = 0;
    TEST_ASSERT_EQUAL_INT(18, z80_step(g_cpu));
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, g_cpu->im0_seq);
    TEST_ASSERT_EQUAL_HEX8(0, g_cpu->im0_prefix);
    TEST_ASSERT_EQUAL_HEX16(0x3434, g_cpu->ix.w);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX8(0x13, g_cpu->r);
    TEST_ASSERT_EQUAL_INT(3, g_intread_calls);
    assert_no_m1_reads();
    /* Další krok je zase instrukce z paměti (34h = INC (HL)). */
    g_rd_n = 0;
    z80_step(g_cpu);
    TEST_ASSERT_EQUAL_HEX16(0x2001, g_cpu->pc);
    TEST_ASSERT_EQUAL_INT(1, g_rd_m1[0]);
}

/** @test Smíšený řetěz DD FD 21 ze zdroje: platí poslední prefix, LD IY,nn
 *        (3434h), HL i IX beze změny; 6 + 18 = 24 T, tři čtení ze zdroje
 *        (model, neměřeno). */
void test_dd_fd_chain_last_prefix(void)
{
    const uint8_t s[] = { 0xDD, 0xFD, 0x21 };
    set_seq(s, 3);
    g_cpu->hl.w = 0x1111;
    g_cpu->ix.w = 0x0000;
    g_cpu->iy.w = 0x2222;
    TEST_ASSERT_EQUAL_INT(6, accept_bus());
    TEST_ASSERT_EQUAL_HEX8(0xFD, g_cpu->im0_prefix);
    TEST_ASSERT_EQUAL_INT(18, z80_step(g_cpu));
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, g_cpu->im0_seq);
    TEST_ASSERT_EQUAL_HEX16(0x3434, g_cpu->iy.w);
    TEST_ASSERT_EQUAL_HEX16(0x1111, g_cpu->hl.w);
    TEST_ASSERT_EQUAL_HEX16(0x0000, g_cpu->ix.w);
    TEST_ASSERT_EQUAL_HEX8(0x13, g_cpu->r);
    TEST_ASSERT_EQUAL_INT(3, g_intread_calls);
}

/** Vektor, který zadá intack_irq při potvrzení (-1 = nic). */
static int g_irq_in_intack;

/** @brief intack_cb: zadá novou explicitní žádost g_irq_in_intack. */
static void intack_irq(z80_t *c, void *u)
{
    (void)u;
    if (g_irq_in_intack >= 0) z80_irq(c, (uint8_t)g_irq_in_intack);
    g_irq_in_intack = -1;
}

/** @test Nová žádost z intack_cb nezmění zdroj přijímané instrukce: vektor
 *        CB provede CB CB = SET 1,E; žádost FFh čeká na příští přijetí. */
void test_irq_in_intack_waits(void)
{
    z80_set_intack(g_cpu, intack_irq, NULL);
    g_irq_in_intack = 0xFF;
    g_cpu->de.l = 0x00;
    g_cpu->af.h = 0x00;
    TEST_ASSERT_EQUAL_INT(12, accept_vec(0xCB));
    TEST_ASSERT_EQUAL_HEX8(0x02, g_cpu->de.l);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_cpu->af.h);
    TEST_ASSERT_TRUE(g_cpu->int_pending);
    TEST_ASSERT_TRUE(g_cpu->int_vector_valid);
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_cpu->int_vector);
}

/** @test Nová žádost mezi kroky řetězu DD (explicitní vektor) řetěz nezmění:
 *        další krok je zase DD (6 T), PC a SP beze změny. */
void test_irq_between_chain_steps(void)
{
    TEST_ASSERT_EQUAL_INT(6, accept_vec(0xDD));
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_VECTOR, g_cpu->im0_seq);
    z80_irq(g_cpu, 0xFF);
    TEST_ASSERT_EQUAL_INT(6, z80_step(g_cpu));
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_VECTOR, g_cpu->im0_seq);
    TEST_ASSERT_EQUAL_HEX8(0xDD, g_cpu->im0_vector);
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0xF000, g_cpu->sp);
    TEST_ASSERT_TRUE(g_cpu->int_pending);
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_cpu->int_vector);
}

/** @test Řetěz DD v dávce s interní obsluhou: z80_execute vrátí po přijetí
 *        a každé další volání provede jeden prefix. */
void test_dd_chain_batch_internal(void)
{
    g_cpu->external_int_handling = false;
    z80_irq(g_cpu, 0xDD);
    int t = z80_execute(g_cpu, 100);
    TEST_ASSERT_EQUAL_INT(6, t);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_VECTOR, g_cpu->im0_seq);
    TEST_ASSERT_EQUAL_INT(6, z80_execute(g_cpu, 100));
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
}

/** @test Přijetí v IM 0 uvnitř dávky (interní obsluha) nechá dávce její
 *        registrovou cache: z80_set_reg z callbacku pozdější instrukce téže
 *        dávky se neztratí. NOP z vektoru, pak LD A,(3000h) (čtení zavolá
 *        z80_set_reg(BC)) a HALT. */
void test_batch_keeps_register_cache(void)
{
    g_cpu->external_int_handling = false;
    g_mem[0x2000] = 0x3A; g_mem[0x2001] = 0x00; g_mem[0x2002] = 0x30;
    g_mem[0x2003] = 0x76;
    g_setreg_addr = 0x3000;
    z80_irq(g_cpu, 0x00);
    z80_execute(g_cpu, 100);
    TEST_ASSERT_TRUE(g_cpu->halted);
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_cpu->bc.w);
}

/** @test Pokračování řetězu nevolá post_step (je součást přijetí). */
void test_dd_chain_no_post_step(void)
{
    z80_set_post_step(g_cpu, test_post_step, NULL);
    accept_vec(0xFD);
    z80_step(g_cpu);
    z80_step(g_cpu);
    TEST_ASSERT_EQUAL_INT(0, g_post_step_n);
}

/** @test z80_reset přijetí v IM 0 ukončí. */
void test_reset_clears_im0_seq(void)
{
    accept_vec(0xDD);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_VECTOR, g_cpu->im0_seq);
    z80_reset(g_cpu);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, g_cpu->im0_seq);
}

/** @test Přijetí z HALT: operand z adresy za HALT (návratová adresa).
 *        HALT na 2000h, JP nn, na 2001h 12h -> cíl 1212h. */
void test_from_halt_operand_after_halt(void)
{
    g_mem[0x2000] = 0x76;
    z80_step(g_cpu);
    TEST_ASSERT_TRUE(g_cpu->halted);
    TEST_ASSERT_EQUAL_INT(12, accept_vec(0xC3));
    TEST_ASSERT_FALSE(g_cpu->halted);
    TEST_ASSERT_EQUAL_HEX16(0x1212, g_cpu->pc);
}

/** @test HALT dodaný v IM 0 (hypotéza): CPU zastaví, další přijetí uloží
 *        2000h (PC přerušeného programu). */
void test_halt_from_im0(void)
{
    TEST_ASSERT_EQUAL_INT(6, accept_vec(0x76));
    TEST_ASSERT_TRUE(g_cpu->halted);
    TEST_ASSERT_EQUAL_INT(4, z80_step(g_cpu));
    g_cpu->iff1 = 1;
    accept_vec(0xFF);
    TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_mem[0xEFFE]);
    TEST_ASSERT_EQUAL_HEX8(0x20, g_mem[0xEFFF]);
}

/** @test EI dodaný v IM 0: IFF1 = IFF2 = 1 s odkladem jedné instrukce. */
void test_ei_from_im0(void)
{
    TEST_ASSERT_EQUAL_INT(6, accept_vec(0xFB));
    TEST_ASSERT_EQUAL_UINT8(1, g_cpu->iff1);
    TEST_ASSERT_EQUAL_UINT8(1, g_cpu->iff2);
    TEST_ASSERT_TRUE(g_cpu->ei_delay);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, g_cpu->im0_seq);
}

/** @test RET Z dodaný v IM 0: splněný vybere adresu ze zásobníku (11 + 2 T),
 *        nesplněný nechá PC (5 + 2 T). */
void test_ret_cc_from_im0(void)
{
    g_mem[0xF000] = 0x78; g_mem[0xF001] = 0x56;
    g_cpu->af.l = 0x40;                          /* ZF */
    TEST_ASSERT_EQUAL_INT(13, accept_vec(0xC8));
    TEST_ASSERT_EQUAL_HEX16(0x5678, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX16(0xF002, g_cpu->sp);

    g_cpu->pc = 0x2000; g_cpu->sp = 0xF000; g_cpu->iff1 = 1;
    g_cpu->af.l = 0x00;
    TEST_ASSERT_EQUAL_INT(7, accept_vec(0xC8));
    TEST_ASSERT_EQUAL_HEX16(0x2000, g_cpu->pc);
}

/** @test LDIR dodaný v IM 0 (hypotéza): opakování vrátí PC o 2 (1FFEh),
 *        protože se při čtení opkódů nezvýšilo. */
void test_ldir_repeat_moves_pc_back(void)
{
    const uint8_t s[] = { 0xED, 0xB0 };
    set_seq(s, 2);
    g_cpu->hl.w = 0x3000; g_cpu->de.w = 0x4000; g_cpu->bc.w = 0x0002;
    g_mem[0x3000] = 0xAB;
    TEST_ASSERT_EQUAL_INT(25, accept_bus());
    TEST_ASSERT_EQUAL_HEX8(0xAB, g_mem[0x4000]);
    TEST_ASSERT_EQUAL_HEX16(0x1FFE, g_cpu->pc);
}

/** @test Dvě instance: přijetí v IM 0 jedné neovlivní druhou. */
void test_two_instances(void)
{
    z80_t *b = make_cpu();
    accept_vec(0xDD);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_VECTOR, g_cpu->im0_seq);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, b->im0_seq);
    g_mem[0x2000] = 0x00;
    TEST_ASSERT_EQUAL_INT(4, z80_step(b));
    TEST_ASSERT_EQUAL_HEX16(0x2001, b->pc);
    z80_destroy(b);
}

/** @test IM 1 a IM 2 beze změny: 13 T a 19 T, bez instrukce z vektoru. */
void test_im1_im2_unchanged(void)
{
    g_cpu->im = 1;
    TEST_ASSERT_EQUAL_INT(13, accept_vec(0x00));
    TEST_ASSERT_EQUAL_HEX16(0x0038, g_cpu->pc);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, g_cpu->im0_seq);
}

/** @brief Nový výchozí stav uprostřed testu (další případ téhož testu). */
static void reset_case(void)
{
    tearDown();
    setUp();
}

/**
 * @brief Přijetí ze sběrnice s frontou s, vrátí int_ack_im0_call.
 *
 * Kontroluje i int_ack_vector (první bajt), int_ack_im (0) a
 * int_ack_explicit (false); přijetí musí skončit v prvním kroku.
 */
static bool ack_call_for(const uint8_t *s, int n)
{
    set_seq(s, n);
    TEST_ASSERT_TRUE(accept_bus() > 0);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, g_cpu->im0_seq);
    TEST_ASSERT_EQUAL_HEX8(s[0], g_cpu->int_ack_vector);
    TEST_ASSERT_EQUAL_UINT8(0, g_cpu->int_ack_im);
    TEST_ASSERT_FALSE(g_cpu->int_ack_explicit);
    return g_cpu->int_ack_im0_call;
}

/** @test int_ack_im0_call: RST a CALL i za ignorovaným prefixem ano. */
void test_ack_call_rst_call_after_prefix(void)
{
    const uint8_t rst[] = { 0xC7 }, call[] = { 0xCD };
    const uint8_t dd_rst[] = { 0xDD, 0xC7 }, fd_call[] = { 0xFD, 0xCD };
    TEST_ASSERT_TRUE(ack_call_for(rst, 1));
    reset_case();
    TEST_ASSERT_TRUE(ack_call_for(call, 1));
    /* Operandy z PC bez zvýšení: oba bajty z 2000h. */
    TEST_ASSERT_EQUAL_HEX16(0x3434, g_cpu->pc);
    reset_case();
    TEST_ASSERT_TRUE(ack_call_for(dd_rst, 2));
    TEST_ASSERT_EQUAL_HEX16(0x0000, g_cpu->pc);
    TEST_ASSERT_EQUAL_HEX8(0x20, g_mem[0xEFFF]);
    reset_case();
    TEST_ASSERT_TRUE(ack_call_for(fd_call, 2));
    TEST_ASSERT_EQUAL_HEX16(0x3434, g_cpu->pc);
}

/** @test int_ack_im0_call u CALL cc: jen provedené volání. */
void test_ack_call_conditional(void)
{
    const uint8_t dd_callnz[] = { 0xDD, 0xC4 }, callnz[] = { 0xC4 };
    g_cpu->af.l = 0x00;   /* Z = 0: CALL NZ se provede */
    TEST_ASSERT_TRUE(ack_call_for(dd_callnz, 2));
    TEST_ASSERT_EQUAL_HEX16(0xEFFE, g_cpu->sp);
    reset_case();
    g_cpu->af.l = 0x40;   /* Z = 1: neprovede se, nic se neuloží */
    TEST_ASSERT_FALSE(ack_call_for(callnz, 1));
    TEST_ASSERT_EQUAL_HEX16(0xF000, g_cpu->sp);
}

/** @test int_ack_im0_call: PUSH s hodnotou PC a NOP volání nejsou. */
void test_ack_call_push_nop(void)
{
    const uint8_t push[] = { 0xDD, 0xC5 }, nop[] = { 0x00 };
    g_cpu->bc.w = 0x2000;
    TEST_ASSERT_FALSE(ack_call_for(push, 2));
    TEST_ASSERT_EQUAL_HEX16(0xEFFE, g_cpu->sp);
    reset_case();
    TEST_ASSERT_FALSE(ack_call_for(nop, 1));
}

/** @test ED 56 / ED 5E z IM 0: int_ack_im zůstane 0, IM se změní, volání ne. */
void test_ack_im_at_entry(void)
{
    const uint8_t im1[] = { 0xED, 0x56 }, im2[] = { 0xED, 0x5E };
    TEST_ASSERT_FALSE(ack_call_for(im1, 2));
    TEST_ASSERT_EQUAL_UINT8(1, g_cpu->im);
    reset_case();
    TEST_ASSERT_FALSE(ack_call_for(im2, 2));
    TEST_ASSERT_EQUAL_UINT8(2, g_cpu->im);
    TEST_ASSERT_EQUAL_HEX16(0xF000, g_cpu->sp);
}

/** @test Řetěz DD FD CD přes dva kroky: příznak nastaví až krok s CALL. */
void test_ack_call_chain_sets_on_completion(void)
{
    const uint8_t s[] = { 0xDD, 0xFD, 0xCD };
    set_seq(s, 3);
    TEST_ASSERT_EQUAL_INT(6, accept_bus());
    TEST_ASSERT_FALSE(g_cpu->int_ack_im0_call);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_BUS, g_cpu->im0_seq);
    z80_step(g_cpu);
    TEST_ASSERT_EQUAL_UINT8(Z80_IM0_SEQ_NONE, g_cpu->im0_seq);
    TEST_ASSERT_TRUE(g_cpu->int_ack_im0_call);
    TEST_ASSERT_EQUAL_HEX16(0x3434, g_cpu->pc);
}

/** @test Explicitní vektor: int_ack_vector a int_ack_explicit. */
void test_ack_explicit_vector(void)
{
    TEST_ASSERT_EQUAL_INT(13, accept_vec(0xEF));
    TEST_ASSERT_EQUAL_HEX8(0xEF, g_cpu->int_ack_vector);
    TEST_ASSERT_TRUE(g_cpu->int_ack_explicit);
    TEST_ASSERT_TRUE(g_cpu->int_ack_im0_call);
    TEST_ASSERT_EQUAL_INT(0, g_intread_calls);
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_rst_explicit);
    RUN_TEST(test_rst_bus);
    RUN_TEST(test_nop);
    RUN_TEST(test_inc_a_sets_q);
    RUN_TEST(test_jp_operands_from_pc);
    RUN_TEST(test_call_pushes_pc);
    RUN_TEST(test_rst_no_ctrl_event);
    RUN_TEST(test_cb_second_byte_from_source);
    RUN_TEST(test_cb_explicit_repeats_vector);
    RUN_TEST(test_ed_second_byte_from_source);
    RUN_TEST(test_dd_displacement_from_pc);
    RUN_TEST(test_dd_chain_hangs);
    RUN_TEST(test_dd_chain_then_instruction);
    RUN_TEST(test_dd_fd_chain_last_prefix);
    RUN_TEST(test_irq_in_intack_waits);
    RUN_TEST(test_irq_between_chain_steps);
    RUN_TEST(test_dd_chain_batch_internal);
    RUN_TEST(test_batch_keeps_register_cache);
    RUN_TEST(test_dd_chain_no_post_step);
    RUN_TEST(test_reset_clears_im0_seq);
    RUN_TEST(test_from_halt_operand_after_halt);
    RUN_TEST(test_halt_from_im0);
    RUN_TEST(test_ei_from_im0);
    RUN_TEST(test_ret_cc_from_im0);
    RUN_TEST(test_ldir_repeat_moves_pc_back);
    RUN_TEST(test_two_instances);
    RUN_TEST(test_im1_im2_unchanged);
    RUN_TEST(test_ack_call_rst_call_after_prefix);
    RUN_TEST(test_ack_call_conditional);
    RUN_TEST(test_ack_call_push_nop);
    RUN_TEST(test_ack_im_at_entry);
    RUN_TEST(test_ack_call_chain_sets_on_completion);
    RUN_TEST(test_ack_explicit_vector);
    return UNITY_END();
}
