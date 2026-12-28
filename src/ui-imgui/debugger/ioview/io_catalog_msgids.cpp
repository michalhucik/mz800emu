/**
 * @file   io_catalog_msgids.cpp
 * @brief  Seznam překládaných textů katalogu I/O portů a jejich překlad (kontrakty v io_catalog_msgids.h).
 *
 * Texty musí být znak po znaku stejné jako v emulator/debugger/io_catalog.c
 * (popisy bitů a dlouhé názvy portů). Při změně textu v katalogu změnit
 * i tady a doplnit překlady; neshodu ohlásí test
 * test_catalog_texts_have_msgids (tests/ui/test_d9c_ioports.cpp).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "i18n.h"

#include "io_catalog_msgids.h"

const char *const g_io_catalog_msgids[] = {
    /* joystick */
    N_("Up (pressed when 0)"),
    N_("Down (pressed when 0)"),
    N_("Left (pressed when 0)"),
    N_("Right (pressed when 0)"),
    N_("Trigger 1 (pressed when 0)"),
    N_("Trigger 2 (pressed when 0)"),
    /* GDG: DMD, Status, WF, RF, scroll, border, Superimpose */
    N_("Graphics block select, LSB"),
    N_("Graphics block select"),
    N_("Mode width (0=320, 1=640) - MZ-800 only"),
    N_("MZ-700 mode (1=MZ-700)"),
    N_("unused"),
    N_("State of the TEMPO signal"),
    N_("DIP SW1 (1=MZ-700, 0=MZ-800)"),
    N_("Current state of the CKSW signal (Superimpose)"),
    N_("Always 0 (verified)"),
    N_("State of the VSYNC signal"),
    N_("State of the HSYNC signal"),
    N_("State of the VBLNK signal"),
    N_("State of the HBLNK signal"),
    N_("JOY-A SW1 (display) / X axis (vblank), via joymz; otherwise 0"),
    N_("JOY-A SW2 (display) / Y axis (vblank), via joymz; otherwise 0"),
    N_("JOY-B SW1 (display) / X axis (vblank), via joymz; otherwise 0"),
    N_("JOY-B SW2 (display) / Y axis (vblank), via joymz; otherwise 0"),
    N_("Plane 0 select"),
    N_("Plane 1 select"),
    N_("Plane 2 select"),
    N_("Plane 3 select"),
    N_("VRAM bank (0=primary, 1=secondary)"),
    N_("Write mode (0=SINGLE,1=EXOR,2=OR,3=RESET,4=REPLACE,6=PSET)"),
    N_("reserved"),
    N_("Search mode (1=search for the 1st pixel)"),
    N_("Lower 8 bits of the scroll offset (SOF)"),
    N_("Upper 2 bits of the scroll offset (SOF)"),
    N_("ignored"),
    N_("Scroll width (chars / row of the scroll area)"),
    N_("Scroll start address (address of the start of the scroll area)"),
    N_("Scroll end address (address of the end of the scroll area)"),
    N_("Border color (4-bit, GDG palette)"),
    N_("Superimpose enable (1 = ON)"),
    /* 8255 PPI, 8253 CTC */
    N_("Keyboard column 0..9"),
    N_("JOY1 enable (0 = scan)"),
    N_("JOY2 enable (0 = scan)"),
    N_("Cursor blinking timer reset (0 = reset)"),
    N_("Keyboard row bit 0 (0 = pressed)"),
    N_("Keyboard row bit 1 (0 = pressed)"),
    N_("Keyboard row bit 2 (0 = pressed)"),
    N_("Keyboard row bit 3 (0 = pressed)"),
    N_("Keyboard row bit 4 (0 = pressed)"),
    N_("Keyboard row bit 5 (0 = pressed)"),
    N_("Keyboard row bit 6 (0 = pressed)"),
    N_("Keyboard row bit 7 (0 = pressed)"),
    N_("PC lower dir (Mode Set: 1=in, 0=out) / BSR: bit value"),
    N_("PB dir (Mode Set: 1=in, 0=out) / BSR: PC bit idx LSB"),
    N_("Group B Mode (Mode Set: 0/1) / BSR: PC bit idx"),
    N_("PC upper dir (Mode Set: 1=in, 0=out) / BSR: PC bit idx MSB"),
    N_("PA dir (Mode Set only: 1=in, 0=out)"),
    N_("Group A Mode (Mode Set only: 00=M0, 01=M1, 1x=M2)"),
    N_("1 = Mode Set, 0 = PC Bit Set/Reset"),
    N_("Counting mode: 0 = binary, 1 = BCD"),
    N_("Mode 0..5 (M2:M1:M0)"),
    N_("Read/Load Format: 00=Latch, 01=LSB, 10=MSB, 11=LSB+MSB"),
    N_("Counter Select: 00=CTC0, 01=CTC1, 10=CTC2, 11=Illegal"),
    N_("OUT: blocking of the audio from CTC0 (0=mute)"),
    N_("OUT: data to CMT"),
    N_("OUT: blocking of the INT from CTC2 (0=disabled)"),
    N_("OUT: CMT motor control (rising edge)"),
    N_("IN:  CMT motor state"),
    N_("IN:  data from CMT"),
    N_("IN:  cursor blinking timer"),
    N_("IN:  VBLN"),
    /* Z80 PIO: port A */
    N_("Printer BUSY (/RDA, IN)"),
    N_("Printer status (/STA, IN)"),
    N_("Not connected (IN, grounded, reads 0)"),
    N_("Inverted CTC0 OUT0 (IN)"),
    N_("CTC0 OUT0, not inverted (IN)"),     /* MZ-1500 */
    N_("VBLN (0 = vertical blanking, IN)"),
    N_("CTC2 OUT2, not inverted (IN)"),     /* MZ-1500 */
    N_("Printer reset IRT (OUT)"),
    N_("Printer strobe (OUT)"),
    /* Z80 PIO: port B */
    N_("Printer data bit 0 (OUT)"),
    N_("Printer data bit 1 (OUT)"),
    N_("Printer data bit 2 (OUT)"),
    N_("Printer data bit 3 (OUT)"),
    N_("Printer data bit 4 (OUT)"),
    N_("Printer data bit 5 (OUT)"),
    N_("Printer data bit 6 (OUT)"),
    N_("Printer data bit 7 (OUT)"),
    N_("LSB nibble selects type: 0=Vec, 0011=IDW, 0111=ICW, 1111=MCW"),
    N_("MSB nibble: mode for MCW (b7:6), MF/AND/HIGH for ICW, etc."),
    /* FDC */
    N_("Drive ID 0..3 (only when EDR=1)"),
    N_("Enable Drive change (1 = bits 0-1 are written)"),
    N_("Motor on/off (1 = on)"),
    N_("Side select (0 = side A, 1 = side B)"),
    N_("Density (0 = DD 250 kbit/s, 1 = HD 500 kbit/s)"),
    N_("Interrupt enable (only when g_fdc[FDC0].hd_patch == 1)"),
    /* bankování paměti */
    N_("ROM mapped at 0x0000-0x0FFF (Monitor)"),
    N_("ROM mapped at 0x1000-0x1FFF (CG-ROM in 800 native, depends on GDG.DMD bit 3)"),
    N_("MZ-700 mode: CGRAM at C000-CFFF; MZ-800 native: VRAM at 8000-9FFF/BFFF (depends on GDG.DMD bit 3)"),
    N_("ROM at E000-FFFF (+ in MZ-700 mode also VRAM at D000-DFFF)"),
    N_("Prohibited mode (OUT 0xE5 set, OUT 0xE6 clear). Reads E009-FFFF return 0x1A shadow."),
    N_("ROM at E000-FFFF + VRAM text at D000-DFFF, mapped IO ports E000-E00F"),
    N_("Prohibited mode (OUT 0xE5 set, OUT 0xE6 clear). E800-FFFF detached, reads return 0xFF."),
    N_("Upper area: ROM at E800-FFFF + VRAM text D000 + mapped IO ports E000-E00F"),
    N_("D000-EFFF special mapping selector (0=None, 1=CGROM, 2=PCG1, 3=PCG2, 4=PCG3)"),
    /* dlouhé názvy portů */
    N_("GDG Write Format register (write-only)"),
    N_("GDG Read Format register (write-only)"),
    N_("Display Mode register (write)"),
    N_("Status register (read): VBLN/HBLN/VSY/HSY/TEMPO/CKSW/SW1"),
    N_("Scroll offset low 8 bits (16-bit IORQ, bus 0x01CF)"),
    N_("Scroll offset upper 2 bits (16-bit IORQ, bus 0x02CF)"),
    N_("Scroll width (16-bit IORQ, bus 0x03CF)"),
    N_("Scroll start address (16-bit IORQ, bus 0x04CF)"),
    N_("Scroll end address (16-bit IORQ, bus 0x05CF)"),
    N_("Border color (16-bit IORQ, bus 0x06CF)"),
    N_("Superimpose enable (16-bit IORQ, bus 0x07CF)"),
    N_("Palette / palette group register (write-only)"),
    N_("Joystick 0 input (read; mirror via joy_read_byte)"),
    N_("Joystick 1 input (read; mirror via joy_read_byte)"),
    N_("Sharp banking via GDG (state mirror = g_memory.map byte)"),
    N_("Sharp banking reset to default mapping (state mirror = g_memory.map byte)"),
    N_("Sharp banking - Prohibited mode (state mirror = g_memory.map byte)"),
    N_("Sharp banking - clear Prohibited (state mirror = g_memory.map byte)"),
    N_("Memory expansion (memext) bank select - per-page state in g_memext.map[16], see Memory Map window"),
    N_("Keyboard column select + JOY enable"),
    N_("Keyboard row data (keyboard scan)"),
    N_("CMT data + audio gate + INT mask"),
    N_("8255 Control word (mode select / Bit Set-Reset)"),
    N_("Audio output counter (gate via PPI PC0)"),
    N_("HSYNC divider counter"),
    N_("INT divider counter (50Hz frame INT)"),
    N_("8253 Control word (counter select + Read/Load Format + Mode + BCD)"),
    N_("Memory-mapped 8255 PPI Port A (keyboard column select + JOY enable)"),
    N_("Memory-mapped 8255 PPI Port B (keyboard row data)"),
    N_("Memory-mapped 8255 PPI Port C (CMT data + audio gate + INT mask)"),
    N_("Memory-mapped 8255 PPI Control word (mode select / Bit Set-Reset)"),
    N_("Memory-mapped 8253 CTC Counter 0 (audio output)"),
    N_("Memory-mapped 8253 CTC Counter 1 (HSYNC divider)"),
    N_("Memory-mapped 8253 CTC Counter 2 (INT divider)"),
    N_("Memory-mapped 8253 CTC Control word (counter select + RLF + Mode + BCD)"),
    N_("Memory-mapped CTC0 GATE0 bit 0 (W) / GDG Status (R)"),
    N_("WD279x status (R) / command (W)"),
    N_("WD279x track register"),
    N_("WD279x sector register"),
    N_("WD279x data register (Sharp inverts data + side)"),
    N_("Motor on/off + drive select (Sharp external logic, not WD279x); mirror from g_fdc[FDC0].wd279x.MOTOR latch"),
    N_("Side select (Sharp inverts value vs standard logic); mirror from g_fdc[FDC0].wd279x.SIDE latch"),
    N_("Density select (0 = DD, 1 = HD); mirror from g_fdc[FDC0].wd279x.DENSITY latch"),
    N_("HD Patch external interrupt enable (Sharp HD/PATCH mod); mirror from g_fdc[FDC0].wd279x.EINT latch"),
    N_("WD279x status (R) / command (W) - secondary FDC"),
    N_("WD279x track register - secondary FDC"),
    N_("WD279x sector register - secondary FDC"),
    N_("WD279x data register (Sharp inverts data + side) - secondary FDC"),
    N_("Motor on/off + drive select (Sharp external logic, not WD279x); mirror from g_fdc[FDC1].wd279x.MOTOR latch"),
    N_("Side select (Sharp inverts value vs standard logic); mirror from g_fdc[FDC1].wd279x.SIDE latch"),
    N_("Density select (0 = DD, 1 = HD); mirror from g_fdc[FDC1].wd279x.DENSITY latch"),
    N_("HD Patch external interrupt enable (Sharp HD/PATCH mod); mirror from g_fdc[FDC1].wd279x.EINT latch"),
    N_("SN76489AN sound generator (mono / stereo right)"),
    N_("Second PSG channel left (only with allow_psg1 stereo)"),
    N_("Second PSG channel right (only with allow_psg1 stereo)"),
    N_("Voice card connector: W bit 7 = reset, 6 = external ROM, 5 = BUSY, 4 = DATA; R bit 4 = ACK (0 without a card, the card is not emulated)"),
    N_("SN76489 both channels (write to both - mono fallback)"),
    N_("SN76489 left channel (PSG0)"),
    N_("SN76489 right channel (PSG1)"),
    N_("Z80 PIO control register A (MCW / ICW / Vector / follow-up byte)"),
    N_("Z80 PIO control register B (MCW / ICW / Vector / follow-up byte)"),
    N_("Printer status and control + CTC0/VBLN inputs"),
    N_("Printer status and control + CTC0/CTC2 inputs"),     /* MZ-1500 */
    N_("Printer data (OUT)"),
    N_("Touch-triggered (write value ignored): activates emu-side MZF load (cmthack_load_file)"),
    N_("Touch-triggered (write value ignored): activates emu-side MZF body read (cmthack_read_mzf_body)"),
    N_("Touch-triggered (write value ignored): ROM WHEAD (E = CCh) or WDATA (E = 53h) stores the file on the Virtual CMT tape (cmthack_save_block)"),
    N_("Touch-triggered (write value ignored): ROM VERFY compares memory with the open tape block (cmthack_verify_block)"),
    N_("Unicard manager command register (unimgr CMD)"),
    N_("Unicard manager data register (unimgr DATA)"),
    N_("Pezik ramdisk type 0 (shifted), bank 0 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 0, bank 1 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 0, bank 2 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 0, bank 3 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 0, bank 4 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 0, bank 5 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 0, bank 6 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 0, bank 7 (banking, not bit-mapped)"),
    N_("ATA data register (8-bit data port) (ATA command/data, not bit-mapped)"),
    N_("ATA error (R) / features (W) (ATA command/data, not bit-mapped)"),
    N_("ATA sector count register (ATA command/data, not bit-mapped)"),
    N_("ATA sector number register (LBA0-7) (ATA command/data, not bit-mapped)"),
    N_("ATA cylinder low register (LBA8-15) (ATA command/data, not bit-mapped)"),
    N_("ATA cylinder high register (LBA16-23) (ATA command/data, not bit-mapped)"),
    N_("ATA drive/head register (LBA24-27 + drv) (ATA command/data, not bit-mapped)"),
    N_("ATA status (R, R/O info bits BUSY/READY/DRQ/...) / command (W) (ATA command/data, not bit-mapped)"),
    N_("Pezik ramdisk type 1, bank 0 (banking, not bit-mapped)"),
    N_("Pezik bank 1 OR Std ramdisk bank-select (W) (banking, not bit-mapped)"),
    N_("Pezik bank 2 OR Std ramdisk data byte (auto-incr) (banking, not bit-mapped)"),
    N_("Pezik bank 3 OR Std ramdisk offset latch (W) (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 1, bank 4 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 1, bank 5 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 1, bank 6 (banking, not bit-mapped)"),
    N_("Pezik ramdisk type 1, bank 7 (banking, not bit-mapped)"),
    N_("Z80 SIO Channel A data register (Z80 SIO command/data, not bit-mapped)"),
    N_("Z80 SIO Channel B data register (Z80 SIO command/data, not bit-mapped)"),
    N_("Z80 SIO Channel A control register (Z80 SIO command/data, not bit-mapped)"),
    N_("Z80 SIO Channel B control register (Z80 SIO command/data, not bit-mapped)"),
    N_("Std ramdisk reset bank/offset to 0 (read trigger) (banking, not bit-mapped)"),
    N_("Std ramdisk read byte at offset (auto-incr) (banking, not bit-mapped)"),
    N_("Std ramdisk read byte at offset (auto-incr) - MZ-1500/MZ-700 layout (banking, not bit-mapped)"),
    N_("Std ramdisk write byte at offset (auto-incr) (banking, not bit-mapped)"),
};

const size_t g_io_catalog_msgids_count = sizeof(g_io_catalog_msgids) / sizeof(g_io_catalog_msgids[0]);

const char *io_catalog_tr(const char *text)
{
    if (!text || !text[0])
        return "";
    return _(text);
}
