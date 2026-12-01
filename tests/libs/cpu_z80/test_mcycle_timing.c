/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_mcycle_timing.c
 * @brief Unit test T-stavu každého přístupu na sběrnici u každého opkódu Z80.
 *
 * Callback paměti a portu vidí v cpu->op_tstate čas od začátku instrukce
 * v okamžiku přístupu. Na něm závisí synchronizace s GDG (čekání u VRAM,
 * okamžik zápisu na port vůči paprsku, duch sběrnice) i časy v trace-suite.
 * Test u každého opkódu (základní sada, CB, ED, DD a FD, DD CB a FD CB)
 * porovná druh a op_tstate každého přístupu se sledem M-cyklů podle Zilog
 * UM0080 (Z80 CPU User Manual, délky M-cyklů u každé instrukce; v bázi
 * mz800-knowledge manuals/chip/src/z80/z80_um0080.pdf).
 *
 * Pravidlo: každý M-cyklus začíná po skončení předchozího. Přístup
 * na sběrnici leží na začátku svého M-cyklu a končí po základní délce
 * (výběr instrukce M1 4 T, čtení a zápis paměti 3 T, vstup a výstup 4 T);
 * delší M-cyklus má vnitřní takty až za přístupem. Callback se volá na konci
 * přístupu, tedy op_tstate = začátek M-cyklu + základní délka. M-cyklus bez
 * přístupu (jen vnitřní takty) jen posune další M-cykly.
 *
 * Na skutečném MZ-800 (procesor Sharp LH0080A) ověřeno měřením polohy čtení
 * (emu-experiments z80-mcycle/hwtest/VYSLEDKY1.md, 2026-12-01): INI, IND, INIR
 * čtou port v T13 a LD A,(IX+d) i BIT b,(IX+d) čtou data v T19. U INI je pořadí
 * M-cyklů (4, 5, 4, 3): vstup 4 T hned po druhém M1, zápis do paměti 3 T až
 * po něm (UM0080 uvádí u INI délky 4, 5, 3, 4 bez ohledu na pořadí).
 *
 * Zápis sledu M-cyklů (jeden token na M-cyklus, odděleno mezerou):
 *   Mn  výběr instrukce (M1), n T celkem (4, 5 nebo 6)
 *   Rn  čtení paměti (i operand), n T celkem (3 až 5)
 *   Wn  zápis do paměti, n T celkem (3 nebo 5)
 *   In  vstup z portu, n T celkem (4)
 *   On  výstup na port, n T celkem (4)
 *   Xn  jen vnitřní takty, n T
 * Součet délek musí být délka instrukce, kterou vrátí z80_step().
 *
 * Vynechané: HALT (opakuje se), DD a FD následované dalším prefixem (jádro je
 * zpracuje jako dvě instrukce), přijetí přerušení.
 *
 * Standalone test - cpu-z80 bez emulátoru, paměť simulovaná v testu.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "libs/cpu-z80/z80.h"


/** Plná 64 KB paměť testu. */
static uint8_t g_mem[0x10000];

/** Adresa testované instrukce. */
#define CODE 0x0100
/** Adresa dat (HL, IX + d, IY + d, cíl nn). */
#define DATA 0x4000
/** Druhá adresa dat (DE). */
#define DATA2 0x5000
/** Vrchol zásobníku. */
#define STACKTOP 0x8000

/** Největší počet přístupů jedné instrukce. */
#define MAX_ACC 16

/** Druh a op_tstate každého přístupu v pořadí. */
static char g_kind[MAX_ACC];
static int g_tst[MAX_ACC];
static int g_nacc;

static z80_t *g_cpu;
static int g_fail;


/** @brief Zaznamená přístup (druh, op_tstate). */
static void rec(char kind, int t)
{
    if (g_nacc < MAX_ACC) {
        g_kind[g_nacc] = kind;
        g_tst[g_nacc] = t;
    }
    g_nacc++;
}


static uint8_t test_mread(struct z80_s *cpu, uint16_t addr, int m1_state, void *user_data)
{
    (void)user_data;
    rec(m1_state ? 'M' : 'R', cpu->op_tstate);
    return g_mem[addr];
}


static void test_mwrite(struct z80_s *cpu, uint16_t addr, uint8_t value, void *user_data)
{
    (void)user_data;
    rec('W', cpu->op_tstate);
    g_mem[addr] = value;
}


static uint8_t test_pread(struct z80_s *cpu, uint16_t port, void *user_data)
{
    (void)port;
    (void)user_data;
    rec('I', cpu->op_tstate);
    return 0x55;
}


static void test_pwrite(struct z80_s *cpu, uint16_t port, uint8_t value, void *user_data)
{
    (void)port;
    (void)value;
    (void)user_data;
    rec('O', cpu->op_tstate);
}


static uint8_t test_intread(struct z80_s *cpu, void *user_data)
{
    (void)cpu;
    (void)user_data;
    return 0xFF;
}


void setUp(void)
{
    g_fail = 0;
    g_cpu = z80_create(test_mread, NULL, test_mwrite, NULL, test_pread, NULL, test_pwrite, NULL,
                       test_intread, NULL);
    TEST_ASSERT_NOT_NULL(g_cpu);
}


void tearDown(void)
{
    z80_destroy(g_cpu);
    g_cpu = NULL;
}


/* ===========================================================================
 *  Sled M-cyklů podle UM0080
 * =========================================================================== */

/** @brief Je podmínka cc (0..7: NZ Z NC C PO PE P M) splněna pro příznaky f? */
static bool cond_true(int cc, uint8_t f)
{
    static const uint8_t mask[4] = { 0x40, 0x01, 0x04, 0x80 };     /* Z C P/V S */
    bool set = (f & mask[cc >> 1]) != 0;
    return (cc & 1) ? set : !set;
}


/**
 * @brief Sled M-cyklů instrukce základní sady (bez prefixu).
 *
 * @param op    Opkód.
 * @param taken Podmínka skoku, volání, návratu nebo DJNZ splněna.
 * @return Řetězec sledu, nebo NULL pro vynechaný opkód (HALT, prefixy).
 */
static const char *spec_main(uint8_t op, bool taken)
{
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7, p = y >> 1, q = y & 1;
    switch (x) {
    case 0:
        switch (z) {
        case 0:
            if (y == 0 || y == 1) return "M4";                          /* NOP, EX AF,AF' */
            if (y == 2) return taken ? "M5 R3 X5" : "M5 R3";            /* DJNZ e: 13 / 8 */
            if (y == 3) return "M4 R3 X5";                              /* JR e: 12 */
            return taken ? "M4 R3 X5" : "M4 R3";                        /* JR cc,e: 12 / 7 */
        case 1:
            return q ? "M4 X4 X3" : "M4 R3 R3";                         /* ADD HL,rr 11 / LD rr,nn 10 */
        case 2:
            switch (y) {
            case 0: case 2: return "M4 W3";                             /* LD (BC),A, LD (DE),A */
            case 1: case 3: return "M4 R3";                             /* LD A,(BC), LD A,(DE) */
            case 4: return "M4 R3 R3 W3 W3";                            /* LD (nn),HL 16 */
            case 5: return "M4 R3 R3 R3 R3";                            /* LD HL,(nn) 16 */
            case 6: return "M4 R3 R3 W3";                               /* LD (nn),A 13 */
            default: return "M4 R3 R3 R3";                              /* LD A,(nn) 13 */
            }
        case 3: return "M6";                                            /* INC/DEC rr */
        case 4: case 5: return (y == 6) ? "M4 R4 W3" : "M4";            /* INC/DEC (HL) 11 */
        case 6: return (y == 6) ? "M4 R3 W3" : "M4 R3";                 /* LD (HL),n 10 / LD r,n 7 */
        default: return "M4";                                           /* RLCA ... CCF */
        }
    case 1:
        if (op == 0x76) return NULL;                                    /* HALT */
        if (z == 6) return "M4 R3";                                     /* LD r,(HL) */
        if (y == 6) return "M4 W3";                                     /* LD (HL),r */
        return "M4";
    case 2:
        return (z == 6) ? "M4 R3" : "M4";                               /* ALU A,(HL) / r */
    default:
        switch (z) {
        case 0: return taken ? "M5 R3 R3" : "M5";                       /* RET cc 11 / 5 */
        case 1:
            if (!q) return "M4 R3 R3";                                  /* POP rr */
            if (p == 0) return "M4 R3 R3";                              /* RET */
            if (p == 3) return "M6";                                    /* LD SP,HL */
            return "M4";                                                /* EXX, JP (HL) */
        case 2: return "M4 R3 R3";                                      /* JP cc,nn */
        case 3:
            switch (y) {
            case 0: return "M4 R3 R3";                                  /* JP nn */
            case 1: return NULL;                                        /* CB */
            case 2: return "M4 R3 O4";                                  /* OUT (n),A 11 */
            case 3: return "M4 R3 I4";                                  /* IN A,(n) 11 */
            case 4: return "M4 R3 R4 W3 W5";                            /* EX (SP),HL 19 */
            default: return "M4";                                       /* EX DE,HL, DI, EI */
            }
        case 4: return taken ? "M4 R3 R4 W3 W3" : "M4 R3 R3";           /* CALL cc,nn 17 / 10 */
        case 5:
            if (!q) return "M5 W3 W3";                                  /* PUSH rr 11 */
            if (p == 0) return "M4 R3 R4 W3 W3";                        /* CALL nn 17 */
            return NULL;                                                /* DD, ED, FD */
        case 6: return "M4 R3";                                         /* ALU A,n */
        default: return "M5 W3 W3";                                     /* RST p 11 */
        }
    }
}


/** @brief Sled M-cyklů instrukce CB (prefix CB, opkód op). */
static const char *spec_cb(uint8_t op)
{
    if ((op & 7) != 6) return "M4 M4";
    if ((op >> 6) == 1) return "M4 M4 R4";                              /* BIT b,(HL) 12 */
    return "M4 M4 R4 W3";                                               /* rot/RES/SET (HL) 15 */
}


/**
 * @brief Sled M-cyklů instrukce ED.
 *
 * @param op     Opkód za ED.
 * @param repeat Bloková instrukce se opakuje (BC nebo B po iteraci nenulové).
 */
static const char *spec_ed(uint8_t op, bool repeat)
{
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    if (x == 1) {
        switch (z) {
        case 0: return "M4 M4 I4";                                      /* IN r,(C) 12 */
        case 1: return "M4 M4 O4";                                      /* OUT (C),r 12 */
        case 2: return "M4 M4 X4 X3";                                   /* SBC/ADC HL,rr 15 */
        case 3: return (y & 1) ? "M4 M4 R3 R3 R3 R3" : "M4 M4 R3 R3 W3 W3";   /* LD rr,(nn) / (nn),rr 20 */
        case 4: return "M4 M4";                                         /* NEG */
        case 5: return "M4 M4 R3 R3";                                   /* RETN, RETI 14 */
        case 6: return "M4 M4";                                         /* IM */
        default:
            if (y <= 3) return "M4 M5";                                 /* LD I,A ... LD A,R 9 */
            if (y <= 5) return "M4 M4 R3 X4 W3";                        /* RRD, RLD 18 */
            return "M4 M4";                                             /* ED 77, ED 7F */
        }
    }
    if (x == 2 && y >= 4 && z <= 3) {
        switch (z) {
        case 0: return repeat ? "M4 M4 R3 W5 X5" : "M4 M4 R3 W5";       /* LDI/LDD 16, LDIR/LDDR 21 */
        case 1: return repeat ? "M4 M4 R3 X5 X5" : "M4 M4 R3 X5";       /* CPI/CPD 16, CPIR/CPDR 21 */
        case 2: return repeat ? "M4 M5 I4 W3 X5" : "M4 M5 I4 W3";       /* INI/IND 16, INIR/INDR 21 */
        default: return repeat ? "M4 M5 R3 O4 X5" : "M4 M5 R3 O4";      /* OUTI/OUTD 16, OTIR/OTDR 21 */
        }
    }
    return "M4 M4";                                                     /* nedefinované ED = NOP */
}


/**
 * @brief Sled M-cyklů instrukce s prefixem DD nebo FD (bez DD CB).
 *
 * Opkódy, které neužívají HL, H, L ani (HL), se chovají jako základní
 * instrukce o 4 T delší (prefix je samostatný M1 cyklus).
 *
 * @param op    Opkód za prefixem.
 * @param taken Podmínka splněna (pro instrukce bez HL).
 * @param buf   Pracovní buffer pro složený řetězec.
 */
static const char *spec_ddfd(uint8_t op, bool taken, char *buf, size_t bufsz)
{
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;

    /* Paměť (IX+d) */
    if (op == 0x34 || op == 0x35) return "M4 M4 R3 X5 R4 W3";            /* INC/DEC (IX+d) 23 */
    if (op == 0x36) return "M4 M4 R3 R5 W3";                            /* LD (IX+d),n 19 */
    if (x == 1 && op != 0x76 && z == 6) return "M4 M4 R3 X5 R3";        /* LD r,(IX+d) 19 */
    if (x == 1 && op != 0x76 && y == 6) return "M4 M4 R3 X5 W3";        /* LD (IX+d),r 19 */
    if (x == 2 && z == 6) return "M4 M4 R3 X5 R3";                      /* ALU A,(IX+d) 19 */

    /* IX jako registrový pár */
    switch (op) {
    case 0x21: return "M4 M4 R3 R3";                                    /* LD IX,nn 14 */
    case 0x22: return "M4 M4 R3 R3 W3 W3";                              /* LD (nn),IX 20 */
    case 0x2A: return "M4 M4 R3 R3 R3 R3";                              /* LD IX,(nn) 20 */
    case 0x23: case 0x2B: return "M4 M6";                               /* INC/DEC IX 10 */
    case 0x09: case 0x19: case 0x29: case 0x39: return "M4 M4 X4 X3";   /* ADD IX,rr 15 */
    case 0xE1: return "M4 M4 R3 R3";                                    /* POP IX 14 */
    case 0xE3: return "M4 M4 R3 R4 W3 W5";                              /* EX (SP),IX 23 */
    case 0xE5: return "M4 M5 W3 W3";                                    /* PUSH IX 15 */
    case 0xE9: return "M4 M4";                                          /* JP (IX) 8 */
    case 0xF9: return "M4 M6";                                          /* LD SP,IX 10 */
    default: break;
    }

    /* IXH, IXL jako 8bitové registry (nedokumentované) */
    {
        bool uses_hl8 = false;
        if (x == 0 && (z == 4 || z == 5 || z == 6) && (y == 4 || y == 5)) uses_hl8 = true;
        if (x == 1 && op != 0x76 && (y == 4 || y == 5 || z == 4 || z == 5)) uses_hl8 = true;
        if (x == 2 && (z == 4 || z == 5)) uses_hl8 = true;
        if (uses_hl8) return (x == 0 && z == 6) ? "M4 M4 R3" : "M4 M4";
    }

    /* Ostatní: základní instrukce s prefixem navíc */
    {
        const char *base = spec_main(op, taken);
        if (!base) return NULL;
        snprintf(buf, bufsz, "M4 %s", base);
        return buf;
    }
}


/** @brief Sled M-cyklů instrukce DD CB d op (FD CB d op). */
static const char *spec_ddcb(uint8_t op)
{
    if ((op >> 6) == 1) return "M4 M4 R3 R5 R4";                        /* BIT b,(IX+d) 20 */
    return "M4 M4 R3 R5 R4 W3";                                         /* ostatní 23 */
}


/* ===========================================================================
 *  Spuštění a porovnání
 * =========================================================================== */

/**
 * @brief Provede instrukci z CODE a porovná přístupy se sledem @p spec.
 *
 * @param code   Bajty instrukce (operandy nn = DATA, d = 0, n = 0, e = 0).
 * @param len    Délka.
 * @param f      Příznaky před instrukcí.
 * @param bc     BC před instrukcí.
 * @param spec   Očekávaný sled M-cyklů.
 * @param label  Popis pro chybové hlášení.
 */
static void run_check(const uint8_t *code, int len, uint8_t f, uint16_t bc,
                      const char *spec, const char *label)
{
    memset(g_mem, 0, sizeof(g_mem));
    memcpy(&g_mem[CODE], code, (size_t)len);
    g_mem[DATA] = 0x01;
    z80_reset(g_cpu);
    z80_set_reg(g_cpu, Z80_REG_PC, CODE);
    z80_set_reg(g_cpu, Z80_REG_SP, STACKTOP);
    z80_set_reg(g_cpu, Z80_REG_HL, DATA);
    z80_set_reg(g_cpu, Z80_REG_DE, DATA2);
    z80_set_reg(g_cpu, Z80_REG_BC, bc);
    z80_set_reg(g_cpu, Z80_REG_IX, DATA);
    z80_set_reg(g_cpu, Z80_REG_IY, DATA);
    z80_set_reg(g_cpu, Z80_REG_AF, (uint16_t)(0x0000 | f));
    g_cpu->iff1 = g_cpu->iff2 = 0;
    g_nacc = 0;

    int cycles = z80_step(g_cpu);

    /* Očekávané přístupy ze sledu M-cyklů */
    char ekind[MAX_ACC];
    int etst[MAX_ACC];
    int en = 0, t = 0;
    const char *s = spec;
    while (*s) {
        char k = s[0];
        int n = s[1] - '0';
        int base = (k == 'M' || k == 'I' || k == 'O') ? 4 : 3;
        if (k != 'X' && en < MAX_ACC) {
            ekind[en] = k;
            etst[en] = t + base;
            en++;
        }
        t += n;
        s += 2;
        while (*s == ' ') s++;
    }

    bool ok = (cycles == t) && (g_nacc == en);
    for (int i = 0; ok && i < en; i++) {
        if (g_kind[i] != ekind[i] || g_tst[i] != etst[i]) ok = false;
    }
    if (!ok) {
        char got[128] = "", want[128] = "";
        for (int i = 0; i < g_nacc && i < MAX_ACC; i++) {
            char tmp[8];
            snprintf(tmp, sizeof(tmp), "%c%d ", g_kind[i], g_tst[i]);
            strncat(got, tmp, sizeof(got) - strlen(got) - 1);
        }
        for (int i = 0; i < en; i++) {
            char tmp[8];
            snprintf(tmp, sizeof(tmp), "%c%d ", ekind[i], etst[i]);
            strncat(want, tmp, sizeof(want) - strlen(want) - 1);
        }
        if (g_fail < 60) {
            printf("  %-16s %-22s T %2d/%2d  got %s| want %s\n", label, spec, cycles, t, got, want);
        }
        g_fail++;
    }
}


/** @brief Základní sada: každý opkód, u podmíněných obě větve. */
void test_main_opcodes(void)
{
    for (int op = 0; op < 256; op++) {
        char label[32];
        uint8_t code[4] = { (uint8_t)op, 0x00, (DATA & 0xFF), (DATA >> 8) };
        int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
        bool cond = (x == 0 && z == 0 && y >= 4) || (x == 3 && (z == 0 || z == 2 || z == 4));
        if (op == 0x10) {
            /* DJNZ: B = 2 skočí, B = 1 ne */
            snprintf(label, sizeof(label), "%02X b=2", op);
            run_check(code, 2, 0, 0x0200, spec_main((uint8_t)op, true), label);
            snprintf(label, sizeof(label), "%02X b=1", op);
            run_check(code, 2, 0, 0x0100, spec_main((uint8_t)op, false), label);
            continue;
        }
        /* JP cc a CALL cc mají operand nn, ostatní d/n/e = 0; nn = DATA */
        if (x == 3 && (z == 2 || z == 4 || (z == 3 && y == 0) || (z == 5 && y == 1))) {
            code[1] = DATA & 0xFF;
            code[2] = DATA >> 8;
        }
        if (x == 0 && z == 2 && y >= 4) {
            code[1] = DATA & 0xFF;
            code[2] = DATA >> 8;
        }
        int ccval = (x == 0) ? (y - 4) : y;
        for (int fv = 0; fv < (cond ? 2 : 1); fv++) {
            uint8_t f = fv ? 0xFF : 0x00;
            bool taken = cond ? cond_true(ccval, f) : true;
            const char *sp = spec_main((uint8_t)op, taken);
            if (!sp) break;
            snprintf(label, sizeof(label), "%02X f=%02X", op, f);
            run_check(code, 4, f, 0x0101, sp, label);
        }
    }
    if (g_fail) TEST_FAIL_MESSAGE("main opcodes: access T-states differ from UM0080 (see output)");
}


/** @brief CB: všech 256 opkódů. */
void test_cb_opcodes(void)
{
    for (int op = 0; op < 256; op++) {
        char label[32];
        uint8_t code[2] = { 0xCB, (uint8_t)op };
        snprintf(label, sizeof(label), "CB %02X", op);
        run_check(code, 2, 0, 0x0101, spec_cb((uint8_t)op), label);
    }
    if (g_fail) TEST_FAIL_MESSAGE("CB opcodes: access T-states differ from UM0080 (see output)");
}


/** @brief ED: všech 256 opkódů, blokové instrukce s opakováním i bez. */
void test_ed_opcodes(void)
{
    for (int op = 0; op < 256; op++) {
        char label[32];
        uint8_t code[4] = { 0xED, (uint8_t)op, DATA & 0xFF, DATA >> 8 };
        int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
        bool block = (x == 2 && y >= 4 && z <= 3);
        if (!block) {
            snprintf(label, sizeof(label), "ED %02X", op);
            run_check(code, 4, 0, 0x0101, spec_ed((uint8_t)op, false), label);
            continue;
        }
        /* Konec: BC = 1 (B = 1 u I/O). Opakování (jen LDIR, LDDR, CPIR, CPDR,
         * INIR, INDR, OTIR, OTDR, tedy y >= 6): BC = 0202h (B = 2); u CPIR se
         * A = 0 a (HL) = 1 neshodují. LDI ... OUTD se neopakují nikdy. */
        snprintf(label, sizeof(label), "ED %02X last", op);
        run_check(code, 2, 0, (z >= 2) ? 0x0101 : 0x0001, spec_ed((uint8_t)op, false), label);
        snprintf(label, sizeof(label), "ED %02X bc2", op);
        run_check(code, 2, 0, 0x0202, spec_ed((uint8_t)op, y >= 6), label);
    }
    if (g_fail) TEST_FAIL_MESSAGE("ED opcodes: access T-states differ from UM0080 (see output)");
}


/** @brief DD a FD: všechny opkódy kromě CB a dalších prefixů. */
void test_ddfd_opcodes(void)
{
    static const uint8_t prefixes[2] = { 0xDD, 0xFD };
    for (int pi = 0; pi < 2; pi++) {
        for (int op = 0; op < 256; op++) {
            if (op == 0xCB || op == 0xDD || op == 0xED || op == 0xFD || op == 0x76) continue;
            char label[32], buf[64];
            uint8_t code[5] = { prefixes[pi], (uint8_t)op, 0x00, 0x00, 0x00 };
            int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
            /* operand nn = DATA u instrukcí s nn */
            bool nn = (op == 0x21 || op == 0x22 || op == 0x2A || op == 0x01 || op == 0x11
                       || op == 0x31 || op == 0x32 || op == 0x3A
                       || (x == 3 && (z == 2 || z == 4 || (z == 3 && y == 0) || (z == 5 && y == 1))));
            if (nn) {
                code[2] = DATA & 0xFF;
                code[3] = DATA >> 8;
            }
            bool cond = (x == 0 && z == 0 && y >= 4) || (x == 3 && (z == 0 || z == 2 || z == 4));
            if (op == 0x10) {
                snprintf(label, sizeof(label), "%02X %02X b=2", prefixes[pi], op);
                run_check(code, 3, 0, 0x0200, spec_ddfd((uint8_t)op, true, buf, sizeof(buf)), label);
                snprintf(label, sizeof(label), "%02X %02X b=1", prefixes[pi], op);
                run_check(code, 3, 0, 0x0100, spec_ddfd((uint8_t)op, false, buf, sizeof(buf)), label);
                continue;
            }
            int ccval = (x == 0) ? (y - 4) : y;
            for (int fv = 0; fv < (cond ? 2 : 1); fv++) {
                uint8_t f = fv ? 0xFF : 0x00;
                bool taken = cond ? cond_true(ccval, f) : true;
                const char *sp = spec_ddfd((uint8_t)op, taken, buf, sizeof(buf));
                if (!sp) break;
                snprintf(label, sizeof(label), "%02X %02X f=%02X", prefixes[pi], op, f);
                run_check(code, 5, f, 0x0101, sp, label);
            }
        }
    }
    if (g_fail) TEST_FAIL_MESSAGE("DD/FD opcodes: access T-states differ from UM0080 (see output)");
}


/** @brief DD CB d op a FD CB d op: všech 256 opkódů. */
void test_ddcb_opcodes(void)
{
    static const uint8_t prefixes[2] = { 0xDD, 0xFD };
    for (int pi = 0; pi < 2; pi++) {
        for (int op = 0; op < 256; op++) {
            char label[32];
            uint8_t code[4] = { prefixes[pi], 0xCB, 0x00, (uint8_t)op };
            snprintf(label, sizeof(label), "%02X CB %02X", prefixes[pi], op);
            run_check(code, 4, 0, 0x0101, spec_ddcb((uint8_t)op), label);
        }
    }
    if (g_fail) TEST_FAIL_MESSAGE("DD/FD CB opcodes: access T-states differ from UM0080 (see output)");
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_main_opcodes);
    RUN_TEST(test_cb_opcodes);
    RUN_TEST(test_ed_opcodes);
    RUN_TEST(test_ddfd_opcodes);
    RUN_TEST(test_ddcb_opcodes);
    return UNITY_END();
}
