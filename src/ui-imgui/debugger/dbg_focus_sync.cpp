/**
 * @file   dbg_focus_sync.cpp
 * @brief  Rozhodování o adrese focusu hlavního disassembleru na začátku snímku (viz dbg_focus_sync.h).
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

#include "dbg_focus_sync.h"

#include <stddef.h>

void dbg_focus_sync_request(st_DBG_FOCUS_SYNC *s, uint16_t addr)
{
    if (!s) return;
    s->request_pending = true;
    s->request_addr = addr;
}

void dbg_focus_sync_start(st_DBG_FOCUS_SYNC *s, bool is_paused, unsigned reset_count, uint16_t pc)
{
    if (!s) return;
    s->was_paused = is_paused;
    s->last_reset_count = reset_count;
    s->last_known_pc = pc;
    s->request_pending = false;
    s->request_addr = 0;
}

st_DBG_FOCUS_SYNC_OUT dbg_focus_sync_frame(st_DBG_FOCUS_SYNC *s, const st_DBG_FOCUS_SYNC_IN *in)
{
    st_DBG_FOCUS_SYNC_OUT out = { false, false, false, 0 };
    if (!s || !in) return out;

    if (in->first_open) {
        out.sync_from_cpu = true;
        s->was_paused = in->is_paused;
    }

    /* přechod z běhu do pauzy */
    if (in->is_paused && !s->was_paused) {
        out.sync_from_cpu = true;
        out.refresh = true;
    }
    s->was_paused = in->is_paused;

    /* reset (i v pauze, kde přechod výše nenastane) */
    if (in->reset_count != s->last_reset_count) {
        s->last_reset_count = in->reset_count;
        out.sync_from_cpu = true;
        out.refresh = true;
    }

    /* změna PC v pauze (krokování, doběh na dočasný breakpoint): posun jen když PC není vidět */
    if (in->is_paused && in->pc != s->last_known_pc) {
        if (!in->pc_visible) out.sync_from_cpu = true;
        out.refresh = true;
    }
    s->last_known_pc = in->pc;

    /* skok z jiného okna má přednost před srovnáním se stavem CPU */
    if (s->request_pending) {
        s->request_pending = false;
        out.apply_request = true;
        out.request_addr = s->request_addr;
        out.refresh = true;
    }
    return out;
}
