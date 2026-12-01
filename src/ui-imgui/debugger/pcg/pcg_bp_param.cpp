/**
 * @file   pcg_bp_param.cpp
 * @brief  Okno PCG Editor - převod popisu breakpointu na parametry debuggeru a hledání stejného breakpointu (viz pcg_bp_param.h).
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

#include "ui-imgui/debugger/pcg/pcg_bp_param.h"

#include <string.h>

/** @brief Zóna debuggeru pro zónu popisu z okna. */
static en_BP_ZONE pcg_bp_param_zone(en_PCG_BP_ZONE z)
{
    return z == PCG_BP_ZONE_PCG ? BP_ZONE_PCG : BP_ZONE_VRAM_FB;
}

extern "C" void pcg_bp_param_from_spec(const st_PCG_BP_SPEC *spec, st_DBGAPI_BP_UPDATE_PARAM *p)
{
    memset(p, 0, sizeof(*p));
    p->id = -1;
    p->update_mask = DBGAPI_BP_UM_ADDR | DBGAPI_BP_UM_TYPE | DBGAPI_BP_UM_ZONE | DBGAPI_BP_UM_ADDR_MATCH_MODE;
    p->addr = spec->addr;
    p->type = (uint8_t)BPT_TYPE_MEM_W;
    p->zone = (uint8_t)pcg_bp_param_zone(spec->zone);
    if (spec->use_mask) {
        p->update_mask |= DBGAPI_BP_UM_ADDR_MASK;
        p->addr_mask = spec->mask;
        p->addr_match_mode = (uint8_t)BP_MATCH_MASK;
    } else {
        p->update_mask |= DBGAPI_BP_UM_ADDR_END;
        p->addr_end = spec->addr_end;
        p->addr_match_mode = (uint8_t)BP_MATCH_RANGE;
    }
}

extern "C" bool pcg_bp_param_same(const st_BPT *bpt, const st_PCG_BP_SPEC *spec)
{
    if (bpt->type != BPT_TYPE_MEM_W || bpt->zone != pcg_bp_param_zone(spec->zone) || bpt->addr != spec->addr) return false;
    if (spec->use_mask) return bpt->addr_match_mode == BP_MATCH_MASK && bpt->addr_mask == spec->mask;
    return bpt->addr_match_mode == BP_MATCH_RANGE && bpt->addr_end == spec->addr_end;
}

extern "C" int pcg_bp_param_find_same(const st_BPT *bpts, unsigned count, const st_PCG_BP_SPEC *spec)
{
    for (unsigned i = 0; i < count; i++) {
        if (pcg_bp_param_same(&bpts[i], spec)) return bpts[i].id;
    }
    return -1;
}
