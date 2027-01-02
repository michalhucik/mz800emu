/* WD1773 command and transfer timing for SFD800. */
#include "wd279x_internal.h"
#include "fdc.h"
#include "libs/dsk/dsk_tools.h"
#include "media_writes.h"

#include <stdlib.h>
#include <string.h>

#define WD1773_REV_US 200000u
#define WD1773_INDEX_US 4000u

static unsigned wd1773_byte_us(const st_WD279X *chip)
{
    return chip->sfd800.single_density ? 64 : 32;
}

static unsigned wd1773_phase(const st_WD279X *chip)
{
    return chip->time_us % WD1773_REV_US;
}

static void wd1773_complete(st_WD279X *chip, uint8_t status)
{
    chip->timed_stage = WD1773_IDLE;
    chip->regSTATUS = status;
    chip->intrq_active = 1;
    chip->data_counter = 0;
}

static int wd1773_physical_track(const st_WD279X *chip)
{
    const int drive = sfd800_drive(&chip->sfd800);
    return drive < 0 ? 0 : chip->head_track[drive];
}

static void wd1773_schedule_step(st_WD279X *chip)
{
    static const unsigned step_us[] = {6000, 12000, 20000, 30000};
    const unsigned kind = chip->regCOMMAND >> 4;
    const int drive = sfd800_drive(&chip->sfd800);
    const int next = wd1773_physical_track(chip) + chip->direction_latch;
    /* The pulse precedes the BUSY delay. Force Interrupt cannot undo it. */
    if (drive >= 0 && next >= 0 && next <= 255)
        chip->head_track[drive] = (uint8_t)next;
    if (kind == 0 && next <= 0) chip->regTRACK = 0;
    else if (kind <= 1 || (chip->regCOMMAND & 0x10))
        chip->regTRACK = next < 0 && drive >= 0 ? 0 : (uint8_t)(chip->regTRACK + chip->direction_latch);
    --chip->steps_remaining;
    chip->deadline_us += step_us[chip->regCOMMAND & 3];
    if (!chip->steps_remaining && (chip->regCOMMAND & 4)) chip->deadline_us += 30000u;
}

static bool wd1773_track_info(st_WD279X *chip, st_DSK_SHORT_TRACK_INFO *info)
{
    struct st_FDDrive *drive = current_drive(chip);
    if (!drive_is_ready(chip)) return false;
    const uint8_t track = compute_abstrack(drive, (uint8_t)wd1773_physical_track(chip), chip->SIDE);
    if (track == 0xff || dsk_read_short_track_info(&drive->handler, NULL, track, info) != EXIT_SUCCESS)
        return false;
    /* A zero recording mode in a CPC DSK header is unspecified. */
    uint8_t mode = 0;
    st_DSK_SHORT_IMAGE_INFO image;
    if (dsk_read_short_image_info(&drive->handler, &image) != EXIT_SUCCESS) return false;
    const uint32_t offset = dsk_image_track_offset(&image, track);
    if (!offset) return false;
    if (dsk_read_on_offset(&drive->handler, offset + 0x13, &mode, 1) != EXIT_SUCCESS) return false;
    return mode == 0 || mode == (chip->sfd800.single_density ? 1 : 2);
}

static uint32_t wd1773_sector_id(st_WD279X *chip, st_DSK_SECTOR_INFO *id)
{
    struct st_FDDrive *drive = current_drive(chip);
    if (!drive) return 0;
    const uint8_t slot = compute_abstrack(drive, (uint8_t)wd1773_physical_track(chip), chip->SIDE);
    st_DSK_SHORT_IMAGE_INFO image;
    st_DSK_TRACK_HEADER_INFO track;
    if (slot == 0xff || dsk_read_short_image_info(&drive->handler, &image) != EXIT_SUCCESS ||
        dsk_tools_read_track_header_info(&drive->handler, slot, &track) != EXIT_SUCCESS) return 0;
    const uint32_t offset = dsk_image_track_offset(&image, slot);
    if (!offset) return 0;
    for (unsigned i = 0; i < track.sectors; ++i) {
        const st_DSK_SECTOR_INFO *field = &track.sinfo[i];
        if (field->sector != chip->regSECTOR) continue;
        if (field->track != chip->regTRACK ||
            ((chip->regCOMMAND & 2) && field->side != ((chip->regCOMMAND >> 3) & 1))) return 0;
        *id = *field;
        return offset + 0x18 + i * 8;
    }
    return 0;
}

static bool wd1773_prepare_sector(st_WD279X *chip, bool write)
{
    struct st_FDDrive *drive = current_drive(chip);
    uint8_t slot = compute_abstrack(drive, (uint8_t)wd1773_physical_track(chip), chip->SIDE);
    uint32_t offset;
    uint16_t size;
    if (slot == 0xff ||
        dsk_read_short_sector_info(&drive->handler, NULL, NULL, slot, chip->regSECTOR,
                                   &offset, &size) != EXIT_SUCCESS ||
        !size || size > sizeof(chip->buffer))
        return false;
    if (!write) {
        if (dsk_rw_sector(&drive->handler, DSK_RWOP_READ, NULL, NULL, slot,
                          chip->regSECTOR, chip->buffer) != EXIT_SUCCESS)
            return false;
        chip->positioned_sector = chip->regSECTOR;
        chip->next_id_pos = 0;
    }
    chip->current_sector_size = chip->data_counter = size;
    chip->buffer_pos = 0;
    return true;
}

static bool wd1773_prepare_address(st_WD279X *chip)
{
    struct st_FDDrive *drive = current_drive(chip);
    uint8_t slot = compute_abstrack(drive, (uint8_t)wd1773_physical_track(chip), chip->SIDE);
    st_DSK_TRACK_HEADER_INFO info;
    if (slot == 0xff ||
        dsk_tools_read_track_header_info(&drive->handler, slot, &info) != EXIT_SUCCESS ||
        !info.sectors || info.sectors > DSK_MAX_SECTORS)
        return false;

    uint8_t index = next_id_field_index(chip, &info);
    const st_DSK_SECTOR_INFO *id = &info.sinfo[index];
    chip->buffer[0] = id->track;
    chip->buffer[1] = id->side;
    chip->buffer[2] = id->sector;
    chip->buffer[3] = id->ssize ? id->ssize : info.ssize;
    uint16_t crc = wd1773_field_crc(chip->sfd800.single_density, 0xfe, chip->buffer, 4);
    chip->buffer[4] = crc >> 8;
    chip->buffer[5] = crc & 0xff;
    chip->regSECTOR = id->track;
    chip->positioned_sector = id->sector;
    chip->next_id_pos = (uint8_t)((index + 1) % info.sectors + 1);
    chip->current_sector_size = chip->data_counter = 6;
    return true;
}

static unsigned wd1773_search_delay(st_WD279X *chip, uint8_t command)
{
    st_DSK_SHORT_TRACK_INFO info;
    if ((command & 0xe0u) == 0xe0u) return WD1773_REV_US - wd1773_phase(chip);
    if (wd1773_track_info(chip, &info) && info.sectors) {
        const unsigned width = WD1773_REV_US / info.sectors;
        const unsigned phase = wd1773_phase(chip);
        if ((command & 0xf0u) == 0xc0u) return width - phase % width;
        for (unsigned i = 0; i < info.sectors; ++i) {
            if (info.sinfo[i] == chip->regSECTOR)
                return (i * width + WD1773_REV_US - phase) % WD1773_REV_US + 600u;
        }
    }
    return 5 * WD1773_REV_US;
}

static void wd1773_start(st_WD279X *chip, uint8_t command)
{
    if ((command & 0xf0u) == 0xd0u) {
        if (!(chip->regSTATUS & WDST_BUSY)) chip->status_mode = WD279X_STATUS_MODE_TYPE_I;
        chip->regCOMMAND = command;
        chip->force_mask = command & 15;
        uint8_t status = chip->regSTATUS & (uint8_t)~(WDST_BUSY | WDST_T2_DRQ);
        if (chip->timed_stage == WD1773_SECTOR_CRC) status &= (uint8_t)~WDST_T2_CRC_ERR;
        wd1773_complete(chip, status);
        chip->intrq_active = !!(command & 8);
        return;
    }
    if (chip->regSTATUS & WDST_BUSY) return;
    chip->force_mask = chip->intrq_active = 0;
    chip->regCOMMAND = command;
    chip->regSTATUS = WDST_BUSY;
    chip->data_counter = chip->buffer_pos = 0;
    chip->pending_busy_status = chip->pending_drq = chip->pending_rnf_end = 0;

    if (command < 0x80) {
        const unsigned kind = command >> 4;
        const int physical = wd1773_physical_track(chip);
        unsigned steps = 1;
        if (kind == 0) {
            chip->direction_latch = -1;
            steps = (unsigned)physical;
            chip->regTRACK = steps ? 0xff : 0;
        } else if (kind == 1) {
            const int delta = (int)chip->regDATA - chip->regTRACK;
            steps = (unsigned)abs(delta);
            if (delta) chip->direction_latch = delta > 0 ? 1 : -1;
        } else {
            if (kind == 4 || kind == 5) chip->direction_latch = 1;
            if (kind == 6 || kind == 7) chip->direction_latch = -1;
        }
        chip->steps_remaining = (uint8_t)steps;
        chip->deadline_us = chip->time_us;
        if (steps) wd1773_schedule_step(chip);
        else if (command & 4) chip->deadline_us += 30000u;
        chip->status_mode = WD279X_STATUS_MODE_TYPE_I;
        chip->timed_stage = WD1773_STEP;
        return;
    }

    chip->status_mode = WD279X_STATUS_MODE_TYPE_II_III;
    if (!drive_is_ready(chip)) {
        wd1773_complete(chip, WDST_NOT_READY);
        return;
    }
    const unsigned kind = command >> 4;
    if ((kind == 0xa || kind == 0xb || kind == 0xf) && current_drive(chip)->readonly) {
        wd1773_complete(chip, WDST_T2_WP);
        return;
    }
    chip->timed_stage = WD1773_SEARCH;
    chip->deadline_us = chip->time_us + wd1773_search_delay(chip, command) +
                        ((command & 4) ? 30000u : 0u);
}

static void wd1773_found_field(st_WD279X *chip)
{
    if (!drive_is_ready(chip)) {
        wd1773_complete(chip, WDST_NOT_READY);
        return;
    }
    const uint8_t command = chip->regCOMMAND;
    st_DSK_SHORT_TRACK_INFO info;
    if ((command & 0xf0u) == 0xf0u) {
        /* SFD800 uses an entire index-to-index stream. The sector-image
         * formatter must validate it before changing the backing medium. */
        chip->timed_stage = WD1773_FORMAT;
        chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
        chip->format_limit = chip->deadline_us + WD1773_REV_US;
        chip->deadline_us += wd1773_byte_us(chip);
        return;
    }
    if (!wd1773_track_info(chip, &info) ||
        ((command & 0xc0u) == 0x80u && chip->regTRACK != wd1773_physical_track(chip))) {
        wd1773_complete(chip, WDST_T2_RNF);
        return;
    }
    if ((command & 0xf0u) == 0xe0u) {
        chip->data_counter = (uint16_t)wd1773_read_track(chip, (uint8_t)wd1773_physical_track(chip));
        if (!chip->data_counter) {
            wd1773_complete(chip, WDST_T2_RNF);
            return;
        }
        chip->timed_stage = WD1773_STREAM;
        chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
        chip->deadline_us += wd1773_byte_us(chip);
        return;
    }
    st_DSK_SECTOR_INFO id = {0};
    if ((command & 0xc0u) == 0x80u && !wd1773_sector_id(chip, &id)) {
        wd1773_complete(chip, WDST_T2_RNF);
        return;
    }
    const uint8_t physical = (uint8_t)wd1773_physical_track(chip);
    if (chip->positioned_track != physical || chip->positioned_side != chip->SIDE) {
        chip->positioned_track = physical;
        chip->positioned_side = chip->SIDE;
        chip->positioned_sector = chip->next_id_pos = 0;
    }
    memset(&chip->buffer[WD279X_BUFFER_BASE_SIZE], 0,
           sizeof(chip->buffer) - WD279X_BUFFER_BASE_SIZE);
    const bool address = (command & 0xf0u) == 0xc0u;
    const bool write = (command & 0xe0u) == 0xa0u;
    if (write && current_drive(chip)->readonly) {
        wd1773_complete(chip, WDST_T2_WP);
        return;
    }
    if (!(address ? wd1773_prepare_address(chip) : wd1773_prepare_sector(chip, write))) {
        wd1773_complete(chip, WDST_T2_RNF);
        return;
    }
    chip->multiblock_rw = !address && (command & 0x10);
    chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
    if ((command & 0xe0u) == 0x80u && (id.fdc_sts2 & 0x40)) chip->regSTATUS |= WDST_T2_RTYPE;
    chip->timed_stage = WD1773_STREAM;
    chip->deadline_us += wd1773_byte_us(chip);
}

static void wd1773_format_byte(st_WD279X *chip, uint8_t value)
{
    if (chip->buffer_pos >= sizeof(chip->format_data)) {
        wd1773_complete(chip, WDST_T2_RTYPE);
        return;
    }
    chip->format_data[chip->buffer_pos++] = value;
    chip->regSTATUS &= (uint8_t)~WDST_T2_DRQ;
    if (value == 0xf7) chip->deadline_us += wd1773_byte_us(chip);
}

static void wd1773_finish_format(st_WD279X *chip)
{
    const bool saved = !(chip->regSTATUS & WDST_T2_LOST_DATA) &&
        wd1773_save_track(chip, (uint8_t)wd1773_physical_track(chip));
    wd1773_complete(chip, (chip->regSTATUS & WDST_T2_LOST_DATA) | (saved ? 0 : WDST_T2_RTYPE));
}

static void wd1773_prepare_next_sector(st_WD279X *chip, bool write)
{
    /* A snapshot can capture this transition during the read CRC interval.
     * Keep the existing serialized flags and preloaded sector buffer. */
    ++chip->regSECTOR;
    if (wd1773_prepare_sector(chip, write)) {
        chip->pending_drq = 1;
    } else {
        --chip->regSECTOR;
        chip->pending_rnf_end = 1;
    }
}

static void wd1773_finish_sector(st_WD279X *chip, bool write)
{
    const uint8_t status = chip->regSTATUS;
    if (status & (write ? WDST_T2_RTYPE : WDST_T2_CRC_ERR)) {
        wd1773_complete(chip, status & (uint8_t)~WDST_BUSY);
    } else if (chip->pending_rnf_end) {
        chip->pending_rnf_end = 0;
        chip->intrq_active = 0;
        chip->timed_stage = WD1773_RNF;
        chip->regSTATUS = WDST_BUSY | (status & WDST_T2_LOST_DATA);
        chip->deadline_us += 5 * WD1773_REV_US;
    } else if (chip->pending_drq) {
        chip->pending_drq = 0;
        st_DSK_SECTOR_INFO id;
        if (!wd1773_sector_id(chip, &id)) {
            chip->timed_stage = WD1773_RNF;
            chip->deadline_us += 5 * WD1773_REV_US;
        } else {
            chip->timed_stage = WD1773_STREAM;
            chip->regSTATUS &= (uint8_t)~WDST_T2_RTYPE;
            if (!write && (id.fdc_sts2 & 0x40)) chip->regSTATUS |= WDST_T2_RTYPE;
            chip->deadline_us += wd1773_search_delay(chip, chip->regCOMMAND);
        }
    } else if (!(status & WDST_BUSY) || chip->timed_stage == WD1773_SECTOR_CRC) {
        wd1773_complete(chip, status & (uint8_t)~WDST_BUSY);
    }
}

static void wd1773_consume(st_WD279X *chip, bool write, uint8_t *value)
{
    const unsigned kind = chip->regCOMMAND >> 4;
    const bool writing = kind == 0xa || kind == 0xb || kind == 0xf;
    if (writing != write || !(chip->regSTATUS & WDST_T2_DRQ)) return;
    if (chip->timed_stage == WD1773_FORMAT) {
        wd1773_format_byte(chip, *value);
        return;
    }
    if (chip->timed_stage != WD1773_STREAM || !chip->data_counter) return;
    const uint8_t lost = chip->regSTATUS & WDST_T2_LOST_DATA;
    if (kind == 0xe) {
        chip->regDATA = *value = chip->format_data[chip->buffer_pos++];
        chip->regSTATUS &= (uint8_t)~WDST_T2_DRQ;
        if (!--chip->data_counter) wd1773_complete(chip, lost);
        return;
    }
    chip->regSTATUS &= (uint8_t)~WDST_T2_DRQ;
    if (write) chip->buffer[chip->buffer_pos++] = *value;
    else chip->regDATA = *value = chip->buffer[chip->buffer_pos++];
    if (--chip->data_counter) return;
    if (kind == 0xc) {
        wd1773_complete(chip, lost);
        return;
    }

    st_DSK_SECTOR_INFO id;
    const uint32_t descriptor = wd1773_sector_id(chip, &id);
    uint8_t field_status = write ? 0 : chip->regSTATUS & WDST_T2_RTYPE;
    if (write) {
        struct st_FDDrive *drive = current_drive(chip);
        uint8_t slot = compute_abstrack(drive, (uint8_t)wd1773_physical_track(chip), chip->SIDE);
        if (!fdc_write_sector(drive, slot, chip->regSECTOR, chip->buffer)) {
            wd1773_complete(chip, WDST_T2_RNF | lost);
            return;
        }
    }
    if (descriptor && write) {
        const uint8_t statuses[] = {id.fdc_sts1 & (uint8_t)~0x20,
            (id.fdc_sts2 & (uint8_t)~0x60) | ((chip->regCOMMAND & 1) ? 0x40 : 0)};
        if (statuses[0] != id.fdc_sts1 || statuses[1] != id.fdc_sts2) {
            if (dsk_write_on_offset(&current_drive(chip)->handler, descriptor + 4, statuses, sizeof(statuses)) != EXIT_SUCCESS)
                field_status |= WDST_T2_RTYPE;
            else
                MEDIA_WRITES_NOTE();
        }
    } else if (descriptor && !write && ((id.fdc_sts1 | id.fdc_sts2) & 0x20)) {
        field_status |= WDST_T2_CRC_ERR;
    }
    if (chip->multiblock_rw) wd1773_prepare_next_sector(chip, write);
    if (!write) {
        /* The last data DRQ precedes the two on-disk CRC bytes. The
         * deadline already points to the end of the first CRC byte. */
        chip->regSTATUS = (uint8_t)(WDST_BUSY | lost | field_status);
        chip->intrq_active = 0;
        chip->timed_stage = WD1773_SECTOR_CRC;
        chip->deadline_us += wd1773_byte_us(chip);
        return;
    }
    chip->regSTATUS = lost | field_status;
    if (chip->pending_drq || chip->pending_rnf_end) chip->regSTATUS |= WDST_BUSY;
    wd1773_finish_sector(chip, true);
}

void wd1773_advance(st_WD279X *chip, uint32_t now)
{
    const bool ready = drive_is_ready(chip);
    if ((!chip->last_ready && ready && (chip->force_mask & 1u)) ||
        (chip->last_ready && !ready && (chip->force_mask & 2u)) ||
        (ready && (chip->force_mask & 4u) && now / WD1773_REV_US != chip->time_us / WD1773_REV_US))
        chip->intrq_active = 1;
    chip->last_ready = ready;
    chip->time_us = now;
    while (chip->timed_stage && (int32_t)(now - chip->deadline_us) >= 0) {
        if (chip->timed_stage == WD1773_STEP) {
            if (chip->steps_remaining) {
                wd1773_schedule_step(chip);
                continue;
            }
            const unsigned cmd = chip->regCOMMAND;
            st_DSK_SHORT_TRACK_INFO info;
            const bool verify_error = (cmd & 4) &&
                (!wd1773_track_info(chip, &info) || chip->regTRACK != wd1773_physical_track(chip));
            wd1773_complete(chip, verify_error ? WDST_T1_SEEK_ERR : 0);
        } else if (chip->timed_stage == WD1773_SEARCH) {
            wd1773_found_field(chip);
        } else if (chip->timed_stage == WD1773_RNF) {
            wd1773_complete(chip, WDST_T2_RNF | (chip->regSTATUS & WDST_T2_LOST_DATA));
        } else if (chip->timed_stage == WD1773_SECTOR_CRC) {
            if (ready) wd1773_finish_sector(chip, false);
            else wd1773_complete(chip, WDST_NOT_READY);
        } else {
            const uint32_t previous = chip->deadline_us;
            if (!ready) {
                wd1773_complete(chip, WDST_NOT_READY);
                break;
            }
            if (chip->timed_stage == WD1773_FORMAT &&
                (int32_t)(previous - chip->format_limit) >= 0) {
                wd1773_finish_format(chip);
                break;
            }
            if (chip->regSTATUS & WDST_T2_DRQ) {
                const unsigned kind = chip->regCOMMAND >> 4;
                uint8_t zero = 0;
                chip->regSTATUS |= WDST_T2_LOST_DATA;
                if ((kind == 0xa || kind == 0xb || kind == 0xf) && !chip->buffer_pos) {
                    wd1773_complete(chip, WDST_T2_LOST_DATA);
                    break;
                }
                wd1773_consume(chip, kind == 0xa || kind == 0xb || kind == 0xf, &zero);
            }
            if ((chip->timed_stage == WD1773_STREAM || chip->timed_stage == WD1773_FORMAT) &&
                chip->deadline_us == previous) {
                chip->regSTATUS |= WDST_T2_DRQ;
                chip->deadline_us += wd1773_byte_us(chip);
            }
        }
    }
}

uint8_t wd1773_status(st_WD279X *chip)
{
    uint8_t status = chip->regSTATUS & (uint8_t)~WDST_NOT_READY;
    if (chip->timed_stage == WD1773_SECTOR_CRC) status &= (uint8_t)~WDST_T2_CRC_ERR;
    if (!drive_is_ready(chip)) status |= WDST_NOT_READY;
    if (chip->status_mode == WD279X_STATUS_MODE_TYPE_I) {
        status &= (uint8_t)~(WDST_T1_TRACK0 | WDST_T1_INDEX | WDST_T1_WP);
        if (sfd800_drive(&chip->sfd800) >= 0 && !wd1773_physical_track(chip)) status |= WDST_T1_TRACK0;
        if (wd1773_index(chip)) status |= WDST_T1_INDEX;
        const struct st_FDDrive *drive = current_drive(chip);
        if (drive && drive->mounted && drive->readonly) status |= WDST_T1_WP;
    }
    return status;
}

bool wd1773_index(st_WD279X *chip)
{
    return drive_is_ready(chip) && wd1773_phase(chip) < WD1773_INDEX_US;
}

uint8_t wd1773_read(st_WD279X *chip, unsigned port)
{
    switch (port & 3u) {
    case 0:
        if (!(chip->force_mask & 8u)) chip->intrq_active = 0;
        return wd1773_status(chip);
    case 1: return chip->regTRACK;
    case 2: return chip->regSECTOR;
    default: {
        uint8_t value = chip->regDATA;
        wd1773_consume(chip, false, &value);
        return value;
    }
    }
}

void wd1773_write(st_WD279X *chip, unsigned port, uint8_t value)
{
    switch (port & 3u) {
    case 0: wd1773_start(chip, value); break;
    case 1: if (!chip->timed_stage) chip->regTRACK = value; break;
    case 2: if (!chip->timed_stage) chip->regSECTOR = value; break;
    default:
        chip->regDATA = value;
        wd1773_consume(chip, true, &value);
        break;
    }
}

void wd1773_board_write(st_WD279X *chip, unsigned select, uint8_t value)
{
    const st_SFD800 old = chip->sfd800;
    sfd800_latch(&chip->sfd800, select, value);
    chip->MOTOR = chip->sfd800.drive_latch;
    chip->SIDE = chip->sfd800.side;
    chip->DENSITY = chip->sfd800.single_density;
    if (memcmp(&old, &chip->sfd800, sizeof(old))) {
        chip->next_id_pos = 0;
        if (chip->timed_stage) wd1773_complete(chip, drive_is_ready(chip) ? WDST_T2_RNF : WDST_NOT_READY);
    }
    wd1773_advance(chip, chip->time_us);
}

void wd1773_media_removed(st_WD279X *chip, unsigned drive)
{
    if (!chip->wd1773 || sfd800_drive(&chip->sfd800) != (int)drive) return;
    if (chip->timed_stage) wd1773_complete(chip, WDST_NOT_READY);
    wd1773_advance(chip, chip->time_us);
}
