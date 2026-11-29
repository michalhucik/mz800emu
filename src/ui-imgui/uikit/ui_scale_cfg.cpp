/**
 * @file   ui_scale_cfg.cpp
 * @brief  Uložení ručního měřítka UI v konfiguraci (INI): sekce [UI], klíč ui_scale_percent.
 *
 * Kontrakty jsou v ui_scale_cfg.h.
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

#include "libs/cfgfile/cfgelement.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_scale_cfg.h"

/**
 * @brief Nejmenší hodnota klíče, kterou knihovna cfgfile přijme.
 *
 * Nulu dává i nečitelný text (knihovna čte hexadecimální číslice od konce
 * a u první jiné skončí); nula se proto zahodí a platí výchozí hodnota.
 */
#define UI_SCALE_CFG_VALUE_MIN 1
/**
 * @brief Největší hodnota klíče, kterou knihovna cfgfile přijme.
 *
 * Knihovna hodnotu mimo rozsah prvku zahodí a ponechá výchozí; rozsah prvku
 * je proto široký a na UI_SCALE_USER_MIN až UI_SCALE_USER_MAX hodnotu
 * ořezává až ui_scale_set_user_percent().
 */
#define UI_SCALE_CFG_VALUE_MAX 0x7fffffff

/**
 * @brief INI -> modul měřítka: uloží oříznutou hodnotu a požádá o přenesení do ImGui.
 * @param e    Prvek `ui_scale_percent` (st_CFGELEMENT*).
 * @param data Nepoužito.
 * @note Může běžet mimo UI vlákno; do ImGui proto nesahá (ui_scale_request_apply()).
 */
static void ui_scale_cfg_propagate(void *e, void *data)
{
    (void)data;
    const unsigned value = cfgelement_get_unsigned_value((st_CFGELEMENT *)e);
    ui_scale_set_user_percent((value > (unsigned)UI_SCALE_CFG_VALUE_MAX) ? UI_SCALE_CFG_VALUE_MAX : (int)value);
    ui_scale_request_apply();
}

/**
 * @brief Modul měřítka -> INI: zapíše právě platné ruční měřítko.
 * @param e    Prvek `ui_scale_percent` (st_CFGELEMENT*).
 * @param data Nepoužito.
 */
static void ui_scale_cfg_save(void *e, void *data)
{
    (void)data;
    cfgelement_set_unsigned_value((st_CFGELEMENT *)e, (unsigned)ui_scale_get_user_percent());
}

bool ui_scale_cfg_register(st_CFGROOT *root)
{
    if (!root) return false;
    CFGMOD *cmod = cfgroot_register_new_module(root, (char *)UI_SCALE_CFG_MODULE);
    if (!cmod) return false;
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */
    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)UI_SCALE_CFG_KEY, CFGENTYPE_UNSIGNED,
                                                 UI_SCALE_USER_DEFAULT, UI_SCALE_CFG_VALUE_MIN, UI_SCALE_CFG_VALUE_MAX);
    cfgelement_set_propagate_cb(elm, ui_scale_cfg_propagate, NULL);
    cfgelement_set_save_cb(elm, ui_scale_cfg_save, NULL);
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
    return true;
}
