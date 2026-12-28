#include "main.h"
#include <stdio.h>
#include <stdint.h>

#include "mzarch/mzarch_config.h"
#include "libs/cpu-z80/z80.h"
#include "mzarch/mz1500/gdg/mz1500_gdg.h"
#include "hw-generic/memory/memory.h"
#include "hw-generic/memory/memext.h"
#include "hw-generic/cmt/cmthack.h"
#include "hw-generic/psg/psg.h"
#include "mzarch/mz1500/mz1500_bus_owners.h"

#if HAVE_PIOZ80
#include "hw-generic/pioz80/pioz80.h"
#endif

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
#endif /* CFG_HWEXT_HAVE_RAMDISK */

#include "hw-generic/unicard/unicard.h"

#if CFG_HWEXT_HAVE_QDISK
#include "hw-generic/qdisk/qdisk.h"
#endif /* CFG_HWEXT_HAVE_QDISK */

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/trace/iorqlog.h"
#include "debugger/io_catalog.h"
#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
#include <json-glib/json-glib.h>
#include "mcp/event_bus.h"
#endif
#else
/* No-op definice pro release/non-debug build. */
#define TRACELOG_IORQ_MARK_UNCONNECTED()  do { } while (0)
#define TRACELOG_IORQ_MARK_HANDLED()      do { } while (0)
#endif

uint8_t port_read_cb(z80_t *cpu, uint16_t addr, void *user_data)
{
    (void)cpu;
    (void)user_data;

    uint8_t retval;
    uint8_t port_lsb = addr & 0xff;

    mzarch_main_insideop_iorq();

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

    case 0x74:
    case 0x75:
    case 0x76:
    case 0x77:
        /* Quick Disk karty Unicard 0.26 pro MZ-1500 (emu_QD.c SW_EMU_QD) vedle
         * vestavěné mechaniky na 0F4h: druhá mechanika, porty jen s obrazem. */
        if (UNICARD_TEST_IS_CONNECTED && qdisk_aux_is_ready())
        {
            retval = qdisk_aux_read_byte(port_lsb & 0x03);
        }
        else
        {
            retval = g_mzarch_main.regDBUS_latch;
            TRACELOG_IORQ_MARK_UNCONNECTED();
        };
        break;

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

    /* MZ-1500: porty 0xCE (DMD status), 0xD0-0xD3 (PIO8255), 0xD4-0xD6 (CTC8253)
     * jsou pristupne pouze pres MEMOP (0xE000-0xE008), ne pres IORQ */

#if CFG_HWEXT_HAVE_FDC
    case 0xd8:
    case 0xd9:
    case 0xda:
    case 0xdb:
        /* cteme do WDC: 0xd8 - 0xdf */
        if (g_fdc[FDC0].connected)
        {
            fdc_read_byte(&g_fdc[FDC0], port_lsb, &retval);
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
        if (g_fdc[FDC1].connected)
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

    /* MZ-1500: porty 0xE0-0xE1 (memory mapper PREAD) neexistuji */

#if CFG_HWEXT_HAVE_RAMDISK
    case 0xea:
        /* cteme std ramdisk: 0xea */
        if (RAMDISK_TEST_STD_CONNECTED)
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

    /* MZ-1500: porty 0xF0-0xF1 (joystick) nejsou na MZ-1500 dostupne */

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
        /* cteme standardni ramdisk */
        if (RAMDISK_TEST_STD_CONNECTED)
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

#if HAVE_PIOZ80
    case 0xfc:
    case 0xfd:
    case 0xfe:
    case 0xff:
        /* cteme z PIOZ80: 0xfc - 0xff */
        retval = pioz80_read_byte(port_lsb & 0x03);
        break;
#endif

    case 0xe8:
        /* Konektor hlasové karty MZ-1M08 (T-15): základní deska budí jen D4 = ACK přes invertor.
         * Vstup má odpor R22 na +5 V, bez karty se tedy čte 0; ostatní bity nebudí nikdo.
         * Zdroj: schéma MZ-1500, tištěná str. 222; na stroji neměřeno. Karta se neemuluje. */
        retval = g_mzarch_main.regDBUS_latch & (uint8_t)~0x10u;
        TRACELOG_IORQ_MARK_HANDLED();
        break;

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

    return retval;
}

void port_write_cb(z80_t *cpu, uint16_t addr, uint8_t value, void *user_data)
{
    (void)cpu;
    (void)user_data;

    uint8_t port_lsb = addr & 0xff;

    mzarch_main_insideop_iorq();

    /* Karta Unicard s firmwarem, který zápis odposlouchává, ho prodlouží
     * (uc3 0.26: st_UNICARD_FW_DESC.snoop_wait); bez karty nic. */
    unicard_snoop_write_wait(addr);

    /* trace-suite: pre-set "unconnected" - viz mz800_iorq.c port_write_cb. */
    TRACELOG_IORQ_MARK_UNCONNECTED();

    switch (port_lsb)
    {
    /* Past CMT hacku jen se zapnutým patchem - viz mz800_iorq.c. */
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

    case 0xa9:
        /* Unicard 0.26 pro MZ-1500: banka RAM disku karty (0E9h je PSG). */
        if (unicard_port_write_ex(addr, value) != UNICARD_FW_PORT_NOT_MINE)
        {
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

    case 0x74:
    case 0x75:
    case 0x76:
    case 0x77:
        /* Quick Disk karty Unicard 0.26 pro MZ-1500 (druhá mechanika). */
        if (UNICARD_TEST_IS_CONNECTED && qdisk_aux_is_ready())
        {
            qdisk_aux_write_byte(port_lsb & 0x03, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;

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

    /* MZ-1500: porty 0xCC-0xCF (VRAM radič, HW scroll, border) neexistuji */
    /* MZ-1500: porty 0xD0-0xD3 (PIO8255), 0xD4-0xD7 (CTC8253) jsou pres MEMOP, ne IORQ */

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
        if (g_fdc[FDC0].connected)
        {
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
        if (g_fdc[FDC1].connected)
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

    /* MZ-1500: Pezik ramdisk (0xE8, 0xEC-0xEF) neni dostupny — port 0xE9 koliduje s PSG */

    case 0xe8:
        /* registr hlasové karty (LS175, bity 7 až 4 na konektor T-15): karta se neemuluje, zápis nic nemění */
        TRACELOG_IORQ_MARK_HANDLED();
        break;

    case 0xe9:
        /* MZ-1500: port 0xE9 zapisuje do obou PSG (mono fallback) */
        psg_write_byte(PSG_CH_RIGHT | PSG_CH_LEFT, value);
        TRACELOG_IORQ_MARK_HANDLED();
        break;
    case 0xf2:
        /* PSG0 — levy kanal */
        psg_write_byte(PSG_CH_LEFT, value);
        TRACELOG_IORQ_MARK_HANDLED();
        break;

    case 0xf0:
    case 0xf1:
        /* MZ-1500: 0xF0 = DMD registr, 0xF1 = barevna paleta */
        gdg_write_byte(addr, value);
        TRACELOG_IORQ_MARK_HANDLED();
        break;

    case 0xf3:
        /* PSG1 — pravy kanal */
        psg_write_byte(PSG_CH_RIGHT, value);
        TRACELOG_IORQ_MARK_HANDLED();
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
        /* zapisujeme na std ramdisk: 0xfa */
        if (RAMDISK_TEST_STD_CONNECTED)
        {
            ramdisk_std_write_byte(addr, value);
            TRACELOG_IORQ_MARK_HANDLED();
        };
        break;
#endif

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
    case 0xea:
    case 0xeb:
        /* zapisujeme na std ramdisk: 0xea - 0xeb */
        if (RAMDISK_TEST_STD_CONNECTED)
        {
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
        /* Default = ghost. */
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
/* iorqlog.h includován výše bezpodmínečně. */

/**
 * Variant port_read_cb s CDL recording + iorqlog.
 * Aktivuje se přes z80_set_pread() při zapnutí debuggeru.
 */
uint8_t port_read_with_logging_cb(z80_t *cpu, uint16_t addr, void *user_data)
{
    if (TEST_DEBUGGER_MHMAP_ACTIVE) {
        mhmap_inc(MHMAP_REGION_IORQ_8BIT, addr & 0xff, MHMAP_ACCESS_R);
    };
    g_tracelog_iorq_unconnected = 0;
    g_dbg_in_cpu_path = 1;
    uint32_t wait_before = g_mzarch_main.instruction_wait_tstates;
    uint8_t value = port_read_cb(cpu, addr, user_data);
    g_dbg_in_cpu_path = 0;
    if (TEST_TRACE_IORQLOG_ACTIVE) {
        uint16_t bc = z80_get_reg(cpu, Z80_REG_BC);
        en_IORQLOG_EVENT_TYPE etype = g_tracelog_iorq_unconnected
            ? IORQLOG_EVENT_IORQ_UNCONNECTED
            : IORQLOG_EVENT_IORQ;
        iorqlog_record(etype, IORQLOG_DIR_IN, bc, addr, value,
                       iorqlog_pulse_pxclk(g_mzarch_main.instruction_wait_tstates - wait_before));
    }
    /* I/O Ports panel activity tracking + history - gated default OFF. */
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
                            (uint16_t) VIDEO_GET_SCREEN_COL (
                                g_gdg.total_elapsed.ticks ),
                            g_mzarch_main.cpu->total_cycles );
    }
    /* event-viewer Vlna 1: paralelní fan-out IORQ_IN do eventlog ringu.
     * Subtype rozlišuje NORMAL vs UNCONNECTED ghost (viz mz800_iorq.c
     * pro detailní popis g_tracelog_iorq_unconnected pre/post stavu). */
    if ( TEST_TRACE_EVENTLOG_ACTIVE
         && ( g_eventlog_active_mask & ( 1ULL << EVENTLOG_CAT_IORQ_IN ) ) ) {
        uint8_t sub = g_tracelog_iorq_unconnected
                          ? EVENTLOG_IORQ_SUB_UNCONNECTED
                          : EVENTLOG_IORQ_SUB_NORMAL;
        uint32_t pl = (uint32_t) addr | ( (uint32_t) value << 16 );
        eventlog_record ( EVENTLOG_CAT_IORQ_IN, sub,
                          g_mzarch_main.instruction_addr, pl );
    }
    /* D.2 IORQ_R BP hook - viz mz800_iorq.c. */
    if ( g_bptmap.per_type_active[ BPTMAP_IDX_IORQ_R ] ) {
        breakpoints_enforce_iorq_r ( addr, value );
    }
    return value;
}


/**
 * Variant port_write_cb s Memory Heatmap recording + iorqlog.
 */
void port_write_with_logging_cb(z80_t *cpu, uint16_t addr, uint8_t value, void *user_data)
{
    if (TEST_DEBUGGER_MHMAP_ACTIVE) {
        mhmap_inc(MHMAP_REGION_IORQ_8BIT, addr & 0xff, MHMAP_ACCESS_W);
    };
    g_tracelog_iorq_unconnected = 0;
    g_dbg_in_cpu_path = 1;
    uint32_t wait_before = g_mzarch_main.instruction_wait_tstates;
    port_write_cb(cpu, addr, value, user_data);
    g_dbg_in_cpu_path = 0;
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
                            (uint16_t) VIDEO_GET_SCREEN_COL (
                                g_gdg.total_elapsed.ticks ),
                            g_mzarch_main.cpu->total_cycles );
    }
    /* event-viewer Vlna 1: paralelní fan-out IORQ_OUT do eventlog ringu.
     * Subtype rozlišuje NORMAL vs UNCONNECTED (viz mz800_iorq.c). */
    if ( TEST_TRACE_EVENTLOG_ACTIVE
         && ( g_eventlog_active_mask & ( 1ULL << EVENTLOG_CAT_IORQ_OUT ) ) ) {
        uint8_t sub = g_tracelog_iorq_unconnected
                          ? EVENTLOG_IORQ_SUB_UNCONNECTED
                          : EVENTLOG_IORQ_SUB_NORMAL;
        uint32_t pl = (uint32_t) addr | ( (uint32_t) value << 16 );
        eventlog_record ( EVENTLOG_CAT_IORQ_OUT, sub,
                          g_mzarch_main.instruction_addr, pl );
    }
    /* D.2 IORQ_W BP hook - viz mz800_iorq.c. */
    if ( g_bptmap.per_type_active[ BPTMAP_IDX_IORQ_W ] ) {
        breakpoints_enforce_iorq_w ( addr, value );
    }

#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
    /* Mutant mcp-server V1.A.5: io_write event emit guarded subscriberem
     * (viz mz800_iorq.c port_write_with_logging_cb). */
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


bool mz1500_bus_owner_present(unsigned kind)
{
    switch ((en_MZ1500_BUS_PRESENT) kind) {
    case MZ1500_BUS_PRESENT_ALWAYS:      return true;
    case MZ1500_BUS_PRESENT_CMTHACK:     return CMTHACK_TEST_IS_INSTALLED != 0;
    case MZ1500_BUS_PRESENT_UNICARD:     return UNICARD_TEST_IS_CONNECTED;
    case MZ1500_BUS_PRESENT_UNICARD_MIRROR: return unicard_port_is_mapped(0x52) != 0;
    case MZ1500_BUS_PRESENT_UNICARD_RDBANK: return UNICARD_TEST_IS_CONNECTED && unicard_has_port_write();
    case MZ1500_BUS_PRESENT_UNICARD_QD:  return UNICARD_TEST_IS_CONNECTED && qdisk_aux_is_ready();
#if CFG_HWEXT_HAVE_RAMDISK
    case MZ1500_BUS_PRESENT_PEZIK68:     return g_ramdisk.pezik[RAMDISK_PEZIK_68].connected != 0;
    case MZ1500_BUS_PRESENT_RAMDISK_STD: return RAMDISK_TEST_STD_CONNECTED != 0;
#endif
#if CFG_HWEXT_HAVE_IDE8
    case MZ1500_BUS_PRESENT_IDE8:        return IDE8_TEST_CONNECTED;
#endif
#if CFG_HWEXT_HAVE_FDC
    case MZ1500_BUS_PRESENT_FDC0:        return g_fdc[FDC0].connected != 0;
    case MZ1500_BUS_PRESENT_FDC1:        return g_fdc[FDC1].connected != 0;
#endif
    case MZ1500_BUS_PRESENT_MEMEXT:      return MEMEXT_TEST_CONNECTED;
#if CFG_HWEXT_HAVE_QDISK
    case MZ1500_BUS_PRESENT_QDISK:       return g_qdisk.connected != 0;
#endif
    default:                             return false;
    }
}


/**
 * @brief Side-effect-free probe variant pro IORQ read (MZ-1500).
 *
 * V1.7+ CHECKLIST 3.4: implementace přes mirror gettery z `g_io_ports[]`
 * (= `io_catalog_probe_byte` dispatch). Katalog obsahuje položky
 * všech platforem; io_catalog_probe_byte() bere jen položky s bitem
 * MZ_AVAIL_1500 (nebo bez masky), ostatní přeskočí (dřív je
 * nepřeskakoval, nález N-D6-9). Mirror callbacky (PPI Port B + CW,
 * CTC counter + CW,
 * WD279x R/W latches, banking 0xE0-E6 s MZ-1500 SPEC pole, Z80 PIO
 * 0xFC/FD) vrací konzistentní hodnoty s Overview I/O Ports panelem.
 * MZ-1500 nemá joystick na 0xF0/F1 - tyto entries mají jen MZ_AVAIL_800
 * (MZ_AVAIL_800 only), helper je nenajde a vrátí false → latch fallback.
 *
 * Port připojené karty GIDE (od offsetu 5) se čte přes gide_port_peek() před
 * katalogem; ten ho nezná.
 *
 * Pozn: tato funkce **NEvolá** `mzarch_main_insideop_iorq()` ani
 * trace-suite hooky - probe nesmi mutovat zadny global state.
 */
uint8_t port_read_no_se_cb(uint16_t addr)
{
    uint8_t v;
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
