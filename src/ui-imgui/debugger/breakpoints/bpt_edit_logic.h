/**
 * @file   bpt_edit_logic.h
 * @brief  Logika editoru breakpointu bez kreslení: kontrola pracovní kopie, požadavek pro dbgapi, jméno, zavření.
 *
 * Čisté funkce nad pracovní kopií BptEditPanelState. Nekreslí, nevolají
 * frontu dbgapi a nečtou stav emulátoru, takže je lze zkoušet bez okna.
 * Chybové texty vracejí jako anglický zdrojový text (značka N_());
 * překládá je až volající při kreslení.
 *
 * @par Vlákna
 * Bez omezení (funkce nemají vlastní stav); editor je volá z UI vlákna.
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

#ifndef BPT_EDIT_LOGIC_H
#define BPT_EDIT_LOGIC_H

#include <stddef.h>

#include "bpt_state.h"
#include "emulator/debugger/dbgapi_cmdrq.h"

/** @brief Záložky editoru breakpointu v pořadí, v jakém leží v liště. */
typedef enum {
    BPT_EDIT_TAB_TRIGGER = 0, /**< "Trigger": typ a co breakpoint spouští. */
    BPT_EDIT_TAB_CONDITION,   /**< "Condition": podmínka, hrana, počty průchodů. */
    BPT_EDIT_TAB_ACTION,      /**< "Action": režim a text akce. */
    BPT_EDIT_TAB_NAME,        /**< "Name and group": skupina, jméno, barvy. */
    BPT_EDIT_TAB_COUNT        /**< Počet záložek. */
} en_BPT_EDIT_TAB;

/**
 * @brief První neplatné pole pracovní kopie.
 *
 * Invariant: `message` je NULL právě tehdy, když je pracovní kopie platná.
 */
typedef struct {
    en_BPT_EDIT_TAB tab; /**< Záložka, na které neplatné pole leží (u skupiny BPT_EDIT_TAB_NAME). */
    const char *message; /**< Anglický zdrojový text chyby (překládá volající přes _()); NULL = bez chyby. */
} st_BPT_EDIT_ERROR;

/**
 * @brief Paměť pro řetězce požadavku, které se skládají až při uložení.
 *
 * Ukazatele ve st_DBGAPI_BP_UPDATE_PARAM míří sem a do pracovní kopie;
 * obojí musí žít do návratu z příkazu dbgapi.
 */
typedef struct {
    char event_name[BPT_EDIT_EVENT_NAME_LEN + 16]; /**< Jméno události s parametrem ("gdg:raster:100"). */
    char action[BPT_EDIT_ACTION_BUFLEN];           /**< Vygenerovaná akce režimu Log only. */
} st_BPT_EDIT_REQUEST_BUF;

/**
 * @brief Zkontroluje pracovní kopii a vrátí první neplatné pole.
 *
 * Pořadí kontroly: záložka Trigger (pole podle typu), pak jméno. U skupiny
 * se kontroluje jen jméno.
 *
 * @param ep       Pracovní kopie; nesmí být NULL.
 * @param[out] err První chyba; smí být NULL. Při platné kopii má `message` NULL.
 * @return true = pracovní kopii lze uložit.
 */
bool bpt_edit_validate(const BptEditPanelState *ep, st_BPT_EDIT_ERROR *err);

/**
 * @brief Má záložka neplatné pole?
 *
 * Na rozdíl od bpt_edit_validate() neposuzuje jen první chybu: značku
 * chyby dostane každá záložka, která neplatné pole má.
 *
 * @param ep  Pracovní kopie breakpointu; nesmí být NULL.
 * @param tab Záložka.
 * @return true = záložka má aspoň jedno neplatné pole (včetně chyby rozboru podmínky a akce z posledního OK).
 */
bool bpt_edit_tab_has_error(const BptEditPanelState *ep, en_BPT_EDIT_TAB tab);

/**
 * @brief Adresa, kterou editor pošle jádru.
 * @param ep Pracovní kopie breakpointu; nesmí být NULL.
 * @return U typů PC_EXEC, MEM_R a MEM_W pole Address; u ostatních typů 0 (jádro adresu u nich nepoužívá).
 */
unsigned bpt_edit_request_addr(const BptEditPanelState *ep);

/**
 * @brief Automatické jméno ve tvaru, jaký vytvoří jádro.
 *
 * Jádro jméno skládá z adresy breakpointu bez ohledu na typ
 * (breakpoints_set_auto_name(): "Addr: 0x%04X").
 *
 * @param ep      Pracovní kopie breakpointu; nesmí být NULL.
 * @param[out] buf Výstup, vždy ukončený nulou.
 * @param size    Velikost bufferu (> 0).
 */
void bpt_edit_auto_name(const BptEditPanelState *ep, char *buf, size_t size);

/**
 * @brief Jméno, které breakpoint po uložení ponese.
 * @param ep      Pracovní kopie breakpointu; nesmí být NULL.
 * @param[out] buf Automatické jméno (bpt_edit_auto_name()), nebo jméno zadané uživatelem.
 * @param size    Velikost bufferu (> 0).
 */
void bpt_edit_effective_name(const BptEditPanelState *ep, char *buf, size_t size);

/**
 * @brief Pozná režim akce z jejího textu.
 * @param action Text akce; NULL nebo jen mezery = STOP.
 * @return LOG_ONLY pro jednořádkové `log "..."; continue`, jinak CUSTOM.
 */
BptActionMode bpt_edit_detect_action_mode(const char *action);

/**
 * @brief Složí akci režimu Log only: `log "BP <jméno>"; continue`.
 * @param[out] buf Výstup, vždy ukončený nulou.
 * @param buflen  Velikost bufferu (> 0).
 * @param bp_name Jméno breakpointu; NULL nebo prázdné = "?".
 */
void bpt_edit_generate_log_action(char *buf, size_t buflen, const char *bp_name);

/**
 * @brief Naplní požadavek na zápis breakpointu z pracovní kopie.
 *
 * Vyplní všechna pole a masku `update_mask`; `p->id` nechává na volajícím
 * (-1 pro nový breakpoint). Hodnoty polí, která současný typ neukazuje, se
 * zapisují také (přepnutí typu tam a zpět nic nesmaže). Konec rozsahu
 * adres se posílá u typů PC_EXEC, MEM_R a MEM_W v režimu RANGE; jinak je
 * roven adrese.
 *
 * @param ep       Pracovní kopie breakpointu; nesmí být NULL.
 * @param[out] p   Požadavek; nesmí být NULL.
 * @param[out] buf Paměť pro složené řetězce; nesmí být NULL a musí žít stejně dlouho jako @p p.
 * @pre bpt_edit_validate() vrátila true.
 */
void bpt_edit_build_request(const BptEditPanelState *ep, st_DBGAPI_BP_UPDATE_PARAM *p, st_BPT_EDIT_REQUEST_BUF *buf);

/**
 * @brief Má se editor po stisku OK zavřít?
 * @param applied      Příkaz dbgapi se provedl (false = vypršení času nebo jiná chyba příkazu).
 * @param expr_error   Podmínka má chybu rozboru.
 * @param action_error Akce má chybu rozboru.
 * @return true jen po úspěšném uložení bez chyby rozboru.
 */
bool bpt_edit_close_after_apply(bool applied, bool expr_error, bool action_error);

/**
 * @brief Zůstává po stisku OK příznak neuložených změn?
 * @param applied      Příkaz dbgapi se provedl.
 * @param expr_error   Podmínka má chybu rozboru.
 * @param action_error Akce má chybu rozboru.
 * @return true, když se nic neuložilo nebo se uložil výraz, který jádro nerozebralo.
 */
bool bpt_edit_dirty_after_apply(bool applied, bool expr_error, bool action_error);

#endif /* BPT_EDIT_LOGIC_H */
