/*
 * File:   uc3_026.h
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
 * @file uc3_026.h
 * @brief Modul firmwaru karty Unicard uc3 0.26: popisovač pro registr.
 */

#ifndef UC3_026_H
#define UC3_026_H

#ifdef __cplusplus
extern "C" {
#endif

#include "unicard/unicard_fw.h"

    /** @brief Popisovač firmwaru uc3 0.26 (registr unicard_fw_registry.c). */
    extern const st_UNICARD_FW_DESC g_unicard_fw_uc3_026;

#ifdef __cplusplus
}
#endif

#endif /* UC3_026_H */
