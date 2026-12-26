/* 
 * File:   debugger.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 23. srpna 2015, 16:19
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

#include "mzarch/mzarch_config.h"

#include <stdio.h>
#include <string.h>

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "debugger.h"

/*
 * ui_debugger_* — implementovány v ImGui UI vrstvě
 * (src/ui-imgui/debugger/debugger_window.cpp). Z vlákna emulátoru jen
 * ui_debugger_request_show_main_window() (čekající požadavek, bez zápisu
 * do g_gui); ui_debugger_show/hide_main_window() jen z vlákna UI
 * (*_request varianty). Konfiguraci oken debuggeru registruje UI samo
 * (ui_debugger_cfg_init(), src/ui-imgui/debugger/debugger_cfg.cpp), jádro
 * z ní nic nevolá.
 */
#include "ui-imgui/debugger/debugger_window.h"

#include "mzarch/mzarch.h"
#include "mzarch/mzarch_platform_functions.h"
#include "libs/cpu-z80/z80.h"
#include "hw-generic/memory/memory.h"
#include "bptmap.h"
#include "breakpoints.h"
#include "mhmap.h"
#include "trace/reclife.h"
#include "trace/cputrack.h"
#include "trace/iorqlog.h"
#include "trace/intlog.h"
#include "trace/hwlog.h"
#include "trace/marklog.h"
#include "trace/ramlog.h"
#include "trace/ramlog_hook.h"
#include "trace/bplog.h"
#include "coverage/coverage_hook.h"
#include "trace/eventlog.h"
#include "trace/eventlog_trigger.h"
#include "io_activity.h"
#include "io_history.h"
#include "callstack.h"
#include "profiler.h"
#include "symbols/sym_db.h"
#include "bookmarks/bookmarks.h"
#include "freeze/freeze.h"
#include "dbgapi_ui.h"
#include "dbgapi_cmdrq.h"
#include "stack_regions.h"
#include "stack_history.h"
#include "watch.h"
#include "watch_cache.h"  /* Phase E: per-row cache + snapshot baseline */
#include "watch_emu_cache.h"  /* V1.D.2.C: dispatch-side thread-safe mirror */
#include "libs/sdlapp/sdlapp_options.h"
#include "main.h"   /* g_sdlapp pro sdlapp_paths_resolve_* */
#include "libs/sdlapp/sdlapp.h"
#include "libs/cfgfile/cfgtools.h"
#include "hw-generic/gdg/framebuffer.h"
#include "hw-generic/gdg/framebuffer_done.h"
#include "iface/iface_video.h"

#include "cfgmain.h"

st_DEBUGGER g_debugger;
st_DEBUGGER_HISTORY g_debugger_history;
st_DEBUGGER_INSN_FETCH g_debugger_insn_fetch;

/**
 * @brief Příznak "debugger_init() doběhla" pro UI vlákno (GLib atomic).
 *
 * debugger_init() běží v emu vlákně až po inicializaci video rozhraní, UI
 * vlákno mezitím už vykresluje. Okna debuggeru proto čtou stav jádra
 * (g_breakpoints, watch, ...) až po nastavení příznaku na 1.
 */
static gint s_debugger_initialized = 0;


/** @brief Vrátí nenulu, pokud debugger_init() doběhla a debugger_exit() ještě nezačala. */
int debugger_is_initialized ( void ) {
    return g_atomic_int_get ( &s_debugger_initialized );
}


void debugger_step_call ( unsigned value ) {

    value &= 1;
    if ( value == g_debugger.step_call ) return;

    if ( value ) {
#if 0
        if ( !TEST_EMULATION_PAUSED ) return;
#else
        /* Emulator neni v pauze, takze neprovedeme step, ale prozatim jen zastavime emulaci */
        if ( !EMULATOR_TEST_PAUSED ) {
            //mz800_pause_emulation ( 1 );
            return;
        };
#endif
        g_debugger.step_call = 1;
        //printf ( "Debugger step call - PC: 0x%04x.\n", z80_get_reg ( g_mzarch_main.cpu, Z80_REG_PC ) );
    } else {
        g_debugger.step_call = 0;
    };
}


/**
 * Test, zda jméno už končí přímo na ".json" (case-insensitive).
 *
 * Slouží k tomu, abychom k cdl_export_name typu "mzdos.json" nepřidali
 * další ".json" (vznikl by "mzdos.json.json" + matoucí region prefix
 * "mzdos.json_"). User pravděpodobně chce přesně to jméno které dal.
 */
static int cdl_name_has_json_ext ( const char *name ) {
    if ( !name ) return 0;
    size_t n = strlen ( name );
    if ( n < 5 ) return 0;
    return ( g_ascii_strcasecmp ( name + n - 5, ".json" ) == 0 ) ? 1 : 0;
}


/**
 * @brief CDL save callback pro sdílenou reclife vrstvu.
 *
 * Implementuje @c st_RECLIFE_DESC.fn_save pro CDL (mhmap). Sjednocuje CDL
 * se sdíleným recording lifecycle layerem, ale heuristiku sestavení cílové
 * cesty (cdl_name_has_json_ext, resolve_work, <dir>/<name>.json) drží zde v
 * CDL-specifickém kódu - generická vrstva ji NESMÍ obsahovat (jinak by
 * vznikl "name.json.json").
 *
 * @param path  Pokud nenulové, exportuje se přímo do této cesty (UI "Export
 *              now"). Pokud NULL, sestaví se default cesta z configu
 *              (cdl_export_dir/cdl_export_name) - chování shodné s
 *              původním exit-gate exportem.
 * @return 0 OK, -1 chyba nebo CDL export nepovolen/nenakonfigurován.
 */
static int cdl_reclife_save ( const char *path ) {
    if ( path && path[ 0 ] ) {
        return mhmap_export ( path );
    }

    /* path == NULL: sestav default cestu z configu. Stejná logika jako
     * původní debugger_exit gate. Pokud dir/name nejsou nastaveny, export
     * se neprovede (návrat -1). */
    if ( !g_debugger.cdl_export_dir || !g_debugger.cdl_export_dir[ 0 ]
         || !g_debugger.cdl_export_name || !g_debugger.cdl_export_name[ 0 ] ) {
        return -1;
    }
    /* Sestavíme plnou cestu meta.json: <dir>/<name>.json. Pokud user už dal
     * .json extenzi v --cdl-name (nebo přes UI), nepřidávat další - jinak
     * by vznikl "mzdos.json.json" a matoucí region prefix "mzdos.json_". */
    char *fname = cdl_name_has_json_ext ( g_debugger.cdl_export_name )
                  ? g_strdup ( g_debugger.cdl_export_name )
                  : g_strdup_printf ( "%s.json", g_debugger.cdl_export_name );
    /* Relativní cesty resolveme proti work_dir (export je výstupní operace
     * v "user work" location), absolutní pass through. */
    char *resolved_dir = sdlapp_paths_resolve_work ( g_sdlapp->paths,
                                                      g_debugger.cdl_export_dir );
    char *full = g_build_filename ( resolved_dir, fname, NULL );
    int ret = mhmap_export ( full );
    g_free ( full );
    g_free ( resolved_dir );
    g_free ( fname );
    return ret;
}


/* Sdílený lifecycle deskriptor pro CDL (mhmap). CDL používá z reclife jen
 * save vrstvu (fn_save); aktivace zůstává mode-driven přes makro
 * TEST_DEBUGGER_MHMAP_ACTIVE (mhmap nemá samostatný _active flag), proto
 * mode_ptr/active_ptr/fn_start/fn_stop nejsou pro CDL relevantní a CDL
 * NEpoužívá reclife_recompute_active ani reclife_finalize. fn_reset =
 * mhmap_reset pro budoucí použití (např. UI "Clear coverage"). */
static const st_RECLIFE_DESC s_cdl_reclife = {
    .subsys_name = "cdl",
    .mode_ptr    = NULL,
    .active_ptr  = NULL,
    .fn_start    = NULL,
    .fn_stop     = NULL,
    .fn_reset    = mhmap_reset,
    .fn_save     = cdl_reclife_save,
};


void debugger_exit ( void ) {
    g_atomic_int_set ( &s_debugger_initialized, 0 );

    /* CDL export při ukončení - dle nastaveného flag. Cesta a heuristika se
     * sestavují v cdl_reclife_save (NULL path = default z configu). Export
     * přes sdílenou reclife vrstvu. Volba je ve výchozím stavu zapnutá, proto
     * se prázdný záznam nezapisuje: přepsal by nulami export z dřívějšího
     * běhu se sběrem. */
    if ( g_debugger.cdl_export_on_exit ) {
        if ( mhmap_has_data ( ) ) {
            reclife_save ( &s_cdl_reclife, NULL );
        } else {
            printf ( "Memory Heatmap export on exit skipped: nothing was recorded\n" );
        };
    };

    /* trace-suite - flush + close pokud běží recording. */
    cputrack_finalize ( );
    iorqlog_finalize ( );
    intlog_finalize ( );
    hwlog_finalize ( );
    /* Záznam zápisů do paměti - jen paměť, nic se neukládá. */
    ramlog_free ( );
    /* Výstup akcí BP (bplog) - jen paměť. */
    bplog_free ( );
    /* Pokrytí kódu - jen paměť, nic se neukládá. */
    coverage_on_exit ( );
    coverage_free ( );
    g_free ( g_coverage_ini.save_on_exit );
    g_coverage_ini.save_on_exit = NULL;
    /* Triggery okna Events (Pause / Auto-mark on match) - vypnout a uvolnit
     * jejich filtry dřív, než zanikne ring. Běží na emu vlákně (emulator_quit),
     * callback triggeru proto souběžně neběží. */
    eventlog_trigger_shutdown ( );
    /* Event Viewer - destroy ringu před marklog_finalize (sjednocení s
     * pořadím init: marklog před eventlog -> destroy v opačném pořadí). */
    eventlog_destroy ( );
    marklog_finalize ( );

    /* Profiler subsystém (mutant profiler-experimental Fáze F1) - shutdown
     * před watch (profiler je listener nad callstack, žádná persistence
     * agregátoru = jen unregister listener + free hash mapa). */
    profiler_shutdown ( );

    /* Watch panel - auto-save (pokud cfg auto_save=1) PŘED shutdown.
     * Storage se uvolní až po save, aby se zachytily aktuální záznamy. */
    watch_cfg_auto_save ( );
    /* Phase E: cache shutdown PRED storage shutdown (cache referuje
     * jen row_id, takže technicky pořadí nezáleží, ale logicky cache
     * patří k UI snapshot lifecycle). */
    watch_cache_shutdown ( );
    /* V1.D.2.C: dispatch-side mirror shutdown (= thread-safe storage). */
    watch_emu_cache_shutdown ( );
    watch_shutdown ( );

    breakpoints_exit ( );
    bookmarks_cleanup ( );  /* Bookmarks (D.6) - auto-save + free */
    sym_db_cfg_auto_save ( ); /* V1.7+ 3.2: auto-save default .lbl */
    sym_db_destroy ( );    /* symbol DB (D.8) */
}


void debugger_reset_history ( void ) {
    memset ( &g_debugger_history, 0x00, sizeof (g_debugger_history ) );
}


/**
 * @brief Vrátí sekce oken debuggeru na jejich dřívější místo v pořadí sekcí INI.
 *
 * Sekce registruje vlákno UI před startem vlákna emulátoru
 * (ui_debugger_cfg_init()), v poli modulů kořene tedy stojí před sekcemi
 * jádra. Dřív je registrovala debugger_init() v tomto místě; přesun na
 * konec pole (cfgroot_move_module_to_end()) v původním pořadí zachová
 * pořadí sekcí v uloženém INI. Háčky sekcí se nevolají, jejich elementů se
 * funkce nedotýká. Sekce, která neexistuje (sestavení bez UI, testy), se
 * přeskočí.
 *
 * @pre Vlákno emulátoru v debugger_init(); g_cfgmain existuje. Vlákno UI
 *      v té době moduly neregistruje ani neukládá (pole modulů se mění
 *      bez zámku, stejně jako při registraci modulů jádra).
 */
static void debugger_cfg_place_ui_sections ( void ) {
    static const char *const sections[] = {
        "BUS_MAP_PANEL", "MEMMAP_WINDOW", "MEMSEARCH_WINDOW",
        "MEMBROWSER_WINDOW", "MEMBROWSER_WINDOW_MAIN", "MEMBROWSER_WINDOW_2", "MEMBROWSER_WINDOW_3",
        "MEMBROWSER_WINDOW_4", "MEMBROWSER_WINDOW_5", "MEMORY_DIFF_WINDOW",
        "EVENT_VIEWER_WINDOW", "EVENT_LOG_FILTERS", "BREAKPOINTS_PANEL", "DASM_WINDOW",
        "STACK_PANEL", "CALLSTACK_PANEL",
    };
    for ( unsigned i = 0; i < sizeof ( sections ) / sizeof ( sections[0] ); i++ ) {
        cfgroot_move_module_to_end ( g_cfgmain, cfgroot_get_module_by_name ( g_cfgmain, (char *) sections[i] ) );
    };
}


void debugger_init ( void ) {
    g_atomic_int_set ( &s_debugger_initialized, 0 );
    g_debugger.state = DEBUGGER_STATE_NONE;
    g_debugger.active = 0;
    g_debugger.memop_call = 0;
    g_debugger.skip_bp_at_pc = -1;   /* BP enforcement skip neaktivní */
    g_debugger.user_cycle_origin = 0; /* V3.1: User cycle counter origin (= 0 od resetu) */
    debugger_step_call ( 0 );
    bptmap_init ( );
    breakpoints_init ( );    /* breakpoints modul — vyšší vrstva nad bptmap */
    /* stav okna breakpointů (bpt_state_init()) nastavuje vlákno UI v ui_debugger_cfg_init() */
    sym_db_init ( );         /* symbol DB (D.8) - prázdná, populated user load akcí */
    sym_db_cfg_init ( );     /* V1.7+ 3.2: cfg [SYMBOLS] + auto-load .lbl */
    bookmarks_init ( );      /* Bookmarks - storage + cfg + auto-load */
    freeze_init ( );         /* V1: Freeze Bytes - cheat-engine style hot byte override */

    /* Watch panel (Phase A = L0 Address Watch MVP).
     * Storage init + cfg sekce [WATCH_PANEL] + případný auto-load
     * standalone .watch souboru. */
    watch_init ( );
    watch_cfg_init ( );
    /* Phase E: per-row cache + snapshot baseline storage. */
    watch_cache_init ( );
    /* V1.D.2.C: thread-safe dispatch-side mirror watch statistik
     * pro MCP Resource `emulator://watch/snapshot/{name}`. */
    watch_emu_cache_init ( );

    /* V6: persistence stack regions (definice name/base/limit, ne
     * watermark/counters). Registrace sekce [STACK_REGIONS] v cfgmain.ini
     * + propagate uložených hodnot do g_stack_regions[]. */
    stack_regions_cfg_init ( );

    /* V6: persistence stack history recording flag (= enabled / disabled
     * v sekci [STACK_HISTORY]). Ring buffer obsahu se NEpersistuje. */
    stack_history_cfg_init ( );

    /* Sekce [DEBUGGER] je smíšená: klíče okna Memory Heatmap (mhwindow_*)
     * do ní před startem tohoto vlákna zaregistrovalo UI
     * (ui_debugger_cfg_init()). Jádro ji jen otevře pro své klíče, čte
     * a přenáší jen je (CFGOWNER_CORE) a vrátí ji na původní místo v pořadí
     * sekcí INI. V sestavení bez UI (testy) sekci založí. */
    CFGMOD *cmod = cfgroot_open_module ( g_cfgmain, "DEBUGGER", CFGOWNER_CORE );
    cfgroot_move_module_to_end ( g_cfgmain, cmod );

    CFGELM *elm;
    elm = cfgmodule_register_new_element ( cmod, "auto_save_breakpoints", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.auto_save_breakpoints, (void*) &g_debugger.auto_save_breakpoints );

    /* CPU Instruction History (cpuhist) mode - kdy zaznamenávat instrukční historii. */
    elm = cfgmodule_register_new_element ( cmod, "cpuhist_mode", CFGENTYPE_KEYWORD, DEBUGGER_CPUHIST_MODE_WITH_WINDOW_OR_BP,
                                           DEBUGGER_CPUHIST_MODE_WITH_WINDOW,       "WITH_WINDOW",
                                           DEBUGGER_CPUHIST_MODE_ALWAYS,            "ALWAYS",
                                           DEBUGGER_CPUHIST_MODE_OFF,               "OFF",
                                           DEBUGGER_CPUHIST_MODE_WITH_WINDOW_OR_BP, "WITH_WINDOW_OR_BP",
                                           -1 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.cpuhist_mode, (void*) &g_debugger.cpuhist_mode );


    /* CDL (Memory Heatmap) mode - kdy zaznamenávat counters R/W/X. */
    elm = cfgmodule_register_new_element ( cmod, "cdl_mode", CFGENTYPE_KEYWORD, DEBUGGER_MHMAP_MODE_OFF,
                                           DEBUGGER_MHMAP_MODE_OFF,         "OFF",
                                           DEBUGGER_MHMAP_MODE_WITH_WINDOW, "WITH_WINDOW",
                                           DEBUGGER_MHMAP_MODE_ALWAYS,      "ALWAYS",
                                           -1 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.mhmap_mode, (void*) &g_debugger.mhmap_mode );

    /* CDL export při ukončení emulátoru. Default ON (= sjednoceno s trace-suite
     * save_on_exit, viz cputrack/iorqlog/intlog/hwlog/marklog). Aplikuje se jen
     * na nové configy; existující .ini s explicitním klíčem si drží svou hodnotu. */
    elm = cfgmodule_register_new_element ( cmod, "cdl_export_on_exit", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.cdl_export_on_exit, (void*) &g_debugger.cdl_export_on_exit );

    /* CDL exportní adresář. Pokud neexistuje, mhmap_export ho vytvoří
     * (g_mkdir_with_parents). Existující soubory se přepisují.
     * Default je relativní k work_dir (výstupní operace). */
    elm = cfgmodule_register_new_element ( cmod, "cdl_export_dir", CFGENTYPE_TEXT, "cdl-export" );
    cfgelement_bind ( elm, (void*) &g_debugger.cdl_export_dir );

    /* CDL exportní basename (bez .json) - prefix pro region soubory.
     * Plná cesta meta.json = <cdl_export_dir>/<cdl_export_name>.json. */
    elm = cfgmodule_register_new_element ( cmod, "cdl_export_name", CFGENTYPE_TEXT, "cdl-export" );
    cfgelement_bind ( elm, (void*) &g_debugger.cdl_export_name );

    elm = cfgmodule_register_new_element ( cmod, "screen_refresh_on_edit", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.screen_refresh_on_edit, (void*) &g_debugger.screen_refresh_on_edit );

    elm = cfgmodule_register_new_element ( cmod, "screen_refresh_at_step", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.screen_refresh_at_step, (void*) &g_debugger.screen_refresh_at_step );

    /* Disassembled tabulka - vizualizace skoků (branch arrows v ICONS gutteru).
     * Default ON: navigačně užitečné pro vidění toku řízení v okně. */
    elm = cfgmodule_register_new_element ( cmod, "disasm_show_branch_arrows", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.disasm_show_branch_arrows, (void*) &g_debugger.disasm_show_branch_arrows );

    /* Disassembled tabulka - značky pokrytí kódu (coverage). Default ON:
     * bez dat pokrytí se nic nekreslí. */
    elm = cfgmodule_register_new_element ( cmod, "disasm_show_coverage", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.disasm_show_coverage, (void*) &g_debugger.disasm_show_coverage );

    /* DBG Workplace flagy - která auxiliary okna se otevřou/zavřou současně
     * s hlavním oknem debuggeru. Defaults dle uživatelského sezení:
     * CPU Registers + Memory Map = ON, ostatní = OFF. */
    elm = cfgmodule_register_new_element ( cmod, "wp_cpu_registers", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_cpu_registers, (void*) &g_debugger.wp_cpu_registers );

    elm = cfgmodule_register_new_element ( cmod, "wp_memory_map", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_memory_map, (void*) &g_debugger.wp_memory_map );

    elm = cfgmodule_register_new_element ( cmod, "wp_stack_monitor", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_stack_monitor, (void*) &g_debugger.wp_stack_monitor );

    elm = cfgmodule_register_new_element ( cmod, "wp_callstack", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_callstack, (void*) &g_debugger.wp_callstack );

    elm = cfgmodule_register_new_element ( cmod, "wp_breakpoints", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_breakpoints, (void*) &g_debugger.wp_breakpoints );

    elm = cfgmodule_register_new_element ( cmod, "wp_watch", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_watch, (void*) &g_debugger.wp_watch );

    /* membrowser mutant V0: Memory Browser hex MVP workplace slot. */
    elm = cfgmodule_register_new_element ( cmod, "wp_membrowser", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_membrowser, (void*) &g_debugger.wp_membrowser );

    /* V3 multi-view: workplace sloty pro sekundarni Memory Browser okna
     * #2..#5. Default 0 (opt-in). Index 0..3 = #2..#5. */
    elm = cfgmodule_register_new_element ( cmod, "wp_membrowser2", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_membrowser_extra[0], (void*) &g_debugger.wp_membrowser_extra[0] );
    elm = cfgmodule_register_new_element ( cmod, "wp_membrowser3", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_membrowser_extra[1], (void*) &g_debugger.wp_membrowser_extra[1] );
    elm = cfgmodule_register_new_element ( cmod, "wp_membrowser4", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_membrowser_extra[2], (void*) &g_debugger.wp_membrowser_extra[2] );
    elm = cfgmodule_register_new_element ( cmod, "wp_membrowser5", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_membrowser_extra[3], (void*) &g_debugger.wp_membrowser_extra[3] );

    elm = cfgmodule_register_new_element ( cmod, "wp_profiler", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_profiler, (void*) &g_debugger.wp_profiler );

    elm = cfgmodule_register_new_element ( cmod, "wp_bookmarks", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_bookmarks, (void*) &g_debugger.wp_bookmarks );

    elm = cfgmodule_register_new_element ( cmod, "wp_symbols", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_symbols, (void*) &g_debugger.wp_symbols );

    elm = cfgmodule_register_new_element ( cmod, "wp_variables", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_variables, (void*) &g_debugger.wp_variables );

    elm = cfgmodule_register_new_element ( cmod, "wp_disasm2", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_disasm_extra[0], (void*) &g_debugger.wp_disasm_extra[0] );

    elm = cfgmodule_register_new_element ( cmod, "wp_disasm3", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_disasm_extra[1], (void*) &g_debugger.wp_disasm_extra[1] );

    elm = cfgmodule_register_new_element ( cmod, "wp_disasm4", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_disasm_extra[2], (void*) &g_debugger.wp_disasm_extra[2] );

    elm = cfgmodule_register_new_element ( cmod, "wp_disasm5", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_disasm_extra[3], (void*) &g_debugger.wp_disasm_extra[3] );

    /* Per-chip-panels F1 scaffold: workplace registrace pro per-chip
     * detail okna. Default 0 = opt-in přes menu Debugger -> DBG Workplace. */
    elm = cfgmodule_register_new_element ( cmod, "wp_show_ctc", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_show_ctc, (void*) &g_debugger.wp_show_ctc );

    elm = cfgmodule_register_new_element ( cmod, "wp_show_ppi", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_show_ppi, (void*) &g_debugger.wp_show_ppi );

#if HAVE_PIOZ80
    /* Z80 PIO workplace slot - jen MZ-800 / MZ-1500. MZ-700 čip nemá,
     * INI klíč se neregistruje. */
    elm = cfgmodule_register_new_element ( cmod, "wp_show_pioz80", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_show_pioz80, (void*) &g_debugger.wp_show_pioz80 );
#endif

#if HAVE_PSG >= 1
    /* PSG SN76489 workplace slot - jen MZ-800 / MZ-1500. MZ-700 čip nemá,
     * INI klíč se neregistruje. */
    elm = cfgmodule_register_new_element ( cmod, "wp_show_psg", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_show_psg, (void*) &g_debugger.wp_show_psg );

    /* psg-audio-scope mutant F1: PSG Audio Scope okno - workplace slot
     * (stejný arch gate HAVE_PSG >= 1, default 0). */
    elm = cfgmodule_register_new_element ( cmod, "wp_show_psg_audio_scope", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_show_psg_audio_scope, (void*) &g_debugger.wp_show_psg_audio_scope );
#endif

    /* gdg-panel F1 scaffold: GDG state inspector workplace slot. GDG je
     * ve všech 3 archech (MZ-700 / MZ-800 / MZ-1500), žádný guard. */
    elm = cfgmodule_register_new_element ( cmod, "wp_show_gdg", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm, (void*) &g_debugger.wp_show_gdg, (void*) &g_debugger.wp_show_gdg );

    /* jen klíče jádra: klíče okna (mhwindow_*) už načetlo a přeneslo UI */
    cfgmodule_parse_owner ( cmod, CFGOWNER_CORE );
    cfgmodule_propagate_owner ( cmod, CFGOWNER_CORE );

    /* I/O Ports panel - sekce [IO_PORTS_PANEL], také smíšená. Klíče
     * history_capacity a record_mask patří jádru
     * (g_io_history_cfg_capacity, io_history_init_from_cfg() níže z něj
     * alokuje ring); ostatní klíče (history_auto_follow, tracking_active,
     * ...) do ní dřív zaregistrovalo okno (ui_debugger_cfg_init()). */
    {
        CFGMOD *iomod = cfgroot_open_module ( g_cfgmain, "IO_PORTS_PANEL", CFGOWNER_CORE );
        cfgroot_move_module_to_end ( g_cfgmain, iomod );
        io_history_register_persistence ( iomod );
        cfgmodule_parse_owner ( iomod, CFGOWNER_CORE );
        cfgmodule_propagate_owner ( iomod, CFGOWNER_CORE );
    }

    /* Sekce oken debuggeru (jen klíče UI) registruje, čte a přenáší vlákno
     * UI před startem tohoto vlákna (ui_debugger_cfg_init()); jádro jejich
     * háčky nevolá. Zde se jen vrátí na dřívější místo v pořadí sekcí INI. */
    debugger_cfg_place_ui_sections ( );

    /* CLI options override pro CDL nastavení (po propagaci .ini hodnot).
     * Při invalidní hodnotě vypsat error a pokračovat (ignorovat), aby
     * uživatel viděl chybu ale emulátor se spustil s default. */
    const char *opt_mode = sdlapp_option_value ( "--cdl-mode" );
    if ( opt_mode )
    {
        if ( strcmp ( opt_mode, "off" ) == 0 )
        {
            g_debugger.mhmap_mode = DEBUGGER_MHMAP_MODE_OFF;
        }
        else if ( strcmp ( opt_mode, "window" ) == 0 )
        {
            g_debugger.mhmap_mode = DEBUGGER_MHMAP_MODE_WITH_WINDOW;
        }
        else if ( strcmp ( opt_mode, "always" ) == 0 )
        {
            g_debugger.mhmap_mode = DEBUGGER_MHMAP_MODE_ALWAYS;
        }
        else
        {
            fprintf ( stderr, "Invalid --cdl-mode value: %s (expected off|window|always)\n", opt_mode );
        };
    };

    const char *opt_dir = sdlapp_option_value ( "--cdl-dir" );
    if ( opt_dir )
    {
        /* Realokovat cdl_export_dir přes malloc/strdup-style (cfgmodule používá
         * malloc, takže free starého a vlastní alokace nového stejně). */
        char *new_dir = (char *) malloc ( strlen ( opt_dir ) + 1 );
        if ( new_dir )
        {
            strcpy ( new_dir, opt_dir );
            free ( g_debugger.cdl_export_dir );
            g_debugger.cdl_export_dir = new_dir;
        };
    };

    const char *opt_name = sdlapp_option_value ( "--cdl-name" );
    if ( opt_name )
    {
        char *new_name = (char *) malloc ( strlen ( opt_name ) + 1 );
        if ( new_name )
        {
            strcpy ( new_name, opt_name );
            free ( g_debugger.cdl_export_name );
            g_debugger.cdl_export_name = new_name;
        };
    };

    const char *opt_save = sdlapp_option_value ( "--cdl-save-on-exit" );
    if ( opt_save )
    {
        if ( strcmp ( opt_save, "on" ) == 0 )
        {
            g_debugger.cdl_export_on_exit = 1;
        }
        else if ( strcmp ( opt_save, "off" ) == 0 )
        {
            g_debugger.cdl_export_on_exit = 0;
        }
        else
        {
            fprintf ( stderr, "Invalid --cdl-save-on-exit value: %s (expected on|off)\n", opt_save );
        };
    };

    /* trace-suite subsystémy - init + CLI override + initial activation.
     * Aktivace bude triggernuta v mzarch_platform_fn_debugger_state_changed
     * volaném níže (recompute_active je tam). */
    cputrack_init ( );
    cputrack_apply_cli_options ( );

    /* Callstack subsystém (mutant callstack-experimental Fáze 1B). Init
     * registruje [CALLSTACK] sekci s `active` (bool). CLI --callstack
     * vynutí enable nad INI hodnotou. Aktivace zaregistruje Z80 CALL/RET
     * hooky - kontingent na cpu instanci, která už v tomto bodu existuje
     * (mzarch_platform_init proběhl). */
    callstack_init ( );
    callstack_apply_cli_options ( );

    /* Profiler subsystém (mutant profiler-experimental Fáze F1+F5). Init
     * registruje [PROFILER] sekci s klíči `active` (bool) a `show_window`
     * (bool, UI vrstva). Při active=1 vynutí callstack_set_active(true)
     * a zaregistruje listener. CLI --profiler vynutí enable nad INI
     * hodnotou (analogicky --callstack). */
    profiler_init ( );
    profiler_apply_cli_options ( );

    iorqlog_init ( );
    iorqlog_apply_cli_options ( );
    intlog_init ( );
    intlog_apply_cli_options ( );
    hwlog_init ( );
    hwlog_apply_cli_options ( );
    marklog_init ( );
    marklog_apply_cli_options ( );
    /* Záznam zápisů do paměti: [RAMLOG] + --ramlog-*; spuštění podle režimu
     * v ramlog_recompute_active (state_changed níže). */
    ramlog_cfg_init ( );
    ramlog_apply_cli_options ( );
    /* Pokrytí kódu: [COVERAGE] + --coverage*; spuštění v
     * coverage_recompute_active (state_changed níže). */
    coverage_cfg_init ( );
    coverage_apply_cli_options ( );

    /* Event Viewer (mutant event-viewer Vlna 1 Commit 1) - in-memory ring
     * pro Events okno. Volá se po marklog_init() aby cfg propagate proběhl
     * dříve než alokace ringu (capacity se čte z cfg). */
    eventlog_init ( 0 );

    /* Vlna 4 Commit 29 - CLI replay: pokud byl předán --eventlog-replay
     * PATH, naimportuj soubor zpět do ringu po inicializaci. Selhání jen
     * logujeme (= chybný / chybějící soubor neblokuje start emu). */
    {
        const char *replay_path = sdlapp_option_value ( "--eventlog-replay" );
        if ( replay_path != NULL && replay_path[0] != '\0' ) {
            if ( eventlog_import_from_file ( replay_path ) != 0 ) {
                fprintf ( stderr, "[debugger] --eventlog-replay '%s' failed, continuing without replay\n",
                          replay_path );
            }
        }
    }

    /* I/O Ports panel activity tracker (V1.5 faze 3.3 / 1.5). */
    io_activity_init ( );

    /* I/O Ports panel history ring (V1.5 faze 3.3 / 1.6). Kapacita
     * z [IO_PORTS_PANEL] history_capacity (propagate výše, emu vlákno
     * ještě neběží). */
    io_history_init_from_cfg ( );

    /* Shorthand --all-traces-mode / --all-traces-dir aplikujeme PO
     * per-subsystém options. Per-subsystém option má precedenci - shorthand
     * vyplní pouze ty subsystémy, kde uživatel per-subsys option nepředal.
     * Detekce přes sdlapp_option_present (ne hodnotu - hodnota může být
     * zfáknutá z .ini, my chceme jen CLI override). */
    {
        const char *all_mode = sdlapp_option_value ( "--all-traces-mode" );
        if ( all_mode ) {
            en_TLOG_MODE m = TLOG_MODE_OFF;
            int valid = 1;
            if ( g_ascii_strcasecmp ( all_mode, "off" ) == 0 ) m = TLOG_MODE_OFF;
            else if ( g_ascii_strcasecmp ( all_mode, "window" ) == 0 ) m = TLOG_MODE_WITH_WINDOW;
            else if ( g_ascii_strcasecmp ( all_mode, "always" ) == 0 ) m = TLOG_MODE_ALWAYS;
            else {
                fprintf ( stderr, "Invalid --all-traces-mode value: %s "
                                  "(expected off|window|always)\n", all_mode );
                valid = 0;
            }
            if ( valid ) {
                if ( !sdlapp_option_present ( "--cputrack-mode" ) ) g_cputrack_config.mode = m;
                if ( !sdlapp_option_present ( "--iorqlog-mode" ) )  g_iorqlog_config.mode  = m;
                if ( !sdlapp_option_present ( "--intlog-mode" ) )   g_intlog_config.mode   = m;
                if ( !sdlapp_option_present ( "--hwlog-mode" ) )    g_hwlog_config.mode    = m;
                if ( !sdlapp_option_present ( "--marklog-mode" ) )  g_marklog_config.mode  = m;
            }
        }

        const char *all_dir = sdlapp_option_value ( "--all-traces-dir" );
        if ( all_dir ) {
            if ( !sdlapp_option_present ( "--cputrack-dir" ) ) {
                g_free ( g_cputrack_config.dir );
                g_cputrack_config.dir = g_strdup ( all_dir );
            }
            if ( !sdlapp_option_present ( "--iorqlog-dir" ) ) {
                g_free ( g_iorqlog_config.dir );
                g_iorqlog_config.dir = g_strdup ( all_dir );
            }
            if ( !sdlapp_option_present ( "--intlog-dir" ) ) {
                g_free ( g_intlog_config.dir );
                g_intlog_config.dir = g_strdup ( all_dir );
            }
            if ( !sdlapp_option_present ( "--hwlog-dir" ) ) {
                g_free ( g_hwlog_config.dir );
                g_hwlog_config.dir = g_strdup ( all_dir );
            }
            if ( !sdlapp_option_present ( "--marklog-dir" ) ) {
                g_free ( g_marklog_config.dir );
                g_marklog_config.dir = g_strdup ( all_dir );
            }
        }
    }

    /* Po načtení .ini hodnot a CLI override musíme triggernout swap CPU
     * callbacků - jinak by Z80 zůstalo na vanilla callbackech (memory_read_cb,
     * ne _with_logging_cb) až do prvního UI eventu. To by způsobilo, že
     * recording v režimu --cdl-mode=always bez otevřeného debug okna
     * vůbec neproběhne (default callbacks neaktivují MH/Tracelog hooky). */
    mzarch_platform_fn_debugger_state_changed ( TEST_DEBUGGER_ACTIVE );

    /* Až teď smí UI vlákno kreslit okna debuggeru (debugger_is_initialized). */
    g_atomic_int_set ( &s_debugger_initialized, 1 );
}


void debugger_show_main_window ( void ) {
    /* g_debugger.active musí být nastavený PŘED voláním swap callbacků,
     * protože swap funkce čte tento flag přes TEST_DEBUGGER_NEED_DEBUG_CALLBACKS
     * makro pro rozhodnutí mezi rychlou a pomalou cestou. */
    g_debugger.active = 1;
    mzarch_platform_fn_debugger_state_changed(true);
    /* Okno a okna pracoviště (g_gui->show*) otevře vlákno UI na začátku
     * dalšího snímku; odsud jen čekající požadavek (žádný zápis do g_gui
     * z vlákna emulátoru). */
    ui_debugger_request_show_main_window ( );
    debugger_step_call ( 0 );
}


/* Timeout pro synchronní doručení RECOMPUTE na emu vlákno. Stejná hodnota
 * jako DBG_UI_DEFAULT_TIMEOUT_MS (dbgapi_helpers.h) - UI hlavičku sem
 * netaháme (vrstvení: emulator core nesmí záviset na ui-imgui). */
#define DEBUGGER_WINDOW_RECOMPUTE_TIMEOUT_MS 200


/* Společné jádro *_request variant: nastaví g_debugger.active (atomický
 * int zápis) a swap CPU callbacků deleguje na EMU vlákno přes
 * DBGAPI_CMD_DEBUGGER_STATE_RECOMPUTE (vzor trace-suite). Přímé volání
 * mzarch_platform_fn_debugger_state_changed() z UI vlákna by souběžně
 * s běžící instrukční smyčkou přepínalo memory/port callbacky a výběr
 * instrukční smyčky = data race. */
static void debugger_window_state_apply_request ( int active ) {
    g_debugger.active = active;
    if ( !dbgapi_ui_submit_cmd_sync ( &g_dbgapi_cmdrq_queue,
                                      DBGAPI_CMD_DEBUGGER_STATE_RECOMPUTE,
                                      NULL, NULL,
                                      DEBUGGER_WINDOW_RECOMPUTE_TIMEOUT_MS ) ) {
        /* Emu vlákno request nestihlo/nepřevzalo (startup, shutdown,
         * plná fronta). Okno se přesto zobrazí/skryje - callbacky srovná
         * nejbližší další recompute (další toggle, trace/BP změna). */
        fprintf ( stderr, "%s(): debugger state recompute not delivered to emu thread!\n", __func__ );
    };
}


void debugger_show_main_window_request ( void ) {
    debugger_window_state_apply_request ( 1 );
    ui_debugger_show_main_window ( );
    debugger_step_call ( 0 );
}


void debugger_hide_main_window_request ( void ) {
    debugger_window_state_apply_request ( 0 );
    ui_debugger_hide_main_window ( );
    debugger_step_call ( 0 );
}


void debugger_show_hide_main_window_request ( void ) {
    if ( !TEST_DEBUGGER_ACTIVE ) {
        debugger_show_main_window_request ( );
    } else {
        debugger_hide_main_window_request ( );
    };
}


void debugger_update_all ( void ) {
    if ( !TEST_DEBUGGER_ACTIVE ) return;
}


void debugger_animation ( void ) {
    if ( !TEST_DEBUGGER_ACTIVE ) return;
}


uint8_t debugger_dasm_read_cb ( uint16_t addr, void *user_data ) {
    (void)user_data;
    g_debugger.memop_call = 1;
    /* Čtení debuggerem nesmí spustit MEM_R breakpoint (falešné zásahy,
     * hits, události breakpoint_hit/paused, z UI vlákna i souběh s emu
     * vláknem), proto _no_se, ne memory_read_byte. */
    uint8_t retval = memory_read_byte_no_se ( addr );
    g_debugger.memop_call = 0;
    return retval;
}


uint8_t debugger_dasm_history_read_cb ( uint16_t addr, void *user_data ) {
    uint8_t *position = user_data;
    uint8_t retval = g_debugger_history.row[*position].byte[addr - g_debugger_history.row[*position].addr];
    return retval;
}


uint8_t debugger_dasm_pure_ram_read_cb ( uint16_t addr, void *user_data ) {
    (void)user_data;
    return memory_pure_ram_read_byte ( addr );
}


void debugger_memory_write_byte ( uint16_t addr, uint8_t value ) {
    g_debugger.memop_call = 1;
    g_debugger.memop_vram_touched = 0;
    /* Zápis debuggerem nesmí spustit MEM_W breakpoint (ten hlídá zápisy CPU). */
    memory_write_byte_no_bp ( addr, value );
    g_debugger.memop_call = 0;

    /* Pokud zápis v aktuálním banking/mode kontextu dopadl do VRAM/CGRAM
     * (= vramctrl_*_memop_write_byte nastavily memop_vram_touched), a uživatel
     * má zapnuté "Auto refresh on edit", vyvoláme force screen update.
     * Bez toho by se změna obrazu projevila až při dalším frame nebo step. */
    if ( g_debugger.memop_vram_touched ) {
        g_debugger.memop_vram_touched = 0;
        debugger_screen_refresh_if_enabled();
    }
}


void debugger_screen_refresh_if_enabled ( void ) {
    if ( g_debugger.screen_refresh_on_edit ) {
        debugger_forced_screen_update();
    }
}


void debugger_change_z80_flagbit ( unsigned flagbit, unsigned value ) {

    if ( !EMULATOR_TEST_PAUSED ) {
        /* Toggle button neni potreba nastavovat zpet, protoze po pauze dojde k update */
        return;
    };

    uint16_t af_value = z80_get_reg ( g_mzarch_main.cpu, Z80_REG_AF );

    if ( value ) {
        af_value |= 1 << flagbit;
    } else {
        af_value &= ~( 1 << flagbit );
    };

    z80_set_reg ( g_mzarch_main.cpu, Z80_REG_AF, af_value );
}


void debugger_change_z80_register ( z80_reg_t reg, uint16_t value ) {

    if ( !EMULATOR_TEST_PAUSED ) {
        return;
    };

    if ( reg == Z80_REG_IR ) {
        /* Specialni handling: UI posila R jako IR, ale chceme nastavit jen dolni bajt (R) */
        g_mzarch_main.cpu->r = (uint8_t)(value & 0x7F) | (g_mzarch_main.cpu->r & 0x80);
    } else {
        z80_set_reg ( g_mzarch_main.cpu, reg, value );
    };
}


void debugger_change_gdg_reg_border ( uint8_t value ) {

    if ( !EMULATOR_TEST_PAUSED ) {
        /* Hodnotu comboboxu neni potreba nastavovat zpet, protoze po pauze dojde k update */
        return;
    };

    gdg_write_byte ( 0x06cf, value );
}


void debugger_change_gdg_reg_palgrp ( uint8_t value ) {

    if ( !EMULATOR_TEST_PAUSED ) {
        /* Hodnotu comboboxu neni potreba nastavovat zpet, protoze po pauze dojde k update */
        return;
    };

    gdg_write_byte ( 0xf0, value | 0x40 );
}


void debugger_change_gdg_reg_pal ( uint8_t pal, uint8_t value ) {

    if ( !EMULATOR_TEST_PAUSED ) {
        /* Hodnotu comboboxu neni potreba nastavovat zpet, protoze po pauze dojde k update */
        return;
    };

    gdg_write_byte ( 0xf0, value | ( pal << 4 ) );
}


void debugger_change_gdg_rfr ( uint8_t value ) {

    if ( !EMULATOR_TEST_PAUSED ) {
        /* Hodnotu comboboxu neni potreba nastavovat zpet, protoze po pauze dojde k update */
        return;
    };

    gdg_write_byte ( 0xcd, value );
}


void debugger_change_gdg_wfr ( uint8_t value ) {

    if ( !EMULATOR_TEST_PAUSED ) {
        /* Hodnotu comboboxu neni potreba nastavovat zpet, protoze po pauze dojde k update */
        return;
    };

    gdg_write_byte ( 0xcc, value );
}


static uint16_t debugger_a2hex ( char c ) {

    if ( c >= '0' && c <= '9' ) {
        return ( c - '0' );
    };

    if ( c >= 'a' && c <= 'f' ) {
        return ( c - 'a' + 0x0a );
    };

    if ( c >= 'A' && c <= 'F' ) {
        return ( c - 'A' + 0x0a );
    };

    return 0;
}


uint32_t debuger_hextext_to_uint32 ( const char *txt ) {

    unsigned length;
    unsigned i;
    uint32_t value = 0;

    length = strlen ( txt );

    if ( length == 0 ) {
        return 0;
    };

    i = 0;
    while ( length ) {
        value += debugger_a2hex ( txt [ length - 1 ] ) << i;
        length--;
        i += 4;
    };

    return value;
}


void debugger_forced_screen_update ( void ) {
    /* Vlastní logika přesunuta do core mzarch_forced_full_screen_refresh(),
     * aby byla dostupná i v buildu bez debuggeru (snapshot load ji volá).
     * Tato funkce zůstává jako tenký wrapper pro stávající debugger call
     * sites (Ctrl+R, screen_refresh_at_step, screen_refresh_on_edit). */
    mzarch_forced_full_screen_refresh ( );
}

#endif // MZ800EMU_CFG_DEBUGGER_ENABLED
