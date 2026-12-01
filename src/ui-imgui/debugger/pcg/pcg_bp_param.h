/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file pcg_bp_param.h
 * @brief Okno PCG Editor - převod popisu breakpointu na parametry debuggeru a hledání stejného breakpointu.
 *
 * Čisté funkce bez volání debuggeru (bez fronty příkazů, bez globálů): lepidlo okna
 * (`pcg_window.cpp`) jimi před vytvořením breakpointu sestaví parametry
 * `st_DBGAPI_BP_UPDATE_PARAM` a zjistí, zda stejný breakpoint už existuje; testy si soubor
 * přikládají výčtem zdrojů a ověřují ho bez emulátoru. Soubor nemá podmínky na `MZARCH`.
 *
 * @par Vlákna
 * Bez stavu; volající odpovídá za to, že pole breakpointů se během volání nemění.
 */

#ifndef PCG_BP_PARAM_H
#define PCG_BP_PARAM_H

#include <stdbool.h>
/* glib.h před breakpoints.h: ta ho vkládá uvnitř extern "C" a hlavičky GLib v C++ mají šablony */
#include <glib.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.h"
#include "emulator/debugger/breakpoints.h"
#include "emulator/debugger/dbgapi_cmdrq.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Převede popis breakpointu z okna na parametry vytvoření breakpointu debuggeru.
 *
 * Vždy: `id = -1` (nový breakpoint), typ BPT_TYPE_MEM_W, adresa `spec->addr`, zóna BP_ZONE_PCG
 * (@ref PCG_BP_ZONE_PCG) nebo BP_ZONE_VRAM_FB (@ref PCG_BP_ZONE_VRAM); bity `update_mask`
 * DBGAPI_BP_UM_ADDR, DBGAPI_BP_UM_TYPE, DBGAPI_BP_UM_ZONE a DBGAPI_BP_UM_ADDR_MATCH_MODE.
 * Rozsah (`use_mask == false`): BP_MATCH_RANGE, `addr_end`, bit DBGAPI_BP_UM_ADDR_END.
 * Maska (`use_mask == true`): BP_MATCH_MASK, `addr_mask`, bit DBGAPI_BP_UM_ADDR_MASK.
 * Jméno se nenastavuje (debugger dá automatické), ostatní pole jsou nulová.
 *
 * @param spec   Popis (mz1500_pcg_screen_bp_char(), mz1500_pcg_screen_bp_cell()); nesmí být NULL.
 * @param[out] p Parametry; nesmí být NULL. Přepíše se celý.
 */
void pcg_bp_param_from_spec(const st_PCG_BP_SPEC *spec, st_DBGAPI_BP_UPDATE_PARAM *p);

/**
 * @brief Je breakpoint stejný jako ten, který by z popisu vznikl?
 *
 * Stejný = typ BPT_TYPE_MEM_W, stejná zóna, adresa a způsob shody adresy; u rozsahu navíc
 * stejný konec `addr_end`, u masky stejná maska `addr_mask`. Ostatní vlastnosti (jméno,
 * zapnutí, skupina, podmínka, akce, počty zásahů) se neporovnávají: i vypnutý nebo
 * upravený breakpoint na tytéž adresy se počítá jako existující.
 *
 * @param bpt  Breakpoint debuggeru; nesmí být NULL.
 * @param spec Popis z okna; nesmí být NULL.
 * @return true = stejný.
 */
bool pcg_bp_param_same(const st_BPT *bpt, const st_PCG_BP_SPEC *spec);

/**
 * @brief Najde v poli breakpointů první stejný jako popis (pcg_bp_param_same()).
 * @param bpts  Pole breakpointů (např. `g_breakpoints.breakpoints->data`); smí být NULL jen při @p count 0.
 * @param count Počet prvků pole.
 * @param spec  Popis z okna; nesmí být NULL.
 * @return ID nalezeného breakpointu, -1 = žádný.
 */
int pcg_bp_param_find_same(const st_BPT *bpts, unsigned count, const st_PCG_BP_SPEC *spec);

#ifdef __cplusplus
}
#endif

#endif /* PCG_BP_PARAM_H */
