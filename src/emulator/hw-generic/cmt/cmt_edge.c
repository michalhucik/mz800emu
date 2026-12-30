/* Native LEP/L16 edge-stream CMT loader and recorder. */

#include "mzarch/mzarch_config.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <glib.h>

#include "cmt_clock.h"
#include "libs/cmt_stream/cmt_stream.h"

#include "cmt_edge.h"
#include "cmtext.h"

uint32_t cmt_edge_rate_from_filename(const char *filename)
{
    const char *ext = cmtext_get_filename_extension(filename);
    if (!ext)
        return 0;
    if (strcasecmp(ext, "lep") == 0)
        return CMT_EDGE_LEP_RATE;
    if (strcasecmp(ext, "l16") == 0)
        return CMT_EDGE_L16_RATE;
    return 0;
}

static int cmt_edge_decode_slot(uint8_t raw)
{
    return raw <= INT8_MAX ? (int) raw : (int) raw - 256;
}

st_CMT_STREAM *cmt_edge_stream_from_data(const uint8_t *data,
                                         size_t size,
                                         uint32_t rate,
                                         en_CMT_STREAM_POLARITY polarity)
{
    if (!data || size == 0 || data[0] == 0 || rate == 0)
        return NULL;

    int first_slot = cmt_edge_decode_slot(data[0]);

    /*
     * LEP/L16 stores the physical level on the external CMT connector:
     * positive = HIGH, negative = LOW.  Sharp's cassette interface inverts
     * that signal before it reaches 8255 PC5, while g_cmt.output represents
     * the logical PC5 level directly.  Convert at this boundary so the
     * emulated software observes the same signal as on real hardware.
     *
     * The user-selectable CMT polarity is applied afterwards and therefore
     * remains an additional inversion, matching WAV playback behaviour.
     */
    int level = first_slot < 0;

    st_CMT_STREAM *stream = cmt_stream_new(CMT_STREAM_TYPE_VSTREAM);
    if (!stream)
        return NULL;

    stream->str.vstream = cmt_vstream_new(rate,
                                          CMT_VSTREAM_BYTELENGTH8,
                                          level,
                                          CMT_STREAM_POLARITY_NORMAL);
    if (!stream->str.vstream) {
        cmt_stream_destroy(stream);
        return NULL;
    }

    for (size_t i = 0; i < size; ++i) {
        int slot = cmt_edge_decode_slot(data[i]);
        uint32_t units;

        if (slot == 0) {
            units = 127;
        } else {
            level = slot < 0;
            /* Widen before negation: INT8_MIN is intentionally accepted as
             * the reference player's LOW run of 128 units. */
            units = (uint32_t) (slot < 0 ? -slot : slot);
        }

        if (cmt_vstream_add_value(stream->str.vstream, level, units) != EXIT_SUCCESS) {
            cmt_stream_destroy(stream);
            return NULL;
        }
    }

    cmt_stream_set_polarity(stream, polarity);
    return stream;
}

int cmt_edge_encode_run(int value,
                        uint64_t units,
                        uint8_t *output,
                        size_t capacity,
                        size_t *written)
{
    if (written)
        *written = 0;
    if (!output || !written || (value != 0 && value != 1) || units == 0)
        return EXIT_FAILURE;

    /*
     * A continuation byte 0x00 extends the PRECEDING non-zero interval by
     * exactly 127 units.  Therefore a long run must be encoded as one
     * signed non-zero remainder followed only by zero continuation bytes.
     *
     * Examples:
     *   127 -> +127
     *   254 -> +127, 0
     *   255 -> +1,   0, 0
     *   300 -> +46,  0, 0
     *
     * Do not emit +127,0,+46 for 300: QDTool deliberately keeps adjacent
     * non-zero records separate, so that form would create a false run
     * boundary even though the electrical level did not change.
     */
    uint64_t continuation_count = units / 127u;
    uint8_t magnitude = (uint8_t) (units % 127u);
    if (magnitude == 0) {
        magnitude = 127;
        continuation_count--;
    }

    uint64_t needed64 = 1u + continuation_count;
    if (needed64 > SIZE_MAX || (size_t) needed64 > capacity)
        return EXIT_FAILURE;

    size_t pos = 0;
    output[pos++] = value ? magnitude : (uint8_t) (0u - magnitude);
    while (continuation_count-- != 0)
        output[pos++] = 0;

    *written = pos;
    return EXIT_SUCCESS;
}

static int cmt_edge_append_run(GByteArray *encoded, int value, uint64_t units)
{
    uint64_t length = 1 + (units - 1) / 127u;
    if (length > (uint64_t)G_MAXINT - encoded->len)
        return EXIT_FAILURE;
    guint offset = encoded->len;
    size_t written;
    g_byte_array_set_size(encoded, offset + (guint)length);
    return cmt_edge_encode_run(value, units, encoded->data + offset, (size_t)length, &written);
}

int cmt_edge_stream_write_file(st_CMT_STREAM *stream, const char *filename)
{
    if (!stream || !filename || stream->stream_type != CMT_STREAM_TYPE_VSTREAM ||
        !stream->str.vstream || stream->str.vstream->scans == 0)
        return EXIT_FAILURE;

    GByteArray *encoded = g_byte_array_new();
    st_CMT_VSTREAM *vstream = stream->str.vstream;
    cmt_vstream_read_reset(vstream);

    uint64_t units;
    int value;
    int result = EXIT_SUCCESS;
    uint64_t run = 0;
    int run_value = 0;
    while (cmt_vstream_read_pulse(vstream, &units, &value) == EXIT_SUCCESS) {
        if (!units)
            continue;
        if (!run || value == run_value) {
            run += units;
            run_value = value;
            continue;
        }
        result = cmt_edge_append_run(encoded, run_value, run);
        if (result != EXIT_SUCCESS)
            break;
        run = units;
        run_value = value;
    }
    if (result == EXIT_SUCCESS && run)
        result = cmt_edge_append_run(encoded, run_value, run);

    if (result == EXIT_SUCCESS && (!encoded->len ||
        !g_file_set_contents(filename, (const gchar *)encoded->data, encoded->len, NULL)))
        result = EXIT_FAILURE;
    g_byte_array_unref(encoded);
    cmt_vstream_read_reset(vstream);
    return result;
}

uint64_t cmt_edge_ticks_to_units(uint64_t ticks, uint32_t rate, int *ok)
{
    const uint64_t base = (uint64_t) CMT_TICKS_PER_SEC;
    if (ok)
        *ok = 0;
    if (rate == 0 || base == 0)
        return 0;

    uint64_t quotient = ticks / base;
    uint64_t remainder = ticks % base;
    if (quotient > UINT64_MAX / rate)
        return 0;

    uint64_t units = quotient * rate;
    uint64_t fraction = remainder * (uint64_t) rate;
    uint64_t rounded = (fraction + base / 2u) / base;
    if (units > UINT64_MAX - rounded)
        return 0;

    if (ok)
        *ok = 1;
    return units + rounded;
}


/* The recorder supplies PC1 levels. LEP/L16 stores the inverted connector level. */
st_CMT_STREAM *cmt_edge_record_stream(const uint32_t *ticks, uint32_t count,
                                      int first_level, uint32_t rate)
{
    if (!ticks || !count || !rate)
        return NULL;
    st_CMT_STREAM *stream = cmt_stream_new(CMT_STREAM_TYPE_VSTREAM);
    if (!stream)
        return NULL;
    int level = (first_level & 1) ^ 1;
    stream->str.vstream = cmt_vstream_new(rate, CMT_VSTREAM_BYTELENGTH8, level,
                                         CMT_STREAM_POLARITY_NORMAL);
    if (!stream->str.vstream) {
        cmt_stream_destroy(stream);
        return NULL;
    }
    uint64_t total_ticks = 0;
    uint64_t previous_end = 0;
    for (uint32_t i = 0; i < count; ++i) {
        int ok;
        total_ticks += ticks[i];
        uint64_t end = cmt_edge_ticks_to_units(total_ticks, rate, &ok);
        if (!ok || (end > previous_end &&
                    EXIT_SUCCESS != cmt_vstream_add_value_long(stream->str.vstream,
                                                               level ^ (i & 1u), end - previous_end))) {
            cmt_stream_destroy(stream);
            return NULL;
        }
        previous_end = end;
    }
    return stream;
}
