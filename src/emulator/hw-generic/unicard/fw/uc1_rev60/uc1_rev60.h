/*
 * File:   uc1_rev60.h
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
 * @file uc1_rev60.h
 * @brief Modul firmwaru karty Unicard uc1 (rev.60): popisovač pro registr.
 */

#ifndef UC1_REV60_H
#define UC1_REV60_H

#ifdef __cplusplus
extern "C" {
#endif

#include "unicard/unicard_fw.h"

    /** @brief Popisovač firmwaru uc1 (rev.60) (registr unicard_fw_registry.c). */
    extern const st_UNICARD_FW_DESC g_unicard_fw_uc1_rev60;

#ifdef __cplusplus
}
#endif

#endif /* UC1_REV60_H */
