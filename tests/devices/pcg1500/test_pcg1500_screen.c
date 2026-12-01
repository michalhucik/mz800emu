/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_pcg1500_screen.c
 * @brief Testy čistého modulu mapy obrazovky MZ-1500 (mz1500_pcg_screen.c).
 *
 * Pokrytí:
 *  - skládání bodu ve vrstvě All proti referenční funkci ref_model() (opis pravidla e2e
 *    testu `tests/mcp/test_mz1500_pcg_colors.py`, `_model()`) na téže sadě buněk a stránkách
 *    P1 až P6, všech 64 000 bodů;
 *  - ručně spočítané body (stránky P1 až P5, vrstvy PCG a Text), volba palety identita,
 *    bity 9 a 8 kódu PCG, sada 2 CG-ROM;
 *  - buňky 1000 až 1023 se nečtou;
 *  - údaje o buňce a převod na RGBA.
 *
 * Standalone test: modul nezávisí na emulátoru ani na MZARCH. CG-ROM je syntetická se
 * stejnými tvary znaků, které e2e test ověřuje ve skutečné CG-ROM (00h mezera, 43h plný,
 * 7Bh levá polovina, levý bod textu = bit 0).
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.h"


/* ===== Sada buněk a znaků (opis e2e testu) ===== */

/** @brief Display kódy znaků CG-ROM: mezera, plný znak, levá polovina (body 0 až 3). */
#define CH_SPACE 0x00
#define CH_FULL  0x43
#define CH_LEFT  0x7B

/** @brief Buňka bez PCG (v e2e testu `None`). */
#define NO_PCG (-1)

/** @brief Jedna buňka sady: sloupec, řádek, znak, popředí, pozadí, kód PCG nebo NO_PCG. */
typedef struct st_CELL {
    unsigned col, row;
    uint8_t ch;
    unsigned fg, bg;
    int pcg;
} st_CELL;

/** @brief Znak PCG sady: kód, index barvy bodů s jedničkou, 8 bajtů vzoru (levý bod bit 7). */
typedef struct st_PCG_DEF {
    unsigned code;
    unsigned idx;
    uint8_t pat[8];
} st_PCG_DEF;

/** @brief Opis `PCG_DEFS` e2e testu: 10h + k plný index k, 18h, 19h, 119h, 219h, 3FFh. */
static const st_PCG_DEF k_pcg_defs[] = {
    {0x10, 0, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x11, 1, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x12, 2, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x13, 3, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x14, 4, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x15, 5, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x16, 6, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x17, 7, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x18, 2, {0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00}},
    {0x19, 7, {0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0}},
    {0x119, 1, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x219, 4, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {0x3FF, 6, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
};

#define PCG_DEFS_N (sizeof(k_pcg_defs) / sizeof(k_pcg_defs[0]))

/** @brief Sada buněk (opis `_cells()` e2e testu). */
static st_CELL g_cells[64];
static unsigned g_ncells;

static void add_cell(unsigned col, unsigned row, uint8_t ch, unsigned fg, unsigned bg, int pcg)
{
    g_cells[g_ncells].col = col;
    g_cells[g_ncells].row = row;
    g_cells[g_ncells].ch = ch;
    g_cells[g_ncells].fg = fg;
    g_cells[g_ncells].bg = bg;
    g_cells[g_ncells].pcg = pcg;
    g_ncells++;
}

/** @brief Naplní g_cells stejně jako `_cells()` v e2e testu. */
static void make_cells(void)
{
    static const int pcgs[6] = {NO_PCG, 0x10, 0x12, 0x15, 0x18, 0x19};
    static const uint8_t rows_ch[3] = {CH_SPACE, CH_FULL, CH_LEFT};
    static const struct { uint8_t ch; unsigned fg, bg; int pcg; } extra[8] = {
        {CH_FULL, 0, 1, 0x12}, {CH_FULL, 0, 1, 0x10}, {CH_LEFT, 0, 3, 0x15},
        {CH_SPACE, 6, 4, 0x10}, {CH_SPACE, 6, 7, 0x19}, {CH_LEFT, 5, 2, 0x18},
        {CH_FULL, 3, 0, NO_PCG}, {CH_LEFT, 1, 6, NO_PCG}
    };
    static const int row8[4] = {0x19, 0x119, 0x219, 0x3FF};

    g_ncells = 0;
    /* řádek 0: pruh pozadí 0 až 7 bez PCG */
    for (unsigned k = 0; k < 8; k++) {
        add_cell(k, 0, CH_SPACE, 7, k, NO_PCG);
    }
    /* řádky 2 až 4: text x PCG x pozadí, popředí 6 */
    for (unsigned r = 0; r < 3; r++) {
        unsigned col = 0;
        for (unsigned p = 0; p < 6; p++) {
            for (unsigned bg = 0; bg < 2; bg++) {
                add_cell(col, 2 + r, rows_ch[r], 6, bg, pcgs[p]);
                col += 2;
            }
        }
    }
    /* řádek 6: popředí s barvou 0 nad PCG, další pozadí pod indexem 0 */
    for (unsigned i = 0; i < 8; i++) {
        add_cell(2 * i, 6, extra[i].ch, extra[i].fg, extra[i].bg, extra[i].pcg);
    }
    /* řádek 8: stejné dolní bity kódu (19h), různé bity 9 a 8 */
    for (unsigned i = 0; i < 4; i++) {
        add_cell(2 * i, 8, CH_SPACE, 6, 0, row8[i]);
    }
}

/** @brief Index bodu (px, py) znaku PCG sady (opis `_pcg_index()`); neznámý kód = 0. */
static unsigned def_index(int code, unsigned px, unsigned py)
{
    for (unsigned i = 0; i < PCG_DEFS_N; i++) {
        if ((int)k_pcg_defs[i].code == code) {
            return ((k_pcg_defs[i].pat[py] >> (7 - px)) & 1u) ? k_pcg_defs[i].idx : 0u;
        }
    }
    return 0;
}


/* ===== Fixture ===== */

static uint8_t g_plane[3][MZ1500_PCG_PLANE_SIZE];
static uint8_t g_text[1024], g_attr[1024], g_code[1024], g_hi[1024];
static uint8_t g_cgrom[MZ1500_CGROM_SIZE];
static uint8_t g_pal[8];
static st_PCG_SCREEN_SRC g_src;

/** @brief Výsledek modulu a referenční funkce. */
static uint8_t g_out[MZ1500_SCREEN_H][MZ1500_SCREEN_W];
static uint8_t g_out2[MZ1500_SCREEN_H][MZ1500_SCREEN_W];
static uint8_t g_ref[MZ1500_SCREEN_H][MZ1500_SCREEN_W];

/** @brief Palety stránek e2e testu. */
static const uint8_t k_pal_id[8]  = {0, 1, 2, 3, 4, 5, 6, 7};
static const uint8_t k_pal_rot[8] = {1, 2, 3, 4, 5, 6, 7, 0};
static const uint8_t k_pal_inv[8] = {7, 6, 5, 4, 3, 2, 1, 0};
static const uint8_t k_pal_m0[8]  = {3, 1, 2, 3, 4, 5, 6, 7};

/** @brief Stránka e2e testu: port 0F0h a paleta. */
typedef struct st_PAGE {
    uint8_t f0;
    const uint8_t *pal;
} st_PAGE;

/** @brief Stránky P1 až P6 (`pages` v e2e testu). */
static const st_PAGE k_pages[6] = {
    {0x01, k_pal_id}, {0x03, k_pal_id}, {0x01, k_pal_rot},
    {0x03, k_pal_inv}, {0x00, k_pal_inv}, {0x02, k_pal_m0}
};

/** @brief Nastaví stránku (port 0F0h a paletu) ve zdroji. */
static void set_page(const st_PAGE *p)
{
    memcpy(g_pal, p->pal, 8);
    g_src.dmd = p->f0;
}

/** @brief Zapíše sadu buněk do VRAM a znaky do rovin (opis `_load_screen()`). */
static void load_screen(void)
{
    for (unsigned i = 0; i < g_ncells; i++) {
        const st_CELL *c = &g_cells[i];
        const unsigned pos = c->row * 40 + c->col;
        g_text[pos] = c->ch;
        g_attr[pos] = (uint8_t)(c->fg << 4 | c->bg);
        if (c->pcg != NO_PCG) {
            g_code[pos] = (uint8_t)(c->pcg & 0xFF);
            g_hi[pos] = (uint8_t)(0x08 | ((c->pcg >> 2) & 0xC0));
        }
    }
    for (unsigned d = 0; d < PCG_DEFS_N; d++) {
        for (unsigned py = 0; py < 8; py++) {
            for (unsigned j = 0; j < 3; j++) {
                if ((k_pcg_defs[d].idx >> j) & 1u) {
                    g_plane[j][k_pcg_defs[d].code * 8 + py] = k_pcg_defs[d].pat[py];
                }
            }
        }
    }
}

/**
 * @brief Referenční pravidlo skládání bodu: opis `_model()` z `tests/mcp/test_mz1500_pcg_colors.py`.
 *
 * Kdo změní pravidlo v e2e testu (nebo ve vykreslovači), musí změnit i tuto funkci. Pracuje
 * nad sadou buněk (ne nad VRAM), stejně jako `_model()`; buňka mimo sadu je mezera s popředím
 * a pozadím 0 bez PCG. Výsledek je barva po paletě.
 */
static void ref_model(uint8_t f0, const uint8_t pal[8], uint8_t out[MZ1500_SCREEN_H][MZ1500_SCREEN_W])
{
    for (unsigned y = 0; y < 200; y++) {
        const unsigned r = y / 8, py = y % 8;
        for (unsigned c = 0; c < 40; c++) {
            uint8_t ch = CH_SPACE;
            unsigned fg = 0, bg = 0;
            int pcg = NO_PCG;
            for (unsigned k = 0; k < g_ncells; k++) {
                if (g_cells[k].col == c && g_cells[k].row == r) {
                    ch = g_cells[k].ch;
                    fg = g_cells[k].fg;
                    bg = g_cells[k].bg;
                    pcg = g_cells[k].pcg;
                }
            }
            const uint8_t glyph = g_cgrom[ch * 8 + py];
            for (unsigned px = 0; px < 8; px++) {
                const unsigned tbit = (glyph >> px) & 1u;          /* pole CG-ROM: levý bod = bit 0 */
                const unsigned p = (pcg != NO_PCG && (f0 & 1)) ? def_index(pcg, px, py) : 0u;
                unsigned i;
                if (f0 & 2) {
                    i = p ? p : (tbit ? fg : bg);
                } else {
                    i = tbit ? fg : (p ? p : bg);
                }
                out[y][c * 8 + px] = pal[i];
            }
        }
    }
}

void setUp(void)
{
    memset(g_plane, 0, sizeof(g_plane));
    memset(g_text, 0, sizeof(g_text));
    memset(g_attr, 0, sizeof(g_attr));
    memset(g_code, 0, sizeof(g_code));
    memset(g_hi, 0, sizeof(g_hi));
    memset(g_cgrom, 0, sizeof(g_cgrom));
    memset(g_cgrom + CH_FULL * 8, 0xFF, 8);
    memset(g_cgrom + CH_LEFT * 8, 0x0F, 8);
    memset(g_out, 0xAA, sizeof(g_out));
    memset(g_out2, 0xAA, sizeof(g_out2));
    memset(&g_src, 0, sizeof(g_src));
    g_src.plane = (const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])g_plane;
    g_src.vram_text = g_text;
    g_src.vram_attr = g_attr;
    g_src.vram_code = g_code;
    g_src.vram_hi = g_hi;
    g_src.cgrom = g_cgrom;
    g_src.palette = g_pal;
    memcpy(g_pal, k_pal_id, 8);
    make_cells();
    load_screen();
}

void tearDown(void)
{
}


/* ===== 1. shoda s referenční funkcí ===== */

static void test_all_layers_match_reference_model(void)
{
    for (unsigned pg = 0; pg < 6; pg++) {
        set_page(&k_pages[pg]);
        ref_model(k_pages[pg].f0, k_pages[pg].pal, g_ref);
        mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_out);
        for (unsigned y = 0; y < MZ1500_SCREEN_H; y++) {
            for (unsigned x = 0; x < MZ1500_SCREEN_W; x++) {
                if (g_out[y][x] != g_ref[y][x]) {
                    char msg[96];
                    snprintf(msg, sizeof(msg), "page P%u, point (%u, %u)", pg + 1, x, y);
                    TEST_ASSERT_EQUAL_UINT8_MESSAGE(g_ref[y][x], g_out[y][x], msg);
                }
            }
        }
    }
}


/* ===== 2. ručně spočítané body ===== */

static void test_hand_computed_points(void)
{
    /* bod (x, y) a očekávané barvy na stránkách P1 až P5 (tabulka spočítaná ručně) */
    static const struct { unsigned x, y; uint8_t want[5]; } pts[5] = {
        {51, 20, {1, 1, 2, 6, 6}},   /* (6, 2) mezera, fg 6, bg 1, PCG 10h (index 0) */
        {67, 20, {2, 2, 3, 5, 7}},   /* (8, 2) mezera, fg 6, bg 0, PCG 12h (index 2) */
        {67, 28, {6, 2, 7, 5, 1}},   /* (8, 3) plný, fg 6, bg 0, PCG 12h */
        {64, 36, {6, 2, 7, 5, 1}},   /* (8, 4) levá polovina, bod 0 */
        {68, 36, {2, 2, 3, 5, 7}},   /* (8, 4) levá polovina, bod 4 */
    };
    for (unsigned pg = 0; pg < 5; pg++) {
        set_page(&k_pages[pg]);
        mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_out);
        for (unsigned k = 0; k < 5; k++) {
            TEST_ASSERT_EQUAL_UINT8(pts[k].want[pg], g_out[pts[k].y][pts[k].x]);
        }
    }
}

static void test_layer_pcg_and_text_p1(void)
{
    set_page(&k_pages[0]);
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_PCG, PCG_VIEW_PAL_MACHINE, g_out);
    TEST_ASSERT_EQUAL_UINT8(PCG_SCREEN_TRANSPARENT, g_out[20][51]);   /* PCG 10h = index 0 */
    TEST_ASSERT_EQUAL_UINT8(2, g_out[20][67]);
    TEST_ASSERT_EQUAL_UINT8(PCG_SCREEN_TRANSPARENT, g_out[20][3]);    /* buňka (0, 2) bez PCG */

    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_TEXT, PCG_VIEW_PAL_MACHINE, g_out);
    TEST_ASSERT_EQUAL_UINT8(0, g_out[36][68]);
    TEST_ASSERT_EQUAL_UINT8(6, g_out[36][64]);
}

static void test_layer_pcg_ignores_port_bit0(void)
{
    set_page(&k_pages[4]);   /* P5: 0F0h = 0, paleta INV */
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_PCG, PCG_VIEW_PAL_MACHINE, g_out);
    TEST_ASSERT_EQUAL_UINT8(5, g_out[20][67]);                        /* index 2 -> INV 5 */
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_out);
    TEST_ASSERT_EQUAL_UINT8(7, g_out[20][67]);                        /* ve vrstvě All se PCG neuplatní */
}

static void test_palette_identity(void)
{
    set_page(&k_pages[3]);   /* P4 */
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_out);
    TEST_ASSERT_EQUAL_UINT8(5, g_out[20][67]);
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_IDENTITY, g_out);
    TEST_ASSERT_EQUAL_UINT8(2, g_out[20][67]);
}

static void test_code_bits_9_and_8(void)
{
    set_page(&k_pages[0]);
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_PCG, PCG_VIEW_PAL_MACHINE, g_out);
    TEST_ASSERT_EQUAL_UINT8(1, g_out[8 * 8 + 3][2 * 8 + 3]);   /* (2, 8): 119h index 1 */
    TEST_ASSERT_EQUAL_UINT8(6, g_out[8 * 8 + 3][6 * 8 + 3]);   /* (6, 8): 3FFh index 6 */
    TEST_ASSERT_EQUAL_UINT8(4, g_out[8 * 8 + 3][4 * 8 + 3]);   /* (4, 8): 219h index 4 */
}

static void test_text_set2(void)
{
    /* buňka (0, 10): znak 00h ze sady 2, levý bod (bit 0) svítí */
    g_cgrom[0x800 + 0x00 * 8 + 0] = 0x01;
    g_text[10 * 40] = 0x00;
    g_attr[10 * 40] = 0x80 | 0x30 | 0x01;
    set_page(&k_pages[0]);
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_TEXT, PCG_VIEW_PAL_MACHINE, g_out);
    TEST_ASSERT_EQUAL_UINT8(3, g_out[80][0]);
    TEST_ASSERT_EQUAL_UINT8(1, g_out[80][1]);
    TEST_ASSERT_EQUAL_UINT8(1, g_out[81][0]);
}


/* ===== 3. buňky 1000 až 1023 ===== */

static void test_cells_beyond_1000_ignored(void)
{
    set_page(&k_pages[1]);
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_out);
    for (unsigned i = 1000; i < 1024; i++) {
        g_text[i] = CH_FULL;
        g_attr[i] = 0x77;
        g_code[i] = 0x11;
        g_hi[i] = 0x08;
    }
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_ALL, PCG_VIEW_PAL_MACHINE, g_out2);
    TEST_ASSERT_EQUAL_MEMORY(g_out, g_out2, sizeof(g_out));
    mz1500_pcg_screen_render(&g_src, PCG_SCREEN_LAYERS_PCG, PCG_VIEW_PAL_MACHINE, g_out);
    for (unsigned x = 0; x < MZ1500_SCREEN_W; x++) {
        TEST_ASSERT_EQUAL_UINT8(PCG_SCREEN_TRANSPARENT, g_out[199][x]);
    }
}


/* ===== 4. údaje o buňce a RGBA ===== */

static void test_cell_info(void)
{
    st_PCG_SCREEN_CELL c;
    memset(&c, 0xEE, sizeof(c));
    TEST_ASSERT_TRUE(mz1500_pcg_screen_cell(&g_src, 88, &c));
    TEST_ASSERT_EQUAL_UINT(88, c.cell);
    TEST_ASSERT_EQUAL_UINT(8, c.col);
    TEST_ASSERT_EQUAL_UINT(2, c.row);
    TEST_ASSERT_EQUAL_HEX8(0x00, c.text_code);
    TEST_ASSERT_EQUAL_HEX8(0x60, c.attr);
    TEST_ASSERT_EQUAL_UINT(6, c.fg);
    TEST_ASSERT_EQUAL_UINT(0, c.bg);
    TEST_ASSERT_FALSE(c.text_set2);
    TEST_ASSERT_TRUE(c.pcg_enabled);
    TEST_ASSERT_EQUAL_HEX(0x12, c.pcg_code);

    /* (6, 8): 3FFh */
    TEST_ASSERT_TRUE(mz1500_pcg_screen_cell(&g_src, 8 * 40 + 6, &c));
    TEST_ASSERT_EQUAL_HEX(0x3FF, c.pcg_code);

    /* kód platí i bez povolení PCG */
    g_code[5] = 0x34;
    g_hi[5] = 0x40;
    g_attr[5] = 0x80;
    TEST_ASSERT_TRUE(mz1500_pcg_screen_cell(&g_src, 5, &c));
    TEST_ASSERT_FALSE(c.pcg_enabled);
    TEST_ASSERT_EQUAL_HEX(0x134, c.pcg_code);
    TEST_ASSERT_TRUE(c.text_set2);

    st_PCG_SCREEN_CELL before = c;
    TEST_ASSERT_FALSE(mz1500_pcg_screen_cell(&g_src, 1000, &c));
    TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(c));
}

/** @brief Buffer RGBA mapy. */
static uint8_t g_rgba[MZ1500_SCREEN_H * MZ1500_SCREEN_W * 4];

static void test_to_rgba(void)
{
    uint32_t table[16];
    for (unsigned i = 0; i < 16; i++) {
        table[i] = ((0x10u + i) << 16) | ((0x20u + i) << 8) | (0x30u + i);
    }
    memset(g_out, 0, sizeof(g_out));
    g_out[0][0] = 1;
    g_out[0][1] = PCG_SCREEN_TRANSPARENT;
    g_out[199][319] = 7;
    memset(g_rgba, 0xAA, sizeof(g_rgba));
    mz1500_pcg_screen_to_rgba((const uint8_t(*)[MZ1500_SCREEN_W])g_out, table, g_rgba, MZ1500_SCREEN_W * 4);
    /* barva 1 -> table[9] */
    TEST_ASSERT_EQUAL_HEX8(0x19, g_rgba[0]);
    TEST_ASSERT_EQUAL_HEX8(0x29, g_rgba[1]);
    TEST_ASSERT_EQUAL_HEX8(0x39, g_rgba[2]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_rgba[3]);
    /* průhledný bod */
    TEST_ASSERT_EQUAL_HEX8(0x00, g_rgba[4]);
    TEST_ASSERT_EQUAL_HEX8(0x00, g_rgba[7]);
    /* barva 0 -> table[0], neprůhledná */
    TEST_ASSERT_EQUAL_HEX8(0x10, g_rgba[8]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_rgba[11]);
    /* poslední bod: barva 7 -> table[15] */
    const size_t last = (199u * 320u + 319u) * 4u;
    TEST_ASSERT_EQUAL_HEX8(0x1F, g_rgba[last]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, g_rgba[last + 3]);
}

/*
 * Popis breakpointů. Literály parametrů opisuje e2e test tests/mcp/test_mz1500_pcg_bp.py
 * (zápisy procesoru do roviny a do VRAM); při změně je třeba změnit oba testy.
 */

/** @brief Shoda adresy sběrnice s popisem breakpointu (rozsah, nebo maska). */
static bool bp_hits(const st_PCG_BP_SPEC *s, unsigned x)
{
    if (s->use_mask) return (x & s->mask) == (s->addr & s->mask);
    return x >= s->addr && x <= s->addr_end;
}

/** @brief Znak: rozsah 8 adres v okně 0D000h se zónou PCG; 000h, 04Ch a 3FFh; 400h neplatný. */
static void test_bp_char(void)
{
    st_PCG_BP_SPEC s;
    memset(&s, 0xAA, sizeof(s));
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_char(0x000, &s));
    TEST_ASSERT_FALSE(s.use_mask);
    TEST_ASSERT_EQUAL_HEX16(0xD000, s.addr);
    TEST_ASSERT_EQUAL_HEX16(0xD007, s.addr_end);
    TEST_ASSERT_EQUAL_INT(PCG_BP_ZONE_PCG, s.zone);
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_char(0x04C, &s));
    TEST_ASSERT_EQUAL_HEX16(0xD260, s.addr);
    TEST_ASSERT_EQUAL_HEX16(0xD267, s.addr_end);
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_char(0x3FF, &s));
    TEST_ASSERT_EQUAL_HEX16(0xEFF8, s.addr);
    TEST_ASSERT_EQUAL_HEX16(0xEFFF, s.addr_end);
    const st_PCG_BP_SPEC before = s;
    TEST_ASSERT_FALSE(mz1500_pcg_screen_bp_char(0x400, &s));
    TEST_ASSERT_EQUAL_MEMORY(&before, &s, sizeof(s));
}

/** @brief Buňka: 0D400h + i s maskou 0F7FFh a zónou VRAM; maska pokryje 0DC00h + i, ne text ani atribut. */
static void test_bp_cell(void)
{
    st_PCG_BP_SPEC s;
    memset(&s, 0xAA, sizeof(s));
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_cell(0, &s));
    TEST_ASSERT_TRUE(s.use_mask);
    TEST_ASSERT_EQUAL_HEX16(0xD400, s.addr);
    TEST_ASSERT_EQUAL_HEX16(0xF7FF, s.mask);
    TEST_ASSERT_EQUAL_INT(PCG_BP_ZONE_VRAM, s.zone);
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_cell(88, &s));
    TEST_ASSERT_EQUAL_HEX16(0xD458, s.addr);
    TEST_ASSERT_TRUE(bp_hits(&s, 0xD458));
    TEST_ASSERT_TRUE(bp_hits(&s, 0xDC58));
    TEST_ASSERT_FALSE(bp_hits(&s, 0xD058));
    TEST_ASSERT_FALSE(bp_hits(&s, 0xD858));
    TEST_ASSERT_FALSE(bp_hits(&s, 0xD459));
    TEST_ASSERT_TRUE(mz1500_pcg_screen_bp_cell(999, &s));
    TEST_ASSERT_EQUAL_HEX16(0xD7E7, s.addr);
    TEST_ASSERT_TRUE(bp_hits(&s, 0xDFE7));
    const st_PCG_BP_SPEC before = s;
    TEST_ASSERT_FALSE(mz1500_pcg_screen_bp_cell(1000, &s));
    TEST_ASSERT_EQUAL_MEMORY(&before, &s, sizeof(s));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_bp_char);
    RUN_TEST(test_bp_cell);
    RUN_TEST(test_all_layers_match_reference_model);
    RUN_TEST(test_hand_computed_points);
    RUN_TEST(test_layer_pcg_and_text_p1);
    RUN_TEST(test_layer_pcg_ignores_port_bit0);
    RUN_TEST(test_palette_identity);
    RUN_TEST(test_code_bits_9_and_8);
    RUN_TEST(test_text_set2);
    RUN_TEST(test_cells_beyond_1000_ignored);
    RUN_TEST(test_cell_info);
    RUN_TEST(test_to_rgba);
    return UNITY_END();
}
