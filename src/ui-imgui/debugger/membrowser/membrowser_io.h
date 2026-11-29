/**
 * @file membrowser_io.h
 * @brief Emu backend wrapper kolem dbgapi_regions_* pro Memory Browser.
 *
 * Implementuje st_HEX_VIEW_BACKEND vtable nad debug API regiony. Tento
 * soubor je JEDINÉ místo v Memory Browser kódu, kde se volá
 * dbgapi_regions_read/write/enumerate. Core hex view + ostatní moduly
 * hex_view_backend abstrakci NESMÍ obejít.
 *
 * Page cache: regiony nad 32 KB kromě Logical Z80 a RAM se čtou po
 * stránkách 16 KB (LRU, 16 stránek). Cache platí jen do dalšího
 * membrowser_io_refresh_regions() (jeden snímek okna), protože zápis mimo
 * Memory Browser (emulovaný program, snapshot, MCP) nepozná (V182).
 *
 * Seznam regionů: každý snímek nový výčet, snapshot instance je jeho kopie.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef MEMBROWSER_IO_H
#define MEMBROWSER_IO_H

#include <stdint.h>
#include <stdbool.h>

#include "hex_view_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

/* dbgapi_regions.h forward typedef bez include do hlavičky. */
struct st_REGION_DESC;

/**
 * @brief Snapshot seznamu regionů jedné instance (okna).
 *
 * Drží vlastní kopii výsledku dbgapi_regions_enumerate_dup (všechny regiony
 * sestavy, bez stropu na počet). UI ho čte read-only. Refresh jiné instance
 * tento snapshot neuvolní; zastará jen ID regionů (platí v rámci jednoho
 * výčtu), proto kód, který čte snapshot mimo kreslení jeho okna, volá
 * membrowser_io_snapshot_revalidate().
 *
 * Invarianty: `items` je NULL, nebo pole `count` prvků alokované tímto
 * modulem; `generation` je 0 u nenaplněného snapshotu.
 * Vlastnictví: pole `items` patří snapshotu; uvolní ho další refresh
 * téhož snapshotu nebo membrowser_io_snapshot_release().
 */
typedef struct st_MEMBROWSER_REGION_SNAPSHOT
{
    int count;                              /**< Skutečný počet enumerated regionů. */
    struct st_REGION_DESC *items;           /**< Vlastní kopie pole z dbgapi_regions_enumerate_dup (g_malloc). */
    uint64_t generation;                    /**< Pořadí výčtu, ze kterého snapshot pochází (0 = nenaplněný). */
} st_MEMBROWSER_REGION_SNAPSHOT;

/**
 * @brief Refresh region snapshot (volá se per frame nebo on demand).
 *
 * Nový výčet přes dbgapi_regions_enumerate_dup (všechny regiony, bez
 * stropu) se stane současným výčtem modulu (podle něj čte backend velikost
 * a druh regionu) a snapshot @p out dostane jeho vlastní kopii; předchozí
 * pole snapshotu se uvolní. Snapshoty ostatních instancí zůstávají platné.
 *
 * @param[in,out] out Snapshot (NESmí být NULL); nulový nebo dříve naplněný
 *                    touto funkcí (jinak se uvolní neplatný ukazatel).
 * @return Počet enumerated regionů (0 = žádný nebo selhání alokace).
 * @pre Jen UI vlákno.
 * @post membrowser_io_snapshot_is_current(out) platí, pokud výčet něco vrátil.
 */
int membrowser_io_refresh_regions ( st_MEMBROWSER_REGION_SNAPSHOT *out );

/**
 * @brief Uvolní pole snapshotu.
 *
 * Volá vlastník snapshotu při zániku (instance okna Memory Browseru,
 * dočasný snapshot editoru PCG).
 *
 * @param snap Snapshot; NULL = nic.
 * @pre Jen UI vlákno.
 * @post `snap->items` je NULL, `count` a `generation` 0.
 */
void membrowser_io_snapshot_release ( st_MEMBROWSER_REGION_SNAPSHOT *snap );

/**
 * @brief Pochází snapshot z posledního výčtu regionů?
 *
 * ID regionů platí jen v rámci jednoho výčtu a backend
 * (membrowser_io_make_emu_backend()) je čte proti poslednímu výčtu modulu.
 * Snapshot, který od svého naplnění zažil cizí refresh (jiná instance
 * Memory Browseru, editor PCG), je dál čitelný, ale jeho ID se nemusí
 * shodovat s posledním výčtem.
 *
 * @param snap Snapshot; NULL = false.
 * @return true = snapshot je z posledního výčtu (ID platí); false = snapshot
 *         je zastaralý nebo nenaplněný.
 * @pre Jen UI vlákno.
 */
bool membrowser_io_snapshot_is_current ( const st_MEMBROWSER_REGION_SNAPSHOT *snap );

/**
 * @brief Obnoví snapshot, pokud není současný.
 *
 * Pro kód, který snapshot čte mimo kreslení okna, jež ho naplnilo (dotazy
 * z jiných oken): mezitím mohl proběhnout cizí refresh a ID regionů ve
 * snapshotu nemusí odpovídat poslednímu výčtu, podle kterého čte backend.
 *
 * @param snap Snapshot; nesmí být NULL.
 * @return true = snapshot byl zastaralý a funkce ho obnovila
 *         (membrowser_io_refresh_regions()); false = byl současný.
 * @pre Jen UI vlákno.
 * @post Snapshot ukazuje na současný buffer (při selhání výčtu regionů má
 *       count 0 a items NULL).
 */
bool membrowser_io_snapshot_revalidate ( st_MEMBROWSER_REGION_SNAPSHOT *snap );

/**
 * @brief Najde region_id v aktuálním snapshotu dle (kind, sub_id).
 *
 * @param snap Snapshot z membrowser_io_refresh_regions().
 * @param kind en_REGION_KIND.
 * @param sub_id Disambiguator.
 * @return region_id (>=0) nebo -1 pokud nenalezen / disconnected.
 */
int membrowser_io_find_region ( const st_MEMBROWSER_REGION_SNAPSHOT *snap,
                                int kind, int sub_id );

/**
 * @brief Inicializuje st_HEX_VIEW_BACKEND vtable pro emu region.
 *
 * Vyplní function pointery a nastaví ctx = (void*)(intptr_t)region_id.
 * Backend deleguje na dbgapi_regions_read/write/enumerate.
 *
 * Lifetime: backend struct vlastní caller (typicky stack allokovaná
 * v render path); function pointery zůstávají platné po celou session.
 *
 * @param[out] be         Backend struct (NESmí být NULL).
 * @param[in]  region_id  Region ID z aktuálního enumerate snapshotu.
 * @param[in]  is_writable Writable flag z st_REGION_DESC.writable (false =
 *                         write_bytes bude no-op vracející -1).
 */
void membrowser_io_make_emu_backend ( st_HEX_VIEW_BACKEND *be,
                                      int region_id, bool is_writable );

/**
 * @brief Invalidate kompletní page cache (V0-leftovers F5).
 *
 * Volat při:
 *   - emu pause/resume (banking mohlo změnit fyzickou paměť)
 *   - explicit edit přes write_bytes (cache page by jinak vracela starou
 *     hodnotu - membrowser_io_write_bytes řeší auto-invalidate ovlivněné
 *     stránky, full flush je pro vnější změny)
 *   - encoding change (encoding sám o sobě page data nemění, ale uživatel
 *     očekává fresh view; per V0-leftovers brief explicit požadavek)
 *   - každý refresh snapshotu regionů (volá ho membrowser_io_refresh_regions
 *     sama: data regionu mohl změnit zápis mimo Memory Browser, V182)
 *
 * Bezpečné volat z UI vlákna, no-op pokud cache prázdná.
 */
void membrowser_io_cache_invalidate_all ( void );

/**
 * @brief Page cache statistiky pro UI debug/status (V0-leftovers F5).
 *
 * @param[out] out_pages_used  Počet aktuálně držených stránek v cache.
 * @param[out] out_pages_max   Maximální počet stránek (LRU capacity).
 * @param[out] out_hits        Cumulative hit count od init/invalidate.
 * @param[out] out_misses      Cumulative miss count.
 */
void membrowser_io_cache_stats ( int *out_pages_used, int *out_pages_max,
                                 uint64_t *out_hits, uint64_t *out_misses );

#ifdef __cplusplus
}
#endif

#endif /* MEMBROWSER_IO_H */
