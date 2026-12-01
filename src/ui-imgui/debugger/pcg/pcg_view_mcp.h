/**
 * @file   pcg_view_mcp.h
 * @brief  Vrstva těla okna PCG Editor, která vykoná volání MCP (stav okna, volby, akce).
 *
 * Lepidlo okna (`pcg_window.cpp`) ji volá z háčku dispatch MCP na vlákně UI, mezi snímky
 * ImGui. Vrstva převede volání (`mcp_pcg_window.h`) na tytéž funkce těla, které volají
 * tlačítka a klávesy okna, takže undo, příznaky neuložených změn, režimy Live / Project
 * a zápis do stroje se chovají stejně jako v okně. Modály ani souborové dialogy neotevírá;
 * chyby vrací volajícímu, zprávy stavového řádku okno ukáže stejně jako po kliknutí.
 *
 * Soubor `.cpp` se překládá jen pod `#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)`
 * (jako ostatní soubory těla).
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

#ifndef PCG_VIEW_MCP_H
#define PCG_VIEW_MCP_H

#include <stdbool.h>

#include "emulator/mcp/mcp_pcg_window.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vykoná volání MCP nad stavem těla okna.
 *
 * Postup: srovná volby a rozvržení (pv_arr_sync()), snímek = pv_effective_snap(@p live).
 * - `GET`: vyplní `state`, výsledek MCP_PCG_WIN_OK.
 * - `SET` a `ACTION`: otevřený dialog okna = MCP_PCG_WIN_DIALOG_OPEN (`detail_code` = dialog);
 *   tah na plátně = MCP_PCG_WIN_CANVAS_BUSY (u `SET` jen s volbami mimo `open` a `focus`).
 * - `SET`: nejdřív ověří všechny vstupy (rozvržení jde sestavit, obdélník archu leží v novém
 *   archu, obdélník mapy v 40 x 25, Freeze mimo režim Project, sprite existuje), teprve pak
 *   aplikuje v pořadí rozvržení, výběr archu, výběr mapy, volby, Freeze, aktivní sprite,
 *   `focus`, `open`. Chyba = nic se nezmění.
 * - `ACTION`: výběr z parametrů akce (ověřený jako u `SET`), brána historie (akce, která by
 *   v režimu Live zapsala do stroje, a `write_to_machine` vrátí při `hist_in_past`
 *   MCP_PCG_WIN_HISTORY_PAST a nic nezapíše), pak funkce těla akce. Úspěšná akce na zavřeném
 *   okně okno otevře (`*open_req` = 1, `out.opened`).
 * Nakonec vyplní `state` (i při chybě, `state_valid`).
 *
 * @param call   Volání; nesmí být NULL. Vstupní pole se nemění, výstupní se přepíšou.
 * @param live   Snímek stroje od lepidla (při Freeze poslední nezmrazený); nesmí být NULL.
 * @param window_open Okno je teď otevřené.
 * @param[out] open_req -1 beze změny, 0 okno zavřít, 1 okno otevřít (nastaví lepidlo); nesmí být NULL.
 * @pre Vlákno UI, mimo snímek ImGui. Funkce **nevolá ImGui** (funguje i bez kontextu ImGui).
 * @post Zápisy do stroje (jen přes pcg_window_write_chars() a pcg_window_write_palette())
 *       a breakpointy (pcg_window_break_on_write()) skončily, než funkce vrátí.
 */
void pcg_view_mcp_run(st_MCP_PCG_WIN_CALL *call, const st_PCG_SNAPSHOT *live, bool window_open, int *open_req);

#ifdef __cplusplus
}
#endif

#endif /* PCG_VIEW_MCP_H */
