/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_screen.c
 * @brief Mapa obrazovky MZ-1500 pro okno PCG Editor (viz mz1500_pcg_screen.h).
 *
 * Pravidlo skládání bodu je opsané z hlavičky vykreslovače `mz1500_framebuffer.c`;
 * vykreslovač se nemění a modul ho nevolá. Shodu hlídají testy `pcg1500_screen`
 * (jednotkový, referenční funkce opsaná z e2e testu) a `mcp_mz1500_pcg_colors`
 * (e2e proti obrazu emulátoru).
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra: testy se
 * překládají s `MZARCH=800` a modul si přikládají výčtem zdrojů.
 *
 * @par Vlákna
 * Bez stavu, reentrantní.
 */

#include <string.h>

#include "mz1500_pcg_screen.h"

/** @brief Offset sady 2 v CG-ROM (bit 7 atributu). */
#define PCG_SCREEN_CGROM_SET2 0x800u


/**
 * @brief Údaje buňky pro skládání bodů jednoho řádku znaku.
 *
 * Platí pro jednu buňku a jeden řádek bodů znaku (0 až 7).
 */
typedef struct st_PCG_SCREEN_ROW {
    uint8_t glyph;        /**< bajt CG-ROM řádku textu (levý bod = bit 0) */
    unsigned fg, bg;      /**< popředí a pozadí textu 0 až 7 */
    bool pcg_on;          /**< buňka má povolené PCG (bit 3 bajtu na 0DC00h) */
    unsigned pcg_code;    /**< kód PCG 0 až 3FFh */
} st_PCG_SCREEN_ROW;


void mz1500_pcg_screen_render(const st_PCG_SCREEN_SRC *src, en_PCG_SCREEN_LAYERS layers,
                              en_PCG_VIEW_PALETTE pal_mode, uint8_t out[MZ1500_SCREEN_H][MZ1500_SCREEN_W])
{
    const bool use_palette = (pal_mode == PCG_VIEW_PAL_MACHINE);
    const bool pcg_layer = (src->dmd & 0x01u) != 0;  /* bit 0 portu 0F0h: vrstva PCG */
    const bool pcg_first = (src->dmd & 0x02u) != 0;  /* bit 1 portu 0F0h: PCG nad textem */

    for (unsigned y = 0; y < MZ1500_SCREEN_H; y++) {
        const unsigned row = y / 8u, py = y % 8u;
        for (unsigned col = 0; col < MZ1500_SCREEN_COLS; col++) {
            const unsigned cell = row * MZ1500_SCREEN_COLS + col;
            const uint8_t attr = src->vram_attr[cell];
            const uint8_t hi = src->vram_hi[cell];
            st_PCG_SCREEN_ROW r;
            r.glyph = src->cgrom[((attr & 0x80u) ? PCG_SCREEN_CGROM_SET2 : 0u) + (unsigned)src->vram_text[cell] * 8u + py];
            r.fg = (attr >> 4) & 0x07u;
            r.bg = attr & 0x07u;
            r.pcg_on = (hi & 0x08u) != 0;
            r.pcg_code = ((unsigned)(hi & 0xC0u) << 2) | src->vram_code[cell];

            for (unsigned px = 0; px < 8; px++) {
                const bool tbit = ((r.glyph >> px) & 1u) != 0;   /* levý bod textu = bit 0 */
                const unsigned p = r.pcg_on ? mz1500_pcg_view_pixel_index(src->plane, r.pcg_code, px, py) : 0u;
                unsigned i;
                if (layers == PCG_SCREEN_LAYERS_PCG) {
                    if (p == 0) {
                        out[y][col * 8u + px] = PCG_SCREEN_TRANSPARENT;
                        continue;
                    }
                    i = p;
                } else if (layers == PCG_SCREEN_LAYERS_TEXT) {
                    i = tbit ? r.fg : r.bg;
                } else {
                    /* pravidlo stroje: p platí jen se zapnutou vrstvou PCG */
                    const unsigned pp = pcg_layer ? p : 0u;
                    if (pcg_first) {
                        i = pp ? pp : (tbit ? r.fg : r.bg);
                    } else {
                        i = tbit ? r.fg : (pp ? pp : r.bg);
                    }
                }
                out[y][col * 8u + px] = (uint8_t)(use_palette ? (src->palette[i] & 0x07u) : i);
            }
        }
    }
}


void mz1500_pcg_screen_to_rgba(const uint8_t colors[MZ1500_SCREEN_H][MZ1500_SCREEN_W],
                               const uint32_t color_rgb[16], uint8_t *dst, size_t stride)
{
    for (unsigned y = 0; y < MZ1500_SCREEN_H; y++) {
        uint8_t *d = dst + (size_t)y * stride;
        for (unsigned x = 0; x < MZ1500_SCREEN_W; x++, d += 4) {
            const uint8_t c = colors[y][x];
            if (c > 7u) {
                d[0] = d[1] = d[2] = d[3] = 0;
                continue;
            }
            const uint32_t rgb = color_rgb[mz1500_pcg_view_color_to_igrb(c)];
            d[0] = (uint8_t)((rgb >> 16) & 0xFFu);
            d[1] = (uint8_t)((rgb >> 8) & 0xFFu);
            d[2] = (uint8_t)(rgb & 0xFFu);
            d[3] = 0xFF;
        }
    }
}


bool mz1500_pcg_screen_cell(const st_PCG_SCREEN_SRC *src, unsigned cell, st_PCG_SCREEN_CELL *out)
{
    if (cell >= MZ1500_PCG_SCREEN_CELLS) return false;
    const uint8_t attr = src->vram_attr[cell];
    const uint8_t hi = src->vram_hi[cell];
    out->cell = cell;
    out->col = cell % MZ1500_SCREEN_COLS;
    out->row = cell / MZ1500_SCREEN_COLS;
    out->text_code = src->vram_text[cell];
    out->attr = attr;
    out->fg = (attr >> 4) & 0x07u;
    out->bg = attr & 0x07u;
    out->text_set2 = (attr & 0x80u) != 0;
    out->pcg_enabled = (hi & 0x08u) != 0;
    out->pcg_code = ((unsigned)(hi & 0xC0u) << 2) | src->vram_code[cell];
    return true;
}


/** @brief Adresa sběrnice prvního řádku znaku 000h v okně PCG (a začátek VRAM). */
#define PCG_BP_WINDOW_BASE 0xD000u
/** @brief Adresa sběrnice kódu PCG buňky 0 (VRAM 0D400h). */
#define PCG_BP_CELL_CODE_BASE 0xD400u
/** @brief Maska buňky: bez bitu 11 (0D400h + i a 0DC00h + i se liší jen jím). */
#define PCG_BP_CELL_MASK 0xF7FFu


bool mz1500_pcg_screen_bp_char(unsigned code, st_PCG_BP_SPEC *out)
{
    if (code >= MZ1500_PCG_CHARS) return false;
    out->addr = (uint16_t)(PCG_BP_WINDOW_BASE + code * 8u);
    out->addr_end = (uint16_t)(out->addr + 7u);
    out->mask = 0;
    out->use_mask = false;
    out->zone = PCG_BP_ZONE_PCG;
    return true;
}


bool mz1500_pcg_screen_bp_cell(unsigned cell, st_PCG_BP_SPEC *out)
{
    if (cell >= MZ1500_PCG_SCREEN_CELLS) return false;
    out->addr = (uint16_t)(PCG_BP_CELL_CODE_BASE + cell);
    out->addr_end = out->addr;
    out->mask = (uint16_t)PCG_BP_CELL_MASK;
    out->use_mask = true;
    out->zone = PCG_BP_ZONE_VRAM;
    return true;
}
