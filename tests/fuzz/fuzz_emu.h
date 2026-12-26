/**
 * @file fuzz_emu.h
 * @brief Inicializace testovacího jádra emulátoru pro fuzzovací cíle EMU.
 *
 * mztest_init() zapíná neinteraktivní režim chyb (mzfatal_enable()), který
 * přepíše obsluhu signálů pádu a proces ukončí kódem 70 až 72. Fuzzer by pak
 * při pádu neuložil vstup a sanitizér by nevypsal hlášení. Pomocná funkce
 * proto obsluhu signálů po inicializaci vrátí.
 */

#ifndef FUZZ_EMU_H
#define FUZZ_EMU_H

#include <signal.h>

#include "mztest.h"

/**
 * @brief Jednou inicializuje testovací jádro a vrátí obsluhu signálů pádu.
 *
 * Opakované volání nedělá nic. Volat z jednoho vlákna.
 *
 * @post Jádro je inicializované jako po mztest_init(). V systémech se
 *       sigaction() mají SIGSEGV, SIGABRT, SIGFPE, SIGILL a SIGBUS stejnou
 *       obsluhu jako před voláním (obsluhu fuzzeru a sanitizéru); jinde
 *       zůstává obsluha z mzfatal_enable().
 */
static inline void fuzz_emu_init ( void ) {
    static int done = 0;
    if ( done ) return;
    done = 1;
#ifndef _WIN32
    static const int sigs[] = { SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS };
    struct sigaction saved[sizeof ( sigs ) / sizeof ( sigs[0] )];
    for ( unsigned i = 0; i < sizeof ( sigs ) / sizeof ( sigs[0] ); i++ ) sigaction ( sigs[i], NULL, &saved[i] );
    mztest_init ( );
    for ( unsigned i = 0; i < sizeof ( sigs ) / sizeof ( sigs[0] ); i++ ) sigaction ( sigs[i], &saved[i], NULL );
#else
    mztest_init ( );
#endif
}

#endif /* FUZZ_EMU_H */
