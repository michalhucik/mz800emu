/**
 * @file test_mzarch_request.c
 * @brief Zásahy GUI do přepínačů stroje přes emu vlákno (mzarch_request.h).
 *
 * Menu Rear DIP Switch (SW1) a HW Compatibility Experiments (Allow PSG1)
 * dřív měnila stav přímo z UI vlákna. Test ověřuje, že zásahy
 * mzarch_request_* stav změní až v device_request_poll() (emu vlákno), že
 * se při aktivním replay neprovedou a že neplatná poloha SW1 se nezařadí.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>

#include "device_request.h"
#include "replay.h"
#include "mzarch/mzarch.h"
#include "mzarch/mzarch_request.h"
#include "mzarch/mz800/mz800_main.h"
#include "hw-generic/psg/psg.h"
#include "hw-generic/memory/memory.h"
#include "mztest_tmpdir.h"

/** @brief Uložená poloha SW1 (obnova v tearDown). */
static en_MZ800_MODE_SW s_saved_sw;
/** @brief Uložené povolení PSG1. */
static unsigned s_saved_psg1;


/** @brief Vyzvedne jeden výsledek (selže bez výsledku). */
static st_DEVICE_REQ_RESULT take_one(void)
{
    st_DEVICE_REQ_RESULT res;
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    return res;
}


void setUp(void)
{
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    s_saved_sw = g_mzarch_main.mode_sw;
    s_saved_psg1 = (unsigned)g_mzarch_main.mz800_hwcompat_allow_psg1;
}

void tearDown(void)
{
    mzarch_mode_sw_set(s_saved_sw);
    mz800_mz800_hwcompat_allow_psg1(s_saved_psg1);
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
}


/**
 * @brief SW1 a PSG1 se změní až v poll.
 */
void test_mode_sw_and_psg1_in_poll(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, mzarch_request_mode_sw_set(5));

    mzarch_mode_sw_set(MZ800_MODE_SW_MZ700);
    mz800_mz800_hwcompat_allow_psg1(0);
    mzarch_request_mode_sw_set(MZ800_MODE_SW_MZ800);
    mzarch_request_allow_psg1(true);
    TEST_ASSERT_FALSE(MZARCH_TEST_MODE_SW_MZ800);
    TEST_ASSERT_FALSE(MZ800_TEST_MZ800_HWCOMPAT_ALLOW_PSG1);

    device_request_poll();
    TEST_ASSERT_TRUE(MZARCH_TEST_MODE_SW_MZ800);
    TEST_ASSERT_TRUE(MZ800_TEST_MZ800_HWCOMPAT_ALLOW_PSG1);
    TEST_ASSERT_TRUE(g_psg_module.stereo);
    TEST_ASSERT_EQUAL_STRING("mode_sw_set", take_one().name);
    TEST_ASSERT_EQUAL_STRING("allow_psg1", take_one().name);
}


/**
 * @brief Při aktivním replay se zásah neprovede.
 */
void test_rejected_while_replay_active(void)
{
    mzarch_mode_sw_set(MZ800_MODE_SW_MZ700);
    g_replay_mode = REPLAY_MODE_PLAYING;
    mzarch_request_mode_sw_set(MZ800_MODE_SW_MZ800);
    device_request_poll();

    TEST_ASSERT_FALSE(MZARCH_TEST_MODE_SW_MZ800);
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_REJECTED_REPLAY, take_one().status);
}


/**
 * @brief Zapíše soubor MZF s tělem 4 B na 1200h.
 * @param path Soubor. @param body Kolik bajtů těla zapsat (méně než 4 = zkrácený soubor).
 */
static void write_mzf(const char *path, size_t body)
{
    uint8_t d[128 + 4] = { 0x01, 'T', 0x0d };
    d[0x12] = 4;                       /* délka těla */
    d[0x15] = 0x12;                    /* zaváděcí adresa 1200h */
    d[0x16] = 0x02; d[0x17] = 0x12;    /* spouštěcí adresa 1202h */
    memcpy(d + 128, "\xa5\x5a\x18\xfe", 4);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *)d, (gssize)(128 + body), NULL));
}


/**
 * @brief Spuštění MZF: reset a program v RAM až v poll; neúplný soubor stroj nezresetuje; při replay nic.
 */
void test_run_mzf(void)
{
    const char *dir = mztest_tmpdir_make("run-mzf-XXXXXX");
    TEST_ASSERT_NOT_NULL(dir);
    char *good = g_build_filename(dir, "good.mzf", NULL);
    char *cut = g_build_filename(dir, "cut.mzf", NULL);
    write_mzf(good, 4);
    write_mzf(cut, 3);
    TEST_ASSERT_EQUAL_UINT32(0, mzarch_request_run_mzf(""));

    const uint8_t mark = 0x77;
    /* RAM tak, jak ji vidí program (může ji dodávat MemExt) */
    uint8_t *ram = &g_memory.memram_write[1][0x200];
    *ram = mark;
    TEST_ASSERT_NOT_EQUAL_UINT32(0, mzarch_request_run_mzf(cut));
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(-1, take_one().rc);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(mark, *ram, "an incomplete file must not touch the machine");

    mzarch_request_run_mzf(good);
    TEST_ASSERT_EQUAL_HEX8(mark, *ram);
    g_replay_mode = REPLAY_MODE_PLAYING;
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_REJECTED_REPLAY, take_one().status);
    TEST_ASSERT_EQUAL_HEX8(mark, *ram);
    g_replay_mode = REPLAY_MODE_OFF;

    mzarch_request_run_mzf(good);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    TEST_ASSERT_EQUAL_HEX8(0xa5, *ram);
    TEST_ASSERT_EQUAL_HEX8(0xfe, ram[3]);
    g_free(good);
    g_free(cut);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_mode_sw_and_psg1_in_poll);
    RUN_TEST(test_rejected_while_replay_active);
    RUN_TEST(test_run_mzf);
    int result = UNITY_END();

    result = mztest_tmpdir_finish(result);

    mztest_teardown();
    return result;
}
