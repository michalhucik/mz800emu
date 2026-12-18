/**
 * @file membrowser_diff_window.cpp
 * @brief Okno Memory Diff - implementace (kontrakty v membrowser_diff_window.h).
 *
 * Rozvržení shora dolů:
 *   - řádek zdroje A: štítek A (akcentní obrys), region, režim (Live,
 *     Snapshot), Take Snapshot, stav (live / velikost snímku / no snapshot),
 *     vpravo Snapshot A at pause;
 *   - řádek zdroje B: totéž (štítek jantarově), vpravo Snapshot B at pause,
 *     Refresh a Export... (zakázaný, dokud některá strana nemá data);
 *   - pruh souhrnu: Changed X of Y bytes (P %), rozdíl velikostí, vpravo
 *     přepínač Only changed rows;
 *   - výpis po 16 bajtech: adresa, bajty A, " | ", bajty B; rozdílný bajt
 *     má na obou stranách jantarový podklad (dřív purpurový); bajt za
 *     koncem kratšího zdroje je "--";
 *   - stavový řádek: vlevo zdroje (nebo výsledek exportu), vpravo počet řádků.
 *
 * Zdroj se čte každý snímek jen v režimu Live; obsah se do bufferu převezme,
 * jen když se liší, a jen tehdy roste počítadlo dat (data_gen). Statistika
 * i seznam řádků pro Only changed rows se přepočítají jen při změně
 * počítadla nebo přepínače.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_window.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "membrowser_diff_window.h"
#include "membrowser_diff_engine.h"

#include "libs/imgui/imgui.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <glib.h>
#include <glib/gstdio.h> /* g_fopen(): cesta v UTF-8 nezávisle na locale CRT */

extern "C" {
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/emulator.h"
#include "libs/cfgfile/cfgelement.h"
#include "libs/cfgfile/cfgmodule.h"
}


/**
 * @brief Největší velikost bufferu zdroje.
 *
 * Stejné jako MEMBROWSER_SNAPSHOT_MAX_BYTES (4 MB). Větší region se ořízne.
 */
#define MB_DIFF_BUF_MAX_BYTES ( 4u * 1024u * 1024u )

/** @brief Bajtů na řádek výpisu. */
#define MB_DIFF_BYTES_PER_ROW 16

/** @brief Klíč souborového dialogu exportu. */
#define MB_DIFF_EXPORT_KEY "MembrowserDiffExportFch"

/** @brief Jak dlouho zůstane výsledek exportu ve stavovém řádku (sekundy). */
#define MB_DIFF_MESSAGE_SECONDS 5.0

/** @brief Průhlednost jantarového podkladu rozdílného bajtu (0 až 255). */
#define MB_DIFF_TINT_ALPHA 0x48

/** @brief Nejširší kombo regionu (logické px); delší jména se zkrátí výpustkou. */
#define MB_DIFF_REGION_COMBO_MAX_W 220.0f
/** @brief Nejužší kombo regionu (logické px). */
#define MB_DIFF_REGION_COMBO_MIN_W 120.0f

/**
 * @brief Režim zdroje (A i B).
 *
 * Dřívější třetí režim "Auto @ pause" nahradila volba at_pause zdroje
 * v režimu Snapshot (dřív platil jen se zaškrtávátkem "Auto-snapshot at
 * pause", dvě volby pro jednu funkci).
 */
typedef enum
{
    MB_DIFF_SRCM_LIVE = 0,      /**< Aktuální obsah regionu, čte se každý snímek. */
    MB_DIFF_SRCM_SNAPSHOT = 1,  /**< Snímek pořízený Take Snapshot, Refresh nebo při pauze. */
    MB_DIFF_SRCM__COUNT
} mb_diff_srcm_t;


/**
 * @brief Stav jednoho zdroje (A nebo B).
 *
 * Invarianty: buf má buf_size bajtů (NULL při 0); scratch je pomocný buffer
 * čtení režimu Live (scratch_size bajtů). Vlastní je okno, uvolňuje
 * source_free_buf() a membrowser_diff_window_cleanup().
 */
struct mb_diff_source_t
{
    int             region_kind;      /**< Druh regionu (en_REGION_KIND), stabilní napříč během. */
    int             sub_id;           /**< Pod-ID regionu. */
    int             region_id_cached; /**< ID regionu v seznamu tohoto snímku; -1 = nenalezen. */
    int             mode;             /**< mb_diff_srcm_t. */
    uint8_t        *buf;              /**< Obsah pro porovnání. */
    uint32_t        buf_size;         /**< Délka buf. */
    bool            snapshot_taken;   /**< buf je platný (Live: přečten; Snapshot: pořízen). */
    bool            at_pause;         /**< Snapshot znovu při každém přechodu emulace do pauzy (jen režim Snapshot). */
    uint8_t        *scratch;          /**< Buffer čtení režimu Live (porovná se s buf). */
    uint32_t        scratch_size;     /**< Délka scratch. */
};


/**
 * @brief Stav okna Memory Diff (singleton).
 *
 * Invarianty: stats platí pro data_gen == stats_gen; rows (rows_count
 * položek z kapacity rows_cap) platí pro data_gen == rows_gen a zapnutý
 * přepínač s_only_changed.
 */
struct mb_diff_state_t
{
    bool            inited;             /**< Stav je inicializovaný (ensure_inited()). */
    mb_diff_source_t src_a;             /**< Zdroj A. */
    mb_diff_source_t src_b;             /**< Zdroj B. */
    bool            last_paused;        /**< Pauza v minulém snímku (hrana do pauzy). */
    st_REGION_DESC *regions;            /**< Seznam regionů tohoto snímku (g_free). */
    int             regions_count;      /**< Počet položek regions. */

    uint32_t        data_gen;           /**< Roste s každou změnou obsahu nebo délky bufferů zdrojů. */
    st_MB_DIFF_STATS stats;             /**< Statistika porovnání. */
    uint32_t        stats_gen;          /**< data_gen, pro který platí stats. */
    bool            stats_valid;        /**< stats byly aspoň jednou spočítané. */

    st_MB_DIFF_VIEW_ROW *rows;          /**< Seznam řádků pro Only changed rows (g_malloc). */
    uint32_t        rows_cap;           /**< Kapacita rows. */
    uint32_t        rows_count;         /**< Počet položek rows. */
    uint32_t        rows_changed;       /**< Počet řádků se změnou. */
    uint32_t        rows_gen;           /**< data_gen, pro který platí rows. */
    bool            rows_valid;         /**< rows jsou sestavené. */
    uint32_t        rows_builds;        /**< Počet sestavení rows (test). */
    uint32_t        view_rows;          /**< Počet položek výpisu v posledním snímku (test). */

    bool            export_error_open;  /**< Modál chyby exportu je otevřený. */
    char            export_error[256];  /**< Text chyby exportu. */
    char            message[320];       /**< Výsledek exportu pro stavový řádek; prázdný = žádný. */
    double          message_time;       /**< Čas zápisu message (ImGui::GetTime()). */

    int             pause_snapshots;    /**< Kolikrát se při pauze pořídil snímek (stavový řádek). */
};

static mb_diff_state_t s_diff;

/** @brief Přepínač Only changed rows; ukládá se do [MEMORY_DIFF_WINDOW] only_changed_rows (mimo s_diff, které se nuluje). */
static bool s_only_changed = false;


/* -------------------------------------------------------------------------
 * Buffery zdrojů
 * ------------------------------------------------------------------------- */

/**
 * @brief Uvolní obsah zdroje; změnu ohlásí počítadlu dat.
 * @param src Zdroj.
 */
static void source_free_buf ( mb_diff_source_t *src )
{
    if ( src->buf || src->buf_size ) s_diff.data_gen++;
    std::free ( src->buf );
    src->buf = nullptr;
    src->buf_size = 0;
    src->snapshot_taken = false;
}


/**
 * @brief Uvolní obsah i pomocný buffer zdroje.
 * @param src Zdroj.
 */
static void source_free_all ( mb_diff_source_t *src )
{
    source_free_buf ( src );
    std::free ( src->scratch );
    src->scratch = nullptr;
    src->scratch_size = 0;
}


/**
 * @brief Zajistí buffer dané velikosti (obsah se při změně velikosti zahodí).
 * @param[in,out] buf  Buffer (malloc).
 * @param[in,out] cur  Jeho velikost.
 * @param size Požadovaná velikost (> 0).
 * @return false = nedostatek paměti (buffer uvolněn, velikost 0).
 */
static bool buf_ensure ( uint8_t **buf, uint32_t *cur, uint32_t size )
{
    if ( *buf && *cur == size ) return true;
    std::free ( *buf );
    *buf = ( uint8_t * ) std::malloc ( size );
    if ( !*buf ) {
        *cur = 0;
        return false;
    }
    *cur = size;
    return true;
}


/**
 * @brief Najde ID regionu v seznamu tohoto snímku podle (kind, sub_id).
 * @return ID, nebo -1.
 */
static int find_region_id ( int kind, int sub_id )
{
    for ( int i = 0; i < s_diff.regions_count; i++ ) {
        if ( s_diff.regions[i].kind == kind && s_diff.regions[i].sub_id == sub_id ) return s_diff.regions[i].id;
    }
    return -1;
}


/**
 * @brief Najde popis regionu podle ID v seznamu tohoto snímku.
 * @return Popis, nebo NULL.
 */
static const st_REGION_DESC *find_region_desc ( int region_id )
{
    if ( region_id < 0 ) return nullptr;
    for ( int i = 0; i < s_diff.regions_count; i++ ) {
        if ( s_diff.regions[i].id == region_id ) return &s_diff.regions[i];
    }
    return nullptr;
}


/**
 * @brief Přečte celý region zdroje do bufferu @p out (nejvýš MB_DIFF_BUF_MAX_BYTES).
 * @param src Zdroj (aktualizuje region_id_cached).
 * @param[in,out] out  Buffer.
 * @param[in,out] out_size Jeho velikost.
 * @return Počet bajtů v bufferu; 0 = region není, není připojený, nejde číst nebo chybí paměť.
 */
static uint32_t source_read_region ( mb_diff_source_t *src, uint8_t **out, uint32_t *out_size )
{
    const int rid = find_region_id ( src->region_kind, src->sub_id );
    src->region_id_cached = rid;
    const st_REGION_DESC *rd = find_region_desc ( rid );
    if ( !rd || !rd->connected || rd->size == 0 ) return 0;
    uint32_t take = rd->size;
    if ( take > MB_DIFF_BUF_MAX_BYTES ) take = MB_DIFF_BUF_MAX_BYTES;
    if ( !buf_ensure ( out, out_size, take ) ) return 0;
    const int got = dbgapi_regions_read ( rid, 0, *out, take );
    if ( got < 0 ) return 0;
    /* čtení zkrácené na konci regionu: zbytek nuly */
    for ( uint32_t i = ( uint32_t ) got; i < take; i++ ) ( *out )[i] = 0;
    return take;
}


/**
 * @brief Pořídí snímek zdroje (Take Snapshot, Refresh, pauza).
 * @param src Zdroj.
 * @return true = snímek pořízen; false = region nejde číst (zdroj je bez snímku).
 */
static bool source_take_snapshot ( mb_diff_source_t *src )
{
    const uint32_t n = source_read_region ( src, &src->buf, &src->buf_size );
    if ( n == 0 ) {
        source_free_buf ( src );
        return false;
    }
    src->snapshot_taken = true;
    s_diff.data_gen++;
    return true;
}


/**
 * @brief Obnoví zdroj v režimu Live; obsah převezme, jen když se změnil.
 *
 * Čte do pomocného bufferu a porovná s dosavadním obsahem: počítadlo dat
 * roste jen při skutečné změně, takže se statistika a seznam řádků
 * nepřepočítávají každý snímek.
 *
 * @param src Zdroj; v režimu Snapshot nic nedělá.
 */
static void source_refresh_live ( mb_diff_source_t *src )
{
    if ( src->mode != MB_DIFF_SRCM_LIVE ) return;
    const uint32_t n = source_read_region ( src, &src->scratch, &src->scratch_size );
    if ( n == 0 ) {
        source_free_buf ( src );
        return;
    }
    if ( src->buf && src->buf_size == n && std::memcmp ( src->buf, src->scratch, n ) == 0 ) return;
    uint8_t *t = src->buf;
    const uint32_t ts = src->buf_size;
    src->buf = src->scratch;
    src->buf_size = n;
    src->scratch = t;
    src->scratch_size = ts;
    src->snapshot_taken = true;
    s_diff.data_gen++;
}


/* -------------------------------------------------------------------------
 * Stav, regiony
 * ------------------------------------------------------------------------- */

/**
 * @brief Výchozí stav zdroje: region Logical Z80, daný režim, bez dat.
 * @param src  Zdroj.
 * @param mode Režim.
 */
static void source_reset ( mb_diff_source_t *src, int mode )
{
    source_free_buf ( src );
    src->region_kind = REGION_KIND_LOGICAL;
    src->sub_id = 0;
    src->region_id_cached = -1;
    src->mode = mode;
    src->at_pause = false;
}


/** @brief Lazy inicializace stavu: A Live, B Snapshot bez snímku (s_only_changed se nemění). */
static void ensure_inited ( void )
{
    if ( s_diff.inited ) return;
    std::memset ( &s_diff, 0, sizeof ( s_diff ) );
    source_reset ( &s_diff.src_a, MB_DIFF_SRCM_LIVE );
    source_reset ( &s_diff.src_b, MB_DIFF_SRCM_SNAPSHOT );
    s_diff.inited = true;
}


extern "C" void membrowser_diff_window_cleanup ( void )
{
    if ( !s_diff.inited ) return;
    source_free_all ( &s_diff.src_a );
    source_free_all ( &s_diff.src_b );
    g_free ( s_diff.regions );
    s_diff.regions = nullptr;
    g_free ( s_diff.rows );
    s_diff.rows = nullptr;
    s_diff.inited = false;
}


/** @brief Obnoví seznam regionů (každý snímek, vlastní kopie okna). */
static void refresh_regions_snapshot ( void )
{
    int n = 0;
    st_REGION_DESC *fresh = dbgapi_regions_enumerate_dup ( &n );
    g_free ( s_diff.regions );
    s_diff.regions = fresh;
    if ( !s_diff.regions ) n = 0;
    s_diff.regions_count = n;
}


/**
 * @brief Jméno regionu pro kombo a stavový řádek ("Logical Z80", "jméno [#N]").
 * @param r Region.
 * @return Statický buffer (platí do dalšího volání).
 */
static const char *region_descriptor_label ( const st_REGION_DESC *r )
{
    static char buf[96];
    if ( r->sub_id != 0 ) {
        std::snprintf ( buf, sizeof ( buf ), "%s [#%d]", r->name, r->sub_id );
    } else {
        std::snprintf ( buf, sizeof ( buf ), "%s", r->name );
    }
    return buf;
}


/**
 * @brief Jméno regionu zdroje (nebo "?", když region v seznamu není).
 * @param src Zdroj.
 * @param[out] out  Výstup.
 * @param      size Velikost @p out.
 */
static void source_region_name ( const mb_diff_source_t *src, char *out, size_t size )
{
    const st_REGION_DESC *rd = find_region_desc ( find_region_id ( src->region_kind, src->sub_id ) );
    std::snprintf ( out, size, "%s", rd ? region_descriptor_label ( rd ) : "?" );
}


/**
 * @brief Pořídí snímky zdrojů s volbou at_pause při přechodu emulace do pauzy.
 *
 * Polling EMULATOR_TEST_PAUSED je jedno čtení globálu za snímek UI.
 */
static void poll_snapshot_at_pause ( void )
{
    const bool now_paused = EMULATOR_TEST_PAUSED;
    const bool edge_to_paused = ( now_paused && !s_diff.last_paused );
    s_diff.last_paused = now_paused;
    if ( !edge_to_paused ) return;
    bool took = false;
    if ( s_diff.src_a.mode == MB_DIFF_SRCM_SNAPSHOT && s_diff.src_a.at_pause ) took = source_take_snapshot ( &s_diff.src_a ) || took;
    if ( s_diff.src_b.mode == MB_DIFF_SRCM_SNAPSHOT && s_diff.src_b.at_pause ) took = source_take_snapshot ( &s_diff.src_b ) || took;
    if ( took ) s_diff.pause_snapshots++;
}


/** @brief Přepočítá statistiku, jen když se od minula změnila data. */
static void update_stats ( void )
{
    if ( s_diff.stats_valid && s_diff.stats_gen == s_diff.data_gen ) return;
    membrowser_diff_compute ( s_diff.src_a.buf, s_diff.src_a.buf_size, s_diff.src_b.buf, s_diff.src_b.buf_size, NULL, NULL,
                              &s_diff.stats );
    s_diff.stats_gen = s_diff.data_gen;
    s_diff.stats_valid = true;
}


/** @brief Sestaví seznam řádků pro Only changed rows, jen když se změnila data (nebo seznam neplatí). */
static void update_rows ( void )
{
    if ( s_diff.rows_valid && s_diff.rows_gen == s_diff.data_gen ) return;
    const uint64_t total = ( s_diff.src_a.buf_size > s_diff.src_b.buf_size ) ? s_diff.src_a.buf_size : s_diff.src_b.buf_size;
    const uint32_t need = ( uint32_t ) ( ( total + MB_DIFF_BYTES_PER_ROW - 1 ) / MB_DIFF_BYTES_PER_ROW ) + 1;
    if ( need > s_diff.rows_cap ) {
        g_free ( s_diff.rows );
        s_diff.rows = ( st_MB_DIFF_VIEW_ROW * ) g_malloc ( sizeof ( st_MB_DIFF_VIEW_ROW ) * need );
        s_diff.rows_cap = need;
    }
    s_diff.rows_count = membrowser_diff_rows_changed_only ( s_diff.src_a.buf, s_diff.src_a.buf_size, s_diff.src_b.buf,
                                                            s_diff.src_b.buf_size, MB_DIFF_BYTES_PER_ROW, s_diff.rows,
                                                            s_diff.rows_cap, &s_diff.rows_changed );
    if ( s_diff.rows_count > s_diff.rows_cap ) s_diff.rows_count = s_diff.rows_cap;
    s_diff.rows_gen = s_diff.data_gen;
    s_diff.rows_valid = true;
    s_diff.rows_builds++;
}


/* -------------------------------------------------------------------------
 * Export
 * ------------------------------------------------------------------------- */

/** @brief Kontext zápisu exportu. */
struct export_ctx_t
{
    FILE *fp;          /**< Otevřený soubor. */
    uint64_t emitted;  /**< Zapsané řádky. */
    uint64_t cap;      /**< Strop počtu řádků (ochrana proti obřím souborům). */
};

/**
 * @brief Zapíše řádek exportu "AAAAAAAA: XX -> YY" (formát beze změny).
 * @return false = strop řádků, ukončit.
 */
static bool export_cb ( void *user, uint64_t off, uint8_t va, uint8_t vb )
{
    export_ctx_t *c = ( export_ctx_t * ) user;
    if ( c->emitted >= c->cap ) return false;
    std::fprintf ( c->fp, "%08llX: %02X -> %02X\n", ( unsigned long long ) off, ( unsigned ) va, ( unsigned ) vb );
    c->emitted++;
    return true;
}


/** @brief Otevře souborový dialog exportu. */
static void open_export_dialog ( void )
{
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton
                   | ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config ( BASEUI_FCHOOSER_CAT_DBG_MEMORY, config );
    ImGuiFileDialog::Instance ( )->OpenDialog ( MB_DIFF_EXPORT_KEY, _ ( "Export diff as text" ), ".txt,.diff,.*", config );
}


/**
 * @brief Proč nejde exportovat: některá strana nemá data.
 *
 * Stejná podmínka jako pruh souhrnu ("Changed -") a prázdný stav výpisu:
 * bez dat na obou stranách se nic neporovnává. Dřív šel export spustit
 * i bez snímku B a soubor měl v hlavičce "Changed: 65536 of 0 bytes".
 *
 * @return Přeložený důvod pro bublinu zakázaného tlačítka Export...;
 *         NULL = obě strany mají data, export je povolený.
 */
static const char *export_blocked_reason ( void )
{
    const mb_diff_source_t *srcs[2] = { &s_diff.src_a, &s_diff.src_b };
    for ( int i = 0; i < 2; i++ ) {
        const mb_diff_source_t *src = srcs[i];
        if ( src->buf_size > 0 ) continue;
        if ( src->mode == MB_DIFF_SRCM_SNAPSHOT && !src->snapshot_taken ) {
            return ( i == 0 ) ? _ ( "Nothing to export yet: take a snapshot of A first." )
                              : _ ( "Nothing to export yet: take a snapshot of B first." );
        }
        return ( i == 0 ) ? _ ( "Nothing to export: source A has no data (the region cannot be read)." )
                          : _ ( "Nothing to export: source B has no data (the region cannot be read)." );
    }
    return NULL;
}


/**
 * @brief Zapíše export do souboru (hlavička a řádky rozdílů).
 *
 * Hlavička počítá stejně jako pruh souhrnu okna: "Changed: X of Y bytes
 * (Z %)", Y = total_bytes (delší zdroj), Z = membrowser_diff_changed_percent().
 * Řádky rozdílů mají formát beze změny. Výsledek ohlásí: úspěch ve stavovém
 * řádku (počet řádků a jméno souboru), chybu modálem.
 *
 * @param path Cesta (UTF-8, otevře se g_fopen()).
 * @return true = soubor zapsán; false = některá strana nemá data
 *         (export_blocked_reason(), soubor se neotevře) nebo soubor nejde
 *         otevřít či zapsat (modál Export Error).
 */
static bool export_write ( const char *path )
{
    /* tlačítko je bez dat zakázané; pojistka pro dialog otevřený dřív, než data zmizela */
    const char *why = export_blocked_reason ( );
    if ( why ) {
        std::snprintf ( s_diff.export_error, sizeof ( s_diff.export_error ), "%s", why );
        s_diff.export_error_open = true;
        return false;
    }
    update_stats ( );
    FILE *fp = g_fopen ( path, "wb" );
    if ( !fp ) {
        std::snprintf ( s_diff.export_error, sizeof ( s_diff.export_error ), "%s", _ ( "Cannot open file for writing" ) );
        s_diff.export_error_open = true;
        return false;
    }
    std::fprintf ( fp,
                   "# Memory Diff export\n"
                   "# Source A size: %llu, Source B size: %llu\n"
                   "# Changed: %llu of %llu bytes (%.2f %%)\n"
                   "#\n",
                   ( unsigned long long ) s_diff.stats.size_a, ( unsigned long long ) s_diff.stats.size_b,
                   ( unsigned long long ) s_diff.stats.changed, ( unsigned long long ) s_diff.stats.total_bytes,
                   membrowser_diff_changed_percent ( &s_diff.stats ) );
    export_ctx_t ctx;
    ctx.fp = fp;
    ctx.emitted = 0;
    ctx.cap = 1000000;
    st_MB_DIFF_STATS dummy;
    membrowser_diff_compute ( s_diff.src_a.buf, s_diff.src_a.buf_size, s_diff.src_b.buf, s_diff.src_b.buf_size, export_cb, &ctx,
                              &dummy );
    if ( s_diff.stats.size_mismatch ) {
        std::fprintf ( fp, "#\n# (tail mismatch: size_a=%llu vs size_b=%llu)\n", ( unsigned long long ) s_diff.stats.size_a,
                       ( unsigned long long ) s_diff.stats.size_b );
    }
    bool ok = std::ferror ( fp ) == 0;
    if ( std::fclose ( fp ) != 0 ) ok = false; /* data z vyrovnávací paměti CRT jdou na disk až tady */
    if ( !ok ) {
        std::snprintf ( s_diff.export_error, sizeof ( s_diff.export_error ), "%s", _ ( "Save failed (I/O error)" ) );
        s_diff.export_error_open = true;
        return false;
    }
    gchar *base = g_path_get_basename ( path );
    std::snprintf ( s_diff.message, sizeof ( s_diff.message ), _ ( "Exported %llu lines to %s" ),
                    ( unsigned long long ) ctx.emitted, base ? base : path );
    g_free ( base );
    s_diff.message_time = ImGui::GetTime ( );
    return true;
}


/** @brief Kreslí souborový dialog exportu a modál chyby (každý snímek, uvnitř okna). */
static void render_export_dialogs ( void )
{
    if ( ui_file_dialog_display ( MB_DIFF_EXPORT_KEY ) ) {
        if ( ImGuiFileDialog::Instance ( )->IsOk ( ) ) {
            const std::string path = ImGuiFileDialog::Instance ( )->GetFilePathName ( );
            ( void ) export_write ( path.c_str ( ) );
        }
        ImGuiFileDialog::Instance ( )->Close ( );
    }
    ( void ) ui_message_modal ( "mb_diff_export_err", &s_diff.export_error_open, _ ( "Export Error" ), s_diff.export_error );
}


/* -------------------------------------------------------------------------
 * Řádky zdrojů
 * ------------------------------------------------------------------------- */

/**
 * @brief Štítek strany (A, B): čtverec výšky prvku s obrysem a písmenem v barvě strany.
 * @param letter Písmeno.
 * @param token  Barva (UI_COL_*).
 * @pre V nástrojové liště po ui_toolbar_item().
 */
static void diff_side_badge ( const char *letter, ImU32 token )
{
    const float s = ui_px ( UI_CONTROL_H );
    const ImVec2 p = ImGui::GetCursorScreenPos ( );
    ImGui::Dummy ( ImVec2 ( s, s ) );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const float inset = ui_px ( 2.0f );
    dl->AddRect ( ImVec2 ( p.x + inset, p.y + inset ), ImVec2 ( p.x + s - inset, p.y + s - inset ), ui_col ( token ),
                  ui_px ( UI_RADIUS_CONTROL ), ui_border_px ( ) * 1.5f);
    ImGui::PushFont ( ui_font_bold ( ), 0.0f );
    const ImVec2 ts = ImGui::CalcTextSize ( letter );
    dl->AddText ( ImVec2 ( floorf ( p.x + ( s - ts.x ) * 0.5f ), floorf ( p.y + ( s - ts.y ) * 0.5f ) ), ui_col ( token ), letter );
    ImGui::PopFont ( );
}


/**
 * @brief Text stavu zdroje v liště (UI_FONT_SMALL), svisle vystředěný na výšku prvků.
 * @param text  Přeložený text.
 * @param token Barva (UI_COL_*).
 * @pre V nástrojové liště.
 */
static void diff_toolbar_status ( const char *text, ImU32 token )
{
    ui_toolbar_item ( );
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    const ImVec2 ts = ImGui::CalcTextSize ( text );
    const ImVec2 p = ImGui::GetCursorScreenPos ( );
    const float h = ui_px ( UI_CONTROL_H );
    ImGui::Dummy ( ImVec2 ( ts.x, h ) );
    ImGui::GetWindowDrawList ( )->AddText ( ImVec2 ( p.x, floorf ( p.y + ( h - ts.y ) * 0.5f ) ), ui_col ( token ), text );
    ImGui::PopFont ( );
}


/**
 * @brief Kombo regionu zdroje: všechny regiony; změna zahodí obsah zdroje.
 * @param src Zdroj.
 * @pre V nástrojové liště.
 */
static void render_region_combo ( mb_diff_source_t *src )
{
    const int cur_id = find_region_id ( src->region_kind, src->sub_id );
    src->region_id_cached = cur_id;
    const st_REGION_DESC *cur = find_region_desc ( cur_id );
    char cur_label[96];
    std::snprintf ( cur_label, sizeof ( cur_label ), "%s", cur ? region_descriptor_label ( cur ) : "?" );

    /* šířka podle nejdelšího jména (v mezích), aby jména nebyla oříznutá */
    float w = 0.0f;
    for ( int i = 0; i < s_diff.regions_count; i++ ) {
        const float tw = ImGui::CalcTextSize ( region_descriptor_label ( &s_diff.regions[i] ) ).x;
        if ( tw > w ) w = tw;
    }
    w += ImGui::GetStyle ( ).FramePadding.x * 2.0f + ImGui::GetFrameHeight ( );
    if ( w < ui_px ( MB_DIFF_REGION_COMBO_MIN_W ) ) w = ui_px ( MB_DIFF_REGION_COMBO_MIN_W );
    if ( w > ui_px ( MB_DIFF_REGION_COMBO_MAX_W ) ) w = ui_px ( MB_DIFF_REGION_COMBO_MAX_W );

    ui_toolbar_item ( );
    ImGui::SetNextItemWidth ( w );
    if ( !ui_combo_begin ( "##mb_diff_region", cur_label ) ) {
        ui_tooltip ( _ ( "Memory region of this source." ) );
    } else {
        for ( int i = 0; i < s_diff.regions_count; i++ ) {
            const st_REGION_DESC *r = &s_diff.regions[i];
            const bool selected = ( r->id == cur_id );
            char item_id[256];
            std::snprintf ( item_id, sizeof ( item_id ), "%s###mb_diff_region_item_%d", region_descriptor_label ( r ), i );
            if ( ImGui::Selectable ( item_id, selected ) ) {
                if ( r->kind != src->region_kind || r->sub_id != src->sub_id ) {
                    src->region_kind = r->kind;
                    src->sub_id = r->sub_id;
                    /* jiný region: snímek neplatí, Live se přečte v příštím snímku */
                    source_free_buf ( src );
                }
            }
            if ( selected ) ImGui::SetItemDefaultFocus ( );
        }
        ui_combo_end ( );
    }
}


/**
 * @brief Řádek zdroje: štítek, region, režim, Take Snapshot, stav, vpravo snímek při pauze (u B i Refresh a Export...).
 * @param src  Zdroj.
 * @param side 0 = A, 1 = B.
 */
static void render_source_row ( mb_diff_source_t *src, int side )
{
    const bool is_b = ( side == 1 );
    ui_toolbar_begin ( is_b ? "mb_diff_tb_b" : "mb_diff_tb_a" );

    ui_toolbar_item ( );
    diff_side_badge ( is_b ? "B" : "A", is_b ? UI_COL_AMBER : UI_COL_ACCENT );
    ui_tooltip ( is_b ? _ ( "Source B: the right half of each row." ) : _ ( "Source A: the left half of each row." ) );

    render_region_combo ( src );

    const char *modes[MB_DIFF_SRCM__COUNT] = { _ ( "Live" ), _ ( "Snapshot" ) };
    int mode = src->mode;
    if ( mode < 0 || mode >= MB_DIFF_SRCM__COUNT ) mode = MB_DIFF_SRCM_LIVE;
    ui_toolbar_item ( );
    ImGui::SetNextItemWidth ( ui_combo_fit_width ( modes, MB_DIFF_SRCM__COUNT ) );
    if ( ui_combo ( "##mb_diff_mode", &mode, modes, MB_DIFF_SRCM__COUNT ) && mode != src->mode ) {
        src->mode = mode;
        /* jiný režim: obsah neplatí (Snapshot čeká na Take Snapshot, Live se přečte v příštím snímku) */
        source_free_buf ( src );
    }
    ui_tooltip ( _ ( "Live compares the current content of the region; Snapshot compares the content captured by Take Snapshot." ) );

    const bool can_snap = ( src->mode == MB_DIFF_SRCM_SNAPSHOT );
    if ( ui_toolbar_button ( is_b ? _L ( "Take Snapshot##mb_diff_snap_b" ) : _L ( "Take Snapshot##mb_diff_snap_a" ), ICON_LC_CAMERA, can_snap,
                             can_snap ? _ ( "Capture current region content as snapshot" )
                                      : _ ( "Capture current region content as snapshot (only in the Snapshot mode)" ) ) &&
         can_snap ) {
        ( void ) source_take_snapshot ( src );
    }
    ui_test_mark ( is_b ? "diff.snap_b" : "diff.snap_a" );

    char status[48];
    if ( src->mode == MB_DIFF_SRCM_LIVE ) {
        diff_toolbar_status ( _ ( "live" ), UI_COL_TEXT_SECONDARY );
    } else if ( src->snapshot_taken && src->buf_size > 0 ) {
        std::snprintf ( status, sizeof ( status ), _ ( "%u B" ), ( unsigned ) src->buf_size );
        diff_toolbar_status ( status, UI_COL_TEXT_SECONDARY );
    } else {
        diff_toolbar_status ( _ ( "no snapshot" ), UI_COL_AMBER );
    }

    ui_toolbar_right ( );
    ui_toolbar_item ( );
    ImGui::BeginDisabled ( !can_snap );
    ( void ) ui_checkbox ( is_b ? _L ( "Snapshot B at pause" ) : _L ( "Snapshot A at pause" ), &src->at_pause );
    ImGui::EndDisabled ( );
    ui_tooltip ( is_b ? _ ( "Take a fresh snapshot of B whenever the emulation pauses (in the Snapshot mode)." )
                      : _ ( "Take a fresh snapshot of A whenever the emulation pauses (in the Snapshot mode)." ) );
    ui_test_mark ( is_b ? "diff.at_pause_b" : "diff.at_pause_a" );

    if ( is_b ) {
        if ( ui_toolbar_button ( _L ( "Refresh##mb_diff_refresh" ), ICON_LC_REFRESH_CW, true,
                                 _ ( "Take a fresh snapshot of every source in the Snapshot mode (Live sources refresh by themselves)." ) ) ) {
            if ( s_diff.src_a.mode != MB_DIFF_SRCM_LIVE ) ( void ) source_take_snapshot ( &s_diff.src_a );
            if ( s_diff.src_b.mode != MB_DIFF_SRCM_LIVE ) ( void ) source_take_snapshot ( &s_diff.src_b );
        }
        ui_test_mark ( "diff.refresh" );
        /* bez dat na některé straně není co exportovat; bublina řekne proč */
        const char *why = export_blocked_reason ( );
        if ( ui_toolbar_button ( _L ( "Export...##mb_diff_export" ), ICON_LC_DOWNLOAD, why == NULL,
                                 why ? why : _ ( "Export diff as text file (addr: AA -> BB per line)" ) ) &&
             !why ) {
            open_export_dialog ( );
        }
        ui_test_mark ( "diff.export" );
    }
    ui_toolbar_end ( );
}


/* -------------------------------------------------------------------------
 * Souhrn a výpis
 * ------------------------------------------------------------------------- */

/**
 * @brief Pruh souhrnu: karta s Changed X of Y bytes (P %), rozdílem velikostí a vpravo přepínačem Only changed rows.
 *
 * Když některá strana nemá data, je místo počtů "-" (výpis pak ukazuje
 * prázdný stav s důvodem).
 */
static void render_summary ( void )
{
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const float pad_x = ui_px ( UI_RECORD_STRIP_PAD_X );
    const float pad_y = ui_px ( UI_ROW_GAP * 0.5f );
    const float ch = ui_px ( UI_CONTROL_H );
    const ImVec2 p0 = ImGui::GetCursorScreenPos ( );
    const float w = ImGui::GetContentRegionAvail ( ).x;
    const float h = ch + 2.0f * pad_y;

    dl->ChannelsSplit ( 2 );
    dl->ChannelsSetCurrent ( 1 );

    /* vlevo: Changed a hodnota */
    float x = p0.x + pad_x;
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    const char *cap = _ ( "Changed" );
    const ImVec2 cs = ImGui::CalcTextSize ( cap );
    dl->AddText ( ImVec2 ( x, floorf ( p0.y + ( h - cs.y ) * 0.5f ) ), ui_col ( UI_COL_TEXT_SECONDARY ), cap );
    ImGui::PopFont ( );
    x += cs.x + ui_px ( UI_ROW_GAP );
    /* bez dat na některé straně se nic neporovnává (výpis ukazuje prázdný stav) */
    const bool both = ( s_diff.src_a.buf_size > 0 && s_diff.src_b.buf_size > 0 );
    char val[128];
    if ( both ) {
        std::snprintf ( val, sizeof ( val ), _ ( "%llu of %llu bytes (%.2f %%)" ), ( unsigned long long ) s_diff.stats.changed,
                        ( unsigned long long ) s_diff.stats.total_bytes, membrowser_diff_changed_percent ( &s_diff.stats ) );
    } else {
        std::snprintf ( val, sizeof ( val ), "-" );
    }
    {
        UiMonoFontScope mono;
        const ImVec2 vs = ImGui::CalcTextSize ( val );
        dl->AddText ( ImVec2 ( x, floorf ( p0.y + ( h - vs.y ) * 0.5f ) ), ui_col ( UI_COL_TEXT ), val );
        x += vs.x + ui_px ( UI_GROUP_GAP );
    }
    if ( both && s_diff.stats.size_mismatch ) {
        char mm[128];
        std::snprintf ( mm, sizeof ( mm ), _ ( "sizes differ: A %llu, B %llu bytes" ), ( unsigned long long ) s_diff.stats.size_a,
                        ( unsigned long long ) s_diff.stats.size_b );
        ImGui::PushFont ( NULL, UI_FONT_SMALL );
        const ImVec2 ms = ImGui::CalcTextSize ( mm );
        dl->AddText ( ImVec2 ( x, floorf ( p0.y + ( h - ms.y ) * 0.5f ) ), ui_col ( UI_COL_AMBER ), mm );
        ImGui::PopFont ( );
    }

    /* vpravo: přepínač (šířku bere z textu, stejně jako ui_toolbar_toggle()) */
    const char *only_label = _L ( "Only changed rows##mb_diff_only" );
    const float tw = ui_button_icon_fit_width ( only_label, ICON_LC_LIST_FILTER );
    ImGui::SetCursorScreenPos ( ImVec2 ( floorf ( p0.x + w - pad_x - tw ), p0.y + pad_y ) );
    ( void ) ui_toolbar_toggle ( only_label, ICON_LC_LIST_FILTER, &s_only_changed,
                                 _ ( "Hide the rows without a difference; each block of hidden rows becomes one line with their count." ) );
    ui_test_mark ( "diff.only_changed" );

    dl->ChannelsSetCurrent ( 0 );
    dl->AddRectFilled ( p0, ImVec2 ( p0.x + w, p0.y + h ), ui_col ( UI_COL_CARD ), ui_px ( UI_RADIUS_CARD ) );
    dl->AddRect ( p0, ImVec2 ( p0.x + w, p0.y + h ), ui_col ( UI_COL_BORDER ), ui_px ( UI_RADIUS_CARD ), ui_border_px ( ));
    dl->ChannelsMerge ( );
    ImGui::SetCursorScreenPos ( p0 );
    ImGui::Dummy ( ImVec2 ( w, h ) );
    ui_test_mark ( "diff.summary" );
}


/**
 * @brief Prázdný stav místo výpisu, když některý zdroj nemá data nebo nic není změněné při Only changed rows.
 * @param avail_h Výška plochy výpisu.
 * @return true = kreslil se prázdný stav (výpis se nekreslí).
 */
static bool render_empty_state ( float avail_h )
{
    mb_diff_source_t *srcs[2] = { &s_diff.src_a, &s_diff.src_b };
    for ( int i = 0; i < 2; i++ ) {
        mb_diff_source_t *src = srcs[i];
        if ( src->buf_size > 0 ) continue;
        const bool waiting = ( src->mode == MB_DIFF_SRCM_SNAPSHOT && !src->snapshot_taken );
        const char *title;
        const char *hint;
        if ( waiting ) {
            title = ( i == 0 ) ? _ ( "No snapshot of A yet" ) : _ ( "No snapshot of B yet" );
            hint = _ ( "Take a snapshot, let the program run and compare. Snapshot at pause takes it again whenever the emulation pauses." );
        } else {
            title = ( i == 0 ) ? _ ( "Source A has no data" ) : _ ( "Source B has no data" );
            hint = _ ( "The region is not connected or cannot be read. Choose another region." );
        }
        ImGui::BeginChild ( "##mb_diff_empty", ImVec2 ( 0.0f, avail_h ) );
        if ( ui_empty_state_ex ( ICON_LC_DIFF, title, hint, waiting ? _L ( "Take Snapshot##mb_diff_empty_snap" ) : NULL, ICON_LC_CAMERA ) &&
             waiting ) {
            ( void ) source_take_snapshot ( src );
        }
        ImGui::EndChild ( );
        return true;
    }
    if ( s_only_changed && s_diff.stats.changed == 0 ) {
        ImGui::BeginChild ( "##mb_diff_empty", ImVec2 ( 0.0f, avail_h ) );
        if ( ui_empty_state_ex ( ICON_LC_DIFF, _ ( "No changed bytes" ), _ ( "A and B are the same. Only changed rows hides every row." ),
                                 _L ( "Show All Rows##mb_diff_show_all" ), NULL ) ) {
            s_only_changed = false;
        }
        ImGui::EndChild ( );
        return true;
    }
    return false;
}


/**
 * @brief Výpis po 16 bajtech: adresa, bajty A, " | ", bajty B; rozdíly jantarově; oddělovače skrytých řádků.
 *
 * Clipper prochází jen viditelné položky (datové řádky, při Only changed
 * rows i oddělovače ze seznamu update_rows()). Řádek se kreslí přes
 * ImDrawList (jedna položka Dummy na řádek).
 *
 * @param avail_h Výška plochy výpisu.
 */
static void render_rows ( float avail_h )
{
    const uint64_t total = ( s_diff.stats.size_a > s_diff.stats.size_b ) ? s_diff.stats.size_a : s_diff.stats.size_b;
    const uint32_t total_rows = ( uint32_t ) ( ( total + MB_DIFF_BYTES_PER_ROW - 1 ) / MB_DIFF_BYTES_PER_ROW );
    uint32_t count = total_rows;
    if ( s_only_changed ) {
        update_rows ( );
        count = s_diff.rows_count;
    }
    s_diff.view_rows = count;

    UiMonoFontScope mono;
    ImGui::PushStyleVar ( ImGuiStyleVar_ItemSpacing, ImVec2 ( ImGui::GetStyle ( ).ItemSpacing.x, 0.0f ) );
    ImGui::BeginChild ( "###mb_diff_hex_scroll", ImVec2 ( 0.0f, avail_h ), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar );
    ui_test_mark ( "diff.view" );

    const float cw = ImGui::GetFont ( )->CalcTextSizeA ( ImGui::GetFontSize ( ), FLT_MAX, 0.0f, "0" ).x;
    const int digits = ( total <= 0x10000u ) ? 4 : ( total <= 0x1000000u ) ? 6 : 8;
    const float row_h = floorf ( ImGui::GetTextLineHeight ( ) + ui_px ( 6.0f ) );
    const float x_a0 = ( float ) ( digits + 2 ) * cw;
    const float half_w = ( 3.0f * MB_DIFF_BYTES_PER_ROW ) * cw; /* 16 x "XX " a jedna mezera po 8 bajtech navíc, bez mezery na konci */
    const float x_sep = x_a0 + half_w;
    const float x_b0 = x_sep + 3.0f * cw;
    const float line_w = x_b0 + half_w;
    const float pad_x = cw * 0.25f;
    const float radius = ui_px ( 3.0f );
    const ImU32 amber = ui_col ( UI_COL_AMBER );
    const ImU32 tint = ( amber & ~IM_COL32_A_MASK ) | ( ( ImU32 ) MB_DIFF_TINT_ALPHA << IM_COL32_A_SHIFT );
    const ImU32 col_same = ui_col ( UI_COL_TEXT_SECONDARY );
    const ImU32 col_diff = ui_col ( UI_COL_TEXT );
    const ImU32 col_none = ui_col ( UI_COL_TEXT_DISABLED );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const uint8_t *a = s_diff.src_a.buf;
    const uint8_t *b = s_diff.src_b.buf;
    const uint32_t na = s_diff.src_a.buf_size;
    const uint32_t nb = s_diff.src_b.buf_size;

    ImGuiListClipper clipper;
    clipper.Begin ( ( int ) count, row_h );
    while ( clipper.Step ( ) ) {
        for ( int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++ ) {
            st_MB_DIFF_VIEW_ROW e;
            if ( s_only_changed ) {
                e = s_diff.rows[i];
            } else {
                e.row = ( uint32_t ) i;
                e.hidden = 0;
            }
            const ImVec2 p = ImGui::GetCursorScreenPos ( );
            ImGui::Dummy ( ImVec2 ( line_w, row_h ) );
            const float ty = floorf ( p.y + ( row_h - ImGui::GetTextLineHeight ( ) ) * 0.5f );

            if ( e.hidden > 0 ) {
                /* oddělovač: linka přes viditelnou šířku a text uprostřed */
                char txt[64];
                std::snprintf ( txt, sizeof ( txt ), _ ( "%u unchanged rows hidden" ), ( unsigned ) e.hidden );
                UiTextFontScope text_font;
                ImGui::PushFont ( NULL, UI_FONT_SMALL );
                const ImVec2 ts = ImGui::CalcTextSize ( txt );
                const float vx0 = ImGui::GetWindowPos ( ).x;
                const float vx1 = vx0 + ImGui::GetWindowWidth ( );
                const float ly = floorf ( p.y + row_h * 0.5f );
                const float tx = floorf ( ( vx0 + vx1 - ts.x ) * 0.5f );
                const float gap = ui_px ( UI_ROW_GAP );
                dl->AddLine ( ImVec2 ( vx0, ly ), ImVec2 ( tx - gap, ly ), ui_col ( UI_COL_BORDER ), ui_border_px ( ) );
                dl->AddLine ( ImVec2 ( tx + ts.x + gap, ly ), ImVec2 ( vx1, ly ), ui_col ( UI_COL_BORDER ), ui_border_px ( ) );
                dl->AddText ( ImVec2 ( tx, floorf ( p.y + ( row_h - ts.y ) * 0.5f ) ), ui_col ( UI_COL_TEXT_SECONDARY ), txt );
                ImGui::PopFont ( );
                continue;
            }

            const uint64_t row_addr = ( uint64_t ) e.row * MB_DIFF_BYTES_PER_ROW;
            char addr[16];
            std::snprintf ( addr, sizeof ( addr ), "%0*llX", digits, ( unsigned long long ) row_addr );
            dl->AddText ( ImVec2 ( p.x, ty ), amber, addr );
            dl->AddText ( ImVec2 ( p.x + x_sep + cw, ty ), col_none, "|" );

            for ( int side = 0; side < 2; side++ ) {
                const uint8_t *buf = side ? b : a;
                const uint32_t n = side ? nb : na;
                const float x0 = p.x + ( side ? x_b0 : x_a0 );
                for ( int k = 0; k < MB_DIFF_BYTES_PER_ROW; k++ ) {
                    const uint64_t off = row_addr + ( uint64_t ) k;
                    const float bx = x0 + ( float ) ( 3 * k + ( k >= 8 ? 1 : 0 ) ) * cw;
                    const bool changed = membrowser_diff_is_changed ( a, na, b, nb, off );
                    if ( changed ) {
                        dl->AddRectFilled ( ImVec2 ( bx - pad_x, p.y + ui_px ( 1.0f ) ), ImVec2 ( bx + 2.0f * cw + pad_x, p.y + row_h - ui_px ( 1.0f ) ),
                                            tint, radius );
                    }
                    if ( buf && off < n ) {
                        char hx[4];
                        std::snprintf ( hx, sizeof ( hx ), "%02X", ( unsigned ) buf[off] );
                        dl->AddText ( ImVec2 ( bx, ty ), changed ? col_diff : col_same, hx );
                    } else {
                        dl->AddText ( ImVec2 ( bx, ty ), col_none, "--" );
                    }
                }
            }
        }
    }
    clipper.End ( );
    ImGui::EndChild ( );
    ImGui::PopStyleVar ( );
}


/**
 * @brief Stavový řádek: vlevo zdroje (nebo výsledek exportu po MB_DIFF_MESSAGE_SECONDS), vpravo počty řádků a snímků při pauze.
 */
static void render_statusline ( void )
{
    char left[320];
    en_UI_STATUS tone = UI_STATUS_IDLE;
    if ( s_diff.message[0] && ImGui::GetTime ( ) - s_diff.message_time < MB_DIFF_MESSAGE_SECONDS ) {
        std::snprintf ( left, sizeof ( left ), "%s", s_diff.message );
        tone = UI_STATUS_OK;
    } else {
        s_diff.message[0] = '\0';
        char ra[96], rb[96], ma[64], mb[64];
        source_region_name ( &s_diff.src_a, ra, sizeof ( ra ) );
        source_region_name ( &s_diff.src_b, rb, sizeof ( rb ) );
        const mb_diff_source_t *srcs[2] = { &s_diff.src_a, &s_diff.src_b };
        char *outs[2] = { ma, mb };
        for ( int i = 0; i < 2; i++ ) {
            const mb_diff_source_t *s = srcs[i];
            if ( s->mode == MB_DIFF_SRCM_LIVE ) std::snprintf ( outs[i], 64, "%s", _ ( "live" ) );
            else if ( s->snapshot_taken ) std::snprintf ( outs[i], 64, "%s", _ ( "snapshot" ) );
            else std::snprintf ( outs[i], 64, "%s", _ ( "no snapshot" ) );
        }
        std::snprintf ( left, sizeof ( left ), _ ( "A: %s, %s    B: %s, %s" ), ra, ma, rb, mb );
    }

    const uint64_t total = ( s_diff.stats.size_a > s_diff.stats.size_b ) ? s_diff.stats.size_a : s_diff.stats.size_b;
    const unsigned long long total_rows = ( unsigned long long ) ( ( total + MB_DIFF_BYTES_PER_ROW - 1 ) / MB_DIFF_BYTES_PER_ROW );
    char right[160];
    int n;
    if ( s_only_changed && s_diff.rows_valid ) {
        n = std::snprintf ( right, sizeof ( right ), _ ( "%u of %llu rows" ), ( unsigned ) s_diff.rows_changed, total_rows );
    } else {
        n = std::snprintf ( right, sizeof ( right ), _ ( "%llu rows" ), total_rows );
    }
    if ( n > 0 && ( s_diff.src_a.at_pause || s_diff.src_b.at_pause ) && ( size_t ) n < sizeof ( right ) ) {
        std::snprintf ( right + n, sizeof ( right ) - ( size_t ) n, _ ( "   Snapshots at pause: %d" ), s_diff.pause_snapshots );
    }
    ui_statusline_tone ( left, tone, right );
}


/* -------------------------------------------------------------------------
 * Veřejné funkce
 * ------------------------------------------------------------------------- */

extern "C" void membrowser_diff_window_render ( bool *p_open )
{
    if ( !p_open ) return;
    ensure_inited ( );

    const st_UI_WINDOW_SPEC spec = { _ ( "Memory Diff" ), "mb_diff_main", MB_DIFF_WIN_W, MB_DIFF_WIN_H, MB_DIFF_WIN_MIN_W, MB_DIFF_WIN_MIN_H,
                                     ImGuiWindowFlags_NoCollapse, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_TOOL };
    if ( !ui_window_begin ( &spec, p_open ) ) {
        ui_window_end ( );
        return;
    }
    if ( ui_window_escape_pressed ( ) ) {
        *p_open = false;
        ui_window_end ( );
        return;
    }

    /* každý snímek: seznam regionů, hrana pauzy, čtení zdrojů Live; přepočet jen při změně dat */
    refresh_regions_snapshot ( );
    poll_snapshot_at_pause ( );
    source_refresh_live ( &s_diff.src_a );
    source_refresh_live ( &s_diff.src_b );

    render_source_row ( &s_diff.src_a, 0 );
    render_source_row ( &s_diff.src_b, 1 );
    update_stats ( );
    render_summary ( );
    ui_gap ( UI_ROW_GAP );

    const float avail_h = ImGui::GetContentRegionAvail ( ).y - ui_statusline_height ( );
    if ( !render_empty_state ( avail_h ) ) {
        render_rows ( avail_h );
    } else {
        s_diff.view_rows = 0;
    }
    render_statusline ( );
    render_export_dialogs ( );

    ui_window_end ( );
}


extern "C" void membrowser_diff_window_register_persistence ( void *cmod_void )
{
    CFGMOD *cmod = ( CFGMOD * ) cmod_void;
    if ( !cmod ) return;
    CFGELM *elm = cfgmodule_register_new_element ( cmod, ( char * ) "only_changed_rows", CFGENTYPE_BOOL, 0 );
    /* s_only_changed je bool: vazba handlery by četla a zapisovala int přes sousední proměnné */
    cfgelement_bind_bool ( elm, &s_only_changed );
}


extern "C" void membrowser_diff_window_test_set_snapshot ( int side, const uint8_t *data, uint32_t size )
{
    ensure_inited ( );
    mb_diff_source_t *src = ( side == 1 ) ? &s_diff.src_b : &s_diff.src_a;
    if ( !data ) {
        source_reset ( src, side == 1 ? MB_DIFF_SRCM_SNAPSHOT : MB_DIFF_SRCM_LIVE );
        return;
    }
    if ( size > MB_DIFF_BUF_MAX_BYTES ) size = MB_DIFF_BUF_MAX_BYTES;
    src->mode = MB_DIFF_SRCM_SNAPSHOT;
    if ( size == 0 || !buf_ensure ( &src->buf, &src->buf_size, size ) ) {
        source_free_buf ( src );
        return;
    }
    std::memcpy ( src->buf, data, size );
    src->snapshot_taken = true;
    s_diff.data_gen++;
}


extern "C" uint32_t membrowser_diff_window_test_view_rows ( void )
{
    return s_diff.view_rows;
}


extern "C" uint32_t membrowser_diff_window_test_index_builds ( void )
{
    return s_diff.rows_builds;
}


extern "C" bool membrowser_diff_window_test_only_changed ( void )
{
    return s_only_changed;
}


extern "C" void membrowser_diff_window_test_set_only_changed ( bool on )
{
    s_only_changed = on;
}


extern "C" const char *membrowser_diff_window_test_export_blocked ( void )
{
    return export_blocked_reason ( );
}


extern "C" bool membrowser_diff_window_test_export ( const char *path )
{
    return export_write ( path );
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
