/**
 * @file   fuzz_mzr.c
 * @brief  Fuzzovací cíl: načtení záznamu vstupů (.mzr).
 *
 * Záznam je archiv ZIP s položkami `manifest.json`, `start.mzs`,
 * `inputs.jsonl`, `hashes.csv` a volitelně `media/<slot>.bin`. Emulátor ho
 * čte ze souboru zvoleného uživatelem, z příkazové řádky a přes MCP funkcí
 * replay_data_read() (src/emulator/replay_format.c). Ta čte jen z cesty,
 * proto cíl archiv zapíše do dočasného souboru (jméno podle PID v adresáři
 * z `TMPDIR`, ve Windows z `TEMP`, jinak `/tmp`) a po čtení ho smaže.
 *
 * Vstup má dva tvary:
 *  1. **Surový archiv** (začíná `PK`): bajty se zapíšou do souboru tak, jak
 *     jsou. Pokrývá vrstvu ZIP; do korpusu jdou skutečné soubory .mzr.
 *  2. **Texty** (cokoli jiného): až tři části oddělené bajtem 00h v pořadí
 *     `manifest.json`, `inputs.jsonl`, `hashes.csv`. Cíl z nich složí archiv
 *     (položka `start.mzs` je jeden bajt, čtečka formátu její obsah
 *     nerozebírá) a navíc dá druhou část přímo funkci
 *     replay_data_inputs_from_jsonl(), aby se rozbor událostí zkoušel
 *     i s vadným manifestem. Mutace tak míří na rozbor JSON a CSV, ne na
 *     kompresi a CRC archivu.
 *
 * Načtený záznam se nepřehrává: cíl zkouší jen čtečku formátu. Startovní
 * snapshot pokrývá fuzz_mzs.c.
 *
 * Modul replay_format.c je datový (bez stavu stroje), ale linkuje vrstvu
 * archivu snapshotu a síť karty Unicard, proto cíl linkuje celé jádro jako
 * testy TYPE EMU (mz_add_fuzz(mzr EMU ...)) a jednou zavolá mztest_init().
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
#include <string.h>
#include <unistd.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "fuzz_emu.h"
#include "emulator/replay_format.h"
#include "emulator/snapshot/snapshot.h"
#include "emulator/snapshot/snapshot_io.h"

/** @brief Největší zpracovaný vstup. */
#define FUZZ_MZR_MAX_INPUT ( 512u * 1024u )

/** @brief Počet textových částí vstupu (manifest, události, hashe). */
#define FUZZ_MZR_PARTS 3


/**
 * @brief Jednorázově inicializuje emulátor bez okna (jako testy TYPE EMU).
 * @post Globální stav jádra je připravený; další volání nic nedělají.
 */
static void fuzz_mzr_init_once ( void ) {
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
static const char* fuzz_mzr_tmp_path ( void ) {
    static char path[1024];
    if ( path[0] ) return path;
    const char *dir = getenv ( "TMPDIR" );
#ifdef _WIN32
    if ( !dir || !dir[0] ) dir = getenv ( "TEMP" );
#endif
    if ( !dir || !dir[0] ) dir = "/tmp";
    snprintf ( path, sizeof ( path ), "%s/mzfuzz_mzr_%ld.mzr", dir, (long) getpid ( ) );
    return path;
}


/**
 * @brief Zapíše archiv do dočasného souboru, nechá ho načíst a soubor smaže.
 *
 * Načtený záznam převede zpět na text událostí (čte všechny události)
 * a uvolní.
 *
 * @param zip  Bajty souboru .mzr; nesmí být NULL.
 * @param size Počet bajtů, aspoň 1.
 */
static void fuzz_mzr_read_file ( const uint8_t *zip, size_t size ) {
    const char *path = fuzz_mzr_tmp_path ( );
    FILE *f = g_fopen ( path, "wb" );
    if ( !f ) return;
    bool ok = ( fwrite ( zip, 1, size, f ) == size );
    if ( fclose ( f ) != 0 ) ok = false;

    if ( ok ) {
        char *err = NULL;
        st_REPLAY_DATA *d = replay_data_read ( path, &err );
        if ( d ) {
            char *jsonl = replay_data_inputs_to_jsonl ( d );
            g_free ( jsonl );
            replay_data_free ( d );
        }
        g_free ( err );
    }
    g_remove ( path );
}


/**
 * @brief Rozdělí text na části, zkusí rozbor událostí a složený archiv načte.
 *
 * @param text Kopie vstupu ukončená nulou (@p size + 1 bajtů); části se
 *             oddělují bajtem 00h přímo v ní.
 * @param size Délka vstupu bez koncové nuly.
 */
static void fuzz_mzr_texts ( const char *text, size_t size ) {
    static const char *const names[FUZZ_MZR_PARTS] = { "manifest.json", "inputs.jsonl", "hashes.csv" };
    const char *part[FUZZ_MZR_PARTS];
    size_t len[FUZZ_MZR_PARTS];

    /* části končí bajtem 00h; poslední část sahá do konce vstupu (i s dalšími 00h) */
    size_t pos = 0;
    for ( int i = 0; i < FUZZ_MZR_PARTS; i++ ) {
        part[i] = text + ( pos <= size ? pos : size );
        if ( pos > size ) {
            len[i] = 0;
            continue;
        }
        if ( i == FUZZ_MZR_PARTS - 1 ) {
            len[i] = size - pos;
            pos = size + 1;
        } else {
            const char *z = (const char*) memchr ( text + pos, 0, size - pos );
            len[i] = z ? (size_t) ( z - ( text + pos ) ) : size - pos;
            pos += len[i] + 1;
        }
    }

    /* rozbor událostí přímo z textu (text části končí nulou: oddělovačem nebo koncem kopie) */
    {
        st_REPLAY_DATA *d = replay_data_new ( );
        char *err = NULL;
        (void) replay_data_inputs_from_jsonl ( d, part[1], &err );
        g_free ( err );
        replay_data_free ( d );
    }

    /* archiv se čtyřmi povinnými položkami */
    snapshot_io_t *io = snapshot_io_open_write_buffer ( 0 );
    if ( !io ) return;
    static const uint8_t start = 'x';
    bool ok = ( SNAPSHOT_OK == snapshot_io_write_bin ( io, "start.mzs", &start, 1 ) );
    for ( int i = 0; ok && i < FUZZ_MZR_PARTS; i++ ) {
        ok = ( SNAPSHOT_OK == snapshot_io_write_bin ( io, names[i], (const uint8_t*) part[i], len[i] ) );
    }
    if ( !ok ) {
        snapshot_io_close ( io );
        return;
    }
    uint8_t *zip = NULL;
    size_t zip_size = 0;
    if ( SNAPSHOT_OK == snapshot_io_close_to_buffer ( io, &zip, &zip_size ) && zip && zip_size ) {
        fuzz_mzr_read_file ( zip, zip_size );
    }
    g_free ( zip );
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Surový archiv .mzr (začíná `PK`), nebo texty oddělené 00h (viz popis souboru).
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size == 0 || size > FUZZ_MZR_MAX_INPUT ) return 0;
    fuzz_mzr_init_once ( );

    if ( size >= 2 && data[0] == 'P' && data[1] == 'K' ) {
        fuzz_mzr_read_file ( data, size );
        return 0;
    }

    char *text = (char*) malloc ( size + 1 );
    if ( !text ) return 0;
    memcpy ( text, data, size );
    text[size] = '\0';
    fuzz_mzr_texts ( text, size );
    free ( text );
    return 0;
}
