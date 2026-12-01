/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file pcg_window.h
 * @brief Okno PCG Editor (prohlížeč a editor znaků PCG MZ-1500) - vstupní body volané ze společných souborů UI.
 *
 * Funkce existují ve všech binárkách; mimo MZ-1500 (a v sestavě bez debuggeru) mají
 * prázdná těla. Na MZ-1500 lepidlo (`pcg_window.cpp`) jednou za snímek UI naplní snímek
 * stavu stroje a předá ho tělu okna (`pcg_view_ui.cpp`).
 *
 * Viditelnost okna drží `g_gui->showPcgEditorWindow`; neukládá se. Volby okna se ukládají
 * do INI sekce [PCG_EDITOR_UI] (imgui_pcg_window_cfg_init()).
 *
 * Zápis znaků a palety z okna do stroje jde jen přes pcg_window_write_chars()
 * a pcg_window_write_palette() (fronta příkazů debuggeru, vlákno emulace mezi instrukcemi).
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#ifndef PCG_WINDOW_H
#define PCG_WINDOW_H

#include <stdbool.h>
#include <stdint.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Nakreslí okno PCG Editor; mimo MZ-1500 nic nedělá.
 *
 * Při zavření okna (křížek, Esc) uvolní texturu archu.
 *
 * @param p_open Příznak otevření (typicky `&g_gui->showPcgEditorWindow`); nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui, *p_open == true.
 */
void pcg_window_render(bool *p_open);

/**
 * @brief Otevře okno, vybere znak, zajistí jeho viditelnost v archu a při příštím kreslení
 *        přenese okno do popředí s fokusem; mimo MZ-1500 nic nedělá.
 * @param code Kód znaku 0 až 1023 (větší se ořízne).
 * @post Na MZ-1500 `g_gui->showPcgEditorWindow == true`.
 */
void pcg_window_focus_char(unsigned code);

/**
 * @brief Zaregistruje modul konfigurace [PCG_EDITOR_UI] s volbami okna; mimo MZ-1500 nic nedělá.
 *
 * Volá se jednou při startu UI (i v bezhlavém režimu, aby uložení INI sekci nepřepsalo).
 * Opakované volání nic nedělá. V sestavě se serverem MCP navíc zaregistruje háček okna
 * v dispatch MCP (mcp_dispatch_set_pcg_window_hook()), přes který příkazy `pcg_window_*`
 * ovládají okno; bez okna emulátoru háček vrací chybu.
 *
 * @pre g_cfgmain existuje; UI vlákno.
 */
void imgui_pcg_window_cfg_init(void);

/** @brief Výsledek pcg_window_break_on_write(). */
typedef enum en_PCG_BP_RESULT {
    PCG_BP_RESULT_FAILED = 0, /**< breakpoint nevznikl (chyba fronty debuggeru, mimo MZ-1500, bez debuggeru) */
    PCG_BP_RESULT_CREATED,    /**< vznikl nový breakpoint */
    PCG_BP_RESULT_EXISTS      /**< stejný breakpoint už existuje (pcg_bp_param_same()), nový nevznikl */
} en_PCG_BP_RESULT;

/**
 * @brief Vytvoří breakpoint zápisu procesoru (MEM_W) podle popisu z okna PCG Editor, pokud stejný ještě neexistuje.
 *
 * Nejdřív hledá v breakpointech debuggeru stejný breakpoint (pcg_bp_param_find_same(): typ
 * MEM_W, zóna, adresa, konec rozsahu nebo maska); když ho najde, nový nevytváří. Jinak popis
 * (mz1500_pcg_screen_bp_char(), mz1500_pcg_screen_bp_cell()) převede na parametry debuggeru
 * (pcg_bp_param_from_spec()): rozsah (BP_MATCH_RANGE) nebo maska (BP_MATCH_MASK), zóna PCG
 * nebo VRAM_FB; jméno breakpointu se nenastavuje (debugger dá automatické). Vytvoření jde
 * frontou příkazů debuggeru (dbg_ui_bp_create_with_init(); při volání z MCP týž příkaz
 * DBGAPI_CMD_BP_CREATE_WITH_INIT s původem DBGAPI_CMD_ORIGIN_MCP) a čeká na její zpracování
 * vláknem emulace (s časovým limitem); stav stroje se nemění. Seznam breakpointů se čte
 * bez zámku jako v okně Breakpoints (mění ho jen zpracování fronty příkazů, na které UI
 * vlákno čeká). Mimo MZ-1500 a bez debuggeru vrací @ref PCG_BP_RESULT_FAILED.
 *
 * @param spec   Popis breakpointu; nesmí být NULL.
 * @param[out] out_id ID nového (CREATED) nebo nalezeného (EXISTS) breakpointu, jinak -1; smí být NULL.
 * @return Výsledek (@ref en_PCG_BP_RESULT).
 * @pre UI vlákno.
 */
en_PCG_BP_RESULT pcg_window_break_on_write(const st_PCG_BP_SPEC *spec, int *out_id);

/**
 * @brief Limit čekání zápisu z okna na vyzvednutí příkazu vláknem emulace (ms).
 *
 * Stejná hodnota jako u zápisu Memory Browseru: v pauze se fronta obslouží hned, za běhu na
 * konci snímku (asi 20 ms při 100 %). Hodnota je zvolená úvahou, ne měřením [neověřeno].
 */
#define PCG_WINDOW_WRITE_TIMEOUT_MS 1000

/**
 * @brief Zapíše znaky do rovin PCG stroje jedním příkazem fronty (DBGAPI_CMD_REGIONS_WRITE_MULTI).
 *
 * Množina se rozloží na úseky po sobě jdoucích kódů (mz1500_pcg_edit_set_runs()); každý úsek
 * dá tři položky (rovina p: region roviny p, offset `first * 8`, data `plane[p] + first * 8`,
 * délka `count * 8`). Příkaz má `refresh_screen`, obraz emulátoru se tedy po zápisu překreslí
 * (zápis regionu sám překreslení nevyvolá). Vlákno emulace zapíše celou dávku v jednom bodě
 * mezi instrukcemi, nebo nic. Při jiné generaci rozložení regionů (DBGAPI_REGIONS_ERR_STALE)
 * se ID jednou znovu vyhledají a příkaz se zopakuje. Zápis jde do RAM Write Logu jako zápis
 * debuggeru a breakpointy zápisu nespouští; při nahrávání replay se uloží jako událost
 * `regions_write_multi`. Původ příkazu je DBGAPI_CMD_ORIGIN_USER, při volání z MCP
 * DBGAPI_CMD_ORIGIN_MCP. Mimo MZ-1500 a bez debuggeru vrací false.
 *
 * @param plane Roviny se zdrojovými bajty (modrá, červená, zelená); nesmí být NULL. Musí platit
 *              do návratu (příkaz z nich čte ve vlákně emulace).
 * @param chars Znaky k zápisu; nesmí být NULL. Prázdná množina = true bez příkazu.
 * @return true = všechny bajty zapsané; false = regiony nenalezené, fronta plná, časový limit
 *         @ref PCG_WINDOW_WRITE_TIMEOUT_MS na vyzvednutí, ukončování emulátoru, chyba obsluhy.
 * @pre UI vlákno; blokuje do zpracování příkazu (v pauze hned, za běhu do konce snímku).
 */
bool pcg_window_write_chars(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_SET *chars);

/**
 * @brief Zapíše paletu do stroje osmi zápisy na port 0F1h (DBGAPI_CMD_IO_WRITE).
 *
 * Hodnota zápisu i je `(i << 4) | (palette[i] & 7)` (bity 6-4 položka, bity 2-0 barva).
 * Skončí u prvního neúspěchu (předchozí položky už zapsané zůstanou). Původ příkazů jako
 * u pcg_window_write_chars() (USER, při volání z MCP MCP). Za běhu stojí každý
 * zápis jedno čekání na konec snímku. Mimo MZ-1500 a bez debuggeru vrací false.
 *
 * @param palette Barvy položek 0 až 7; nesmí být NULL.
 * @return true = všech osm zápisů proběhlo.
 * @pre UI vlákno; blokuje do zpracování příkazů.
 */
bool pcg_window_write_palette(const uint8_t palette[8]);

#ifdef __cplusplus
}
#endif

#endif /* PCG_WINDOW_H */
