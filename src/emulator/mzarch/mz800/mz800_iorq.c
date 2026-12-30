#include "main.h"
#include <stdio.h>
#include <stdint.h>

#include "mzarch/mzarch_config.h"
#include "libs/cpu-z80/z80.h"
#include "mzarch/mz800/gdg/mz800_gdg.h"
#include "hw-generic/ctc8253/ctc8253.h"
#include "hw-generic/pio8255/pio8255.h"
#include "hw-generic/memory/memory.h"
#include "hw-generic/memory/memext.h"
#include "hw-generic/cmt/cmthack.h"
#include "hw-generic/psg/psg.h"
#include "mzarch/mz800/mz800_bus_owners.h"

#if HAVE_PIOZ80
#include "hw-generic/pioz80/pioz80.h"
#endif

#if HAVE_JOY
#include "hw-generic/joy/joy.h"
#endif /* HAVE_JOY */

#if CFG_HWEXT_HAVE_FDC
#include "hw-generic/fdc/fdc.h"
#endif /* CFG_HWEXT_HAVE_FDC */

#if CFG_HWEXT_HAVE_IDE8
#include "hw-generic/ide8/ide8.h"
#endif /* CFG_HWEXT_HAVE_IDE8 */

#if CFG_HWEXT_HAVE_GIDE
#include "hw-generic/gide/gide.h"
#endif /* CFG_HWEXT_HAVE_GIDE */

#if CFG_HWEXT_HAVE_RAMDISK
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/ramdisk/rrd.h"
#endif /* CFG_HWEXT_HAVE_RAMDISK */

#include "hw-generic/unicard/unicard.h"
#include "hw-generic/romdisk/romdisk.h"

#if CFG_HWEXT_HAVE_QDISK
#include "hw-generic/qdisk/qdisk.h"
#endif /* CFG_HWEXT_HAVE_QDISK */

// debug
#include "hw-generic/gdg/gdg.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/trace/iorqlog.h"
#include "debugger/io_catalog.h"
#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
#include <json-glib/json-glib.h>
#include "mcp/event_bus.h"
#endif
#else
/* No-op definice pro release/non-debug build - flag g_tracelog_iorq_unconnected
 * v non-debug kompilaci neexistuje. */
#define TRACELOG_IORQ_MARK_UNCONNECTED()  do { } while (0)
#define TRACELOG_IORQ_MARK_HANDLED()      do { } while (0)
#endif

/**
 * @brief Čtení CPU z I/O portu (IN) v MZ-800.
 *
 * Nepřipojený port vrací ducha sběrnice (regDBUS_latch). Bajt, který čtení
 * vrátí, zůstane na sběrnici jako nový duch: regDBUS_latch = návratová
 * hodnota (změřeno na MZ-800 2026-11-26, emu-experiments
 * im2-vector/hwtest/VYSLEDKY1.md: po IN A,(0FFh) z Z80 PIO je vektor IM 2
 * bez PIO hodnota, kterou PIO vrátilo; IN z volného portu 0A0h přečte
 * ducha, tedy operand 0A0h).
 *
 * @param cpu       Instance CPU (nepoužito).
 * @param addr      Adresa portu (A15 až A0, rozhoduje A7 až A0).
 * @param user_data Nepoužito.
 * @return Přečtený bajt.
 * @post g_mzarch_main.regDBUS_latch == návratová hodnota.
 * @pre Emu vlákno.
 */
uint8_t port_read_cb(z80_t *cpu, uint16_t addr, void *user_data)
{
    (void)cpu;
    (void)user_data;

    uint8_t retval;
    uint8_t port_lsb = addr & 0xff;
#if CFG_HWEXT_HAVE_FDC
    uint8_t uc_fdc = 0;
#endif

    mzarch_main_insideop_iorq();

    if (rrd_owns_port(addr, false)) {
        rrd_tick();
        retval = g_mzarch_main.regDBUS_latch;
        if (!rrd_port_read(&g_rrd, addr, false, &retval)) TRACELOG_IORQ_MARK_UNCONNECTED();
        g_mzarch_main.regDBUS_latch = retval;
        return retval;
    }

    switch (port_lsb)
    {

    case 0x50:
    case 0x51:
        /* cteme Unicard */
        if (UNICARD_TEST_IS_CONNECTED)
        {
            retval = unicard_read_byte(addr);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;

    case 0x52:
    case 0x53:
        /* Zrcadla 50h a 51h: jen firmware, který je registruje
         * (unicard_fw.h, mirror_ports); jinak volný port. */
        if (unicard_port_is_mapped(port_lsb))
        {
            retval = unicard_read_byte(addr);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;

#if CFG_HWEXT_HAVE_RAMDISK
    case 0x68:
    case 0x69:
    case 0x6a:
    case 0x6b:
    case 0x6c:
    case 0x6d:
    case 0x6e:
    case 0x6f:
        /* cteme posunuty Pezik: 0x68 - 0x6f */
        if (g_ramdisk.pezik[RAMDISK_PEZIK_68].connected)
        {
            retval = ramdisk_pezik_read_byte(addr);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;
#endif

#if CFG_HWEXT_HAVE_IDE8
    case 0x78:
    case 0x79:
    case 0x7a:
    case 0x7b:
    case 0x7c:
    case 0x7d:
    case 0x7e:
    case 0x7f:
        /* cteme IDE8: 0x78 - 0x7f */
        if (IDE8_TEST_CONNECTED)
        {
            retval = ide8_read_byte(port_lsb & 0x07);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;
#endif

    case 0xce:
        /* cteme DMD status: 0xce */
        //            printf ("sts: 0x%02x\n", g_mzarch_main.cpu->pc );
        // nyni uz mame overeno, ze cteni z 0xce se chova stejne v 700 i 800 modu
        retval = gdg_read_dmd_status_ioop();
        break;

    case 0xd0:
    case 0xd1:
    case 0xd2:
    case 0xd3:
        /* cteme z PIO8255: 0xd0 - 0xd3  */
        if (!GDG_MZ800_DMD_TEST_MZ700)
        {
            retval = pio8255_read(port_lsb & 0x03);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;

    case 0xd4:
    case 0xd5:
    case 0xd6:
        /* cteme z CTC8253: 0xd4 - 0xd6, 0xd7 cist nelze */
        if (!GDG_MZ800_DMD_TEST_MZ700)
        {
            retval = ctc8253_read_byte(port_lsb & 0x03);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;

#if CFG_HWEXT_HAVE_FDC
    case 0xd8:
    case 0xd9:
    case 0xda:
    case 0xdb:
        /* cteme do WDC: 0xd8 - 0xdf */
        /* Karta s vlastním řadičem může čtení registru stopy převzít
         * (unicard_fw.h, port_read; uc3: prázdná mechanika A pro IPL). */
        if ((port_lsb == 0xd9) && !(g_fdc[FDC0].connected && g_fdc[FDC0].wd279x.wd1773)
            && (unicard_port_read_ex(addr, &uc_fdc) == UNICARD_FW_PORT_DATA))
        {
            retval = uc_fdc;
        }
        else if (g_fdc[FDC0].connected)
        {
            fdc_read_byte(&g_fdc[FDC0], port_lsb, &retval);
            // printf("%s() - FDC addr: 0x%02x, value: 0x%02x, regPC: 0x%04x, gdg_screens: %u, gdg_px: %u\n", __func__, addr&0xff, retval, g_mzarch_main.cpu->pc, g_gdg.total_elapsed.screens, g_gdg.total_elapsed.ticks);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;
#endif

#if CFG_HWEXT_HAVE_FDC
    /* FDC1 (sekundární) - chip data porty 0x58 - 0x5b. */
    case 0x58:
    case 0x59:
    case 0x5a:
    case 0x5b:
        /* Karta s vlastním řadičem může čtení registru stopy převzít
         * (unicard_fw.h, port_read; uc3: prázdná mechanika A pro IPL). */
        if ((port_lsb == 0x59) && (unicard_port_read_ex(addr, &uc_fdc) == UNICARD_FW_PORT_DATA))
        {
            retval = uc_fdc;
        }
        else if (fdc_is_active(&g_fdc[FDC1]))
        {
            fdc_read_byte(&g_fdc[FDC1], port_lsb, &retval);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;
#endif

    case 0xe0:
    case 0xe1:
        /* cteme memory mapper: 0xe0 - 0xe1
         * Memory mapper je write-only - read vrací bus latch (= ghost). */
        memory_map_pread(port_lsb);
        retval = g_mzarch_main.regDBUS_latch;
        TRACELOG_IORQ_MARK_UNCONNECTED();
        break;

#if CFG_HWEXT_HAVE_RAMDISK
    case 0xe8:
    case 0xe9:
    case 0xeb:
    case 0xec:
    case 0xed:
    case 0xee:
    case 0xef:
        /* cteme Pezik: 0xe8 - 0xef */
        if (g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected)
        {
            retval = ramdisk_pezik_read_byte(addr);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;

    case 0xea:
        /* pezik, nebo std ramdisk */
        if (g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected)
        {
            retval = ramdisk_pezik_read_byte(addr);
        }
        else if (RAMDISK_TEST_STD_CONNECTED)
        {
            retval = ramdisk_std_read_byte(port_lsb);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;
#endif

    /* Joysticky (0F0h = JOY0, 0F1h = JOY1). Budič 74LS365 budí jen DT0 až
     * DT5 (SM str. 35 a 44, báze hw/17-joystick.md); povolují ho AD0 a /JOY,
     * strobe PA4 / PA5 budí jen společný vodič ovladače. Bity 6 a 7 proto
     * nebudí nikdo a mají hodnotu ducha sběrnice (bity posledního bajtu
     * instrukce IN: IN A,(n) 11b, IN r,(C) 01b, INI/IND/INIR/INDR 10b),
     * stejně jako celý bajt nepřipojeného portu. Změřeno na MZ-800 bez
     * joysticku 2026-12-01 (tests/data/joy_bus: FFh, 7Fh, BFh se strobe
     * i bez něj, horní polovina adresy vliv nemá; INDR neměřeno). */
#if HAVE_JOY
    case 0xf0:
        /* Bez strobe (PA4 = 1) žádný spínač nesepne: DT0 až DT5 v klidu = 1. */
        retval = g_pio8255.signal_PA_joy1_enabled ? joy_read_byte(JOY_DEVID_0) : 0xff;
        retval = (uint8_t)((retval & 0x3f) | (g_mzarch_main.regDBUS_latch & 0xc0));
        break;

    case 0xf1:
        /* Bez strobe (PA5 = 1) žádný spínač nesepne: DT0 až DT5 v klidu = 1. */
        retval = g_pio8255.signal_PA_joy2_enabled ? joy_read_byte(JOY_DEVID_1) : 0xff;
        retval = (uint8_t)((retval & 0x3f) | (g_mzarch_main.regDBUS_latch & 0xc0));
        break;
#else
    case 0xf0:
    case 0xf1:
        retval = (uint8_t)(0x3f | (g_mzarch_main.regDBUS_latch & 0xc0));
        break;
#endif

#if CFG_HWEXT_HAVE_QDISK
    case 0xf4:
    case 0xf5:
    case 0xf6:
    case 0xf7:
        /* cteme QDISC: 0xf4 - 0xf7 */
        if (g_qdisk.connected)
        {
            retval = qdisk_read_byte(port_lsb & 0x03);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;
#endif

#if CFG_HWEXT_HAVE_RAMDISK
    case 0xf8:
    case 0xf9:
    {
        /* ROM Disk (romdisk.h) má přednost před MZ-1R18: ve stavu Connected
         * na bázi 0F8h porty obslouží sám, ve stavu Unicard je nabídne kartě
         * (uc3: zavaděč SROM), když je karta v tu chvíli registruje. Bez
         * stavu Unicard karta na port nesahá (plán R1). */
        uint8_t rd_data;
        en_ROMDISK_PORT rd = romdisk_port_read(addr, &rd_data);
        if (rd == ROMDISK_PORT_DATA)
        {
            retval = rd_data;
        }
        else if (rd == ROMDISK_PORT_NO_DATA)
        {
            /* přístup převzatý, data nikdo nebudí: duch sběrnice */
            retval = g_mzarch_main.regDBUS_latch;
        }
        /* cteme standardni ramdisk */
        else if (RAMDISK_TEST_STD_CONNECTED)
        {
            retval = ramdisk_std_read_byte(port_lsb);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;
    }
#endif

    case 0xa8:
    case 0xa9:
    {
        /* Jen ROM Disk (romdisk.h): ve stavu Connected na bázi 0A8h sám, ve
         * stavu Unicard karta s vlastním zavaděčem (uc3: SROM na A8h, A9h);
         * jinak volný port. */
        uint8_t rd_data;
        en_ROMDISK_PORT rd = romdisk_port_read(addr, &rd_data);
        if (rd == ROMDISK_PORT_DATA)
        {
            retval = rd_data;
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            if (rd == ROMDISK_PORT_NOT_MINE) TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;
    }

#if HAVE_PIOZ80
    case 0xfc:
    case 0xfd:
    case 0xfe:
    case 0xff:
        /* cteme z PIOZ80: 0xfc - 0xff */
        retval = pioz80_read_byte(port_lsb & 0x03);
        break;
#endif

    default:
        // pri cteni neobsazeneho portu vracime posledni byte, ktery byl na sbernici
        // printf("%s() - Unsupported port: 0x%04x, 0x%02x\n", __func__, addr, port_lsb);
#if CFG_HWEXT_HAVE_GIDE
        /* Karta GIDE má jen porty, které jinému zařízení nepatří; budí offsety 5 až 15. */
        if (GIDE_TEST_PORT(addr) && gide_port_read(addr, &retval))
        {
            TRACELOG_IORQ_MARK_HANDLED();
            break;
        };
#endif
        retval = g_mzarch_main.regDBUS_latch;
        TRACELOG_IORQ_MARK_UNCONNECTED();
        break;
    };

    g_mzarch_main.regDBUS_latch = retval;
    return retval;
}

/**
 * @brief Zápis CPU na I/O port (OUT) v MZ-800.
 *
 * Zapisovaný bajt zůstane na datové sběrnici jako duch: regDBUS_latch =
 * value i u nepřipojeného portu (změřeno na MZ-800 2026-11-26, emu-experiments
 * im2-vector/hwtest/VYSLEDKY1.md: po OUT (0A1h),A je vektor IM 2 bez PIO
 * zapsaný bajt).
 *
 * @param cpu       Instance CPU (nepoužito).
 * @param addr      Adresa portu (A15 až A0, rozhoduje A7 až A0).
 * @param value     Zapisovaný bajt.
 * @param user_data Nepoužito.
 * @post g_mzarch_main.regDBUS_latch == value.
 * @pre Emu vlákno.
 */
void port_write_cb(z80_t *cpu, uint16_t addr, uint8_t value, void *user_data)
{
    (void)cpu;
    (void)user_data;

    uint8_t port_lsb = addr & 0xff;

    g_mzarch_main.regDBUS_latch = value;

    mzarch_main_insideop_iorq();

    if (rrd_owns_port(addr, true)) {
        rrd_write(addr, value);
        TRACELOG_IORQ_MARK_HANDLED();
        return;
    }

    /* trace-suite: pre-set "unconnected" - každá větev v switch která chip
     * skutečně obslouží explicitně zavolá TRACELOG_IORQ_MARK_HANDLED().
     * Default-case + "if (X.connected) {} bez else" zůstávají = 1 = ghost. */
    TRACELOG_IORQ_MARK_UNCONNECTED();

    switch (port_lsb)
    {
    /* Porty 01h a 02h jsou past CMT hacku: patch ROM jimi žádá hlavičku
     * a tělo MZF. Na skutečném stroji tu žádné zařízení není (báze
     * hw/04-io-ports.md je v mapě portů neuvádí), proto past platí jen se
     * zapnutým patchem; jinak je zápis nepřipojený port. */
    case 0x01:
        if (CMTHACK_TEST_IS_INSTALLED)
        {
            cmthack_load_file();
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;

    case 0x02:
        if (CMTHACK_TEST_IS_INSTALLED)
        {
            cmthack_read_mzf_body();
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;

    /* Past zápisových rutin ROM (Direct Save): 03h WHEAD / WDATA, 04h
     * VERFY. Jen s patchem zápisu v ROM, jinak nepřipojený port. */
    case 0x03:
        if (CMTHACK_TEST_SAVE_INSTALLED)
        {
            cmthack_save_block();
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;

    case 0x04:
        if (CMTHACK_TEST_VERIFY_INSTALLED)
        {
            cmthack_verify_block();
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;

    case 0x50:
    case 0x51:
        /* zapisujeme do Unicard */
        if (UNICARD_TEST_IS_CONNECTED)
        {
            unicard_write_byte(addr, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;

    case 0x52:
    case 0x53:
        /* Zrcadla 50h a 51h (unicard_fw.h, mirror_ports). */
        if (unicard_port_is_mapped(port_lsb))
        {
            unicard_write_byte(addr, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;

#if CFG_HWEXT_HAVE_RAMDISK
    case 0x68:
    case 0x69:
    case 0x6a:
    case 0x6b:
    case 0x6c:
    case 0x6d:
    case 0x6e:
    case 0x6f:
        /* zapisujeme na posunuty Pezik: 0x68 - 0x6f */
        if (g_ramdisk.pezik[RAMDISK_PEZIK_68].connected)
        {
            ramdisk_pezik_write_byte(addr, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;
#endif

#if CFG_HWEXT_HAVE_IDE8
    case 0x78:
    case 0x79:
    case 0x7a:
    case 0x7b:
    case 0x7c:
    case 0x7d:
    case 0x7e:
    case 0x7f:
        /* zapisujeme na IDE8: 0x78 - 0x7f */
        if (IDE8_TEST_CONNECTED)
        {
            ide8_write_byte(port_lsb & 0x07, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;
#endif

    case 0xcc:
    case 0xcd:
    case 0xce:
    case 0xcf:
        /* Zápis na 0CCh až 0CFh čeká na vyřízení předchozího zápisu do
         * VRAM; port 0F0h nečeká (měřeno na MZ-800). */
        mzarch_main_insideop_iorq_gdg_write();
        gdg_write_byte(addr, value);
        TRACELOG_IORQ_MARK_HANDLED();
        break;

    case 0xf0:
    case 0xf1:
        /* zapisujeme do GDG: 0xcc - 0xcf, 0xf0, 0xf1; dekodér palety
         * nerozlišuje A0 (netlist, položky palety ověřeny na MZ-800) */
        gdg_write_byte(addr, value);
        TRACELOG_IORQ_MARK_HANDLED();
        break;

    case 0xd0:
    case 0xd1:
    case 0xd2:
    case 0xd3:
        /* zapisujeme do PIO8255: 0xd0 - 0xd3 */
        if (!GDG_MZ800_DMD_TEST_MZ700)
        {
            pio8255_write(port_lsb & 0x03, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        /* MZ-700 mode: PIO mapped jen na E000-E008, IORQ D0-D3 = ghost. */
        break;

    case 0xd4:
    case 0xd5:
    case 0xd6:
    case 0xd7:
        /* zapisujeme do CTC8253: 0xd4 - 0xd7 */
        if (!GDG_MZ800_DMD_TEST_MZ700)
        {
            ctc8253_write_byte(port_lsb & 0x03, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        /* MZ-700 mode: CTC mapped jen na E004-E007, IORQ D4-D7 = ghost. */
        break;

#if CFG_HWEXT_HAVE_FDC
    case 0xd8:
    case 0xd9:
    case 0xda:
    case 0xdb:
    case 0xdc:
    case 0xdd:
    case 0xde:
    case 0xdf:
        /* zapisujeme do WDC: 0xd8 - 0xdf */
        if (g_fdc[FDC0].connected && !(port_lsb == 0xdf && g_fdc[FDC0].wd279x.wd1773))
        {
            // printf("%s() - FDC addr: 0x%02x, value: 0x%02x, regPC: 0x%04x, gdg_screens: %u, gdg_px: %u\n", __func__, addr&0xff, value, g_mzarch_main.cpu->pc, g_gdg.total_elapsed.screens, g_gdg.total_elapsed.ticks);
            fdc_write_byte(&g_fdc[FDC0], port_lsb, &value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;
#endif

#if CFG_HWEXT_HAVE_FDC
    /* FDC1 (sekundární) - porty 0x58 - 0x5f. */
    case 0x58:
    case 0x59:
    case 0x5a:
    case 0x5b:
    case 0x5c:
    case 0x5d:
    case 0x5e:
    case 0x5f:
        if (fdc_is_active(&g_fdc[FDC1]))
        {
            fdc_write_byte(&g_fdc[FDC1], port_lsb, &value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;
#endif

    case 0xe0:
    case 0xe1:
    case 0xe2:
    case 0xe3:
    case 0xe4:
    case 0xe5:
    case 0xe6:
        /* zapisujeme na memory mapper: 0xe0 - 0xe6 */
        memory_map_pwrite(port_lsb, value);
        TRACELOG_IORQ_MARK_HANDLED();
        break;

    case 0xe7:
        /* zapisujeme na memext mapper: 0xe7 */
        if (MEMEXT_TEST_CONNECTED)
        {
            memext_map_pwrite(((addr >> 12) & 0x0f), value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;

#if CFG_HWEXT_HAVE_RAMDISK
    case 0xe8:
    case 0xec:
    case 0xed:
    case 0xee:
    case 0xef:
        /* zapisujeme na Pezik: 0xe8, 0xec - 0xef */
        if (g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected)
        {
            ramdisk_pezik_write_byte(addr, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;
#endif

    case 0xf2:
        psg_write_byte(PSG_CH_RIGHT | PSG_CH_LEFT, value);   /* MZ-800: mono, channel se ignoruje; nebo oba kanály, pokud je povoleno stereo */
        TRACELOG_IORQ_MARK_HANDLED();
        break;

    case 0xf3:
        /* Levý PSG — pouze pokud je povoleno stereo (HW compatibility experiment) */
        if (g_psg_module.stereo)
        {
            psg_write_byte(PSG_CH_LEFT, value);
            TRACELOG_IORQ_MARK_HANDLED();
        }
        break;

    case 0xf9:
        /* Pravý PSG — pouze pokud je povoleno stereo (HW compatibility experiment) */
        if (g_psg_module.stereo)
        {
            psg_write_byte(PSG_CH_RIGHT, value);
            TRACELOG_IORQ_MARK_HANDLED();
        }
        break;

#if CFG_HWEXT_HAVE_QDISK
    case 0xf4:
    case 0xf5:
    case 0xf6:
    case 0xf7:
        /* zapisujeme do QDISC: 0xf4 - 0xf7 */
        if (g_qdisk.connected)
        {
            qdisk_write_byte(port_lsb & 0x03, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;
#endif

#if CFG_HWEXT_HAVE_RAMDISK
    case 0xfa:
        /* ROM Disk na bázi 0F8h zápis převezme (u ROM bez účinku), ve stavu
         * Unicard ho nabídne kartě (uc3: zápis do SROM); pak ho RAM disk
         * nevidí. */
        if (romdisk_port_write(addr, value) != ROMDISK_PORT_NOT_MINE)
        {
            TRACELOG_IORQ_MARK_HANDLED();
        }
        /* zapisujeme na std ramdisk: 0xfa */
        else if (RAMDISK_TEST_STD_CONNECTED)
        {
            ramdisk_std_write_byte(addr, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;
#endif

    case 0xaa:
        /* ROM Disk na bázi 0A8h: zápis (u ROM bez účinku) */
        if (romdisk_port_write(addr, value) != ROMDISK_PORT_NOT_MINE)
        {
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;

#if HAVE_PIOZ80
    case 0xfc:
    case 0xfd:
    case 0xfe:
    case 0xff:
        /* zapisujeme do PIOZ80: 0xfc - 0xff */
        pioz80_write_byte(port_lsb & 0x03, value);
        TRACELOG_IORQ_MARK_HANDLED();
        break;
#endif

#if CFG_HWEXT_HAVE_RAMDISK
    case 0xe9:
    case 0xea:
    case 0xeb:
        /* Karta zápis jen odposlouchává (unicard_fw.h, port_write; uc3:
         * zápis na RAM disk ukončí stav SROM), zařízení stroje ho dostanou. */
        (void) unicard_port_write_ex(addr, value);
        if (g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected)
        {
            /* zapisujeme na Pezik: 0xe9 - 0xeb */
            ramdisk_pezik_write_byte(addr, value);
            TRACELOG_IORQ_MARK_HANDLED();
        }
        else if (RAMDISK_TEST_STD_CONNECTED)
        {
            /* zapisujeme na Pezik: 0xe9 - 0xeb */
            ramdisk_std_write_byte(addr, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;
#endif

    default:
        // printf("%s() - Unsupported port: 0x%04x, 0x%02x\n", __func__, addr, port_lsb);
#if CFG_HWEXT_HAVE_GIDE
        if (GIDE_TEST_PORT(addr) && gide_port_write(addr, value))
        {
            TRACELOG_IORQ_MARK_HANDLED();
            break;
        };
#endif
        /* Default = ghost (žádný chip neobsloužil) - flag zůstává 1. */
        break;
    }
}


#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/debugger.h"
#include "debugger/mhmap.h"
#include "debugger/bptmap.h"
#include "debugger/breakpoints.h"
#include "debugger/io_activity.h"
#include "debugger/io_history.h"
#include "debugger/trace/eventlog.h"
/* iorqlog.h je už includován výše bezpodmínečně kvůli TRACELOG_IORQ_MARK_UNCONNECTED. */

/**
 * Variant port_read_cb s CDL recording.
 *
 * Aktivuje se přes z80_set_pread() při zapnutí debuggeru. Hot path bez
 * debuggeru zůstává nedotčen (běží port_read_cb).
 *
 * @param cpu
 * @param addr  Plná 16-bit port adresa (low byte = port, high byte = obsah B
 *              registru pro IN r,(C) / akumulátor pro IN A,(n)).
 * @param user_data
 * @return Hodnota přečtená z portu.
 */
uint8_t port_read_with_logging_cb(z80_t *cpu, uint16_t addr, void *user_data)
{
    /*
     * Memory Heatmap recording do iorq-8bit mapy. GDG sub-funkce přes high
     * byte (16-bit IORQ) zatím neloguje - layout iorq-gdg.mh se upřesní později.
     */
    if (TEST_DEBUGGER_MHMAP_ACTIVE) {
        mhmap_inc(MHMAP_REGION_IORQ_8BIT, addr & 0xff, MHMAP_ACCESS_R);
    };

    /* Flag pro detekci ghost-bus reads. port_read_cb nastaví na 1 pokud
     * cílový port není v aktuální HW konfiguraci osazený / mapovaný. */
    g_tracelog_iorq_unconnected = 0;
    /* Indikace CPU debug cesty pro filtraci v MREQ/IORQ hooks (sdílí s mhmap). */
    g_dbg_in_cpu_path = 1;
    uint32_t wait_before = g_mzarch_main.instruction_wait_tstates;
    uint8_t value = port_read_cb(cpu, addr, user_data);
    g_dbg_in_cpu_path = 0;

    /* trace-suite iorqlog: zaznamenat I/O event PO čtení (známe value
     * i ghost-bus flag). source_addr = aktuální BC registr (= IN A,(C)
     * source). Event type se rozhodne podle g_tracelog_iorq_unconnected. */
    if (TEST_TRACE_IORQLOG_ACTIVE) {
        uint16_t bc = z80_get_reg(cpu, Z80_REG_BC);
        en_IORQLOG_EVENT_TYPE etype = g_tracelog_iorq_unconnected
            ? IORQLOG_EVENT_IORQ_UNCONNECTED
            : IORQLOG_EVENT_IORQ;
        iorqlog_record(etype, IORQLOG_DIR_IN, bc, addr, value,
                       iorqlog_pulse_pxclk(g_mzarch_main.instruction_wait_tstates - wait_before));
    }

    /* I/O Ports panel activity tracking + history - gated default OFF
     * (zero overhead). Flag aktivovan jen pri otevrenem panelu. */
    if ( g_io_window_tracking_active ) {
        uint32_t frame_n = (uint32_t) g_gdg.total_elapsed.screens;
        io_activity_record_hit ( addr, value,
                                  true /* is_in */, frame_n );
        /* Bus Map: ghost čtení (nikdo port nedekódoval nebo nebudil).
         * Kolize budičů jsou jen s devbus (MZ-700), tady být nemohou. */
        if ( g_tracelog_iorq_unconnected ) io_activity_record_ghost ( addr );
        io_history_record ( true /* is_in */, addr, value,
                            g_mzarch_main.instruction_addr,
                            frame_n,
                            (uint16_t) g_gdg.beam_row,
                            (uint16_t) gdg_get_beam_col ( ),
                            g_mzarch_main.cpu->total_cycles );
    }

    /* event-viewer Vlna 1: paralelní fan-out IORQ_IN do eventlog ringu.
     * Nezávislé na io_window_tracking - umožní UI Event Viewer fungovat
     * i s vypnutým I/O Ports panelem. Subtype rozlišuje NORMAL vs
     * UNCONNECTED ghost (g_tracelog_iorq_unconnected byl nastaven /
     * resetnut PŘED voláním port_read_cb a má aktuální hodnotu PO
     * návratu z callbacku). */
    if ( TEST_TRACE_EVENTLOG_ACTIVE
         && ( g_eventlog_active_mask & ( 1ULL << EVENTLOG_CAT_IORQ_IN ) ) ) {
        uint8_t sub = g_tracelog_iorq_unconnected
                          ? EVENTLOG_IORQ_SUB_UNCONNECTED
                          : EVENTLOG_IORQ_SUB_NORMAL;
        uint32_t pl = (uint32_t) addr | ( (uint32_t) value << 16 );
        eventlog_record ( EVENTLOG_CAT_IORQ_IN, sub,
                          g_mzarch_main.instruction_addr, pl );
    }

    /* D.2 IORQ_R BP hook - matchuje na low byte (= 8-bit IO addr). */
    if ( g_bptmap.per_type_active[ BPTMAP_IDX_IORQ_R ] ) {
        breakpoints_enforce_iorq_r ( addr, value );
    }

    return value;
}


/**
 * Variant port_write_cb s Memory Heatmap recording.
 *
 * @param cpu
 * @param addr  Plná 16-bit port adresa.
 * @param value Zapisovaná hodnota.
 * @param user_data
 */
void port_write_with_logging_cb(z80_t *cpu, uint16_t addr, uint8_t value, void *user_data)
{
    if (TEST_DEBUGGER_MHMAP_ACTIVE) {
        mhmap_inc(MHMAP_REGION_IORQ_8BIT, addr & 0xff, MHMAP_ACCESS_W);
    };

    /* Flag pro detekci ghost-bus writes - port_write_cb pre-set 1 v entry
     * a každá handled větev nuluje. Inverzní polarita oproti read side
     * (write nemá natural marker jako regDBUS_latch read). */
    g_tracelog_iorq_unconnected = 0;
    g_dbg_in_cpu_path = 1;
    uint32_t wait_before = g_mzarch_main.instruction_wait_tstates;
    port_write_cb(cpu, addr, value, user_data);
    g_dbg_in_cpu_path = 0;

    /* trace-suite iorqlog: zaznamenat OUT event PO write (známe ghost flag). */
    if (TEST_TRACE_IORQLOG_ACTIVE) {
        uint16_t bc = z80_get_reg(cpu, Z80_REG_BC);
        en_IORQLOG_EVENT_TYPE etype = g_tracelog_iorq_unconnected
            ? IORQLOG_EVENT_IORQ_UNCONNECTED
            : IORQLOG_EVENT_IORQ;
        iorqlog_record(etype, IORQLOG_DIR_OUT, bc, addr, value,
                       iorqlog_pulse_pxclk(g_mzarch_main.instruction_wait_tstates - wait_before));
    }

    /* I/O Ports panel activity tracking + history - gated default OFF. */
    if ( g_io_window_tracking_active ) {
        uint32_t frame_n = (uint32_t) g_gdg.total_elapsed.screens;
        io_activity_record_hit ( addr, value,
                                  false /* is_in */, frame_n );
        /* Bus Map: ghost zápis (nikdo port nedekóduje). */
        if ( g_tracelog_iorq_unconnected ) io_activity_record_ghost ( addr );
        io_history_record ( false /* is_in */, addr, value,
                            g_mzarch_main.instruction_addr,
                            frame_n,
                            (uint16_t) g_gdg.beam_row,
                            (uint16_t) gdg_get_beam_col ( ),
                            g_mzarch_main.cpu->total_cycles );
    }

    /* event-viewer Vlna 1: paralelní fan-out IORQ_OUT do eventlog ringu.
     * Subtype rozlišuje NORMAL vs UNCONNECTED - port_write_cb pre-set
     * g_tracelog_iorq_unconnected=1 a každá handled větev jej nuluje
     * (= inverzní polarita oproti read side, viz komentář u flagu). */
    if ( TEST_TRACE_EVENTLOG_ACTIVE
         && ( g_eventlog_active_mask & ( 1ULL << EVENTLOG_CAT_IORQ_OUT ) ) ) {
        uint8_t sub = g_tracelog_iorq_unconnected
                          ? EVENTLOG_IORQ_SUB_UNCONNECTED
                          : EVENTLOG_IORQ_SUB_NORMAL;
        uint32_t pl = (uint32_t) addr | ( (uint32_t) value << 16 );
        eventlog_record ( EVENTLOG_CAT_IORQ_OUT, sub,
                          g_mzarch_main.instruction_addr, pl );
    }

    /* D.2 IORQ_W BP hook. */
    if ( g_bptmap.per_type_active[ BPTMAP_IDX_IORQ_W ] ) {
        breakpoints_enforce_iorq_w ( addr, value );
    }

#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
    /* Mutant mcp-server V1.A.5: io_write event emit guarded subscriberem.
     * Bez subscribera (= žádný MCP klient na topicu "io_write") hot path
     * jen načte 1 atomic + branch. Subscriber existuje => sestavíme
     * JsonObject s portem, hodnotou a T-state counterem a emitujeme. */
    if ( event_bus_has_subscriber ( "io_write" ) ) {
        JsonObject *payload = json_object_new ( );
        json_object_set_int_member ( payload, "port",   (gint64) addr );
        json_object_set_int_member ( payload, "value",  (gint64) value );
        json_object_set_int_member ( payload, "cycles",
            (gint64) g_mzarch_main.cpu->total_cycles );
        event_bus_emit ( "io_write", payload );
    }
#endif
}


#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

bool mz800_bus_owner_present(unsigned kind)
{
    switch ((en_MZ800_BUS_PRESENT) kind) {
    case MZ800_BUS_PRESENT_ALWAYS:      return true;
    case MZ800_BUS_PRESENT_CMTHACK:     return CMTHACK_TEST_IS_INSTALLED != 0;
    case MZ800_BUS_PRESENT_UNICARD:     return UNICARD_TEST_IS_CONNECTED;
    case MZ800_BUS_PRESENT_UNICARD_MIRROR: return unicard_port_is_mapped(0x52) != 0;
    case MZ800_BUS_PRESENT_UNICARD_LOADER: return (g_romdisk.state == ROMDISK_STATE_UNICARD) && (unicard_has_extra_ports() != 0);
    case MZ800_BUS_PRESENT_ROMDISK_F8:  return (g_romdisk.state == ROMDISK_STATE_CONNECTED) && (g_romdisk.base == ROMDISK_BASE_F8);
    case MZ800_BUS_PRESENT_ROMDISK_A8:  return (g_romdisk.state == ROMDISK_STATE_CONNECTED) && (g_romdisk.base == ROMDISK_BASE_A8);
#if CFG_HWEXT_HAVE_RAMDISK
    case MZ800_BUS_PRESENT_PEZIK68:     return g_ramdisk.pezik[RAMDISK_PEZIK_68].connected != 0;
    case MZ800_BUS_PRESENT_PEZIK_E8:    return g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected != 0;
    case MZ800_BUS_PRESENT_RAMDISK_STD: return RAMDISK_TEST_STD_CONNECTED != 0;
#endif
#if CFG_HWEXT_HAVE_IDE8
    case MZ800_BUS_PRESENT_IDE8:        return IDE8_TEST_CONNECTED;
#endif
#if CFG_HWEXT_HAVE_FDC
    case MZ800_BUS_PRESENT_FDC0:        return g_fdc[FDC0].connected != 0;
    case MZ800_BUS_PRESENT_FDC1:        return fdc_is_active(&g_fdc[FDC1]) != 0;
#endif
    case MZ800_BUS_PRESENT_MEMEXT:      return MEMEXT_TEST_CONNECTED;
#if CFG_HWEXT_HAVE_QDISK
    case MZ800_BUS_PRESENT_QDISK:       return g_qdisk.connected != 0;
#endif
    case MZ800_BUS_PRESENT_MODE800:     return GDG_MZ800_DMD_TEST_MZ700 ? false : true;
    case MZ800_BUS_PRESENT_MODE700:     return GDG_MZ800_DMD_TEST_MZ700 ? true : false;
    case MZ800_BUS_PRESENT_PSG_STEREO:  return g_psg_module.stereo;
    default:                            return false;
    }
}


#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
/**
 * @brief Side-effect-free probe variant pro IORQ read.
 *
 * V1.6+ TODO 4.2 5b / V1.7+ CHECKLIST 3.4: implementace přes mirror
 * gettery z `g_io_ports[]` (= `io_catalog_probe_byte` dispatch). Pro
 * každý port se zkusí najít entry s registrovaným `read_value` mirror
 * callbackem (= side-effect free čtení internal chip state). Pokud
 * není nalezen (port write-only bez mirror, např. 0xDB FDC data, nebo
 * unconnected), fallback `regDBUS_latch` jako "bus ghost".
 *
 * Po dokončení 2.2 mirrors mají všechny core chipy (PPI 8255, CTC 8253,
 * GDG status, FDC 0xD8-DA + 0xDC-DF, banking 0xE0-E6, Z80 PIO 0xFC/FD,
 * JOY 0xF0/F1) registrované mirror callbacky v io_catalog. Probe path
 * tedy vrací konzistentní hodnoty s Overview I/O Ports panelem (=
 * `port[N]` v BP DSL ukáže to samé co Overview zobrazí na řádku
 * portu N).
 *
 * Port připojené karty GIDE (od offsetu 5) se čte přes gide_port_peek() před
 * katalogem; ten ho nezná.
 *
 * Pozn: tato funkce **NEvolá** `mzarch_main_insideop_iorq()` ani
 * trace-suite hooky - probe nesmi mutovat zadny global state vcetne
 * IORQ event counter. Mirror callbacky v io_catalog jsou designem
 * side-effect-free (per `read_value` doc v io_catalog.h).
 */
uint8_t port_read_no_se_cb(uint16_t addr)
{
    uint8_t v;
    st_WD279X *chip = &g_fdc[FDC0].wd279x;
    const unsigned port = addr & 0xffu;
    if (g_fdc[FDC0].connected && chip->wd1773 && port >= 0xd8 && port <= 0xdf) {
        switch (port) {
        case 0xd8: return sfd800_data_bus(wd279x_mirror_status_get(chip));
        case 0xd9: return sfd800_data_bus(chip->regTRACK);
        case 0xda: return sfd800_data_bus(chip->regSECTOR);
        case 0xdb: return sfd800_data_bus(chip->regDATA);
        default: return g_mzarch_main.regDBUS_latch;
        }
    }
    if (rrd_owns_port(addr, false)) {
        if (rrd_port_read(&g_rrd, addr, true, &v)) return v;
        return g_mzarch_main.regDBUS_latch;
    }
#if CFG_HWEXT_HAVE_GIDE
    /* Porty připojené karty GIDE: katalog je nezná, karta je spočítá z kopie stavu. */
    uint8_t driven;
    if (gide_port_peek(addr, &v, &driven))
        return v;
#endif
    if (io_catalog_probe_byte((uint8_t)(addr & 0xFFu), &v))
        return v;
    return g_mzarch_main.regDBUS_latch;
}
#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
