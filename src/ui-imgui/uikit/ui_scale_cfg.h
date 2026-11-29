/**
 * @file   ui_scale_cfg.h
 * @brief  Uložení ručního měřítka UI v konfiguraci (INI).
 *
 * Sekce `[UI]`, klíč `ui_scale_percent`: ruční měřítko UI v procentech,
 * UI_SCALE_USER_MIN až UI_SCALE_USER_MAX, výchozí UI_SCALE_USER_DEFAULT.
 * Knihovna cfgfile čte i píše celá čísla hexadecimálně, s předponou 0x i bez
 * ní (100 % = 0x64, 125 % = 0x7d; zápis `125` znamená 293). Hodnota mimo
 * rozsah se při načtení ořízne na nejbližší mez; chybějící klíč, nula nebo
 * nečitelná hodnota dá výchozí hodnotu. Do souboru se zapisuje právě platné
 * ruční měřítko.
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

#ifndef UI_SCALE_CFG_H
#define UI_SCALE_CFG_H

#include "libs/cfgfile/cfgroot.h"

/** @brief Jméno sekce INI s nastavením vzhledu UI. */
#define UI_SCALE_CFG_MODULE "UI"
/** @brief Klíč INI s ručním měřítkem UI v procentech. */
#define UI_SCALE_CFG_KEY "ui_scale_percent"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Zaregistruje sekci `[UI]` s klíčem `ui_scale_percent`, načte ji a hodnotu předá modulu ui_scale.
 *
 * Načtená hodnota se oříznutá uloží přes ui_scale_set_user_percent() a do
 * ImGui se přenese na začátku nejbližšího snímku (ui_scale_request_apply());
 * totéž se stane při každé pozdější propagaci prvku (změna nastavení za
 * běhu mimo menu). Při ukládání konfigurace se zapíše
 * ui_scale_get_user_percent().
 *
 * @param root Kořen konfigurace (v emulátoru g_cfgmain); NULL = nedělá nic.
 * @return true = sekce zaregistrována a načtena; false = root je NULL nebo
 *         sekce `[UI]` už v kořeni existuje (měřítko pak zůstane beze změny
 *         a neukládá se).
 * @pre Volat jednou na kořen, po načtení INI souboru do kořene. Smí se
 *      volat před vytvořením kontextu ImGui i v běhu bez okna.
 * @post Při úspěchu ui_scale_get_user_percent() odpovídá INI.
 * @note Prvek konfigurace vlastní kořen; modul si na něj ukazatel nedrží.
 */
bool ui_scale_cfg_register(st_CFGROOT *root);

#ifdef __cplusplus
}
#endif

#endif /* UI_SCALE_CFG_H */
