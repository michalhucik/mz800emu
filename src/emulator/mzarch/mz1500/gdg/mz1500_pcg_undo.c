/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_undo.c
 * @brief Zásobník změn znaků PCG MZ-1500 pro undo a redo okna PCG Editor (viz mz1500_pcg_undo.h).
 *
 * Záznam je jeden blok paměti: hlavička @ref st_PCG_UNDO_REC a za ní pole položek
 * @ref st_PCG_UNDO_ITEM (kód, 24 B před, 24 B po). Odhad paměti záznamu je velikost bloku
 * plus jeden ukazatel v poli zásobníku.
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra.
 *
 * @par Vlákna
 * Bez globálního stavu; zásobník smí používat jen jedno vlákno najednou.
 */

#include <stdlib.h>
#include <string.h>

#include "mz1500_pcg_undo.h"

/** @brief Jeden znak záznamu: kód a bajty před a po. */
typedef struct st_PCG_UNDO_ITEM {
    uint16_t code;                         /**< kód znaku 0 až 3FFh */
    uint8_t  before[PCG_EDIT_CHAR_BYTES];  /**< bajty před krokem (pořadí mz1500_pcg_edit_char_get()) */
    uint8_t  after[PCG_EDIT_CHAR_BYTES];   /**< bajty po kroku */
} st_PCG_UNDO_ITEM;

/**
 * @brief Záznam jednoho kroku.
 *
 * Invarianty: `n` položek `item` s navzájem různými kódy, u každé se `before` a `after` liší;
 * `n == 0` jen u záznamu, který nese paletu (`has_pal`). Blok alokuje a uvolňuje modul.
 */
struct st_PCG_UNDO_REC {
    const char *label;        /**< popis kroku (statický text volajícího, nevlastněný) */
    size_t      bytes;        /**< odhad paměti záznamu (blok + ukazatel v poli zásobníku) */
    bool        has_pal;      /**< záznam nese paletu */
    uint8_t     pal_before[8];/**< paleta před krokem (při has_pal) */
    uint8_t     pal_after[8]; /**< paleta po kroku (při has_pal) */
    unsigned    n;            /**< počet položek */
    st_PCG_UNDO_ITEM item[];  /**< položky (flexibilní pole) */
};


void mz1500_pcg_undo_init(st_PCG_UNDO *u, size_t limit)
{
    memset(u, 0, sizeof(*u));
    u->limit = limit;
}


void mz1500_pcg_undo_free(st_PCG_UNDO *u)
{
    const size_t limit = u->limit;
    for (unsigned i = 0; i < u->count; i++) free(u->rec[i]);
    free(u->rec);
    mz1500_pcg_undo_init(u, limit);
}


/**
 * @brief Odstraní záznamy [from, count) (zahození redo).
 * @param u    Zásobník.
 * @param from První odstraněný záznam.
 */
static void pcg_undo_drop_from(st_PCG_UNDO *u, unsigned from)
{
    for (unsigned i = from; i < u->count; i++) {
        u->bytes -= u->rec[i]->bytes;
        free(u->rec[i]);
        u->rec[i] = NULL;
    }
    if (from < u->count) u->count = from;
    if (u->pos > u->count) u->pos = u->count;
}


/**
 * @brief Odstraní nejstarší záznam (rec[0]) a posune ostatní.
 * @param u Zásobník s aspoň jedním záznamem.
 */
static void pcg_undo_drop_oldest(st_PCG_UNDO *u)
{
    u->bytes -= u->rec[0]->bytes;
    free(u->rec[0]);
    memmove(&u->rec[0], &u->rec[1], (size_t)(u->count - 1) * sizeof(u->rec[0]));
    u->count--;
    if (u->pos > 0) u->pos--;
}


bool mz1500_pcg_undo_push(st_PCG_UNDO *u, const char *label,
                          const uint8_t before[3][MZ1500_PCG_PLANE_SIZE], const uint8_t after[3][MZ1500_PCG_PLANE_SIZE],
                          const st_PCG_EDIT_SET *chars, const uint8_t *pal_before, const uint8_t *pal_after)
{
    if ((pal_before == NULL) != (pal_after == NULL)) return false;
    const bool has_pal = (pal_before != NULL) && memcmp(pal_before, pal_after, 8) != 0;

    /* počet skutečně změněných znaků */
    unsigned n = 0;
    uint8_t b[PCG_EDIT_CHAR_BYTES], a[PCG_EDIT_CHAR_BYTES];
    for (unsigned c = 0; c < MZ1500_PCG_CHARS; c++) {
        if (!mz1500_pcg_edit_set_has(chars, c)) continue;
        mz1500_pcg_edit_char_get(before, c, b);
        mz1500_pcg_edit_char_get(after, c, a);
        if (memcmp(b, a, sizeof(b)) != 0) n++;
    }
    if (n == 0 && !has_pal) return false;

    const size_t block = sizeof(st_PCG_UNDO_REC) + (size_t)n * sizeof(st_PCG_UNDO_ITEM);
    const size_t bytes = block + sizeof(st_PCG_UNDO_REC *);
    if (bytes > u->limit) return false;

    /* místo v poli: nejvýš pos + 1 záznamů (redo se zahodí) */
    if (u->pos + 1u > u->cap) {
        const unsigned ncap = (u->cap == 0) ? 16u : u->cap * 2u;
        st_PCG_UNDO_REC **nrec = (st_PCG_UNDO_REC **)realloc(u->rec, (size_t)ncap * sizeof(*nrec));
        if (!nrec) return false;
        u->rec = nrec;
        u->cap = ncap;
    }
    st_PCG_UNDO_REC *r = (st_PCG_UNDO_REC *)malloc(block);
    if (!r) return false;

    r->label = label;
    r->bytes = bytes;
    r->has_pal = has_pal;
    memset(r->pal_before, 0, sizeof(r->pal_before));
    memset(r->pal_after, 0, sizeof(r->pal_after));
    if (has_pal) {
        memcpy(r->pal_before, pal_before, 8);
        memcpy(r->pal_after, pal_after, 8);
    }
    r->n = 0;
    for (unsigned c = 0; c < MZ1500_PCG_CHARS && r->n < n; c++) {
        if (!mz1500_pcg_edit_set_has(chars, c)) continue;
        st_PCG_UNDO_ITEM *it = &r->item[r->n];
        mz1500_pcg_edit_char_get(before, c, it->before);
        mz1500_pcg_edit_char_get(after, c, it->after);
        if (memcmp(it->before, it->after, PCG_EDIT_CHAR_BYTES) == 0) continue;
        it->code = (uint16_t)c;
        r->n++;
    }

    pcg_undo_drop_from(u, u->pos);
    u->rec[u->count++] = r;
    u->pos = u->count;
    u->bytes += bytes;
    while (u->bytes > u->limit && u->count > 1) pcg_undo_drop_oldest(u);
    return true;
}


bool mz1500_pcg_undo_can(const st_PCG_UNDO *u, bool redo)
{
    return redo ? (u->pos < u->count) : (u->pos > 0);
}


/**
 * @brief Záznam, kterého se týká undo (rec[pos - 1]) nebo redo (rec[pos]).
 * @param u    Zásobník.
 * @param redo false = undo, true = redo.
 * @return Záznam, nebo NULL, když krok nejde.
 */
static const st_PCG_UNDO_REC *pcg_undo_target(const st_PCG_UNDO *u, bool redo)
{
    if (!mz1500_pcg_undo_can(u, redo)) return NULL;
    return redo ? u->rec[u->pos] : u->rec[u->pos - 1u];
}


const char *mz1500_pcg_undo_label(const st_PCG_UNDO *u, bool redo)
{
    const st_PCG_UNDO_REC *r = pcg_undo_target(u, redo);
    return r ? r->label : NULL;
}


unsigned mz1500_pcg_undo_count(const st_PCG_UNDO *u, bool redo)
{
    return redo ? (u->count - u->pos) : u->pos;
}


bool mz1500_pcg_undo_apply(const st_PCG_UNDO *u, bool redo, uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                           st_PCG_EDIT_SET *changed, uint8_t pal[8], bool *pal_changed)
{
    const st_PCG_UNDO_REC *r = pcg_undo_target(u, redo);
    if (pal_changed) *pal_changed = false;
    if (!r) return false;
    for (unsigned i = 0; i < r->n; i++) {
        const st_PCG_UNDO_ITEM *it = &r->item[i];
        mz1500_pcg_edit_char_set(plane, it->code, redo ? it->after : it->before, NULL);
        mz1500_pcg_edit_set_add(changed, it->code);
    }
    if (r->has_pal && pal) {
        memcpy(pal, redo ? r->pal_after : r->pal_before, 8);
        if (pal_changed) *pal_changed = true;
    }
    return true;
}


void mz1500_pcg_undo_step(st_PCG_UNDO *u, bool redo)
{
    if (!mz1500_pcg_undo_can(u, redo)) return;
    if (redo) u->pos++;
    else u->pos--;
}


unsigned mz1500_pcg_undo_conflicts(const st_PCG_UNDO *u, bool redo, const uint8_t current[3][MZ1500_PCG_PLANE_SIZE])
{
    const st_PCG_UNDO_REC *r = pcg_undo_target(u, redo);
    if (!r) return 0;
    unsigned n = 0;
    uint8_t cur[PCG_EDIT_CHAR_BYTES];
    for (unsigned i = 0; i < r->n; i++) {
        const st_PCG_UNDO_ITEM *it = &r->item[i];
        mz1500_pcg_edit_char_get(current, it->code, cur);
        if (memcmp(cur, redo ? it->before : it->after, PCG_EDIT_CHAR_BYTES) != 0) n++;
    }
    return n;
}
