/**
 * @file test_cmt_clock.c
 * @brief Testy časové základny kazety: převod času pásky na takty GDG podle krystalu (MZ-800).
 *
 * Kazeta převádí čas pásky na takty přes CMT_TICKS_PER_SEC (krystal,
 * cmt_clock.h). Testy používají čísla vypočtená z krystalu MZ-800
 * 17 734 475 Hz, ne makra, aby na verzi se jmenovitým taktem 17 721 600 Hz
 * selhaly:
 *   - WAV 44 100 Hz: půlvlna 441 vzorků (10 ms) = 177 344,75 taktu,
 *   - profil v T-stavech (ROM-800-EXACT, TIMEBASE 3 546 895 = krystal / 5):
 *     každý T-stav přesně 5 taktů (tón 844 T = 4220 taktů, 918 T = 4590),
 *   - MZF (profil MZ800EMU-CMT): stream s frekvencí 17 734 475 Hz a tytéž
 *     takty jako dřív (LONG 8335 / 8760, SHORT 4356 / 4930),
 *   - snapshot starší verze (pozice bez <ticks_hz>): pozice ve WAV se
 *     převede na totéž místo signálu, u MZF zůstane, ve STOP, v pauze i při
 *     PLAY; nový snapshot pozici nemění.
 *
 * Testovací soubory se generují do dočasného adresáře (g_get_tmp_dir).
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emulator/emulator.h"
#include "hw-generic/cmt/cmt.h"
#include "hw-generic/cmt/cmt_tmz.h"
#include "hw-generic/gdg/gdg.h"
#include "hw-generic/gdg/gdgclk.h"
#include "emulator/snapshot/snapshot.h"
#include "emulator/snapshot/snapshot_mgr.h"
#include "libs/cmt_stream/cmt_vstream.h"
#include "libs/tzx/tzx.h"
#include "libs/tmz/tmz.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_profile.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"

/** @brief Krystal MZ-800 v Hz (takt GDG podle krystalu), napsaný číslem. */
#define XTAL_800 17734475u

/** @brief Jmenovitý takt GDG MZ-800 v Hz (časová základna kazety před převodem na krystal). */
#define NOM_800 17721600u

/** @brief Délka těla testovacího MZF v bajtech. */
#define TEST_BODY_SIZE 64

/** @brief Půlvlna testovacího WAV ve vzorcích 44 100 Hz (10 ms). */
#define WAV_HALF 441u

/** @brief Počet půlvln testovacího WAV. */
#define WAV_HALVES 40u

/** @brief Dočasný soubor pásky (vytváří test, maže tearDown). */
static char *s_path = NULL;

/** @brief Výchozí rychlost Virtual CMT před testem (obnovuje tearDown). */
static en_CMTSPEED s_saved_speed;

/**
 * @brief Vrátí cestu dočasného souboru s danou příponou (předchozí zapomene).
 * @param ext Přípona bez tečky.
 * @return Cesta (vlastní ji modul, uvolní tearDown).
 */
static const char *tmp_path(const char *ext)
{
    gchar *name = g_strdup_printf("mztest_cmt_clock_%u.%s", (unsigned)g_random_int(), ext);
    if (s_path) {
        g_remove(s_path);
        g_free(s_path);
    }
    s_path = g_build_filename(g_get_tmp_dir(), name, NULL);
    g_free(name);
    return s_path;
}

/**
 * @brief Zapíše WAV 44 100 Hz, 8 bitů, mono: WAV_HALVES půlvln po WAV_HALF vzorcích, začíná vysokou úrovní.
 * @return Cesta souboru.
 */
static const char *save_wav(void)
{
    const uint32_t frames = WAV_HALF * WAV_HALVES;
    const uint32_t size = 44 + frames;
    uint8_t *w = (uint8_t *)g_malloc0(size);
    uint32_t v32;
    uint16_t v16;
    uint32_t rate = 44100;
    memcpy(w, "RIFF", 4);
    v32 = size - 8; memcpy(w + 4, &v32, 4);
    memcpy(w + 8, "WAVEfmt ", 8);
    v32 = 16; memcpy(w + 16, &v32, 4);
    v16 = 1; memcpy(w + 20, &v16, 2);
    memcpy(w + 22, &v16, 2);
    memcpy(w + 24, &rate, 4);
    memcpy(w + 28, &rate, 4);
    memcpy(w + 32, &v16, 2);
    v16 = 8; memcpy(w + 34, &v16, 2);
    memcpy(w + 36, "data", 4);
    v32 = frames; memcpy(w + 40, &v32, 4);
    for (uint32_t i = 0; i < frames; i++)
        w[44 + i] = ((i / WAV_HALF) & 1) ? 0x20 : 0xE0;
    const char *path = tmp_path("wav");
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *)w, size, NULL));
    g_free(w);
    return path;
}

/**
 * @brief Vyplní hlavičku a tělo testovacího MZF (typ 01h, tělo TEST_BODY_SIZE B na 1200h).
 * @param[out] hdr Hlavička v pořadí hostitele. @param[out] body Tělo (TEST_BODY_SIZE B).
 */
static void make_mzf(st_MZF_HEADER *hdr, uint8_t *body)
{
    memset(hdr, 0, sizeof(*hdr));
    hdr->ftype = 0x01;
    memset(&hdr->fname, 0x0D, sizeof(hdr->fname));
    memcpy(&hdr->fname, "CLOCK", 5);
    hdr->fsize = TEST_BODY_SIZE;
    hdr->fstrt = 0x1200;
    hdr->fexec = 0x1200;
    for (int i = 0; i < TEST_BODY_SIZE; i++)
        body[i] = (uint8_t)((i * 37 + 11) & 0xFF);
}

/**
 * @brief Zapíše MZF (hlavička + tělo z make_mzf()) jako .mzf.
 * @return Cesta souboru.
 */
static const char *save_mzf(void)
{
    uint8_t raw[128 + TEST_BODY_SIZE];
    memset(raw, 0, sizeof(raw));
    raw[0] = 0x01;
    memset(&raw[1], 0x0D, 17);
    memcpy(&raw[1], "CLOCK", 5);
    raw[0x12] = TEST_BODY_SIZE;
    raw[0x15] = 0x12;
    raw[0x17] = 0x12;
    for (int i = 0; i < TEST_BODY_SIZE; i++)
        raw[128 + i] = (uint8_t)((i * 37 + 11) & 0xFF);
    const char *path = tmp_path("mzf");
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *)raw, sizeof(raw), NULL));
    return path;
}

/**
 * @brief Zapíše TMZ s jedním blokem 0x46 daného profilu (z MZF make_mzf()).
 * @param profile ID profilu.
 * @return Cesta souboru.
 */
static const char *save_profile_tmz(const char *profile)
{
    st_MZF_HEADER hdr;
    uint8_t body[TEST_BODY_SIZE];
    make_mzf(&hdr, body);
    en_TMZ_PROFILE_ERROR perr = TMZ_PROFILE_OK;
    st_TZX_BLOCK *b = tmz_profile_build_block(profile, NULL, &hdr, body, TEST_BODY_SIZE, &perr);
    TEST_ASSERT_NOT_NULL(b);
    st_TZX_FILE *f = (st_TZX_FILE *)calloc(1, sizeof(st_TZX_FILE));
    TEST_ASSERT_NOT_NULL(f);
    tmz_header_init(&f->header);
    f->is_tmz = true;
    TEST_ASSERT_EQUAL_INT(TZX_OK, tzx_file_append_block(f, b));
    b->data = NULL; /* data převzal soubor */
    tmz_block_free(b);
    st_HANDLER h;
    TEST_ASSERT_NOT_NULL(generic_driver_open_memory(&h, &g_memory_driver_realloc, 1));
    TEST_ASSERT_EQUAL_INT(TZX_OK, tzx_save(&h, f));
    const char *path = tmp_path("tmz");
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *)h.spec.memspec.ptr, (gssize)h.spec.memspec.size, NULL));
    generic_driver_close(&h);
    tzx_free(f);
    return path;
}

/**
 * @brief Vstream otevřeného bloku vložené pásky (čtení od začátku).
 * @return Vstream (vlastní ho blok).
 */
static st_CMT_VSTREAM *open_vstream(void)
{
    TEST_ASSERT_NOT_NULL(g_cmt.ext);
    TEST_ASSERT_NOT_NULL(g_cmt.ext->block);
    st_CMT_STREAM *stream = g_cmt.ext->block->stream;
    TEST_ASSERT_EQUAL_INT(CMT_STREAM_TYPE_VSTREAM, stream->stream_type);
    st_CMT_VSTREAM *v = stream->str.vstream;
    cmt_vstream_read_reset(v);
    return v;
}

/**
 * @brief Posune GDG čas o daný počet taktů (k taktům aktuálního snímku; smyčka snímků v testu neběží).
 * @param ticks Počet taktů (součet za test se vejde do 32 bitů).
 */
static void advance_ticks(uint64_t ticks)
{
    g_gdg.total_elapsed.ticks += (unsigned)ticks;
}

/**
 * @brief Uloží snapshot stroje do paměti a hned ho načte (emulace v pauze).
 */
static void snap_roundtrip(void)
{
    uint8_t *buf = NULL;
    size_t size = 0;
    g_emulator.paused = true;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_save_to_buffer("cmt clock", &buf, &size));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_load_from_buffer(buf, size));
    g_free(buf);
}

/**
 * @brief Pozice pásky v otevřeném bloku.
 * @return Takty od začátku bloku.
 */
static uint64_t position(void)
{
    int b = -1;
    uint64_t t = 0;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_tape_get_position(&b, &t));
    TEST_ASSERT_EQUAL_INT(0, b);
    return t;
}

void setUp(void)
{
    /* advance_ticks() přičítá jen k 32bitovým ticks snímku: celé snímky do screens */
    g_gdg.total_elapsed.screens += g_gdg.total_elapsed.ticks / VIDEO_SCREEN_TICKS;
    g_gdg.total_elapsed.ticks %= VIDEO_SCREEN_TICKS;
    s_saved_speed = g_cmt.mz_cmtspeed;
    g_cmt.mz_cmtspeed = CMTSPEED_1_1;
}

void tearDown(void)
{
    snap_cmt_test_legacy_position(false, 0);
    g_emulator.paused = false;
    cmt_eject();
    g_cmt.state = CMT_STATE_STOP;
    g_cmt.paused = 0;
    g_cmt.playsts = CMTEXT_BLOCK_PLAYSTS_STOP;
    g_cmt.mz_cmtspeed = s_saved_speed;
    if (s_path) {
        g_remove(s_path);
        g_free(s_path);
        s_path = NULL;
    }
}

/* ================================================================
 * UNIT TESTY
 * ================================================================ */

/*
 * WAV 44 100 Hz: stream bloku má frekvenci krystalu a půlvlna 441 vzorků
 * (10 ms) trvá 177 344 nebo 177 345 taktů (441 * 17 734 475 / 44 100 =
 * 177 344,75; konce půlvln se zaokrouhlují z kumulovaného času). Součet
 * vnitřních půlvln sedí s krystalem na 1 takt.
 */
void test_wav_pulses_follow_crystal(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_open_file_by_extension((char *)save_wav()));
    st_CMT_VSTREAM *v = open_vstream();
    TEST_ASSERT_EQUAL_UINT32(XTAL_800, cmt_vstream_get_rate(v));

    uint64_t runs[WAV_HALVES + 4];
    uint32_t n = 0;
    uint64_t samples = 0;
    int value = 0;
    while (n < WAV_HALVES + 4 && EXIT_SUCCESS == cmt_vstream_read_pulse(v, &samples, &value))
        runs[n++] = samples;
    cmt_vstream_read_reset(v);
    TEST_ASSERT_TRUE_MESSAGE(n >= WAV_HALVES - 1, "WAV block has one run per half-wave");

    /* vnitřní půlvlny (první a poslední mohou zahrnovat okraj bloku) */
    uint64_t sum = 0;
    for (uint32_t i = 1; i + 2 < n; i++) {
        char msg[96];
        snprintf(msg, sizeof(msg), "half-wave %u: %llu ticks", (unsigned)i, (unsigned long long)runs[i]);
        TEST_ASSERT_TRUE_MESSAGE(runs[i] == 177344u || runs[i] == 177345u, msg);
        sum += runs[i];
    }
    uint32_t inner = n - 3;
    double want = (double)inner * WAV_HALF * XTAL_800 / 44100.0;
    TEST_ASSERT_DOUBLE_WITHIN(1.0, want, (double)sum);
}

/*
 * Profil v T-stavech (ROM-800-EXACT, TIMEBASE 3 546 895 = krystal / 5):
 * každá půlvlna trvá přesně 5 taktů na T-stav. Tón začíná půlvlnami 844 T
 * (4220 taktů) a 918 T (4590 taktů); všechny půlvlny před koncovou pauzou
 * jsou násobkem 5.
 */
void test_tstate_profile_five_ticks_per_t(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_open_file_by_extension((char *)save_profile_tmz("ROM-800-EXACT")));
    st_CMT_VSTREAM *v = open_vstream();
    TEST_ASSERT_EQUAL_UINT32(XTAL_800, cmt_vstream_get_rate(v));

    uint64_t samples = 0, prev = 0;
    int value = 0;
    uint32_t n = 0, not5 = 0;
    int have_prev = 0;
    while (EXIT_SUCCESS == cmt_vstream_read_pulse(v, &samples, &value)) {
        if (n < 10) {
            char msg[96];
            snprintf(msg, sizeof(msg), "tone half-wave %u: %llu ticks", (unsigned)n, (unsigned long long)samples);
            TEST_ASSERT_TRUE_MESSAGE(samples == 4220u || samples == 4590u, msg);
        }
        /* poslední běh (pauza za blokem v ms) se nepočítá: kontroluje se předchozí */
        if (have_prev && (prev % 5u))
            not5++;
        prev = samples;
        have_prev = 1;
        n++;
    }
    cmt_vstream_read_reset(v);
    TEST_ASSERT_TRUE(n > 1000);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, not5, "every half-wave is a whole number of T-states (5 ticks each)");
}

/*
 * MZF (profil MZ800EMU-CMT): stream s frekvencí krystalu, půlvlny jen
 * 4356 / 4930 (SHORT) a 8335 / 8760 (LONG) taktů, jako před převodem kazety
 * na krystal; koncová pauza se nepočítá.
 */
void test_mzf_same_ticks_on_mz800(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_open_file_by_extension((char *)save_mzf()));
    st_CMT_VSTREAM *v = open_vstream();
    TEST_ASSERT_EQUAL_UINT32(XTAL_800, cmt_vstream_get_rate(v));

    uint64_t samples = 0, prev = 0;
    int value = 0;
    uint32_t n = 0, other = 0, longs = 0;
    int have_prev = 0;
    while (EXIT_SUCCESS == cmt_vstream_read_pulse(v, &samples, &value)) {
        if (have_prev) {
            if (prev == 8335u || prev == 8760u)
                longs++;
            else if (prev != 4356u && prev != 4930u)
                other++;
        }
        prev = samples;
        have_prev = 1;
        n++;
    }
    cmt_vstream_read_reset(v);
    TEST_ASSERT_TRUE(n > 1000);
    TEST_ASSERT_TRUE(longs > 0);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, other, "MZF half-waves are 4356/4930/8335/8760 ticks");
}

/*
 * Snapshot starší verze ve STOP: pozice WAV vzorku k byla k * 17 721 600 /
 * 44 100 taktů, po načtení je k * 17 734 475 / 44 100 (totéž místo
 * signálu). U MZF (profil MZ800EMU-CMT) se pozice nemění.
 */
void test_legacy_snapshot_position_stop(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    const uint64_t k = 441u * 25u + 100u; /* vzorek WAV uvnitř 26. půlvlny */
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_open_file_by_extension((char *)save_wav()));
    snap_cmt_test_legacy_position(true, (uint64_t)llround((double)k * NOM_800 / 44100.0));
    snap_roundtrip();
    snap_cmt_test_legacy_position(false, 0);
    TEST_ASSERT_TRUE(CMT_TEST_STOP);
    TEST_ASSERT_UINT64_WITHIN(1, (uint64_t)llround((double)k * XTAL_800 / 44100.0), position());

    cmt_eject();
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_open_file_by_extension((char *)save_mzf()));
    snap_cmt_test_legacy_position(true, 500000u);
    snap_roundtrip();
    snap_cmt_test_legacy_position(false, 0);
    TEST_ASSERT_EQUAL_UINT64(500000u, position());
}

/*
 * Snapshot starší verze v pauze a při PLAY (WAV): pozice se převede stejně;
 * při PLAY přes start_time (pozice = teď - start_time). Úroveň výstupu po
 * načtení odpovídá vzorku k (26. půlvlna: index 25 je lichý, nízká úroveň
 * WAV; polarita podle normálního přepínače).
 */
void test_legacy_snapshot_position_pause_and_play(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    const uint64_t k = 441u * 25u + 100u;
    const uint64_t old_ticks = (uint64_t)llround((double)k * NOM_800 / 44100.0);
    const uint64_t new_ticks = (uint64_t)llround((double)k * XTAL_800 / 44100.0);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_open_file_by_extension((char *)save_wav()));

    /* pauza */
    g_cmt.paused = 0;
    cmt_play();
    advance_ticks(1000);
    (void)cmt_read_data();
    cmt_pause(1);
    TEST_ASSERT_TRUE(CMT_TEST_PLAY && CMT_TEST_PAUSED);
    snap_cmt_test_legacy_position(true, old_ticks);
    snap_roundtrip();
    snap_cmt_test_legacy_position(false, 0);
    TEST_ASSERT_TRUE(CMT_TEST_PLAY && CMT_TEST_PAUSED);
    TEST_ASSERT_UINT64_WITHIN(1, new_ticks, g_cmt.paused_time);
    int out_pause = g_cmt.output;

    /* PLAY bez pauzy (páska běží dál od vzorku k); háček zapíše start_time
     * tak, aby pozice jako ve starší verzi odpovídala vzorku k */
    cmt_pause(0);
    advance_ticks(1000u);
    (void)cmt_read_data();
    TEST_ASSERT_TRUE(CMT_TEST_PLAY && !CMT_TEST_PAUSED);
    snap_cmt_test_legacy_position(true, old_ticks);
    snap_roundtrip();
    snap_cmt_test_legacy_position(false, 0);
    TEST_ASSERT_TRUE(CMT_TEST_PLAY && !CMT_TEST_PAUSED);
    TEST_ASSERT_UINT64_WITHIN(1, new_ticks, gdg_get_total_ticks() - g_cmt.start_time);
    (void)cmt_read_data();
    TEST_ASSERT_EQUAL_INT(out_pause, g_cmt.output);
}

/*
 * Nový snapshot (s <ticks_hz>) pozici nepřevádí: WAV ve STOP i v pauze
 * zůstane přesně na stejném taktu.
 */
void test_new_snapshot_position_unchanged(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_open_file_by_extension((char *)save_wav()));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_tape_set_position(0, 1234567u));
    snap_roundtrip();
    TEST_ASSERT_EQUAL_UINT64(1234567u, position());

    g_cmt.paused = 0;
    cmt_play();
    advance_ticks(1000);
    (void)cmt_read_data();
    cmt_pause(1);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_tape_set_position(0, 2345678u));
    snap_roundtrip();
    TEST_ASSERT_EQUAL_UINT64(2345678u, g_cmt.paused_time);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();

    RUN_TEST(test_wav_pulses_follow_crystal);
    RUN_TEST(test_tstate_profile_five_ticks_per_t);
    RUN_TEST(test_mzf_same_ticks_on_mz800);
    RUN_TEST(test_legacy_snapshot_position_stop);
    RUN_TEST(test_legacy_snapshot_position_pause_and_play);
    RUN_TEST(test_new_snapshot_position_unchanged);

    int result = UNITY_END();
    mztest_teardown();
    return result;
}
