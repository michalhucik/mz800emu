/**
 * @file   dasm_window_logic.cpp
 * @brief  Implementace logiky okna Disassembler bez ImGui (viz dasm_window_logic.h).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include <string.h>

#include "ui-imgui/debugger/dasm_window/dasm_window_logic.h"

extern "C" unsigned dasm_listing_changes(const st_DASM_LISTING_PARAMS *shown, const st_DASM_LISTING_PARAMS *fields)
{
    if (shown == NULL || fields == NULL) return DASM_CHANGED_NONE;
    unsigned changed = DASM_CHANGED_NONE;
    if (shown->from != fields->from || shown->to != fields->to) changed |= DASM_CHANGED_RANGE;
    if (shown->use_symdb != fields->use_symdb || shown->use_cdl != fields->use_cdl) changed |= DASM_CHANGED_SOURCES;
    return changed;
}

extern "C" bool dasm_path_default_ext(char *path, size_t path_size, const char *ext)
{
    if (path == NULL || path_size == 0 || path[0] == '\0') return false;
    const size_t plen = strlen(path);
    /* začátek jména souboru: za posledním oddělovačem adresářů */
    size_t name = 0;
    for (size_t i = plen; i-- > 0;) {
        if (path[i] == '/' || path[i] == '\\') {
            name = i + 1;
            break;
        }
    }
    /* přípona = tečka za prvním znakem jména, za kterou je aspoň jeden znak */
    for (size_t i = plen; i-- > name + 1;) {
        if (path[i] == '.') {
            if (i + 1 < plen) return true;
            break;
        }
    }
    if (ext == NULL || ext[0] == '\0') return false;
    /* jméno končící tečkou dostane příponu bez zdvojené tečky */
    const bool trailing_dot = (plen > name && path[plen - 1] == '.');
    const char *add = (trailing_dot && ext[0] == '.') ? ext + 1 : ext;
    const size_t alen = strlen(add);
    if (plen + alen + 1 > path_size) return false;
    memcpy(path + plen, add, alen + 1);
    return true;
}
