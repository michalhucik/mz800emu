/**
 * @file   dbg_stack_panel.h
 * @brief  Společný stav a obsah oken zásobníku: Stack Monitor, Stack Regions a Stack History.
 *
 * Tři samostatná okna se dívají na jeden stav (g_stack v dbg_stack_panel.cpp):
 *
 * - Stack Monitor (stack_window.cpp): nabídka View, pruh souhrnu (SP, Depth,
 *   výběr regionu, varování "stack creep"), lišta (History, Center SP,
 *   Breakpoint at SP-256, Reset Watermark), posuvník pozice SP a tabulka 40
 *   řádků paměti kolem SP, dole sekce SP history (graf a řádky údajů).
 *   Obsah kreslí dbg_stack_panel_render().
 * - Stack Regions (stack_regions_window.cpp): tabulka regionů. Data, výběr,
 *   modály Add region a Edit region a graf Trend dává tento modul.
 * - Stack History (stack_history_window.cpp): graf historie SP přes celé okno.
 *   Graf a řádky údajů dává tento modul.
 *
 * Data se čtou přes dbgapi (helpery dbg_ui_stack_*() v dbgapi_helpers.h)
 * jen při taktu obnovy debuggeru (g_dbg_ui.refresh.should_refresh, 100 ms);
 * mezi takty okna kreslí z kopie. Region se vybírá podle jména (jméno je
 * v jádře jedinečné), ne podle indexu: jádro po smazání regionu posune
 * regiony za ním.
 *
 * Modály (Add region, Edit region) a hlášení o selhání příkazu patří oknu,
 * ze kterého si o ně uživatel řekl; kreslí je dbg_stack_panel_render_modals()
 * volaná z každého z oken se jménem okna (en_DBG_STACK_OWNER).
 *
 * @par Vlákna
 * Jen UI vlákno, uvnitř snímku ImGui.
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
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef DBG_STACK_PANEL_H
#define DBG_STACK_PANEL_H

#include <stdint.h>
#include <stdbool.h>

#include "emulator/debugger/dbgapi_cmdrq.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Okno zásobníku, které kreslí modál nebo hlášení (vlastník žádosti). */
typedef enum {
    DBG_STACK_OWNER_MONITOR = 1, /**< Stack Monitor. */
    DBG_STACK_OWNER_REGIONS = 2, /**< Stack Regions. */
    DBG_STACK_OWNER_HISTORY = 3  /**< Stack History. */
} en_DBG_STACK_OWNER;

/**
 * @brief Obsah okna Stack Monitor (nabídka, pruh souhrnu, lišta, tabulka, sekce SP history, modály).
 *
 * Obnoví data při taktu obnovy (výpis paměti kolem SP, regiony, historie)
 * a nakreslí obsah do právě otevřeného okna.
 *
 * @pre UI vlákno, uvnitř okna otevřeného s ImGuiWindowFlags_MenuBar (ui_window_begin()).
 */
void dbg_stack_panel_render(void);

/**
 * @brief Zaregistruje sekci [STACK_PANEL] v INI (pozice řádku SP, viditelnost oken Stack Regions a Stack History).
 *
 * Klíče: lock_sp_center (jen čtení starého klíče: 1 = řádek SP uprostřed),
 * sp_lines_above (řádek SP v tabulce, 1 až 39; hodnota 0 ze starší verze
 * se čte jako 1), show_regions_window, show_history_window. Idempotentní.
 *
 * @pre g_cfgmain inicializován.
 */
void dbg_stack_panel_cfg_init(void);

/**
 * @brief Obnoví seznam regionů a historii SP (jednou za snímek, ať ji volá kterékoli okno).
 *
 * Při taktu obnovy čte regiony a stav záznamu historie s historií (stav
 * záznamu se převezme z jádra pokaždé, přepnout ho mohl i jiný klient, např.
 * MCP); mimo takt jen regiony, dokud kopie není platná (první snímek, po
 * přidání nebo smazání), a stav záznamu, dokud nebyl jednou přečten. Po
 * obnově zruší výběr regionu, který už v seznamu není.
 *
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void dbg_stack_panel_frame_refresh(void);

/**
 * @brief Počet regionů v kopii.
 * @return 0 až DBGAPI_STACK_REGIONS_MAX; 0, dokud kopie není platná.
 */
int dbg_stack_panel_regions_count(void);

/**
 * @brief Region z kopie.
 * @param idx Index 0 až count - 1.
 * @return Ukazatel do kopie (platí do příští obnovy), nebo NULL mimo rozsah.
 */
const st_DBGAPI_STACK_REGION_INFO *dbg_stack_panel_get_region(int idx);

/**
 * @brief SP z poslední obnovy seznamu regionů (pro sloupec SP %).
 * @return SP, 0 dokud kopie není platná.
 */
uint16_t dbg_stack_panel_sp_now(void);

/**
 * @brief Index vybraného regionu v kopii.
 * @return Index, nebo -1 (žádný vybraný nebo vybraný v kopii není).
 */
int dbg_stack_panel_get_selected(void);

/**
 * @brief Vybere region podle indexu v kopii (výběr si pamatuje jeho jméno).
 * @param idx Index, nebo -1 = žádný.
 */
void dbg_stack_panel_set_selected(int idx);

/**
 * @brief Jméno vybraného regionu.
 * @return Jméno; prázdný řetězec = žádný výběr. Ukazatel do stavu modulu.
 */
const char *dbg_stack_panel_selected_name(void);

/**
 * @brief Požádá o modál Add region nad oknem @p owner (předvyplní jméno, Base = SP, Limit = Base - 256).
 *
 * Je-li SP 0xFFFF (hodnota Z80 po resetu) nebo SP ještě neznámý, předvyplní
 * Base 0x10F0 a modál to řekne. Jméno je "region_N" s nejmenším volným N
 * (dbg_stack_region_suggest_name()). Když se rozsah od SP překrývá s
 * existujícím regionem, předvyplní volný rozsah pod nejnižším nebo nad
 * nejvyšším regionem (dbg_stack_region_suggest()) a modál to řekne; když
 * volný rozsah není, je chyba překryvu v patičce už od otevření.
 *
 * @param owner Okno, nad kterým se modál otevře (to ho kreslí v dbg_stack_panel_render_modals()).
 */
void dbg_stack_panel_request_add_modal(en_DBG_STACK_OWNER owner);

/**
 * @brief Požádá o modál Edit region nad oknem @p owner, předvyplněný z kopie regionu.
 * @param owner Okno, nad kterým se modál otevře.
 * @param idx   Index regionu v kopii; mimo rozsah nic.
 */
void dbg_stack_panel_request_edit_modal(en_DBG_STACK_OWNER owner, int idx);

/**
 * @brief Vynuluje Min a čítače Push a Pop regionu (bez dotazu).
 *
 * Při selhání příkazu ukáže hlášení nad oknem @p owner.
 *
 * @param owner Okno pro případné hlášení.
 * @param idx   Index regionu v kopii; mimo rozsah nic.
 */
void dbg_stack_panel_reset_region(en_DBG_STACK_OWNER owner, int idx);

/**
 * @brief Smaže region podle jména (index se zjistí z kopie těsně před příkazem).
 *
 * Dotaz klade volající. Byl-li region vybraný, výběr se zruší. Při selhání
 * příkazu ukáže hlášení nad oknem @p owner.
 *
 * @param owner Okno pro případné hlášení.
 * @param name  Jméno regionu.
 * @return true = smazáno; false = region v kopii není nebo příkaz selhal.
 */
bool dbg_stack_panel_remove_region(en_DBG_STACK_OWNER owner, const char *name);

/**
 * @brief Malý graf Trend regionu: posledních nejvýš DBG_STACK_TREND_MAX vzorků historie SP v rozsahu regionu.
 *
 * Bez záznamu historie nebo bez vzorků v regionu kreslí "-" vedlejší barvou.
 * Bublina řekne, kolik vzorků historie do regionu padne a kolik graf ukazuje.
 *
 * @param region_idx Index regionu v kopii.
 * @param width      Šířka grafu v pixelech.
 * @param height     Výška grafu v pixelech.
 * @pre Uvnitř buňky tabulky.
 */
void dbg_stack_panel_render_region_trend(int region_idx, float width, float height);

/**
 * @brief Graf historie SP do plochy dané velikosti (vlastní kresba).
 *
 * Nahoře pruh značek změn (PUSH, POP, jiná změna; volba Show events), pod
 * ním lomená čára SP v rámečku. Bublina nad grafem ukazuje vzorek pod
 * ukazatelem, klik vzorek vybere, druhý klik na tentýž výběr zruší.
 *
 * @param width  Šířka v pixelech (nejméně 46 logických px).
 * @param height Výška v pixelech (nejméně 17 logických px).
 * @pre Záznam historie je zapnutý a kopie má vzorky (jinak nic nekreslí).
 */
void dbg_stack_panel_render_history_plot(float width, float height);

/**
 * @brief Řádky údajů ke grafu historie (malé písmo, vedlejší barva).
 *
 * Ve Stack Monitoru (@p in_monitor): počet vzorků s prvním a posledním SP,
 * sklon (varování "stack creep" je v kartě souhrnu), vybraný vzorek s tlačítkem Clear
 * a zaškrtávátko Show events. V okně Stack History jen první a poslední SP
 * a vybraný vzorek: počet vzorků a sklon jsou tam ve stavovém řádku a Show
 * events v liště.
 *
 * @param id_suffix  Přípona ID prvků (jedinečná pro okno, např. "mon", "win").
 * @param in_monitor true = podoba pro Stack Monitor.
 * @pre Záznam historie je zapnutý a kopie má vzorky (jinak nic nekreslí).
 */
void dbg_stack_panel_render_history_info(const char *id_suffix, bool in_monitor);

/**
 * @brief Je záznam historie SP zapnutý (kopie stavu jádra)?
 * @return true = zapnutý.
 */
bool dbg_stack_panel_history_enabled(void);

/**
 * @brief Zapne nebo vypne záznam historie SP (vypnutí smaže vzorky).
 *
 * Při selhání příkazu stav zůstane a nad oknem @p owner se ukáže hlášení.
 *
 * @param owner  Okno pro případné hlášení.
 * @param enable true = zapnout.
 */
void dbg_stack_panel_set_history_enabled(en_DBG_STACK_OWNER owner, bool enable);

/**
 * @brief Počet vzorků v kopii historie SP.
 * @return Počet (0 bez záznamu).
 */
uint32_t dbg_stack_panel_history_count(void);

/**
 * @brief Sklon SP z poslední obnovy historie (lineární regrese, SP na takt) a varování "stack creep".
 * @param[out] creep true = SP v posledních vzorcích klesá rychleji než práh (smí být NULL).
 * @return Sklon; 0 bez dat.
 */
float dbg_stack_panel_history_slope(bool *creep);

/**
 * @brief Volba Show events (značky změn SP nad grafem), společná pro obě okna s grafem.
 * @return Ukazatel na volbu (platí po celou dobu běhu).
 */
bool *dbg_stack_panel_show_events(void);

/**
 * @brief Modály Add region a Edit region a hlášení o selhání příkazu, které patří oknu @p owner.
 *
 * Volá se každý snímek z každého okna zásobníku, na úrovni okna a vždy na
 * stejné úrovni zásobníku ID. Modál leží na středu okna, ze kterého se
 * volá. Enter potvrdí, Esc zavře; klávesa, která modál zavřela, okno pod ním
 * nedostane.
 *
 * @param owner Okno, které volá.
 */
void dbg_stack_panel_render_modals(en_DBG_STACK_OWNER owner);

/**
 * @brief Před ImGui::Begin okna zásobníku: vyřídí žádost o přenesení okna do popředí.
 *
 * Je-li *pending, zavolá ImGui::SetNextWindowFocus() a žádost smaže.
 *
 * @param pending Příznak žádosti okna (statická proměnná okna).
 * @return Původní hodnota žádosti (předá se dbg_stack_window_focus_raise()).
 */
bool dbg_stack_window_focus_begin(bool *pending);

/**
 * @brief Po otevření okna zásobníku: zvedne okno systému, leží-li okno ve vlastním viewportu.
 *
 * ImGui::SetNextWindowFocus() mění jen pořadí oken ImGui; okno ve vlastním
 * okně systému (multi-viewport) by zůstalo pod ostatními. Proto se tu volá
 * Platform_SetWindowFocus() (v backendu SDL_RaiseWindow()).
 *
 * @param was_pending Návratová hodnota dbg_stack_window_focus_begin() z téhož snímku.
 * @pre Uvnitř okna, hned po jeho otevření.
 */
void dbg_stack_window_focus_raise(bool was_pending);

/* ========================================================================= */
/*  Testy a prohlídka oken                                                   */
/* ========================================================================= */

/**
 * @brief [test] Vrátí stav modulu do výchozího (jako po startu aplikace, bez INI).
 * @post Kopie dat neplatné, výběr zrušený, obnova z jádra zapnutá, záznam historie se při prvním snímku převezme z jádra.
 */
void dbg_stack_panel_test_reset(void);

/**
 * @brief [test, prohlídka] Vloží data místo obnovy z jádra a obnovu vypne.
 *
 * @param regions    Seznam regionů (SP pro sloupec SP % v regions->sp_now); NULL = prázdný.
 * @param samples    Vzorky historie od nejstaršího; NULL = žádné.
 * @param n_samples  Počet vzorků (nejvýš DBGAPI_STACK_HISTORY_MAX).
 * @param history_on Stav záznamu historie.
 * @param dump       Výpis kolem SP jako z DBGAPI_CMD_STACK_DUMP (addr, sp_now, sp_odd, buf s 80 bajty, decode_buf se 40
 *                   záznamy nebo NULL); NULL = výpis neplatný.
 * @post Do dbg_stack_panel_test_reset() se jádro na data nedotazuje (příkazy, např. přidání, se posílají dál).
 */
void dbg_stack_panel_test_inject(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *regions, const st_DBGAPI_STACK_HISTORY_SAMPLE *samples,
                                 uint32_t n_samples, bool history_on, const st_DBGAPI_STACK_DUMP_PARAM *dump);

/**
 * @brief [test] Řádek SP v tabulce (počet řádků nad SP).
 * @return 1 až 39.
 */
int dbg_stack_panel_test_sp_row(void);

/**
 * @brief [test] Text naposledy ukázaného hlášení o selhání příkazu.
 * @return Text; prázdný = žádné hlášení od dbg_stack_panel_test_reset().
 */
const char *dbg_stack_panel_test_message(void);

/**
 * @brief [test] Text chyby otevřeného modálu Add region / Edit region.
 * @return Text; prázdný = bez chyby.
 */
const char *dbg_stack_panel_test_form_error(void);

/**
 * @brief [test] Je slovo na řádku tabulky právě zvýrazněné jako změněné?
 * @param row Řádek 0 až 39.
 * @return true = jantarové.
 */
bool dbg_stack_panel_test_word_lit(int row);

#ifdef __cplusplus
}
#endif

#endif /* DBG_STACK_PANEL_H */
