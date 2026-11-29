/**
 * @file membrowser_io.cpp
 * @brief Emu backend wrapper kolem dbgapi_regions_* - implementace.
 *
 * Jediné místo v Memory Browser kódu kde se volá dbgapi_regions_*.
 * Core hex view chodí pres st_HEX_VIEW_BACKEND vtable.
 *
 * Zápisy jdou přes CMDRQ frontu (DBGAPI_CMD_REGIONS_WRITE), vykoná je
 * emu vlákno. Čtení zůstává přímé z UI vlákna (živý náhled bez pauzy,
 * viz dbgapi_regions.c "Thread safety"); u regionu LOGICAL může čtení
 * E001 v režimu MZ-700 posunout autotype ukazatel 8255 (známá výhrada).
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "membrowser_io.h"

#include <cstring>
#include <cstdint>

extern "C" {
#include "emulator/debugger/dbgapi_regions.h"
}
/* dbgapi_ui.h má vlastní extern "C" a tahá glib.h (C++ šablony), proto
 * mimo blok extern "C". */
#include "emulator/debugger/dbgapi_ui.h"


/**
 * @brief Limit (ms) čekání zápisu Memory Browseru na vyzvednutí emu vláknem.
 *
 * Zápis jde přes CMDRQ frontu (viz emu_backend_write). V pauze ji emu
 * vlákno obslouží hned (paused smyčka čeká na podmínku fronty), za běhu
 * na nejbližším konci snímku (~20 ms při 100 %). 1 s pokrývá i výrazně
 * zpomalenou emulaci; při překročení se zápis zruší a NEprovede (hex view
 * ukáže "Write failed"). Hodnota je zvolená úvahou, ne měřením
 * [neověřeno].
 */
#define MEMBROWSER_WRITE_TIMEOUT_MS 1000

/* Poslední výčet regionů (dbgapi_regions_enumerate_dup), refresh ho nahradí.
 * Čte ho jen tento modul (backend: velikost a druh regionu podle ID);
 * snapshoty instancí mají vlastní kopie (V170: dřív ukazovaly všechny sem
 * a refresh jedné instance uvolnil pole, které četly ostatní). */
static st_REGION_DESC *s_regions_buf = NULL;  /* g_free, nahrazuje ho refresh */
static int s_regions_count = 0;
/* Pořadí posledního výčtu; snapshot z téhož výčtu má stejnou generation. */
static uint64_t s_regions_generation = 0;


/* ===========================================================================
 *  Page cache (V0-leftovers F5)
 * ---------------------------------------------------------------------------
 *  16 KB chunks, LRU eviction, klíč (region_id, page_offset).
 *  Cíl: eliminovat per-row dbgapi_regions_read call lag při scrollování
 *  Ramdisk 16 MB (4 GB volání během dlouhého scrollu).
 *
 *  Capacity: 16 stránek × 16 KB = 256 KB residentní paměť. Pokrývá 8×
 *  visible viewport (typicky <2 KB visible) + scroll lookahead. Pro
 *  Memext (32 × 4 KB = 128 KB) a Ramdisk STD (256 × 64 KB = 16 MB)
 *  random access hraje cache do karet.
 *
 *  LRU: monotonní access counter, eviction = lowest counter.
 *  Invalidate granularity: full flush (jednoduché, dost rychlé pro velikost),
 *  při každém membrowser_io_refresh_regions (V182): cache šetří čtení po
 *  řádcích v rámci snímku, mezi snímky se data čtou znovu.
 * ========================================================================= */

#define MB_CACHE_PAGE_SIZE   (16 * 1024)   /**< 16 KB - chunky alignment. */
#define MB_CACHE_PAGES       16             /**< LRU capacity (256 KB total). */

typedef struct {
    int region_id;          /**< -1 = slot prázdný. */
    uint64_t page_offset;   /**< Začátek stránky v rámci regionu (align 16 KB). */
    uint64_t lru_tick;      /**< Monotonní counter pro LRU (0 = unused). */
    int valid_bytes;        /**< Kolik bajtů v stránce je platných (poslední stránka < page_size). */
    uint8_t data[MB_CACHE_PAGE_SIZE];
} st_MB_CACHE_PAGE;

static st_MB_CACHE_PAGE s_cache[MB_CACHE_PAGES];
static uint64_t s_cache_tick = 0;     /**< Globální monotonní tick. */
static uint64_t s_cache_hits = 0;
static uint64_t s_cache_misses = 0;
static bool s_cache_initialized = false;


/* Inicializace cache - vynuluje slot region_id na -1 (= prázdný). */
static void cache_init_if_needed ( void )
{
    if ( s_cache_initialized ) return;
    for ( int i = 0; i < MB_CACHE_PAGES; i++ ) {
        s_cache[i].region_id = -1;
        s_cache[i].page_offset = 0;
        s_cache[i].lru_tick = 0;
        s_cache[i].valid_bytes = 0;
    }
    s_cache_initialized = true;
}


/* Najde slot s daným (region_id, page_offset). Vrací index nebo -1. */
static int cache_find ( int region_id, uint64_t page_offset )
{
    for ( int i = 0; i < MB_CACHE_PAGES; i++ ) {
        if ( s_cache[i].region_id == region_id
                && s_cache[i].page_offset == page_offset ) {
            return i;
        }
    }
    return -1;
}


/* LRU eviction - vrátí index slotu s nejmenším lru_tick (= nejstarší).
 * Prázdný slot (region_id=-1) má lru_tick=0 a vyhraje hned. */
static int cache_pick_victim ( void )
{
    int victim = 0;
    uint64_t min_tick = s_cache[0].lru_tick;
    for ( int i = 1; i < MB_CACHE_PAGES; i++ ) {
        if ( s_cache[i].lru_tick < min_tick ) {
            min_tick = s_cache[i].lru_tick;
            victim = i;
        }
    }
    return victim;
}


/* Naplní cache slot daty z dbgapi_regions_read. */
static void cache_fill_page ( int slot, int region_id, uint64_t page_offset,
                              uint64_t region_size )
{
    s_cache[slot].region_id = region_id;
    s_cache[slot].page_offset = page_offset;
    s_cache[slot].lru_tick = ++s_cache_tick;

    uint64_t end = page_offset + MB_CACHE_PAGE_SIZE;
    if ( end > region_size ) end = region_size;
    uint32_t to_read = ( uint32_t ) ( end - page_offset );
    if ( to_read > MB_CACHE_PAGE_SIZE ) to_read = MB_CACHE_PAGE_SIZE;

    int got = dbgapi_regions_read ( region_id, ( uint32_t ) page_offset,
                                     s_cache[slot].data, to_read );
    if ( got < 0 ) got = 0;
    s_cache[slot].valid_bytes = got;
    /* Pokud read vrátil méně, doplníme 0 do zbytku stránky (vrátí se
     * jako 0x00 čtenářům - konzistentní s emu_backend_read fallback). */
    if ( got < ( int ) to_read ) {
        std::memset ( s_cache[slot].data + got, 0, to_read - got );
        s_cache[slot].valid_bytes = to_read;
    }
}


/* Read přes cache: split request na stránky, fetch missing, vrátit data.
 * Nahrazuje dbgapi_regions_read v emu_backend_read pro region size > 64 KB
 * (malé regiony nepotřebují cache, jednoduchý read je rychlejší). */
static int cache_read ( int region_id, uint64_t offset, uint8_t *out,
                        uint32_t len, uint64_t region_size )
{
    cache_init_if_needed ( );
    if ( offset >= region_size ) return 0;
    if ( offset + len > region_size ) len = ( uint32_t ) ( region_size - offset );

    uint32_t copied = 0;
    while ( copied < len ) {
        uint64_t pos = offset + copied;
        uint64_t page_off = pos & ~( uint64_t ) ( MB_CACHE_PAGE_SIZE - 1 );
        uint32_t page_pos = ( uint32_t ) ( pos - page_off );
        uint32_t chunk = MB_CACHE_PAGE_SIZE - page_pos;
        if ( chunk > len - copied ) chunk = len - copied;

        int slot = cache_find ( region_id, page_off );
        if ( slot < 0 ) {
            s_cache_misses++;
            slot = cache_pick_victim ( );
            cache_fill_page ( slot, region_id, page_off, region_size );
        } else {
            s_cache_hits++;
            s_cache[slot].lru_tick = ++s_cache_tick;
        }

        if ( page_pos + chunk > ( uint32_t ) s_cache[slot].valid_bytes ) {
            /* Chunk přesahuje valid_bytes (= za koncem regionu) - zkrať.
             * Nemělo by nastat po clamp na region_size výše. */
            chunk = ( uint32_t ) s_cache[slot].valid_bytes - page_pos;
            if ( chunk == 0 ) break;
        }
        std::memcpy ( out + copied, s_cache[slot].data + page_pos, chunk );
        copied += chunk;
    }
    return ( int ) copied;
}


/* Invalidate konkrétní oblast (po write_bytes) - smaže ovlivněné stránky. */
static void cache_invalidate_range ( int region_id, uint64_t offset, uint32_t len )
{
    cache_init_if_needed ( );
    uint64_t end = offset + len;
    for ( int i = 0; i < MB_CACHE_PAGES; i++ ) {
        if ( s_cache[i].region_id != region_id ) continue;
        uint64_t p_start = s_cache[i].page_offset;
        uint64_t p_end = p_start + MB_CACHE_PAGE_SIZE;
        if ( offset < p_end && end > p_start ) {
            /* Overlap - invalidate slot. */
            s_cache[i].region_id = -1;
            s_cache[i].lru_tick = 0;
            s_cache[i].valid_bytes = 0;
        }
    }
}


extern "C" void membrowser_io_cache_invalidate_all ( void )
{
    cache_init_if_needed ( );
    for ( int i = 0; i < MB_CACHE_PAGES; i++ ) {
        s_cache[i].region_id = -1;
        s_cache[i].lru_tick = 0;
        s_cache[i].valid_bytes = 0;
    }
    s_cache_hits = 0;
    s_cache_misses = 0;
}


extern "C" void membrowser_io_cache_stats ( int *out_pages_used, int *out_pages_max,
                                            uint64_t *out_hits, uint64_t *out_misses )
{
    if ( out_pages_max ) *out_pages_max = MB_CACHE_PAGES;
    if ( out_pages_used ) {
        int used = 0;
        for ( int i = 0; i < MB_CACHE_PAGES; i++ ) {
            if ( s_cache[i].region_id >= 0 ) used++;
        }
        *out_pages_used = used;
    }
    if ( out_hits ) *out_hits = s_cache_hits;
    if ( out_misses ) *out_misses = s_cache_misses;
}


extern "C" int membrowser_io_refresh_regions ( st_MEMBROWSER_REGION_SNAPSHOT *out )
{
    if ( !out ) return 0;

    int n = 0;
    st_REGION_DESC *fresh = dbgapi_regions_enumerate_dup ( &n );
    g_free ( s_regions_buf );
    s_regions_buf = fresh;
    if ( !s_regions_buf ) n = 0;
    s_regions_count = n;

    /* Stránková cache platí jen do dalšího obnovení (= jeden snímek okna).
     * Do regionu mohl mezitím zapsat emulovaný program, načtený snapshot
     * nebo MCP, a to cache nepozná (V182: dřív ji zneplatnil jen vlastní
     * zápis, změna kódování nebo změna struktury seznamu regionů, takže
     * náhled Ramdisku ukazoval stará data). V rámci snímku cache dál
     * šetří čtení po řádcích: jedno čtení na stránku 16 KB. */
    membrowser_io_cache_invalidate_all ( );

    s_regions_generation++;

    /* Vlastní kopie pro snapshot volajícího; předchozí kopie téhož
     * snapshotu se uvolní, kopie jiných snapshotů zůstávají. */
    g_free ( out->items );
    out->items = ( n > 0 )
                     ? ( st_REGION_DESC * ) g_memdup2 ( s_regions_buf, ( gsize ) n * sizeof ( st_REGION_DESC ) )
                     : NULL;
    out->count = out->items ? n : 0;
    out->generation = s_regions_generation;
    return out->count;
}


extern "C" void membrowser_io_snapshot_release ( st_MEMBROWSER_REGION_SNAPSHOT *snap )
{
    if ( !snap ) return;
    g_free ( snap->items );
    snap->items = NULL;
    snap->count = 0;
    snap->generation = 0;
}


extern "C" bool membrowser_io_snapshot_is_current ( const st_MEMBROWSER_REGION_SNAPSHOT *snap )
{
    /* Snapshot má vlastní kopii, takže se dá číst vždy; tady jde jen o to,
     * zda jeho ID odpovídají poslednímu výčtu, podle kterého čte backend. */
    return snap && snap->items && snap->generation == s_regions_generation;
}


extern "C" bool membrowser_io_snapshot_revalidate ( st_MEMBROWSER_REGION_SNAPSHOT *snap )
{
    if ( membrowser_io_snapshot_is_current ( snap ) ) return false;
    membrowser_io_refresh_regions ( snap );
    return true;
}


extern "C" int membrowser_io_find_region ( const st_MEMBROWSER_REGION_SNAPSHOT *snap,
                                           int kind, int sub_id )
{
    if ( !snap || !snap->items ) return -1;

    for ( int i = 0; i < snap->count; i++ ) {
        const st_REGION_DESC *r = &snap->items[i];
        if ( ( int ) r->kind == kind && r->sub_id == sub_id ) {
            /* connected=0 znamená disconnected HW - chovejme se jako
             * region neexistuje. Volající fallne back na LOGICAL. */
            if ( !r->connected ) return -1;
            return r->id;
        }
    }
    return -1;
}


/* ---- Backend vtable implementace --------------------------------------- */


/* Region size threshold pro zapnutí page cache - regiony pod tímto limitem
 * jsou dost malé na to, aby raw dbgapi_regions_read bylo rychlejší než
 * cache lookup. Memext bank (4 KB), VRAM plane (8 KB), CG-ROM (4 KB)
 * → bez cache. Ramdisk STD bank (64 KB), PEZIK (512 KB), celá Ramdisk
 * agregace 16 MB → s cache. */
#define MB_CACHE_REGION_SIZE_THRESHOLD  (32u * 1024u)


/* Read wrapper: ctx = (void*)(intptr_t)region_id. Pro velké regiony
 * (> 32 KB) jde přes 16 KB page cache, jinak direct call na dbgapi.
 *
 * Výjimka: REGION_KIND_LOGICAL (= banking-aware Z80 view 64 KB) cache
 * NIKDY nepoužije. Důvod: cache fingerprint (count+size+connected+kind+
 * sub_id) NEDETEKUJE změnu banking flagů g_memory.map ani změnu memext
 * bank pointerů memram_read[]. Po unmap ROM nebo Memext bank switch by
 * cache vrátila zastaralá data (= bug objevený Michalem: 0x0000-0x0FFF
 * v RAM banking ukazoval staré ROM bajty; 0x3100+ v memext bank ukazoval
 * 0x00 z předchozí konfigurace).
 *
 * dbgapi_regions_read pro LOGICAL volá per-byte memory_read_byte_no_se
 * která projde aktuální banking dispatch + MEMORY_RAM_READ_BYTE =
 * g_memory.memram_read[bank][offset] (tj. respektuje Memext indirekci).
 * Logical má jen 64 KB → per-frame read je laciný. */
static int emu_backend_read ( void *ctx, uint64_t offset, uint8_t *out, uint32_t len )
{
    int region_id = ( int ) ( intptr_t ) ctx;
    /* dbgapi_regions_read má uint32_t offset - clamp pro safety. */
    if ( offset > 0xFFFFFFFFu ) return -1;

    /* Cache path: jen pokud region je dost velký aby měla smysl
     * A NENÍ to banking-aware LOGICAL region. */
    if ( region_id >= 0 && region_id < s_regions_count ) {
        const st_REGION_DESC *r = &s_regions_buf[region_id];
        uint64_t rsize = ( uint64_t ) r->size;
        /* Bypass cache pro banking-aware regiony - jejich obsah se mění
         * při Memext bank switch / ROM swap a fingerprint
         * (count+size+connected+kind+sub_id) tyto změny nedetekuje.
         * LOGICAL = banking-aware CPU view.
         * RAM = banking-aware "User RAM" view přes memram_write[]. */
        if ( rsize > MB_CACHE_REGION_SIZE_THRESHOLD
                && r->kind != REGION_KIND_LOGICAL
                && r->kind != REGION_KIND_RAM ) {
            return cache_read ( region_id, offset, out, len, rsize );
        }
    }
    return dbgapi_regions_read ( region_id, ( uint32_t ) offset, out, len );
}


/**
 * @brief Write wrapper backendu: zápis do regionu přes CMDRQ frontu.
 *
 * Zápis se NEprovádí přímo z UI vlákna, ale příkazem
 * DBGAPI_CMD_REGIONS_WRITE, který vykoná emu vlákno v konzistentním bodě
 * mezi instrukcemi (drain fronty). Dřívější přímé volání
 * dbgapi_regions_write() z UI vlákna běželo souběžně s emulací: u regionu
 * LOGICAL prošlo memory_write_byte(), tedy MEM_W breakpointy
 * (breakpoints_enforce_mem_w z UI vlákna), zápisy do 8255/8253/GDG na
 * E000-E008 v režimu MZ-700 a VRAM přes GDG write-format, vše bez
 * synchronizace s emu vláknem.
 *
 * Chování: v pauze se zápis provede téměř hned, za běhu na nejbližším
 * konci snímku (UI vlákno na něj synchronně čeká, nejvýš
 * MEMBROWSER_WRITE_TIMEOUT_MS). Po úspěchu invaliduje ovlivněné stránky
 * page cache, jinak by další read vrátil starou hodnotu.
 *
 * @param ctx    (void*)(intptr_t)region_id
 * @param offset Offset v regionu (max 32 bitů).
 * @param in     Data k zápisu (vlastní volající, platná do návratu).
 * @param len    Počet bajtů.
 * @return Počet zapsaných bajtů (může být méně než len na konci regionu),
 *         -1 při chybě regionu, timeoutu, plné frontě nebo ukončování.
 *
 * @pre Volat z UI vlákna (ne z emu vlákna - synchronní submit by se zasekl).
 */
static int emu_backend_write ( void *ctx, uint64_t offset, const uint8_t *in, uint32_t len )
{
    int region_id = ( int ) ( intptr_t ) ctx;
    if ( offset > 0xFFFFFFFFu ) return -1;
    if ( !in || len == 0 ) return -1;

    st_DBGAPI_REGIONS_WRITE_PARAM p;
    std::memset ( &p, 0, sizeof ( p ) );
    p.region_id = region_id;
    p.offset = ( uint32_t ) offset;
    p.data = in;
    p.len = len;
    p.out_count = -1;
    en_DBGAPI_SUBMIT_STATUS st = dbgapi_ui_submit_cmd_sync_ex (
        &g_dbgapi_cmdrq_queue, DBGAPI_CMD_REGIONS_WRITE,
        DBGAPI_CMD_ORIGIN_USER, &p, NULL, MEMBROWSER_WRITE_TIMEOUT_MS );
    int wr = ( st == DBGAPI_SUBMIT_OK ) ? p.out_count : -1;
    if ( wr > 0 ) {
        cache_invalidate_range ( region_id, offset, ( uint32_t ) wr );
    }
    return wr;
}


/* Total size: enumerate again a najdi velikost pro toto ID. O(n) ale
 * volá se zřídka (jednou per render na celý view). */
static uint64_t emu_backend_total_size ( void *ctx )
{
    int region_id = ( int ) ( intptr_t ) ctx;
    if ( region_id < 0 || region_id >= s_regions_count ) return 0;
    /* Spoléháme že s_regions_buf je čerstvý ze posledního refresh. */
    return ( uint64_t ) s_regions_buf[region_id].size;
}


extern "C" void membrowser_io_make_emu_backend ( st_HEX_VIEW_BACKEND *be,
                                                 int region_id, bool is_writable )
{
    if ( !be ) return;
    std::memset ( be, 0, sizeof ( *be ) );

    be->ctx = ( void * ) ( intptr_t ) region_id;
    be->read_bytes = emu_backend_read;
    be->write_bytes = is_writable ? emu_backend_write : nullptr;
    be->total_size = emu_backend_total_size;
    be->region_label = nullptr;  /* V0 bez per-row label. */
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
