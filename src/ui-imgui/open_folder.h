/**
 * @file   open_folder.h
 * @brief  Otevření složky ve správci souborů systému (adresa file:// pro SDL_OpenURL()).
 *
 * Společné pro všechny volby "otevřít složku" (snímky obrazovky, záznam videa, zachycení
 * zvuku, logy PSG). Adresa z g_filename_to_uri() kóduje i písmena mimo ASCII jako %XX a tu
 * shell Windows nepřeloží (ShellExecuteW() vrací chybu 2, SHParseDisplayName() 0x80070002);
 * tatáž adresa s písmeny napřímo složku najde.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#ifndef OPEN_FOLDER_H
#define OPEN_FOLDER_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Nahradí v adrese sekvence %XX bajtů mimo ASCII (80h až FFh) těmito bajty.
 *
 * Kódované znaky ASCII (mezera %20, # %23, % %25) zůstanou kódované, adresa je tedy dál
 * jednoznačná. Neúplná nebo neplatná sekvence zůstane beze změny.
 *
 * @param uri Adresa (UTF-8, bajty mimo ASCII kódované); mění se na místě, výsledek není delší.
 *            NULL = nic.
 */
void open_folder_uri_decode_non_ascii(char *uri);

/**
 * @brief Adresa file:// složky ve tvaru, kterému rozumí správce souborů této platformy.
 *
 * Windows: písmena mimo ASCII napřímo (open_folder_uri_decode_non_ascii()); jinde přesně
 * výsledek g_filename_to_uri().
 *
 * @param abs_path Absolutní cesta (UTF-8); NULL = chyba.
 * @return Nová adresa (vlastní volající, g_free()), nebo NULL, když cestu převést nejde
 *         (NULL, relativní cesta, neplatné UTF-8).
 */
char *open_folder_uri(const char *abs_path);

/**
 * @brief Otevře složku ve správci souborů systému.
 *
 * @param abs_path Absolutní cesta (UTF-8).
 * @return true = systém požadavek přijal; false = adresu nejde složit nebo ji systém odmítl
 *         (chybu hlásí volající).
 * @pre UI vlákno (SDL_OpenURL()).
 */
bool open_folder_in_file_manager(const char *abs_path);

#ifdef __cplusplus
}
#endif

#endif /* OPEN_FOLDER_H */
