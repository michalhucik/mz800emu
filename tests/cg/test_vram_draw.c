/**
 * @file   test_vram_draw.c
 * @brief  Testy kreslení do obrázku VRAM (vram_draw.c).
 *
 * Způsoby zápisu se porovnávají se zápisem CPU přes simulaci režimů WF (knihovna `vram_sim`).
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#include <stdio.h>
#include <string.h>

#include "unity.h"

#include "emulator/debugger/vram_view/vram_draw.h"

static st_VRAM_PIC s_pic, s_ref;
static uint8_t s_mask[VRAM_DRAW_POINTS];
static st_VRAM_DRAW_CLIP s_clip, s_clip2;

void setUp(void)
{
    uint32_t r = 0x2545F491u;
    memset(&s_pic, 0, sizeof(s_pic));
    memset(s_mask, 0, sizeof(s_mask));
    for (int p = 0; p < 4; p++) {
        for (int i = 0; i < VRAM_SIM_PLANE_SIZE; i++) {
            r ^= r << 13;
            r ^= r >> 17;
            r ^= r << 5;
            s_pic.plane[p][i] = (uint8_t)(r >> 9);
        }
    }
    s_pic.plane_mask = 0x0F;
    s_ref = s_pic;
}

void tearDown(void)
{
}

/** @brief Počet vyznačených bodů. */
static int marked(void)
{
    int n = 0;
    for (int i = 0; i < VRAM_DRAW_POINTS; i++) n += s_mask[i];
    return n;
}

/** @brief Osm bodů bajtu se vzorem: každý způsob dá totéž co zápis CPU v odpovídajícím režimu WF. */
static void test_ops_match_wf(void)
{
    static const uint8_t wf[4] = {VRAM_SIM_WF_PSET, VRAM_SIM_WF_EXOR, VRAM_SIM_WF_OR, VRAM_SIM_WF_RESET};
    static const int modes[6] = {0, 1, 2, 4, 5, 6};
    for (int m = 0; m < 6; m++) {
        const int dmd = modes[m], w = vram_draw_width(dmd);
        const int codes = 1 << vram_sim_bits_per_pixel(vram_sim_decode_mode((uint8_t)dmd));
        for (int op = 0; op < 4; op++) {
            for (int code = 0; code < codes; code++) {
                setUp();
                s_pic.dmd = s_ref.dmd = (uint8_t)dmd;
                const uint8_t pattern = 0xB2;
                const int x = 8 * 13, y = 77;
                for (int k = 0; k < 8; k++) s_mask[y * w + x + k] = pattern >> k & 1;
                const st_VRAM_DRAW_BRUSH b = {(uint8_t)code, 0x0F, op};
                vram_draw_apply(&s_pic, s_mask, &b);

                st_VRAM_SIM_STATE s;
                memset(&s, 0, sizeof(s));
                s.dmd = (uint8_t)dmd;
                s.has_exvram = 1;
                s.wf_mode = wf[op];
                /* bit kódu -> bit WF: rámec B má roviny III a IV, 640x200 řídí rovinu I (III) */
                if (dmd == 1) s.wf_plane = (uint8_t)(code << 2);
                else if (dmd == 5) s.wf_plane = (uint8_t)(code << 2);
                else if (dmd == 6) s.wf_plane = (uint8_t)((code & 1) | (code & 2) << 1);
                else s.wf_plane = (uint8_t)code;
                s.wfrf_vbank = (dmd == 1 || dmd == 5) ? 1 : 0;
                for (int i = 0; i < 4; i++) {
                    s.plane_data[i] = s_ref.plane[i];
                    s.plane_data_writable[i] = s_ref.plane[i];
                }
                vram_sim_cpu_write(&s, (uint16_t)(0x8000 + y * (w / 8) + 13), pattern);
                char msg[64];
                snprintf(msg, sizeof(msg), "DMD %d op %d code %d", dmd, op, code);
                TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s_ref.plane, s_pic.plane, sizeof(s_pic.plane), msg);
            }
        }
    }
}

/** @brief Štětec s vypnutou rovinou ji nezmění; bod má zbylé bity barvy. */
static void test_plane_mask(void)
{
    s_pic.dmd = 2;
    memset(s_mask, 1, 320 * 200);
    const st_VRAM_DRAW_BRUSH b = {0x0F, 0x05, VRAM_DRAW_PSET};
    vram_draw_apply(&s_pic, s_mask, &b);
    TEST_ASSERT_EQUAL_MEMORY(s_ref.plane[1], s_pic.plane[1], VRAM_SIM_PLANE_SIZE);
    TEST_ASSERT_EQUAL_MEMORY(s_ref.plane[3], s_pic.plane[3], VRAM_SIM_PLANE_SIZE);
    TEST_ASSERT_EACH_EQUAL_HEX8(0xFF, s_pic.plane[0], 8000);
    TEST_ASSERT_EQUAL_MEMORY(s_ref.plane[0] + 8000, s_pic.plane[0] + 8000, 192); /* bajty za obrazem */
    TEST_ASSERT_EQUAL_INT(0x05, vram_draw_code(&s_pic, 100, 50) & 0x05);
}

/** @brief Čára a obdélník: konce, oříznutí a počet bodů. */
static void test_shapes(void)
{
    vram_draw_mask_line(s_mask, 320, 10, 10, 20, 13);
    TEST_ASSERT_EQUAL_INT(11, marked());
    TEST_ASSERT_EQUAL_INT(1, s_mask[10 * 320 + 10]);
    TEST_ASSERT_EQUAL_INT(1, s_mask[13 * 320 + 20]);
    memset(s_mask, 0, sizeof(s_mask));
    vram_draw_mask_line(s_mask, 320, 5, 5, 5, 5);
    TEST_ASSERT_EQUAL_INT(1, marked());
    memset(s_mask, 0, sizeof(s_mask));
    vram_draw_mask_line(s_mask, 320, -50, 3, 400, 3);
    TEST_ASSERT_EQUAL_INT(320, marked());
    memset(s_mask, 0, sizeof(s_mask));
    vram_draw_mask_rect(s_mask, 640, 639, 199, 630, 190, false);
    TEST_ASSERT_EQUAL_INT(36, marked());
    TEST_ASSERT_EQUAL_INT(0, s_mask[195 * 640 + 635]);
    memset(s_mask, 0, sizeof(s_mask));
    vram_draw_mask_rect(s_mask, 640, -5, -5, 1, 2, true);
    TEST_ASSERT_EQUAL_INT(2 * 3, marked());
    memset(s_mask, 0, sizeof(s_mask));
    vram_draw_mask_rect(s_mask, 640, -9, 0, -3, 300, true);
    vram_draw_mask_rect(s_mask, 640, 0, 200, 9, 220, true);
    TEST_ASSERT_EQUAL_INT(0, marked());
}

/** @brief Výplň zůstane za hranicí a nepronikne úhlopříčkou. */
static void test_fill(void)
{
    static const int modes[2] = {2, 6};
    for (int m = 0; m < 2; m++) {
        memset(&s_pic, 0, sizeof(s_pic));
        s_pic.dmd = (uint8_t)modes[m];
        s_pic.plane_mask = 0x0F;
        const int w = vram_draw_width(modes[m]);
        memset(s_mask, 0, sizeof(s_mask));
        vram_draw_mask_rect(s_mask, w, 50, 40, 60, 50, false);
        s_mask[40 * w + 50] = 0; /* roh chybí: jen úhlopříčné spojení */
        const st_VRAM_DRAW_BRUSH b = {3, 0x0F, VRAM_DRAW_PSET};
        vram_draw_apply(&s_pic, s_mask, &b);
        memset(s_mask, 0, sizeof(s_mask));
        vram_draw_mask_fill(s_mask, &s_pic, 55, 45);
        TEST_ASSERT_EQUAL_INT(81, marked());
        memset(s_mask, 0, sizeof(s_mask));
        vram_draw_mask_fill(s_mask, &s_pic, 0, 0);
        TEST_ASSERT_EQUAL_INT(w * 200 - 81 - 39, marked());
        memset(s_mask, 0, sizeof(s_mask));
        vram_draw_mask_fill(s_mask, &s_pic, w, 0);
        TEST_ASSERT_EQUAL_INT(0, marked());
    }
}

/** @brief Kopie a vložení: přesně tytéž body, oříznutí na okraji, prázdný výřez. */
static void test_copy_paste(void)
{
    static const int modes[4] = {0, 2, 4, 6};
    for (int m = 0; m < 4; m++) {
        setUp();
        s_pic.dmd = s_ref.dmd = (uint8_t)modes[m];
        const int w = vram_draw_width(modes[m]);
        vram_draw_copy(&s_pic, 30, 20, 13, 9, &s_clip);
        TEST_ASSERT_EQUAL_INT(18, s_clip.w);
        TEST_ASSERT_EQUAL_INT(12, s_clip.h);
        const st_VRAM_DRAW_BRUSH b = {0, 0x0F, VRAM_DRAW_PSET};
        vram_draw_paste(&s_pic, &s_clip, w - 10, 195, &b);
        for (int y = 0; y < 200; y++) {
            for (int x = 0; x < w; x++) {
                const bool in = x >= w - 10 && y >= 195;
                TEST_ASSERT_EQUAL_INT(vram_draw_code(&s_ref, in ? x - (w - 10) + 13 : x, in ? y - 195 + 9 : y), vram_draw_code(&s_pic, x, y));
            }
        }
        vram_draw_copy(&s_pic, -5, -5, 2, 2, &s_clip2);
        TEST_ASSERT_EQUAL_INT(3, s_clip2.w);
        TEST_ASSERT_EQUAL_INT(3, s_clip2.h);
        vram_draw_copy(&s_pic, w, 0, w + 5, 5, &s_clip2);
        TEST_ASSERT_EQUAL_INT(0, s_clip2.w);
    }
    /* dvakrát EXOR = původní stav */
    setUp();
    s_pic.dmd = 2;
    vram_draw_copy(&s_pic, 0, 0, 99, 99, &s_clip);
    const st_VRAM_DRAW_BRUSH x = {0, 0x0F, VRAM_DRAW_EXOR};
    vram_draw_paste(&s_pic, &s_clip, 150, 50, &x);
    TEST_ASSERT_NOT_EQUAL(0, memcmp(s_ref.plane, s_pic.plane, sizeof(s_pic.plane)));
    vram_draw_paste(&s_pic, &s_clip, 150, 50, &x);
    TEST_ASSERT_EQUAL_MEMORY(s_ref.plane, s_pic.plane, sizeof(s_pic.plane));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ops_match_wf);
    RUN_TEST(test_plane_mask);
    RUN_TEST(test_shapes);
    RUN_TEST(test_fill);
    RUN_TEST(test_copy_paste);
    return UNITY_END();
}
