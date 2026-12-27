/**
 * @file   test_vram_view.c
 * @brief  Testy pohledů okna VRAM Viewer (vram_view.c): rozvržení, obraz a údaje o bodu.
 *
 * Shodu grafických režimů s emulátorem hlídá test knihovny `vram_sim`; tady se ověřuje, že
 * údaje o bodu odpovídají obrazu v každém bodě všech pohledů a že adresa CPU z údajů vede
 * při čtení knihovnou `vram_sim` na týž bajt.
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#include <stdio.h>
#include <string.h>

#include "unity.h"

#include "emulator/debugger/vram_view/vram_view.h"

static st_VRAM_VIEW_SNAP s_snap;
static st_VRAM_VIEW_OPTS s_opts;
static uint8_t s_img[VRAM_VIEW_PIXELS_MAX];

/** @brief Náhodné roviny, zapnutý scroll okna (řádky 32 až 111 o 8 řádků), paleta s různými barvami. */
void setUp(void)
{
    uint32_t r = 0x2545F491u;
    memset(&s_snap, 0, sizeof(s_snap));
    for (int p = 0; p < 4; p++) {
        for (int i = 0; i < VRAM_SIM_PLANE_SIZE; i++) {
            r ^= r << 13;
            r ^= r >> 17;
            r ^= r << 5;
            s_snap.plane[p][i] = (uint8_t)(r >> 9);
        }
    }
    s_snap.valid = true;
    s_snap.has_exvram = 1;
    s_snap.palette = (st_VRAM_SIM_PALETTE){ { 3, 14, 5, 8 }, 2 };
    s_snap.scroll_ssa = 32 * 40;
    s_snap.scroll_sea = 112 * 40;
    s_snap.scroll_sw = 80 * 40;
    s_snap.scroll_sof = 8 * 40;
    s_snap.scroll_enabled = 1;
    for (unsigned i = 0; i < 25; i++) s_snap.text_row_off[i] = (uint16_t)(i * 40);
    vram_view_opts_default(&s_opts);
}

void tearDown(void)
{
}

/** @brief Barva z údajů o bodu = barva obrazu v každém bodě; mezera údaje nedává. */
static void check_pixels_match_image(const char *what)
{
    st_VRAM_VIEW_LAYOUT l;
    vram_view_layout(&s_snap, &s_opts, &l);
    TEST_ASSERT_TRUE(l.w * l.h <= VRAM_VIEW_PIXELS_MAX);
    vram_view_render(&s_snap, &s_opts, &l, s_img);
    for (int y = 0; y < l.h; y++) {
        for (int x = 0; x < l.w; x++) {
            st_VRAM_VIEW_PIXEL px;
            const bool ok = vram_view_pixel(&s_snap, &s_opts, &l, x, y, &px);
            const int want = s_img[y * l.w + x];
            if (ok != (want != VRAM_VIEW_NO_DATA) || (ok && px.igrb != want)) {
                char msg[160];
                snprintf(msg, sizeof(msg), "%s kind=%d dmd=%d x=%d y=%d image=%d pixel=%d", what, s_opts.kind, s_opts.dmd, x, y, want,
                         ok ? px.igrb : -1);
                TEST_FAIL_MESSAGE(msg);
            }
        }
    }
}

static void test_pixel_matches_image_all_modes(void)
{
    for (int kind = VRAM_VIEW_SCREEN; kind <= VRAM_VIEW_FRAMES; kind++) {
        for (int dmd = 0; dmd < 16; dmd++) {
            s_opts.kind = kind;
            s_opts.dmd = dmd;
            s_opts.scroll = VRAM_VIEW_SCROLL_MACHINE;
            s_opts.plane_mask = 0x0F;
            check_pixels_match_image("scroll");
            s_opts.scroll = VRAM_VIEW_SCROLL_OFF;
            s_opts.plane_mask = 0x06;
            check_pixels_match_image("masked");
        }
    }
}

static void test_pixel_matches_image_planes_raw(void)
{
    s_opts.kind = VRAM_VIEW_PLANES;
    check_pixels_match_image("planes");
    s_opts.kind = VRAM_VIEW_RAW;
    static const int widths[] = { 8, 40, 77, 80, 128 };
    for (unsigned i = 0; i < sizeof(widths) / sizeof(widths[0]); i++) {
        s_opts.raw_width = widths[i];
        s_opts.raw_plane = (int)(i % 4);
        check_pixels_match_image("raw");
    }
}

/** @brief Raw ukazuje i bajty za řádkem 200: poslední bajt roviny je v obraze, za ním nic. */
static void test_raw_reaches_last_byte(void)
{
    st_VRAM_VIEW_LAYOUT l;
    st_VRAM_VIEW_PIXEL px;
    s_opts.kind = VRAM_VIEW_RAW;
    s_opts.raw_plane = 2;
    vram_view_layout(&s_snap, &s_opts, &l);
    TEST_ASSERT_EQUAL_INT(320, l.w);
    TEST_ASSERT_EQUAL_INT(205, l.h); /* 8192 / 40 = 204,8 */
    TEST_ASSERT_TRUE(vram_view_pixel(&s_snap, &s_opts, &l, 31 * 8 + 7, 204, &px));
    TEST_ASSERT_EQUAL_HEX16(0x1FFF, px.byte[0].offset);
    TEST_ASSERT_EQUAL_INT(2, px.byte[0].plane);
    TEST_ASSERT_FALSE(vram_view_pixel(&s_snap, &s_opts, &l, 32 * 8, 204, &px));
}

/** @brief Přepsání režimu a scrollu stroj nemění a Follow machine ho zruší. */
static void test_follow_machine(void)
{
    s_snap.dmd = 0x02;
    TEST_ASSERT_TRUE(vram_view_follows_machine(&s_opts));
    TEST_ASSERT_EQUAL_INT(2, vram_view_dmd(&s_snap, &s_opts));
    s_opts.dmd = 6;
    TEST_ASSERT_FALSE(vram_view_follows_machine(&s_opts));
    TEST_ASSERT_EQUAL_INT(6, vram_view_dmd(&s_snap, &s_opts));
    vram_view_follow_machine(&s_opts);
    s_opts.scroll = VRAM_VIEW_SCROLL_OFF;
    TEST_ASSERT_FALSE(vram_view_follows_machine(&s_opts));
    vram_view_follow_machine(&s_opts);
    s_opts.plane_mask = 7;
    TEST_ASSERT_FALSE(vram_view_follows_machine(&s_opts));
    vram_view_follow_machine(&s_opts);
    TEST_ASSERT_TRUE(vram_view_follows_machine(&s_opts));
}

/** @brief Čtení CPU z adresy v údajích o bodu vrátí bajt bodu, ve všech režimech a obou rámcích. */
static void test_cpu_address_reads_the_byte(void)
{
    st_VRAM_VIEW_LAYOUT l;
    unsigned shifted = 0;
    for (int dmd = 0; dmd < 8; dmd++) {
        for (int bank = 0; bank < 2; bank++) {
            s_opts.dmd = dmd;
            s_snap.wfrf_vbank = (uint8_t)bank;
            vram_view_layout(&s_snap, &s_opts, &l);
            for (int y = 0; y < 200; y += 3) {
                for (int x = 0; x < 640; x += 37) {
                    st_VRAM_VIEW_PIXEL px;
                    TEST_ASSERT_TRUE(vram_view_pixel(&s_snap, &s_opts, &l, x, y, &px));
                    for (int i = 0; i < px.n; i++) {
                        const st_VRAM_VIEW_BYTE *b = &px.byte[i];
                        st_VRAM_SIM_STATE st;
                        memset(&st, 0, sizeof(st));
                        st.dmd = (uint8_t)dmd;
                        /* 640x200: rovina II a IV se volí lichou adresou, v RF je bit roviny I a III */
                        st.rf_plane = (uint8_t)(1u << ((dmd & 4) ? (b->plane & 2) : b->plane));
                        st.wfrf_vbank = (uint8_t)bank;
                        st.hwscroll_sof = s_snap.scroll_sof;
                        st.hwscroll_sw = s_snap.scroll_sw;
                        st.hwscroll_ssa = s_snap.scroll_ssa;
                        st.hwscroll_sea = s_snap.scroll_sea;
                        st.hwscroll_enabled = 1;
                        st.has_exvram = 1;
                        for (int p = 0; p < 4; p++) st.plane_data[p] = s_snap.plane[p];
                        TEST_ASSERT_TRUE(b->cpu_addr >= 0x8000);
                        TEST_ASSERT_EQUAL_HEX8(b->value, vram_sim_cpu_read(&st, (uint16_t)b->cpu_addr));
                        const int plain = (dmd & 4) ? 0x8000 + b->offset * 2 + (b->plane & 1) : 0x8000 + b->offset;
                        if (b->cpu_addr != plain) shifted++;
                    }
                }
            }
        }
    }
    TEST_ASSERT_GREATER_THAN_UINT(100, shifted); /* scroll se opravdu projevil */
}

/** @brief Vypnutý scroll čte VRAM od offsetu 0, podle stroje je v okně scrollu posunutá. */
static void test_scroll_off(void)
{
    st_VRAM_VIEW_LAYOUT l;
    st_VRAM_VIEW_PIXEL px;
    s_opts.dmd = 0;
    vram_view_layout(&s_snap, &s_opts, &l);
    TEST_ASSERT_TRUE(vram_view_pixel(&s_snap, &s_opts, &l, 0, 40, &px));
    TEST_ASSERT_EQUAL_HEX16(48 * 40, px.byte[0].offset);
    s_opts.scroll = VRAM_VIEW_SCROLL_OFF;
    TEST_ASSERT_TRUE(vram_view_pixel(&s_snap, &s_opts, &l, 0, 40, &px));
    TEST_ASSERT_EQUAL_HEX16(40 * 40, px.byte[0].offset);
}

/** @brief Text režimu MZ-700: buňka, kód a atribut z roviny I a adresy 0D000h a 0D800h. */
static void test_text_pixel(void)
{
    st_VRAM_VIEW_LAYOUT l;
    st_VRAM_VIEW_PIXEL px;
    s_snap.dmd = 0x08;
    s_snap.plane[0][0x1000 + 2 * 40 + 5] = 0x41;
    s_snap.plane[0][0x1800 + 2 * 40 + 5] = 0x71;
    vram_view_layout(&s_snap, &s_opts, &l);
    TEST_ASSERT_TRUE(vram_view_pixel(&s_snap, &s_opts, &l, (5 * 8 + 3) * 2, 2 * 8 + 1, &px));
    TEST_ASSERT_EQUAL_INT(5, px.cell_col);
    TEST_ASSERT_EQUAL_INT(2, px.cell_row);
    TEST_ASSERT_EQUAL_INT(2, px.n);
    TEST_ASSERT_EQUAL_HEX8(0x41, px.byte[0].value);
    TEST_ASSERT_EQUAL_HEX16(0xD055, px.byte[0].cpu_addr);
    TEST_ASSERT_EQUAL_HEX16(0x1055, px.byte[0].offset);
    TEST_ASSERT_EQUAL_HEX16(0x1855, px.byte[1].offset);
    TEST_ASSERT_EQUAL_HEX8(0x71, px.byte[1].value);
    TEST_ASSERT_EQUAL_HEX16(0xD855, px.byte[1].cpu_addr);
    TEST_ASSERT_EQUAL_UINT(1, vram_view_planes_used(&s_snap, &s_opts));
}

/** @brief Čtené roviny podle režimu a pohledu; volby mimo rozsah se opraví. */
static void test_planes_used_and_sanitize(void)
{
    s_opts.dmd = 1;
    TEST_ASSERT_EQUAL_HEX(0x0C, vram_view_planes_used(&s_snap, &s_opts));
    s_opts.dmd = 0;
    TEST_ASSERT_EQUAL_HEX(0x03, vram_view_planes_used(&s_snap, &s_opts));
    s_opts.kind = VRAM_VIEW_FRAMES;
    TEST_ASSERT_EQUAL_HEX(0x0F, vram_view_planes_used(&s_snap, &s_opts));

    s_opts = (st_VRAM_VIEW_OPTS){ 99, 77, 9, 0xFF, 8, 1 };
    vram_view_opts_sanitize(&s_opts);
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_SCREEN, s_opts.kind);
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_DMD_MACHINE, s_opts.dmd);
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_SCROLL_MACHINE, s_opts.scroll);
    TEST_ASSERT_EQUAL_HEX(0x0F, s_opts.plane_mask);
    TEST_ASSERT_EQUAL_INT(0, s_opts.raw_plane);
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_RAW_WIDTH_MIN, s_opts.raw_width);
}

/** @brief Barva kódu @p code v pohledu Screen režimu @p dmd (roviny se naplní tak, že bod 0, 0 má tento kód). */
static int color_of_code(int dmd, int code, int *entry)
{
    st_VRAM_VIEW_LAYOUT l;
    st_VRAM_VIEW_PIXEL px;
    s_opts.kind = VRAM_VIEW_SCREEN;
    s_opts.dmd = dmd;
    s_opts.scroll = VRAM_VIEW_SCROLL_OFF;
    vram_view_layout(&s_snap, &s_opts, &l);
    TEST_ASSERT_TRUE(vram_view_pixel(&s_snap, &s_opts, &l, 0, 0, &px));
    for (int k = 0; k < px.n; k++) s_snap.plane[px.byte[k].plane][px.byte[k].offset] = (uint8_t)((code >> k) & 1 ? 0xFF : 0x00);
    TEST_ASSERT_TRUE(vram_view_pixel(&s_snap, &s_opts, &l, 0, 0, &px));
    TEST_ASSERT_EQUAL_INT(code, px.code);
    vram_view_render(&s_snap, &s_opts, &l, s_img);
    TEST_ASSERT_EQUAL_INT(px.igrb, s_img[0]);
    if (entry) *entry = px.palette_entry;
    return px.igrb;
}

/** @brief Palety pohledu: barva kódu v každé z nich, vlastní PALGRP, a obraz shodný s údaji o bodu. */
static void test_palettes(void)
{
    int entry;
    s_opts.palette = VRAM_VIEW_PAL_IDENTITY;
    for (int c = 0; c < 16; c++) {
        TEST_ASSERT_EQUAL_INT(c, color_of_code(2, c, NULL));
        TEST_ASSERT_EQUAL_INT(c, color_of_code(3, c, NULL));
        TEST_ASSERT_EQUAL_INT(c & 3, color_of_code(0, c & 3, NULL));
    }
    s_opts.palette = VRAM_VIEW_PAL_BASIC;
    static const int four[4] = { 0, 1, 2, 15 };
    for (int c = 0; c < 4; c++) {
        TEST_ASSERT_EQUAL_INT(four[c], color_of_code(1, c, NULL));
        TEST_ASSERT_EQUAL_INT(four[c], color_of_code(6, c, NULL));
    }
    TEST_ASSERT_EQUAL_INT(0, color_of_code(4, 0, NULL));
    TEST_ASSERT_EQUAL_INT(15, color_of_code(4, 1, NULL));
    TEST_ASSERT_EQUAL_INT(11, color_of_code(2, 11, NULL));

    s_opts.palette = VRAM_VIEW_PAL_CUSTOM;
    static const int custom[4] = { 9, 10, 11, 4 };
    memcpy(s_opts.custom_plt, custom, sizeof(custom));
    s_opts.custom_palgrp = 1;
    TEST_ASSERT_EQUAL_INT(11, color_of_code(0, 2, &entry));
    TEST_ASSERT_EQUAL_INT(2, entry);
    TEST_ASSERT_EQUAL_INT(4, color_of_code(2, 7, &entry)); /* skupina 1: kód 7 = PLT3 */
    TEST_ASSERT_EQUAL_INT(3, entry);
    TEST_ASSERT_EQUAL_INT(8, color_of_code(2, 8, &entry)); /* skupina stroje 2 už přes paletu nejde */
    TEST_ASSERT_EQUAL_INT(-1, entry);

    for (int p = 0; p < VRAM_VIEW_PAL_COUNT; p++) {
        s_opts.palette = p;
        for (int dmd = 0; dmd < 8; dmd++) {
            s_opts.dmd = dmd;
            check_pixels_match_image("palette");
        }
    }
}

/** @brief Šedá: nejvyšší kód režimu je bílá, stupně rostou; jinde platí barvy displeje. */
static void test_gray_colors(void)
{
    uint32_t rgb[16];
    static const int top[8] = { 3, 3, 15, 15, 1, 1, 3, 3 };
    for (int i = 0; i < 16; i++) s_snap.color_rgb[i] = 0x123400u + (uint32_t)i;
    s_opts.palette = VRAM_VIEW_PAL_GRAY;
    for (int dmd = 0; dmd < 8; dmd++) {
        s_opts.dmd = dmd;
        vram_view_colors(&s_snap, &s_opts, rgb);
        TEST_ASSERT_EQUAL_HEX32(0x000000, rgb[0]);
        TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, rgb[top[dmd]]);
        for (int i = 1; i <= top[dmd]; i++) TEST_ASSERT_TRUE(rgb[i] > rgb[i - 1]);
    }
    s_opts.dmd = 8;
    vram_view_colors(&s_snap, &s_opts, rgb);
    TEST_ASSERT_EQUAL_HEX32(0x123405, rgb[5]);
    s_opts.dmd = 0;
    s_opts.kind = VRAM_VIEW_PLANES;
    vram_view_colors(&s_snap, &s_opts, rgb);
    TEST_ASSERT_EQUAL_HEX32(0x12340F, rgb[15]);
}

/** @brief Položky, které režim používá, a registry, které by zápis změnil. */
static void test_palette_used_and_diff(void)
{
    static const unsigned used[8] = { 0x0F, 0x0F, 0x0F, 0x04, 0x03, 0x03, 0x0F, 0x09 };
    for (int dmd = 0; dmd < 8; dmd++) TEST_ASSERT_EQUAL_HEX(used[dmd], vram_view_palette_used(dmd, 2));
    const st_VRAM_SIM_PALETTE a = { { 1, 2, 3, 4 }, 1 }, b = { { 9, 9, 3, 9 }, 2 };
    TEST_ASSERT_EQUAL_HEX(0x0B, vram_view_palette_diff(&a, 0, &b, 0));
    TEST_ASSERT_EQUAL_HEX(0x03, vram_view_palette_diff(&a, 4, &b, 0));
    TEST_ASSERT_EQUAL_HEX(0x0B | VRAM_VIEW_DIFF_PALGRP, vram_view_palette_diff(&a, 2, &b, 2));
    TEST_ASSERT_EQUAL_HEX(0x09, vram_view_palette_diff(&a, 7, &b, 7));
    TEST_ASSERT_EQUAL_HEX(0, vram_view_palette_diff(&a, 0, &b, 8));
    TEST_ASSERT_EQUAL_HEX(0, vram_view_palette_diff(&a, 2, &a, 2));
}

/** @brief Paleta patří k Follow machine, vlastní hodnoty přežijí a mimo rozsah se opraví. */
static void test_palette_follow_and_sanitize(void)
{
    s_opts.palette = VRAM_VIEW_PAL_CUSTOM;
    s_opts.custom_plt[1] = 7;
    TEST_ASSERT_FALSE(vram_view_follows_machine(&s_opts));
    vram_view_follow_machine(&s_opts);
    TEST_ASSERT_TRUE(vram_view_follows_machine(&s_opts));
    TEST_ASSERT_EQUAL_INT(7, s_opts.custom_plt[1]);
    s_opts.palette = VRAM_VIEW_PAL_COUNT;
    s_opts.custom_plt[0] = 0x1F;
    s_opts.custom_palgrp = 7;
    vram_view_opts_sanitize(&s_opts);
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_PAL_MACHINE, s_opts.palette);
    TEST_ASSERT_EQUAL_INT(15, s_opts.custom_plt[0]);
    TEST_ASSERT_EQUAL_INT(3, s_opts.custom_palgrp);
}

/** @brief RGBA: bod přes zvětšení a poměr stran, pořadí složek, průhledné body bez dat, nic za koncem. */
static void test_rgba(void)
{
    const st_VRAM_VIEW_LAYOUT l = {.w = 2, .h = 2, .y_aspect = 2};
    const uint8_t img[4] = {1, VRAM_VIEW_NO_DATA, 15, 0};
    uint32_t rgb[16] = {0};
    rgb[0] = 0x010203;
    rgb[1] = 0x112233;
    rgb[15] = 0xAABBCC;
    static const uint8_t want[4][4] = {{0x11, 0x22, 0x33, 0xFF}, {0, 0, 0, 0}, {0xAA, 0xBB, 0xCC, 0xFF}, {1, 2, 3, 0xFF}};
    for (int scale = 1; scale <= 3; scale++) {
        uint8_t out[6 * 12 * 4 + 1];
        memset(out, 0x5A, sizeof(out));
        vram_view_rgba(&l, img, rgb, scale, out);
        const int w = 2 * scale, h = 4 * scale;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                TEST_ASSERT_EQUAL_HEX8_ARRAY(want[(y / (2 * scale)) * 2 + x / scale], out + (y * w + x) * 4, 4);
        TEST_ASSERT_EQUAL_HEX8(0x5A, out[w * h * 4]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_pixel_matches_image_all_modes);
    RUN_TEST(test_pixel_matches_image_planes_raw);
    RUN_TEST(test_raw_reaches_last_byte);
    RUN_TEST(test_follow_machine);
    RUN_TEST(test_cpu_address_reads_the_byte);
    RUN_TEST(test_scroll_off);
    RUN_TEST(test_text_pixel);
    RUN_TEST(test_planes_used_and_sanitize);
    RUN_TEST(test_palettes);
    RUN_TEST(test_gray_colors);
    RUN_TEST(test_palette_used_and_diff);
    RUN_TEST(test_palette_follow_and_sanitize);
    RUN_TEST(test_rgba);
    return UNITY_END();
}
