#include "rrd_core.h"

#include <string.h>

#define RRD_COUNTER_MASK 0xfffffu
#define RRD_FLASH_MASK (RRD_CHIP_SIZE - 1u)
#define RRD_SECTOR_SIZE 0x10000u
#define RRD_FLASH_OFFSET RRD_SRAM_SIZE
#define RRD_FLASH_UNLOCK_MASK 0x7fffu
#define RRD_FLASH_AA 0x5555u
#define RRD_FLASH_55 0x2aaau

const rrd_config rrd_default_config = {
    .group = 7,
    .options = RRD_ALIAS_A4 | RRD_BACKUP,
    .select = {0, 1, 2, 3}
};

bool rrd_config_valid(const rrd_config *config)
{
    if (config->group > 7 || config->options > 63 ||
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
    if (!state->image) return;
    if (!keep_sram) {
        memset(state->image, 0xff, RRD_SRAM_SIZE);
        state->dirty |= 7u;
    }
    state->counter = 0;
    state->latch = !!(state->config.options & RRD_PRESET_LATCH);
    state->flash_seq = RRD_FLASH_ARRAY;
    state->program_ticks = state->program_error = 0;
    state->erase_ticks = state->erase_window = state->erase_sectors = 0;
    state->erase_chip = state->erase_suspended = state->toggle = 0;
}

static void finish_program(rrd_state *state)
{
    uint8_t *cell = &state->image[RRD_FLASH_OFFSET + state->program_address];
    if ((*cell & state->program_data) != state->program_data) state->program_error = 1;
    if (*cell != (*cell & state->program_data)) state->dirty |= 8u;
    *cell &= (uint8_t)state->program_data;
}

static void finish_erase(rrd_state *state)
{
    for (unsigned sector = 0; sector < 8; ++sector) {
        if (state->erase_sectors & (1u << sector)) {
            memset(state->image + RRD_FLASH_OFFSET + sector * RRD_SECTOR_SIZE, 0xff, RRD_SECTOR_SIZE);
        }
    }
    state->dirty |= 8u;
    state->erase_sectors = state->erase_chip = state->toggle = 0;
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
    const unsigned sector = 1u << (address >> 16);
    const uint8_t data = state->image[RRD_FLASH_OFFSET + address];
    if (state->program_ticks || state->program_error) {
        if (!peek) state->toggle ^= 0x40u;
        return (uint8_t)((data & 0x1fu) | (state->toggle & 0x40u) |
            ((~state->program_data) & 0x80u) | (state->program_error ? 0x20u : 0));
    }
    if (state->erase_sectors && !state->erase_suspended) {
        if (!peek) state->toggle ^= 0x40u;
        return (uint8_t)((data & 0x17u) | (state->toggle & 0x40u) |
            (state->erase_window ? 0u : 8u));
    }
    if (state->erase_suspended && (state->erase_sectors & sector)) {
        return (uint8_t)((data & 0x17u) | 0x88u);
    }
    if (state->flash_seq == RRD_FLASH_ID) {
        switch (address & 0xffu) {
        case 0: return 0x01;
        case 1: return 0xa4;
        case 2: return 0x00; /* No factory-protected sectors in the RAW image. */
        }
    }
    return data;
}

static void flash_write(rrd_state *state, unsigned address, uint8_t data)
{
    const unsigned command_address = address & RRD_FLASH_UNLOCK_MASK;
    if (state->program_ticks) return;
    if (state->erase_sectors && !state->erase_suspended) {
        if (state->erase_window && data == 0x30) {
            state->erase_sectors |= 1u << (address >> 16);
            state->erase_window = RRD_ERASE_WINDOW;
        } else if (!state->erase_chip && data == 0xb0) {
            state->erase_window = 0;
            state->erase_suspended = 1;
        }
        return;
    }
    if (state->flash_seq == RRD_FLASH_PROGRAM_DATA) {
        state->flash_seq = RRD_FLASH_ARRAY;
        if (state->erase_sectors & (1u << (address >> 16))) return;
        state->program_ticks = RRD_PROGRAM_TICKS;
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
        if (command_address == RRD_FLASH_AA && data == 0xaa) next = RRD_FLASH_UNLOCK_1;
        break;
    case RRD_FLASH_UNLOCK_1:
        if (command_address == RRD_FLASH_55 && data == 0x55) next = RRD_FLASH_UNLOCK_2;
        break;
    case RRD_FLASH_UNLOCK_2:
        if (command_address != RRD_FLASH_AA) break;
        if (data == 0xa0) next = RRD_FLASH_PROGRAM_DATA;
        if (data == 0x90 && !state->erase_suspended) next = RRD_FLASH_ID;
        if (data == 0x80 && !state->erase_suspended) next = RRD_FLASH_ERASE_1;
        break;
    case RRD_FLASH_ERASE_1:
        if (command_address == RRD_FLASH_AA && data == 0xaa) next = RRD_FLASH_ERASE_2;
        break;
    case RRD_FLASH_ERASE_2:
        if (command_address == RRD_FLASH_55 && data == 0x55) next = RRD_FLASH_ERASE_3;
        break;
    case RRD_FLASH_ERASE_3:
        if (command_address == RRD_FLASH_AA && data == 0x10) {
            state->erase_sectors = 0xff;
            state->erase_chip = 1;
            state->erase_ticks = RRD_ERASE_CHIP_TICKS;
        } else if (data == 0x30) {
            state->erase_sectors = 1u << (address >> 16);
            state->erase_ticks = RRD_ERASE_SECTOR_TICKS;
            state->erase_window = RRD_ERASE_WINDOW;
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
