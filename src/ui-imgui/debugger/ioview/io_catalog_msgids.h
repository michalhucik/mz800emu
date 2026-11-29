/**
 * @file   io_catalog_msgids.h
 * @brief  Překlad textů katalogu I/O portů (emulator/debugger/io_catalog.c) pro okno I/O Ports.
 *
 * Katalog portů je v jádře emulátoru, které texty nepřekládá: popisy bitů
 * (st_IO_BIT_DESC::description) a dlouhé názvy portů
 * (st_IO_PORT_DESC::long_name) jsou anglické a slouží zároveň jako klíče
 * překladu (msgid). Do šablony překladů (.pot) je dostane seznam N_()
 * v io_catalog_msgids.cpp (stejný vzor jako u deskriptorů zařízení,
 * např. mz700/devices/pcg700/pcg700_ui.cpp); okno I/O Ports text před
 * vykreslením přeloží funkcí io_catalog_tr(). Jádro, MCP a logy dál
 * pracují s anglickým originálem.
 *
 * Shodu seznamu s katalogem hlídá test (tests/ui/test_d9c_ioports.cpp,
 * test_catalog_texts_have_msgids): text katalogu, který v seznamu chybí,
 * by se nepřekládal.
 *
 * @par Vlákna
 * Seznam je neměnný; io_catalog_tr() volá gettext (UI vlákno).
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

#ifndef IO_CATALOG_MSGIDS_H
#define IO_CATALOG_MSGIDS_H

#include <stddef.h>

/**
 * @brief Anglické texty katalogu I/O portů, které se překládají (popisy bitů a dlouhé názvy portů všech sestav).
 *
 * Každý text je v seznamu jednou, i když ho katalog používá vícekrát
 * nebo jen v některé sestavě (MZ-700, MZ-800, MZ-1500). Pořadí odpovídá
 * prvnímu výskytu v io_catalog.c.
 */
extern const char *const g_io_catalog_msgids[];

/** @brief Počet položek g_io_catalog_msgids. */
extern const size_t g_io_catalog_msgids_count;

/**
 * @brief Přeloží text katalogu I/O portů do jazyka uživatelského rozhraní.
 *
 * @param text Anglický text z katalogu (popis bitu nebo dlouhý název portu), nebo NULL.
 * @return Překlad; @p text, když překlad není (i text zařízení na sběrnici,
 *         který v seznamu není); "" pro NULL a prázdný text (gettext by pro
 *         prázdný klíč vrátil hlavičku katalogu). Řetězec patří katalogu
 *         překladů nebo volajícímu (neuvolňovat) a platí do změny jazyka.
 * @pre UI vlákno.
 */
const char *io_catalog_tr(const char *text);

#endif /* IO_CATALOG_MSGIDS_H */
