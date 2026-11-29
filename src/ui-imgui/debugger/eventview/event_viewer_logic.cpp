/**
 * @file   event_viewer_logic.cpp
 * @brief  Logika okna Events bez ImGui (viz event_viewer_logic.h).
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

#include "event_viewer_logic.h"

bool evw_ring_pos_update(st_EVW_RING_POS *pos, unsigned segment, uint64_t next_seq, size_t count)
{
    bool changed = !pos->valid || pos->segment != segment;
    if (changed) {
        /* nový segment: po importu je počet událostí větší než čítač ringu, posun rozdíl vyrovná */
        pos->base = (count > next_seq) ? (uint64_t)count - next_seq : 0;
        pos->segment = segment;
        pos->valid = true;
    }
    uint64_t end = next_seq + pos->base;
    if (end < count) {
        /* čítač pod počtem událostí uvnitř segmentu: dosavadní čísla nelze udržet */
        pos->base = (uint64_t)count - next_seq;
        end = count;
        changed = true;
    }
    pos->end_seq = end;
    pos->count = count;
    return changed;
}

int64_t evw_seq_to_index(uint64_t seq, uint64_t end_seq, size_t count)
{
    if (seq == EVW_SEQ_NONE || count > end_seq) return -1;
    const uint64_t first = end_seq - count;
    if (seq < first || seq >= end_seq) return -1;
    return (int64_t)(seq - first);
}

uint64_t evw_index_to_seq(size_t idx, uint64_t end_seq, size_t count)
{
    if (idx >= count || count > end_seq) return EVW_SEQ_NONE;
    return end_seq - count + idx;
}

size_t st_EVW_SEQ_LIST::trim(uint64_t first_seq)
{
    const size_t old_head = head;
    while (head < seqs.size() && seqs[head] < first_seq) head++;
    const size_t dropped = head - old_head;
    /* zhutnění, až je mrtvá část delší než živá (posun paměti se tak rozpočítá na odebrané položky) */
    if (head > 0 && head >= seqs.size() - head) {
        seqs.erase(seqs.begin(), seqs.begin() + (std::ptrdiff_t)head);
        head = 0;
    }
    return dropped;
}

size_t st_EVW_SEQ_LIST::lower_bound(uint64_t seq) const
{
    size_t lo = 0, hi = size();
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (at(mid) < seq) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

int64_t st_EVW_SEQ_LIST::find(uint64_t seq) const
{
    const size_t i = lower_bound(seq);
    return (i < size() && at(i) == seq) ? (int64_t)i : -1;
}
