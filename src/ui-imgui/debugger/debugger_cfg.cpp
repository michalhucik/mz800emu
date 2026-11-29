/**
 * @file   debugger_cfg.cpp
 * @brief  Konfigurace oken debuggeru (INI) - registrace na vlákně UI.
 *
 * Viz debugger_cfg.h. Samostatný soubor (ne debugger_window.cpp), aby testy
 * jednotlivých oken nemusely linkovat všechna okna debuggeru.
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
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "cfgmain.h"

#include "debugger_cfg.h"
#include "breakpoints/bpt_window.h"
#include "sections/dbg_stack_panel.h"
#include "sections/dbg_callstack.h"
#include "heatmap/mhmap_window.h"
#include "ioview/io_window.h"
#include "busmap/bus_window.h"
#include "memmap/memmap_window.h"
#include "memsearch_window/memsearch_window.h"
#include "dasm_window/dasm_window.h"
#include "membrowser/membrowser_window.h"
#include "eventview/event_viewer_window.h"
#include "profiler/profiler_window.h"


/**
 * @brief Otevře sekci pro klíče UI, zaregistruje je, načte z INI a přenese do stavu okna.
 *
 * Čte a přenáší jen prvky vlastníka CFGOWNER_UI: ve smíšené sekci nechá
 * klíče jádra být (jádro je registruje až později na svém vlákně).
 *
 * @param section Jméno sekce INI.
 * @param register_fn Registrace klíčů okna do modulu (ukazatel na st_CFGMODULE).
 * @pre Jako ui_debugger_cfg_init().
 */
static void dbg_cfg_section_init(const char *section, void (*register_fn)(void *cmod))
{
    CFGMOD *cmod = cfgroot_open_module(g_cfgmain, (char *)section, CFGOWNER_UI);
    register_fn(cmod);
    cfgmodule_parse_owner(cmod, CFGOWNER_UI);
    cfgmodule_propagate_owner(cmod, CFGOWNER_UI);
}


void ui_debugger_cfg_init(void)
{
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    /* výchozí stav okna breakpointů dřív, než se na něj navážou klíče [BREAKPOINTS_PANEL] */
    bpt_state_init();

    /* Pořadí odpovídá dřívější registraci v debugger_init(); pořadí sekcí
     * v INI drží jádro (debugger_cfg_place_ui_sections() v debugger.c,
     * cfgroot_move_module_to_end()). */
    dbg_cfg_section_init("DEBUGGER", mhmap_window_register_persistence);    /* smíšená: klíče mhwindow_* */
    dbg_cfg_section_init("IO_PORTS_PANEL", io_window_register_persistence); /* smíšená: klíče okna */
    dbg_cfg_section_init("BUS_MAP_PANEL", bus_window_register_persistence);
    dbg_cfg_section_init("MEMMAP_WINDOW", memmap_window_register_persistence);
    dbg_cfg_section_init("MEMSEARCH_WINDOW", memsearch_window_register_persistence);

    /* pět oken Memory Browser, starší sekce [MEMBROWSER_WINDOW] a okno Memory
     * Diff: registraci, čtení i přenos dělá funkce sama */
    membrowser_window_register_persistence_all(g_cfgmain);

    dbg_cfg_section_init("EVENT_VIEWER_WINDOW", event_viewer_window_register_persistence);
    dbg_cfg_section_init("EVENT_LOG_FILTERS", event_viewer_window_register_filters_persistence);
    event_viewer_window_apply_filters_persisted();
    dbg_cfg_section_init("BREAKPOINTS_PANEL", bpt_window_register_persistence);
    dbg_cfg_section_init("DASM_WINDOW", dasm_window_register_persistence);
    dasm_window_apply_persisted();

    dbg_stack_panel_cfg_init();
    dbg_callstack_cfg_init();

    dbg_cfg_section_init("PROFILER", profiler_window_register_cfg); /* smíšená: klíč show_window */
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
