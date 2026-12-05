/*
 * File:   unicard_fw_registry.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * ----------------------------- License -------------------------------------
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
 *
 * ---------------------------------------------------------------------------
 */

/**
 * @file unicard_fw_registry.c
 * @brief Registr modulů firmwaru karty Unicard.
 *
 * Jediné místo, které zná jednotlivé moduly firmwaru jménem. Pořadí
 * záznamů určuje pořadí v menu a výchozí firmware stroje (první záznam
 * dostupný na stroji, unicard_fw_default_for()).
 *
 * Přidání firmwaru: nový adresář `fw/<id>/` s popisovačem a řádek níže
 * (s podmínkou UNICARD_FW_DISABLE_<ID>, viz cmake/UnicardFw.cmake).
 * Odstranění: smazat adresář a řádek.
 */

#include <stddef.h>
#include <string.h>

#include "unicard_fw.h"

/* Modul vypnutý volbou CMake MZ_UNICARD_FW_<ID>=OFF (cmake/UnicardFw.cmake)
 * dostane definici UNICARD_FW_DISABLE_<ID> a do tabulky nepatří. */
#ifndef UNICARD_FW_DISABLE_UC1_REV60
#include "fw/uc1_rev60/uc1_rev60.h"
#endif
#ifndef UNICARD_FW_DISABLE_UC3_037
#include "fw/uc3_037/uc3_037.h"
#endif
#ifndef UNICARD_FW_DISABLE_UC3_026
#include "fw/uc3_026/uc3_026.h"
#endif


/**
 * @brief Tabulka popisovačů, ukončená NULL.
 */
static const st_UNICARD_FW_DESC * const g_unicard_fw_table[] = {
#ifndef UNICARD_FW_DISABLE_UC1_REV60
    &g_unicard_fw_uc1_rev60,
#endif
#ifndef UNICARD_FW_DISABLE_UC3_037
    &g_unicard_fw_uc3_037,     /* před 0.26: starý kód 1 na MZ-800 = 0.37 */
#endif
#ifndef UNICARD_FW_DISABLE_UC3_026
    &g_unicard_fw_uc3_026,
#endif
    NULL
};


int unicard_fw_count ( void ) {
    int n = 0;
    while ( g_unicard_fw_table[n] != NULL ) n++;
    return n;
}


const st_UNICARD_FW_DESC* unicard_fw_get ( int index ) {
    if ( ( index < 0 ) || ( index >= unicard_fw_count ( ) ) ) return NULL;
    return g_unicard_fw_table[index];
}


const st_UNICARD_FW_DESC* unicard_fw_find ( const char *id ) {
    if ( !id ) return NULL;
    for ( int i = 0; g_unicard_fw_table[i] != NULL; i++ ) {
        if ( 0 == strcmp ( g_unicard_fw_table[i]->id, id ) ) return g_unicard_fw_table[i];
    }
    return NULL;
}


const st_UNICARD_FW_DESC* unicard_fw_find_legacy ( int legacy_code ) {
    if ( legacy_code < 0 ) return NULL;
    for ( int i = 0; g_unicard_fw_table[i] != NULL; i++ ) {
        if ( g_unicard_fw_table[i]->legacy_code == legacy_code ) return g_unicard_fw_table[i];
    }
    return NULL;
}


const st_UNICARD_FW_DESC* unicard_fw_default_for ( int platform_numeric ) {
    for ( int i = 0; g_unicard_fw_table[i] != NULL; i++ ) {
        if ( g_unicard_fw_table[i]->available_on ( platform_numeric ) ) return g_unicard_fw_table[i];
    }
    return NULL;
}
