#include "main.h"
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>

#include "emulator.h"
#include "replay.h"
#include "customspeed.h"

#include "mzarch/mzarch.h"
#include "mzarch/mzarch_platform_functions.h"
#include "libs/cpu-z80/z80.h"
#include "mz800_iorq.h"
#include "mzarch/interrupt.h"
#include "mzarch/mz800/gdg/mz800_gdg.h"
#include "hw-generic/memory/memory.h"
#include "mzarch/mz800/memory/mz800_memory.h"
#include "hw-generic/ctc8253/ctc8253.h"
#include "hw-generic/pio8255/pio8255.h"
#include "hw-generic/cmt/cmt.h"
#include "hw-generic/pioz80/pioz80.h"
#include "hw-generic/printer/printer.h"
#include "hw-generic/mz1p16/mz1p16_emu.h"
#include "hw-generic/psg/psg.h"
#include "audio.h"
#include "cfgmain.h"
#include "libs/sdlapp/sdlapp_options.h"

#if HAVE_JOY
#include "hw-generic/joy/joy.h"
#endif /* HAVE_JOY */

/*******************************************************************************
 *
 *
 *                  Volitelny hardware
 *                  ==================
 *
 *
 *******************************************************************************/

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

#if CFG_HWEXT_HAVE_ROMDISK
#include "hw-generic/romdisk/romdisk.h"
#endif

#if CFG_HWEXT_HAVE_QDISK
#include "hw-generic/qdisk/qdisk.h"
#endif /* CFG_HWEXT_HAVE_QDISK */

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/debugger.h"
#include "debugger/trace/cputrack.h"
#include "debugger/trace/iorqlog.h"
#include "debugger/trace/intlog.h"
#include "debugger/trace/ramlog_hook.h"
#include "debugger/coverage/coverage_hook.h"
#include "debugger/trace/hwlog.h"
#include "debugger/trace/marklog.h"
#include "debugger/bptmap.h"
#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

// #ifndef USE_SDL_VIDEO
// #define iface_events_pool()
// #define iface_video_update_status_line()
// #endif

// // TODO: tohle volame v mz800_main_do_emulator_paused()
// #define iface_sdl_update_window_in_beam_interval(a, b)

// nekresli okno
// #define framebuffer_screen_done()
// #define iface_sdl_pool_all_events()
// #define iface_sdl_update_window_in_beam_interval(a, b)
// nedelej framebuffer
// #define framebuffer_update_MZ700_current_screen_row()
// #define framebuffer_MZ800_current_screen_row_fill(a)
// #define framebuffer_border_current_row_fill()

void mzarch_platform_fn_exit(void)
{
    rrd_exit();
    cmt_exit();

#if CFG_HWEXT_HAVE_FDC
    fdc_exit();
#endif

#if CFG_HWEXT_HAVE_QDISK
    qdisk_exit();
#endif

#if CFG_HWEXT_HAVE_RAMDISK
    ramdisc_exit();
#endif

    unicard_exit();

#if CFG_HWEXT_HAVE_ROMDISK
    romdisk_exit();
#endif

#if CFG_HWEXT_HAVE_GIDE
    gide_exit();
#endif

#if CFG_HWEXT_HAVE_IDE8
    ide8_exit();
#endif

    audio_exit();

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    debugger_exit();
#endif

#ifdef MEMORY_MAKE_STATISTICS
    memory_write_memory_statistics();
#endif

    APP_MUTEX_DESTROY(g_mzarch_main.reset_request_mutex);
}

void mzarch_platform_fn_init(void)
{
    // g_print("%s()\n", __func__);
    g_emulator.paused = false;

    g_mzarch_main.cpu = z80_create(
        memory_read_cb, NULL,
        memory_write_cb, NULL,
        port_read_cb, NULL,
        port_write_cb, NULL,
        pioz80_interrupt_ack_im2_cb, NULL);

    g_mzarch_main.cpu->external_int_handling = true;

    z80_set_reti(g_mzarch_main.cpu, pioz80_interrupt_reti_cb, NULL);

    z80_set_ei(g_mzarch_main.cpu, mzarch_ei_cb, NULL);

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* D.3 - HW event BP CPU callbacks. */
    z80_set_di(g_mzarch_main.cpu, mzarch_di_cb, NULL);
    z80_set_im_change(g_mzarch_main.cpu, mzarch_im_cb, NULL);
    z80_set_halt(g_mzarch_main.cpu, mzarch_halt_cb, NULL);
    z80_set_nmi_cb(g_mzarch_main.cpu, mzarch_nmi_cb, NULL);
    /* V1.7+ 1.5 - unified IFF change BP callback (všech 7 reasonů). */
    z80_set_iff_change(g_mzarch_main.cpu, mzarch_iff_change_cb, NULL);
    /* Event Viewer Vlna 1 Commit 5 - CPU control eventy do eventlog
     * kategorie CPU_CTRL (HALT enter/exit, RST 00..38). */
    z80_set_cpu_ctrl_event(g_mzarch_main.cpu, mzarch_cpu_ctrl_event_cb, NULL);
#endif

    g_mzarch_main.regDBUS_latch = 0;
    g_mzarch_main.interrupt = 0;

    g_mzarch_main.instruction_addr = 0x0000;
    g_mzarch_main.instruction_tstates = 0;
    g_mzarch_main.instruction_insideop_sync_ticks = 0;

    g_mzarch_main.reset_request = false;
    g_atomic_int_set(&g_mzarch_main.reset_request_hint, 0);
    APP_MUTEX_CREATE(g_mzarch_main.reset_request_mutex);

    customspeed_init(100);
    gdg_init(); // GDG by se mel inicializovat uplne jako prvni
    mz800_main_cursor_timer_init(); /* čte čas GDG, proto až po gdg_init() */
    memory_init();
    ctc8253_init(); // CTC by se mel inicializovat drive, nez PIO-Z80
    pio8255_init();
    pioz80_init();
    printer_init(); // virtuální Centronics tiskárna nad Z80 PIO
    mz1p16_emu_init(); // virtuální plotter MZ-1P16 nad Z80 PIO

    cmt_init();

    psg_init(false); /* MZ-800: mono initial; allow_psg1 muze nize prepnout na stereo */
    audio_init();

    /* Registrace HWCOMPAT konfigurace — povolení druhého PSG na portu 0xF3 */
    {
        CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, "HWCOMPAT");
        CFGELM *elm = cfgmodule_register_new_element(cmod, "allow_psg1", CFGENTYPE_BOOL, false);
        cfgelement_set_handlers(elm, (void *)&g_mzarch_main.mz800_hwcompat_allow_psg1,
                                (void *)&g_mzarch_main.mz800_hwcompat_allow_psg1);
        cfgmodule_parse(cmod);
        cfgmodule_propagate(cmod);
    }

    /* [MZ800] mode_switch - poloha zadního přepínače SW1 (MZ-700 / MZ-800
     * mód, = bit 1 Status registru GDG). Volba --mode-switch=700|800 ji
     * přepíše nad hodnotou z INI a jako ostatní CLI override se při
     * ukončení uloží do INI (s --no-save-ini platí jen pro běh). Hodnotu
     * ověřil už main() - neplatná = konec před startem emulátoru. */
    {
        CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, "MZ800");
        CFGELM *elm = cfgmodule_register_new_element(cmod, "mode_switch", CFGENTYPE_KEYWORD, MZ800_MODE_SW_MZ700,
                                                     MZ800_MODE_SW_MZ700, "MZ700",
                                                     MZ800_MODE_SW_MZ800, "MZ800",
                                                     -1);
        cfgelement_set_handlers(elm, (void *)&g_mzarch_main.mode_sw, (void *)&g_mzarch_main.mode_sw);

        /* [MZ800] exvram - osazené rozšíření VRAM MZ-1R25 (roviny III a IV). */
        CFGELM *elm_exvram = cfgmodule_register_new_element(cmod, "exvram", CFGENTYPE_BOOL, true);
        cfgelement_set_handlers(elm_exvram, (void *)&g_mz800_exvram_installed, (void *)&g_mz800_exvram_installed);

        cfgmodule_parse(cmod);
        cfgmodule_propagate(cmod);
        mz800_memory_set_exvram(g_mz800_exvram_installed);

        en_MZ800_MODE_SW cli_mode;
        if (sdlapp_option_present("--mode-switch")
            && mzarch_mode_sw_parse_cli(sdlapp_option_value("--mode-switch"), &cli_mode))
        {
            mzarch_mode_sw_set(cli_mode);
        }
    }

    /* Pokud je v INI povolený druhý PSG, aktivujeme ho */
    if (g_mzarch_main.mz800_hwcompat_allow_psg1 == MZ800_HWCOMPAT_ALLOW_PSG1_YES)
    {
        psg_instance_init(&g_psg_module.psg[1]);
        g_psg_module.stereo = true;
        printf("HW compatibility - PSG1 on 0xF3: ENABLED (stereo)\n");
    }

#if CFG_HWEXT_HAVE_FDC
    fdc_init();
#endif

#if CFG_HWEXT_HAVE_RAMDISK
    /* Start z INI až po kartu Unicard je režim ustoupení RAM disků (E25b):
     * obraz RAM disku karty se při kolizi souboru neodmítne, ustoupí
     * médium uživatele (ramdisk_writers_yield_begin()). */
    ramdisk_writers_yield_begin();
    ramdisk_init();
#endif

#if CFG_HWEXT_HAVE_ROMDISK
    /* ROM Disk po RAM disku (převod typu ROM u MZ-1R18 ze staršího INI)
     * a před kartou (háček pro [UNICARD] boot_srom, romdisk.h) */
    romdisk_init();
#endif

#if CFG_HWEXT_HAVE_QDISK
    qdisk_init();
#endif

#if HAVE_JOY
    joy_init();
#endif

    unicard_init();
    rrd_init();
#if CFG_HWEXT_HAVE_RAMDISK
    ramdisk_writers_yield_end();
#endif

#if CFG_HWEXT_HAVE_IDE8
    ide8_init();
#endif

#if CFG_HWEXT_HAVE_GIDE
    /* Až po všech médiích: obraz, do kterého už některé zapisuje, se otevře jen pro čtení. */
    gide_init();
#endif

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    debugger_init();
#endif

    mzarch_main_init();

#if MZARCH != 700
    printf("\nRear dip switch - Mode: %s, SW4 (external recorder polarity): %s\n",
           (g_mzarch_main.mode_sw == MZ800_MODE_SW_MZ700) ? "MZ-700" : "MZ-800", g_cmt.sw4_on ? "ON" : "OFF");
#endif /* MZARCH != 700 */
    printf("\nVirtual CMT - WAV signal: %s\n", (!g_cmt.polarity) ? "Normal" : "Inverted");


    printf("\n");
}

void mzarch_platform_fn_reset_request(void)
{
    /* Před mzarch_platform_fn_init (a po fn_exit) mutex neexistuje - UI
     * vlákno (F12, menu Reset, vkbd) může běžet dřív, než emu vlákno
     * platformu inicializuje; bez guardu by g_mutex_lock(NULL) spadl.
     * Reset bez běžícího stroje nemá co resetovat - tiše zahodíme. */
    if (g_mzarch_main.reset_request_mutex == NULL)
    {
        return;
    };
    /* Záznam vstupů: reset se provede až v bodě hranice snímku, kde ho
     * záznam uloží (replay.h); při přehrávání znamená odchýlení. */
    if (replay_divert_reset_request())
    {
        return;
    };
    APP_MUTEX_LOCK(g_mzarch_main.reset_request_mutex);
    g_mzarch_main.reset_request = true;
    g_atomic_int_set(&g_mzarch_main.reset_request_hint, 1);
    APP_MUTEX_UNLOCK(g_mzarch_main.reset_request_mutex);
}

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
void mzarch_platform_fn_debugger_state_changed(bool active)
{
    /* režim historie: osa podle stavu debuggeru (replay.h) */
    replay_hist_wake();
    /*
     * Pomalou cestu (with_history_cb) použijeme pokud je aktivní cokoliv co
     * potřebuje recording - CPU Instruction History (cpuhist) NEBO Memory
     * Heatmap (CDL). Parametr @p active reflektuje stav debug okna, ale
     * rozhodující je @c TEST_DEBUGGER_NEED_DEBUG_CALLBACKS makro.
     *
     * trace-suite subsystémy (cputrack/iorqlog/intlog/hwlog) jsou nezávislé:
     *  - cputrack hookuje až po z80_step v mzarch_main_emulator_run smyčce,
     *    swap memory callbacků potřebuje kvůli bajtům instrukce z fetch
     *    (g_debugger_insn_fetch, viz TEST_DEBUGGER_NEED_DEBUG_CALLBACKS)
     *  - iorqlog/intlog/hwlog mají vlastní hook strategii (Fáze 3-5)
     */
    /* Pořadí kritické: nejdřív update trace-suite active flagů (může změnit
     * g_iorqlog_active a tím TEST_DEBUGGER_NEED_DEBUG_CALLBACKS), pak teprve
     * swap callbacků podle finálního stavu. */
    cputrack_recompute_active(active);
    iorqlog_recompute_active(active);
    intlog_recompute_active(active);
    hwlog_recompute_active(active);
    marklog_recompute_active(active);
    ramlog_recompute_active(active);
    coverage_recompute_active();

    bool need_debug = TEST_DEBUGGER_NEED_DEBUG_CALLBACKS;

    if (need_debug)
    {
        z80_set_mread(g_mzarch_main.cpu, memory_read_with_logging_cb, NULL);
        z80_set_mwrite(g_mzarch_main.cpu, memory_write_with_logging_cb, NULL);
        z80_set_pread(g_mzarch_main.cpu, port_read_with_logging_cb, NULL);
        z80_set_pwrite(g_mzarch_main.cpu, port_write_with_logging_cb, NULL);
    }
    else if (g_ramlog_active)
    {
        /* Záznam zápisů bez jiné diagnostiky (ramlog, háček A): jen write
         * callback se záznamem, čtení a porty čisté; RAM fast-path vyřadí
         * sledované stránky (mz800_ram_fastpath_rebuild). */
        z80_set_mread(g_mzarch_main.cpu, memory_read_cb, NULL);
        z80_set_mwrite(g_mzarch_main.cpu, ramlog_hook_cpu_write_cb, NULL);
        z80_set_pread(g_mzarch_main.cpu, port_read_cb, NULL);
        z80_set_pwrite(g_mzarch_main.cpu, port_write_cb, NULL);
    }
    else
    {
        z80_set_mread(g_mzarch_main.cpu, memory_read_cb, NULL);
        z80_set_mwrite(g_mzarch_main.cpu, memory_write_cb, NULL);
        z80_set_pread(g_mzarch_main.cpu, port_read_cb, NULL);
        z80_set_pwrite(g_mzarch_main.cpu, port_write_cb, NULL);
    }

#ifdef MZ800EMU_CFG_RAM_FASTPATH
    /* E1: zmena read/write callbacku (logging on/off) -> prepocti fast-path
     * gating. Pri logging cb (need_debug) bude enabled=false (plny callback,
     * aby CDL/history vedlejsi efekty zustaly zachovany). */
    mz800_ram_fastpath_resync();
#endif
}
#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

/************************************************
 *
 *  Volani z UI
 *
 */

#if MZARCH == 800 /* HW experimenty pro MY-800 */
void mz800_mz800_hwcompat_allow_psg1(unsigned value)
{
    value &= 1;

    if (value == g_mzarch_main.mz800_hwcompat_allow_psg1)
        return;

    g_mzarch_main.mz800_hwcompat_allow_psg1 = value;

    if (value)
    {
        psg_instance_init(&g_psg_module.psg[1]);
        g_psg_module.stereo = true;
    }
    else
    {
        g_psg_module.stereo = false;
    }
}
#endif /* MZARCH == 800 */
