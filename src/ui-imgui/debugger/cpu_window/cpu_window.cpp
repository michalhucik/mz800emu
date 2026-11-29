/*
 * cpu_window.cpp - okno CPU Registers debuggeru.
 *
 * Tenká obálka kolem dbg_cpu_panel_render() ze sections/dbg_cpu_panel.cpp:
 * otevře okno přes ui_window_begin() (uikit/ui_window.h) a obsah nechá na
 * panelu. Rozvržení obsahu popisuje dbg_cpu_panel.cpp.
 *
 * Stabilní ID okna je "cpu_window" (jméno okna "<titulek>###cpu_window"),
 * takže uložená poloha nezávisí na překladu titulku.
 *
 * Velikost: okno se samo přizpůsobuje obsahu (AlwaysAutoResize); mění ji
 * rozbalení oddílu "Cycles & raster" a řádky Z80 PIO. Uživatel velikost
 * měnit nemůže, poloha se ukládá.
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
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "libs/imgui/imgui.h"
#include "i18n.h"

#include "cpu_window.h"
#include "ui-imgui/debugger/sections/dbg_cpu_panel.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"


/** @brief Odhad šířky okna pro první umístění (logické px); skutečnou velikost určuje obsah. */
#define CPU_WINDOW_HINT_W 183.0f
/** @brief Odhad výšky okna pro první umístění (logické px). */
#define CPU_WINDOW_HINT_H 274.0f

/**
 * @brief Vykreslí okno CPU Registers.
 *
 * Otevře okno se stabilním ID "cpu_window" a obsah deleguje na
 * dbg_cpu_panel_render(). Okno bez uložené polohy se umístí na volné místo
 * podél boků hlavního okna (UI_WINDOW_PLACE_PORTRAIT). Esc okno zavře,
 * pokud zrovna není aktivní žádný prvek (rozepsaná hodnota registru si Esc
 * bere sama: úpravu zruší).
 *
 * Před obsahem volá dbg_disassembled_frame_init() (inicializace g_dbg_ui
 * a tik obnovy, jednou za snímek). Bez toho by okno otevřené samostatně
 * (bez hlavního okna debuggeru a bez oken Disassembly) nikdy nedostalo
 * should_refresh a ukazovalo by zamrzlou kopii dat. Funkce je v rámci
 * jednoho snímku idempotentní.
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. NULL nebo false = funkce nic nedělá.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
extern "C" void cpu_window_render ( bool *p_open ) {
    if ( !p_open || !*p_open ) return;

    /* tik obnovy debuggeru; v rámci jednoho snímku idempotentní */
    dbg_disassembled_frame_init ( );

    /* titulek nese i ID kvůli stávajícím překladům (část od "##" ui_window_begin() zahodí) */
    const st_UI_WINDOW_SPEC win_spec = { _ ( "CPU Registers###cpu_window" ), "cpu_window", CPU_WINDOW_HINT_W, CPU_WINDOW_HINT_H, 0.0f, 0.0f,
                                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_TOOL };
    if ( ui_window_begin ( &win_spec, p_open ) ) {
        const bool do_close = ui_window_escape_pressed ( );

        /* veškerý obsah: příznaky F, registry, čítače */
        dbg_cpu_panel_render ( );

        if ( do_close ) *p_open = false;
    };
    ui_window_end ( );
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
