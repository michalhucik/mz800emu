/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_undo.c
 * @brief Zásobník změn znaků pro okno Character Generator (viz cg_undo.h).
 *
 * Krok je jedna alokace: hlavička (popis, značka, počet znaků) a za ní pole položek
 * (index znaku, 8 bajtů před, 8 bajtů po). Odhad paměti kroku je velikost této alokace
 * (cg_undo_record_bytes()); režii alokátoru a pole ukazatelů odhad nezapočítává.
 *
 * @par Vlákna
 * Zásobník smí používat jen jedno vlákno (vlastník).
 */

#include <stdlib.h>
#include <string.h>

#include "emulator/debugger/cg/cg_undo.h"

/** @brief Položka kroku: jeden znak. */
typedef struct st_CG_UNDO_ITEM {
    uint16_t ch;                     /**< index znaku */
    uint8_t before[CG_CHAR_BYTES];   /**< bajty před změnou */
    uint8_t after[CG_CHAR_BYTES];    /**< bajty po změně */
} st_CG_UNDO_ITEM;

/**
 * @brief Krok zásobníku (hlavička a pole položek v jedné alokaci).
 *
 * Invarianty: `n >= 1`; položky jsou vzestupně podle indexu znaku a každý znak je v kroku nejvýš
 * jednou.
 */
struct st_CG_UNDO_REC {
    const char *label;       /**< popis kroku (nevlastní) */
    unsigned tag;            /**< značka cíle */
    unsigned n;              /**< počet položek */
    st_CG_UNDO_ITEM item[];  /**< položky */
};

void cg_undo_init(st_CG_UNDO *u, size_t limit)
{
    u->rec = NULL;
    u->count = 0;
    u->cap = 0;
    u->pos = 0;
    u->bytes = 0;
    u->limit = limit;
}

void cg_undo_free(st_CG_UNDO *u)
{
    for (unsigned i = 0; i < u->count; i++) free(u->rec[i]);
    free(u->rec);
    cg_undo_init(u, u->limit);
}

size_t cg_undo_record_bytes(unsigned chars)
{
    return sizeof(struct st_CG_UNDO_REC) + (size_t)chars * sizeof(st_CG_UNDO_ITEM);
}

/**
 * @brief Odstraní kroky `rec[from .. count)` a uvolní je.
 * @param u    Zásobník.
 * @param from První odstraňovaný krok.
 */
static void cg_undo_drop_from(st_CG_UNDO *u, unsigned from)
{
    for (unsigned i = from; i < u->count; i++) {
        u->bytes -= cg_undo_record_bytes(u->rec[i]->n);
        free(u->rec[i]);
        u->rec[i] = NULL;
    }
    if (u->count > from) u->count = from;
    if (u->pos > u->count) u->pos = u->count;
}

/**
 * @brief Odstraní nejstarší krok (posune ostatní o jeden dolů).
 * @param u Zásobník s aspoň jedním krokem.
 */
static void cg_undo_drop_oldest(st_CG_UNDO *u)
{
    u->bytes -= cg_undo_record_bytes(u->rec[0]->n);
    free(u->rec[0]);
    memmove(&u->rec[0], &u->rec[1], (size_t)(u->count - 1u) * sizeof(u->rec[0]));
    u->count--;
    if (u->pos > 0) u->pos--;
}

bool cg_undo_push(st_CG_UNDO *u, const char *label, unsigned tag, const uint8_t *before, const uint8_t *after, unsigned chars,
                  const st_CG_CHARSET *set)
{
    unsigned n = 0;
    for (unsigned c = 0; c < chars && c < CG_CHARS_MAX; c++) {
        if (cg_charset_has(set, c) && memcmp(&before[c * CG_CHAR_BYTES], &after[c * CG_CHAR_BYTES], CG_CHAR_BYTES) != 0) n++;
    }
    if (n == 0) return false;
    const size_t size = cg_undo_record_bytes(n);
    if (size > u->limit) return false;

    /* místo v poli ukazatelů (kroky k zopakování se zahodí až po úspěšných alokacích) */
    if (u->pos + 1u > u->cap) {
        const unsigned cap = u->cap ? u->cap * 2u : 64u;
        st_CG_UNDO_REC **p = (st_CG_UNDO_REC **)realloc(u->rec, (size_t)cap * sizeof(*p));
        if (!p) return false;
        u->rec = p;
        u->cap = cap;
    }
    st_CG_UNDO_REC *r = (st_CG_UNDO_REC *)malloc(size);
    if (!r) return false;
    r->label = label;
    r->tag = tag;
    r->n = n;
    unsigned k = 0;
    for (unsigned c = 0; c < chars && c < CG_CHARS_MAX; c++) {
        if (!cg_charset_has(set, c) || memcmp(&before[c * CG_CHAR_BYTES], &after[c * CG_CHAR_BYTES], CG_CHAR_BYTES) == 0) continue;
        r->item[k].ch = (uint16_t)c;
        memcpy(r->item[k].before, &before[c * CG_CHAR_BYTES], CG_CHAR_BYTES);
        memcpy(r->item[k].after, &after[c * CG_CHAR_BYTES], CG_CHAR_BYTES);
        k++;
    }

    cg_undo_drop_from(u, u->pos);
    u->rec[u->count++] = r;
    u->pos = u->count;
    u->bytes += size;
    /* krok sám je nejvýš limit, takže zůstane vždy aspoň on */
    while (u->bytes > u->limit && u->count > 1u) cg_undo_drop_oldest(u);
    return true;
}

/**
 * @brief Krok, který by se vrátil (zopakoval).
 * @param u    Zásobník.
 * @param redo false = vrátit, true = zopakovat.
 * @return Krok; NULL, když není.
 */
static const st_CG_UNDO_REC *cg_undo_peek(const st_CG_UNDO *u, bool redo)
{
    if (redo) return (u->pos < u->count) ? u->rec[u->pos] : NULL;
    return (u->pos > 0) ? u->rec[u->pos - 1u] : NULL;
}

bool cg_undo_can(const st_CG_UNDO *u, bool redo)
{
    return cg_undo_peek(u, redo) != NULL;
}

const char *cg_undo_label(const st_CG_UNDO *u, bool redo)
{
    const st_CG_UNDO_REC *r = cg_undo_peek(u, redo);
    return r ? r->label : NULL;
}

int cg_undo_tag(const st_CG_UNDO *u, bool redo)
{
    const st_CG_UNDO_REC *r = cg_undo_peek(u, redo);
    return r ? (int)r->tag : -1;
}

unsigned cg_undo_count(const st_CG_UNDO *u, bool redo)
{
    return redo ? u->count - u->pos : u->pos;
}

bool cg_undo_apply(const st_CG_UNDO *u, bool redo, uint8_t *data, unsigned chars, st_CG_CHARSET *changed)
{
    const st_CG_UNDO_REC *r = cg_undo_peek(u, redo);
    if (!r) return false;
    for (unsigned i = 0; i < r->n; i++) {
        if (r->item[i].ch >= chars) return false; /* ověřit celý krok dřív, než se cokoli zapíše */
    }
    for (unsigned i = 0; i < r->n; i++) {
        const st_CG_UNDO_ITEM *it = &r->item[i];
        memcpy(&data[(unsigned)it->ch * CG_CHAR_BYTES], redo ? it->after : it->before, CG_CHAR_BYTES);
        cg_charset_add(changed, it->ch);
    }
    return true;
}

void cg_undo_step(st_CG_UNDO *u, bool redo)
{
    if (!cg_undo_can(u, redo)) return;
    if (redo) u->pos++;
    else u->pos--;
}

unsigned cg_undo_conflicts(const st_CG_UNDO *u, bool redo, const uint8_t *current, unsigned chars)
{
    const st_CG_UNDO_REC *r = cg_undo_peek(u, redo);
    if (!r) return 0;
    unsigned n = 0;
    for (unsigned i = 0; i < r->n; i++) {
        const st_CG_UNDO_ITEM *it = &r->item[i];
        if (it->ch >= chars) continue;
        /* undo čeká stav po kroku, redo stav před ním */
        if (memcmp(&current[(unsigned)it->ch * CG_CHAR_BYTES], redo ? it->before : it->after, CG_CHAR_BYTES) != 0) n++;
    }
    return n;
}
