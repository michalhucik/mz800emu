#include "mzarch/mzarch_config.h"

#if MZARCH == 800

#include "rrd.h"
#include "ramdisk.h"

#include <errno.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>

#include "baseui/baseui.h"
#include "cfgmain.h"
#include "device_request.h"
#include "hw-generic/fdc/fdc_fileid.h"
#include "i18n.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"
#include "media_exit.h"
#include "mzarch/mz800/gdg/mz800_gdg.h"
#include "mzarch/mz800/gdg/mz800_gdgclk.h"
#include "mzarch/mz800/mz800_bus_owners.h"
#include "mzarch/mz800/mz800_iorq.h"
#include "recent_media/recent_media.h"
#include "snapshot/snapshot_io.h"
#include "snapshot/snapshot_mgr.h"

rrd_state g_rrd;
static CFGELM *s_enabled, *s_path, *s_group, *s_options, *s_map, *s_protect, *s_discard, *s_flash_type;
static char *s_image_path;
static bool s_user_protect, s_file_protect, s_discard_mode;
static st_FDC_FILEPRINT s_fileprint;
static st_GENERIC_DRIVER_RESCUE s_rescue;
static uint64_t s_clock;
static uint32_t s_changes;
static bool s_keep_binding;

const char *rrd_path(void) { return s_image_path ? s_image_path : ""; }
bool rrd_discard_mode(void) { return s_discard_mode; }
const char *rrd_rescue_path(void) { return s_rescue.path; }
uint32_t rrd_change_count(void) { return s_changes; }
void rrd_snapshot_keep_binding(bool keep) { s_keep_binding = keep; }

static bool busy(void)
{
    return g_rrd.program_ticks || rrd_erasing(&g_rrd);
}

bool rrd_has_unsaved(void)
{
    return g_rrd.image && !s_discard_mode && (g_rrd.dirty || busy());
}

void rrd_tick(void)
{
    if (!g_rrd.image) return;
    const uint64_t clock = gdg_get_total_ticks() / GDGCLK2CPU_DIVIDER;
    if (busy() && clock >= s_clock) {
        const uint64_t delta = clock - s_clock;
        const unsigned before = g_rrd.program_ticks | g_rrd.erase_ticks;
        rrd_advance(&g_rrd, (unsigned)MIN(delta, UINT32_MAX));
        if (before && !busy()) ++s_changes;
    }
    s_clock = clock;
}

void rrd_write(uint16_t port, uint8_t value)
{
    rrd_tick();
    if (rrd_port_write(&g_rrd, port, value)) ++s_changes;
}

static bool rrd_is_ramdisk_owner(unsigned kind)
{
    return kind == MZ800_BUS_PRESENT_RAMDISK_STD || kind == MZ800_BUS_PRESENT_PEZIK68 ||
           kind == MZ800_BUS_PRESENT_PEZIK_E8;
}

static const char *port_conflict(uint8_t port, bool write, bool include_ramdisk)
{
    unsigned count;
    const st_BUS_STATIC_OWNER *rows = mz800_bus_owners(&count);
    for (unsigned i = 0; i < count; ++i) {
        const st_BUS_STATIC_OWNER *row = &rows[i];
        if (row->mmio || port < row->first || port > row->last ||
            !(row->dirs & (write ? BUS_DIR_W : BUS_DIR_R))) continue;
        if (!include_ramdisk && rrd_is_ramdisk_owner(row->present_kind)) continue;
        if (mz800_bus_owner_present(row->present_kind)) return row->name;
    }
    return NULL;
}

bool rrd_owns_port(uint16_t port, bool write)
{
    if (!g_rrd.image) return false;
    const enum rrd_operation op = rrd_decode(&g_rrd.config, port, true, false, write);
    return op != RRD_NONE && op != RRD_SELECTED_IDLE && !port_conflict((uint8_t)port, write, false);
}

const char *rrd_conflicting_device(void)
{
    if (!g_rrd.image) return NULL;
    for (unsigned port = 0; port < 256; ++port) {
        for (unsigned write = 0; write < 2; ++write) {
            const enum rrd_operation op = rrd_decode(&g_rrd.config, (uint16_t)port, true, false, write != 0);
            if (op == RRD_NONE || op == RRD_SELECTED_IDLE) continue;
            const char *name = port_conflict((uint8_t)port, write != 0, false);
            if (name) return name;
        }
    }
    return NULL;
}

unsigned rrd_pack_mapping(const rrd_config *config)
{
    return config->select[0] | (config->select[1] << 3) |
           (config->select[2] << 6) | (config->select[3] << 9);
}

static rrd_config unpack_config(unsigned group, unsigned options, unsigned map)
{
    const rrd_config config = {
        .group = group, .options = options,
        .select = {map & 7u, (map >> 3) & 7u, (map >> 6) & 7u, (map >> 9) & 7u}
    };
    return config;
}

static uint8_t *read_raw(const char *path, size_t expected, bool *readonly)
{
    GStatBuf file;
    if (g_stat(path, &file) != 0 || !S_ISREG(file.st_mode) || file.st_size != (goffset)expected) return NULL;
    FILE *stream = g_fopen(path, "rb");
    if (!stream) return NULL;
    uint8_t *data = g_try_malloc(expected);
    const bool valid = data && fread(data, 1, expected, stream) == expected &&
                       fgetc(stream) == EOF && !ferror(stream);
    fclose(stream);
    if (!valid) g_clear_pointer(&data, g_free);
    if (readonly) {
        stream = g_fopen(path, "r+b");
        *readonly = !stream;
        if (stream) fclose(stream);
    }
    return data;
}

static bool save_raw(const char *path, uint8_t *data, size_t size, unsigned flags,
                     st_GENERIC_DRIVER_RESCUE *rescue)
{
    st_HANDLER handler = {0};
    handler.driver = &g_memory_driver_static;
    handler.type = HANDLER_TYPE_MEMORY;
    handler.status = HANDLER_STATUS_READY;
    handler.spec.memspec.ptr = data;
    handler.spec.memspec.size = (uint32_t)size;
    char *fallback = media_unsaved_rescue_dir();
    const bool saved = generic_driver_save_memory_safe(&handler, path, fallback, flags, rescue) == EXIT_SUCCESS;
    g_free(fallback);
    return saved;
}

bool rrd_flush(void)
{
    rrd_tick();
    if (!rrd_has_unsaved()) return true;
    const bool changed = fdc_fileprint_file_changed(&s_fileprint, rrd_path()) &&
        !media_unsaved_overwrite_allowed(MEDIA_UNSAVED_KIND_RRD, 0);
    const char *reason = NULL;
    if (busy()) reason = "Flash programming or erase is still in progress";
    else if (!s_image_path) reason = "use Save Copy As to save this RRD image";
    else if (s_file_protect) reason = "the host RRD image is write-protected";
    else {
        const unsigned flags = changed ? GENERIC_DRIVER_SAVE_RESCUE_ONLY :
            GENERIC_DRIVER_SAVE_ATOMIC_REPLACE | GENERIC_DRIVER_SAVE_CREATE_MISSING;
        if (save_raw(s_image_path, g_rrd.image, RRD_IMAGE_SIZE, flags, &s_rescue)) {
            fdc_fileprint_data(&s_fileprint, g_rrd.image, RRD_IMAGE_SIZE);
            g_rrd.dirty = 0;
            return true;
        }
        reason = changed ? "the RRD image changed on the host" : g_strerror(s_rescue.fail_errno);
    }
    media_unsaved_note(MEDIA_UNSAVED_KIND_RRD, 0, rrd_path(), "%s", reason);
    if (changed) media_unsaved_note_file_changed();
    return false;
}

static void replace_image(uint8_t *image, const char *path, bool readonly)
{
    g_free(g_rrd.image);
    g_rrd.image = image;
    g_rrd.dirty = 0;
    g_free(s_image_path);
    s_image_path = g_strdup(path);
    s_file_protect = readonly;
    g_rrd.readonly = readonly || s_user_protect;
    fdc_fileprint_data(&s_fileprint, path ? image : NULL, RRD_IMAGE_SIZE);
    generic_driver_rescue_forget(&s_rescue);
    media_unsaved_generation_bump(MEDIA_UNSAVED_KIND_RRD, 0);
    rrd_power_on(&g_rrd, true);
    rrd_tick();
}

static bool flush_for_change(void)
{
    if (rrd_flush()) return true;
    if (media_unsaved_discard_failed(MEDIA_UNSAVED_KIND_RRD, 0, rrd_path())) return true;
    device_request_refuse_unsaved(MEDIA_UNSAVED_ACTION_CHANGE);
    return false;
}

static void persist_config(void)
{
    cfgelement_set_bool_value(s_enabled, g_rrd.image != NULL);
    if (s_image_path) cfgelement_set_text_value(s_path, s_image_path);
    cfgelement_set_unsigned_value(s_group, g_rrd.config.group);
    cfgelement_set_unsigned_value(s_options, g_rrd.config.options);
    cfgelement_set_unsigned_value(s_map, rrd_pack_mapping(&g_rrd.config));
    cfgelement_set_text_value(s_flash_type, rrd_flash_profiles[g_rrd.config.flash_type].key);
    cfgelement_set_bool_value(s_protect, s_user_protect);
    cfgelement_set_bool_value(s_discard, s_discard_mode);
}

int rrd_flash_type_for_key(const char *key)
{
    for (unsigned i = 0; i < RRD_FLASH_TYPE_COUNT; ++i)
        if (key && !strcmp(key, rrd_flash_profiles[i].key)) return (int)i;
    return -1;
}

int rrd_set_flash_type(unsigned type)
{
    rrd_tick();
    if (type >= RRD_FLASH_TYPE_COUNT) return -1;
    if (type == g_rrd.config.flash_type) return 0;
    if (busy()) return -1;
    if (g_rrd.image && !flush_for_change()) return -2;
    g_rrd.config.flash_type = type;
    rrd_flash_reset(&g_rrd);
    ++s_changes;
    persist_config();
    return 0;
}

static bool image_in_use(const char *path)
{
    return media_exit_file_in_use(path) != NULL;
}

static int image_action(enum rrd_action action, const char *path)
{
    const bool create = action == RRD_CREATE;
    bool readonly = false;
    uint8_t *next = NULL;
    bool same = false;
    if (action == RRD_MOUNT) {
        if (s_image_path) {
            st_FDC_FILEID requested = {0}, original = {0};
            fdc_fileid_init(&requested, path);
            fdc_fileid_init(&original, s_image_path);
            same = fdc_fileid_same(&requested, &original);
            fdc_fileid_clear(&requested);
            fdc_fileid_clear(&original);
        }
        if (!same && image_in_use(path)) return -1;
        next = read_raw(path, RRD_IMAGE_SIZE, &readonly);
    } else if (action != RRD_DISABLE) {
        next = g_try_malloc(RRD_IMAGE_SIZE);
        if (next) memset(next, 0xff, RRD_IMAGE_SIZE);
    }
    if (!next && action != RRD_DISABLE) return -1;
    if (!flush_for_change()) {
        g_free(next);
        return -2;
    }
    if (same) {
        g_free(next);
        next = read_raw(path, RRD_IMAGE_SIZE, &readonly);
        if (!next) return -1;
    }
    if (create) {
        st_GENERIC_DRIVER_RESCUE rescue = {0};
        const bool ok = !g_file_test(path, G_FILE_TEST_EXISTS) && !image_in_use(path) &&
            save_raw(path, next, RRD_IMAGE_SIZE, GENERIC_DRIVER_SAVE_ATOMIC_REPLACE |
                     GENERIC_DRIVER_SAVE_CREATE_MISSING, &rescue);
        generic_driver_rescue_forget(&rescue);
        if (!ok) {
            g_free(next);
            return -1;
        }
    }
    replace_image(next, action == RRD_MOUNT || create ? path : NULL, readonly);
    if (s_image_path) recent_media_add(RECENT_MEDIA_RRD, s_image_path);
    return 0;
}

int rrd_mount_path(const char *path, int protect)
{
    if (!ramdisk_flush_user_media()) return -2;
    const int rc = image_action(RRD_MOUNT, path);
    if (!rc) {
        ramdisk_disconnect_all_presaved();
        if (protect >= 0) s_user_protect = protect != 0;
        g_rrd.readonly = s_user_protect || s_file_protect;
        persist_config();
    }
    return rc;
}

int rrd_set_enabled(bool enabled)
{
    if (enabled == (g_rrd.image != NULL)) return 0;
    if (!enabled) return rrd_eject();
    const char *path = cfgelement_get_text_value(s_path);
    if (path && *path) return rrd_mount_path(path, -1);
    if (!ramdisk_flush_user_media()) return -2;
    const int result = image_action(RRD_ENABLE, NULL);
    if (!result) {
        ramdisk_disconnect_all_presaved();
        persist_config();
    }
    return result;
}

void rrd_set_protection(bool enabled)
{
    s_user_protect = enabled;
    g_rrd.readonly = s_user_protect || s_file_protect;
    persist_config();
}

int rrd_configure(unsigned group, unsigned options, unsigned mapping)
{
    rrd_config config = unpack_config(group, options, mapping);
    config.flash_type = g_rrd.config.flash_type;
    rrd_tick();
    if (mapping > 4095 || !rrd_config_valid(&config)) return -1;
    if (busy()) return -2;
    g_rrd.config = config;
    rrd_power_on(&g_rrd, true);
    persist_config();
    return 0;
}

int rrd_eject(void)
{
    const int rc = image_action(RRD_DISABLE, NULL);
    if (!rc) persist_config();
    return rc;
}

static int transfer_image(enum rrd_action action, enum rrd_slice slice, const char *path)
{
    if (!g_rrd.image || busy() || slice > RRD_FULL || slice < RRD_IC10) return -1;
    const size_t size = slice == RRD_FULL ? RRD_IMAGE_SIZE : slice == RRD_SRAM ? RRD_SRAM_SIZE : RRD_CHIP_SIZE;
    const unsigned offset = slice < RRD_SRAM ? (unsigned)slice * RRD_CHIP_SIZE : 0;
    if (action == RRD_IMPORT) {
        if (g_rrd.readonly) return -1;
        uint8_t *data = read_raw(path, size, NULL);
        if (!data) return -1;
        memcpy(g_rrd.image + offset, data, size);
        g_free(data);
        if (slice == RRD_IC13 || slice == RRD_FULL) {
            g_rrd.flash_seq = RRD_FLASH_ARRAY;
            g_rrd.program_error = g_rrd.toggle = 0;
        }
        g_rrd.dirty |= slice == RRD_FULL ? 15u : slice == RRD_SRAM ? 7u : 1u << slice;
        ++s_changes;
        return 0;
    }
    if (image_in_use(path)) return -1;
    st_GENERIC_DRIVER_RESCUE rescue = {0};
    const bool ok = save_raw(path, g_rrd.image + offset, size, GENERIC_DRIVER_SAVE_ATOMIC_REPLACE |
                             GENERIC_DRIVER_SAVE_CREATE_MISSING, &rescue);
    if (!ok && rescue.path) g_warning("RRD 1.1: recovery image stored at %s", rescue.path);
    generic_driver_rescue_forget(&rescue);
    if (ok && slice == RRD_FULL && !s_image_path) {
        s_image_path = g_strdup(path);
        recent_media_add(RECENT_MEDIA_RRD, s_image_path);
        fdc_fileprint_data(&s_fileprint, g_rrd.image, RRD_IMAGE_SIZE);
        g_rrd.dirty = 0;
        media_unsaved_generation_bump(MEDIA_UNSAVED_KIND_RRD, 0);
    }
    return ok ? 0 : -1;
}

static int request_execute(const st_DEVICE_REQ_ARGS *args)
{
    const enum rrd_action action = (enum rrd_action)args->i[0];
    int result = 0;
    rrd_tick();
    switch (action) {
    case RRD_ENABLE: case RRD_MOUNT: case RRD_CREATE: {
        const char *path = action == RRD_ENABLE ? cfgelement_get_text_value(s_path) : args->str;
        const enum rrd_action mount = action == RRD_ENABLE && path && *path ? RRD_MOUNT : action;
        if (!ramdisk_flush_user_media()) {
            device_request_refuse_unsaved(MEDIA_UNSAVED_ACTION_CHANGE);
            return -2;
        }
        result = image_action(mount, path);
        if (!result) ramdisk_disconnect_all_presaved();
        break;
    }
    case RRD_DISABLE:
        result = image_action(action, NULL);
        break;
    case RRD_IMPORT: case RRD_EXPORT:
        result = transfer_image(action, (enum rrd_slice)args->i[1], args->str);
        break;
    case RRD_SAVE:
        if (!rrd_flush()) result = -1;
        break;
    case RRD_PROTECT:
        rrd_set_protection(args->i[1] != 0);
        break;
    case RRD_DISCARD:
        s_discard_mode = args->i[1] != 0;
        break;
    case RRD_CONFIGURE:
        result = rrd_configure((unsigned)args->i[1], (unsigned)args->i[2], (unsigned)args->i[3]) ? -1 : 0;
        break;
    case RRD_POWER_CYCLE:
        if (!busy() || flush_for_change()) {
            rrd_power_on(&g_rrd, !!(g_rrd.config.options & RRD_BACKUP));
            ++s_changes;
        } else result = -2;
        break;
    case RRD_SET_FLASH_TYPE:
        result = rrd_set_flash_type((unsigned)args->i[1]);
        break;
    }
    if (result == 0) persist_config();
    if (result == -1) {
        baseui_show_message_tr(1, N_("RRD 1.1: operation failed. Check image size, access, jumper settings and Flash status."));
    }
    return result;
}

uint32_t rrd_request(enum rrd_action action, const char *path, int value)
{
    st_DEVICE_REQ_ARGS args;
    if (!device_request_args_set_str(&args, path)) return 0;
    args.i[0] = action;
    args.i[1] = value;
    return device_request_submit("rrd", request_execute, &args);
}

uint32_t rrd_request_config(const rrd_config *config)
{
    st_DEVICE_REQ_ARGS args = {0};
    args.i[0] = RRD_CONFIGURE;
    args.i[1] = (int)config->group;
    args.i[2] = (int)config->options;
    args.i[3] = (int)rrd_pack_mapping(config);
    return device_request_submit("rrd_jumpers", request_execute, &args);
}

void rrd_init(void)
{
    CFGMOD *module = cfgroot_register_new_module(g_cfgmain, "RRD11");
    s_enabled = cfgmodule_register_new_element(module, "enabled", CFGENTYPE_BOOL, 0);
    s_path = cfgmodule_register_new_element(module, "filepath", CFGENTYPE_TEXT, "");
    s_group = cfgmodule_register_new_element(module, "jp3", CFGENTYPE_UNSIGNED, rrd_default_config.group, 0, 7);
    s_options = cfgmodule_register_new_element(module, "options", CFGENTYPE_UNSIGNED, rrd_default_config.options, 0, 63);
    s_map = cfgmodule_register_new_element(module, "chip_map", CFGENTYPE_UNSIGNED, rrd_pack_mapping(&rrd_default_config), 0, 4095);
    s_protect = cfgmodule_register_new_element(module, "readonly", CFGENTYPE_BOOL, 0);
    s_discard = cfgmodule_register_new_element(module, "discard", CFGENTYPE_BOOL, 0);
    s_flash_type = cfgmodule_register_new_element(module, "flash_type", CFGENTYPE_TEXT, "am29f040");
    cfgmodule_parse(module);
    g_rrd.config = unpack_config(cfgelement_get_unsigned_value(s_group), cfgelement_get_unsigned_value(s_options),
                                 cfgelement_get_unsigned_value(s_map));
    const int flash_type = rrd_flash_type_for_key(cfgelement_get_text_value(s_flash_type));
    if (flash_type >= 0) g_rrd.config.flash_type = (unsigned)flash_type;
    else g_warning("RRD 1.1: unknown Flash profile, using am29f040");
    if (!rrd_config_valid(&g_rrd.config)) {
        g_warning("RRD 1.1 disabled: conflicting jumper configuration");
        g_rrd.config = rrd_default_config;
        return;
    }
    s_user_protect = cfgelement_get_bool_value(s_protect);
    s_discard_mode = cfgelement_get_bool_value(s_discard);
    const char *path = cfgelement_get_text_value(s_path);
    if (cfgelement_get_bool_value(s_enabled) && image_action(path && *path ? RRD_MOUNT : RRD_ENABLE, path) != 0)
        g_warning("RRD 1.1 disabled: cannot open the configured image");
}

void rrd_exit(void)
{
    replace_image(NULL, NULL, false);
}

bool rrd_prepare_switch(void)
{
    return !g_rrd.image || flush_for_change();
}

void rrd_finish_switch(void)
{
    if (!g_rrd.image) return;
    replace_image(NULL, NULL, false);
    cfgelement_set_bool_value(s_enabled, 0);
}

/* A snapshot owns its memory. It deliberately does not inherit permission
 * to replace the host file attached before the load. */
static en_SNAPSHOT_RESULT rrd_snapshot_save(st_SNAPSHOT_CONTEXT *ctx)
{
    if (!g_rrd.image) return SNAPSHOT_OK;
    rrd_tick();
    uint32_t fields[] = {
        2, g_rrd.config.group, g_rrd.config.options, rrd_pack_mapping(&g_rrd.config),
        g_rrd.counter, g_rrd.latch, g_rrd.dirty, g_rrd.readonly, g_rrd.flash_seq,
        g_rrd.program_ticks, g_rrd.program_address, g_rrd.program_data, g_rrd.program_error,
        g_rrd.erase_ticks, g_rrd.erase_window, g_rrd.erase_sectors[0], g_rrd.erase_chip,
        g_rrd.erase_suspended, g_rrd.toggle, g_rrd.config.flash_type,
        g_rrd.erase_sectors[1], g_rrd.erase_sectors[2], g_rrd.erase_sectors[3]
    };
    for (size_t i = 0; i < G_N_ELEMENTS(fields); ++i) fields[i] = GUINT32_TO_LE(fields[i]);
    en_SNAPSHOT_RESULT result = snapshot_io_write_bin(ctx->io, "devices/rrd11-state-v2.bin",
                                                      (const uint8_t *)fields, sizeof(fields));
    if (result == SNAPSHOT_OK)
        result = snapshot_io_write_bin(ctx->io, "devices/rrd11-memory.bin", g_rrd.image, RRD_IMAGE_SIZE);
    return result;
}

static en_SNAPSHOT_RESULT rrd_snapshot_load(st_SNAPSHOT_CONTEXT *ctx)
{
    const bool v2 = snapshot_io_entry_exists(ctx->io, "devices/rrd11-state-v2.bin");
    const char *entry = v2 ? "devices/rrd11-state-v2.bin" : "devices/rrd11-state.bin";
    if (!snapshot_io_entry_exists(ctx->io, entry)) {
        replace_image(NULL, NULL, false);
        return SNAPSHOT_OK;
    }
    uint32_t fields[23] = {0};
    en_SNAPSHOT_RESULT result = snapshot_io_read_bin_into(ctx->io, entry,
                                                           (uint8_t *)fields, v2 ? sizeof(fields) : 19 * sizeof(uint32_t));
    if (result != SNAPSHOT_OK) return result;
    for (size_t i = 0; i < G_N_ELEMENTS(fields); ++i) fields[i] = GUINT32_FROM_LE(fields[i]);
    rrd_config config = unpack_config(fields[1], fields[2], fields[3]);
    config.flash_type = fields[19];
    if (fields[0] != (v2 ? 2u : 1u) || fields[3] > 4095 || !rrd_config_valid(&config))
        return SNAPSHOT_ERR_XML_PARSE;
    const rrd_flash_profile *flash = &rrd_flash_profiles[config.flash_type];
    const uint32_t sectors[] = {fields[15], fields[20], fields[21], fields[22]};
    const bool selected = (sectors[0] | sectors[1] | sectors[2] | sectors[3]) != 0;
    if ((flash->sector_size == 65536 && (fields[15] > 255 || fields[20] || fields[21] || fields[22])) ||
        fields[4] > 0xfffff || fields[5] > 1 || fields[6] > 15 || fields[7] > 1 ||
        fields[8] > RRD_FLASH_ERASE_3 || fields[9] > flash->program_ticks || fields[10] >= RRD_CHIP_SIZE ||
        fields[11] > UINT8_MAX || fields[12] > (unsigned)flash->dq5 ||
        fields[13] > (fields[16] ? flash->chip_ticks : flash->sector_ticks) ||
        fields[14] > flash->erase_window || fields[16] > 1 || fields[17] > (unsigned)flash->suspend ||
        (!!fields[13] != (selected || fields[16])) ||
        (fields[16] && (fields[14] || fields[17] || (v2 && selected))) ||
        (!fields[13] && (fields[14] || fields[17])) ||
        (fields[18] != 0 && fields[18] != 0x40)) return SNAPSHOT_ERR_XML_PARSE;

    uint8_t *memory = g_try_malloc(RRD_IMAGE_SIZE);
    if (!memory) return SNAPSHOT_ERR_ALLOC;
    result = snapshot_io_read_bin_into(ctx->io, "devices/rrd11-memory.bin", memory, RRD_IMAGE_SIZE);
    if (result != SNAPSHOT_OK) {
        g_free(memory);
        return result;
    }
    if (s_keep_binding && g_rrd.image) {
        g_free(g_rrd.image);
        g_rrd.image = memory;
        s_clock = gdg_get_total_ticks() / GDGCLK2CPU_DIVIDER;
    } else replace_image(memory, NULL, false);
    g_rrd.config = config;
    g_rrd.counter = fields[4];
    g_rrd.latch = fields[5];
    g_rrd.dirty = fields[6];
    g_rrd.readonly = fields[7] != 0;
    g_rrd.flash_seq = fields[8];
    g_rrd.program_ticks = fields[9];
    g_rrd.program_address = fields[10];
    g_rrd.program_data = fields[11];
    g_rrd.program_error = fields[12];
    g_rrd.erase_ticks = fields[13];
    g_rrd.erase_window = fields[14];
    if (!fields[16]) memcpy(g_rrd.erase_sectors, sectors, sizeof(sectors));
    else memset(g_rrd.erase_sectors, 0, sizeof(g_rrd.erase_sectors));
    g_rrd.erase_chip = fields[16];
    g_rrd.erase_suspended = fields[17];
    g_rrd.toggle = fields[18];
    return SNAPSHOT_OK;
}

void rrd_register_snapshot(void)
{
    snapshot_register_component("rrd11", SNAPSHOT_PRIORITY_DEVICE, rrd_snapshot_save, rrd_snapshot_load, true);
}

#endif
