#include "wd279x_internal.h"
#include "fdc.h"
#include "libs/dsk/dsk.h"
#include "libs/dsk/dsk_tools.h"
#include "media_writes.h"

#include <glib.h>
#include <string.h>

enum { TRACK_HEADER = 256, DSK_TABLE = 0x34 };

static uint16_t crc_byte(uint16_t crc, uint8_t byte)
{
    crc ^= (uint16_t)byte << 8;
    for (unsigned bit = 0; bit < 8; ++bit)
        crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    return crc;
}

uint16_t wd1773_field_crc(bool fm, uint8_t mark, const uint8_t *data, unsigned length)
{
    uint16_t crc = 0xffff;
    if (!fm)
        for (unsigned i = 0; i < 3; ++i) crc = crc_byte(crc, 0xa1);
    crc = crc_byte(crc, mark);
    for (unsigned i = 0; i < length; ++i) crc = crc_byte(crc, data[i]);
    return crc;
}

unsigned wd1773_read_track(st_WD279X *chip, uint8_t physical_track)
{
    struct st_FDDrive *drive = current_drive(chip);
    st_DSK_TRACK_HEADER_INFO track;
    st_DSK_SHORT_IMAGE_INFO image;
    if (!drive) return 0;
    const uint8_t slot = compute_abstrack(drive, physical_track, chip->SIDE);
    if (slot == 0xff || dsk_tools_read_track_header_info(&drive->handler, slot, &track) != EXIT_SUCCESS ||
        dsk_read_short_image_info(&drive->handler, &image) != EXIT_SUCCESS) return 0;
    const uint32_t offset = dsk_image_track_offset(&image, slot);
    if (!offset) return 0;

    const bool fm = chip->sfd800.single_density;
    const unsigned capacity = fm ? sizeof(chip->format_data) / 2 : sizeof(chip->format_data);
    const unsigned sync = fm ? 6 : 12;
    const unsigned prefix = fm ? 0 : 3;
    const uint8_t gap = fm ? 0xff : 0x4e;
    unsigned position = 16;
    uint8_t *raw = chip->format_data;
    memset(raw, gap, capacity);
    for (unsigned i = 0; i < track.sectors; ++i) {
        uint8_t id[8];
        if (dsk_read_on_offset(&drive->handler, offset + 0x18 + i * 8, id, sizeof(id)) != EXIT_SUCCESS)
            return 0;
        const unsigned size = id[3] <= 3 ? 128u << id[3] : 0;
        if (!size || position + 2 * (sync + prefix + 3) + 10 + 4 + size + 8 > capacity) return 0;
        memset(raw + position, 0, sync);
        position += sync;
        memset(raw + position, 0xa1, prefix);
        position += prefix;
        raw[position++] = 0xfe;
        memcpy(raw + position, id, 4);
        position += 4;
        uint16_t crc = wd1773_field_crc(fm, 0xfe, id, 4);
        if ((id[4] & 0x20) && !(id[5] & 0x20)) crc ^= 1;
        raw[position++] = crc >> 8;
        raw[position++] = crc & 0xff;
        position += 10;

        memset(raw + position, 0, sync);
        position += sync;
        memset(raw + position, 0xa1, prefix);
        position += prefix;
        const uint8_t mark = id[5] & 0x40 ? 0xf8 : 0xfb;
        raw[position++] = mark;
        if (dsk_read_sector_sized(&drive->handler, slot, id[2], raw + position, (uint16_t)size) != EXIT_SUCCESS)
            return 0;
        crc = wd1773_field_crc(fm, mark, raw + position, size);
        if (id[5] & 0x20) crc ^= 1;
        position += size;
        raw[position++] = crc >> 8;
        raw[position++] = crc & 0xff;
        position += 8;
    }
    return capacity;
}

/* Formatter input represents missing-clock A1 as F5 and CRC as F7.
 * Parse the entire track before committing any changes to the DSK. */
static unsigned read_format(const st_WD279X *chip, uint8_t track, uint8_t *block)
{
    const uint8_t *stream = chip->format_data;
    const unsigned length = chip->buffer_pos;
    unsigned position = 0, sectors = 0, end = TRACK_HEADER;
    bool seen[256] = {false};
    while (position < length) {
        const unsigned mark = position++;
        if (stream[mark] != 0xfe) continue;
        if (!chip->sfd800.single_density && (mark < 3 || memcmp(stream + mark - 3, "\xf5\xf5\xf5", 3))) continue;
        if (length - position < 5 || stream[position + 4] != 0xf7 ||
            stream[position] != track || stream[position + 1] != chip->SIDE ||
            stream[position + 3] > 3 || sectors == DSK_MAX_SECTORS) return 0;
        const uint8_t sector = stream[position + 2], code = stream[position + 3];
        if (seen[sector]) return 0;
        seen[sector] = true;
        position += 5;
        while (position < length && stream[position] != 0xfb && stream[position] != 0xf8) {
            if (stream[position] == 0xfe) return 0;
            ++position;
        }
        if (position == length) return 0;
        if (!chip->sfd800.single_density &&
            (position < 3 || memcmp(stream + position - 3, "\xf5\xf5\xf5", 3))) return 0;
        const bool deleted = stream[position++] == 0xf8;
        const unsigned size = 128u << code;
        if (length - position <= size || stream[position + size] != 0xf7 ||
            end + size > TRACK_HEADER + sizeof(chip->format_data)) return 0;
        /* These tokens would alter the on-disk stream in a data field. */
        for (unsigned i = 0; i < size; ++i) {
            const uint8_t data = stream[position + i];
            if (data == 0xf5 || data == 0xf6 || data == 0xf7 ||
                (chip->sfd800.single_density && ((data >= 0xf8 && data <= 0xfc) || data == 0xfe))) return 0;
        }
        uint8_t *descriptor = block + 0x18 + sectors * 8;
        descriptor[0] = track;
        descriptor[1] = chip->SIDE;
        descriptor[2] = sector;
        descriptor[3] = code;
        descriptor[5] = deleted ? 0x40 : 0;
        descriptor[6] = size & 255;
        descriptor[7] = size >> 8;
        memcpy(block + end, stream + position, size);
        end += size;
        position += size + 1;
        ++sectors;
    }
    if (!sectors) return 0;
    memcpy(block, "Track-Info\r\n", 12);
    block[0x10] = track;
    block[0x11] = chip->SIDE;
    block[0x12] = 1;      /* single/double-density data rate */
    block[0x13] = chip->sfd800.single_density ? 1 : 2;
    block[0x14] = block[0x1b];
    block[0x15] = sectors;
    block[0x16] = 0x2a;
    block[0x17] = 0xe5;
    return (end + 255u) & ~255u;
}

bool wd1773_save_track(st_WD279X *chip, uint8_t physical_track)
{
    struct st_FDDrive *drive = current_drive(chip);
    if (!drive || !drive_is_ready(chip) || drive->readonly) return false;
    st_HANDLER *handler = &drive->handler;
    if (handler->type != HANDLER_TYPE_MEMORY) return false;

    st_DSK_SHORT_IMAGE_INFO info = {0};
    const unsigned old_size = handler->spec.memspec.size;
    const uint8_t *old = handler->spec.memspec.ptr;
    if (old_size < TRACK_HEADER || memcmp(old, "EXTENDED CPC DSK", 16) ||
        dsk_read_short_image_info(handler, &info) != EXIT_SUCCESS || chip->SIDE >= info.sides) return false;

    const unsigned slot = physical_track * info.sides + chip->SIDE;
    if (slot >= DSK_MAX_TOTAL_TRACKS || physical_track >= 80) return false;
    uint8_t block[TRACK_HEADER + 6400] = {0};
    const unsigned block_size = read_format(chip, physical_track, block);
    if (!block_size) return false;

    unsigned offset = TRACK_HEADER, image_end = TRACK_HEADER;
    for (unsigned i = 0; i < DSK_MAX_TOTAL_TRACKS; ++i) {
        const unsigned bytes = 256u * info.tsize[i];
        if (i < slot) offset += bytes;
        image_end += bytes;
    }
    const unsigned previous = 256u * info.tsize[slot];
    if (image_end > old_size || offset > old_size || previous > old_size - offset) return false;
    const unsigned size = old_size - previous + block_size;
    uint8_t *next = g_try_malloc(size);
    if (!next) return false;
    memcpy(next, old, offset);
    memcpy(next + offset, block, block_size);
    memcpy(next + offset + block_size, old + offset + previous, old_size - offset - previous);
    const unsigned old_slots = info.tracks * info.sides;
    const unsigned new_slots = (physical_track + 1u) * info.sides;
    if (new_slots > old_slots) memset(next + DSK_TABLE + old_slots, 0, new_slots - old_slots);
    next[DSK_TABLE + slot] = block_size / 256u;
    if (next[0x30] <= physical_track) next[0x30] = physical_track + 1;
    const bool saved = generic_driver_truncate(handler, size) == EXIT_SUCCESS;
    if (saved) {
        memcpy(handler->spec.memspec.ptr, next, size);
        handler->spec.memspec.updated = 1;
        ++handler->spec.memspec.change_count;
        drive->geometry_valid = dsk_get_geometry(handler, &drive->geometry) == EXIT_SUCCESS;
        MEDIA_WRITES_NOTE();
    }
    g_free(next);
    return saved;
}
