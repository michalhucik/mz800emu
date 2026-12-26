/**
 * @file   fuzz_bpt.c
 * @brief  Fuzzovací cíl: načtení souboru breakpointů (.bpt).
 *
 * Soubor breakpointů je JSON (skupiny, breakpointy, proměnné `$vars`), který
 * emulátor čte při startu, z okna Breakpoints a přes MCP funkcí
 * breakpoints_load_from_filepath(). Ta čte jen z cesty, proto cíl vstup
 * zapíše do dočasného souboru (jméno podle PID v adresáři z `TMPDIR`,
 * ve Windows z `TEMP`, jinak `/tmp`), nechá ho načíst a soubor smaže.
 * Po načtení zavolá breakpoints_clear_all(), aby se stav mezi vstupy
 * nepřenášel a uvolnily se texty i přeložené výrazy a akce.
 *
 * Cíl linkuje celé jádro jako testy TYPE EMU (mz_add_fuzz(bpt EMU ...))
 * a při prvním volání jednou zavolá mztest_init(). Volá se v jednom vlákně,
 * což kontrakt breakpoints_load_from_filepath() připouští.
 *
 * Pozn.: emulátor při každém načtení vypíše řádek na stdout a u vadných
 * položek varování na stderr; cíl sám nic nevypisuje. Při běhu fuzzeru se
 * hodí `-close_fd_mask=3`.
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
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "fuzz_emu.h"
#include "debugger/breakpoints.h"

/** @brief Největší zpracovaný vstup; skutečné soubory mají stovky bajtů až desítky KB. */
#define FUZZ_BPT_MAX_INPUT ( 256u * 1024u )


/**
 * @brief Jednorázově inicializuje emulátor bez okna (jako testy TYPE EMU).
 * @post Globální stav jádra je připravený; další volání nic nedělají.
 */
static void fuzz_bpt_init_once ( void ) {
    static bool done = false;
    if ( done ) return;
    done = true;
    fuzz_emu_init ( );
}


/**
 * @brief Cesta dočasného souboru cíle (stejná po celý běh procesu).
 *
 * Adresář: proměnná `TMPDIR`, ve Windows pak `TEMP`, jinak `/tmp`. Jméno nese
 * PID, takže souběžné procesy fuzzeru si soubor nepřepisují.
 *
 * @return Cesta v UTF-8 ve statickém bufferu; platí do konce procesu.
 */
static const char* fuzz_bpt_tmp_path ( void ) {
    static char path[1024];
    if ( path[0] ) return path;
    const char *dir = getenv ( "TMPDIR" );
#ifdef _WIN32
    if ( !dir || !dir[0] ) dir = getenv ( "TEMP" );
#endif
    if ( !dir || !dir[0] ) dir = "/tmp";
    snprintf ( path, sizeof ( path ), "%s/mzfuzz_bpt_%ld.bpt", dir, (long) getpid ( ) );
    return path;
}


/**
 * @brief Zapíše vstup do dočasného souboru.
 *
 * @param path Cesta souboru; nesmí být NULL.
 * @param data Bajty; smí být NULL při size 0.
 * @param size Počet bajtů.
 * @return true = soubor je zapsaný celý a zavřený; false = chyba (soubor je smazaný).
 */
static bool fuzz_bpt_write ( const char *path, const uint8_t *data, size_t size ) {
    FILE *f = g_fopen ( path, "wb" );
    if ( !f ) return false;
    bool ok = ( size == 0 ) || ( fwrite ( data, 1, size, f ) == size );
    if ( fclose ( f ) != 0 ) ok = false;
    if ( !ok ) g_remove ( path );
    return ok;
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru .bpt.
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size > FUZZ_BPT_MAX_INPUT ) return 0;
    fuzz_bpt_init_once ( );

    const char *path = fuzz_bpt_tmp_path ( );
    if ( !fuzz_bpt_write ( path, data, size ) ) return 0;

    breakpoints_load_from_filepath ( path );
    breakpoints_clear_all ( );

    g_remove ( path );
    return 0;
}
