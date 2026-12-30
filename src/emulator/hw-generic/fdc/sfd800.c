#include "sfd800.h"

unsigned sfd800_decode(uint16_t port, bool iorq_n, bool rd_n, bool wr_n, bool reset)
{
    unsigned signals = reset ? SFD800_RESET : 0;
    const unsigned address = port & 0xffu;
    if (iorq_n || address < 0xd8 || address > 0xde) return signals;

    if (address < 0xdc) signals |= SFD800_FDC;
    else if (!wr_n) signals |= SFD800_DRIVE << (address - 0xdc);
    if (!rd_n) signals |= SFD800_BUS_READ;
    return signals;
}

void sfd800_reset(st_SFD800 *board)
{
    board->drive_latch = 0;
    board->side = 0;
    board->single_density = 0;
}

void sfd800_latch(st_SFD800 *board, unsigned select, uint8_t bus)
{
    /* U10 sees the Z80 bus, while the U5/U6 D pins see inverted ID0.
     * The latch clock rises as each active-low GAL select is released. */
    switch (select) {
    case SFD800_DRIVE: board->drive_latch = bus & 0x87u; break;
    case SFD800_SIDE: board->side = bus & 1u; break;
    case SFD800_DENSITY: board->single_density = bus & 1u; break;
    }
}

int sfd800_drive(const st_SFD800 *board)
{
    return board->drive_latch & 4u ? board->drive_latch & 3u : -1;
}

bool sfd800_motor(const st_SFD800 *board)
{
    return (board->drive_latch & 0x80u) != 0;
}

uint8_t sfd800_data_bus(uint8_t value)
{
    return (uint8_t)~value;
}
