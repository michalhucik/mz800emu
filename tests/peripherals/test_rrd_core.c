#include <stdlib.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "mztest.h"
#include "device_request.h"
#include "hw-generic/ramdisk/ramdisk_request.h"
#include "hw-generic/ramdisk/rrd.h"
#include "hw-generic/ramdisk/rrd_core.h"
#include "libs/generic_driver/generic_driver.h"

static rrd_state state;

void setUp(void)
{
    memset(&state, 0, sizeof(state));
    state.config = rrd_default_config;
    state.image = malloc(RRD_IMAGE_SIZE);
    TEST_ASSERT_NOT_NULL(state.image);
    memset(state.image, 0xff, RRD_IMAGE_SIZE);
}

void tearDown(void)
{
    free(state.image);
}

static void test_decoder(void)
{
    const enum rrd_operation inputs[] = {RRD_CLEAR_COUNTER, RRD_READ, RRD_READ, RRD_SELECTED_IDLE};
    const enum rrd_operation outputs[] = {RRD_LOAD_PAGE, RRD_LOAD_HIGH, RRD_WRITE, RRD_LOAD_LOW};
    for (unsigned group = 0; group < 8; ++group) {
        state.config.group = group;
        const unsigned base = 0x08 + 0x20 * group;
        for (unsigned mirror = 0; mirror < 2; ++mirror) {
            state.config.options = mirror ? RRD_ALIAS_A4 : 0;
            for (unsigned port = 0; port <= UINT16_MAX; ++port) {
                const unsigned low = port % 256;
                const bool selected = (low >= base && low <= base + 3) ||
                    (mirror && low >= base + 16 && low <= base + 19);
                TEST_ASSERT_EQUAL(selected ? inputs[low % 4] : RRD_NONE,
                    rrd_decode(&state.config, (uint16_t)port, true, false, false));
                TEST_ASSERT_EQUAL(selected ? outputs[low % 4] : RRD_NONE,
                    rrd_decode(&state.config, (uint16_t)port, true, false, true));
            }
        }
        TEST_ASSERT_EQUAL(RRD_NONE, rrd_decode(&state.config, (uint16_t)base, true, true, true));
        TEST_ASSERT_EQUAL(RRD_NONE, rrd_decode(&state.config, (uint16_t)base, false, false, true));
    }
}

static void seek(unsigned address)
{
    TEST_ASSERT_TRUE(rrd_port_write(&state, 0x00e9, (uint8_t)(address >> 16)));
    TEST_ASSERT_TRUE(rrd_port_write(&state, (uint16_t)((address & 0xff00u) | 0xeb), (uint8_t)address));
}

static void page(unsigned index)
{
    TEST_ASSERT_TRUE(rrd_port_write(&state, 0x00e8, (uint8_t)index));
}

static uint8_t input(bool peek)
{
    uint8_t value = 0;
    TEST_ASSERT_TRUE(rrd_port_read(&state, 0x2bf9, peek, &value));
    return value;
}

static void test_counters_and_sram(void)
{
    state.config.options |= RRD_CASCADE;
    static const unsigned edges[] = {0xf, 0xff, 0xfff, 0xffff, 0x7ffff, 0xfffff};
    for (unsigned i = 0; i < sizeof(edges) / sizeof(edges[0]); ++i) {
        seek(edges[i]);
        TEST_ASSERT_EQUAL_HEX32(edges[i], state.counter);
        input(true);
        TEST_ASSERT_EQUAL_HEX32(edges[i], state.counter);
        input(false);
        TEST_ASSERT_EQUAL_HEX32((edges[i] + 1) % 0x100000, state.counter);
    }
    state.config.options &= ~RRD_CASCADE;
    seek(0xaffff);
    input(false);
    TEST_ASSERT_EQUAL_HEX32(0xa0000, state.counter);
    uint8_t open_bus;
    TEST_ASSERT_FALSE(rrd_port_read(&state, 0x44f8, false, &open_bus));
    TEST_ASSERT_EQUAL(0, state.counter);

    for (unsigned chip = 0; chip < 3; ++chip) {
        page(chip / 2);
        seek((chip % 2) * RRD_CHIP_SIZE + 12);
        TEST_ASSERT_TRUE(rrd_port_write(&state, 0x56fa, (uint8_t)(chip + 18)));
        TEST_ASSERT_EQUAL_UINT8(chip + 18, state.image[chip * RRD_CHIP_SIZE + 12]);
    }
    TEST_ASSERT_EQUAL(7, state.dirty);
    state.readonly = true;
    seek(12);
    TEST_ASSERT_TRUE(rrd_port_write(&state, 0xea, 55));
    TEST_ASSERT_EQUAL_UINT8(20, state.image[2 * RRD_CHIP_SIZE + 12]);
    rrd_power_on(&state, true);
    TEST_ASSERT_EQUAL_UINT8(18, state.image[12]);
    rrd_power_on(&state, false);
    TEST_ASSERT_EQUAL_UINT8(255, state.image[12]);
}

static void test_jumpers(void)
{
    const unsigned mapping[] = {2, 0, 3, 1};
    memcpy(state.config.select, mapping, sizeof(mapping));
    TEST_ASSERT_TRUE(rrd_config_valid(&state.config));
    for (unsigned chip = 0; chip < 4; ++chip) {
        page(mapping[chip] / 2);
        seek((mapping[chip] % 2) * RRD_CHIP_SIZE);
        TEST_ASSERT_EQUAL(chip, rrd_chip(&state));
    }
    state.config.options |= RRD_INVERT_LATCH | RRD_PRESET_LATCH;
    rrd_power_on(&state, true);
    page(0);
    TEST_ASSERT_EQUAL(1, state.latch);
    TEST_ASSERT_EQUAL(1, rrd_chip(&state));
    state.config.select[1] = 4;
    TEST_ASSERT_EQUAL(-1, rrd_chip(&state));
    uint8_t value = 0x99;
    TEST_ASSERT_FALSE(rrd_port_read(&state, 0xe9, false, &value));
    TEST_ASSERT_EQUAL(1, state.counter);
    TEST_ASSERT_EQUAL_UINT8(0x99, value);
    state.config.select[1] = 1;
    TEST_ASSERT_FALSE(rrd_config_valid(&state.config));
}

static void test_optional_chips(void)
{
    const unsigned absent = 4;
    for (unsigned count = 1; count <= 3; ++count) {
        state.config.select[3] = absent;
        for (unsigned chip = 0; chip < 3; ++chip)
            state.config.select[chip] = chip < count ? chip : absent;
        TEST_ASSERT_TRUE(rrd_config_valid(&state.config));
        TEST_ASSERT_EQUAL_UINT(count * RRD_CHIP_SIZE, rrd_sram_capacity(&state.config));
        page(1);
        seek(RRD_CHIP_SIZE);
        uint8_t value = 0x99;
        TEST_ASSERT_FALSE(rrd_port_read(&state, 0xe9, false, &value));
        TEST_ASSERT_EQUAL_UINT8(0x99, value);
        TEST_ASSERT_EQUAL_UINT32(RRD_CHIP_SIZE + 1, state.counter);
    }
}

static void flash_out(unsigned address, uint8_t value)
{
    seek(0x80000u + address);
    TEST_ASSERT_TRUE(rrd_port_write(&state, 0xea, value));
}

static void command(uint8_t command_byte)
{
    flash_out(0x35555, 0xaa);
    flash_out(0x12aaa, 0x55);
    flash_out(0x05555, command_byte);
}

static void test_flash(void)
{
    page(1);
    flash_out(0x555, 0xaa);
    flash_out(0x2aa, 0x55);
    flash_out(0x555, 0xa0);
    flash_out(7, 0x21);
    TEST_ASSERT_EQUAL_HEX8(0xff, state.image[RRD_SRAM_SIZE + 7]);
    command(0x90);
    seek(0x80000);
    TEST_ASSERT_EQUAL_HEX8(1, input(false));
    TEST_ASSERT_EQUAL_HEX8(0xa4, input(false));
    flash_out(0, 0xf0);

    command(0xa0);
    flash_out(0x1ffff, 0x21);
    seek(0x9ffff);
    TEST_ASSERT_EQUAL_HEX8(0x80, input(true) & 0x80);
    const uint8_t first = input(false);
    seek(0x9ffff);
    TEST_ASSERT_EQUAL_HEX8(0x40, (first ^ input(false)) & 0x40);
    rrd_advance(&state, 1000);
    TEST_ASSERT_EQUAL_HEX8(0x21, state.image[RRD_SRAM_SIZE + 0x1ffff]);
    state.readonly = true;
    command(0xa0);
    flash_out(0x20000, 0);
    rrd_advance(&state, 1000);
    TEST_ASSERT_EQUAL_HEX8(0xff, state.image[RRD_SRAM_SIZE + 0x20000]);
    state.readonly = false;
    command(0xa0);
    flash_out(0x1ffff, 0xa0);
    rrd_advance(&state, 1000);
    TEST_ASSERT_EQUAL_HEX8(0x20, state.image[RRD_SRAM_SIZE + 0x1ffff]);
    seek(0x9ffff);
    TEST_ASSERT_EQUAL_HEX8(0x20, input(true) & 0x20);
    flash_out(0, 0xf0);

    command(0x80);
    command(0x30);
    TEST_ASSERT_EQUAL(1, state.erase_sectors[0]);
    flash_out(0x10000, 0x30);
    flash_out(0, 0xb0);
    rrd_advance(&state, 3600000);
    TEST_ASSERT_EQUAL(3, state.erase_sectors[0]);
    command(0xa0);
    flash_out(0x20000, 0x33);
    rrd_advance(&state, 1000);
    TEST_ASSERT_EQUAL_HEX8(0x33, state.image[RRD_SRAM_SIZE + 0x20000]);
    flash_out(0, 0x30);
    rrd_advance(&state, 3600000);
    TEST_ASSERT_EQUAL_HEX8(0xff, state.image[RRD_SRAM_SIZE + 0x1ffff]);
    TEST_ASSERT_EQUAL_HEX8(0x33, state.image[RRD_SRAM_SIZE + 0x20000]);
    command(0x80);
    command(0x10);
    rrd_advance(&state, 29000000);
    TEST_ASSERT_EQUAL_HEX8(0xff, state.image[RRD_SRAM_SIZE + 0x20000]);
}

static int finish_request(void)
{
    st_DEVICE_REQ_RESULT result;
    device_request_poll();
    TEST_ASSERT_TRUE(device_request_take_result(&result));
    TEST_ASSERT_EQUAL(DEVICE_REQ_DONE, result.status);
    return result.rc;
}

static void profile_command(const rrd_flash_profile *flash, uint8_t opcode)
{
    flash_out(0x70000 + flash->unlock_aa, 0xaa);
    flash_out(0x10000 + flash->unlock_55, 0x55);
    flash_out(flash->unlock_aa, opcode);
}

static void test_flash_profiles(void)
{
    static const unsigned expected_id[][2] = {{1, 0xa4}, {0xc2, 0xa4}, {0xbf, 0xb7}};
    uint8_t *memory = state.image + RRD_SRAM_SIZE;
    for (unsigned type = 0; type < RRD_FLASH_TYPE_COUNT; ++type) {
        const rrd_flash_profile *flash = &rrd_flash_profiles[type];
        state.config.flash_type = type;
        rrd_power_on(&state, true);
        page(1);
        profile_command(flash, 0x90);
        seek(RRD_CHIP_SIZE);
        TEST_ASSERT_EQUAL_HEX8(expected_id[type][0], input(false));
        TEST_ASSERT_EQUAL_HEX8(expected_id[type][1], input(false));
        flash_out(0, 0xf0);

        memset(memory, 0xff, RRD_CHIP_SIZE);
        profile_command(flash, 0xa0);
        flash_out(RRD_CHIP_SIZE - 1, 0x21);
        rrd_advance(&state, flash->program_ticks - 1);
        TEST_ASSERT_EQUAL_HEX8(0xff, memory[RRD_CHIP_SIZE - 1]);
        seek(2 * RRD_CHIP_SIZE - 1);
        const uint8_t first = input(false);
        seek(2 * RRD_CHIP_SIZE - 1);
        TEST_ASSERT_EQUAL_HEX8(0x40, (first ^ input(false)) & 0x40);
        rrd_advance(&state, 1);
        TEST_ASSERT_EQUAL_HEX8(0x21, memory[RRD_CHIP_SIZE - 1]);
        profile_command(flash, 0xa0);
        flash_out(RRD_CHIP_SIZE - 1, 0xff);
        rrd_advance(&state, flash->program_ticks);
        TEST_ASSERT_EQUAL_HEX8(0x21, memory[RRD_CHIP_SIZE - 1]);
        TEST_ASSERT_EQUAL(flash->dq5, state.program_error != 0);
        flash_out(0, 0xf0);

        const unsigned sst_sectors[] = {0, 7, 8, 15, 16, 63, 64, 127};
        const unsigned dd_sectors[] = {0, 1, 7};
        const unsigned *indices = type == RRD_FLASH_SST ? sst_sectors : dd_sectors;
        const unsigned count = type == RRD_FLASH_SST ? G_N_ELEMENTS(sst_sectors) : G_N_ELEMENTS(dd_sectors);
        for (unsigned i = 0; i < count; ++i) {
            memset(memory, 0, RRD_CHIP_SIZE);
            const unsigned start = indices[i] * flash->sector_size;
            const unsigned end = start + flash->sector_size;
            profile_command(flash, 0x80);
            flash_out(flash->unlock_aa, 0xaa);
            flash_out(flash->unlock_55, 0x55);
            flash_out(end - 1, 0x30);
            flash_out(0, 0xb0);
            TEST_ASSERT_EQUAL(flash->suspend, state.erase_suspended != 0);
            if (flash->suspend) flash_out(0, 0x30);
            const unsigned waiting = flash->sector_ticks + state.erase_window;
            rrd_advance(&state, waiting - 1);
            TEST_ASSERT_EQUAL_HEX8(0, memory[start]);
            rrd_advance(&state, 1);
            TEST_ASSERT_EQUAL_HEX8(0xff, memory[start]);
            TEST_ASSERT_EQUAL_HEX8(0xff, memory[end - 1]);
            if (start) TEST_ASSERT_EQUAL_HEX8(0, memory[start - 1]);
            if (end < RRD_CHIP_SIZE) TEST_ASSERT_EQUAL_HEX8(0, memory[end]);
        }
        memset(memory, 0, RRD_CHIP_SIZE);
        profile_command(flash, 0x80);
        profile_command(flash, 0x10);
        rrd_advance(&state, flash->chip_ticks);
        TEST_ASSERT_EQUAL_HEX8(0xff, memory[0]);
        TEST_ASSERT_EQUAL_HEX8(0xff, memory[RRD_CHIP_SIZE - 1]);
    }
}

static void test_mount_switch_and_retry(void)
{
    device_request_clear();
    char *dir = g_dir_make_tmp("mz-rrd-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *first = g_build_filename(dir, "first.rrd", NULL);
    char *second = g_build_filename(dir, "second.rrd", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(second, (char *)state.image, RRD_IMAGE_SIZE, NULL));
    TEST_ASSERT_NOT_EQUAL(0, rrd_request(RRD_CREATE, first, 0));
    TEST_ASSERT_EQUAL_INT(0, finish_request());
    TEST_ASSERT_EQUAL_STRING(first, rrd_path());
    TEST_ASSERT_TRUE(rrd_port_write(&g_rrd, 0xea, 0x4a));
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, 1);
    rrd_request(RRD_MOUNT, second, 0);
    TEST_ASSERT_EQUAL_INT(-2, finish_request());
    TEST_ASSERT_EQUAL_STRING(first, rrd_path());
    TEST_ASSERT_EQUAL_HEX8(0x4a, g_rrd.image[0]);
    TEST_ASSERT_TRUE(rrd_has_unsaved());
    gchar *data = NULL;
    gsize length = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(first, &data, &length, NULL));
    TEST_ASSERT_EQUAL_size_t(RRD_IMAGE_SIZE, length);
    TEST_ASSERT_EQUAL_HEX8(0xff, (unsigned char)data[0]);
    g_free(data);
    rrd_request(RRD_MOUNT, second, 0);
    TEST_ASSERT_EQUAL_INT(0, finish_request());
    TEST_ASSERT_EQUAL_STRING(second, rrd_path());
    TEST_ASSERT_TRUE(g_file_get_contents(first, &data, &length, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x4a, (unsigned char)data[0]);
    g_free(data);
    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, NULL, true);
    TEST_ASSERT_EQUAL_INT(0, finish_request());
    TEST_ASSERT_NULL(g_rrd.image);
    rrd_request(RRD_ENABLE, NULL, 0);
    TEST_ASSERT_EQUAL_INT(0, finish_request());
    TEST_ASSERT_EQUAL_STRING(second, rrd_path());
    ramdisk_request_disconnect_all();
    TEST_ASSERT_EQUAL_INT(0, finish_request());
    TEST_ASSERT_NULL(g_rrd.image);
    g_remove(first);
    g_remove(second);
    g_rmdir(dir);
    g_free(first);
    g_free(second);
    g_free(dir);
}

int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_decoder);
    RUN_TEST(test_counters_and_sram);
    RUN_TEST(test_jumpers);
    RUN_TEST(test_optional_chips);
    RUN_TEST(test_flash);
    RUN_TEST(test_flash_profiles);
    RUN_TEST(test_mount_switch_and_retry);
    const int result = UNITY_END();
    mztest_teardown();
    return result;
}
