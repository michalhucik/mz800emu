/**
 * @file   fuzz_pcg_project.c
 * @brief  Fuzzovací cíl: soubor projektu okna PCG Editor (MZ-1500) a zápis rozvržení archu.
 *
 * Projekt je JSON, který okno PCG Editor a nástroje MCP čtou ze souboru
 * zvoleného uživatelem (mz1500_pcg_project_from_json()). Uvnitř je ručně
 * psaný rozbor textového zápisu úseků archu (člen `sheet.sections`,
 * mz1500_pcg_view_layout_from_text()); stejný zápis se čte i z INI.
 *
 * Moduly jsou čisté (bez globálního stavu jádra), cíl linkuje jen
 * mz1500_pcg_project.c, mz1500_pcg_sprite.c, mz1500_pcg_view.c, GLib
 * a json-glib.
 *
 * Vstup se použije dvakrát, bez hlavičky (do korpusu tak jdou skutečné
 * soubory projektu):
 *  1. celý jako text projektu; načtený projekt se zapíše zpět do JSON a znovu
 *     přečte (zápis musí dát čitelný projekt),
 *  2. celý jako textový zápis úseků archu (ukončený nulou v kopii); platné
 *     rozvržení se sestaví do tabulek a zapíše zpět do textu. Šířka archu se
 *     odvodí z délky vstupu.
 *
 * Platný projekt nese tři roviny po 8192 B v base64 (asi 33 KB textu), takže
 * za kontrolu rovin se fuzzer dostane jen z platného výchozího vstupu; rozbor
 * úseků archu proto pokrývá krok 2 přímo.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_project.h"

/** @brief Největší zpracovaný vstup (soubory nad @ref PCG_PROJECT_FILE_MAX okno odmítá; fuzzeru stačí méně). */
#define FUZZ_PCG_MAX_INPUT ( 512u * 1024u )

/** @brief Největší délka vstupu, která se zkouší jako zápis úseků archu. */
#define FUZZ_PCG_MAX_LAYOUT_TEXT 4096u


/**
 * @brief Přečte vstup jako projekt; načtený projekt zapíše do JSON a přečte znovu.
 *
 * @param data Text projektu (nemusí končit nulou); nesmí být NULL.
 * @param size Délka textu, aspoň 1.
 */
static void fuzz_pcg_project ( const uint8_t *data, size_t size ) {
    /* struktura má asi 520 KB, podle kontraktu jen na haldě */
    st_PCG_PROJECT *p = (st_PCG_PROJECT*) calloc ( 1, sizeof ( *p ) );
    if ( !p ) return;

    bool sheet_ignored = false;
    if ( PCG_PROJECT_OK == mz1500_pcg_project_from_json ( (const char*) data, size, p, &sheet_ignored ) ) {
        char *json = mz1500_pcg_project_to_json ( p );
        if ( json ) {
            st_PCG_PROJECT *q = (st_PCG_PROJECT*) calloc ( 1, sizeof ( *q ) );
            if ( q ) {
                (void) mz1500_pcg_project_from_json ( json, strlen ( json ), q, NULL );
                free ( q );
            }
            g_free ( json );
        }
    }
    free ( p );
}


/**
 * @brief Přečte vstup jako textový zápis úseků archu a rozvržení sestaví.
 *
 * @param data Zápis (nemusí končit nulou); nesmí být NULL.
 * @param size Délka zápisu, 1 až @ref FUZZ_PCG_MAX_LAYOUT_TEXT.
 */
static void fuzz_pcg_layout ( const uint8_t *data, size_t size ) {
    char *text = (char*) malloc ( size + 1 );
    if ( !text ) return;
    memcpy ( text, data, size );
    text[size] = '\0';

    st_PCG_VIEW_LAYOUT l;
    memset ( &l, 0, sizeof ( l ) );
    if ( mz1500_pcg_view_layout_from_text ( &l, text ) ) {
        l.width = PCG_VIEW_WIDTH_MIN + (unsigned) ( size % ( PCG_VIEW_WIDTH_MAX - PCG_VIEW_WIDTH_MIN + 1 ) );
        if ( mz1500_pcg_view_layout_valid ( &l ) ) {
            char out[PCG_VIEW_LAYOUT_TEXT_MAX];
            (void) mz1500_pcg_view_layout_to_text ( &l, out, sizeof ( out ) );
            /* tabulky mají asi 130 KB, podle kontraktu ne na zásobníku */
            st_PCG_VIEW_ARRANGE *a = (st_PCG_VIEW_ARRANGE*) calloc ( 1, sizeof ( *a ) );
            if ( a ) {
                (void) mz1500_pcg_view_arrange_build ( &l, a );
                free ( a );
            }
        }
    }
    free ( text );
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru projektu (JSON), nebo zápis úseků archu.
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size == 0 || size > FUZZ_PCG_MAX_INPUT ) return 0;

    fuzz_pcg_project ( data, size );
    if ( size <= FUZZ_PCG_MAX_LAYOUT_TEXT ) fuzz_pcg_layout ( data, size );
    return 0;
}
