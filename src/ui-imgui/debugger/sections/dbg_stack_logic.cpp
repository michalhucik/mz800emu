/**
 * @file   dbg_stack_logic.cpp
 * @brief  Logika oken zásobníku bez ImGui (viz dbg_stack_logic.h).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <string.h>

#include "dbg_stack_logic.h"


int dbg_stack_region_find(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list, const char *name)
{
    if (!list || !name || !name[0]) return -1;
    for (int i = 0; i < list->count && i < DBGAPI_STACK_REGIONS_MAX; i++) {
        if (strncmp(list->regions[i].name, name, sizeof(list->regions[i].name)) == 0) return i;
    }
    return -1;
}


uint32_t dbg_stack_trend_samples(const st_DBGAPI_STACK_HISTORY_SAMPLE *samples, uint32_t count, uint16_t limit, uint16_t base,
                                 float *out, uint32_t out_max, uint32_t *in_region)
{
    uint32_t n = 0, total = 0;
    if (samples && out) {
        /* od nejnovějšího vzorku zpět: do výstupu jde posledních out_max vzorků v regionu */
        for (uint32_t i = count; i-- > 0;) {
            const uint16_t sp = samples[i].sp;
            if (sp < limit || sp > base) continue;
            total++;
            if (n < out_max) out[n++] = (float)sp;
        }
        /* zpět do časového pořadí (nejstarší z vybraných první) */
        for (uint32_t a = 0, b = n; a + 1 < b; a++, b--) {
            const float t = out[a];
            out[a] = out[b - 1];
            out[b - 1] = t;
        }
    }
    if (in_region) *in_region = total;
    return n;
}


/**
 * @brief Je jméno regionu složené jen z povolených znaků (stack_regions_name_is_valid() v jádře)?
 * @param name Jméno (neprázdné).
 * @return true = jen A-Z, a-z, 0-9 a "_".
 */
static bool stack_name_chars_ok(const char *name)
{
    for (const char *p = name; *p; p++) {
        const char c = *p;
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}


en_DBG_STACK_REGION_CHECK dbg_stack_region_check(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list, int edit_idx, const char *name,
                                                 uint16_t base, uint16_t limit, int *other)
{
    if (other) *other = -1;
    if (!name || !name[0]) return DBG_STACK_REGION_NAME_EMPTY;
    if (strlen(name) >= sizeof(((st_DBGAPI_STACK_REGION_INFO *)0)->name)) return DBG_STACK_REGION_NAME_LONG;
    if (!stack_name_chars_ok(name)) return DBG_STACK_REGION_NAME_CHARS;
    if (base <= limit) return DBG_STACK_REGION_RANGE;
    const int count = list ? (list->count < DBGAPI_STACK_REGIONS_MAX ? list->count : DBGAPI_STACK_REGIONS_MAX) : 0;
    if (edit_idx < 0 && count >= DBGAPI_STACK_REGIONS_MAX) return DBG_STACK_REGION_FULL;
    for (int i = 0; i < count; i++) {
        if (i == edit_idx) continue;
        if (strncmp(list->regions[i].name, name, sizeof(list->regions[i].name)) == 0) {
            if (other) *other = i;
            return DBG_STACK_REGION_NAME_DUP;
        }
    }
    /* stack_regions_check_overlap(): intervaly Limit..Base včetně; přidání i úprava (zdůvodnění v dbg_stack_logic.h) */
    for (int i = 0; i < count; i++) {
        if (i == edit_idx) continue;
        const st_DBGAPI_STACK_REGION_INFO *r = &list->regions[i];
        if (limit <= r->base && base >= r->limit) {
            if (other) *other = i;
            return DBG_STACK_REGION_OVERLAP;
        }
    }
    return DBG_STACK_REGION_OK;
}


/**
 * @brief Je rozsah Limit až Base neprázdný a volný (bez překryvu s regionem seznamu)?
 * @param list  Seznam; NULL = prázdný.
 * @param count Počet platných regionů seznamu.
 * @param base  Horní mez.
 * @param limit Dolní mez.
 * @return true = Base > Limit a žádný region se nepřekrývá.
 */
static bool stack_range_free(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list, int count, uint16_t base, uint16_t limit)
{
    if (base <= limit) return false;
    for (int i = 0; i < count; i++) {
        const st_DBGAPI_STACK_REGION_INFO *r = &list->regions[i];
        if (limit <= r->base && base >= r->limit) return false;
    }
    return true;
}


bool dbg_stack_region_suggest(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list, uint16_t pref_base, uint16_t *base, uint16_t *limit)
{
    const int count = list ? (list->count < DBGAPI_STACK_REGIONS_MAX ? list->count : DBGAPI_STACK_REGIONS_MAX) : 0;
    const uint16_t pref_limit = (pref_base >= 256) ? (uint16_t)(pref_base - 256) : 0;
    *base = pref_base;
    *limit = pref_limit;
    if (stack_range_free(list, count, pref_base, pref_limit)) return true;
    if (count == 0) return false;

    unsigned lowest = 0xFFFFu, highest = 0;
    for (int i = 0; i < count; i++) {
        if (list->regions[i].limit < lowest) lowest = list->regions[i].limit;
        if (list->regions[i].base > highest) highest = list->regions[i].base;
    }
    /* pod nejnižším regionem: sudá Base pod jeho Limitem */
    if (lowest >= 2) {
        const uint16_t b = (uint16_t)((lowest - 1u) & ~1u);
        const uint16_t l = (b >= 256) ? (uint16_t)(b - 256) : 0;
        if (stack_range_free(list, count, b, l)) {
            *base = b;
            *limit = l;
            return true;
        }
    }
    /* nad nejvyšším regionem: sudý Limit nad jeho Base */
    if (highest <= 0xFFFCu) {
        const uint16_t l = (uint16_t)((highest + 2u) & ~1u);
        const uint16_t b = (l <= 0xFFFEu - 256u) ? (uint16_t)(l + 256u) : 0xFFFEu;
        if (stack_range_free(list, count, b, l)) {
            *base = b;
            *limit = l;
            return true;
        }
    }
    *base = pref_base;
    *limit = pref_limit;
    return false;
}


void dbg_stack_region_suggest_name(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list, char *out, size_t size)
{
    if (!out || size == 0) return;
    for (int n = 0; n <= DBGAPI_STACK_REGIONS_MAX; n++) {
        snprintf(out, size, "region_%d", n);
        if (dbg_stack_region_find(list, out) < 0) return;
    }
}
