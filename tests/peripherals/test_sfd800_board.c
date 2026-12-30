#include "unity.h"
#include "hw-generic/fdc/sfd800.h"

void setUp(void) {}
void tearDown(void) {}

static void test_gal(void)
{
    /* Truth table columns are CS, DRIVE, SIDE, DDEN and BUSREAD. */
    static const unsigned select[] = {1, 1, 1, 1, 2, 4, 8};
    for (unsigned port = 0; port < 65536; ++port) {
        const unsigned low = port & 255;
        const bool decoded = low >= 0xd8 && low <= 0xde;
        for (unsigned pins = 0; pins < 16; ++pins) {
            unsigned expected = pins & 8 ? 32 : 0;
            if (decoded && !(pins & 1)) {
                if (low <= 0xdb || !(pins & 4)) expected |= select[low - 0xd8];
                if (!(pins & 2)) expected |= 16;
            }
            TEST_ASSERT_EQUAL_UINT(expected, sfd800_decode(port, pins & 1, pins & 2, pins & 4, pins & 8));
        }
    }
}

static void test_latches(void)
{
    st_SFD800 board;
    for (unsigned data = 0; data < 256; ++data) {
        TEST_ASSERT_EQUAL_UINT8(255 - data, sfd800_data_bus(data));
        sfd800_latch(&board, SFD800_DRIVE, data);
        sfd800_latch(&board, SFD800_SIDE, data);
        sfd800_latch(&board, SFD800_DENSITY, data);
        TEST_ASSERT_EQUAL_UINT8(data & 0x87, board.drive_latch);
        TEST_ASSERT_EQUAL_INT(data & 4 ? (int)(data % 4) : -1, sfd800_drive(&board));
        TEST_ASSERT_EQUAL_INT(data >= 128, sfd800_motor(&board));
        TEST_ASSERT_EQUAL_UINT8(data % 2, board.side);
        TEST_ASSERT_EQUAL_UINT8(data % 2, board.single_density);
    }
    sfd800_reset(&board);
    TEST_ASSERT_EQUAL_INT(-1, sfd800_drive(&board));
    TEST_ASSERT_FALSE(sfd800_motor(&board));
    TEST_ASSERT_EQUAL_UINT8(0, board.side);
    TEST_ASSERT_EQUAL_UINT8(0, board.single_density);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_gal);
    RUN_TEST(test_latches);
    return UNITY_END();
}
