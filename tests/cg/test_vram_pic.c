/**
 * @file   test_vram_pic.c
 * @brief  Testy obrázku VRAM mimo stroj (vram_pic.c): soubor JSON, převod z RGBA, text ASM a hex.
 *
 * Převod se ověřuje vykreslením výsledku knihovnou `vram_sim`, pořadí bajtů exportu čtením přes
 * simulaci CPU téže knihovny.
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "unity.h"

#include "emulator/debugger/vram_view/vram_pic.h"

/** @brief Barvy schématu Normal (display.c). */
static const uint32_t k_rgb[16] = {0x000000, 0x4040ac, 0xd03400, 0xb40c8c, 0x406c00, 0x24ccff, 0xe8d430, 0xd0d0d0,
                                   0x848484, 0x008ce8, 0xff0000, 0xf054cc, 0x54ff54, 0x80ffff, 0xffff28, 0xffffff};
static st_VRAM_PIC s_pic, s_back;
static uint32_t s_seed;

/** @brief Další pseudonáhodné číslo. */
static uint32_t rnd(void)
{
    s_seed ^= s_seed << 13;
    s_seed ^= s_seed >> 17;
    s_seed ^= s_seed << 5;
    return s_seed >> 5;
}

void setUp(void)
{
    s_seed = 0x2545F491u;
    memset(&s_back, 0, sizeof(s_back));
    memset(&s_pic, 0, sizeof(s_pic));
    for (int p = 0; p < 4; p++)
        for (int i = 0; i < VRAM_SIM_PLANE_SIZE; i++) s_pic.plane[p][i] = (uint8_t)rnd();
    s_pic.plane_mask = 0x0F;
    s_pic.dmd = 2;
    s_pic.palette = (st_VRAM_SIM_PALETTE){{3, 14, 5, 8}, 2};
    s_pic.border = 9;
}

void tearDown(void)
{
}

/** @brief Stav knihovny vram_sim nad rovinami obrázku. */
static st_VRAM_SIM_STATE sim(const st_VRAM_PIC *p)
{
    st_VRAM_SIM_STATE s;
    memset(&s, 0, sizeof(s));
    s.dmd = p->dmd;
    s.has_exvram = 1;
    for (int i = 0; i < 4; i++) s.plane_data[i] = p->plane[i];
    return s;
}

/** @brief Vykreslí obrázek do barev IGRB; vrací šířku plochy. */
static int render(const st_VRAM_PIC *p, uint8_t *out)
{
    const st_VRAM_SIM_STATE s = sim(p);
    const int w = (p->dmd & 4) ? 640 : 320;
    uint8_t col[VRAM_SIM_CODE_COUNT];
    vram_sim_code_colors(p->dmd, &p->palette, col);
    TEST_ASSERT_EQUAL_INT(1, vram_sim_render_codes(&s, VRAM_SIM_PLANE_MASK_ALL, out, (size_t)w));
    for (int i = 0; i < w * 200; i++) out[i] = col[out[i]];
    return w;
}

/** @brief Zapíše barvu 0xRRGGBB jako neprůhledný bod. */
static void put(uint8_t *rgba, int i, uint32_t c)
{
    rgba[i * 4] = (uint8_t)(c >> 16);
    rgba[i * 4 + 1] = (uint8_t)(c >> 8);
    rgba[i * 4 + 2] = (uint8_t)c;
    rgba[i * 4 + 3] = 255;
}

/** @brief Volby převodu s výběrem palety. */
static st_VRAM_PIC_CONVERT conv(int dmd)
{
    st_VRAM_PIC_CONVERT c;
    memset(&c, 0, sizeof(c));
    c.dmd = dmd;
    c.best_palette = true;
    c.palette = (st_VRAM_SIM_PALETTE){{7, 7, 7, 7}, 3};
    c.border = 4;
    memcpy(c.rgb, k_rgb, sizeof(c.rgb));
    return c;
}

/** @brief Uložený obrázek se načte beze změny, se všemi povolenými skupinami rovin. */
static void test_json_roundtrip(void)
{
    static const uint8_t cases[4][2] = {{0x0F, 2}, {0x03, 4}, {0x0C, 1}, {0x03, 8}};
    for (int k = 0; k < 4; k++) {
        s_pic.plane_mask = cases[k][0];
        s_pic.dmd = cases[k][1];
        char *t = vram_pic_to_json(&s_pic);
        TEST_ASSERT_EQUAL_INT(VRAM_PIC_OK, vram_pic_from_json(t, strlen(t), &s_back));
        TEST_ASSERT_EQUAL_HEX8(s_pic.plane_mask, s_back.plane_mask);
        TEST_ASSERT_EQUAL_INT(s_pic.dmd, s_back.dmd);
        TEST_ASSERT_EQUAL_MEMORY(&s_pic.palette, &s_back.palette, sizeof(s_pic.palette));
        TEST_ASSERT_EQUAL_INT(9, s_back.border);
        for (int p = 0; p < 4; p++)
            if (s_pic.plane_mask >> p & 1) TEST_ASSERT_EQUAL_MEMORY(s_pic.plane[p], s_back.plane[p], VRAM_SIM_PLANE_SIZE);
        g_free(t);
    }
}

/** @brief Načte text po záměně @p from za @p to. */
static en_VRAM_PIC_ERR with(const char *from, const char *to)
{
    char *t = vram_pic_to_json(&s_pic);
    char **parts = g_strsplit(t, from, -1);
    TEST_ASSERT_TRUE_MESSAGE(parts[0] && parts[1], from);
    char *changed = g_strjoinv(to, parts);
    const en_VRAM_PIC_ERR e = vram_pic_from_json(changed, strlen(changed), &s_back);
    g_free(changed);
    g_strfreev(parts);
    g_free(t);
    return e;
}

/** @brief Vadné soubory se odmítnou s důvodem a cíl se nezmění. */
static void test_json_errors(void)
{
    s_back.border = 0x55;
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_FORMAT, vram_pic_from_json("", 0, &s_back));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_FORMAT, vram_pic_from_json("[1]", 3, &s_back));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_FORMAT, vram_pic_from_json("{", 1, &s_back));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_FORMAT, with("mz800emu-vram-picture", "mz800emu-pcg-project"));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_FORMAT, with("MZ-800\"", "MZ-1500\""));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_VERSION, with("\"version\" : 1", "\"version\" : 2"));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_FORMAT, with("\"version\" : 1", "\"version\" : \"1\""));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_DATA, with("\"dmd\" : 2", "\"dmd\" : 16"));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_DATA, with("\"dmd\" : 2", "\"dmd\" : 2.5"));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_DATA, with("\"border\"", "\"bordel\""));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_DATA, with("\"palgrp\" : 2", "\"palgrp\" : 4"));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_DATA, with("\"IV\"", "\"V\""));   /* tři roviny */
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_DATA, with("\"IV\" : \"", "\"IV\" : \" "));
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_DATA, with("\"IV\" : \"", "\"IV\" : \"AAAA"));
    s_pic.plane_mask = 0x03; /* režim 2 potřebuje všechny roviny */
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_ERR_DATA, with("\"dmd\"", "\"dmd\""));
    TEST_ASSERT_EQUAL_HEX8(0x55, s_back.border);
    s_pic.plane_mask = 0x0F;
    TEST_ASSERT_EQUAL_INT(VRAM_PIC_OK, with("\"border\"", "\"extra\" : [1, {}],\n  \"border\"")); /* neznámý člen */
}

/** @brief Obrázek z barev stroje se převede přesně a vybere právě jeho barvy. */
static void test_convert_exact(void)
{
    static const uint8_t cols[4] = {1, 6, 10, 15};
    static const int modes[6] = {0, 1, 2, 4, 5, 6};
    static uint8_t src[640 * 400 * 4], img[640 * 200], want[640 * 200];
    for (int m = 0; m < 6; m++) {
        const int w = (modes[m] & 4) ? 640 : 320;
        const int n = 1 << vram_sim_bits_per_pixel(vram_sim_decode_mode((uint8_t)modes[m]));
        for (int i = 0; i < w * 200; i++) {
            want[i] = n == 16 ? (uint8_t)(rnd() & 15) : cols[(rnd() % (unsigned)n) + (n == 2 ? 1 : 0)];
            put(src, i, k_rgb[want[i]]);
        }
        const st_VRAM_PIC_CONVERT c = conv(modes[m]);
        bool exact = false;
        TEST_ASSERT_TRUE(vram_pic_from_rgba(src, w, 200, &c, &s_back, &exact));
        TEST_ASSERT_TRUE(exact);
        TEST_ASSERT_EQUAL_INT(modes[m], s_back.dmd);
        TEST_ASSERT_EQUAL_INT(4, s_back.border);
        TEST_ASSERT_EQUAL_HEX8(vram_pic_mode_planes(modes[m]), s_back.plane_mask);
        if (n == 4) TEST_ASSERT_EQUAL_MEMORY(cols, s_back.palette.plt, 4);
        if (n == 2) {
            TEST_ASSERT_EQUAL_MEMORY(cols + 1, s_back.palette.plt, 2);
            TEST_ASSERT_EQUAL_INT(7, s_back.palette.plt[2]); /* nepoužité položky zůstanou */
        }
        TEST_ASSERT_EQUAL_INT(w, render(&s_back, img));
        TEST_ASSERT_EQUAL_MEMORY(want, img, (size_t)w * 200);

        /* totéž po zdvojení řádků (tvar, který ukládá Save picture v režimech 640x200) nebo bodů i řádků */
        for (int y = 0; y < 400; y++)
            for (int x = 0; x < 640; x++) put(src, y * 640 + x, k_rgb[want[(y / 2) * w + x / (640 / w)]]);
        memset(&s_pic, 0, sizeof(s_pic));
        TEST_ASSERT_TRUE(vram_pic_from_rgba(src, 640, 400, &c, &s_pic, &exact));
        TEST_ASSERT_TRUE(exact);
        TEST_ASSERT_EQUAL_MEMORY(&s_back, &s_pic, sizeof(s_pic));
    }
}

/** @brief Pevná paleta: vybírá se jen z jejích barev, i v režimu se 16 barvami přes PALGRP. */
static void test_convert_fixed_palette(void)
{
    static uint8_t src[320 * 200 * 4], img[640 * 200];
    for (int i = 0; i < 320 * 200; i++) put(src, i, i < 32000 ? 0xF00000 : 0x101010);
    st_VRAM_PIC_CONVERT c = conv(0);
    c.best_palette = false;
    c.palette = (st_VRAM_SIM_PALETTE){{15, 0, 10, 5}, 0};
    bool exact = true;
    TEST_ASSERT_TRUE(vram_pic_from_rgba(src, 320, 200, &c, &s_back, &exact));
    TEST_ASSERT_FALSE(exact);
    TEST_ASSERT_EQUAL_MEMORY(&c.palette, &s_back.palette, sizeof(c.palette));
    render(&s_back, img);
    TEST_ASSERT_EQUAL_INT(10, img[0]);
    TEST_ASSERT_EQUAL_INT(0, img[32000]);

    c.dmd = 2;
    c.palette = (st_VRAM_SIM_PALETTE){{12, 12, 12, 12}, 2}; /* kódy 8 až 11 mají barvu 12, červená 10 chybí */
    TEST_ASSERT_TRUE(vram_pic_from_rgba(src, 320, 200, &c, &s_back, &exact));
    render(&s_back, img);
    TEST_ASSERT_EQUAL_INT(2, img[0]);
}

/** @brief Jiný poměr stran: obrázek je na středu, okolí černé; průhledné body jsou černé. */
static void test_convert_scaling(void)
{
    static uint8_t src[200 * 200 * 4], img[640 * 200];
    for (int i = 0; i < 200 * 200; i++) put(src, i, 0xFFFFFF);
    src[3] = 0; /* levý horní bod průhledný */
    st_VRAM_PIC_CONVERT c = conv(0);
    TEST_ASSERT_TRUE(vram_pic_from_rgba(src, 200, 200, &c, &s_back, NULL));
    render(&s_back, img);
    /* čtverec: 200 řádků, 200 sloupců od 60 */
    TEST_ASSERT_EQUAL_INT(0, img[5 * 320 + 59]);
    TEST_ASSERT_EQUAL_INT(15, img[5 * 320 + 60]);
    TEST_ASSERT_EQUAL_INT(15, img[5 * 320 + 259]);
    TEST_ASSERT_EQUAL_INT(0, img[5 * 320 + 260]);
    TEST_ASSERT_EQUAL_INT(0, img[60]);
    TEST_ASSERT_EQUAL_INT(15, img[61]);

    /* pruh 200 x 50 v režimu 640x200: celá šířka, 80 řádků uprostřed */
    c.dmd = 6;
    TEST_ASSERT_TRUE(vram_pic_from_rgba(src, 200, 50, &c, &s_back, NULL));
    render(&s_back, img);
    TEST_ASSERT_EQUAL_INT(0, img[59 * 640 + 300]);
    TEST_ASSERT_EQUAL_INT(15, img[60 * 640 + 300]);
    TEST_ASSERT_EQUAL_INT(15, img[139 * 640 + 639]);
    TEST_ASSERT_EQUAL_INT(0, img[140 * 640 + 300]);

    /* krajní tvary a neplatné vstupy */
    uint8_t *line = g_malloc0(VRAM_PIC_SRC_MAX * 4);
    TEST_ASSERT_TRUE(vram_pic_from_rgba(line, VRAM_PIC_SRC_MAX, 1, &c, &s_back, NULL));
    TEST_ASSERT_TRUE(vram_pic_from_rgba(line, 1, VRAM_PIC_SRC_MAX, &c, &s_back, NULL));
    TEST_ASSERT_TRUE(vram_pic_from_rgba(line, 1, 1, &c, &s_back, NULL));
    TEST_ASSERT_FALSE(vram_pic_from_rgba(line, 0, 1, &c, &s_back, NULL));
    TEST_ASSERT_FALSE(vram_pic_from_rgba(line, VRAM_PIC_SRC_MAX + 1, 1, &c, &s_back, NULL));
    TEST_ASSERT_FALSE(vram_pic_from_rgba(NULL, 1, 1, &c, &s_back, NULL));
    static const int bad[4] = {-1, 3, 7, 8};
    for (int i = 0; i < 4; i++) {
        c.dmd = bad[i];
        TEST_ASSERT_FALSE(vram_pic_from_rgba(line, 1, 1, &c, &s_back, NULL));
    }
    g_free(line);
}

/** @brief Bajty exportu jdou v pořadí adres CPU od 8000h ve všech grafických režimech. */
static void test_export_order(void)
{
    for (int dmd = 0; dmd < 8; dmd++) {
        s_pic.dmd = (uint8_t)dmd;
        char *t = vram_pic_export_text(&s_pic, VRAM_PIC_TEXT_HEX, NULL);
        TEST_ASSERT_NOT_NULL(t);
        st_VRAM_SIM_STATE s = sim(&s_pic);
        const unsigned mask = vram_pic_mode_planes(dmd);
        const int step = (dmd & 4) ? 2 : 1, total = (dmd & 4) ? 16000 : 8000;
        char **lines = g_strsplit(t, "\n", -1);
        int ln = 2;
        for (int pl = 0; pl < 4; pl += step) {
            if (!(mask >> pl & 1)) continue;
            s.rf_plane = (uint8_t)(1u << pl);
            s.wfrf_vbank = (uint8_t)((dmd & 2) ? 0 : pl >> 1);
            ln++; /* nadpis bloku */
            for (int i = 0; i < total; i += 20, ln++) {
                TEST_ASSERT_EQUAL_INT(i, (int)strtol(lines[ln], NULL, 16));
                for (int k = 0; k < 20; k++)
                    TEST_ASSERT_EQUAL_HEX8(vram_sim_cpu_read(&s, (uint16_t)(0x8000 + i + k)), (uint8_t)strtol(lines[ln] + 5 + k * 3, NULL, 16));
            }
        }
        TEST_ASSERT_EQUAL_STRING("", lines[ln]);
        g_strfreev(lines);
        g_free(t);
    }
    s_pic.dmd = 8;
    TEST_ASSERT_NULL(vram_pic_export_text(&s_pic, VRAM_PIC_TEXT_HEX, NULL));
}

/** @brief Zdroj ASM: návěští, hodnoty portů a tvar řádků. */
static void test_export_asm(void)
{
    s_pic.dmd = 0;
    s_pic.plane[0][0] = 0xFF;
    s_pic.plane[0][1] = 0x05;
    char *t = vram_pic_export_text(&s_pic, VRAM_PIC_TEXT_ASM, "logo");
    TEST_ASSERT_NOT_NULL(strstr(t, "logo_dmd:\n        DB 000h  ; port 0CEh\n"));
    TEST_ASSERT_NOT_NULL(strstr(t, "logo_palette:\n        DB 003h,01Eh,025h,038h,042h  ; port 0F0h\n"));
    TEST_ASSERT_NOT_NULL(strstr(t, "logo_border:\n        DB 009h  ; port 06CFh\n"));
    TEST_ASSERT_NOT_NULL(strstr(t, "logo_I:\n        DB 0FFh,005h,"));
    TEST_ASSERT_NOT_NULL(strstr(t, "  ; row 199\n"));
    TEST_ASSERT_NOT_NULL(strstr(t, "logo_II:\n"));
    TEST_ASSERT_NULL(strstr(t, "logo_III:\n"));
    g_free(t);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_json_roundtrip);
    RUN_TEST(test_json_errors);
    RUN_TEST(test_convert_exact);
    RUN_TEST(test_convert_fixed_palette);
    RUN_TEST(test_convert_scaling);
    RUN_TEST(test_export_order);
    RUN_TEST(test_export_asm);
    return UNITY_END();
}
