/**
 * @file test_tt_probe.c
 * @brief Hledače zpětných příkazů (tt_probe.h) nad syntetickým proudem hranic.
 *
 * Každý scénář je posloupnost hranic (PC, SP, slovo na SP, čítač přijetí,
 * opkód), rozdělená do úseků tak, jak je řízení operace předává hledači:
 * nejdřív úsek končící výchozím bodem, pak starší úseky. Ověřuje kandidáta,
 * příznaky a výsledek po každém úseku, včetně případů, kdy rámec padne,
 * a přenosu nejvyššího SP mezi úseky.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <string.h>

#include "debugger/timetravel/tt_probe.h"

/** @brief Nejvyšší počet hranic jednoho scénáře. */
#define MAXB 64

/** @brief Posloupnost hranic scénáře; čísla kroků jsou indexy. */
static st_TT_BOUNDARY s_b[MAXB];
static int s_n = 0;

/** @brief Přidá hranici (krok = index). */
static void B(uint16_t pc, uint16_t sp, uint16_t word, uint32_t acks, uint8_t op0, uint8_t op1, uint8_t op2)
{
    st_TT_BOUNDARY *b = &s_b[s_n];
    memset(b, 0, sizeof(*b));
    b->step = (uint64_t)s_n;
    b->ticks = (uint64_t)s_n * 10u;
    b->pc = pc;
    b->sp = sp;
    b->word_at_sp = word;
    b->acks = acks;
    b->op[0] = op0;
    b->op[1] = op1;
    b->op[2] = op2;
    s_n++;
}

/**
 * @brief Pustí hledač po úsecích: hranice < s_n - 1 rozdělené v bodech @p cuts (sestupně),
 *        poslední hranice scénáře je výchozí bod.
 * @param p      Hledač (init podle druhu).
 * @param cuts   Začátky úseků od nejnovějšího (0 = úsek od začátku); končí -1.
 * @param[out] results Výsledky po úsecích.
 * @return Počet zpracovaných úseků (do FOUND, NONE nebo konce).
 */
static int run_segments(st_TT_PROBE *p, const int *cuts, en_TT_PROBE_RESULT *results)
{
    int end = s_n - 1;
    st_TT_BOUNDARY end_b = s_b[end];
    int k = 0;
    for (; cuts[k] >= 0; k++)
    {
        tt_probe_segment_begin(p);
        for (int i = cuts[k]; i < end; i++) tt_probe_feed(p, &s_b[i]);
        results[k] = tt_probe_segment_end(p, &end_b);
        if (results[k] != TT_PROBE_CONTINUE) return k + 1;
        TEST_ASSERT_TRUE(tt_probe_segment_first(p, &end_b));
        end = cuts[k];
    };
    return k;
}

static void reset(void)
{
    s_n = 0;
}

void setUp(void) {}
void tearDown(void) {}


/** Run to Cursor: poslední průchod adresou, i ve starším úseku. */
void test_addr_last_pass(void)
{
    reset();
    B(0x100, 0x200, 0, 0, 0, 0, 0);   /* 0 */
    B(0x200, 0x200, 0, 0, 0, 0, 0);   /* 1 */
    B(0x100, 0x200, 0, 0, 0, 0, 0);   /* 2 */
    B(0x300, 0x200, 0, 0, 0, 0, 0);   /* 3 */
    B(0x400, 0x200, 0, 0, 0, 0, 0);   /* 4 = now */
    st_TT_PROBE p;
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_ADDR, &s_b[s_n - 1], 0x100, NULL));
    en_TT_PROBE_RESULT r[4];
    const int cuts[] = { 3, 0, -1 };
    TEST_ASSERT_EQUAL_INT(2, run_segments(&p, cuts, r));
    TEST_ASSERT_EQUAL_INT(TT_PROBE_CONTINUE, r[0]);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[1]);
    TEST_ASSERT_EQUAL_UINT64(2, tt_probe_candidate(&p));
    tt_probe_free(&p);
}


/** Step Over z hranice, která není za návratem: kandidát je prev. */
void test_over_plain(void)
{
    reset();
    B(0x100, 0x200, 0, 0, 0x00, 0, 0); /* NOP */
    B(0x101, 0x200, 0, 0, 0x00, 0, 0); /* now */
    st_TT_PROBE p;
    uint8_t mem[2] = { 0x00, 0x00 };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OVER, &s_b[1], 0, mem));
    en_TT_PROBE_RESULT r[2];
    const int cuts[] = { 0, -1 };
    run_segments(&p, cuts, r);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[0]);
    TEST_ASSERT_EQUAL_UINT64(0, tt_probe_candidate(&p));
    TEST_ASSERT_TRUE(tt_probe_flags(&p) & TT_PROBE_F_PLAIN);
    tt_probe_free(&p);
}


/** Step Over za návratem z CALL: kandidát je hranice CALL, i ve starším úseku. */
void test_over_call_older_segment(void)
{
    reset();
    B(0x0FF, 0x200, 0, 0, 0x00, 0, 0);         /* 0 NOP */
    B(0x100, 0x200, 0, 0, 0xCD, 0x00, 0x30);   /* 1 CALL 3000h */
    B(0x3000, 0x1FE, 0x103, 0, 0x00, 0, 0);    /* 2 */
    B(0x3001, 0x1FE, 0x103, 0, 0xC5, 0, 0);    /* 3 PUSH BC */
    B(0x3002, 0x1FC, 0x1234, 0, 0xC1, 0, 0);   /* 4 POP BC */
    B(0x3003, 0x1FE, 0x103, 0, 0xC9, 0, 0);    /* 5 RET */
    B(0x103, 0x200, 0, 0, 0x00, 0, 0);         /* 6 now */
    st_TT_PROBE p;
    uint8_t mem[2] = { 0x00, 0x30 };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OVER, &s_b[s_n - 1], 0, mem));
    en_TT_PROBE_RESULT r[3];
    const int cuts[] = { 3, 0, -1 };
    TEST_ASSERT_EQUAL_INT(2, run_segments(&p, cuts, r));
    TEST_ASSERT_EQUAL_INT(TT_PROBE_CONTINUE, r[0]);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[1]);
    TEST_ASSERT_EQUAL_UINT64(1, tt_probe_candidate(&p));
    TEST_ASSERT_TRUE(tt_probe_flags(&p) & TT_PROBE_F_OVER_CALL);
    tt_probe_free(&p);
}


/** Rekurze: návrat z hloubky 3 do hloubky 2 najde volání v hloubce 2, ne v hloubce 1. */
void test_over_recursion(void)
{
    reset();
    B(0x100, 0x200, 0, 0, 0xCD, 0x00, 0x30);   /* 0 CALL f (hloubka 1) */
    B(0x3000, 0x1FE, 0x103, 0, 0xCD, 0x00, 0x30); /* 1 f: CALL f na 3000h (hloubka 2) */
    B(0x3000, 0x1FC, 0x3003, 0, 0xC9, 0, 0);   /* 2 f (hloubka 3): RET */
    B(0x3003, 0x1FE, 0x103, 0, 0x00, 0, 0);    /* 3 now v hloubce 2 */
    st_TT_PROBE p;
    uint8_t mem[2] = { 0x00, 0x30 };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OVER, &s_b[s_n - 1], 0, mem));
    en_TT_PROBE_RESULT r[2];
    const int cuts[] = { 0, -1 };
    run_segments(&p, cuts, r);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[0]);
    TEST_ASSERT_EQUAL_UINT64(1, tt_probe_candidate(&p));
    tt_probe_free(&p);
}


/** Step Over za RETI: přeskočí obsluhu i přerušenou instrukci (příznak skipped_interrupt). */
void test_over_interrupt(void)
{
    reset();
    B(0x100, 0x200, 0, 0, 0x00, 0, 0);         /* 0 NOP, po ní přijetí přerušení */
    B(0x3434, 0x1FE, 0x101, 1, 0x14, 0, 0);    /* 1 INC D v obsluze */
    B(0x3435, 0x1FE, 0x101, 1, 0xED, 0x4D, 0); /* 2 RETI */
    B(0x101, 0x200, 0, 1, 0x00, 0, 0);         /* 3 now */
    st_TT_PROBE p;
    uint8_t mem[2] = { 0x00, 0x00 };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OVER, &s_b[s_n - 1], 0, mem));
    en_TT_PROBE_RESULT r[2];
    const int cuts[] = { 0, -1 };
    run_segments(&p, cuts, r);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[0]);
    TEST_ASSERT_EQUAL_UINT64(0, tt_probe_candidate(&p));
    TEST_ASSERT_TRUE(tt_probe_flags(&p) & TT_PROBE_F_SKIPPED_INT);
    tt_probe_free(&p);
}


/** Rámec opuštěný jinudy (POP návratové adresy + JP): kandidát padne, over spadne na prev. */
void test_over_frame_left(void)
{
    reset();
    B(0x100, 0x200, 0, 0, 0xCD, 0x00, 0x30);   /* 0 CALL */
    B(0x3000, 0x1FE, 0x103, 0, 0xE1, 0, 0);    /* 1 POP HL: SP nad slot */
    B(0x3001, 0x200, 0, 0, 0xC5, 0, 0);        /* 2 PUSH BC (jiná hodnota na slotu) */
    B(0x3002, 0x1FE, 0x103, 0, 0xC9, 0, 0);    /* 3 RET (slovo shodou 103h) */
    B(0x103, 0x200, 0, 0, 0x00, 0, 0);         /* 4 now */
    st_TT_PROBE p;
    uint8_t mem[2] = { 0x00, 0x30 };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OVER, &s_b[s_n - 1], 0, mem));
    en_TT_PROBE_RESULT r[2];
    const int cuts[] = { 0, -1 };
    run_segments(&p, cuts, r);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[0]);
    TEST_ASSERT_EQUAL_UINT64(3, tt_probe_candidate(&p));
    TEST_ASSERT_TRUE(tt_probe_flags(&p) & TT_PROBE_F_PLAIN);
    tt_probe_free(&p);
}


/** DJNZ smyčka přes dva úseky: nejstarší DJNZ souvislé řady. */
void test_over_djnz_series(void)
{
    reset();
    B(0x0FE, 0x200, 0, 0, 0x06, 0x02, 0);      /* 0 LD B,2 (mimo smyčku) */
    B(0x100, 0x200, 0, 0, 0x00, 0, 0);         /* 1 NOP (smyčka) */
    B(0x101, 0x200, 0, 0, 0x10, 0xFD, 0);      /* 2 DJNZ 100h */
    B(0x100, 0x200, 0, 0, 0x00, 0, 0);         /* 3 NOP */
    B(0x101, 0x200, 0, 0, 0x10, 0xFD, 0);      /* 4 DJNZ (propadne) */
    B(0x103, 0x200, 0, 0, 0x00, 0, 0);         /* 5 now */
    st_TT_PROBE p;
    uint8_t mem[2] = { 0x10, 0xFD };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OVER, &s_b[s_n - 1], 0, mem));
    en_TT_PROBE_RESULT r[3];
    const int cuts[] = { 3, 0, -1 };
    TEST_ASSERT_EQUAL_INT(2, run_segments(&p, cuts, r));
    TEST_ASSERT_EQUAL_INT(TT_PROBE_CONTINUE, r[0]);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[1]);
    TEST_ASSERT_EQUAL_UINT64(2, tt_probe_candidate(&p));
    TEST_ASSERT_TRUE(tt_probe_flags(&p) & TT_PROBE_F_SERIES);
    tt_probe_free(&p);
}


/** LDIR s přerušením uprostřed: první iterace řady. */
void test_over_ldir_series(void)
{
    reset();
    B(0x0FD, 0x200, 0, 0, 0x01, 0x03, 0x00);   /* 0 LD BC,3 */
    B(0x100, 0x200, 0, 0, 0xED, 0xB0, 0);      /* 1 LDIR, po ní přerušení */
    B(0x3434, 0x1FE, 0x100, 1, 0xED, 0x4D, 0); /* 2 RETI */
    B(0x100, 0x200, 0, 1, 0xED, 0xB0, 0);      /* 3 LDIR */
    B(0x100, 0x200, 0, 1, 0xED, 0xB0, 0);      /* 4 LDIR (poslední) */
    B(0x102, 0x200, 0, 1, 0x00, 0, 0);         /* 5 now */
    st_TT_PROBE p;
    uint8_t mem[2] = { 0xED, 0xB0 };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OVER, &s_b[s_n - 1], 0, mem));
    en_TT_PROBE_RESULT r[2];
    const int cuts[] = { 0, -1 };
    run_segments(&p, cuts, r);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[0]);
    TEST_ASSERT_EQUAL_UINT64(1, tt_probe_candidate(&p));
    tt_probe_free(&p);
}


/** Step Out třikrát po sobě z hloubky 3 (každý z nové polohy). */
void test_out_nested(void)
{
    reset();
    B(0x100, 0x200, 0, 0, 0xCD, 0x00, 0x20);   /* 0 CALL a */
    B(0x2000, 0x1FE, 0x103, 0, 0xC5, 0, 0);    /* 1 PUSH BC */
    B(0x2001, 0x1FC, 0x1111, 0, 0xCD, 0x00, 0x30); /* 2 CALL b */
    B(0x3000, 0x1FA, 0x2004, 0, 0xCD, 0x00, 0x40); /* 3 CALL c */
    B(0x4000, 0x1F8, 0x3003, 0, 0x00, 0, 0);   /* 4 now (v c) */
    st_TT_PROBE p;
    en_TT_PROBE_RESULT r[2];
    const int cuts[] = { 0, -1 };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OUT, &s_b[4], 0, NULL));
    run_segments(&p, cuts, r);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[0]);
    TEST_ASSERT_EQUAL_UINT64(3, tt_probe_candidate(&p));
    tt_probe_free(&p);
    /* z hranice 3 (v b, SP 1FAh): volání b na hranici 2 */
    s_n = 4;
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OUT, &s_b[3], 0, NULL));
    run_segments(&p, cuts, r);
    TEST_ASSERT_EQUAL_UINT64(2, tt_probe_candidate(&p));
    tt_probe_free(&p);
    /* z hranice 2 (v a po PUSH, SP 1FCh): PUSH volání není, kandidát CALL a na 0 */
    s_n = 3;
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OUT, &s_b[2], 0, NULL));
    run_segments(&p, cuts, r);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[0]);
    TEST_ASSERT_EQUAL_UINT64(0, tt_probe_candidate(&p));
    tt_probe_free(&p);
}


/** Step Out z obsluhy přerušení: přerušená instrukce, příznak skipped_interrupt. */
void test_out_interrupt(void)
{
    reset();
    B(0x100, 0x200, 0, 0, 0x00, 0, 0);         /* 0 NOP + přijetí */
    B(0x3434, 0x1FE, 0x101, 1, 0x14, 0, 0);    /* 1 INC D */
    B(0x3435, 0x1FE, 0x101, 1, 0x00, 0, 0);    /* 2 now */
    st_TT_PROBE p;
    en_TT_PROBE_RESULT r[2];
    const int cuts[] = { 0, -1 };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OUT, &s_b[2], 0, NULL));
    run_segments(&p, cuts, r);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[0]);
    TEST_ASSERT_EQUAL_UINT64(0, tt_probe_candidate(&p));
    TEST_ASSERT_TRUE(tt_probe_flags(&p) & TT_PROBE_F_SKIPPED_INT);
    tt_probe_free(&p);
}


/** Step Out přes úseky: volání ve starším úseku; nejvyšší SP novějšího úseku zneplatní dřívější rámec. */
void test_out_carry_maxsp(void)
{
    reset();
    B(0x100, 0x200, 0, 0, 0xCD, 0x00, 0x30);   /* 0 CALL x (slot 1FEh) */
    B(0x3000, 0x1FE, 0x103, 0, 0xC9, 0, 0);    /* 1 RET */
    B(0x103, 0x200, 0, 0, 0xCD, 0x00, 0x40);   /* 2 CALL y (slot 1FEh) */
    B(0x4000, 0x1FE, 0x106, 0, 0x00, 0, 0);    /* 3 */
    B(0x4001, 0x1FE, 0x106, 0, 0x00, 0, 0);    /* 4 now */
    st_TT_PROBE p;
    en_TT_PROBE_RESULT r[3];
    const int cuts[] = { 3, 0, -1 };
    TEST_ASSERT_TRUE(tt_probe_init(&p, TT_PROBE_OUT, &s_b[4], 0, NULL));
    TEST_ASSERT_EQUAL_INT(2, run_segments(&p, cuts, r));
    TEST_ASSERT_EQUAL_INT(TT_PROBE_CONTINUE, r[0]);
    TEST_ASSERT_EQUAL_INT(TT_PROBE_FOUND, r[1]);
    TEST_ASSERT_EQUAL_UINT64(2, tt_probe_candidate(&p));
    tt_probe_free(&p);
}


/** Rozpoznání návratů: RET, RET cc, RETI, RETN; CALL ne. */
void test_is_ret(void)
{
    const uint8_t ret[2] = { 0xC9, 0 }, retz[2] = { 0xC8, 0 }, reti[2] = { 0xED, 0x4D }, retn[2] = { 0xED, 0x45 };
    const uint8_t call[2] = { 0xCD, 0 }, ldir[2] = { 0xED, 0xB0 };
    TEST_ASSERT_TRUE(tt_probe_is_ret(ret));
    TEST_ASSERT_TRUE(tt_probe_is_ret(retz));
    TEST_ASSERT_TRUE(tt_probe_is_ret(reti));
    TEST_ASSERT_TRUE(tt_probe_is_ret(retn));
    TEST_ASSERT_FALSE(tt_probe_is_ret(call));
    TEST_ASSERT_FALSE(tt_probe_is_ret(ldir));
}


int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_addr_last_pass);
    RUN_TEST(test_over_plain);
    RUN_TEST(test_over_call_older_segment);
    RUN_TEST(test_over_recursion);
    RUN_TEST(test_over_interrupt);
    RUN_TEST(test_over_frame_left);
    RUN_TEST(test_over_djnz_series);
    RUN_TEST(test_over_ldir_series);
    RUN_TEST(test_out_nested);
    RUN_TEST(test_out_interrupt);
    RUN_TEST(test_out_carry_maxsp);
    RUN_TEST(test_is_ret);
    int result = UNITY_END();

    mztest_teardown();
    return result;
}
