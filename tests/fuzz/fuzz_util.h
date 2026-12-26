/**
 * @file   fuzz_util.h
 * @brief  Pomocné funkce fuzzovacích cílů v tests/fuzz/.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef FUZZ_UTIL_H
#define FUZZ_UTIL_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"


/**
 * @brief Otevře handler nad kopií vstupu v paměti (driver s pevnou velikostí).
 *
 * Odpovídá tomu, jak emulátor otevírá obrazy načtené ze souboru
 * (g_memory_driver_static): čtení ani zápis mimo velikost obrazu nesmí projít.
 *
 * @param h Handler k inicializaci (obsah se přepíše).
 * @param data Vstupní bajty; smí být NULL při size 0.
 * @param size Počet bajtů.
 * @return 1 při úspěchu, 0 když handler nejde otevřít (například size 0).
 *
 * @pre  Nic; memory_driver_init() volá funkce sama (je idempotentní).
 * @post Při úspěchu handler vlastní kopii dat; uvolní ji generic_driver_close().
 */
static inline int fuzz_open_memory ( st_HANDLER *h, const uint8_t *data, size_t size ) {
    memory_driver_init ( );
    memset ( h, 0, sizeof ( *h ) );
    if ( size == 0 || size > 0x7fffffffu ) return 0;
    st_HANDLER *r = generic_driver_open_memory ( h, &g_memory_driver_static, (uint32_t) size );
    if ( !r || g_memory_driver_static.err != GENERIC_DRIVER_ERROR_NONE || h->err != HANDLER_ERROR_NONE ) return 0;
    memcpy ( h->spec.memspec.ptr, data, size );
    return 1;
}

#endif /* FUZZ_UTIL_H */
