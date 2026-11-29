/**
 * @file test_dbg_focus_sync.c
 * @brief Rozhodování o adrese focusu hlavního disassembleru na začátku snímku (dbg_focus_sync.h), STANDALONE.
 *
 * Hlídá, že skok z jiného okna do disassembleru, který se v okamžiku skoku
 * nekreslil (první otevření, zavřené okno), nepřepíše srovnání focusu se
 * stavem CPU adresou PC, a že srovnání bez žádosti o skok platí beze změny.
 *
 * Licence: GPLv3
 */

#include "unity.h"

#include <string.h>

#include "ui-imgui/debugger/dbg_focus_sync.h"


void setUp(void) { }
void tearDown(void) { }


/**
 * @brief Provede kroky snímku nad adresou focusu stejně jako okno debuggeru.
 * @param out   Kroky z dbg_focus_sync_frame().
 * @param pc    Aktuální PC.
 * @param focus Adresa focusu před snímkem.
 * @return Adresa focusu po snímku.
 */
static uint16_t apply(st_DBG_FOCUS_SYNC_OUT out, uint16_t pc, uint16_t focus)
{
    if (out.sync_from_cpu) focus = pc;
    if (out.apply_request) focus = out.request_addr;
    return focus;
}

/**
 * @brief Sestaví vstupy snímku.
 * @param first_open  První otevření okna.
 * @param paused      Emulace stojí.
 * @param reset_count Čítač resetů.
 * @param pc          PC.
 * @param pc_visible  PC je mezi vykreslenými řádky.
 * @return Vstupy.
 */
static st_DBG_FOCUS_SYNC_IN frame_in(bool first_open, bool paused, unsigned reset_count, uint16_t pc, bool pc_visible)
{
    st_DBG_FOCUS_SYNC_IN in;
    in.first_open = first_open;
    in.is_paused = paused;
    in.reset_count = reset_count;
    in.pc = pc;
    in.pc_visible = pc_visible;
    return in;
}

/** @brief Skok do disassembleru, který se otevírá poprvé (emulace stojí): zůstane adresa skoku, ne PC. */
static void test_jump_survives_first_open(void)
{
    st_DBG_FOCUS_SYNC s;
    memset(&s, 0, sizeof(s));
    /* skok nastaví focus hned a podá žádost */
    uint16_t focus = 0x0A16;
    dbg_focus_sync_request(&s, 0x0A16);

    /* první snímek okna: inicializace stavu, PC = E8B4 není mezi řádky (nic se ještě nekreslilo) */
    st_DBG_FOCUS_SYNC_IN in = frame_in(true, true, 1, 0xE8B4, false);
    const st_DBG_FOCUS_SYNC_OUT out = dbg_focus_sync_frame(&s, &in);
    focus = apply(out, in.pc, focus);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0A16, focus, "the jump address must win over the PC on the first frame of the window");
    TEST_ASSERT_TRUE(out.refresh);

    /* další snímky beze změny: focus se nehýbe */
    in = frame_in(false, true, 1, 0xE8B4, false);
    const st_DBG_FOCUS_SYNC_OUT out2 = dbg_focus_sync_frame(&s, &in);
    focus = apply(out2, in.pc, focus);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0A16, focus, "the request must be applied once and nothing may move the focus afterwards");
    TEST_ASSERT_FALSE(out2.apply_request);
    TEST_ASSERT_FALSE(out2.sync_from_cpu);
}

/** @brief Skok do zavřeného okna, které už dřív běželo: mezitím se změnilo PC, emulace se zastavila a proběhl reset. */
static void test_jump_survives_reopen(void)
{
    st_DBG_FOCUS_SYNC s;
    memset(&s, 0, sizeof(s));
    st_DBG_FOCUS_SYNC_IN in = frame_in(true, false, 1, 0x1000, false);
    (void) dbg_focus_sync_frame(&s, &in);

    /* okno zavřené; emulace mezitím zastavila jinde a stroj prošel resetem */
    uint16_t focus = 0x0EEE;
    dbg_focus_sync_request(&s, 0x0EEE);
    in = frame_in(false, true, 2, 0xE6C4, false);
    const st_DBG_FOCUS_SYNC_OUT out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_TRUE_MESSAGE(out.sync_from_cpu, "the pause, the reset and the PC change still ask for the sync");
    focus = apply(out, in.pc, focus);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0EEE, focus, "the jump address must win over the sync on reopening");
}

/** @brief Novější žádost nahradí starší nevyřízenou. */
static void test_newer_request_replaces_older(void)
{
    st_DBG_FOCUS_SYNC s;
    memset(&s, 0, sizeof(s));
    dbg_focus_sync_request(&s, 0x1111);
    dbg_focus_sync_request(&s, 0x2222);
    const st_DBG_FOCUS_SYNC_IN in = frame_in(true, true, 0, 0x3000, false);
    const st_DBG_FOCUS_SYNC_OUT out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_TRUE(out.apply_request);
    TEST_ASSERT_EQUAL_HEX16(0x2222, out.request_addr);
    TEST_ASSERT_FALSE(s.request_pending);
}

/** @brief Bez žádosti platí srovnání se stavem CPU jako dřív. */
static void test_sync_rules_without_request(void)
{
    st_DBG_FOCUS_SYNC s;
    memset(&s, 0, sizeof(s));

    /* první otevření za běhu: focus na PC, bez vynuceného obnovení */
    st_DBG_FOCUS_SYNC_IN in = frame_in(true, false, 0, 0x1000, false);
    st_DBG_FOCUS_SYNC_OUT out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_TRUE(out.sync_from_cpu);
    TEST_ASSERT_FALSE(out.refresh);
    TEST_ASSERT_FALSE(out.apply_request);

    /* běh: nic */
    in = frame_in(false, false, 0, 0x1234, false);
    out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_FALSE(out.sync_from_cpu);
    TEST_ASSERT_FALSE(out.refresh);

    /* přechod do pauzy: focus na PC a obnovení */
    in = frame_in(false, true, 0, 0x2000, true);
    out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_TRUE(out.sync_from_cpu);
    TEST_ASSERT_TRUE(out.refresh);

    /* krok v pauze na viditelnou adresu: jen obnovení */
    in = frame_in(false, true, 0, 0x2003, true);
    out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_FALSE(out.sync_from_cpu);
    TEST_ASSERT_TRUE(out.refresh);

    /* krok v pauze mimo vykreslené řádky: focus na PC */
    in = frame_in(false, true, 0, 0xE800, false);
    out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_TRUE(out.sync_from_cpu);
    TEST_ASSERT_TRUE(out.refresh);

    /* pauza beze změny: nic */
    out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_FALSE(out.sync_from_cpu);
    TEST_ASSERT_FALSE(out.refresh);

    /* reset v pauze se stejným PC: focus na PC a obnovení */
    in = frame_in(false, true, 1, 0xE800, true);
    out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_TRUE(out.sync_from_cpu);
    TEST_ASSERT_TRUE(out.refresh);

    /* první otevření v pauze nesmí být bráno jako přechod z běhu do pauzy */
    memset(&s, 0, sizeof(s));
    in = frame_in(true, true, 0, 0x0000, false);
    out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_TRUE(out.sync_from_cpu);
    TEST_ASSERT_FALSE(out.refresh);
}


/** @brief Stav založený dbg_focus_sync_start() v pauze po resetu nehlásí v prvním snímku změnu; další krok ano. */
static void test_start_reports_no_change(void)
{
    st_DBG_FOCUS_SYNC s;
    memset(&s, 0xA5, sizeof(s));
    dbg_focus_sync_start(&s, true, 7, 0x1234);
    TEST_ASSERT_FALSE(s.request_pending);
    st_DBG_FOCUS_SYNC_IN in = frame_in(false, true, 7, 0x1234, false);
    st_DBG_FOCUS_SYNC_OUT out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_FALSE_MESSAGE(out.sync_from_cpu, "a window started in pause after a reset does not jump to the PC");
    TEST_ASSERT_FALSE(out.refresh);
    TEST_ASSERT_FALSE(out.apply_request);

    /* krok v pauze mimo vykreslené řádky: focus na PC */
    in = frame_in(false, true, 7, 0x4000, false);
    out = dbg_focus_sync_frame(&s, &in);
    TEST_ASSERT_TRUE(out.sync_from_cpu);
    TEST_ASSERT_TRUE(out.refresh);
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_jump_survives_first_open);
    RUN_TEST(test_jump_survives_reopen);
    RUN_TEST(test_newer_request_replaces_older);
    RUN_TEST(test_sync_rules_without_request);
    RUN_TEST(test_start_reports_no_change);
    return UNITY_END();
}
