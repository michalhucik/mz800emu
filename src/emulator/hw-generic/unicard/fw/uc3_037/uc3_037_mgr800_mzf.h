/*
 * File:   uc3_037_mgr800_mzf.h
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
 * @file uc3_037_mgr800_mzf.h
 * @brief Vestavěný soubor MZF modulu uc3-0.37: Unicard Manager V2.11b pro MZ-800 (runtime `mgr800.mzf` na SD).
 */

#ifndef UC3_037_MGR800_MZF_H
#define UC3_037_MGR800_MZF_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/** @brief Velikost souboru MZF v bajtech. */
#define UC3_037_MGR800_MZF_SIZE 11351

    /** @brief Obsah souboru MZF (hlavička 128 B a tělo). */
    extern const uint8_t c_uc3_037_mgr800_mzf[];

#ifdef __cplusplus
}
#endif

#endif /* UC3_037_MGR800_MZF_H */
