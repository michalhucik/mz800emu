/**
 * @file   fuzz_replay_main.c
 * @brief  Přehrání uložených vstupů fuzzovacího cíle bez libFuzzeru.
 *
 * Fuzzovací cíle v tests/fuzz/ mají rozhraní libFuzzeru
 * (LLVMFuzzerTestOneInput). Tento soubor k nim dodá main(), který postupně
 * načte soubory zadané na příkazové řádce (nebo všechny soubory zadaných
 * adresářů, bez zanoření) a každý předá cíli. Tak se regresní vstupy
 * nalezených pádů pouštějí v ctest s libovolným překladačem, i bez clangu.
 *
 * Test projde, když žádný vstup program neshodí (se sanitizérem navíc
 * nevyvolá jeho nález). Výsledek čtení se nekontroluje, poškozený soubor
 * má knihovna odmítnout chybou.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

/** Vstupní bod fuzzovacího cíle (rozhraní libFuzzeru). */
extern int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size );

/** Největší přehrávaný soubor; větší se přeskočí s hlášením. */
#define FUZZ_REPLAY_MAX_SIZE ( 64u * 1024u * 1024u )


/**
 * @brief Načte jeden soubor a předá ho cíli.
 *
 * @param path Cesta k souboru.
 * @return 0 při úspěchu, 1 když soubor nejde přečíst nebo je příliš velký.
 *
 * @note Blok má přesně velikost souboru, aby sanitizér adres zachytil čtení
 *       těsně za koncem vstupu.
 */
static int replay_file ( const char *path ) {
    FILE *f = fopen ( path, "rb" );
    if ( !f ) {
        fprintf ( stderr, "fuzz replay: cannot open '%s'\n", path );
        return 1;
    }
    fseek ( f, 0, SEEK_END );
    long len = ftell ( f );
    fseek ( f, 0, SEEK_SET );
    if ( len < 0 || (unsigned long) len > FUZZ_REPLAY_MAX_SIZE ) {
        fprintf ( stderr, "fuzz replay: '%s' has unsupported size\n", path );
        fclose ( f );
        return 1;
    }
    /* malloc(0) může vrátit NULL; cíl smí dostat ukazatel na 0 bajtů */
    uint8_t *buf = (uint8_t*) malloc ( len ? (size_t) len : 1 );
    if ( !buf ) {
        fclose ( f );
        return 1;
    }
    size_t got = fread ( buf, 1, (size_t) len, f );
    fclose ( f );
    if ( got != (size_t) len ) {
        fprintf ( stderr, "fuzz replay: short read of '%s'\n", path );
        free ( buf );
        return 1;
    }
    LLVMFuzzerTestOneInput ( buf, (size_t) len );
    free ( buf );
    return 0;
}


/**
 * @brief Přehraje soubor, nebo všechny soubory adresáře (bez zanoření).
 *
 * @param path Cesta k souboru nebo adresáři.
 * @param count Počítadlo přehraných vstupů, zvyšuje se.
 * @return 0 při úspěchu, 1 při chybě čtení. Neexistující cesta je chyba.
 */
static int replay_path ( const char *path, unsigned *count ) {
    struct stat st;
    if ( stat ( path, &st ) != 0 ) {
        fprintf ( stderr, "fuzz replay: '%s' does not exist\n", path );
        return 1;
    }
    if ( !S_ISDIR ( st.st_mode ) ) {
        if ( replay_file ( path ) ) return 1;
        ( *count )++;
        return 0;
    }
    DIR *d = opendir ( path );
    if ( !d ) {
        fprintf ( stderr, "fuzz replay: cannot list '%s'\n", path );
        return 1;
    }
    int ret = 0;
    struct dirent *e;
    while ( ( e = readdir ( d ) ) != NULL ) {
        if ( e->d_name[0] == '.' ) continue;
        char full[4096];
        int n = snprintf ( full, sizeof ( full ), "%s/%s", path, e->d_name );
        if ( n < 0 || (size_t) n >= sizeof ( full ) ) {
            ret = 1;
            continue;
        }
        if ( stat ( full, &st ) != 0 || S_ISDIR ( st.st_mode ) ) continue;
        if ( replay_file ( full ) ) ret = 1;
        else ( *count )++;
    }
    closedir ( d );
    return ret;
}


/**
 * @brief Přehraje všechny cesty z příkazové řádky.
 *
 * @return 0, když se všechny vstupy přečetly a cíl je zpracoval bez pádu;
 *         1 při chybě čtení nebo bez argumentů.
 */
int main ( int argc, char **argv ) {
    if ( argc < 2 ) {
        fprintf ( stderr, "usage: %s <file or directory>...\n", argv[0] );
        return 1;
    }
    unsigned count = 0;
    int ret = 0;
    for ( int i = 1; i < argc; i++ ) {
        if ( replay_path ( argv[i], &count ) ) ret = 1;
    }
    printf ( "fuzz replay: %u inputs\n", count );
    return ret;
}
