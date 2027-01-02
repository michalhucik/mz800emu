#ifndef RRD_H
#define RRD_H

#include "rrd_core.h"

#ifdef __cplusplus
extern "C" {
#endif

enum rrd_action {
    RRD_ENABLE, RRD_DISABLE, RRD_MOUNT, RRD_CREATE, RRD_SAVE, RRD_IMPORT,
    RRD_EXPORT, RRD_PROTECT, RRD_DISCARD, RRD_CONFIGURE, RRD_POWER_CYCLE, RRD_SET_FLASH_TYPE
};

enum rrd_slice { RRD_IC10, RRD_IC11, RRD_IC12, RRD_IC13, RRD_SRAM, RRD_FULL };

extern rrd_state g_rrd;
extern const char *rrd_path(void);
extern bool rrd_discard_mode(void);
extern bool rrd_has_unsaved(void);
extern bool rrd_flush(void);
extern const char *rrd_rescue_path(void);
extern uint32_t rrd_change_count(void);
extern void rrd_init(void);
extern void rrd_exit(void);
extern bool rrd_prepare_switch(void);
extern void rrd_finish_switch(void);
extern void rrd_tick(void);
extern void rrd_write(uint16_t port, uint8_t value);
extern void rrd_register_snapshot(void);
extern void rrd_snapshot_keep_binding(bool keep);
extern bool rrd_owns_port(uint16_t port, bool write);
extern const char *rrd_conflicting_device(void);
extern unsigned rrd_pack_mapping(const rrd_config *config);
extern int rrd_configure(unsigned group, unsigned options, unsigned mapping);
extern int rrd_set_enabled(bool enabled);
extern void rrd_set_protection(bool enabled);
extern int rrd_flash_type_for_key(const char *key);
extern int rrd_set_flash_type(unsigned type);
extern int rrd_mount_path(const char *path, int protect);
extern int rrd_eject(void);
extern uint32_t rrd_request(enum rrd_action action, const char *path, int value);
extern uint32_t rrd_request_config(const rrd_config *config);

#ifdef __cplusplus
}
#endif
#endif
