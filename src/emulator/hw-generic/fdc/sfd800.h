#ifndef SFD800_H
#define SFD800_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum sfd800_signal {
    SFD800_FDC = 1u, SFD800_DRIVE = 2u, SFD800_SIDE = 4u,
    SFD800_DENSITY = 8u, SFD800_BUS_READ = 16u, SFD800_RESET = 32u
};

typedef struct st_SFD800 {
    uint8_t drive_latch;
    uint8_t side;
    uint8_t single_density;
} st_SFD800;

unsigned sfd800_decode(uint16_t port, bool iorq_n, bool rd_n, bool wr_n, bool reset);
void sfd800_reset(st_SFD800 *board);
void sfd800_latch(st_SFD800 *board, unsigned select, uint8_t bus);
int sfd800_drive(const st_SFD800 *board);
bool sfd800_motor(const st_SFD800 *board);
uint8_t sfd800_data_bus(uint8_t value);

#ifdef __cplusplus
}
#endif
#endif
