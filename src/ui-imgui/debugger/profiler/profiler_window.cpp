/**
 * @file   profiler_window.cpp
 * @brief  Okno CPU Profiler: rám okna nástroje a lišta tří záložek (viz profiler_window.h).
 *
 * Záložky: Functions = dbg_profiler_render() (sections/dbg_profiler.cpp),
 * Per PC = dbg_profiler_pc_render() (sections/dbg_profiler_pc.cpp),
 * Coverage = dbg_coverage_render() (sections/dbg_coverage.cpp).
 *
 * Stabilní ID okna: "profiler_window" (záznam v souboru rozvržení platí
 * dál). Výchozí velikost PROFILER_WIN_W x PROFILER_WIN_H (profiler_window.h).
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

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "libs/imgui/imgui.h"
#include "i18n.h"

#include "profiler_window.h"
#include "ui-imgui/debugger/sections/dbg_profiler.h"
#include "ui-imgui/debugger/sections/dbg_profiler_pc.h"
#include "ui-imgui/debugger/sections/dbg_coverage.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
#include "emulator/cfgmain.h"


/* ===========================================================================
 *  Cfg persistence - klíč show_window v sekci [PROFILER] (Fáze F5)
 * =========================================================================== */

/**
 * @brief File-static cache pro persistenci show_window mezi INI a g_gui.
 *
 * cfgmain_register_new_element drží pointer do této proměnné, takže
 * propagate (= načtení z INI v debugger_init() na vlákně emulátoru)
 * i save (= zápis do INI) probíhají bez potřeby existujícího g_gui.
 * profiler_window_render() hodnotu jednou uplatní (s_persisted_applied)
 * a pak ji každý snímek přepisuje stavem okna, otevřeného i zavřeného
 * (levný zápis uint).
 *
 * Default 0 = okno startuje zavřené po čerstvé instalaci.
 */
static unsigned s_persisted_show_window = 0u;

/**
 * @brief Už se hodnota show_window z INI uplatnila na okno (jednou za běh programu)?
 *
 * Nastaví ji první volání profiler_window_render(). To přichází
 * z bloku debugger_is_initialized() v main_window.cpp, tedy po načtení
 * INI (ui_debugger_cfg_init() při startu na vlákně UI). Je to jediné
 * místo, kde aplikace hodnotu z INI na okno uplatní. Jen vlákno UI.
 */
static bool s_persisted_applied = false;


extern "C" void profiler_window_register_cfg ( void *cmod_void )
{
    if ( !cmod_void ) return;

    st_CFGMODULE *cmod = (st_CFGMODULE *) cmod_void;

    /* show_window - default 0 (= okno zavřené po čerstvé instalaci, user
     * explicit otevře přes Debug menu / Alt+Shift+P). */
    st_CFGELEMENT *elm = cfgmodule_register_new_element ( cmod,
                                                          (char *) "show_window",
                                                          CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm,
                              (void *) &s_persisted_show_window,
                              (void *) &s_persisted_show_window );
}


extern "C" void profiler_window_apply_persisted ( void )
{
    if ( !g_gui ) return;
    /* jen otevírá: okno, které je už otevřené, nezavře */
    if ( s_persisted_show_window != 0u ) g_gui->showProfilerWindow = true;
}


extern "C" void profiler_window_render ( bool *p_open ) {
    if ( !p_open ) return;

    /* Viditelnost z INI jednou za běh: hodnotu načte debugger_init() na
     * vlákně emulátoru až po iface_init(), a proto ji uplatní až první
     * snímek po inicializaci debuggeru (volající je v bloku
     * debugger_is_initialized()). Jen otevírá. */
    if ( !s_persisted_applied ) {
        s_persisted_applied = true;
        if ( s_persisted_show_window != 0u ) *p_open = true;
    }

    if ( !*p_open ) {
        /* Okno zavřené z nabídky, zkratkou Alt+Shift+P nebo se zavřením
         * okna debuggeru (okna pracoviště): do zálohy pro INI. */
        s_persisted_show_window = 0u;
        return;
    }

    const st_UI_WINDOW_SPEC spec = { _L ( "CPU Profiler###profiler_window" ), "profiler_window", PROFILER_WIN_W, PROFILER_WIN_H,
                                     PROFILER_WIN_MIN_W, PROFILER_WIN_MIN_H, ImGuiWindowFlags_NoCollapse, UI_WINDOW_PLACE_PORTRAIT,
                                     UI_WINDOW_KIND_TOOL };
    if ( ui_window_begin ( &spec, p_open ) ) {
        /* Tři záložky: Functions (profiler funkcí přes stínový zásobník
         * volání), Per PC (podle adresy instrukce, profiler_pc.h)
         * a Coverage (pokrytí kódu, coverage.h). Každá má vlastní lištu,
         * tabulku a stavový řádek a vyplní zbytek okna; kreslí se jen
         * zvolená. */
        const char *tabs[ 3 ] = { _L ( "Functions###profiler_tab_func" ), _L ( "Per PC###profiler_tab_pc" ),
                                  _L ( "Coverage###profiler_tab_cov" ) };
        switch ( ui_tabs_bar ( "profiler_tabs", tabs, 3 ) ) {
            case 1: dbg_profiler_pc_render ( ); break;
            case 2: dbg_coverage_render ( ); break;
            default: dbg_profiler_render ( ); break;
        };
    };
    ui_window_end ( );

    /* Stav otevření zpět do zálohy pro INI (ukládání při konci čte odsud).
     * p_open == &g_gui->showProfilerWindow: zachytí i zavření křížkem
     * v titulku během tohoto snímku. */
    s_persisted_show_window = *p_open ? 1u : 0u;
}


extern "C" void profiler_window_test_reset_persisted ( void )
{
    s_persisted_applied = false;
    s_persisted_show_window = 0u;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
