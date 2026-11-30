/*
 * File:   mz1500_framebuffer.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 5. července 2015, 8:40
 *
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

/**
 * @file mz1500_framebuffer.c
 * @brief MZ-1500 framebuffer - znakové vykreslování s vrstvou PCG a paletou 0F1h.
 *
 * Rozložení VRAM (4 KB na 0D000h až 0DFFFh):
 *   - 000h až 3FFh: kódy znaků CG-ROM (40 x 25 = 1000 bajtů),
 *   - 400h až 7FFh: dolních 8 bitů kódu znaku PCG,
 *   - 800h až 0BFFh: atributy (bit 7 sada CG-ROM, bity 6 až 4 popředí, bity 2 až 0 pozadí),
 *   - 0C00h až 0FFFh: bity 7 a 6 = bity 9 a 8 kódu PCG, bit 3 = PCG v buňce povoleno.
 *
 * Skládání barvy bodu (změřeno na stroji 2026-11-30 analyzátorem na konektoru T-6,
 * program mz1500_meas4, všech 23 stránek):
 *
 *     t = bod znaku svítí ? popředí : pozadí
 *     p = (bit 0 portu 0F0h a bit 3 bajtu na 0DC00h) ? index PCG : 0
 *     bit 1 portu 0F0h = 0:  i = bod znaku svítí ? popředí : (p != 0 ? p : pozadí)
 *     bit 1 portu 0F0h = 1:  i = p != 0 ? p : t
 *     barva = paleta[i]   (paleta = port 0F1h, uvnitř plochy obrazu)
 *
 * Tedy: index 0 vrstvy PCG je vždy průhledný (vidět je pod ním text, popředí i pozadí
 * atributu), bit 1 portu 0F0h rozhoduje jen o tom, zda bod PCG s indexem různým od 0
 * zakryje popředí textu, a paleta 0F1h působí na výslednou barvu každého bodu plochy
 * obrazu - i při bitu 0 portu 0F0h = 0 (vrstva PCG vypnutá). Okraj je černý a paleta na
 * něj nepůsobí (regBOR = 0, mimo tento soubor beze změny). Index PCG: bit 0 rovina 1,
 * bit 1 rovina 2, bit 2 rovina 3; levý bod znaku PCG je bit 7 bajtu vzoru.
 *
 * Bity 7 až 2 portu 0F0h nemají vliv (gdg_write_byte() je maskuje).
 */

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "mz1500_framebuffer.h"
#include "mz1500_framebuffer_done.h"
#include "mz1500_gdg.h"
#include "hw-generic/gdg/video.h"
#include "memory/memory.h"
#include "iface/iface_video.h"

gdg_framebuffer_t g_framebuffer;

/** @brief Barva MZ-700 / MZ-1500 0 až 7 (bit 0 modrá, bit 1 červená, bit 2 zelená) -> hodnota IGRB v pixbuf. */
static const uint8_t c_MZ700_COLORMAP[8] = {0, 9, 10, 11, 12, 13, 14, 15};


/**
 * @brief Spočítá tabulku index 0 až 7 -> hodnota IGRB v pixbuf přes paletu 0F1h.
 *
 * Volá se jednou na řádek obrazu, takže změna palety uprostřed snímku platí od
 * příštího vykresleného řádku (stejná zrnitost jako dosud u PCG).
 *
 * @param[out] colormap Osm položek; položka i = c_MZ700_COLORMAP[paleta[i]].
 *
 * @pre g_gdg.mode1500_color[] obsahuje barvy; nižší tři bity se berou vždy
 *      (ochrana proti hodnotám mimo 0 až 7 třeba ze snapshotu).
 */
static inline void framebuffer_MZ1500_palette_colormap(uint8_t colormap[8])
{
    for (int i = 0; i < 8; i++)
    {
        colormap[i] = c_MZ700_COLORMAP[g_gdg.mode1500_color[i] & 0x07];
    }
}

/* VRAM offsety pro MZ-1500 */
#define MZ1500_VRAM_CHAR  0x000
#define MZ1500_VRAM_PCGLO 0x400
#define MZ1500_VRAM_ATTR  0x800
#define MZ1500_VRAM_PCGHI 0xC00

/* MZ-1500: bit 3 v PCGHI = PCG povoleno na teto pozici */
#define MZ1500_ATTRPCG_ENABLED 0x08

/* pocet znaku na radek */
#define CHARS_WIDTH 40


void framebuffer_init(void)
{
    memset(g_framebuffer.pixbuff, 0, sizeof(g_framebuffer.pixbuff));
    g_framebuffer.pixels = g_framebuffer.pixbuff[0];
    g_framebuffer.pixels_id = 0;

    g_framebuffer.framebuffer_state = FB_STATE_NOT_CHANGED;
    g_framebuffer.screen_changes = SCRSTS_IS_NOT_CHANGED;
    g_framebuffer.border_changes = SCRSTS_IS_NOT_CHANGED;
    framebudef_clear_flag_20ms_passed();
}


/**
 * @brief Vykreslí jeden řádek plochy obrazu při bitu 0 portu 0F0h = 0 (jen text CG-ROM).
 *
 * Vrstva PCG je vypnutá, ale paleta 0F1h působí stejně jako s vrstvou PCG
 * (změřeno na stroji 2026-11-30, program mz1500_meas4, stránka 6): barva bodu je
 * paleta[popředí] nebo paleta[pozadí].
 *
 * @param beam_row Řádek paprsku v rozsahu VIDEO_BEAM_CANVAS_FIRST_ROW až
 *                 VIDEO_BEAM_CANVAS_LAST_ROW.
 *
 * @post Řádek plochy obrazu v g_framebuffer.pixels je přepsán (640 bodů pixbuf).
 */
static inline void framebuffer_update_MZ700_screen_row(unsigned beam_row)
{
    uint8_t *CGROM = g_rom.cgrom;
    uint8_t *VRAM_CHAR = &g_memory.VRAM[MZ1500_VRAM_CHAR];
    uint8_t *VRAM_ATTR = &g_memory.VRAM[MZ1500_VRAM_ATTR];

    uint8_t colormap[8];
    framebuffer_MZ1500_palette_colormap(colormap);

    uint8_t *p = g_framebuffer.pixels + (beam_row * VIDEO_DISPLAY_WIDTH + VIDEO_BORDER_LEFT_WIDTH);

    unsigned pos_Y = beam_row - VIDEO_BEAM_CANVAS_FIRST_ROW;
    unsigned vram_addr = (pos_Y / 8) * CHARS_WIDTH;
    unsigned char_line = pos_Y % 8;

    uint8_t *vram_data = &VRAM_CHAR[vram_addr];
    uint8_t *vram_attr = &VRAM_ATTR[vram_addr];

    for (unsigned char_x = 0; char_x < CHARS_WIDTH; char_x++)
    {
        unsigned attr_fgc = (*vram_attr >> 4) & 0x07;
        unsigned attr_bgc = *vram_attr & 0x07;
        unsigned attr_grp = ((*vram_attr << 4) & 0x0800);

        unsigned cg_addr = attr_grp | (*vram_data * 8);
        unsigned mask = CGROM[cg_addr + char_line];

        vram_data++;
        vram_attr++;

        uint8_t fgc = colormap[attr_fgc];
        uint8_t bgc = colormap[attr_bgc];

        /* 8 znakovych pixelu → 16 display pixelu (pixel doubling) */
        p[0] = (mask & 1) ? fgc : bgc;
        p[1] = p[0];
        mask >>= 1;

        p[2] = (mask & 1) ? fgc : bgc;
        p[3] = p[2];
        mask >>= 1;

        p[4] = (mask & 1) ? fgc : bgc;
        p[5] = p[4];
        mask >>= 1;

        p[6] = (mask & 1) ? fgc : bgc;
        p[7] = p[6];
        mask >>= 1;

        p[8] = (mask & 1) ? fgc : bgc;
        p[9] = p[8];
        mask >>= 1;

        p[10] = (mask & 1) ? fgc : bgc;
        p[11] = p[10];
        mask >>= 1;

        p[12] = (mask & 1) ? fgc : bgc;
        p[13] = p[12];
        mask >>= 1;

        p[14] = (mask & 1) ? fgc : bgc;
        p[15] = p[14];

        p += 16;
    }
}


void framebuffer_update_MZ700_current_screen_row(void)
{
    framebuffer_update_MZ700_screen_row(g_gdg.beam_row);
}


void framebuffer_update_MZ700_all_rows(void)
{
    for (int i = VIDEO_BEAM_CANVAS_FIRST_ROW; i <= VIDEO_BEAM_CANVAS_LAST_ROW; i++)
    {
        framebuffer_update_MZ700_screen_row(i);
    }
}


/**
 * @brief Vykreslí jeden řádek plochy obrazu při bitu 0 portu 0F0h = 1 (text a vrstva PCG).
 *
 * Pravidlo skládání bodu je v hlavičce souboru (změřeno na stroji 2026-11-30).
 * Paleta se přepočítá jednou na řádek (framebuffer_MZ1500_palette_colormap());
 * v buňce s povoleným PCG se při bitu 1 portu 0F0h = 0 do kopie tabulky na
 * index 0 dosadí pozadí atributu, takže průhledný index 0 nepřidává na bod
 * žádný test navíc.
 *
 * @param beam_row Řádek paprsku v rozsahu VIDEO_BEAM_CANVAS_FIRST_ROW až
 *                 VIDEO_BEAM_CANVAS_LAST_ROW.
 *
 * @post Řádek plochy obrazu v g_framebuffer.pixels je přepsán (640 bodů pixbuf).
 */
static inline void framebuffer_MZ1500_screen_row_fill(unsigned beam_row)
{
    uint8_t *CGROM = g_rom.cgrom;
    uint8_t *VRAM = g_memory.VRAM;
    uint8_t *PCG0 = g_memoryPCG1;
    uint8_t *PCG1 = g_memoryPCG2;
    uint8_t *PCG2 = g_memoryPCG3;

    /* index 0 až 7 -> IGRB přes paletu 0F1h (text i PCG) */
    uint8_t colormap[8];
    framebuffer_MZ1500_palette_colormap(colormap);

    /* bit 1 portu 0F0h = 1: bod PCG s indexem různým od 0 zakryje popředí textu */
    const bool pcg_over_fg = (GDG_MZ1500_DMD_TEST_PMODE_BFP) ? true : false;

    /* Pro bit 1 = 0: kopie tabulky, položka 0 se v každé buňce s PCG nahradí
     * pozadím atributu (index 0 PCG je průhledný). */
    uint8_t under_fg[8];
    memcpy(under_fg, colormap, sizeof(under_fg));

    uint8_t *p = g_framebuffer.pixels + (beam_row * VIDEO_DISPLAY_WIDTH + VIDEO_BORDER_LEFT_WIDTH);

    unsigned pos_Y = beam_row - VIDEO_BEAM_CANVAS_FIRST_ROW;
    unsigned vram_addr = (pos_Y / 8) * CHARS_WIDTH;
    unsigned char_line = pos_Y % 8;

    uint8_t *char_p = &VRAM[MZ1500_VRAM_CHAR + vram_addr];
    uint8_t *attr_p = &VRAM[MZ1500_VRAM_ATTR + vram_addr];
    uint8_t *pcglo_p = &VRAM[MZ1500_VRAM_PCGLO + vram_addr];
    uint8_t *pcghi_p = &VRAM[MZ1500_VRAM_PCGHI + vram_addr];

    for (unsigned char_x = 0; char_x < CHARS_WIDTH; char_x++)
    {
        unsigned attr_fgc = (*attr_p >> 4) & 0x07;
        unsigned attr_bgc = *attr_p & 0x07;
        unsigned attr_grp = ((*attr_p << 4) & 0x0800);

        unsigned cg_addr = attr_grp | (*char_p * 8);
        unsigned mask = CGROM[cg_addr + char_line];

        uint8_t fgc = colormap[attr_fgc];
        uint8_t bgc = colormap[attr_bgc];

        if (*pcghi_p & MZ1500_ATTRPCG_ENABLED)
        {
            /* PCG je na teto pozici povoleno */
            unsigned pcg_addr = (((*pcghi_p & 0xC0) << 2) | *pcglo_p) * 8;

            unsigned pcg0_mask = PCG0[pcg_addr + char_line];
            unsigned pcg1_mask = PCG1[pcg_addr + char_line];
            unsigned pcg2_mask = PCG2[pcg_addr + char_line];

            if (pcg_over_fg)
            {
                /* bit 1 = 1: i = p != 0 ? p : t */
                for (int bit = 0; bit < 8; bit++)
                {
                    /* index PCG: bit 0 rovina 1, bit 1 rovina 2, bit 2 rovina 3; levý bod = bit 7 */
                    unsigned pcg_color_id = ((pcg0_mask & 0x80) >> 7) |
                                            ((pcg1_mask & 0x80) >> 6) |
                                            ((pcg2_mask & 0x80) >> 5);
                    uint8_t char_color = (mask & 1) ? fgc : bgc;
                    uint8_t color = (pcg_color_id != 0) ? colormap[pcg_color_id] : char_color;
                    p[0] = color;
                    p[1] = color;

                    p += 2;
                    mask >>= 1;
                    pcg0_mask <<= 1;
                    pcg1_mask <<= 1;
                    pcg2_mask <<= 1;
                }
            }
            else
            {
                /* bit 1 = 0: i = bod svítí ? popředí : (p != 0 ? p : pozadí) */
                under_fg[0] = bgc;
                for (int bit = 0; bit < 8; bit++)
                {
                    unsigned pcg_color_id = ((pcg0_mask & 0x80) >> 7) |
                                            ((pcg1_mask & 0x80) >> 6) |
                                            ((pcg2_mask & 0x80) >> 5);
                    uint8_t color = (mask & 1) ? fgc : under_fg[pcg_color_id];
                    p[0] = color;
                    p[1] = color;

                    p += 2;
                    mask >>= 1;
                    pcg0_mask <<= 1;
                    pcg1_mask <<= 1;
                    pcg2_mask <<= 1;
                }
            }
        }
        else
        {
            /* PCG v buňce nepovoleno: jen text */
            for (int bit = 0; bit < 8; bit++)
            {
                uint8_t color = (mask & 1) ? fgc : bgc;
                p[0] = color;
                p[1] = color;
                p += 2;
                mask >>= 1;
            }
        }

        char_p++;
        attr_p++;
        pcglo_p++;
        pcghi_p++;
    }
}


/*
 * Wrapper pro kompatibilitu s event handlerem.
 * Parametr last_pixel se ignoruje — MZ-1500 renderuje po celych radcich.
 */
void framebuffer_MZ800_current_screen_row_fill(unsigned last_pixel)
{
    (void)last_pixel;
    framebuffer_MZ1500_screen_row_fill(g_gdg.beam_row);
}


void framebuffer_MZ800_all_screen_rows_fill(void)
{
    for (int i = VIDEO_BEAM_CANVAS_FIRST_ROW; i <= VIDEO_BEAM_CANVAS_LAST_ROW; i++)
    {
        framebuffer_MZ1500_screen_row_fill(i);
    }
}


/*
 *
 * Na konci viditelneho radku zaktualizujeme aktualni radek borderu ve framebufferu.
 *
 */
void framebuffer_border_current_row_fill(void)
{
    /* Pokud uz je radek ve framebufferu hotov, tak jdeme pryc */
    if (g_gdg.last_updated_border_pixel == VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1)
        return;

    unsigned beam_row = g_gdg.beam_row;
    uint8_t *p = g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH;

    if ((beam_row < VIDEO_BORDER_TOP_HEIGHT) || (beam_row > VIDEO_BORDER_TOP_HEIGHT + VIDEO_CANVAS_HEIGHT - 1))
    {
        memset(&p[g_gdg.last_updated_border_pixel], g_gdg.regBOR, VIDEO_DISPLAY_WIDTH - g_gdg.last_updated_border_pixel);
    }
    else
    {
        if (g_gdg.last_updated_border_pixel < VIDEO_BORDER_LEFT_WIDTH)
        {
            memset(&p[g_gdg.last_updated_border_pixel], g_gdg.regBOR, VIDEO_BORDER_LEFT_WIDTH - g_gdg.last_updated_border_pixel);
        }
        unsigned pos_x = (g_gdg.last_updated_border_pixel >= VIDEO_BORDER_LEFT_WIDTH + VIDEO_CANVAS_WIDTH) ? g_gdg.last_updated_border_pixel : VIDEO_BORDER_LEFT_WIDTH + VIDEO_CANVAS_WIDTH;
        memset(&p[pos_x], g_gdg.regBOR, VIDEO_DISPLAY_WIDTH - pos_x);
    }
}


/*
 *
 *  Prave doslo ke zmene borderu. Nez provedeme zmenu, tak zaktualizujeme aktualni radek az po misto, kde nastala zmena.
 *
 */
void framebuffer_border_changed(void)
{
    g_framebuffer.border_changes = SCRSTS_THIS_IS_CHANGED;

    unsigned beam_col = VIDEO_GET_SCREEN_COL(g_gdg.total_elapsed.ticks);
    unsigned beam_row = VIDEO_GET_SCREEN_ROW(g_gdg.total_elapsed.ticks);

    /* Osetreni situace, kdy OUT provedl zmenu na hranici mezi dvema snimky. */
    if (beam_row == VIDEO_SCREEN_HEIGHT)
    {
        beam_row = 0;
    }

    /* Pokud jsme na radku, ktery je mimo viditelnou oblast, tak neni potreba aktualizovat framebuffer. */
    if (beam_row > VIDEO_BEAM_DISPLAY_LAST_ROW)
        return;

    /* Pokud je tento radek ve framebufferu uz hotov, tak muzeme jit pryc. */
    if ((beam_row == g_gdg.beam_row) && (g_gdg.last_updated_border_pixel == VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1))
        return;

    /* Pokud doslo ke zmene na zacatku framebufferu, tak neni co updatovat. */
    if (beam_col == 0)
        return;

    /* Osetreni maximalni horni hranice paprsku na radku. */
    beam_col = (beam_col > VIDEO_BEAM_DISPLAY_LAST_COLUMN) ? (VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1) : beam_col;

    if (beam_row != g_gdg.beam_row)
    {
        g_gdg.last_updated_border_pixel = 0;
    }

    /*
     *  Nyni provedeme aktualizaci framebufferu.
     *  Ulozime stav od posledni aktualizace po nynejsi pozici - 1.
     *  Do last_updated ulozime pozici od ktere bude platit novy stav.
     */
    uint8_t *p = g_framebuffer.pixels + beam_row * VIDEO_DISPLAY_WIDTH;

    /* Jsme v hornim, nebo dolnim borderu? */
    if ((beam_row <= VIDEO_BEAM_BORDER_TOP_LAST_ROW) || (beam_row >= VIDEO_BEAM_BORDER_BOTOM_FIRST_ROW))
    {
        memset(&p[g_gdg.last_updated_border_pixel], g_gdg.regBOR, beam_col - g_gdg.last_updated_border_pixel);
        g_gdg.last_updated_border_pixel = beam_col;
    }
    else
    {
        /* Je potreba aktualizovat levy border? */
        if (g_gdg.last_updated_border_pixel <= VIDEO_BEAM_BORDER_LEFT_LAST_COLUMN)
        {
            unsigned last_pixel = (beam_col < VIDEO_BEAM_BORDER_LEFT_LAST_COLUMN) ? beam_col : VIDEO_BEAM_BORDER_LEFT_LAST_COLUMN + 1;
            memset(&p[g_gdg.last_updated_border_pixel], g_gdg.regBOR, last_pixel - g_gdg.last_updated_border_pixel);
            g_gdg.last_updated_border_pixel = last_pixel;
        }

        /* Je potreba aktualizovat pravy border? */
        if (beam_col >= VIDEO_BEAM_BORDER_RIGHT_FIRST_COLUMN)
        {
            unsigned start_pixel = (g_gdg.last_updated_border_pixel >= VIDEO_BEAM_BORDER_RIGHT_FIRST_COLUMN) ? g_gdg.last_updated_border_pixel : VIDEO_BEAM_BORDER_RIGHT_FIRST_COLUMN;
            memset(&p[start_pixel], g_gdg.regBOR, beam_col - start_pixel);
            g_gdg.last_updated_border_pixel = beam_col;
        }
    }
}


/*
 * MZ-1500 nema MZ-800 graficke rezimy — jen nastavime flag zmeny
 */
void framebuffer_MZ800_screen_changed(void)
{
    g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED;
}


void framebuffer_border_all_rows_fill(void)
{
    int i;

    for (i = 0; i < VIDEO_BORDER_TOP_HEIGHT; i++)
    {
        uint8_t *p = g_framebuffer.pixels + (i * VIDEO_DISPLAY_WIDTH);
        memset(p, g_gdg.regBOR, VIDEO_DISPLAY_WIDTH);
    }

    for (i = VIDEO_BORDER_TOP_HEIGHT; i < (VIDEO_BORDER_TOP_HEIGHT + VIDEO_BORDER_LEFT_HEIGHT); i++)
    {
        uint8_t *p = g_framebuffer.pixels + (i * VIDEO_DISPLAY_WIDTH);
        memset(p, g_gdg.regBOR, VIDEO_BORDER_LEFT_WIDTH);
    }

    for (i = VIDEO_BORDER_TOP_HEIGHT; i < (VIDEO_BORDER_TOP_HEIGHT + VIDEO_BORDER_RIGHT_HEIGHT); i++)
    {
        uint8_t *p = g_framebuffer.pixels + (i * VIDEO_DISPLAY_WIDTH) + (VIDEO_BORDER_LEFT_WIDTH + VIDEO_CANVAS_WIDTH);
        memset(p, g_gdg.regBOR, VIDEO_BORDER_RIGHT_WIDTH);
    }

    for (i = (VIDEO_BORDER_TOP_HEIGHT + VIDEO_BORDER_RIGHT_HEIGHT); i < VIDEO_DISPLAY_HEIGHT; i++)
    {
        uint8_t *p = g_framebuffer.pixels + (i * VIDEO_DISPLAY_WIDTH);
        memset(p, g_gdg.regBOR, VIDEO_DISPLAY_WIDTH);
    }
}


/*
 *
 * Sem si odskocime, pokud jsme zastavili emulator v cmthack a potrebujeme vykreslit kompletni screen.
 *
 */
void framebuffer_flush_full_screen(void)
{
    if (g_framebuffer.screen_changes | g_framebuffer.border_changes)
    {
        unsigned beam_row = g_gdg.beam_row;

        do
        {
            if (g_framebuffer.screen_changes)
            {
                if ((g_gdg.beam_row >= VIDEO_BEAM_CANVAS_FIRST_ROW) && (g_gdg.beam_row <= VIDEO_BEAM_CANVAS_LAST_ROW))
                {
                    if (!GDG_MZ800_DMD_TEST_MZ700)
                    {
                        framebuffer_MZ1500_screen_row_fill(g_gdg.beam_row);
                    }
                    else
                    {
                        framebuffer_update_MZ700_screen_row(g_gdg.beam_row);
                    }
                }
                g_gdg.screen_need_update_from = 0;
            }

            if (g_framebuffer.border_changes)
            {
                if (g_gdg.beam_row <= VIDEO_BEAM_DISPLAY_LAST_ROW)
                {
                    framebuffer_border_current_row_fill();
                    g_gdg.last_updated_border_pixel = 0;
                }
            }

            if (g_gdg.beam_row < VIDEO_SCREEN_HEIGHT - 1)
            {
                g_gdg.beam_row++;
            }
            else
            {
                g_gdg.beam_row = 0;
            }

        } while (g_gdg.beam_row != beam_row);

        if (g_framebuffer.screen_changes)
        {
            g_framebuffer.framebuffer_state |= FB_STATE_SCREEN_CHANGED;
        }

        if (g_framebuffer.border_changes)
        {
            g_framebuffer.framebuffer_state |= FB_STATE_BORDER_CHANGED;
        }
    }

    if (g_framebuffer.framebuffer_state || iface_video_get_redraw_full_screen_request())
    {
        framebuffer_screen_done();
        g_framebuffer.framebuffer_state = FB_STATE_NOT_CHANGED;
    }
}
