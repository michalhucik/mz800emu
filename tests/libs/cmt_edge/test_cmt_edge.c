#include "mztest.h"

#include <stdio.h>
#include <stdlib.h>

#include "emulator/hw-generic/cmt/cmt_edge.h"
#include "emulator/hw-generic/cmt/cmt_tmz_import.h"
#include "emulator/hw-generic/cmt/cmtext.h"
#include "emulator/hw-generic/cmt/cmt_clock.h"

static const char *g_temp_path = "test_cmt_edge_roundtrip.lep";

void setUp(void)
{
    remove(g_temp_path);
}

void tearDown(void)
{
    remove(g_temp_path);
}

static void assert_pulse(st_CMT_STREAM *stream, uint64_t expected_units, int expected_value)
{
    uint64_t units = 0;
    int value = -1;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS,
                          cmt_vstream_read_pulse(stream->str.vstream, &units, &value));
    TEST_ASSERT_EQUAL_UINT64(expected_units, units);
    TEST_ASSERT_EQUAL_INT(expected_value, value);
}

static void test_decode_lep_runs_and_continuation(void)
{
    const uint8_t bytes[] = { 5, (uint8_t) (int8_t) -3, 0, 2 };
    st_CMT_STREAM *stream = cmt_edge_stream_from_data(bytes, sizeof(bytes),
                                                      CMT_EDGE_LEP_RATE,
                                                      CMT_STREAM_POLARITY_NORMAL);
    TEST_ASSERT_NOT_NULL(stream);
    TEST_ASSERT_EQUAL_UINT32(CMT_EDGE_LEP_RATE, cmt_stream_get_rate(stream));
    TEST_ASSERT_EQUAL_UINT64(137, cmt_stream_get_count_scans(stream));

    cmt_vstream_read_reset(stream->str.vstream);
    /* LEP/L16 signs are physical connector levels.  Sharp's interface
     * inverts them before 8255 PC5, represented here by the stream value. */
    assert_pulse(stream, 5, 0);
    assert_pulse(stream, 130, 1);
    assert_pulse(stream, 2, 0);
    uint64_t units;
    int value;
    TEST_ASSERT_EQUAL_INT(EXIT_FAILURE,
                          cmt_vstream_read_pulse(stream->str.vstream, &units, &value));
    cmt_stream_destroy(stream);
}

static void test_decode_rejects_empty_and_initial_zero(void)
{
    const uint8_t zero[] = { 0 };
    TEST_ASSERT_NULL(cmt_edge_stream_from_data(NULL, 0, CMT_EDGE_LEP_RATE,
                                               CMT_STREAM_POLARITY_NORMAL));
    TEST_ASSERT_NULL(cmt_edge_stream_from_data(zero, sizeof(zero), CMT_EDGE_LEP_RATE,
                                               CMT_STREAM_POLARITY_NORMAL));
}

static void test_decode_accepts_reference_int8_min(void)
{
    const uint8_t bytes[] = { 0x80 };
    st_CMT_STREAM *stream = cmt_edge_stream_from_data(bytes, sizeof(bytes),
                                                      CMT_EDGE_L16_RATE,
                                                      CMT_STREAM_POLARITY_NORMAL);
    TEST_ASSERT_NOT_NULL(stream);
    cmt_vstream_read_reset(stream->str.vstream);
    assert_pulse(stream, 128, 1);
    cmt_stream_destroy(stream);
}

static void test_decode_applies_inverted_polarity(void)
{
    const uint8_t bytes[] = { 4, (uint8_t) (int8_t) -2 };
    st_CMT_STREAM *stream = cmt_edge_stream_from_data(bytes, sizeof(bytes),
                                                      CMT_EDGE_LEP_RATE,
                                                      CMT_STREAM_POLARITY_INVERTED);
    TEST_ASSERT_NOT_NULL(stream);
    cmt_vstream_read_reset(stream->str.vstream);
    assert_pulse(stream, 4, 1);
    assert_pulse(stream, 2, 0);
    cmt_stream_destroy(stream);
}

static void assert_encoded_run(int value, uint64_t units,
                               const uint8_t *expected, size_t expected_size)
{
    uint8_t output[8] = { 0 };
    size_t written = 0;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS,
                          cmt_edge_encode_run(value, units, output,
                                              sizeof(output), &written));
    TEST_ASSERT_EQUAL_UINT(expected_size, written);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, output, expected_size);
    TEST_ASSERT_NOT_EQUAL(0, output[0]);
}

static void test_encode_canonical_long_runs(void)
{
    const uint8_t high_300[] = { 46, 0, 0 };
    const uint8_t low_300[] = {
        (uint8_t) (int8_t) -46, 0, 0
    };
    const uint8_t high_254[] = { 127, 0 };
    const uint8_t high_255[] = { 1, 0, 0 };
    assert_encoded_run(1, 300, high_300, sizeof(high_300));
    assert_encoded_run(0, 300, low_300, sizeof(low_300));
    assert_encoded_run(1, 254, high_254, sizeof(high_254));
    assert_encoded_run(1, 255, high_255, sizeof(high_255));
}

static void test_encode_rejects_invalid_arguments(void)
{
    uint8_t output[1];
    size_t written = 99;
    TEST_ASSERT_EQUAL_INT(EXIT_FAILURE,
                          cmt_edge_encode_run(1, 0, output, sizeof(output), &written));
    TEST_ASSERT_EQUAL_UINT(0, written);
    TEST_ASSERT_EQUAL_INT(EXIT_FAILURE,
                          cmt_edge_encode_run(1, 128, output, sizeof(output), &written));
}

static void test_file_roundtrip_preserves_pulses(void)
{
    const uint8_t canonical[] = { 46, 0, 0, (uint8_t) (int8_t) -7, 9 };
    st_CMT_STREAM *stream = cmt_stream_new(CMT_STREAM_TYPE_VSTREAM);
    TEST_ASSERT_NOT_NULL(stream);
    stream->str.vstream = cmt_vstream_new(CMT_EDGE_LEP_RATE,
                                          CMT_VSTREAM_BYTELENGTH8,
                                          1,
                                          CMT_STREAM_POLARITY_NORMAL);
    TEST_ASSERT_NOT_NULL(stream->str.vstream);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS,
                          cmt_vstream_add_value(stream->str.vstream, 1, 300));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS,
                          cmt_vstream_add_value(stream->str.vstream, 0, 7));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS,
                          cmt_vstream_add_value(stream->str.vstream, 1, 9));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS,
                          cmt_edge_stream_write_file(stream, g_temp_path));

    FILE *fh = fopen(g_temp_path, "rb");
    TEST_ASSERT_NOT_NULL(fh);
    uint8_t saved[16] = { 0 };
    size_t saved_size = fread(saved, 1, sizeof(saved), fh);
    fclose(fh);
    TEST_ASSERT_EQUAL_UINT(sizeof(canonical), saved_size);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(canonical, saved, sizeof(canonical));

    st_CMT_STREAM *loaded = cmt_edge_stream_from_data(saved, saved_size,
                                                      CMT_EDGE_LEP_RATE,
                                                      CMT_STREAM_POLARITY_NORMAL);
    TEST_ASSERT_NOT_NULL(loaded);
    cmt_vstream_read_reset(loaded->str.vstream);
    assert_pulse(loaded, 300, 0);
    assert_pulse(loaded, 7, 1);
    assert_pulse(loaded, 9, 0);
    cmt_stream_destroy(loaded);
    cmt_stream_destroy(stream);
}

static void test_tick_conversion_has_no_cumulative_drift(void)
{
    int ok = 0;
    uint64_t seconds = 60u * 60u * 24u;
    uint64_t ticks = (uint64_t) CMT_TICKS_PER_SEC * seconds;
    TEST_ASSERT_EQUAL_UINT64(seconds * CMT_EDGE_LEP_RATE,
                             cmt_edge_ticks_to_units(ticks, CMT_EDGE_LEP_RATE, &ok));
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_EQUAL_UINT64(seconds * CMT_EDGE_L16_RATE,
                             cmt_edge_ticks_to_units(ticks, CMT_EDGE_L16_RATE, &ok));
    TEST_ASSERT_TRUE(ok);
}


static void check_recording(uint32_t rate)
{
    const uint32_t ticks[] = {
        (uint32_t)(5 * CMT_TICKS_PER_SEC / rate),
        1,
        (uint32_t)CMT_TICKS_PER_SEC,
        (uint32_t)(5 * CMT_TICKS_PER_SEC / rate),
    };
    st_CMT_STREAM *stream = cmt_edge_record_stream(ticks, 4, 0, rate);
    TEST_ASSERT_NOT_NULL(stream);
    TEST_ASSERT_EQUAL_UINT32(rate, cmt_stream_get_rate(stream));
    assert_pulse(stream, rate + 5, 1);
    assert_pulse(stream, 5, 0);
    cmt_stream_destroy(stream);
}

static void test_recording_uses_native_rates_and_intervals(void)
{
    check_recording(CMT_EDGE_LEP_RATE);
    check_recording(CMT_EDGE_L16_RATE);
}

static void test_recording_preserves_cumulative_duration(void)
{
    uint32_t ticks[37];
    for (size_t i = 0; i < 37; ++i)
        ticks[i] = (uint32_t)(53 * CMT_TICKS_PER_SEC / (10 * CMT_EDGE_LEP_RATE));
    st_CMT_STREAM *stream = cmt_edge_record_stream(ticks, 37, 1, CMT_EDGE_LEP_RATE);
    TEST_ASSERT_NOT_NULL(stream);
    uint64_t duration = 0;
    for (size_t i = 0; i < 37; ++i) {
        uint64_t units;
        int level;
        TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_vstream_read_pulse(stream->str.vstream, &units, &level));
        TEST_ASSERT_EQUAL_INT((int)(i & 1u), level);
        TEST_ASSERT_TRUE(units == 5 || units == 6);
        duration += units;
    }
    TEST_ASSERT_EQUAL_UINT64(196, duration);
    cmt_stream_destroy(stream);
}

static void test_edge_import_creates_playable_csw(void)
{
    const uint8_t bytes[] = {5, 0, (uint8_t)-7, 9};
    const char *names[] = {"test.LEP", "test.l16"};
    const uint32_t rates[] = {CMT_EDGE_LEP_RATE, CMT_EDGE_L16_RATE};
    for (size_t i = 0; i < 2; ++i) {
        en_CMTTMZ_SOURCE source;
        TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmttmz_source_from_filename(names[i], &source));
        TEST_ASSERT_EQUAL_UINT32(rates[i], cmt_edge_rate_from_filename(names[i]));
        st_CMTTMZ_IMPORT_REPORT report;
        st_TZX_FILE *tape = cmttmz_import_buffer(source, bytes, sizeof(bytes), NULL, &report);
        TEST_ASSERT_NOT_NULL(tape);
        TEST_ASSERT_EQUAL_UINT32(1, tape->block_count);
        TEST_ASSERT_EQUAL_UINT8(0x18, tape->blocks[0].id);
        tzx_free(tape);
    }
}
int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_decode_lep_runs_and_continuation);
    RUN_TEST(test_decode_rejects_empty_and_initial_zero);
    RUN_TEST(test_decode_accepts_reference_int8_min);
    RUN_TEST(test_decode_applies_inverted_polarity);
    RUN_TEST(test_encode_canonical_long_runs);
    RUN_TEST(test_encode_rejects_invalid_arguments);
    RUN_TEST(test_file_roundtrip_preserves_pulses);
    RUN_TEST(test_tick_conversion_has_no_cumulative_drift);
    RUN_TEST(test_recording_uses_native_rates_and_intervals);
    RUN_TEST(test_recording_preserves_cumulative_duration);
    RUN_TEST(test_edge_import_creates_playable_csw);
    int result = UNITY_END();

    mztest_teardown();
    return result;
}
