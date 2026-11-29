/**
 * @file   dbg_profiler.cpp
 * @brief  Záložka "Functions" okna CPU Profiler: agregát profileru funkcí (viz dbg_profiler.h).
 *
 * Shora dolů: nástrojová lišta (hlavní tlačítko Start / Stop, filtr podle
 * jména nebo adresy s počtem, štítky druhů vstupu CALL, RST, IRQ, NMI,
 * nápověda; vpravo Export... a Reset), tabulka řádků agregátu (jeden řádek
 * na dvojici cílová adresa a druh vstupu) s proužkem podílu u sloupce
 * Excl % a stavový řádek (kontrolka a stav profileru, vpravo součty).
 *
 * Data: každých 250 ms (jen když je záložka vidět) si záložka vyžádá
 * agregát přes DBGAPI_CMD_GET_PROFILER (dbg_ui_profiler_get(), limit 50 ms)
 * a zkopíruje ho; při plné frontě nebo vypršení limitu zůstane poslední
 * kopie. Odvozená data (jména symbolů cílů, seznam viditelných řádků po
 * filtru a štítcích, seřazený podle sloupce, a součet Excl viditelných
 * řádků) se přepočítají jen při změně dat, filtru, štítků, řazení nebo
 * databáze symbolů, ne každý snímek. Tabulka kreslí jen viditelné řádky
 * (ImGuiListClipper).
 *
 * Řazení: podle prvního klíče řazení ImGui (tabulka dovoluje víc klíčů
 * Shiftem, další se nepoužívají), při shodě podle adresy a druhu.
 * Výchozí Excl % sestupně.
 *
 * Výběr řádku drží identitu řádku (cílová adresa a druh), ne pozici
 * v tabulce; kontextová nabídka patří kopii řádku z okamžiku pravého kliku.
 *
 * Export zapisuje viditelné řádky v aktuálním pořadí (CSV, formát beze
 * změny); zapisuje UI vlákno z kopie.
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <algorithm>
#include <string>
#include <vector>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "i18n.h"

#include "dbg_profiler.h"
#include "ui-imgui/debugger/profiler/profiler_common.h"
#include "ui-imgui/debugger/profiler/profiler_window.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"  /* dbg_disasm_show_in_slot */
#include "ui-imgui/debugger/dbgapi_helpers.h"             /* dbg_ui_bp_add, dbg_ui_profiler_* */
#include "ui-imgui/bootstrap/myimgui.h"                   /* g_gui->showBookmarksWindow */
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

extern "C" {
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/callstack.h"
#include "emulator/debugger/profiler.h"
#include "emulator/debugger/symbols/sym_db.h"
#include "emulator/debugger/bookmarks/bookmarks.h"        /* bookmarks_add */
}


/* ========================================================================= */
/*  Stav záložky                                                             */
/* ========================================================================= */

namespace {

/** @brief Sloupce tabulky (ColumnUserID = hodnota, pořadí při prvním zobrazení). */
enum PfCol {
    PF_COL_FUNCTION = 0, /**< Jméno symbolu cíle, jinak func_XXXX. */
    PF_COL_ADDR,         /**< Cílová adresa. */
    PF_COL_KIND,         /**< Druh vstupu. */
    PF_COL_CALLS,        /**< Počet volání. */
    PF_COL_EXCL_PCT,     /**< Podíl Excl na součtu Excl viditelných řádků. */
    PF_COL_BAR,          /**< Proužek podílu (bez záhlaví, neřadí se). */
    PF_COL_EXCL,         /**< Cykly bez vnořených volání. */
    PF_COL_INCL,         /**< Cykly včetně vnořených volání. */
    PF_COL_AVG,          /**< Incl / Calls. */
    PF_COL_MIN,          /**< Nejkratší volání. */
    PF_COL_MAX,          /**< Nejdelší volání. */
    PF_COL_COUNT         /**< Počet sloupců. */
};

/** @brief Počet štítků druhů vstupu (CALL, RST, IRQ, NMI). */
#define PF_KINDS 4

/**
 * @brief Stav záložky mezi snímky: kopie poslední odpovědi jádra, volby lišty a odvozená data.
 *
 * Invarianty: `valid` je false do první úspěšné obnovy (nebo vložení
 * testem); `names` má po pf_names_update() stejný počet prvků jako
 * `entries`; `view` obsahuje platné indexy do `entries` a odpovídá
 * filtru, štítkům a řazení, pro které se naposledy sestavil (při
 * `view_dirty` false). Přístup jen z UI vlákna.
 */
struct ProfilerPanelState {
    std::vector<st_PROF_ENTRY> entries; /**< kopie agregátu */

    uint64_t total_cycles_64 = 0;   /**< T-stavy od posledního nulování */
    uint64_t total_calls = 0;       /**< počet vstupů celkem */
    uint32_t irq_entries = 0;       /**< z toho přijetí přerušení a NMI */
    uint32_t unmatched_returns = 0; /**< návraty bez párového vstupu */
    uint32_t max_depth_reached = 0; /**< největší hloubka paralelního zásobníku */
    uint32_t overflow_count = 0;    /**< vstupy nad PROFILER_MAX_DEPTH */
    bool active = false;            /**< profiler běží */
    bool valid = false;             /**< kopie pochází z odpovědi jádra (nebo z testu) */

    char filter_buf[64] = "";                         /**< text filtru (jméno nebo adresa) */
    bool kinds[PF_KINDS] = {true, true, true, true}; /**< štítky CALL, RST, IRQ, NMI */

    double last_refresh_time_s = 0.0; /**< čas poslední obnovy (ImGui::GetTime()) */

    /* odvozená data */
    std::vector<std::string> names; /**< jméno symbolu cíle pro každý řádek; prázdné = bez symbolu */
    unsigned sym_version = ~0u;     /**< verze sym_db, pro kterou platí `names` */
    bool names_dirty = true;        /**< kopie se změnila, jména najít znovu */
    std::vector<int> view;          /**< viditelné řádky (indexy do entries) v pořadí tabulky */
    uint64_t view_total_excl = 0;   /**< součet Excl viditelných řádků (jmenovatel Excl %) */
    bool view_dirty = true;         /**< seznam viditelných řádků sestavit znovu */
    char view_filter[64] = "";      /**< filtr, pro který se seznam sestavil */
    bool view_kinds[PF_KINDS] = {true, true, true, true}; /**< štítky, pro které se seznam sestavil */
    int sort_col = PF_COL_EXCL_PCT; /**< sloupec řazení (PfCol) */
    bool sort_asc = false;          /**< směr řazení */
    unsigned view_rebuilds = 0;     /**< [test] počet sestavení seznamu */

    /* výběr a nabídka řádku */
    bool has_sel = false;            /**< nějaký řádek je vybraný */
    uint16_t sel_addr = 0;           /**< vybraný řádek: cílová adresa */
    uint8_t sel_kind = 0;            /**< vybraný řádek: druh vstupu */
    bool ctx_request = false;        /**< pravý klik: otevřít nabídku řádku v tomto snímku */
    st_PROF_ENTRY ctx_entry = {};    /**< kopie řádku, ke kterému nabídka patří */
    std::string ctx_name;            /**< jméno symbolu řádku nabídky; prázdné = bez symbolu */

    /* dialogy */
    bool confirm_reset = false;      /**< dotaz před nulováním je otevřený */
    bool export_dialog_open = false; /**< souborový dialog exportu je otevřený */
    bool export_error_open = false;  /**< modál chyby exportu je otevřený */
    char export_error_msg[512] = ""; /**< text chyby exportu */

    /** [test] Obnova z jádra je vypnutá (data dodal dbg_profiler_test_inject()). */
    bool test_hold = false;
};

ProfilerPanelState g_pf;

}  /* anonymous namespace */


/* ========================================================================= */
/*  Pomocné funkce                                                           */
/* ========================================================================= */

/**
 * @brief Převede en_CALLSTACK_ENTRY_KIND na krátký text sloupce Kind a exportu CSV.
 * @param kind Hodnota z en_CALLSTACK_ENTRY_KIND (uint8_t).
 * @return Statický řetězec ("CALL", "RST", "IRQ-IM0" ... "NMI", "?"); nepřekládá se.
 */
static const char *kind_to_str ( uint8_t kind )
{
    switch ( kind ) {
        case CS_KIND_CALL:    return "CALL";
        case CS_KIND_RST:     return "RST";
        case CS_KIND_IRQ_IM0: return "IRQ-IM0";
        case CS_KIND_IRQ_IM1: return "IRQ-IM1";
        case CS_KIND_IRQ_IM2: return "IRQ-IM2";
        case CS_KIND_NMI:     return "NMI";
        default:              return "?";
    };
}


/**
 * @brief Je druh vstupu přijetím přerušení (IM 0, 1, 2)?
 * @param kind uint8_t z en_CALLSTACK_ENTRY_KIND.
 * @return true pro IRQ v IM 0, 1 a 2.
 */
static bool kind_is_irq ( uint8_t kind )
{
    return kind == CS_KIND_IRQ_IM0
        || kind == CS_KIND_IRQ_IM1
        || kind == CS_KIND_IRQ_IM2;
}


/**
 * @brief Index štítku druhu vstupu pro řádek.
 * @param kind uint8_t z en_CALLSTACK_ENTRY_KIND.
 * @return 0 = CALL, 1 = RST, 2 = IRQ (IM 0, 1, 2), 3 = NMI; -1 = neznámý druh (řádek se neukáže, jako dřív).
 */
static int pf_kind_chip ( uint8_t kind )
{
    if ( kind == CS_KIND_CALL ) return 0;
    if ( kind == CS_KIND_RST ) return 1;
    if ( kind_is_irq ( kind ) ) return 2;
    if ( kind == CS_KIND_NMI ) return 3;
    return -1;
}


/**
 * @brief Jméno řádku pro tabulku, bublinu a export: symbol cíle, jinak "func_XXXX".
 * @param idx  Index do g_pf.entries (names musí být aktuální).
 * @param buf  Výstup.
 * @param size Velikost výstupu.
 * @return @p buf.
 */
static const char *pf_row_name ( int idx, char *buf, size_t size )
{
    const std::string &n = g_pf.names[ (size_t) idx ];
    if ( !n.empty ( ) ) snprintf ( buf, size, "%s", n.c_str ( ) );
    else snprintf ( buf, size, "func_%04X", g_pf.entries[ (size_t) idx ].target_addr );
    return buf;
}


/**
 * @brief Má záložka co nulovat (řádky nebo nenulové součty)?
 * @return true = Reset by zahodil data a má se zeptat.
 */
static bool pf_has_data ( void )
{
    return !g_pf.entries.empty ( ) || g_pf.total_calls > 0 || g_pf.total_cycles_64 > 0 || g_pf.unmatched_returns > 0
        || g_pf.overflow_count > 0;
}


/* ========================================================================= */
/*  Obnova z jádra a příkazy                                                 */
/* ========================================================================= */

/**
 * @brief Obnoví kopii agregátu z jádra (DBGAPI_CMD_GET_PROFILER).
 *
 * Obsluha v emu vlákně alokuje pole řádků (vlastnictví přechází na
 * volajícího); záložka ho zkopíruje a uvolní přes profiler_snapshot_free().
 * Odvozená data se označí k přepočtu, jen když se řádky od minulé kopie
 * změnily. Při plné frontě nebo vypršení limitu zůstane poslední kopie.
 *
 * Vedlejší efekty: mění g_pf (řádky, součty, active, valid).
 */
static void profiler_refresh ( void )
{
    st_DBGAPI_PROFILER_GET_PARAM p;
    memset ( &p, 0, sizeof ( p ) );
    if ( !dbg_ui_profiler_get ( &p ) ) return;

    const st_PROF_ENTRY *src = (const st_PROF_ENTRY *) p.entries;
    const size_t n = ( src && p.entry_count > 0 ) ? (size_t) p.entry_count : 0;
    /* porovnání po polích (výplň struktury memcmp() nepatří) */
    bool same = ( n == g_pf.entries.size ( ) );
    for ( size_t i = 0; same && i < n; i++ ) {
        const st_PROF_ENTRY &a = src[ i ];
        const st_PROF_ENTRY &b = g_pf.entries[ i ];
        same = a.target_addr == b.target_addr && a.kind == b.kind && a.calls == b.calls && a.cycles_incl_sum == b.cycles_incl_sum
               && a.cycles_excl_sum == b.cycles_excl_sum && a.cycles_incl_min == b.cycles_incl_min && a.cycles_incl_max == b.cycles_incl_max;
    };
    if ( !same ) {
        g_pf.entries.assign ( src, src + n );
        g_pf.names_dirty = true;
        g_pf.view_dirty = true;
    };
    g_pf.total_cycles_64   = p.total_cycles_64;
    g_pf.total_calls       = p.total_calls;
    g_pf.irq_entries       = p.irq_entries;
    g_pf.unmatched_returns = p.unmatched_returns;
    g_pf.max_depth_reached = p.max_depth_reached;
    g_pf.overflow_count    = p.overflow_count;
    g_pf.active            = ( p.active != 0 );
    g_pf.valid             = true;

    if ( p.entries ) {
        st_PROF_SNAPSHOT snap;
        memset ( &snap, 0, sizeof ( snap ) );
        snap.entries     = (st_PROF_ENTRY *) p.entries;
        snap.entry_count = p.entry_count;
        profiler_snapshot_free ( &snap );
    };
}


/**
 * @brief Zapne nebo vypne profiler (DBGAPI_CMD_PROFILER_SET_ACTIVE) a hned stav znovu načte.
 *
 * Po provedení příkazu záložka hned ukazuje nový stav (tlačítko, kontrolka),
 * i když obnova z jádra je vypnutá (vložená data testu a prohlídky);
 * příští obnova ho srovná se stavem jádra.
 *
 * @param enable true = zapnout, false = vypnout.
 */
static void profiler_send_set_active ( bool enable )
{
    if ( !dbg_ui_profiler_set_active ( enable ) ) return;
    g_pf.active = enable;
    if ( !g_pf.test_hold ) g_pf.last_refresh_time_s = -1.0;
}


/**
 * @brief Vynuluje agregát v jádře (DBGAPI_CMD_PROFILER_RESET) a při úspěchu i kopii záložky.
 *
 * Při vypršení limitu zůstane kopie do příští obnovy.
 */
static void profiler_send_reset ( void )
{
    if ( !dbg_ui_profiler_reset ( ) ) return;
    g_pf.entries.clear ( );
    g_pf.total_calls       = 0;
    g_pf.irq_entries       = 0;
    g_pf.unmatched_returns = 0;
    g_pf.max_depth_reached = 0;
    g_pf.overflow_count    = 0;
    g_pf.total_cycles_64   = 0;
    g_pf.has_sel = false;
    g_pf.names_dirty = true;
    g_pf.view_dirty = true;
}


/* ========================================================================= */
/*  Odvozená data: jména, filtr, řazení                                      */
/* ========================================================================= */

/** @brief Najde jména symbolů cílů, když se změnila kopie agregátu nebo databáze symbolů. */
static void pf_names_update ( void )
{
    const unsigned version = sym_db_get_version ( );
    if ( !g_pf.names_dirty && g_pf.sym_version == version && g_pf.names.size ( ) == g_pf.entries.size ( ) ) return;
    g_pf.names.assign ( g_pf.entries.size ( ), std::string ( ) );
    for ( size_t i = 0; i < g_pf.entries.size ( ); i++ ) {
        /* záznam profileru banku nenese: symbol se hledá v bance 0 (jako dřív) */
        const st_SYMBOL *sym = sym_db_lookup_by_addr ( (uint32_t) g_pf.entries[ i ].target_addr, 0 );
        if ( sym && sym->name ) g_pf.names[ i ] = sym->name;
    };
    g_pf.names_dirty = false;
    g_pf.sym_version = version;
    g_pf.view_dirty = true;
}


/**
 * @brief Porovná dva řádky podle sloupce řazení; při shodě podle adresy a druhu.
 * @param col Sloupec (PfCol).
 * @param ai  Index prvního řádku.
 * @param bi  Index druhého řádku.
 * @return Záporné, nula nebo kladné jako strcmp() (vzestupně).
 */
static int pf_compare ( int col, int ai, int bi )
{
    const st_PROF_ENTRY &a = g_pf.entries[ (size_t) ai ];
    const st_PROF_ENTRY &b = g_pf.entries[ (size_t) bi ];
    auto cmp64 = [] ( uint64_t x, uint64_t y ) -> int { return ( x < y ) ? -1 : ( ( x > y ) ? 1 : 0 ); };
    int r = 0;
    switch ( col ) {
        case PF_COL_FUNCTION: r = strcmp ( g_pf.names[ (size_t) ai ].c_str ( ), g_pf.names[ (size_t) bi ].c_str ( ) ); break;
        case PF_COL_KIND:     r = (int) a.kind - (int) b.kind; break;
        case PF_COL_CALLS:    r = cmp64 ( a.calls, b.calls ); break;
        /* Excl % je při společném jmenovateli monotónní vůči Excl */
        case PF_COL_EXCL_PCT:
        case PF_COL_EXCL:     r = cmp64 ( a.cycles_excl_sum, b.cycles_excl_sum ); break;
        case PF_COL_INCL:     r = cmp64 ( a.cycles_incl_sum, b.cycles_incl_sum ); break;
        case PF_COL_AVG:      r = cmp64 ( a.calls ? a.cycles_incl_sum / a.calls : 0, b.calls ? b.cycles_incl_sum / b.calls : 0 ); break;
        case PF_COL_MIN:      r = cmp64 ( a.cycles_incl_min, b.cycles_incl_min ); break;
        case PF_COL_MAX:      r = cmp64 ( a.cycles_incl_max, b.cycles_incl_max ); break;
        default: break;
    };
    if ( r == 0 ) r = (int) a.target_addr - (int) b.target_addr;
    if ( r == 0 ) r = (int) a.kind - (int) b.kind;
    return r;
}


/**
 * @brief Sestaví seznam viditelných řádků (filtr, štítky, řazení), jen když se něco z toho změnilo.
 *
 * Filtr hledá podřetězec bez ohledu na velikost písmen ve jménu symbolu
 * a v adrese zapsané "XXXX" i "0xXXXX" (ui_filter_match()). Současně
 * spočítá součet Excl viditelných řádků (jmenovatel sloupce Excl %).
 *
 * @pre pf_names_update() v tomto snímku.
 */
static void pf_view_update ( void )
{
    if ( strcmp ( g_pf.view_filter, g_pf.filter_buf ) != 0 ) g_pf.view_dirty = true;
    if ( memcmp ( g_pf.view_kinds, g_pf.kinds, sizeof ( g_pf.kinds ) ) != 0 ) g_pf.view_dirty = true;
    if ( !g_pf.view_dirty ) return;
    g_pf.view_dirty = false;
    g_strlcpy ( g_pf.view_filter, g_pf.filter_buf, sizeof ( g_pf.view_filter ) );
    memcpy ( g_pf.view_kinds, g_pf.kinds, sizeof ( g_pf.kinds ) );
    g_pf.view_rebuilds++;

    g_pf.view.clear ( );
    g_pf.view_total_excl = 0;
    const int n = (int) g_pf.entries.size ( );
    for ( int i = 0; i < n; i++ ) {
        const st_PROF_ENTRY &e = g_pf.entries[ (size_t) i ];
        const int chip = pf_kind_chip ( e.kind );
        if ( chip < 0 || !g_pf.kinds[ chip ] ) continue;
        if ( g_pf.filter_buf[ 0 ] ) {
            char addr[ 8 ], addr0x[ 8 ];
            snprintf ( addr, sizeof ( addr ), "%04X", e.target_addr );
            snprintf ( addr0x, sizeof ( addr0x ), "0x%04X", e.target_addr );
            const char *name = g_pf.names[ (size_t) i ].c_str ( );
            if ( !ui_filter_match ( g_pf.filter_buf, name ) && !ui_filter_match ( g_pf.filter_buf, addr )
                 && !ui_filter_match ( g_pf.filter_buf, addr0x ) ) continue;
        };
        g_pf.view.push_back ( i );
        g_pf.view_total_excl += e.cycles_excl_sum;
    };
    const int col = g_pf.sort_col;
    const bool asc = g_pf.sort_asc;
    std::sort ( g_pf.view.begin ( ), g_pf.view.end ( ), [ col, asc ] ( int a, int b ) {
        const int r = pf_compare ( col, a, b );
        return asc ? ( r < 0 ) : ( r > 0 );
    } );
}


/* ========================================================================= */
/*  Export CSV                                                               */
/* ========================================================================= */

/**
 * @brief Minimální RFC 4180 quote helper pro CSV pole.
 *
 * Pokud vstupní řetězec obsahuje znaky vyžadující quoting (`,` `"` `\n` `\r`),
 * obalí ho dvojitými uvozovkami a všechna interní `"` zdvojí. Pokud žádný
 * z těchto znaků neobsahuje, vrací kopii beze změny.
 *
 * Výstupní buffer je vždy NUL terminated. Pokud výsledek nevejde do @p outsz,
 * je oříznut (ale stále NUL terminated). NULL vstup vyrobí prázdný string.
 *
 * @param out    Cílový buffer pro quoted výstup.
 * @param outsz  Velikost cílového bufferu v bytech (musí být >= 1).
 * @param in     Vstupní řetězec (může být NULL).
 */
static void csv_quote ( char *out, size_t outsz, const char *in )
{
    if ( !out || outsz == 0 ) return;
    out[ 0 ] = 0;
    if ( !in ) return;

    bool need_quote = false;
    for ( const char *p = in; *p; p++ ) {
        if ( *p == ',' || *p == '"' || *p == '\n' || *p == '\r' ) {
            need_quote = true;
            break;
        };
    };

    if ( !need_quote ) {
        g_strlcpy ( out, in, outsz );
        return;
    };

    /* Quoted varianta - obalit do " ... " a zdvojit každý interní ". */
    size_t o = 0;
    if ( o + 1 >= outsz ) { out[ o ] = 0; return; };
    out[ o++ ] = '"';
    for ( const char *p = in; *p; p++ ) {
        if ( *p == '"' ) {
            if ( o + 2 >= outsz ) break;
            out[ o++ ] = '"';
            out[ o++ ] = '"';
        }
        else {
            if ( o + 1 >= outsz ) break;
            out[ o++ ] = *p;
        };
    };
    if ( o + 1 < outsz ) out[ o++ ] = '"';
    out[ o ] = 0;
}


/**
 * @brief Zapíše CSV soubor s viditelnými řádky záložky v aktuálním pořadí.
 *
 * Formát (beze změny): čistý UTF-8 bez BOM, hlavička
 * `Function,Address,Kind,Calls,Exclusive_cycles,Inclusive_cycles,
 * Exclusive_pct,Inclusive_pct,Avg,Min,Max`, pak řádek na každý index
 * v g_pf.view. Function = jméno symbolu nebo `func_XXXX` (RFC 4180),
 * Address = `XXXXh`, Kind = kind_to_str(), čísla desítkově, procenta
 * `%.4f` přes g_ascii_formatd() (vždy desetinná tečka, i v české locale)
 * vůči součtu Excl a Incl viditelných řádků.
 *
 * @param path       Cesta k cílovému souboru (UTF-8).
 * @param err_msg    Výstup: přeložený text chyby (zapíše se jen při false).
 * @param err_msg_sz Velikost @p err_msg.
 * @return true = soubor zapsán; false = chyba otevření, zápisu nebo zavření (errno v textu).
 * @pre pf_names_update() a pf_view_update() v tomto snímku.
 */
static bool dbg_profiler_export_csv ( const char *path, char *err_msg, size_t err_msg_sz )
{
    if ( err_msg && err_msg_sz ) err_msg[ 0 ] = 0;
    uint64_t total_excl = 0, total_incl = 0;
    for ( int idx : g_pf.view ) {
        total_excl += g_pf.entries[ (size_t) idx ].cycles_excl_sum;
        total_incl += g_pf.entries[ (size_t) idx ].cycles_incl_sum;
    };

    FILE *f = g_fopen ( path, "wb" );
    if ( !f ) {
        if ( err_msg && err_msg_sz ) snprintf ( err_msg, err_msg_sz, _( "Cannot open '%s' for writing (errno=%d)." ), path, errno );
        return false;
    };
    if ( fputs ( "Function,Address,Kind,Calls,Exclusive_cycles,"
                 "Inclusive_cycles,Exclusive_pct,Inclusive_pct,"
                 "Avg,Min,Max\n", f ) < 0 ) goto write_err;

    for ( int idx : g_pf.view ) {
        const st_PROF_ENTRY &e = g_pf.entries[ (size_t) idx ];
        char name[ 256 ], quoted_name[ 512 ];
        pf_row_name ( idx, name, sizeof ( name ) );
        csv_quote ( quoted_name, sizeof ( quoted_name ), name );
        const double excl_pct = ( total_excl > 0 ) ? ( 100.0 * (double) e.cycles_excl_sum / (double) total_excl ) : 0.0;
        const double incl_pct = ( total_incl > 0 ) ? ( 100.0 * (double) e.cycles_incl_sum / (double) total_incl ) : 0.0;
        const uint64_t avg = ( e.calls > 0 ) ? ( e.cycles_incl_sum / e.calls ) : 0;
        char excl_pct_buf[ G_ASCII_DTOSTR_BUF_SIZE ];
        char incl_pct_buf[ G_ASCII_DTOSTR_BUF_SIZE ];
        g_ascii_formatd ( excl_pct_buf, sizeof ( excl_pct_buf ), "%.4f", excl_pct );
        g_ascii_formatd ( incl_pct_buf, sizeof ( incl_pct_buf ), "%.4f", incl_pct );
        if ( fprintf ( f, "%s,%04Xh,%s,%llu,%llu,%llu,%s,%s,%llu,%llu,%llu\n", quoted_name, e.target_addr, kind_to_str ( e.kind ),
                       (unsigned long long) e.calls, (unsigned long long) e.cycles_excl_sum, (unsigned long long) e.cycles_incl_sum,
                       excl_pct_buf, incl_pct_buf, (unsigned long long) avg, (unsigned long long) e.cycles_incl_min,
                       (unsigned long long) e.cycles_incl_max ) < 0 ) {
            goto write_err;
        };
    };

    if ( fclose ( f ) != 0 ) {
        if ( err_msg && err_msg_sz ) snprintf ( err_msg, err_msg_sz, _( "Failed to close '%s' (errno=%d)." ), path, errno );
        return false;
    };
    return true;

write_err:
    if ( err_msg && err_msg_sz ) snprintf ( err_msg, err_msg_sz, _( "Write error on '%s' (errno=%d)." ), path, errno );
    fclose ( f );
    return false;
}


/**
 * @brief Obslouží otevřený souborový dialog exportu; po potvrzení zapíše CSV, chybu ukáže modálem.
 *
 * Vedlejší efekty: může vynulovat g_pf.export_dialog_open, otevřít modál chyby.
 */
static void render_export_dialog ( void )
{
    if ( !g_pf.export_dialog_open ) return;
    if ( !ui_file_dialog_display ( "ProfilerExportDialog" ) ) return;
    if ( ImGuiFileDialog::Instance ( )->IsOk ( ) ) {
        const std::string file_path = ImGuiFileDialog::Instance ( )->GetFilePathName ( );
        char err_msg[ 512 ];
        if ( !dbg_profiler_export_csv ( file_path.c_str ( ), err_msg, sizeof ( err_msg ) ) ) {
            g_strlcpy ( g_pf.export_error_msg, err_msg, sizeof ( g_pf.export_error_msg ) );
            g_pf.export_error_open = true;
        };
    };
    ImGuiFileDialog::Instance ( )->Close ( );
    g_pf.export_dialog_open = false;
}


/* ========================================================================= */
/*  Lišta                                                                    */
/* ========================================================================= */

/**
 * @brief Text nápovědy záložky (značka za štítky druhů).
 * @param buf  Výstup.
 * @param size Velikost výstupu.
 */
static void pf_help_text ( char *buf, size_t size )
{
    snprintf ( buf, size, "%s\n\n- %s\n- %s\n- %s\n- %s\n- %s\n- %s", _( "Profiler panel controls" ),
               _( "Start/Stop: toggle profiler subsystem (turns callstack ON if needed)" ),
               _( "Reset: clear aggregator + baseline cycle counter" ),
               _( "Filter: substring match against function name and hex address" ),
               _( "CALL/RST/IRQ/NMI: hide rows by entry kind" ),
               _( "Column header click: sort by column" ),
               _( "Only the first sort key is used (Shift+click on more headers has no effect)." ) );
}


/**
 * @brief Nástrojová lišta: Start / Stop, filtr s počtem, štítky druhů, nápověda; vpravo Export... a Reset.
 *
 * Reset nad daty se zeptá (dotaz kreslí dbg_profiler_render()). Export je
 * zakázaný, když není žádný viditelný řádek.
 */
static void render_toolbar ( void )
{
    ui_toolbar_begin ( "pf_toolbar" );
    if ( profiler_run_button ( g_pf.active, _( "Start or stop the function profiler (it switches the call stack on if needed)." ) ) ) {
        profiler_send_set_active ( !g_pf.active );
    };
    ui_test_mark ( "pf.run" );

    ui_filter_field ( "pf_filter", g_pf.filter_buf, (int) sizeof ( g_pf.filter_buf ), _( "Filter by name or address" ), g_pf.view.size ( ),
                      g_pf.entries.size ( ), PROFILER_FILTER_W );
    ui_tooltip ( _( "Filter: substring match against function name and hex address" ) );
    ui_test_mark ( "pf.filter" );

    ui_toolbar_item ( );
    static const char *const chips[ PF_KINDS ] = { "CALL", "RST", "IRQ", "NMI" };
    ui_toggle_chips ( "pf_kinds", chips, g_pf.kinds, PF_KINDS );
    ui_tooltip ( _( "Show rows by entry kind: CALL, RST, IRQ (accepted in IM 0, 1 and 2) and NMI." ) );
    ui_test_mark ( "pf.chips" );
    char help[ 1024 ];
    pf_help_text ( help, sizeof ( help ) );
    ui_help_marker ( help );

    ui_toolbar_right ( );
    if ( ui_toolbar_button ( _L ( "Export...##pf_export" ), ICON_LC_DOWNLOAD, !g_pf.view.empty ( ),
                             _( "Export the rows shown (after the filter and the kind switches) in the current order to a CSV file." ) ) ) {
        g_pf.export_dialog_open = true;
        profiler_open_export_dialog ( "ProfilerExportDialog", _( "Export profiler data as CSV" ), ".csv,.*", "profiler", "csv" );
    };
    ui_test_mark ( "pf.export" );
    if ( ui_toolbar_button ( _L ( "Reset##pf_reset" ), ICON_LC_ROTATE_CCW, true,
                             _( "Clear all rows and counters (asks first when there is something to clear)." ) ) ) {
        if ( pf_has_data ( ) ) g_pf.confirm_reset = true;
        else profiler_send_reset ( );
    };
    ui_test_mark ( "pf.reset" );
    ui_toolbar_end ( );
}


/* ========================================================================= */
/*  Tabulka                                                                  */
/* ========================================================================= */

/**
 * @brief Bublina řádku: návod ke klikání a údaje řádku.
 * @param idx Index do g_pf.entries.
 */
static void pf_row_tooltip ( int idx )
{
    const st_PROF_ENTRY &e = g_pf.entries[ (size_t) idx ];
    /* písmo bubliny se vyjme před EndTooltip() (UiTooltipScope) */
    UiTooltipScope tip;
    if ( !tip ) return;
    {
        char name[ 256 ];
        ImGui::TextUnformatted ( pf_row_name ( idx, name, sizeof ( name ) ) );
        ImGui::Separator ( );
        ImGui::TextUnformatted ( _( "Left click: open in Disassembly #1" ) );
        ImGui::TextUnformatted ( _( "Right click: more actions (BP, Bookmark, Disasm #2-5)" ) );
        ImGui::Separator ( );
        ImGui::Text ( "%s 0x%04X", _( "Address:" ), e.target_addr );
        ImGui::Text ( "%s %s", _( "Kind:" ), kind_to_str ( e.kind ) );
        ImGui::Text ( "%s %llu", _( "Calls:" ), (unsigned long long) e.calls );
        ImGui::Text ( "%s %llu T", _( "Excl:" ), (unsigned long long) e.cycles_excl_sum );
        ImGui::Text ( "%s %llu T", _( "Incl:" ), (unsigned long long) e.cycles_incl_sum );
        if ( e.calls > 0 ) {
            ImGui::Text ( "%s %llu T", _( "Avg:" ), (unsigned long long) ( e.cycles_incl_sum / e.calls ) );
            ImGui::Text ( "%s %llu / %llu T", _( "Min/Max:" ), (unsigned long long) e.cycles_incl_min,
                          (unsigned long long) e.cycles_incl_max );
        };
    }
}


/**
 * @brief Kontextová nabídka řádku nad kopií řádku z okamžiku pravého kliku.
 *
 * Položky beze změny: Set Breakpoint, Add Bookmark (jméno symbolu, jinak
 * "#XXXX" pro okno Bookmarks), Show in Disassembly #2 až #5.
 *
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
static void pf_row_context ( void )
{
    if ( g_pf.ctx_request ) {
        ImGui::OpenPopup ( "##pf_row_ctx" );
        g_pf.ctx_request = false;
    };
    if ( !ImGui::BeginPopup ( "##pf_row_ctx" ) ) return;
    const st_PROF_ENTRY &e = g_pf.ctx_entry;
    if ( ImGui::MenuItem ( _L ( "Set Breakpoint###pf_bp" ) ) ) dbg_ui_bp_add ( e.target_addr, NULL );
    if ( ImGui::MenuItem ( _L ( "Add Bookmark###pf_bm" ) ) ) {
        char bm_input[ 64 ];
        if ( !g_pf.ctx_name.empty ( ) ) snprintf ( bm_input, sizeof ( bm_input ), "%s", g_pf.ctx_name.c_str ( ) );
        else snprintf ( bm_input, sizeof ( bm_input ), "#%04X", e.target_addr );
        bookmarks_add ( bm_input, "" );
        if ( g_gui ) g_gui->showBookmarksWindow = true;
    };
    ImGui::Separator ( );
    if ( ImGui::MenuItem ( _L ( "Show in Disassembly #2###pf_d2" ) ) ) dbg_disasm_show_in_slot ( 1, e.target_addr );
    if ( ImGui::MenuItem ( _L ( "Show in Disassembly #3###pf_d3" ) ) ) dbg_disasm_show_in_slot ( 2, e.target_addr );
    if ( ImGui::MenuItem ( _L ( "Show in Disassembly #4###pf_d4" ) ) ) dbg_disasm_show_in_slot ( 3, e.target_addr );
    if ( ImGui::MenuItem ( _L ( "Show in Disassembly #5###pf_d5" ) ) ) dbg_disasm_show_in_slot ( 4, e.target_addr );
    ImGui::EndPopup ( );
}


/**
 * @brief Číselná buňka zarovnaná vpravo (neproporcionálně).
 * @param v         Hodnota.
 * @param col_token Token barvy textu.
 */
static void pf_cell_u64 ( uint64_t v, unsigned col_token )
{
    char num[ 32 ];
    snprintf ( num, sizeof ( num ), "%llu", (unsigned long long) v );
    ui_tool_cell_static ( num, col_token, true, true );
}


/**
 * @brief Jeden řádek tabulky.
 *
 * Položka přes celý řádek nese výběr a kliky jako dřív: klik vybere řádek
 * a otevře cílovou adresu v Disassembly #1, pravý klik vybere a otevře
 * nabídku nad kopií řádku.
 *
 * @param idx   Index do g_pf.entries.
 * @param first true = první vykreslený řádek (značka pro testy).
 */
static void pf_render_row ( int idx, bool first )
{
    const st_PROF_ENTRY &e = g_pf.entries[ (size_t) idx ];
    const bool selected = g_pf.has_sel && g_pf.sel_addr == e.target_addr && g_pf.sel_kind == e.kind;
    ui_tool_table_row ( selected );
    ImGui::PushID ( (int) e.target_addr | ( (int) e.kind << 16 ) );

    const ImVec2 pos = ImGui::GetCursorScreenPos ( );
    ImGui::PushStyleColor ( ImGuiCol_Header, ImVec4 ( 0.0f, 0.0f, 0.0f, 0.0f ) );
    if ( ImGui::Selectable ( "##row", selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                             ImVec2 ( 0.0f, ui_px ( UI_TOOL_ROW_H ) ) ) ) {
        g_pf.has_sel = true;
        g_pf.sel_addr = e.target_addr;
        g_pf.sel_kind = e.kind;
        dbg_disasm_show_in_slot ( 0, e.target_addr );
    };
    ImGui::PopStyleColor ( );
    if ( first ) ui_test_mark ( "pf.row0" );
    if ( ImGui::IsItemHovered ( ImGuiHoveredFlags_DelayNormal ) ) pf_row_tooltip ( idx );
    if ( ImGui::IsItemHovered ( ) && ImGui::IsMouseReleased ( ImGuiMouseButton_Right ) ) {
        g_pf.has_sel = true;
        g_pf.sel_addr = e.target_addr;
        g_pf.sel_kind = e.kind;
        g_pf.ctx_entry = e;
        g_pf.ctx_name = g_pf.names[ (size_t) idx ];
        g_pf.ctx_request = true;
    };
    ImGui::SetCursorScreenPos ( pos );

    char name[ 256 ];
    ui_tool_cell_static ( pf_row_name ( idx, name, sizeof ( name ) ), g_pf.names[ (size_t) idx ].empty ( ) ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT,
                          false, false );
    ImGui::TableSetColumnIndex ( PF_COL_ADDR );
    ui_tool_cell_static_hex ( e.target_addr, 4, UI_COL_TEXT );
    ImGui::TableSetColumnIndex ( PF_COL_KIND );
    ui_tool_cell_static ( kind_to_str ( e.kind ), kind_is_irq ( e.kind ) || e.kind == CS_KIND_NMI ? UI_COL_ACCENT_TEXT : UI_COL_TEXT_SECONDARY,
                          true, false );
    ImGui::TableSetColumnIndex ( PF_COL_CALLS );
    pf_cell_u64 ( e.calls, UI_COL_TEXT );
    const double frac = ( g_pf.view_total_excl > 0 ) ? (double) e.cycles_excl_sum / (double) g_pf.view_total_excl : 0.0;
    if ( ImGui::TableSetColumnIndex ( PF_COL_EXCL_PCT ) ) {
        char pct[ 24 ];
        snprintf ( pct, sizeof ( pct ), "%.2f%%", 100.0 * frac );
        ui_tool_cell_static ( pct, UI_COL_TEXT, true, true );
    };
    if ( ImGui::TableSetColumnIndex ( PF_COL_BAR ) ) ui_tool_cell_bar ( (float) frac );
    ImGui::TableSetColumnIndex ( PF_COL_EXCL );
    pf_cell_u64 ( e.cycles_excl_sum, UI_COL_TEXT_SECONDARY );
    ImGui::TableSetColumnIndex ( PF_COL_INCL );
    pf_cell_u64 ( e.cycles_incl_sum, UI_COL_TEXT_SECONDARY );
    ImGui::TableSetColumnIndex ( PF_COL_AVG );
    if ( e.calls > 0 ) pf_cell_u64 ( e.cycles_incl_sum / e.calls, UI_COL_TEXT );
    else ui_tool_cell_static ( "-", UI_COL_TEXT_SECONDARY, true, true );
    ImGui::TableSetColumnIndex ( PF_COL_MIN );
    if ( e.calls > 0 ) pf_cell_u64 ( e.cycles_incl_min, UI_COL_TEXT_SECONDARY );
    else ui_tool_cell_static ( "-", UI_COL_TEXT_SECONDARY, true, true );
    ImGui::TableSetColumnIndex ( PF_COL_MAX );
    pf_cell_u64 ( e.cycles_incl_max, UI_COL_TEXT_SECONDARY );
    ImGui::PopID ( );
}


/**
 * @brief Tabulka viditelných řádků (clipper) nebo prázdný stav.
 *
 * Prázdné stavy: bez první odpovědi jádra; profiler stojí a agregát je
 * prázdný (tlačítko Start profiler zapne); profiler běží a ještě nic
 * nezaznamenal; filtr nebo štítky skryly všechny řádky (tlačítko Clear
 * Filter smaže text filtru a zapne všechny štítky).
 */
static void render_table ( void )
{
    if ( !g_pf.valid ) {
        ui_empty_state ( ICON_LC_GAUGE, _( "No data from the emulator yet." ), NULL, NULL );
        return;
    };
    if ( g_pf.entries.empty ( ) ) {
        if ( !g_pf.active ) {
            if ( ui_empty_state_ex ( ICON_LC_GAUGE, _( "The function profiler is stopped" ),
                                     _( "Press Start and let the emulation run. Every CALL, RST, interrupt and NMI target becomes a row." ),
                                     _L ( "Start##pf_empty_start" ), ICON_LC_PLAY ) ) {
                profiler_send_set_active ( true );
            };
            ui_test_mark ( "pf.empty_action" );
        }
        else {
            ui_empty_state ( ICON_LC_GAUGE, _( "No calls recorded yet" ), _( "Rows appear as the running program calls subroutines." ), NULL );
        };
        return;
    };
    if ( g_pf.view.empty ( ) ) {
        if ( ui_empty_state_ex ( ICON_LC_FILTER, _( "No rows match the filter." ), _( "The filter text and the kind switches hide all rows." ),
                                 _L ( "Clear Filter##pf_empty_clear" ), NULL ) ) {
            g_pf.filter_buf[ 0 ] = '\0';
            for ( bool &k : g_pf.kinds ) k = true;
        };
        ui_test_mark ( "pf.empty_action" );
        return;
    };

    if ( !ui_tool_table_begin ( "##pf_functions", PF_COL_COUNT,
                                ImGuiTableFlags_Reorderable | ImGuiTableFlags_Hideable | ImGuiTableFlags_Sortable | ImGuiTableFlags_SortMulti ) ) {
        return;
    };
    const char *h_func = _L ( "Function##pf_col_func" );
    const char *h_addr = _L ( "Address##pf_col_addr" );
    const char *h_kind = _L ( "Kind##pf_col_kind" );
    const char *h_calls = _L ( "Calls##pf_col_calls" );
    const char *h_pct = _L ( "Excl %##pf_col_pct" );
    const char *h_excl = _L ( "Excl##pf_col_excl" );
    const char *h_incl = _L ( "Incl##pf_col_incl" );
    const char *h_avg = _L ( "Avg##pf_col_avg" );
    const char *h_min = _L ( "Min##pf_col_min" );
    const char *h_max = _L ( "Max##pf_col_max" );
    const ImGuiTableColumnFlags fx = ImGuiTableColumnFlags_WidthFixed;
    ImGui::TableSetupColumn ( h_func, ImGuiTableColumnFlags_WidthStretch, 1.0f, PF_COL_FUNCTION );
    ImGui::TableSetupColumn ( h_addr, fx, profiler_col_w ( h_addr, "0x0000", true ), PF_COL_ADDR );
    ImGui::TableSetupColumn ( h_kind, fx, profiler_col_w ( h_kind, "IRQ-IM2", true ), PF_COL_KIND );
    ImGui::TableSetupColumn ( h_calls, fx, profiler_col_w ( h_calls, "9999999", true ), PF_COL_CALLS );
    ImGui::TableSetupColumn ( h_pct, fx | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending,
                              profiler_col_w ( h_pct, "100.00%", true ) + ui_px ( 16.0f ), PF_COL_EXCL_PCT );
    ImGui::TableSetupColumn ( "##pf_col_bar", fx | ImGuiTableColumnFlags_NoSort, ui_px ( 96.0f ), PF_COL_BAR );
    ImGui::TableSetupColumn ( h_excl, fx | ImGuiTableColumnFlags_PreferSortDescending, profiler_col_w ( h_excl, "9999999999", true ), PF_COL_EXCL );
    ImGui::TableSetupColumn ( h_incl, fx | ImGuiTableColumnFlags_PreferSortDescending, profiler_col_w ( h_incl, "9999999999", true ), PF_COL_INCL );
    ImGui::TableSetupColumn ( h_avg, fx | ImGuiTableColumnFlags_PreferSortDescending, profiler_col_w ( h_avg, "9999999", true ), PF_COL_AVG );
    ImGui::TableSetupColumn ( h_min, fx | ImGuiTableColumnFlags_PreferSortDescending, profiler_col_w ( h_min, "9999999", true ), PF_COL_MIN );
    ImGui::TableSetupColumn ( h_max, fx | ImGuiTableColumnFlags_PreferSortDescending, profiler_col_w ( h_max, "9999999", true ), PF_COL_MAX );

    /* bubliny záhlaví (texty beze změny, jen zápis adres 0x) */
    static const char *const k_col_tooltips[ PF_COL_COUNT ] = {
        N_( "Symbol name from sym_db (NoICE / .map / .sym / .lbl).\n"
            "Fallback 'func_XXXX' = no symbol loaded for that addr.\n"
            "Tip: load .sym BEFORE Start for named functions." ),
        N_( "Entry address of the function (CALL/RST/IRQ target)." ),
        N_( "Origin of the entry:\n"
            "  CALL    = CALL nn / CALL cc,nn\n"
            "  RST     = RST n*8 (1-byte opcode)\n"
            "  IRQ-IM0 = IRQ accept in IM 0\n"
            "  IRQ-IM1 = IRQ accept in IM 1 (= RST 0x38)\n"
            "  IRQ-IM2 = IRQ accept in IM 2 (vector dispatch)\n"
            "  NMI     = NMI accept (= CALL 0x0066)" ),
        N_( "Number of paired on_enter events for this bucket\n"
            "since last Reset." ),
        /* jmenovatel je součet Excl viditelných řádků (po filtru a štítcích), jako před redesignem */
        N_( "Exclusive cycles as percentage of the Exclusive sum\n"
            "of the rows shown (after the filter and the kind switches).\n"
            "Sort here to find HOT SPOTS - functions that actually\n"
            "burn CPU time (excluding nested calls)." ),
        NULL,
        N_( "Exclusive cycles = T-states spent ONLY in this function,\n"
            "NOT counting nested calls.\n"
            "Excl = Incl - sum(Incl of children).\n"
            "Excl <= Incl always. Leaf function: Excl == Incl." ),
        N_( "Inclusive cycles = T-states from entry to RET,\n"
            "INCLUDING all nested calls (CALL/RST/IRQ).\n"
            "High Incl + low Excl = dispatcher function (calls a lot,\n"
            "does little itself)." ),
        N_( "Average inclusive cycles per call = Incl / Calls." ),
        N_( "Shortest single inclusive call.\n"
            "For raster routines: Min ~= Max = stable timing.\n"
            "Max >> Min = occasional slow path." ),
        N_( "Longest single inclusive call." ),
    };
    const char *tips[ PF_COL_COUNT ];
    for ( int c = 0; c < PF_COL_COUNT; c++ ) tips[ c ] = k_col_tooltips[ c ] ? _( k_col_tooltips[ c ] ) : NULL;
    ui_tool_table_headers_tips ( tips );

    /* řazení: jen první klíč; změna řazení sestaví seznam znovu */
    ImGuiTableSortSpecs *specs = ImGui::TableGetSortSpecs ( );
    if ( specs && specs->SpecsDirty ) {
        if ( specs->SpecsCount > 0 ) {
            const ImGuiTableColumnSortSpecs &s = specs->Specs[ 0 ];
            g_pf.sort_col = (int) s.ColumnUserID;
            g_pf.sort_asc = ( s.SortDirection == ImGuiSortDirection_Ascending );
        };
        specs->SpecsDirty = false;
        g_pf.view_dirty = true;
        pf_view_update ( );
    };

    ImGuiListClipper clip;
    clip.Begin ( (int) g_pf.view.size ( ), ui_px ( UI_TOOL_ROW_H ) );
    bool first = true;
    while ( clip.Step ( ) ) {
        for ( int r = clip.DisplayStart; r < clip.DisplayEnd; r++ ) {
            pf_render_row ( g_pf.view[ (size_t) r ], first );
            first = false;
        };
    };
    ui_tool_table_end ( );
}


/* ========================================================================= */
/*  Stavový řádek                                                            */
/* ========================================================================= */

/**
 * @brief Stavový řádek: vlevo kontrolka a stav profileru (s počtem přetečení), vpravo součty s bublinou vysvětlivek.
 */
static void render_status_bar ( void )
{
    char left[ 160 ];
    en_UI_STATUS led = g_pf.active ? UI_STATUS_OK : UI_STATUS_IDLE;
    en_UI_STATUS tone = g_pf.active ? UI_STATUS_OK : UI_STATUS_IDLE;
    if ( !g_pf.valid ) snprintf ( left, sizeof ( left ), "%s", _( "No data" ) );
    /* kontext překladu: prosté "Running" patří oknu Version Check (běžící = nainstalovaná verze) */
    else snprintf ( left, sizeof ( left ), "%s", g_pf.active ? C_( "profiler state", "Running" ) : C_( "profiler state", "Stopped" ) );
    if ( g_pf.valid && g_pf.overflow_count > 0 ) {
        const size_t used = strlen ( left );
        snprintf ( left + used, sizeof ( left ) - used, "   %s %u", _( "Overflow" ), g_pf.overflow_count );
        tone = UI_STATUS_WARN;
    };
    char right[ 256 ] = "";
    if ( g_pf.valid ) {
        snprintf ( right, sizeof ( right ), _( "Total cycles %llu   Calls %llu   IRQ %u   Unmatched %u   Buckets %d" ),
                   (unsigned long long) g_pf.total_cycles_64, (unsigned long long) g_pf.total_calls, g_pf.irq_entries,
                   g_pf.unmatched_returns, (int) g_pf.entries.size ( ) );
    };
    ui_statusline_led ( led, left, tone, right );
    if ( ui_statusline_right_hovered ( ) ) {
        char tip[ 4096 ];
        snprintf ( tip, sizeof ( tip ), "%s\n\n%s\n\n%s\n\n%s\n\n%s",
                   _( "Total profiled T-states since last Reset.\n"
                      "= sum of Excl across all buckets." ),
                   _( "Total on_enter events (CALL + RST + IRQ + NMI accepts)\n"
                      "since last Reset. = sum of Calls column." ),
                   _( "How many of 'Calls' were IRQ or NMI accept events\n"
                      "(= IM 0 / IM 1 / IM 2 / NMI, not CALL or RST)." ),
                   _( "RET / RETI / RETN events with no paired CALL in shadow\n"
                      "stack ('divergent returns').\n"
                      "\n"
                      "Causes:\n"
                      "  - PUSH addr + RET trampoline (BDOS dispatch tables)\n"
                      "  - longjmp pattern (restore SP and RET)\n"
                      "  - self-modifying return address on stack\n"
                      "  - ISR ending with RET instead of RETI\n"
                      "\n"
                      "Profiler skips these in aggregation (no paired enter).\n"
                      "\n"
                      "0 or a few = OK, data trustworthy.\n"
                      "Growing steadily = multi-stack OS pattern (CP/M, NIPOS)\n"
                      "= V1 measurements NOT accurate, waiting on callstack\n"
                      "V1.5+ scope BPs." ),
                   _( "Unique (target_addr, kind) entries in the aggregator.\n"
                      "Each bucket = one row in the table.\n"
                      "\n"
                      "A bucket is created at first entry to that\n"
                      "(address, kind) combination. Cleared only by Reset.\n"
                      "\n"
                      "Typical Z80 game / demo: tens to hundreds.\n"
                      "Thousands and growing = SMC or banked code mixing\n"
                      "into the same buckets, data may be misleading.\n"
                      "\n"
                      "Memory cost: ~64 B per bucket." ) );
        /* písmo a zalamování bubliny se vyjmou před EndTooltip() (UiTooltipScope) */
        if ( UiTooltipScope tip_window{} ) {
            ImGui::TextUnformatted ( tip );
        };
    };
    if ( g_pf.valid && g_pf.overflow_count > 0 ) {
        /* bublina přetečení nad levým textem (stav) */
        const ImVec2 mn = ImGui::GetItemRectMin ( ), mx = ImGui::GetItemRectMax ( );
        if ( ImGui::IsMouseHoveringRect ( mn, mx ) && ImGui::IsWindowHovered ( ) ) {
            ui_tooltip_show (_( "Parallel stack push beyond PROFILER_MAX_DEPTH (256).\n"
                                         "Extreme nesting depth - shouldn't happen in normal Z80\n"
                                         "code. Investigate or Reset." ) );
        };
    };
}


/* ========================================================================= */
/*  Veřejné rozhraní                                                         */
/* ========================================================================= */

extern "C" void dbg_profiler_render ( void )
{
    /* obnova z jádra každých 250 ms (jen když se záložka kreslí) */
    const double now = ImGui::GetTime ( );
    if ( !g_pf.test_hold && ( g_pf.last_refresh_time_s < 0.0 || ( now - g_pf.last_refresh_time_s ) > 0.25 ) ) {
        g_pf.last_refresh_time_s = now;
        profiler_refresh ( );
    };
    pf_names_update ( );
    pf_view_update ( );
    /* výběr řádku, který z agregátu zmizel, se zruší */
    if ( g_pf.has_sel ) {
        bool found = false;
        for ( const st_PROF_ENTRY &e : g_pf.entries ) {
            if ( e.target_addr == g_pf.sel_addr && e.kind == g_pf.sel_kind ) {
                found = true;
                break;
            };
        };
        if ( !found ) g_pf.has_sel = false;
    };

    ImGui::PushID ( "pf" );
    render_toolbar ( );
    if ( ImGui::BeginChild ( "##pf_body", ImVec2 ( 0.0f, -ui_statusline_height ( ) ) ) ) {
        render_table ( );
        pf_row_context ( );
    };
    ImGui::EndChild ( );
    render_status_bar ( );

    if ( ui_confirm_modal ( "pf_confirm_reset", &g_pf.confirm_reset, _( "Reset Profiler?" ),
                            _( "Clear all profiler rows and counters (calls, cycles, unmatched returns, overflows)?" ),
                            _L ( "Reset##pf_confirm_reset_yes" ), true ) == 1 ) {
        profiler_send_reset ( );
    };
    render_export_dialog ( );
    (void) ui_message_modal ( "pf_export_error", &g_pf.export_error_open, _( "Export Error" ), g_pf.export_error_msg );
    ImGui::PopID ( );
}


extern "C" void dbg_profiler_test_inject ( const st_PROF_ENTRY *entries, int count, bool active )
{
    g_pf.test_hold = true;
    g_pf.entries.clear ( );
    if ( entries && count > 0 ) g_pf.entries.assign ( entries, entries + count );
    g_pf.total_cycles_64 = 0;
    g_pf.total_calls = 0;
    g_pf.irq_entries = 0;
    for ( const st_PROF_ENTRY &e : g_pf.entries ) {
        g_pf.total_cycles_64 += e.cycles_excl_sum;
        g_pf.total_calls += e.calls;
        if ( kind_is_irq ( e.kind ) || e.kind == CS_KIND_NMI ) g_pf.irq_entries += (uint32_t) e.calls;
    };
    g_pf.active = active;
    g_pf.valid = true;
    g_pf.names_dirty = true;
    g_pf.view_dirty = true;
}


extern "C" void dbg_profiler_test_set_filter ( const char *text )
{
    g_strlcpy ( g_pf.filter_buf, text ? text : "", sizeof ( g_pf.filter_buf ) );
}


extern "C" void dbg_profiler_test_set_active ( bool active )
{
    g_pf.active = active;
}


extern "C" int dbg_profiler_test_view_count ( void )
{
    return (int) g_pf.view.size ( );
}


extern "C" int dbg_profiler_test_view_addr ( int index )
{
    if ( index < 0 || (size_t) index >= g_pf.view.size ( ) ) return -1;
    return (int) g_pf.entries[ (size_t) g_pf.view[ (size_t) index ] ].target_addr;
}


extern "C" unsigned dbg_profiler_test_view_rebuilds ( void )
{
    return g_pf.view_rebuilds;
}


extern "C" bool dbg_profiler_test_kind_shown ( int chip )
{
    return chip >= 0 && chip < PF_KINDS && g_pf.kinds[ chip ];
}


extern "C" void dbg_profiler_test_release ( void )
{
    /* přiřazení drží objekt na místě */
    g_pf = ProfilerPanelState ( );
}


#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
