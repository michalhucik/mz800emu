/**
 * @file   fuzz_bp_expr.c
 * @brief  Fuzzovací cíl: texty ze souboru breakpointů (.bpt) - výraz, akce, jméno události.
 *
 * Soubor breakpointů je JSON, ale tři jeho textová pole čtou ručně psané
 * parsery emulátoru:
 *  - `expr` (podmínka): bp_expr_parse(), rekurzivní sestup,
 *  - `action` (skript akce): bp_action_parse(),
 *  - `event` (jméno události): bp_event_from_string().
 * Stejné texty přicházejí i z nástrojů MCP, z watch listu a z hledání výrazem
 * v Memory Browseru. Cíl je volá přímo, bez obalu JSON (ten pokrývá fuzz_bpt.c),
 * aby se mutace nestrácely na syntaxi JSON.
 *
 * Vstup je jeden text; cíl ho ukončí nulou a dá všem třem parserům. Výraz,
 * který se přeloží, se navíc vyhodnotí s neutrálním kontextem (registry 0,
 * `no_side_effects` = znak `!` nečte porty ani nespouští breakpointy).
 * Akce se jen přeloží a uvolní, nevykonává se (mohla by zapisovat do paměti
 * stroje a do souborů).
 *
 * Moduly sahají na paměť stroje, ramlog a tabulku symbolů, proto cíl linkuje
 * celé jádro jako testy TYPE EMU (mz_add_fuzz(bp_expr EMU ...)) a při prvním
 * volání jednou zavolá mztest_init(). Stav stroje se mezi vstupy nemění
 * (výraz jen čte), cíl je deterministický.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "fuzz_emu.h"
#include "debugger/bp_expr.h"
#include "debugger/bp_action.h"
#include "debugger/bp_event.h"

/**
 * @brief Největší zpracovaný vstup.
 *
 * Parser výrazu nemá mez hloubky vnoření; delší řada závorek jen dřív vyčerpá
 * zásobník. Mez drží dobu jednoho vstupu krátkou.
 */
#define FUZZ_BP_MAX_INPUT ( 16u * 1024u )


/**
 * @brief Jednorázově inicializuje emulátor bez okna (jako testy TYPE EMU).
 * @post Globální stav jádra je připravený; další volání nic nedělají.
 */
static void fuzz_bp_init_once ( void ) {
    static bool done = false;
    if ( done ) return;
    done = true;
    fuzz_emu_init ( );
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Text výrazu, akce nebo jména události (nemusí končit nulou).
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size == 0 || size > FUZZ_BP_MAX_INPUT ) return 0;
    fuzz_bp_init_once ( );

    char *text = (char*) malloc ( size + 1 );
    if ( !text ) return 0;
    memcpy ( text, data, size );
    text[size] = '\0';

    char err[160];

    /* podmínka breakpointu: překlad a vyhodnocení bez vedlejších účinků */
    bp_expr_t *expr = bp_expr_parse ( text, err, sizeof ( err ) );
    if ( expr ) {
        bp_expr_ctx_t ctx;
        bp_expr_ctx_zero ( &ctx );
        ctx.no_side_effects = true;
        (void) bp_expr_eval ( expr, &ctx );
        bp_expr_free ( expr );
    }

    /* skript akce: jen překlad */
    bp_action_t *action = bp_action_parse ( text, err, sizeof ( err ) );
    if ( action ) bp_action_free ( action );

    /* jméno události */
    en_BP_EVENT ev = BP_EVENT_NONE;
    int32_t param = 0;
    (void) bp_event_from_string ( text, &ev, &param );

    free ( text );
    return 0;
}
