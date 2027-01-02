#ifndef RRD_CORE_H
#define RRD_CORE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RRD_CHIP_SIZE (512u * 1024u)
#define RRD_SRAM_SIZE (3u * RRD_CHIP_SIZE)
#define RRD_IMAGE_SIZE (4u * RRD_CHIP_SIZE)
#define RRD_PROGRAM_TICKS 25u
#define RRD_ERASE_WINDOW 178u
#define RRD_ERASE_SECTOR_TICKS 3546895u
#define RRD_ERASE_CHIP_TICKS (8u * RRD_ERASE_SECTOR_TICKS)

enum rrd_option {
    RRD_ALIAS_A4 = 1u << 0,
    RRD_PRESET_LATCH = 1u << 1,
    RRD_INVERT_LATCH = 1u << 2,
    RRD_CASCADE = 1u << 3,
    RRD_CLEAR_LATCH = 1u << 4,
    RRD_BACKUP = 1u << 5
};

enum rrd_operation {
    RRD_NONE, RRD_LOAD_PAGE, RRD_LOAD_HIGH, RRD_WRITE, RRD_LOAD_LOW,
    RRD_CLEAR_COUNTER, RRD_READ, RRD_SELECTED_IDLE
};

enum rrd_flash_sequence {
    RRD_FLASH_ARRAY, RRD_FLASH_UNLOCK_1, RRD_FLASH_UNLOCK_2, RRD_FLASH_ID,
    RRD_FLASH_PROGRAM_DATA, RRD_FLASH_ERASE_1, RRD_FLASH_ERASE_2, RRD_FLASH_ERASE_3
};

enum rrd_flash_type { RRD_FLASH_AMD, RRD_FLASH_MACRONIX, RRD_FLASH_SST, RRD_FLASH_TYPE_COUNT };
enum { RRD_ERASE_WORDS = 4 };

typedef struct rrd_flash_profile {
    const char *key, *manufacturer, *model;
    unsigned manufacturer_id, device_id, sector_size;
    unsigned unlock_mask, unlock_aa, unlock_55;
    unsigned program_ticks, sector_ticks, chip_ticks, erase_window;
    bool suspend, dq5;
} rrd_flash_profile;

typedef struct rrd_config {
    unsigned group;       /* JP3, IC8 output Y0–Y7 */
    unsigned options;
    unsigned select[4];   /* JP4–JP7, IC14 outputs Y0–Y3; 4 = no shunt */
    unsigned flash_type;
} rrd_config;

typedef struct rrd_state {
    rrd_config config;
    uint8_t *image;
    unsigned counter;     /* IC1–IC5, 20 bits */
    unsigned latch;       /* IC9.2 Q */
    unsigned dirty;       /* Physical chip bitmask */
    bool readonly;
    unsigned flash_seq;
    unsigned program_ticks, program_address, program_data, program_error;
    unsigned erase_ticks, erase_window, erase_chip, erase_suspended;
    uint32_t erase_sectors[RRD_ERASE_WORDS];
    unsigned toggle;
} rrd_state;

extern const rrd_config rrd_default_config;
extern const rrd_flash_profile rrd_flash_profiles[RRD_FLASH_TYPE_COUNT];
bool rrd_erasing(const rrd_state *state);
void rrd_flash_reset(rrd_state *state);
unsigned rrd_sram_capacity(const rrd_config *config);
bool rrd_config_valid(const rrd_config *config);
enum rrd_operation rrd_decode(const rrd_config *config, uint16_t port, bool iorq, bool m1, bool write);
int rrd_chip(const rrd_state *state);
void rrd_power_on(rrd_state *state, bool keep_sram);
void rrd_advance(rrd_state *state, unsigned ticks);
bool rrd_port_read(rrd_state *state, uint16_t port, bool peek, uint8_t *value);
bool rrd_port_write(rrd_state *state, uint16_t port, uint8_t value);

#ifdef __cplusplus
}
#endif
#endif
