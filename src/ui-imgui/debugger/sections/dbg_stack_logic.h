/**
 * @file   dbg_stack_logic.h
 * @brief  Logika oken zásobníku bez ImGui: hledání regionu podle jména, výběr vzorků grafu Trend, kontrola formuláře regionu a návrh rozsahu a jména nového regionu.
 *
 * Funkce pracují jen nad kopiemi dat, které okna zásobníku dostávají přes
 * dbgapi (seznam regionů, historie SP). Pravidla kontroly formuláře opisují
 * pravidla jádra (stack_regions_add() a stack_regions_edit() ve
 * src/emulator/debugger/stack_regions.c), aby okno mohlo říct konkrétní
 * důvod dřív, než příkaz pošle; rozhoduje dál jádro.
 *
 * @par Vlákna
 * Libovolné vlákno; funkce nemají vlastní stav.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#ifndef DBG_STACK_LOGIC_H
#define DBG_STACK_LOGIC_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "emulator/debugger/dbgapi_cmdrq.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Největší počet vzorků, které graf Trend v okně Stack Regions ukáže (posledních). */
#define DBG_STACK_TREND_MAX 256

/**
 * @brief Výsledek kontroly formuláře Add region / Edit region.
 */
typedef enum {
    DBG_STACK_REGION_OK = 0,       /**< Formulář projde kontrolou okna (jádro ho může přesto odmítnout). */
    DBG_STACK_REGION_NAME_EMPTY,   /**< Jméno je prázdné. */
    DBG_STACK_REGION_NAME_LONG,    /**< Jméno má 32 a víc bajtů (nevejde se s ukončovací nulou). */
    DBG_STACK_REGION_NAME_CHARS,   /**< Jméno obsahuje jiný znak než písmeno A-Z, a-z, číslici nebo "_". */
    DBG_STACK_REGION_NAME_DUP,     /**< Jiný region už toto jméno má. */
    DBG_STACK_REGION_RANGE,        /**< Base není větší než Limit. */
    DBG_STACK_REGION_OVERLAP,      /**< Rozsah se překrývá s jiným regionem (přidání i úprava; jádro hlídá jen úpravu, viz dbg_stack_region_check()). */
    DBG_STACK_REGION_FULL          /**< Při přidání: všech DBGAPI_STACK_REGIONS_MAX regionů je obsazeno. */
} en_DBG_STACK_REGION_CHECK;

/**
 * @brief Najde region podle jména.
 *
 * Jméno je identita regionu: jádro dvě stejná jména nepřipustí a index se
 * po smazání nižšího regionu posouvá (jádro pole setřese).
 *
 * @param list Seznam regionů (kopie z DBGAPI_CMD_STACK_REGIONS_LIST); NULL = žádný.
 * @param name Jméno; NULL nebo prázdné = žádný.
 * @return Index regionu 0 až count - 1, nebo -1, když region s tím jménem není.
 */
int dbg_stack_region_find(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list, const char *name);

/**
 * @brief Vybere pro graf Trend posledních nejvýš @p out_max vzorků historie SP, které padnou do regionu.
 *
 * Vzorky historie jsou seřazené od nejstaršího (DBGAPI_CMD_STACK_HISTORY_GET).
 * Do výstupu jde posledních @p out_max vzorků se SP v rozsahu Limit až Base
 * (včetně), v časovém pořadí (nejstarší z vybraných první).
 *
 * @param samples   Vzorky historie; smí být NULL při @p count 0.
 * @param count     Počet vzorků.
 * @param limit     Dolní mez regionu.
 * @param base      Horní mez regionu.
 * @param[out] out  Hodnoty SP vybraných vzorků (pro graf); alespoň @p out_max prvků.
 * @param out_max   Kapacita výstupu.
 * @param[out] in_region Počet všech vzorků historie v regionu (i těch, které se do výstupu nevešly); smí být NULL.
 * @return Počet zapsaných hodnot (0 až @p out_max).
 */
uint32_t dbg_stack_trend_samples(const st_DBGAPI_STACK_HISTORY_SAMPLE *samples, uint32_t count, uint16_t limit, uint16_t base,
                                 float *out, uint32_t out_max, uint32_t *in_region);

/**
 * @brief Zkontroluje formulář přidání nebo úpravy regionu podle pravidel jádra.
 *
 * Pořadí kontrol: jméno (prázdné, dlouhé, znaky), rozsah, plný seznam (jen
 * přidání), shodné jméno jiného regionu, překryv s jiným regionem. Vrací
 * první porušené pravidlo.
 *
 * Překryv okno hlídá při přidání i při úpravě, i když jádro ho kontroluje
 * jen při úpravě (stack_regions_edit() ho odmítne, stack_regions_add() ne):
 * jádro připisuje SP i zápisy prvnímu regionu v pořadí, který adresu
 * obsahuje (stack_regions_find_by_sp()), takže pozdější region by v
 * překryvu tiše přicházel o Min a čítače Push a Pop, a dva překryté regiony
 * by už nešlo upravit (úprava kteréhokoli z nich by narazila na ten druhý).
 * Upravovaný region (@p edit_idx) se se sebou nesrovnává.
 *
 * @param list     Současný seznam regionů; NULL = prázdný.
 * @param edit_idx Index upravovaného regionu; -1 = přidání nového.
 * @param name     Jméno z formuláře; NULL = prázdné.
 * @param base     Horní mez.
 * @param limit    Dolní mez.
 * @param[out] other Index regionu, se kterým je shoda jména nebo překryv; smí být NULL (jinak -1, když žádný).
 * @return Výsledek kontroly.
 */
en_DBG_STACK_REGION_CHECK dbg_stack_region_check(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list, int edit_idx, const char *name,
                                                 uint16_t base, uint16_t limit, int *other);

/**
 * @brief Navrhne rozsah pro nový region, který se nepřekrývá s žádným regionem seznamu.
 *
 * Postup (první vyhovující varianta vyhraje):
 * 1. preferovaný rozsah: Base = @p pref_base, Limit = Base - 256 (nejníž 0);
 * 2. pod nejnižším regionem: Base = nejbližší sudá adresa pod jeho Limitem,
 *    Limit = Base - 256 (nejníž 0);
 * 3. nad nejvyšším regionem: Limit = nejbližší sudá adresa nad jeho Base,
 *    Base = Limit + 256 (nejvýš 0xFFFE).
 * Sudé meze odpovídají sudému SP, se kterým zásobník obvykle pracuje.
 *
 * @param list      Současný seznam regionů; NULL nebo prázdný = preferovaný rozsah platí vždy (je-li Base > Limit).
 * @param pref_base Preferovaná horní mez (SP nebo 0x10F0 po resetu).
 * @param[out] base  Navržená horní mez; nesmí být NULL.
 * @param[out] limit Navržená dolní mez; nesmí být NULL.
 * @return true = navržený rozsah má Base > Limit a s žádným regionem se nepřekrývá;
 *         false = volný rozsah není ani pod, ani nad regiony (výstup je pak preferovaný rozsah).
 */
bool dbg_stack_region_suggest(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list, uint16_t pref_base, uint16_t *base, uint16_t *limit);

/**
 * @brief Navrhne jméno nového regionu "region_N" s nejmenším N, které žádný region seznamu nemá.
 *
 * @param list Současný seznam regionů; NULL = prázdný.
 * @param[out] out Výstup; nesmí být NULL.
 * @param size Velikost výstupu (alespoň 16 bajtů, jinak se jméno zkrátí).
 */
void dbg_stack_region_suggest_name(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list, char *out, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* DBG_STACK_LOGIC_H */
