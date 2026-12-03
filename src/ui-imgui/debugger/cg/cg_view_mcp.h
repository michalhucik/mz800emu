/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_view_mcp.h
 * @brief Vrstva těla okna Character Generator pro nástroje MCP: vykoná volání
 *        @ref st_MCP_CG_CALL nad snímkem stavu stroje.
 *
 * Nástroje stavu (`SOURCE_INFO`, `CHARS_READ`, `SHEET`, `SCREEN_MAP`) počítají nad čerstvým
 * snímkem stejnými čistými moduly jako okno (cg_glyph, cg_screen, cg_query); okno ani jeho volby
 * nemění a ImGui nevolají, takže fungují i bez okna emulátoru a bez kontextu ImGui.
 *
 * @par Vlákna
 * Volá se jen na vlákně UI (úloha cfgmain_ui_call() mimo snímek ImGui, v testech přímo).
 */

#ifndef CG_VIEW_MCP_H
#define CG_VIEW_MCP_H

#include <stdbool.h>

#include "cg_view_ui.h"
#include "emulator/mcp/mcp_cg.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vykoná volání MCP nad tělem okna.
 *
 * Nástroje stavu: zdroj @ref MCP_CG_SRC_AUTO = `fresh->scr.gen_source` (když je -1: CG-RAM na
 * MZ-800, jinak CG-ROM); zdroj bez `present` = @ref MCP_CG_SOURCE_ABSENT (`detail` = jméno,
 * `detail2` = jména zdrojů s `present` oddělená ", "), bez `available` =
 * @ref MCP_CG_SOURCE_UNAVAILABLE (`detail_code` en_MCP_CG_UNAVAIL). Mapa obrazovky zdroj nebere
 * a vrací OK i bez textu na obrazovce (`screen_out.available == false`, obraz se neskládá).
 *
 * Nástroje okna pracují se stavem těla a snímkem `live`: `WIN_GET` vyplní `state` (i se zavřeným
 * oknem); `WIN_SET` a `WIN_ACTION` nejdřív odmítnou otevřený dialog okna (@ref MCP_CG_DIALOG_OPEN,
 * `detail` = jméno) a tah na plátně (@ref MCP_CG_CANVAS_BUSY), pak uloží stav okna (volby,
 * zmrazení, výběr, kurzor buňky mapy, zprávu stavového řádku). `WIN_SET` se zdrojem, který stroj
 * nemá, vrátí @ref MCP_CG_SOURCE_ABSENT stejně jako nástroje stavu; jinak nastaví volby a výběr
 * (kontrola proti archu podle voleb po volání, ze snímku obnoveného cg_view_mcp_set_refill(): @ref MCP_CG_SEL_OUT, @ref MCP_CG_RANGE_OUT
 * s `info.sets`, `per_set`, `first_code`; stejná barva bodu a pozadí @ref MCP_CG_SAME_COLORS);
 * uvolnění zmrazení platí před obnovou snímku, zmrazení až po kontrole výběru (zmrazí se snímek
 * podle nových voleb). `WIN_ACTION` nastaví výběr z volání, akci, která
 * zapisuje do stroje, při `hist_in_past` odmítne (@ref MCP_CG_HISTORY_PAST) a vykoná ji funkcemi
 * okna cv_act_*() (export, Save as ROM a Save characters zapíšou soubor; existující cíl jen
 * s `act.force`). Při chybě se stav okna vrátí do uloženého (u `WIN_SET` i snímek `live`, viz
 * cg_view_mcp_set_refill()), `state` zůstane nulový a `open_req` -1; při úspěchu
 * akce na zavřeném okně `open_req` 1 a `act_out.opened`. Zápisy jdou cestou okna
 * (cg_window_write(), původ určuje lepidlo).
 *
 * @param call   Volání; nesmí být NULL. Vyplní se `result`, podrobnosti a výstupy operace;
 *               `rgba` alokuje funkce malloc() (uvolní dispatch).
 * @param live   Snímek, ze kterého okno kreslí (nástroje okna); smí být NULL pro nástroje stavu.
 * @param fresh  Čerstvý snímek stavu stroje se surovým zdrojem podle `call->src`; nesmí být NULL.
 * @param window_open Okno je otevřené.
 * @param[out] open_req -1 beze změny okna, 0 zavřít, 1 otevřít; nesmí být NULL.
 * @pre Vlákno UI. Funkce nevolá ImGui.
 * @post `call->rgba` je NULL, nebo obraz `rgba_w * rgba_h` bodů; při chybě vždy NULL.
 */
void cg_view_mcp_run(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *live, const st_CG_SNAPSHOT *fresh, bool window_open, int *open_req);

/**
 * @brief Nastaví obnovu snímku okna pro `WIN_SET`, které mění zdroj, region nebo zmrazení.
 *
 * cg_view_mcp_run() s `WIN_SET` ji zavolá s `undo == false` po nastavení voleb a po uvolnění
 * zmrazení (zmrazení z volání platí až po obnově a kontrole výběru), aby se výběr kontroloval
 * a stav počítal z rozvržení nového zdroje (snímek `live` se obnoví v místě). Po chybě vrátí
 * volby i zmrazení a zavolá ji s `undo == true`: funkce vrátí snímek `live` do stavu před obnovou
 * (chybné volání okno nezmění). Bez funkce (NULL, výchozí) zůstane snímek, jak ho předal volající.
 *
 * @param fn Funkce: `undo == false` = naplní snímek `live` podle současných voleb okna (při
 *           zmrazení nic) a před první obnovou v témže volání si uloží jeho kopii; `undo == true` =
 *           vrátí uloženou kopii (bez obnovy nic). NULL = žádná.
 * @pre Vlákno UI. Lepidlo okna ji nastaví jen po dobu svého volání cg_view_mcp_run() a kopii po
 *      něm uvolní.
 */
void cg_view_mcp_set_refill(void (*fn)(bool undo));

#ifdef __cplusplus
}
#endif

#endif /* CG_VIEW_MCP_H */
