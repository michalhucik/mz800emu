#include "rrd_core.h"

#include <string.h>

#define RRD_COUNTER_MASK 0xfffffu
#define RRD_FLASH_MASK (RRD_CHIP_SIZE - 1u)
#define RRD_FLASH_OFFSET RRD_SRAM_SIZE

/* Delays use the nominal MZ-800 CPU clock, independent of host speed. */
const rrd_flash_profile rrd_flash_profiles[RRD_FLASH_TYPE_COUNT] = {
    [RRD_FLASH_AMD] = {"am29f040", "AMD", "Am29F040", 0x01, 0xa4, 65536,
        0x7fff, 0x5555, 0x2aaa, RRD_PROGRAM_TICKS, RRD_ERASE_SECTOR_TICKS,
        RRD_ERASE_CHIP_TICKS, RRD_ERASE_WINDOW, true, true},
    [RRD_FLASH_MACRONIX] = {"mx29f040", "Macronix", "MX29F040", 0xc2, 0xa4, 65536,
        0x7ff, 0x555, 0x2aa, 25, 4610964, 14187580, 107, true, true},
    [RRD_FLASH_SST] = {"sst39sf040", "SST", "SST39SF040", 0xbf, 0xb7, 4096,
        0x7fff, 0x5555, 0x2aaa, 50, 63844, 248283, 0, false, false},
};

static const rrd_flash_profile *profile(const rrd_state *state)
{
    return &rrd_flash_profiles[state->config.flash_type];
}

bool rrd_erasing(const rrd_state *state)
{
    return state->erase_ticks != 0;
}

static bool sector_selected(const rrd_state *state, unsigned sector)
{
    return (state->erase_sectors[sector / 32] & (UINT32_C(1) << (sector % 32))) != 0;
}

static void select_sector(rrd_state *state, unsigned sector)
{
    state->erase_sectors[sector / 32] |= UINT32_C(1) << (sector % 32);
}

unsigned rrd_sram_capacity(const rrd_config *config)
{
    unsigned capacity = 0;
    for (unsigned i = 0; i < 3; ++i)
        if (config->select[i] < 4) capacity += RRD_CHIP_SIZE;
    return capacity;
}

const rrd_config rrd_default_config = {
    .group = 7,
    .options = RRD_ALIAS_A4 | RRD_BACKUP,
    .select = {0, 1, 2, 3}
};

bool rrd_config_valid(const rrd_config *config)
{
    if (config->group > 7 || config->options > 63 || config->flash_type >= RRD_FLASH_TYPE_COUNT ||
        (config->options & (RRD_PRESET_LATCH | RRD_CLEAR_LATCH)) ==
        (RRD_PRESET_LATCH | RRD_CLEAR_LATCH)) return false;
    unsigned used = 0;
    for (unsigned chip = 0; chip < 4; ++chip) {
        const unsigned output = config->select[chip];
        if (output == 4) continue;
        if (output > 3 || (used & (1u << output))) return false;
        used |= 1u << output;
    }
    return true;
}

enum rrd_operation rrd_decode(const rrd_config *config, uint16_t port, bool iorq, bool m1, bool write)
{
    /* IC8: A2 low, A3 high, A4U low; Y0–Y7 from A7–A5. */
    const unsigned mask = (config->options & RRD_ALIAS_A4) ? 0xecu : 0xfcu;
    if (!iorq || m1 || (port & mask) != ((config->group << 5) | 8u)) return RRD_NONE;
    /* IC6's third select input is WR#, not RD#. */
    static const enum rrd_operation operations[8] = {
        RRD_LOAD_PAGE, RRD_LOAD_HIGH, RRD_WRITE, RRD_LOAD_LOW,
        RRD_CLEAR_COUNTER, RRD_READ, RRD_READ, RRD_SELECTED_IDLE
    };
    return operations[(port & 3u) | (write ? 0u : 4u)];
}

int rrd_chip(const rrd_state *state)
{
    const unsigned page = state->latch ^ !!(state->config.options & RRD_INVERT_LATCH);
    const unsigned output = (page << 1) | (state->counter >> 19);
    for (int chip = 0; chip < 4; ++chip) {
        if (state->config.select[chip] == output) return chip;
    }
    return -1;
}

void rrd_power_on(rrd_state *state, bool keep_sram)
{
    if (state->image && !keep_sram) {
        memset(state->image, 0xff, RRD_SRAM_SIZE);
        state->dirty |= 7u;
    }
    state->counter = 0;
    state->latch = !!(state->config.options & RRD_PRESET_LATCH);
    rrd_flash_reset(state);
}

void rrd_flash_reset(rrd_state *state)
{
    state->flash_seq = RRD_FLASH_ARRAY;
    state->program_ticks = state->program_error = 0;
    state->erase_ticks = state->erase_window = 0;
    memset(state->erase_sectors, 0, sizeof(state->erase_sectors));
    state->erase_chip = state->erase_suspended = state->toggle = 0;
}

static void finish_program(rrd_state *state)
{
    uint8_t *cell = &state->image[RRD_FLASH_OFFSET + state->program_address];
    if (profile(state)->dq5 && (*cell & state->program_data) != state->program_data) state->program_error = 1;
    if (*cell != (*cell & state->program_data)) state->dirty |= 8u;
    *cell &= (uint8_t)state->program_data;
}

static void finish_erase(rrd_state *state)
{
    const unsigned size = profile(state)->sector_size;
    for (unsigned sector = 0; sector < RRD_CHIP_SIZE / size; ++sector) {
        if (state->erase_chip || sector_selected(state, sector)) {
            memset(state->image + RRD_FLASH_OFFSET + sector * size, 0xff, size);
        }
    }
    state->dirty |= 8u;
    memset(state->erase_sectors, 0, sizeof(state->erase_sectors));
    state->erase_chip = state->toggle = 0;
}

void rrd_advance(rrd_state *state, unsigned ticks)
{
    if (!state->image || !ticks) return;
    if (state->program_ticks) {
        if (ticks >= state->program_ticks) {
            state->program_ticks = 0;
            finish_program(state);
        } else state->program_ticks -= ticks;
    }
    if (state->erase_suspended) return;
    if (state->erase_window) {
        if (ticks < state->erase_window) {
            state->erase_window -= ticks;
            return;
        }
        ticks -= state->erase_window;
        state->erase_window = 0;
    }
    if (state->erase_ticks) {
        if (ticks >= state->erase_ticks) {
            state->erase_ticks = 0;
            finish_erase(state);
        } else state->erase_ticks -= ticks;
    }
}

static uint8_t flash_read(rrd_state *state, unsigned address, bool peek)
{
    const rrd_flash_profile *flash = profile(state);
    const unsigned sector = address / flash->sector_size;
    const uint8_t data = state->image[RRD_FLASH_OFFSET + address];
    if (state->program_ticks || state->program_error) {
        if (!peek) state->toggle ^= 0x40u;
        return (uint8_t)((data & (flash->dq5 ? 0x1fu : 0x3fu)) | (state->toggle & 0x40u) |
            ((~state->program_data) & 0x80u) | (state->program_error ? 0x20u : 0));
    }
    if (rrd_erasing(state) && !state->erase_suspended) {
        if (!peek) state->toggle ^= 0x40u;
        if (!flash->dq5) return (uint8_t)((data & 0x3fu) | state->toggle);
        return (uint8_t)((data & 0x17u) | (state->toggle & 0x40u) |
            (state->erase_window ? 0u : 8u));
    }
    if (state->erase_suspended && sector_selected(state, sector)) {
        return (uint8_t)((data & 0x17u) | 0x88u);
    }
    if (state->flash_seq == RRD_FLASH_ID) {
        switch (flash->dq5 ? address & 3u : address) {
        case 0: return (uint8_t)flash->manufacturer_id;
        case 1: return (uint8_t)flash->device_id;
        case 2: if (flash->dq5) return 0; /* RAW has no factory protection flags. */
                break;
        }
    }
    return data;
}

static void flash_write(rrd_state *state, unsigned address, uint8_t data)
{
    const rrd_flash_profile *flash = profile(state);
    const unsigned command_address = address & flash->unlock_mask;
    const unsigned sector = address / flash->sector_size;
    if (state->program_ticks) return;
    if (rrd_erasing(state) && !state->erase_suspended) {
        if (state->erase_window && data == 0x30) {
            select_sector(state, sector);
            state->erase_window = flash->erase_window;
        } else if (flash->suspend && !state->erase_chip && data == 0xb0) {
            state->erase_window = 0;
            state->erase_suspended = 1;
        }
        return;
    }
    if (state->flash_seq == RRD_FLASH_PROGRAM_DATA) {
        state->flash_seq = RRD_FLASH_ARRAY;
        if (sector_selected(state, sector)) return;
        state->program_ticks = flash->program_ticks;
        state->program_address = address;
        state->program_data = data;
        state->toggle = 0;
        return;
    }
    if (data == 0xf0) {
        state->flash_seq = RRD_FLASH_ARRAY;
        state->program_error = 0;
        return;
    }
    if (state->program_error || state->flash_seq == RRD_FLASH_ID) return;
    if (state->erase_suspended && data == 0x30 && state->flash_seq == RRD_FLASH_ARRAY) {
        state->erase_suspended = 0;
        return;
    }
    unsigned next = RRD_FLASH_ARRAY;
    switch (state->flash_seq) {
    case RRD_FLASH_ARRAY:
        if (command_address == flash->unlock_aa && data == 0xaa) next = RRD_FLASH_UNLOCK_1;
        break;
    case RRD_FLASH_UNLOCK_1:
        if (command_address == flash->unlock_55 && data == 0x55) next = RRD_FLASH_UNLOCK_2;
        break;
    case RRD_FLASH_UNLOCK_2:
        if (command_address != flash->unlock_aa) break;
        if (data == 0xa0) next = RRD_FLASH_PROGRAM_DATA;
        if (data == 0x90 && !state->erase_suspended) next = RRD_FLASH_ID;
        if (data == 0x80 && !state->erase_suspended) next = RRD_FLASH_ERASE_1;
        break;
    case RRD_FLASH_ERASE_1:
        if (command_address == flash->unlock_aa && data == 0xaa) next = RRD_FLASH_ERASE_2;
        break;
    case RRD_FLASH_ERASE_2:
        if (command_address == flash->unlock_55 && data == 0x55) next = RRD_FLASH_ERASE_3;
        break;
    case RRD_FLASH_ERASE_3:
        if (command_address == flash->unlock_aa && data == 0x10) {
            state->toggle = 0;
            state->erase_chip = 1;
            state->erase_ticks = flash->chip_ticks;
        } else if (data == 0x30) {
            state->toggle = 0;
            select_sector(state, sector);
            state->erase_ticks = flash->sector_ticks;
            state->erase_window = flash->erase_window;
        }
        break;
    }
    state->flash_seq = next;
}

static void increment(rrd_state *state)
{
    /* IC9.1 Q# rising after the data cycle clocks the 74LS193 chain. */
    const unsigned mask = (state->config.options & RRD_CASCADE) ? RRD_COUNTER_MASK : 0xffffu;
    state->counter = (state->counter & ~mask) | ((state->counter + 1u) & mask);
}

bool rrd_port_read(rrd_state *state, uint16_t port, bool peek, uint8_t *value)
{
    if (!state->image) return false;
    switch (rrd_decode(&state->config, port, true, false, false)) {
    case RRD_CLEAR_COUNTER:
        if (!peek) state->counter = 0;
        return false;
    case RRD_READ: {
        const int chip = rrd_chip(state);
        const unsigned address = state->counter & RRD_FLASH_MASK;
        if (chip >= 0) {
            *value = chip == 3 ? flash_read(state, address, peek)
                              : state->image[(unsigned)chip * RRD_CHIP_SIZE + address];
        }
        if (!peek) increment(state);
        return chip >= 0;
    }
    default:
        return false;
    }
}

bool rrd_port_write(rrd_state *state, uint16_t port, uint8_t value)
{
    if (!state->image) return false;
    switch (rrd_decode(&state->config, port, true, false, true)) {
    case RRD_LOAD_PAGE:
        if (!(state->config.options & (RRD_PRESET_LATCH | RRD_CLEAR_LATCH))) state->latch = value & 1u;
        return true;
    case RRD_LOAD_HIGH:
        state->counter = (state->counter & 0xffffu) | ((unsigned)(value & 15u) << 16);
        return true;
    case RRD_LOAD_LOW:
        state->counter = (state->counter & 0xf0000u) | (port & 0xff00u) | value;
        return true;
    case RRD_WRITE: {
        const int chip = rrd_chip(state);
        const unsigned address = state->counter & RRD_FLASH_MASK;
        if (chip == 3 && !state->readonly) flash_write(state, address, value);
        if (chip >= 0 && chip < 3 && !state->readonly) {
            uint8_t *cell = &state->image[(unsigned)chip * RRD_CHIP_SIZE + address];
            if (*cell != value) {
                *cell = value;
                state->dirty |= 1u << chip;
            }
        }
        increment(state);
        return true;
    }
    default:
        return false;
    }
}
