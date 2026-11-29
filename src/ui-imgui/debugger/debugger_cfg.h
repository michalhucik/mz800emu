/**
 * @file   debugger_cfg.h
 * @brief  Konfigurace oken debuggeru (INI) - registrace na vlákně UI.
 *
 * Sekce a klíče INI, které patří oknům debuggeru, registruje, čte a přenáší
 * do stavu oken vlákno UI (vlastník CFGOWNER_UI knihovny cfgfile). Jádro
 * debuggeru (debugger_init() na vlákně emulátoru) jejich háčky nevolá.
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

#ifndef DEBUGGER_CFG_H
#define DEBUGGER_CFG_H

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Zaregistruje, načte a přenese konfiguraci oken debuggeru (vlastník UI).
     *
     * Sekce jen s klíči UI: [BUS_MAP_PANEL], [MEMMAP_WINDOW],
     * [MEMSEARCH_WINDOW], [MEMBROWSER_WINDOW*], [MEMORY_DIFF_WINDOW],
     * [EVENT_VIEWER_WINDOW], [EVENT_LOG_FILTERS], [BREAKPOINTS_PANEL],
     * [DASM_WINDOW], [STACK_PANEL], [CALLSTACK_PANEL]. Smíšené sekce
     * [DEBUGGER] (klíče mhwindow_* a volby oken Disassembly disasm_main_*,
     * disasm_extra<N>_*), [IO_PORTS_PANEL] a [PROFILER]
     * (show_window) založí a zaregistruje v nich jen klíče oken; klíče
     * jádra do nich později přidá debugger_init() / profiler_init() na
     * vlákně emulátoru (cfgroot_open_module()). Všechny prvky dostanou
     * vlastníka CFGOWNER_UI; háčky propagate se volají zde, háčky save při
     * ukončení v cfgmain_exit_finish(), obojí na hlavním vlákně. Před
     * registrací nastaví výchozí stav okna breakpointů (bpt_state_init()).
     *
     * Ze stavu jádra nic nečte (jádro v té době ještě není inicializované).
     *
     * @pre Hlavní vlákno (vlákno UI) v iface_init(), PŘED startem vlákna
     *      emulátoru: registrace v g_cfgmain není zamykaná. g_cfgmain
     *      existuje (cfgmain_init()), g_gui je platný (okno nebo headless
     *      stub) - viditelnost oken Stack Regions a Stack History se
     *      přenáší rovnou do g_gui.
     * @post Opakované volání nic nedělá.
     */
    void ui_debugger_cfg_init(void);

#ifdef __cplusplus
}
#endif

#endif /* DEBUGGER_CFG_H */
