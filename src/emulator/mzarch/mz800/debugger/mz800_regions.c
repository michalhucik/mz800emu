/*
 * mz800_regions.c - REGION_LIST enumerace pro MZ-800
 *
 * Per-arch implementace pro REGION_LIST API z dbgapi_regions.h. Naplňuje
 * pole st_REGION_DESC regiony specifickými pro MZ-800: monitor ROM, CG-ROM,
 * VRAM (4 plane), CG-RAM a VRAM 700 (jen v MZ-700 compat módu), Memext
 * (RAM + FLASH banky), Ramdisk STD/PEZIK, PROHIBITED shadow.
 *
 * Banking detection:
 *   - mapped_now flag se počítá proti aktuálnímu g_memory.map + GDG DMD.
 *   - Pro fyzické VRAM plane je mapped_now=1 pokud DMD = MZ-800 mód a VRAM
 *     je viditelný (flag VRAM v g_memory.map).
 *   - Pro Memext/Ramdisk banky je mapped_now vždy 0 v REGION sense (jednotlivé
 *     banky nejsou logicky mapované; Z80 vidí jeden aktuální bank přes
 *     memram_read/write pointery).
 *
 * Connection detection:
 *   - Memext: g_memext.connection == MEMEXT_CONNECTION_YES
 *   - Ramdisk STD: g_ramdisk.std.connected
 *   - Ramdisk PEZIK: g_ramdisk.pezik[i].connected
 *   - PROHIBITED shadow: MEMORY_MZ800_MAP_TEST_PROHIBITED
 *   - EXVRAM (plane III/IV): vždy connected=1 - emu nemá runtime detection
 *     pro exVRAM, pole g_memory.EXVRAM je vždy alokované [neověřeno: zda
 *     je v reálném HW vždy připojené, či existuje odpojený stav].
 *
 * Licence: GPLv3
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

#include "main.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#if MZARCH == 800

#include <stdio.h>
#include <stdint.h>

#include "debugger/dbgapi_regions.h"
#include "debugger/dbgapi_regions_arch.h"
#include "hw-generic/memory/memory.h"
#include "hw-generic/memory/memext.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/ramdisk/rrd.h"
#include "mzarch/mz800/memory/mz800_memory.h"
#include "mzarch/mz800/gdg/mz800_gdg.h"


/* Pomocný buffer pro snprintf jmen (lokální, vlákno-bezpečné jen pro
 * jednoho vyzyvatele - REGION_LIST je serialised přes dbgapi mutex). */
static char s_name_buf[64];


int mz800_regions_collect(st_REGION_DESC *out, int max_count)
{
    int count = 0;

    /* ---- LOGICAL: vždy přítomný, mapuje na celých 64 KB Z80 prostoru. ---- */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_LOGICAL, 0, "Logical Z80",
        0x0000, 0x10000, 1, 1, 1);

    /* ---- RAM: plná 64 KB user DRAM bez ohledu na banking. ---- */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_RAM, 0, "User RAM (64 KB)",
        0x0000, MEMORY_SIZE_RAM, 1, 1, 1);

    /* ---- ROM_LOWER: monitor ROM 0x0000-0x0FFF (4 KB). ---- */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_ROM_LOWER, 0, "Monitor ROM lower (4 KB)",
        0x0000, ROM_SIZE_0000, 0, 1,
        MEMORY_MZ800_MAP_TEST_ROM_0000 ? 1 : 0);

    /* ---- ROM_UPPER: monitor ROM 0xE000-0xFFFF (8 KB). ---- */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_ROM_UPPER, 0, "Monitor ROM upper (8 KB)",
        0xE000, ROM_SIZE_E000, 0, 1,
        MEMORY_MZ800_MAP_TEST_ROM_E000 ? 1 : 0);

    /* ---- CGROM: 4 KB. Logical base 0x1000 (MZ-800 native, ROM_1000 flag).
     * Zapisovatelný pro debugger (rom_cgrom_write(): obě kopie CG-ROM); zápis procesoru
     * na 1000h se dál zahazuje. ---- */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_CGROM, 0, "CG-ROM (4 KB)",
        0x1000, ROM_SIZE_CGROM, 1, 1,
        MEMORY_MZ800_MAP_TEST_ROM_1000 ? 1 : 0);

    /* ---- MZ-700 compat: CGRAM_700, VRAM 700 char/attr. ---- *
     * V MZ-800 native modu jsou tyto regiony "skryté" za VRAM/banking;
     * v MZ-700 compat modu (DMD bit MZ700) jsou logicky přístupné.
     * Vždy enumerujeme - mapped_now reflektuje aktuální DMD. */
    int is_700_mode = (GDG_MZ800_DMD_TEST_MZ700) ? 1 : 0;

    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_CGRAM_700, 0, "CG-RAM (MZ-700 mode, 4 KB)",
        0xC000, 0x1000, 1, 1,
        (is_700_mode && MEMORY_MZ800_MAP_TEST_CGRAM) ? 1 : 0);

    /* VRAM 700: char + attr leží v rovině I (g_memory.VRAM[0x1000..0x1FFF],
     * mz800_memory.c: 0x1000 | (addr & 0x0FFF)): znaková 2 KB (D000-D7FF)
     * + atributová 2 KB (D800-DFFF). Pro REGION_LIST jsou to dva
     * samostatné regiony po 2 KB; obraz používá prvních 1000 bajtů
     * každého, zbytek je RAM. */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_VRAM_700_CHAR, 0, "VRAM 700 char (2 KB)",
        0xD000, 0x0800, 1, 1,
        (is_700_mode && MEMORY_MZ800_MAP_TEST_VRAM_D000) ? 1 : 0);

    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_VRAM_700_ATTR, 0, "VRAM 700 attr (2 KB)",
        0xD800, 0x0800, 1, 1,
        (is_700_mode && MEMORY_MZ800_MAP_TEST_VRAM_D000) ? 1 : 0);

    /* ---- VRAM PHYS PLANE I-IV (MZ-800 native, 8 KB každý). ---- *
     * Plane I: g_memory.VRAM[0..0x1FFF]
     * Plane II: g_memory.VRAM[0x2000..0x3FFF]
     * Plane III: g_memory.EXVRAM[0..0x1FFF]
     * Plane IV: g_memory.EXVRAM[0x2000..0x3FFF]
     * Pointery: g_memoryVRAM_I/II/III/IV.
     *
     * Plane III/IV jsou "connected" jen pokud je osazené rozšíření VRAM
     * MZ-1R25 (g_mz800_exvram_installed, volba [MZ800] exvram). Debugger
     * čte a zapisuje g_memory.EXVRAM přímo i bez osazení.
     *
     * mapped_now: 1 pokud DMD je v MZ-800 native modu a VRAM flag set. */
    int mz800_vram_mapped =
        (!is_700_mode && MEMORY_MZ800_MAP_TEST_VRAM_8000) ? 1 : 0;
    int mz800_vram_a000_mapped =
        (!is_700_mode && MEMORY_MZ800_MAP_TEST_VRAM_A000) ? 1 : 0;

    /* Plane I (logical base 0x8000 v 4-plane SCRW320 modu). */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_VRAM_PHYS_PLANE, 0, "VRAM plane I (8 KB)",
        0x8000, MEMORY_SIZE_VRAM_BANK, 1, 1, mz800_vram_mapped);

    /* Plane II (logical base 0xA000 v SCRW640 modu - jinak nemapovaný). */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_VRAM_PHYS_PLANE, 1, "VRAM plane II (8 KB)",
        0xA000, MEMORY_SIZE_VRAM_BANK, 1, 1, mz800_vram_a000_mapped);

    /* Plane III (EXVRAM první půlka, 8 KB). Nemapovaný do CPU prostoru
     * přímo - je viditelný jen pro GDG. Logical_base = 0xFFFFFFFF. */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_VRAM_PHYS_PLANE, 2, "VRAM plane III (8 KB, exVRAM)",
        0xFFFFFFFFu, MEMORY_SIZE_VRAM_BANK, 1, g_mz800_exvram_installed ? 1 : 0, 0);

    /* Plane IV (EXVRAM druhá půlka, 8 KB). Dtto. */
    dbgapi_regions_add(out, &count, max_count,
        REGION_KIND_VRAM_PHYS_PLANE, 3, "VRAM plane IV (8 KB, exVRAM)",
        0xFFFFFFFFu, MEMORY_SIZE_VRAM_BANK, 1, g_mz800_exvram_installed ? 1 : 0, 0);

    /* ---- Memext: RAM + FLASH banky. ---- *
     * Luftner: 128 RAM banks (4 KB) + 128 FLASH banks (rawbank 0x80..0xFF).
     * PEHU: 64 bank po 8 KB = 128 raw 4 KB kusů (MEMEXT_PEHU_RAW_BANKS),
     * žádný FLASH.
     *
     * Region = raw 4 KB kus (MEMEXT_RAW_BANK_SIZE), sub_id = raw index;
     * PEHU banka b leží v kusech 2*b a 2*b + 1.
     *
     * Enumerujeme jen pokud Memext připojen - jinak by uživatel viděl
     * 256 disconnected entries. */
    if (MEMEXT_TEST_CONNECTED) {
        int is_luftner = MEMEXT_TEST_TYPE_LUFTNER ? 1 : 0;
        const char *type_label = is_luftner ? "Luftner" : "PEHU";

        /* Počet raw 4 KB kusů RAM: 128 u Luftneru i u PEHU. PEHU má 8 KB
         * banky (MEMEXT_PEHU_BANK_SIZE), debug API ale čte po raw kusech
         * (memext_get_ram_read_pointer_by_rawbank), takže 64 bank PEHU =
         * MEMEXT_PEHU_RAW_BANKS kusů. */
        int ram_bank_count = is_luftner ? MEMEXT_LUFTNER_BANKS : MEMEXT_PEHU_RAW_BANKS;

        for (int bank = 0; bank < ram_bank_count; bank++) {
            snprintf(s_name_buf, sizeof(s_name_buf),
                "Memext %s RAM bank 0x%02X (4 KB)", type_label, bank);
            dbgapi_regions_add(out, &count, max_count,
                REGION_KIND_MEMEXT_RAM, bank, s_name_buf,
                0xFFFFFFFFu, MEMEXT_RAW_BANK_SIZE, 1, 1, 0);
        }

        /* FLASH banks: 0x80..0xFF jen pro Luftner. */
        if (is_luftner) {
            for (int bank = MEMEXT_LUFTNER_BANKS;
                 bank < 2 * MEMEXT_LUFTNER_BANKS; bank++)
            {
                snprintf(s_name_buf, sizeof(s_name_buf),
                    "Memext Luftner FLASH bank 0x%02X (4 KB)", bank);
                /* FLASH je R-only z pohledu Memory Browseru - writable=0. */
                dbgapi_regions_add(out, &count, max_count,
                    REGION_KIND_MEMEXT_FLASH, bank, s_name_buf,
                    0xFFFFFFFFu, MEMEXT_RAW_BANK_SIZE, 0, 1, 0);
            }
        }
    }

    /* ---- Ramdisk STD: enumerace per bank (každá 64 KB). ---- *
     * Počet bank = (size_mask + 1) - viz ramdisk.h:62-68. R/O dle type. */
    if (RAMDISK_TEST_STD_CONNECTED) {
        int n_banks = ramdisk_std_active()->size + 1;
        int is_ro = (ramdisk_std_active()->type & RAMDISK_IS_READONLY) ? 1 : 0;
        for (int bank = 0; bank < n_banks; bank++) {
            snprintf(s_name_buf, sizeof(s_name_buf),
                "Ramdisk STD bank 0x%02X (64 KB)", bank);
            dbgapi_regions_add(out, &count, max_count,
                REGION_KIND_RAMDISK_STD, bank, s_name_buf,
                0xFFFFFFFFu, 0x10000, is_ro ? 0 : 1, 1, 0);
        }
    }

    /* ---- Ramdisk PEZIK: 2 instance × 8 banků po 64 KB = 512 KB každá. ---- *
     * Celková velikost = 8 * 64 KB = 512 KB (ramdisk.c:257 - 8 * DEF_BANK_SIZE).
     * Latch addressing 19 bitů (bank top 3 bity z addr, 16-bit latch).
     *
     * Per-bank enumerace: každá instance emit 8 regionů po 64 KB.
     * sub_id encoding: pezik_instance * 8 + bank_idx
     *   - 0..7  = pezik index 0 (port 0x68), banky 0..7
     *   - 8..15 = pezik index 1 (port 0xE8), banky 0..7
     * Read/write dekóduje sub_id zpět na (instance, bank_offset). */
    for (int pi = 0; pi < 2; pi++) {
        if (!g_ramdisk.pezik[pi].connected) continue;
        const char *port_label = (pi == RAMDISK_PEZIK_E8) ? "E8" : "68";
        for (int bank = 0; bank < 8; bank++) {
            snprintf(s_name_buf, sizeof(s_name_buf),
                "Ramdisk PEZIK %s bank 0x%02X (64 KB)", port_label, bank);
            dbgapi_regions_add(out, &count, max_count,
                REGION_KIND_RAMDISK_PEZIK, pi * 8 + bank, s_name_buf,
                0xFFFFFFFFu, 0x10000, 1, 1, 0);
        }
    }

    if (g_rrd.image) {
        for (int chip = 0; chip < 4; ++chip) {
            snprintf(s_name_buf, sizeof(s_name_buf), "RRD 1.1 IC%d %s (512 KiB)",
                     10 + chip, chip == 3 ? "Flash" : "SRAM");
            dbgapi_regions_add(out, &count, max_count, REGION_KIND_RRD_CHIP, chip, s_name_buf,
                               0xffffffffu, RRD_CHIP_SIZE, 0, 1, 0);
        }
    }

    /* ---- PROHIBITED shadow: virtuální region $E009-$FFFF vracející poslední
     * bajt na datové sběrnici (měření na MZ-800; zákaz platí od $E000). ---- *
     * Enumerujeme jen pokud aktuálně aktivní (OUT 0xE5). Velikost = 0x10000
     * - 0xE009 = 0x1FF7 bajtů (= 8183). Logical base 0xE009. */
    if (MEMORY_MZ800_MAP_TEST_PROHIBITED) {
        dbgapi_regions_add(out, &count, max_count,
            REGION_KIND_PROHIBITED_SHADOW, 0, "Prohibited shadow (last bus byte)",
            0xE009, 0x10000 - 0xE009, 0, 1, 1);
    }

    return count;
}

#endif /* MZARCH == 800 */
#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
