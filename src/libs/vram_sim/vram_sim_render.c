/**
 * @file vram_sim_render.c
 * @brief Vykreslení VRAM v grafických režimech DMD 00h až 07h: bod, dohledání bajtů bodu a celé plátno.
 *
 * Všechny tři pohledy (vram_sim_get_pixel_palette_index(), vram_sim_locate_pixel()
 * a vram_sim_render_codes()) stojí na jedné tabulce s_code_planes: který bit kódu
 * bodu bere kterou rovinu. Barvu kódu dává zvlášť vram_sim_code_colors().
 *
 * Pořadí bodů v bajtu je LSB-first: bit 0 = nejlevější bod (makro BIT0POS
 * v `mz800_framebuffer.c`).
 *
 * Řádek má ve všech režimech 40 adres (buněk). V režimech 320x200 je buňka
 * 8 bodů, v 640x200 16 bodů: 8 z rovin I a III (sudý bajt CPU) a 8 z rovin II
 * a IV (lichý bajt). HW scroll posouvá adresu buňky.
 *
 * Pravidla jsou shodná s framebuffer_MZ800_screen_row_fill() emulátoru; shodu
 * bod po bodu hlídá `tests/libs/vram_sim/test_vram_sim.c`. Režimy MZ-700
 * (DMD 08h až 0Fh) knihovna nekreslí.
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#include "vram_sim.h"
#include "vram_sim_modes.h"

#include <stddef.h>

/** Počet adres (buněk) na řádek obrazu ve všech grafických režimech. */
#define VS_CELLS_PER_ROW 40u

/** Největší počet bitů kódu bodu. */
#define VS_CODE_BITS 4

/**
 * @brief Rovina každého bitu kódu bodu podle režimu.
 *
 * Indexy: DMD bity 0 až 2; polovina buňky (0 = sudý bajt CPU, 1 = lichý; režimy
 * 320x200 mají jen polovinu 0); bit kódu. Hodnota 0 až 3 = rovina I až IV,
 * -1 = bit v kódu není. V DMD 07h berou oba bity kódu tutéž rovinu.
 */
static const int8_t s_code_planes[8][2][VS_CODE_BITS] = {
    /* 00h 320x200@4 A   */ { {  0,  1, -1, -1 }, { -1, -1, -1, -1 } },
    /* 01h 320x200@4 B   */ { {  2,  3, -1, -1 }, { -1, -1, -1, -1 } },
    /* 02h 320x200@16    */ { {  0,  1,  2,  3 }, { -1, -1, -1, -1 } },
    /* 03h 320x200 undoc */ { {  0,  1,  2,  3 }, { -1, -1, -1, -1 } },
    /* 04h 640x200@2 A   */ { {  0, -1, -1, -1 }, {  1, -1, -1, -1 } },
    /* 05h 640x200@2 B   */ { {  2, -1, -1, -1 }, {  3, -1, -1, -1 } },
    /* 06h 640x200@4     */ { {  0,  2, -1, -1 }, {  1,  3, -1, -1 } },
    /* 07h 640x200 undoc */ { {  2,  2, -1, -1 }, {  3,  3, -1, -1 } },
};

/**
 * @brief Adresa buňky v rovině po HW scrollu.
 * @param state Stav.
 * @param cell  Číslo buňky od začátku obrazu (řádek * 40 + sloupec).
 * @return Offset v rovině 0 až 1FFFh.
 */
static uint16_t vs_cell_offset(const st_VRAM_SIM_STATE *state, unsigned cell)
{
    return (uint16_t)(vram_sim_hwscroll_shift(state, (uint16_t)cell) & (VRAM_SIM_PLANE_SIZE - 1));
}

/**
 * @brief Najde buňku, polovinu a bit bodu plátna.
 * @param state  Stav.
 * @param x,y    Bod plátna.
 * @param offset Výstup: offset bajtu v rovině.
 * @param half   Výstup: polovina buňky (index do s_code_planes).
 * @param bit    Výstup: bit v bajtu, 0 = nejlevější bod.
 * @return 1 = bod leží na plátně grafického režimu, 0 = ne (výstupy beze změny).
 */
static int vs_locate(const st_VRAM_SIM_STATE *state, int x, int y, uint16_t *offset, unsigned *half, unsigned *bit)
{
    int w, h;
    vram_sim_canvas_dimensions(vram_sim_decode_mode(state->dmd), &w, &h);
    if (x < 0 || x >= w || y < 0 || y >= h) return 0;

    const unsigned cell_w = VS_DMD_TEST_SCRW640(state) ? 16u : 8u;
    *offset = vs_cell_offset(state, (unsigned)y * VS_CELLS_PER_ROW + (unsigned)x / cell_w);
    *half = ((unsigned)x % cell_w) / 8u;
    *bit = (unsigned)x % 8u;
    return 1;
}

int vram_sim_get_pixel_palette_index(const st_VRAM_SIM_STATE *state, int x, int y)
{
    uint16_t offset;
    unsigned half, bit;
    if (!vs_locate(state, x, y, &offset, &half, &bit)) return -1;

    const int8_t *planes = s_code_planes[state->dmd & 0x07][half];
    int code = 0;
    for (int i = 0; i < VS_CODE_BITS && planes[i] >= 0; i++) {
        code |= ((vs_read_plane_byte(state, planes[i], offset) >> bit) & 1) << i;
    }
    return code;
}

int vram_sim_locate_pixel(const st_VRAM_SIM_STATE *state, int x, int y,
                          st_VRAM_PIXEL_LOC *out_locations)
{
    uint16_t offset;
    unsigned half, bit;
    if (!out_locations || !vs_locate(state, x, y, &offset, &half, &bit)) return 0;

    const int8_t *planes = s_code_planes[state->dmd & 0x07][half];
    int count = 0;
    for (int i = 0; i < VS_CODE_BITS && planes[i] >= 0; i++) {
        if (count > 0 && out_locations[count - 1].plane_index == planes[i]) continue; /* DMD 07h */
        out_locations[count].plane_index = planes[i];
        out_locations[count].byte_offset = offset;
        out_locations[count].bit_in_byte = (uint8_t)bit;
        count++;
    }
    return count;
}

int vram_sim_code_palette_entry(uint8_t dmd, uint8_t palgrp, uint8_t code)
{
    if (dmd & 0x08) return -1;
    switch (dmd & 0x07) {
        case 0x02:
            return ((code >> 2) & 3) == (palgrp & 3) ? (code & 3) : -1;
        case 0x03:
            /* Ve skupině palety nahradí bity rovin I a II bity rovin III a IV. */
            return ((code >> 2) & 3) == (palgrp & 3) ? ((code >> 2) & 3) : -1;
        default:
            return code & 3;
    }
}

void vram_sim_code_colors(uint8_t dmd, const st_VRAM_SIM_PALETTE *palette, uint8_t out_igrb[VRAM_SIM_CODE_COUNT])
{
    for (unsigned c = 0; c < VRAM_SIM_CODE_COUNT; c++) {
        const int entry = vram_sim_code_palette_entry(dmd, palette->palgrp, (uint8_t)c);
        out_igrb[c] = (uint8_t)((entry >= 0 ? palette->plt[entry] : c) & 0x0F);
    }
}

int vram_sim_render_codes(const st_VRAM_SIM_STATE *state, uint8_t plane_mask, uint8_t *out, size_t stride)
{
    int w, h;
    vram_sim_canvas_dimensions(vram_sim_decode_mode(state->dmd), &w, &h);
    if (w == 0 || h == 0) return 0;

    const unsigned halves = VS_DMD_TEST_SCRW640(state) ? 2u : 1u;
    for (unsigned y = 0; y < (unsigned)h; y++) {
        uint8_t *p = out + (size_t)y * stride;
        for (unsigned c = 0; c < VS_CELLS_PER_ROW; c++) {
            const uint16_t offset = vs_cell_offset(state, y * VS_CELLS_PER_ROW + c);
            for (unsigned half = 0; half < halves; half++) {
                const int8_t *planes = s_code_planes[state->dmd & 0x07][half];
                unsigned b[VS_CODE_BITS] = { 0, 0, 0, 0 };
                for (int i = 0; i < VS_CODE_BITS && planes[i] >= 0; i++) {
                    /* rovina vypnutá maskou má samé nuly */
                    if (plane_mask & (1u << planes[i])) b[i] = vs_read_plane_byte(state, planes[i], offset);
                }
                for (unsigned bit = 0; bit < 8; bit++) {
                    *p++ = (uint8_t)(((b[0] >> bit) & 1u) | (((b[1] >> bit) & 1u) << 1)
                                     | (((b[2] >> bit) & 1u) << 2) | (((b[3] >> bit) & 1u) << 3));
                }
            }
        }
    }
    return 1;
}
