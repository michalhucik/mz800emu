/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_undo.h
 * @brief Zásobník změn znaků (undo / redo) pro okno Character Generator.
 *
 * Krok nese jen znaky, které se změnily: pro každý index znaku a 8 bajtů před a po změně (asi
 * 18 bajtů na znak), k tomu popis kroku a značku cíle (zdroj okna, do kterého se zapisovalo).
 * Paměť všech kroků hlídá mez (`limit`); po vložení kroku se odstraní nejstarší kroky, dokud je
 * odhad paměti nad mezí.
 *
 * Návrat a zopakování jsou dvoufázové: cg_undo_apply() zapíše bajty kroku do pracovní kopie
 * volajícího (zásobník se nemění), volající je zapíše do stroje a teprve po úspěchu posune
 * zásobník cg_undo_step(). Při selhání zápisu tak zásobník odpovídá stavu stroje.
 *
 * Čisté jádro bez závislosti na emulátoru: nemá podmínky na `MZARCH`, nepoužívá lokalizaci.
 * Jako jediný modul okna alokuje (`malloc`, `realloc`, `free`).
 *
 * @par Vlákna
 * Zásobník vlastní volající a smí ho používat jen jedno vlákno (okno: UI vlákno). Funkce nemají
 * vlastní stav mimo zásobník.
 */

#ifndef CG_UNDO_H
#define CG_UNDO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "emulator/debugger/cg/cg_edit.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Výchozí mez paměti zásobníku: 1 MiB (tisíce kroků po několika znacích). */
#define CG_UNDO_DEFAULT_LIMIT (1u * 1024u * 1024u)

/** @brief Krok zásobníku (definice jen v cg_undo.c). */
typedef struct st_CG_UNDO_REC st_CG_UNDO_REC;

/**
 * @brief Zásobník změn.
 *
 * Invarianty: `pos <= count <= cap`; kroky `rec[0 .. pos)` jdou vrátit (nejnovější `rec[pos - 1]`),
 * kroky `rec[pos .. count)` zopakovat (nejbližší `rec[pos]`); `bytes` je součet odhadu paměti
 * všech kroků (cg_undo_record_bytes()) a po cg_undo_push() platí `bytes <= limit`. Vlastník:
 * volající; kroky a pole `rec` vlastní zásobník (uvolní je cg_undo_free()).
 */
typedef struct st_CG_UNDO {
    st_CG_UNDO_REC **rec; /**< kroky od nejstaršího (malloc, vlastní zásobník) */
    unsigned count;       /**< počet kroků */
    unsigned cap;         /**< velikost pole `rec` */
    unsigned pos;         /**< hranice mezi kroky k vrácení a k zopakování */
    size_t bytes;         /**< paměť všech kroků (odhad) */
    size_t limit;         /**< mez paměti */
} st_CG_UNDO;

/**
 * @brief Prázdný zásobník s mezí paměti.
 * @param u     Zásobník; nesmí být NULL (předchozí obsah se neuvolní).
 * @param limit Mez paměti v bajtech (např. @ref CG_UNDO_DEFAULT_LIMIT).
 */
void cg_undo_init(st_CG_UNDO *u, size_t limit);

/**
 * @brief Uvolní všechny kroky; zásobník je pak jako po cg_undo_init() se stejnou mezí.
 * @param u Zásobník; nesmí být NULL.
 */
void cg_undo_free(st_CG_UNDO *u);

/**
 * @brief Odhad paměti kroku se zadaným počtem znaků (hlavička kroku a položky znaků).
 * @param chars Počet znaků kroku.
 * @return Bajty, které krok započte do `bytes`.
 */
size_t cg_undo_record_bytes(unsigned chars);

/**
 * @brief Uloží jeden krok.
 *
 * Z množiny @p set uloží jen znaky, které se mezi @p before a @p after liší (index, 8 bajtů
 * před, 8 bajtů po); znaky s indexem `>= chars` se přeskočí. Uložený krok zahodí kroky
 * k zopakování. Po vložení se odstraní nejstarší kroky, dokud je `bytes > limit`.
 *
 * @param u      Zásobník; nesmí být NULL.
 * @param label  Popis kroku (statický text, klíč pro překlad); zásobník ho nevlastní a jen uloží ukazatel.
 * @param tag    Značka cíle kroku (např. zdroj okna).
 * @param before Data před změnou (`chars * 8` bajtů); nesmí být NULL.
 * @param after  Data po změně (`chars * 8` bajtů); nesmí být NULL.
 * @param chars  Počet znaků dat.
 * @param set    Kandidáti změny; nesmí být NULL.
 * @return false (nic se neuloží, kroky k zopakování zůstanou) = žádný rozdíl, krok větší než
 *         mez, selhání alokace.
 */
bool cg_undo_push(st_CG_UNDO *u, const char *label, unsigned tag, const uint8_t *before, const uint8_t *after, unsigned chars,
                  const st_CG_CHARSET *set);

/**
 * @brief Jde vrátit (zopakovat) krok?
 * @param u    Zásobník; nesmí být NULL.
 * @param redo false = vrátit, true = zopakovat.
 * @return true = krok je.
 */
bool cg_undo_can(const st_CG_UNDO *u, bool redo);

/**
 * @brief Popis kroku, který by se vrátil (zopakoval).
 * @param u    Zásobník; nesmí být NULL.
 * @param redo false = vrátit, true = zopakovat.
 * @return Popis z cg_undo_push(); NULL, když krok není.
 */
const char *cg_undo_label(const st_CG_UNDO *u, bool redo);

/**
 * @brief Značka cíle kroku, který by se vrátil (zopakoval).
 * @param u    Zásobník; nesmí být NULL.
 * @param redo false = vrátit, true = zopakovat.
 * @return Značka z cg_undo_push(); -1, když krok není.
 */
int cg_undo_tag(const st_CG_UNDO *u, bool redo);

/**
 * @brief Počet kroků k vrácení (zopakování).
 * @param u    Zásobník; nesmí být NULL.
 * @param redo false = vrátit, true = zopakovat.
 * @return Počet kroků.
 */
unsigned cg_undo_count(const st_CG_UNDO *u, bool redo);

/**
 * @brief Zapíše bajty kroku do dat (undo: stav před, redo: stav po); zásobník se neposune.
 *
 * @param u       Zásobník; nesmí být NULL.
 * @param redo    false = vrátit, true = zopakovat.
 * @param data    Data (`chars * 8` bajtů); nesmí být NULL.
 * @param chars   Počet znaků dat.
 * @param changed Do množiny se přidají znaky kroku; nesmí být NULL.
 * @return false (nic se nezmění) = krok není, nebo index znaku kroku `>= chars`.
 */
bool cg_undo_apply(const st_CG_UNDO *u, bool redo, uint8_t *data, unsigned chars, st_CG_CHARSET *changed);

/**
 * @brief Posune zásobník o jeden krok (po úspěšném zápisu kroku z cg_undo_apply()).
 * @param u    Zásobník; nesmí být NULL.
 * @param redo false = krok vrácen, true = krok zopakován; když krok není, nic.
 */
void cg_undo_step(st_CG_UNDO *u, bool redo);

/**
 * @brief Kolik znaků kroku má v @p current jiné bajty, než krok čeká (undo: stav po, redo: stav před).
 *
 * Nenulový výsledek znamená, že znak mezitím změnil někdo jiný (program ve stroji).
 *
 * @param u       Zásobník; nesmí být NULL.
 * @param redo    false = vrátit, true = zopakovat.
 * @param current Současná data (`chars * 8` bajtů); nesmí být NULL.
 * @param chars   Počet znaků dat; znaky kroku s indexem `>= chars` se nepočítají.
 * @return Počet znaků; 0, když krok není.
 */
unsigned cg_undo_conflicts(const st_CG_UNDO *u, bool redo, const uint8_t *current, unsigned chars);

#ifdef __cplusplus
}
#endif

#endif /* CG_UNDO_H */
