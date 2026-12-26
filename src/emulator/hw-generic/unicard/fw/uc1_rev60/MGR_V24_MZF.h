/* 
 * File:   MGR_V24_MZF.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 24. června 2018, 16:28
 * 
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


#ifndef MGR_V24_MZF_H
#define MGR_V24_MZF_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/** @brief Délka pole c_UNICARD_MGR_V24_MZF v bajtech (hlavička MZF 128 B + tělo 5658 B); hlídá _Static_assert v MGR_V24_MZF.c. */
#define UNICARD_MGR_V24_MZF_SIZE 5786

    extern const uint8_t c_UNICARD_MGR_V24_MZF[];


#ifdef __cplusplus
}
#endif

#endif /* MGR_V24_MZF_H */

