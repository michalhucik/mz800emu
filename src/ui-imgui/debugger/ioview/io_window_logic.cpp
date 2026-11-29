/**
 * @file   io_window_logic.cpp
 * @brief  Logika okna I/O Ports bez ImGui: obraz ringu historie I/O a stálá identita jeho událostí (viz io_window_logic.h).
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

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "io_window_logic.h"

st_IOW_RING_SNAP iow_ring_snap_read(const st_IO_HISTORY_RING *ring)
{
    st_IOW_RING_SNAP s = { NULL, 0, 0, 0, false };
    if (!ring) return s;
    s.events = ring->events;
    s.capacity = ring->capacity;
    s.head = ring->head;
    s.count = ring->count;
    s.overflow = ring->overflow;
    /* hodnoty přečtené uprostřed zápisu emu vlákna nemusí být souvislé: oříznout na platný rozsah */
    if (!s.events || s.capacity == 0) {
        s.events = NULL;
        s.capacity = 0;
        s.head = 0;
        s.count = 0;
        s.overflow = false;
        return s;
    }
    if (s.count > s.capacity) s.count = s.capacity;
    if (s.head >= s.capacity) s.head = 0;
    return s;
}

const st_IO_HISTORY_EVENT *iow_ring_snap_event(const st_IOW_RING_SNAP *snap, size_t idx)
{
    if (!snap->events || idx >= snap->count) return NULL;
    /* jako io_history_get(): do přetečení leží nejstarší událost na začátku pole, potom na místě zápisu */
    const size_t phys = snap->overflow ? (snap->head + idx) % snap->capacity : idx;
    return &snap->events[phys];
}

bool iow_event_same(const st_IO_HISTORY_EVENT *a, const st_IO_HISTORY_EVENT *b)
{
    if (!a || !b) return false;
    return a->frame == b->frame && a->cpu_cycle == b->cpu_cycle && a->port == b->port && a->pc == b->pc && a->value == b->value &&
           a->flags == b->flags && a->scanline == b->scanline && a->px == b->px;
}

/**
 * @brief Začne číslovat od počtu událostí obrazu a zapamatuje si jeho stav.
 * @param pos  Poloha; nesmí být NULL.
 * @param snap Obraz ringu; nesmí být NULL.
 * @param end  Seq příští události.
 */
static void iow_ring_pos_store(st_IOW_RING_POS *pos, const st_IOW_RING_SNAP *snap, uint64_t end)
{
    pos->valid = true;
    pos->events = snap->events;
    pos->capacity = snap->capacity;
    pos->head = snap->head;
    pos->count = snap->count;
    pos->end_seq = end;
    const st_IO_HISTORY_EVENT *newest = (snap->count > 0) ? iow_ring_snap_event(snap, snap->count - 1) : NULL;
    pos->has_newest = (newest != NULL);
    if (newest) pos->newest = *newest;
}

bool iow_ring_pos_update(st_IOW_RING_POS *pos, const st_IOW_RING_SNAP *snap)
{
    bool restart = !pos->valid || pos->events != snap->events || pos->capacity != snap->capacity || snap->count < pos->count;
    uint64_t written = 0;
    if (!restart && snap->capacity > 0) {
        /* posun místa zápisu od minulého čtení, známý jen modulo kapacita */
        written = (uint64_t)((snap->head + snap->capacity - pos->head) % snap->capacity);
        if (snap->count < snap->capacity || pos->count < pos->capacity) {
            /* ring při minulém čtení ještě nebyl plný: přírůstek počtu říká, kolik událostí opravdu přibylo
             * (plný ring ho ořízne; pak musel přibýt aspoň zbytek do kapacity) */
            const uint64_t grown = (uint64_t)(snap->count - pos->count);
            if (snap->count < snap->capacity) {
                if (written != grown) restart = true;
            } else if (written < grown) {
                restart = true;
            }
        }
        if (!restart && pos->has_newest) {
            /* nejnovější událost minulého čtení musí ležet o `written` míst před koncem; jinak ring přetekl celý */
            const st_IO_HISTORY_EVENT *e = (written < snap->count) ? iow_ring_snap_event(snap, snap->count - 1 - (size_t)written) : NULL;
            if (!iow_event_same(e, &pos->newest)) restart = true;
        }
    }
    if (restart) {
        iow_ring_pos_store(pos, snap, (uint64_t)snap->count);
        return true;
    }
    iow_ring_pos_store(pos, snap, pos->end_seq + written);
    return false;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
