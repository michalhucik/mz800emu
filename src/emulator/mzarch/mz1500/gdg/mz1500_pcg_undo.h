/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_undo.h
 * @brief Zásobník změn znaků PCG MZ-1500 pro undo a redo okna PCG Editor.
 *
 * Jeden záznam = jeden krok editace: pro každý změněný znak kód a jeho 24 bajtů před a po
 * (pořadí mz1500_pcg_edit_char_get()), volitelně paleta před a po (8 položek portu 0F1h).
 * Záznamy se ukládají jen pro znaky, které se skutečně změnily, takže tah tužkou přes dva
 * znaky stojí asi 100 bajtů.
 *
 * Paměť zásobníku hlídá mez (`limit`): po vložení záznamu se odstraňují nejstarší záznamy,
 * dokud odhad paměti všech záznamů (`bytes`) mez přesahuje. Počet záznamů mez nemá.
 *
 * Vrácení je dvoufázové: mz1500_pcg_undo_apply() zapíše bajty záznamu do rovin volajícího,
 * zásobník posune až mz1500_pcg_undo_step(). Volající (okno v režimu Live) tak posune
 * zásobník až po úspěšném zápisu do stroje.
 *
 * Čisté jádro bez závislosti na emulátoru (`<stdint.h>`, `<stdbool.h>`, `<stddef.h>`,
 * `<string.h>`, `<stdlib.h>` a modul mz1500_pcg_edit.h): jediný modul editoru, který alokuje
 * (`malloc`, `realloc`, `free`). Nemá podmínky na `MZARCH`, takže se dá testovat jako STANDALONE.
 *
 * @par Vlákna
 * Modul nemá globální stav. Zásobník @ref st_PCG_UNDO vlastní volající a smí s ním pracovat
 * jen jedno vlákno najednou (okno: vlákno UI).
 */

#ifndef MZ1500_PCG_UNDO_H
#define MZ1500_PCG_UNDO_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "mz1500_pcg_edit.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Výchozí mez paměti jednoho zásobníku (8 MB). */
#define PCG_UNDO_DEFAULT_LIMIT (8u * 1024u * 1024u)

/** @brief Záznam jednoho kroku; definice jen v mz1500_pcg_undo.c. */
typedef struct st_PCG_UNDO_REC st_PCG_UNDO_REC;

/**
 * @brief Zásobník kroků undo a redo.
 *
 * Invarianty: `pos <= count <= cap`; `rec[0]` až `rec[count - 1]` jsou platné záznamy od
 * nejstaršího; záznamy `[0, pos)` jdou vrátit (nejnovější `rec[pos - 1]`), `[pos, count)`
 * zopakovat (první `rec[pos]`); `bytes` je součet odhadů paměti záznamů `[0, count)`; po každém
 * mz1500_pcg_undo_push() platí `bytes <= limit`.
 *
 * Vlastnictví: záznamy a pole `rec` patří zásobníku, uvolní je mz1500_pcg_undo_free(). Nulová
 * struktura bez mz1500_pcg_undo_init() má mez 0 a nepřijme žádný záznam.
 */
typedef struct st_PCG_UNDO {
    st_PCG_UNDO_REC **rec;   /**< záznamy od nejstaršího (pole na haldě, NULL při cap == 0) */
    unsigned count, cap;     /**< počet záznamů a kapacita pole */
    unsigned pos;            /**< záznamy [0, pos) jdou vrátit, [pos, count) zopakovat */
    size_t   bytes, limit;   /**< paměť všech záznamů (odhad) a mez */
} st_PCG_UNDO;

/**
 * @brief Připraví prázdný zásobník.
 * @param[out] u Zásobník; nesmí být NULL. Přepíše se celý (předchozí obsah se neuvolní).
 * @param limit  Mez paměti záznamů v bajtech (obvykle @ref PCG_UNDO_DEFAULT_LIMIT).
 */
void mz1500_pcg_undo_init(st_PCG_UNDO *u, size_t limit);

/**
 * @brief Uvolní všechny záznamy a pole.
 * @param u Zásobník; nesmí být NULL.
 * @post Struktura je jako po mz1500_pcg_undo_init() se stejnou mezí (prázdná, použitelná).
 */
void mz1500_pcg_undo_free(st_PCG_UNDO *u);

/**
 * @brief Vloží jeden krok.
 *
 * Z množiny @p chars uloží jen kódy, jejichž 24 bajtů se mezi @p before a @p after liší
 * (kód, 24 B před, 24 B po). Paleta: @p pal_before i @p pal_after NULL = bez palety; obě
 * zadané = paleta se uloží, když se liší (porovnává se celých 8 bajtů).
 *
 * Po úspěšném vložení se zahodí všechny záznamy redo (`[pos, count)`), záznam se přidá na
 * vrchol (`pos == count`) a odstraňují se nejstarší záznamy, dokud `bytes > limit`.
 *
 * @param u      Zásobník; nesmí být NULL.
 * @param label  Popis kroku; jen se uloží (statický text, zásobník ho nevlastní a nekopíruje),
 *               smí být NULL.
 * @param before Roviny před krokem; nesmí být NULL.
 * @param after  Roviny po kroku; nesmí být NULL.
 * @param chars  Kandidáti na změnu; nesmí být NULL.
 * @param pal_before Paleta před krokem (8 B), nebo NULL.
 * @param pal_after  Paleta po kroku (8 B), nebo NULL.
 * @return true = záznam uložen. false = nic se neuložilo a zásobník se nezměnil (ani redo):
 *         žádný rozdíl, záznam sám větší než mez, jen jedna z palet zadaná, nebo selhání
 *         alokace.
 */
bool mz1500_pcg_undo_push(st_PCG_UNDO *u, const char *label,
                          const uint8_t before[3][MZ1500_PCG_PLANE_SIZE], const uint8_t after[3][MZ1500_PCG_PLANE_SIZE],
                          const st_PCG_EDIT_SET *chars, const uint8_t *pal_before, const uint8_t *pal_after);

/**
 * @brief Jde krok vrátit (undo), resp. zopakovat (redo)?
 * @param u    Zásobník; nesmí být NULL.
 * @param redo false = undo, true = redo.
 * @return true, když je k dispozici záznam.
 */
bool mz1500_pcg_undo_can(const st_PCG_UNDO *u, bool redo);

/**
 * @brief Popis kroku, který by se vrátil (undo) nebo zopakoval (redo).
 * @param u    Zásobník; nesmí být NULL.
 * @param redo false = undo, true = redo.
 * @return Uložený ukazatel `label` z mz1500_pcg_undo_push(); NULL, když krok nejde (nebo
 *         byl uložen NULL).
 */
const char *mz1500_pcg_undo_label(const st_PCG_UNDO *u, bool redo);

/**
 * @brief Počet kroků, které jdou vrátit, resp. zopakovat.
 * @param u    Zásobník; nesmí být NULL.
 * @param redo false = undo (`pos`), true = redo (`count - pos`).
 * @return Počet kroků.
 */
unsigned mz1500_pcg_undo_count(const st_PCG_UNDO *u, bool redo);

/**
 * @brief Zapíše bajty kroku do rovin (první fáze vrácení nebo zopakování).
 *
 * Undo zapíše bajty "před" záznamu `rec[pos - 1]`, redo bajty "po" záznamu `rec[pos]`.
 * Zásobník se **neposune** (to dělá mz1500_pcg_undo_step()).
 *
 * @param u      Zásobník; nesmí být NULL.
 * @param redo   false = undo, true = redo.
 * @param[in,out] plane Roviny, do kterých se zapíše; nesmí být NULL.
 * @param[in,out] changed Do množiny se přidají všechny kódy záznamu (i ty, jejichž bajty
 *               v @p plane už cílovou hodnotu měly); nesmí být NULL.
 * @param[out] pal Cílová paleta (8 B); zapíše se jen u záznamu s paletou. Smí být NULL
 *               (paleta se pak nezapíše).
 * @param[out] pal_changed true = záznam nese paletu a @p pal byla zapsána, jinak false.
 *               Smí být NULL.
 * @return false (nic se nezapíše), když krok nejde; jinak true.
 */
bool mz1500_pcg_undo_apply(const st_PCG_UNDO *u, bool redo, uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                           st_PCG_EDIT_SET *changed, uint8_t pal[8], bool *pal_changed);

/**
 * @brief Posune zásobník o jeden krok (druhá fáze vrácení nebo zopakování).
 * @param u    Zásobník; nesmí být NULL.
 * @param redo false = undo (`pos - 1`), true = redo (`pos + 1`).
 * @post Když krok nejde (mz1500_pcg_undo_can() je false), nic se nezmění.
 */
void mz1500_pcg_undo_step(st_PCG_UNDO *u, bool redo);

/**
 * @brief Kolik znaků kroku má v @p current jiné bajty, než krok čeká.
 *
 * Undo čeká bajty "po" záznamu `rec[pos - 1]`, redo bajty "před" záznamu `rec[pos]`. Rozdíl
 * znamená, že znak mezitím změnil někdo jiný (v okně: program ve stroji).
 *
 * @param u       Zásobník; nesmí být NULL.
 * @param redo    false = undo, true = redo.
 * @param current Současné roviny; nesmí být NULL.
 * @return Počet znaků s rozdílem; 0, když krok nejde.
 */
unsigned mz1500_pcg_undo_conflicts(const st_PCG_UNDO *u, bool redo, const uint8_t current[3][MZ1500_PCG_PLANE_SIZE]);

#ifdef __cplusplus
}
#endif

#endif /* MZ1500_PCG_UNDO_H */
