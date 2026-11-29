/**
 * @file mhmap_window.cpp
 * @brief Okno Memory Heatmap: nabídky File a View, lišta, seznam regionů, mřížka, boční panel, stavový řádek.
 *
 * Rozvržení (dávka 11b): nabídka File (Export..., Import..., Export on
 * Exit, operace s importem, Reset All Counters...) a View (boční panel,
 * regiony, barvy kanálů s legendou, Show S); lišta s režimem záznamu
 * a kontrolkou, kanálem barvy, měřítkem, prahem a zoomem; vlevo seznam
 * viditelných regionů s lidskými jmény a počtem aktivních buněk;
 * uprostřed mřížka (mhmap_window_grid.cpp), vpravo boční panel (vybraná
 * buňka, statistika regionu, zdroj dat, Reset Region...); dole stavový
 * řádek se stavem záznamu. Nulování a zahození importu se ptají.
 *
 * Data čte UI vlákno přímo z g_mhmap (nebo z importované kopie);
 * změny živých čítačů posílá emu vláknu přes frontu dbgapi
 * (dbg_ui_mhmap_*()).
 *
 * ----------------------------- License -------------------------------------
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
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "main.h"

#include "mzarch/mzarch_config.h"

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) && ( ( MZARCH == 800 ) || ( MZARCH == 1500 ) || ( MZARCH == 700 ) )

#include <climits>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <string>

#include <glib/gstdio.h> /* g_fopen(): cesta v UTF-8 nezávisle na locale CRT */

#include "libs/imgui/imgui.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"

#include "debugger/debugger.h"
#include "debugger/mhmap.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"

#include "mhmap_window.h"
#include "mhmap_window_state.h"
#include "mhmap_window_grid.h"


/* ========================================================================= */
/*  Globální stav                                                            */
/* ========================================================================= */


extern "C"
{
    st_MHMAP_WINDOW g_mhmap_window = {};
}


/* Stav file dialogu - drží se mimo render funkce, aby dialog mohl
 * pokračovat napříč framy po zavření menu. */
static bool s_export_dialog_open = false;
static bool s_import_dialog_open = false;

/* Výsledek posledního importu: chyba (s_import_status_is_error) nebo popis
 * načtených dat. Chybu ukáže okénko, popis oddíl Source bočního panelu
 * (zůstává do Drop). */
static char s_import_status[ 256 ] = { 0 };
static bool s_import_status_is_error = false;


/**
 * @brief Výchozí barvy kanálů R, W, X, S režimu RGB (jediná kopie: výchozí stav, INI, Reset to Defaults).
 *
 * R = modrá, W = červená, X = zelená, S = azurová (V5). Hodnoty IM_COL32
 * (AABBGGRR v paměti).
 */
static const unsigned s_default_colors[ 4 ] = {
    IM_COL32 (   0,   0, 255, 255 ),  /* R */
    IM_COL32 ( 255,   0,   0, 255 ),  /* W */
    IM_COL32 (   0, 255,   0, 255 ),  /* X */
    IM_COL32 (   0, 255, 255, 255 ),  /* S */
};


/* ========================================================================= */
/*  State init                                                               */
/* ========================================================================= */


extern "C" void mhmap_window_state_init ( void )
{
    if ( g_mhmap_window.initialized ) return;

    g_mhmap_window.selected_region_idx  = 0;          /* první region = bus */
    g_mhmap_window.selected_cell_offset = -1;
    g_mhmap_window.color_mode           = MHMAP_WINDOW_COLOR_RGB;
    g_mhmap_window.log_scale            = true;
    g_mhmap_window.threshold            = 0;
    g_mhmap_window.zoom                 = 2;
    g_mhmap_window.side_panel_visible   = true;
    g_mhmap_window.data_source          = MHMAP_WINDOW_DATA_LIVE;
    g_mhmap_window.have_import          = false;
    g_mhmap_window.import_data          = NULL;
    /* Výchozí viditelnost: bus, ram, rom-*, vram, iorq-8bit (+ iorq-gdg na MZ-800),
     * memext. */
#if MZARCH == 800
    /* index 22 = memext (po iorq-gdg = 21) */
    g_mhmap_window.region_visibility_mask = 0x0070003Fu;  /* bus,ram,rom-lower,rom-cg,rom-upper,vram,iorq-8bit,iorq-gdg,memext */
#elif MZARCH == 1500
    /* index 9 = memext (po iorq-8bit = 8) */
    g_mhmap_window.region_visibility_mask = 0x0000031Fu;  /* bus,ram,rom,cgrom,vram,iorq-8bit,memext */
#elif MZARCH == 700
    /* index 6 = memext (po iorq-8bit = 5), 7 regionů celkem */
    g_mhmap_window.region_visibility_mask = 0x0000007Fu;  /* bus,ram,rom,cgrom,vram,iorq-8bit,memext */
#endif
    g_mhmap_window.color_r_rgba = s_default_colors[ 0 ];
    g_mhmap_window.color_w_rgba = s_default_colors[ 1 ];
    g_mhmap_window.color_x_rgba = s_default_colors[ 2 ];
    g_mhmap_window.color_s_rgba = s_default_colors[ 3 ];
    g_mhmap_window.show_s_category      = true;
    g_mhmap_window.initialized          = true;
}


extern "C" void mhmap_window_register_persistence ( void *cmod_void )
{
    if ( !cmod_void ) return;

    /* Defaults musí být v g_mhmap_window před voláním cfgelement_set_handlers,
     * aby propagace z .ini přepsala správné výchozí stavy (a ne BSS nuly,
     * které by zůstaly pokud .ini klíč chybí - cfgmodule pro každý element
     * propaguje default registered při volání register_new_element). */
    mhmap_window_state_init ( );

    st_CFGMODULE *cmod = (st_CFGMODULE *)cmod_void;
    st_CFGELEMENT *elm;

    /* Color mode (KEYWORD: RGB / R / W / X / S [V5]). */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_color_mode",
                                           CFGENTYPE_KEYWORD, (int)MHMAP_WINDOW_COLOR_RGB,
                                           (int)MHMAP_WINDOW_COLOR_RGB, "RGB",
                                           (int)MHMAP_WINDOW_COLOR_R,   "R",
                                           (int)MHMAP_WINDOW_COLOR_W,   "W",
                                           (int)MHMAP_WINDOW_COLOR_X,   "X",
                                           (int)MHMAP_WINDOW_COLOR_S,   "S",
                                           -1 );
    cfgelement_set_handlers ( elm, (void *)&g_mhmap_window.color_mode, (void *)&g_mhmap_window.color_mode );

    /* Log scale (BOOL). Pole jsou bool: vazba cfgelement_bind_bool() (vazba
     * handlery by četla a zapisovala int přes sousední bajty). */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_log_scale", CFGENTYPE_BOOL, 1 );
    cfgelement_bind_bool ( elm, &g_mhmap_window.log_scale );

    /* Threshold (UNSIGNED). */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_threshold",
                                           CFGENTYPE_UNSIGNED, 0, 0, 0xffffffff );
    cfgelement_set_handlers ( elm, (void *)&g_mhmap_window.threshold, (void *)&g_mhmap_window.threshold );

    /* Zoom (UNSIGNED, range 1-32 = všechny kroky komba a Ctrl + kolečka;
     * V194: dřív 1-8, uložená 16 a 32 se po startu nenačetla). Hodnotu mimo
     * kroky srovná mhmap_window_render(). */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_zoom",
                                           CFGENTYPE_UNSIGNED, 2, 1, 32 );
    cfgelement_set_handlers ( elm, (void *)&g_mhmap_window.zoom, (void *)&g_mhmap_window.zoom );

    /* Side panel visible (BOOL). */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_side_panel_visible", CFGENTYPE_BOOL, 1 );
    cfgelement_bind_bool ( elm, &g_mhmap_window.side_panel_visible );

    /* Selected region index (UNSIGNED).
     * Pozn.: plán doporučoval TEXT s region name proti přeházení enum pořadí.
     * Pro KISS používáme idx; pokud uživatel přepne architekturu nebo se změní
     * region table, idx se za běhu klampne na rozsah dostupných regionů. */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_selected_region_idx",
                                           CFGENTYPE_UNSIGNED, 0, 0, 99 );
    cfgelement_set_handlers ( elm, (void *)&g_mhmap_window.selected_region_idx, (void *)&g_mhmap_window.selected_region_idx );

    /* Region visibility bitmask (UNSIGNED, 32-bit). Default 0xFFFFFFFF (vše
     * viditelné). Bit i = region i v export tabulce je viditelný jako tab. */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_region_visibility_mask",
                                           CFGENTYPE_UNSIGNED, 0xFFFFFFFFu, 0, 0xFFFFFFFFu );
    cfgelement_set_handlers ( elm, (void *)&g_mhmap_window.region_visibility_mask, (void *)&g_mhmap_window.region_visibility_mask );

    /* Custom barvy pro RGB color mode (UNSIGNED, RGBA). */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_color_r_rgba",
                                           CFGENTYPE_UNSIGNED, s_default_colors[ 0 ], 0, 0xFFFFFFFFu );
    cfgelement_set_handlers ( elm, (void *)&g_mhmap_window.color_r_rgba, (void *)&g_mhmap_window.color_r_rgba );

    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_color_w_rgba",
                                           CFGENTYPE_UNSIGNED, s_default_colors[ 1 ], 0, 0xFFFFFFFFu );
    cfgelement_set_handlers ( elm, (void *)&g_mhmap_window.color_w_rgba, (void *)&g_mhmap_window.color_w_rgba );

    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_color_x_rgba",
                                           CFGENTYPE_UNSIGNED, s_default_colors[ 2 ], 0, 0xFFFFFFFFu );
    cfgelement_set_handlers ( elm, (void *)&g_mhmap_window.color_x_rgba, (void *)&g_mhmap_window.color_x_rgba );

    /* V5: color pro S kategorii (default cyan). */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_color_s_rgba",
                                           CFGENTYPE_UNSIGNED, s_default_colors[ 3 ], 0, 0xFFFFFFFFu );
    cfgelement_set_handlers ( elm, (void *)&g_mhmap_window.color_s_rgba, (void *)&g_mhmap_window.color_s_rgba );

    /* V5: toggle Show S kategorie v heatmap (default ON). */
    elm = cfgmodule_register_new_element ( cmod, (char *)"mhwindow_show_s_category",
                                           CFGENTYPE_BOOL, 1 );
    cfgelement_bind_bool ( elm, &g_mhmap_window.show_s_category );
}


/* ========================================================================= */
/*  Import (Phase F)                                                         */
/* ========================================================================= */


/**
 * @brief Vrátit pointer na cell array regionu uvnitř libovolné instance st_MHMAP.
 *
 * Live i imported buffer mají stejný layout (oba jsou st_MHMAP). Region
 * popis dává @c buffer = &g_mhmap.<field>; offset od základu g_mhmap je
 * stejný jako offset stejného pole v import_data. Funkce přepočítá offset
 * a vrátí příslušný pointer v cílovém bufferu.
 *
 * @param region Region popis z @c mhmap_get_export_regions.
 * @param base   Základ st_MHMAP instance (typicky @c &g_mhmap nebo @c import_data).
 * @return Pointer na první cell regionu v daném bufferu.
 */
static const st_MHMAP_CELL *cells_in_buffer ( const st_MHMAP_EXPORT_REGION *region, const void *base )
{
    if ( !region || !base ) return NULL;
    ptrdiff_t off = (const uint8_t *)region->buffer - (const uint8_t *)&g_mhmap;
    return (const st_MHMAP_CELL *)( (const uint8_t *)base + off );
}


/**
 * @brief Vrátit cell array podle aktuálního @c data_source.
 *
 * V Live módu vrací přímo @c region->buffer. V Imported módu vrátí
 * příslušnou oblast v @c g_mhmap_window.import_data.
 */
static const st_MHMAP_CELL *cells_active ( const st_MHMAP_EXPORT_REGION *region )
{
    if ( !region ) return NULL;
    if ( g_mhmap_window.data_source == MHMAP_WINDOW_DATA_IMPORTED && g_mhmap_window.have_import )
    {
        return cells_in_buffer ( region, g_mhmap_window.import_data );
    }
    return (const st_MHMAP_CELL *)region->buffer;
}


/**
 * @brief Je znak bílé místo JSON (mezera, tabulátor, konec řádku)?
 * @param c Znak.
 * @return true = bílé místo.
 */
static bool json_is_space ( char c )
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}


/**
 * @brief Najde v rozsahu klíč JSON "name" a vrátí začátek jeho hodnoty.
 *
 * Mezi klíčem a dvojtečkou i za dvojtečkou smí být bílé místo: export
 * (mhmap_export(), json-glib s pretty výstupem) píše "key" : value,
 * dřívější kontrola hledala jen "key": value a vlastní export odmítla
 * jako "Unsupported format version (need 2).". Výskyt jména, za kterým
 * dvojtečka nenásleduje (hodnota jiného klíče), se přeskočí.
 *
 * @param start Začátek rozsahu.
 * @param end   Konec rozsahu (za posledním znakem).
 * @param name  Jméno klíče bez uvozovek (ASCII, bez escape).
 * @return Ukazatel na první znak hodnoty za dvojtečkou a bílým místem
 *         (uvnitř rozsahu); NULL = klíč v rozsahu není.
 */
static const char *json_find_key ( const char *start, const char *end, const char *name )
{
    if ( !start || !end || !name || end <= start ) return NULL;
    const size_t nlen = strlen ( name );
    for ( const char *p = start; p + nlen + 2 <= end; p++ )
    {
        if ( p[ 0 ] != '"' || p[ nlen + 1 ] != '"' || strncmp ( p + 1, name, nlen ) != 0 ) continue;
        const char *q = p + nlen + 2;
        while ( q < end && json_is_space ( *q ) ) q++;
        if ( q >= end || *q != ':' ) continue;
        q++;
        while ( q < end && json_is_space ( *q ) ) q++;
        if ( q < end ) return q;
    }
    return NULL;
}


/**
 * @brief Pomocný extraktor JSON string hodnoty s rozsahem - "key" : "value".
 *
 * Najde klíč @p name v rozsahu @p start .. @p end (json_find_key()),
 * zkopíruje hodnotu až do uzavírací uvozovky. Bezpečné jen pro ASCII
 * hodnoty bez escape. Vhodné i pro parsování per-region bloků.
 *
 * @param start začátek rozsahu
 * @param end   konec rozsahu (za posledním znakem)
 * @param name  jméno klíče bez uvozovek (např. "created_at")
 * @param out   výstupní buffer
 * @param outsz velikost @p out
 * @return @c true pokud byla neprázdná hodnota nalezena.
 */
static bool extract_json_string_range ( const char *start, const char *end,
                                        const char *name, char *out, size_t outsz )
{
    if ( !out || outsz < 2 ) return false;
    const char *q = json_find_key ( start, end, name );
    if ( !q || *q != '"' ) return false;
    q++;
    size_t i = 0;
    while ( q < end && *q != '"' && i + 1 < outsz )
    {
        out[ i++ ] = *q++;
    }
    out[ i ] = 0;
    return ( i > 0 );
}


/**
 * @brief Celé číslo klíče JSON "name" v celém bufferu.
 * @param buf  null-terminated buffer s meta.json
 * @param name jméno klíče bez uvozovek
 * @param def  hodnota, když klíč chybí
 * @return Hodnota (atoi), nebo @p def.
 */
static int extract_json_int ( const char *buf, const char *name, int def )
{
    if ( !buf ) return def;
    const char *q = json_find_key ( buf, buf + strlen ( buf ), name );
    if ( !q ) return def;
    if ( !( ( *q >= '0' && *q <= '9' ) || *q == '-' ) ) return def;
    return atoi ( q );
}


/* Naparsovaná metadata pro UI feedback (zachycena při validaci). */
static int  s_import_meta_arch    = 0;
static char s_import_meta_created[ 32 ] = { 0 };

/* Maximum entries v regions[] - bezpečně pokrývá všechny architektury. */
#define MHMAP_IMPORT_MAX_REGIONS  40

/**
 * @brief Jeden záznam regionu načtený z meta.json pro import.
 */
struct st_IMPORT_REGION_ENTRY
{
    char name[ 64 ];      /**< symbolický název (matchuje regions[].name) */
    char file[ 192 ];     /**< relativní cesta k souboru (z regions[].file) */
};

/* Naparsované regiony z meta.json. */
static struct st_IMPORT_REGION_ENTRY s_import_regions[ MHMAP_IMPORT_MAX_REGIONS ];
static size_t s_import_regions_count = 0;


/**
 * @brief Parsovat regions[] pole z @p buf do @ref s_import_regions.
 *
 * Najde "regions": [ ... ], pak iteruje vnořené { ... } bloky a pro každý
 * extrahuje "name" a "file". Lehký scanner - nepoužívá pravý JSON parser.
 *
 * @return Počet naparsovaných záznamů.
 */
static size_t parse_regions_from_meta ( const char *buf )
{
    s_import_regions_count = 0;
    if ( !buf ) return 0;

    const char *regs = json_find_key ( buf, buf + strlen ( buf ), "regions" );
    if ( !regs ) return 0;

    const char *p = strchr ( regs, '[' );
    if ( !p ) return 0;
    const char *array_end = strchr ( p, ']' );
    if ( !array_end ) array_end = buf + strlen ( buf );

    while ( p < array_end && s_import_regions_count < MHMAP_IMPORT_MAX_REGIONS )
    {
        const char *block_start = strchr ( p, '{' );
        if ( !block_start || block_start >= array_end ) break;
        const char *block_end = strchr ( block_start, '}' );
        if ( !block_end || block_end > array_end ) break;

        struct st_IMPORT_REGION_ENTRY *e = &s_import_regions[ s_import_regions_count ];
        e->name[ 0 ] = 0;
        e->file[ 0 ] = 0;

        bool ok_name = extract_json_string_range ( block_start, block_end,
                                                   "name", e->name, sizeof ( e->name ) );
        bool ok_file = extract_json_string_range ( block_start, block_end,
                                                   "file", e->file, sizeof ( e->file ) );
        if ( ok_name && ok_file )
        {
            s_import_regions_count++;
        };

        p = block_end + 1;
    }

    return s_import_regions_count;
}


/**
 * @brief Volně tolerantní validace meta.json v zadané cestě.
 *
 * Hledá v souboru "format_version" 2, "mzarch" @p expected_arch
 * a "cell_size_bytes" rovné sizeof(st_MHMAP_CELL) (16 B: R, W, X, S);
 * kolem dvojtečky klíče smí být bílé místo (json_find_key()).
 * Soubory regionů se načítají po bajtech rovnou do st_MHMAP, takže jiná
 * velikost buňky (cizí nebo budoucí formát) by se načetla posunutě;
 * odmítne se. Pravý JSON parser není potřeba - formát je velmi přísný
 * (vytváří jej mhmap_export sám). Pokud se formát změní (format_version=3),
 * musí se tato validace updateovat.
 *
 * Side effects: naplní s_import_meta_arch, s_import_meta_created
 * a tabulku regionů (parse_regions_from_meta()).
 *
 * @param meta_path Plná cesta k @c meta.json souboru (UTF-8, otevře se g_fopen()).
 * @param expected_arch Očekávaný @c mzarch (musí matchovat).
 * @return 0 = OK, -1 = chyba (s detailním hlášením do @c s_import_status).
 */
static int meta_json_validate ( const char *meta_path, int expected_arch )
{
    s_import_meta_arch = 0;
    s_import_meta_created[ 0 ] = 0;

    FILE *f = g_fopen ( meta_path, "rb" );
    if ( !f )
    {
        snprintf ( s_import_status, sizeof ( s_import_status ),
                   _( "Cannot open '%s'." ), meta_path );
        s_import_status_is_error = true;
        return -1;
    };
    fseek ( f, 0, SEEK_END );
    long sz = ftell ( f );
    fseek ( f, 0, SEEK_SET );
    if ( sz <= 0 || sz > 100000 )
    {
        snprintf ( s_import_status, sizeof ( s_import_status ),
                   _( "Suspicious meta.json size: %ld bytes." ), sz );
        s_import_status_is_error = true;
        fclose ( f );
        return -1;
    };
    char *buf = (char *)malloc ( (size_t)sz + 1 );
    if ( !buf )
    {
        snprintf ( s_import_status, sizeof ( s_import_status ), "%s", _( "Out of memory while reading meta.json." ) );
        s_import_status_is_error = true;
        fclose ( f );
        return -1;
    };
    size_t n = fread ( buf, 1, (size_t)sz, f );
    buf[ n ] = 0;
    fclose ( f );

    /* Extrakce timestampu (volitelné - může v starších exportech chybět). */
    extract_json_string_range ( buf, buf + n, "created_at", s_import_meta_created, sizeof ( s_import_meta_created ) );

    /* Naparsovat regions[] - každý záznam má name + file. Tento seznam pak
     * řídí načítání souborů (žádné odhady názvů z prefixu). */
    parse_regions_from_meta ( buf );

    int ok = 0;
    if ( extract_json_int ( buf, "format_version", -1 ) == 2 )
    {
        /* mzarch a velikost buňky (-1 = chybí) */
        s_import_meta_arch = extract_json_int ( buf, "mzarch", 0 );
        const int cell_size = extract_json_int ( buf, "cell_size_bytes", -1 );

        if ( s_import_meta_arch != expected_arch )
        {
            snprintf ( s_import_status, sizeof ( s_import_status ),
                       _( "The export is for MZ-%d, this emulator is MZ-%d." ),
                       s_import_meta_arch, expected_arch );
            s_import_status_is_error = true;
        }
        else if ( cell_size != (int) sizeof ( st_MHMAP_CELL ) )
        {
            snprintf ( s_import_status, sizeof ( s_import_status ),
                       _( "Unsupported cell size %d bytes (need %d)." ),
                       cell_size, (int) sizeof ( st_MHMAP_CELL ) );
            s_import_status_is_error = true;
        }
        else
        {
            ok = 1;
        };
    }
    else
    {
        snprintf ( s_import_status, sizeof ( s_import_status ),
                   "%s", _( "Unsupported format version (need 2)." ) );
        s_import_status_is_error = true;
    };

    free ( buf );
    return ok ? 0 : -1;
}


/**
 * @brief Importovat CDL adresář do @c g_mhmap_window.import_data.
 *
 * Naalokuje (nebo zrecykluje) buffer @c import_data velikosti @c sizeof(st_MHMAP),
 * vynuluje ho, validuje meta.json proti aktuální architektuře a načte všechny
 * region soubory do bufferu. Pokud chybí jednotlivý region soubor, je tolerován
 * (zůstane vynulovaný), ale v status hlášení se zaznamená warning.
 *
 * Po úspěchu nastaví @c have_import = true a přepne @c data_source na IMPORTED.
 *
 * @param meta_path Cesta k @c meta.json souboru (UTF-8). Region soubory jsou
 *                  hledány v jeho parent adresáři a otevírají se g_fopen().
 * @return 0 při úspěchu, -1 při fatální chybě (nelze validovat meta).
 */
static int mhmap_window_import ( const char *meta_path )
{
    s_import_status[ 0 ] = 0;
    s_import_status_is_error = false;

    if ( meta_json_validate ( meta_path, MZARCH ) != 0 )
    {
        return -1;
    };

    /* Region soubory leží v parent adresáři meta.json. Konkrétní názvy
     * souborů jsou v @c s_import_regions (naparsované z regions[].file). */
    char *dir = g_path_get_dirname ( meta_path );

    if ( !g_mhmap_window.import_data )
    {
        g_mhmap_window.import_data = malloc ( sizeof ( st_MHMAP ) );
        if ( !g_mhmap_window.import_data )
        {
            snprintf ( s_import_status, sizeof ( s_import_status ),
                       _( "Out of memory (need %zu bytes)." ), sizeof ( st_MHMAP ) );
            s_import_status_is_error = true;
            g_free ( dir );
            return -1;
        };
    };
    memset ( g_mhmap_window.import_data, 0, sizeof ( st_MHMAP ) );

    size_t count = 0;
    const st_MHMAP_EXPORT_REGION *regions = mhmap_get_export_regions ( &count );

    unsigned loaded = 0;
    unsigned skipped = 0;
    unsigned unknown = 0;

    /* Iterujeme přes regiony z JSON (autoritativní zdroj jmen souborů).
     * Pro každý matchneme jméno proti aktuální build region tabulce -
     * to dá pointer na cell array a velikost. */
    for ( size_t k = 0; k < s_import_regions_count; k++ )
    {
        const struct st_IMPORT_REGION_ENTRY *je = &s_import_regions[ k ];

        /* Najdi region s matching name v build tabulce. */
        const st_MHMAP_EXPORT_REGION *match = NULL;
        for ( size_t i = 0; i < count; i++ )
        {
            if ( strcmp ( regions[ i ].name, je->name ) == 0 )
            {
                match = &regions[ i ];
                break;
            };
        };

        if ( !match )
        {
            /* Region z JSON nemá protějšek v current build (např. import
             * ze starší verze emulátoru s odlišnou region tabulkou). */
            unknown++;
            continue;
        };

        char *fp = g_build_filename ( dir, je->file, NULL );
        FILE *f = g_fopen ( fp, "rb" );
        if ( !f )
        {
            skipped++;
            g_free ( fp );
            continue;
        };

        ptrdiff_t off = (const uint8_t *)match->buffer - (const uint8_t *)&g_mhmap;
        uint8_t *dst = (uint8_t *)g_mhmap_window.import_data + off;
        size_t n = fread ( dst, 1, match->size_bytes, f );
        fclose ( f );

        if ( n == match->size_bytes ) loaded++;
        else                          skipped++;

        g_free ( fp );
    };

    g_free ( dir );

    g_mhmap_window.have_import        = ( loaded > 0 );
    g_mhmap_window.selected_cell_offset = -1;
    if ( g_mhmap_window.have_import )
    {
        g_mhmap_window.data_source = MHMAP_WINDOW_DATA_IMPORTED;
        const char *ts = s_import_meta_created[ 0 ] ? s_import_meta_created : _( "no date" );
        char extra[ 96 ] = { 0 };
        if ( skipped > 0 || unknown > 0 )
        {
            snprintf ( extra, sizeof ( extra ), _( "; %u files missing, %u regions unknown" ),
                       skipped, unknown );
        };
        snprintf ( s_import_status, sizeof ( s_import_status ),
                   _( "Imported %u of %zu regions (MZ-%d, created %s)%s." ),
                   loaded, s_import_regions_count, s_import_meta_arch, ts, extra );
        s_import_status_is_error = ( skipped > 0 || unknown > 0 );
        return 0;
    };

    if ( s_import_regions_count == 0 )
    {
        snprintf ( s_import_status, sizeof ( s_import_status ),
                   "%s", _( "meta.json lists no regions (or cannot be read)." ) );
    }
    else
    {
        snprintf ( s_import_status, sizeof ( s_import_status ),
                   _( "No region file was loaded (all %zu are missing or unknown)." ),
                   s_import_regions_count );
    };
    s_import_status_is_error = true;
    return -1;
}


/* ========================================================================= */
/*  Stav okna                                                                */
/* ========================================================================= */


/** @brief Výchozí šířka bočního panelu v logických px (sloupec tabulky; uživatel ho může táhnout). */
#define MHMAP_SIDE_W 300.0f
/** @brief Nejmenší šířka seznamu regionů v logických px. */
#define MHMAP_LIST_MIN_W 150.0f
/** @brief Největší šířka seznamu regionů v logických px. */
#define MHMAP_LIST_MAX_W 280.0f
/** @brief Perioda obnovy počtů aktivních buněk nevybraných regionů v seznamu (s). */
#define MHMAP_LIST_COUNTS_PERIOD 0.25
/** @brief Jak dlouho ukazuje stavový řádek hlášku akce (export, import) místo stavu záznamu (s). */
#define MHMAP_STATUS_SECONDS 5.0
/** @brief Nejvíc regionů, které okno obslouží (maska viditelnosti má 32 bitů). */
#define MHMAP_REGIONS_MAX 32
/** @brief Počet řádků seznamu regionů se značkou ui_test_mark() ("hm.row0" až "hm.row23"). */
#define MHMAP_ROW_MARKS 24


/**
 * @brief Stav okna mimo g_mhmap_window: dotazy, hlášky, mezipaměť počtů seznamu regionů.
 *
 * Nic z toho se neukládá. Invarianty: counts[] platí pro zdroj
 * counts_source (0 = Live, 1 = Imported) a masku viditelnosti counts_mask,
 * jen když je counts_valid; skrytý region má počet 0. Hláška status platí
 * do status_until (ImGui::GetTime()), prázdná = stavový řádek ukazuje stav
 * záznamu.
 */
struct st_MHMAP_UI
{
    bool confirm_reset_all;                 /**< dotaz Reset All Counters je otevřený */
    bool confirm_reset_region;              /**< dotaz Reset Region je otevřený */
    int reset_region_idx;                   /**< region, na který se ptá dotaz Reset Region */
    bool confirm_drop;                      /**< dotaz Drop Imported Data je otevřený */
    bool confirm_sub;                       /**< dotaz Subtract Imported from Live je otevřený */
    bool error_open;                        /**< okénko chyby exportu nebo importu je otevřené */
    char error_title[ 96 ];                 /**< přeložený titulek okénka chyby */
    char error_text[ 400 ];                 /**< text okénka chyby */
    char status[ 400 ];                     /**< hláška poslední akce pro stavový řádek; "" = žádná */
    en_UI_STATUS status_tone;               /**< barva hlášky */
    double status_until;                    /**< ImGui::GetTime(), do kdy hláška platí */
    char import_summary[ 256 ];             /**< popis importovaných dat pro oddíl Source; "" = bez importu */
    size_t counts[ MHMAP_REGIONS_MAX ];     /**< počty aktivních buněk pro seznam regionů */
    bool counts_valid;                      /**< counts[] jsou spočtené */
    double counts_time;                     /**< ImGui::GetTime() posledního přepočtu counts[] */
    int counts_source;                      /**< zdroj counts[]: 0 = Live, 1 = Imported */
    unsigned counts_mask;                   /**< maska viditelnosti, pro kterou counts[] platí */
    bool grid_shown;                        /**< [test] poslední snímek kreslil mřížku (ne prázdný stav) */
};

/** @brief Stav okna (jediná instance). */
static st_MHMAP_UI s_ui = { };

/** @brief Jména značek ui_test_mark() řádků seznamu regionů (literály: značka porovnává ukazatel). */
static const char *const s_row_marks[ MHMAP_ROW_MARKS ] = {
    "hm.row0",  "hm.row1",  "hm.row2",  "hm.row3",  "hm.row4",  "hm.row5",  "hm.row6",  "hm.row7",
    "hm.row8",  "hm.row9",  "hm.row10", "hm.row11", "hm.row12", "hm.row13", "hm.row14", "hm.row15",
    "hm.row16", "hm.row17", "hm.row18", "hm.row19", "hm.row20", "hm.row21", "hm.row22", "hm.row23",
};


/**
 * @brief Nastaví hlášku poslední akce do stavového řádku (na MHMAP_STATUS_SECONDS).
 * @param tone Barva textu (UI_STATUS_OK úspěch, UI_STATUS_WARN částečný úspěch).
 * @param fmt  Formát printf (přeložený).
 * @post Stavový řádek ukazuje hlášku místo stavu záznamu, dokud nevyprší.
 */
static void ui_status_set ( en_UI_STATUS tone, const char *fmt, ... )
{
    va_list ap;
    va_start ( ap, fmt );
    vsnprintf ( s_ui.status, sizeof ( s_ui.status ), fmt, ap );
    va_end ( ap );
    s_ui.status_tone = tone;
    s_ui.status_until = ImGui::GetTime ( ) + MHMAP_STATUS_SECONDS;
}


/**
 * @brief Otevře okénko chyby (export, import) s tlačítkem OK.
 * @param title Přeložený titulek.
 * @param text  Text chyby.
 */
static void ui_error_open ( const char *title, const char *text )
{
    snprintf ( s_ui.error_title, sizeof ( s_ui.error_title ), "%s", title );
    snprintf ( s_ui.error_text, sizeof ( s_ui.error_text ), "%s", text );
    s_ui.error_open = true;
}


/** @brief Zneplatní počty seznamu regionů (po nulování, importu, zahození importu). */
static void counts_invalidate ( void )
{
    s_ui.counts_valid = false;
}


/* ========================================================================= */
/*  Soubory: import a export                                                 */
/* ========================================================================= */


/**
 * @brief Otevřít file dialog pro výběr meta.json souboru CDL exportu.
 *
 * Filtr na *.json (typicky meta.json). Region soubory jsou hledány v parent
 * adresáři vybraného souboru. Default cesta je @c g_debugger.cdl_export_dir.
 * Dialog kreslí render_import_dialog().
 */
static void open_import_dialog ( void )
{
    s_import_dialog_open = true;
    IGFD::FileDialogConfig config;
    config.path = ( g_debugger.cdl_export_dir && g_debugger.cdl_export_dir[ 0 ] )
                  ? g_debugger.cdl_export_dir : ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal |
                   ImGuiFileDialogFlags_DontShowHiddenFiles |
                   ImGuiFileDialogFlags_ShowDevicesButton;
    /* Filtr na JSON soubory; uživatel může vybrat libovolný .json (typicky
     * meta.json), validace pak ověří format_version + mzarch. */
    imgui_filechooser_prepare_config ( BASEUI_FCHOOSER_CAT_DBG_EXPORT, config );
    ImGuiFileDialog::Instance ( )->OpenDialog ( "MhmapImportDir",
                                                _( "Select CDL meta.json file" ),
                                                ".json", config );
}


/**
 * @brief Kreslí souborový dialog importu a po výběru souboru import provede.
 *
 * Úspěch: hláška ve stavovém řádku a popis dat v oddílu Source (při
 * chybějících souborech jantarově). Chyba: okénko s důvodem; dřívější
 * import zůstává, pokud ho nezničilo vynulování bufferu (žádný soubor
 * regionu se nenačetl).
 *
 * @pre Uvnitř okna Memory Heatmap (modální dialog patří k oknu).
 */
static void render_import_dialog ( void )
{
    if ( !s_import_dialog_open ) return;

    if ( ui_file_dialog_display ( "MhmapImportDir" ) )
    {
        if ( ImGuiFileDialog::Instance ( )->IsOk ( ) )
        {
            /* GetFilePathName vrátí plnou cestu k vybranému souboru
             * (typicky .../meta.json). Region soubory jsou hledány
             * v jeho parent adresáři. */
            std::string file_path = ImGuiFileDialog::Instance ( )->GetFilePathName ( );
            const int rc = mhmap_window_import ( file_path.c_str ( ) );
            counts_invalidate ( );
            if ( rc == 0 )
            {
                snprintf ( s_ui.import_summary, sizeof ( s_ui.import_summary ), "%s", s_import_status );
                ui_status_set ( s_import_status_is_error ? UI_STATUS_WARN : UI_STATUS_OK, "%s", s_import_status );
            }
            else
            {
                ui_error_open ( _( "Import Failed" ), s_import_status );
            };
            if ( !g_mhmap_window.have_import ) s_ui.import_summary[ 0 ] = 0;
        };
        ImGuiFileDialog::Instance ( )->Close ( );
        s_import_dialog_open = false;
    };
}


/**
 * @brief Otevřít file dialog pro výběr meta.json souboru pro export.
 *
 * Default jméno se sestaví z @c cdl_export_name + ".json", default cesta
 * z @c cdl_export_dir. Po výběru se zavolá @c mhmap_export s plnou cestou
 * (render_export_dialog()).
 */
static void open_export_dialog ( void )
{
    s_export_dialog_open = true;
    IGFD::FileDialogConfig config;
    config.path = ( g_debugger.cdl_export_dir && g_debugger.cdl_export_dir[ 0 ] )
                  ? g_debugger.cdl_export_dir : ".";

    /* Default filename = cdl_export_name + ".json". Pokud už cdl_export_name
     * končí .json (uživatel dal např. "mzdos.json" jako --cdl-name), nepřidávat
     * další extenzi - jinak by dialog ukázal "mzdos.json.json". */
    static char default_fname[ 256 ];
    if ( g_debugger.cdl_export_name && g_debugger.cdl_export_name[ 0 ] )
    {
        const char *nm = g_debugger.cdl_export_name;
        size_t nlen = strlen ( nm );
        bool has_ext = ( nlen >= 5 &&
                         g_ascii_strcasecmp ( nm + nlen - 5, ".json" ) == 0 );
        if ( has_ext )
        {
            snprintf ( default_fname, sizeof ( default_fname ), "%s", nm );
        }
        else
        {
            snprintf ( default_fname, sizeof ( default_fname ), "%s.json", nm );
        };
    }
    else
    {
        snprintf ( default_fname, sizeof ( default_fname ), "cdl-export.json" );
    };
    config.fileName = default_fname;
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal |
                   ImGuiFileDialogFlags_DontShowHiddenFiles |
                   ImGuiFileDialogFlags_ShowDevicesButton |
                   ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config ( BASEUI_FCHOOSER_CAT_DBG_EXPORT, config );
    ImGuiFileDialog::Instance ( )->OpenDialog ( "MhmapExportDir",
                                                _( "Save CDL meta.json file" ),
                                                ".json", config );
}


/**
 * @brief Kreslí souborový dialog exportu a po výběru souboru export provede.
 *
 * Po výběru se spustí @c mhmap_export (formát souborů beze změny); úspěch
 * ohlásí stavový řádek, chybu okénko (dřív se výsledek nehlásil, V198).
 * Cesta a basename se uloží do @c g_debugger pro příští dialog a pro
 * Export on Exit.
 *
 * @pre Uvnitř okna Memory Heatmap (modální dialog patří k oknu).
 */
static void render_export_dialog ( void )
{
    if ( !s_export_dialog_open ) return;

    if ( ui_file_dialog_display ( "MhmapExportDir" ) )
    {
        if ( ImGuiFileDialog::Instance ( )->IsOk ( ) )
        {
            std::string file_path = ImGuiFileDialog::Instance ( )->GetFilePathName ( );
            if ( mhmap_export ( file_path.c_str ( ) ) == 0 )
            {
                ui_status_set ( UI_STATUS_OK, _( "Exported to %s" ), file_path.c_str ( ) );
            }
            else
            {
                char text[ 400 ];
                snprintf ( text, sizeof ( text ), _( "Could not write the CDL export to %s." ), file_path.c_str ( ) );
                ui_error_open ( _( "Export Failed" ), text );
            };

            /* Aktualizovat persistované hodnoty pro příští dialog. */
            char *dir  = g_path_get_dirname  ( file_path.c_str ( ) );
            char *base = g_path_get_basename ( file_path.c_str ( ) );
            char *dot  = strrchr ( base, '.' );
            if ( dot && g_ascii_strcasecmp ( dot, ".json" ) == 0 ) *dot = 0;

            /* dir + base alokujeme přes malloc protože cfgmodule dělá free. */
            char *new_dir = (char *)malloc ( strlen ( dir ) + 1 );
            if ( new_dir )
            {
                strcpy ( new_dir, dir );
                free ( g_debugger.cdl_export_dir );
                g_debugger.cdl_export_dir = new_dir;
            };
            char *new_name = (char *)malloc ( strlen ( base ) + 1 );
            if ( new_name )
            {
                strcpy ( new_name, base );
                free ( g_debugger.cdl_export_name );
                g_debugger.cdl_export_name = new_name;
            };
            g_free ( dir );
            g_free ( base );
        };
        ImGuiFileDialog::Instance ( )->Close ( );
        s_export_dialog_open = false;
    };
}


/**
 * @brief Zahodí importovaná data (uvolní buffer) a přepne zobrazení na Live.
 * @post have_import = false, data_source = Live, popis importu prázdný.
 */
static void import_drop ( void )
{
    free ( g_mhmap_window.import_data );
    g_mhmap_window.import_data = NULL;
    g_mhmap_window.have_import = false;
    g_mhmap_window.data_source = MHMAP_WINDOW_DATA_LIVE;
    s_import_status[ 0 ] = 0;
    s_ui.import_summary[ 0 ] = 0;
    counts_invalidate ( );
}


/* ========================================================================= */
/*  Regiony: viditelnost, výběr, počty                                       */
/* ========================================================================= */


/**
 * @brief Test viditelnosti regionu @p i v @c region_visibility_mask.
 * @param i Index regionu.
 * @return true = region je v seznamu regionů vidět.
 */
static inline bool region_is_visible ( int i )
{
    if ( i < 0 || i >= 32 ) return false;
    return ( g_mhmap_window.region_visibility_mask >> i ) & 1u;
}


/**
 * @brief Nastavit viditelnost regionu @p i v @c region_visibility_mask.
 * @param i Index regionu.
 * @param v true = vidět.
 */
static inline void region_set_visible ( int i, bool v )
{
    if ( i < 0 || i >= 32 ) return;
    if ( v ) g_mhmap_window.region_visibility_mask |=  ( 1u << i );
    else     g_mhmap_window.region_visibility_mask &= ~( 1u << i );
}


/**
 * @brief Aplikovat skupinový výběr přes prefix technického jména regionu.
 *
 * Pro každý region nastaví bit ve viditelnosti podle toho, zda jeho
 * @c name začíná zadaným prefixem.
 *
 * @param prefix Prefix technického jména (např. "vram800-320").
 * @param mode 0 = odznačit ostatní, ponechat jen match;
 *             1 = jen přidat match k existujícím;
 *             2 = jen odebrat match z existujících.
 */
static void region_group_apply ( const char *prefix, int mode )
{
    size_t count = 0;
    const st_MHMAP_EXPORT_REGION *regions = mhmap_get_export_regions ( &count );
    size_t plen = strlen ( prefix );

    for ( size_t i = 0; i < count; i++ )
    {
        bool match = ( strncmp ( regions[ i ].name, prefix, plen ) == 0 );
        if ( mode == 0 )       region_set_visible ( (int)i, match );
        else if ( mode == 1 && match ) region_set_visible ( (int)i, true );
        else if ( mode == 2 && match ) region_set_visible ( (int)i, false );
    }
}


/**
 * @brief Má architektura region, jehož technické jméno začíná prefixem?
 * @param prefix Prefix.
 * @return true = aspoň jeden region (položka skupiny v nabídce má smysl).
 */
static bool region_group_exists ( const char *prefix )
{
    size_t count = 0;
    const st_MHMAP_EXPORT_REGION *regions = mhmap_get_export_regions ( &count );
    const size_t plen = strlen ( prefix );
    for ( size_t i = 0; i < count; i++ )
    {
        if ( strncmp ( regions[ i ].name, prefix, plen ) == 0 ) return true;
    };
    return false;
}


/**
 * @brief Vybraný region: uložený index, je-li vidět, jinak první viditelný.
 * @param count Počet regionů architektury.
 * @return Index vybraného regionu; -1 = žádný region není vidět.
 * @post Je-li uložený region skrytý, selected_region_idx ukazuje na první viditelný (výběr buňky se zruší).
 */
static int resolve_selected_region ( size_t count )
{
    const int sel = g_mhmap_window.selected_region_idx;
    if ( sel >= 0 && (size_t)sel < count && region_is_visible ( sel ) ) return sel;
    for ( size_t i = 0; i < count; i++ )
    {
        if ( region_is_visible ( (int)i ) )
        {
            g_mhmap_window.selected_region_idx  = (int)i;
            g_mhmap_window.selected_cell_offset = -1;
            return (int)i;
        };
    };
    return -1;
}


/**
 * @brief Počet buněk, které mají nenulový některý čítač.
 * @param cells Buňky regionu; NULL = 0.
 * @param n     Počet buněk.
 * @return Počet aktivních buněk.
 */
static size_t count_active ( const st_MHMAP_CELL *cells, unsigned n )
{
    if ( !cells ) return 0;
    size_t a = 0;
    for ( unsigned i = 0; i < n; i++ )
    {
        if ( cells[ i ].r | cells[ i ].w | cells[ i ].x | cells[ i ].s ) a++;
    };
    return a;
}


/**
 * @brief Přepočítá počty aktivních buněk viditelných regionů pro seznam, nejvýš jednou za MHMAP_LIST_COUNTS_PERIOD.
 *
 * Průchod všemi viditelnými regiony (na MZ-800 s Memextem přes 700 000
 * buněk) by každý snímek stál víc než kresba mřížky; počet vybraného
 * regionu dosadí volající každý snímek ze statistiky. Změna zdroje dat
 * nebo viditelnosti přepočítá hned.
 *
 * @param regions Tabulka regionů.
 * @param count   Počet regionů (nejvýš MHMAP_REGIONS_MAX).
 */
static void counts_refresh ( const st_MHMAP_EXPORT_REGION *regions, size_t count )
{
    const double now = ImGui::GetTime ( );
    const int src = ( g_mhmap_window.data_source == MHMAP_WINDOW_DATA_IMPORTED && g_mhmap_window.have_import ) ? 1 : 0;
    if ( s_ui.counts_valid && s_ui.counts_source == src && s_ui.counts_mask == g_mhmap_window.region_visibility_mask
         && now >= s_ui.counts_time && now - s_ui.counts_time < MHMAP_LIST_COUNTS_PERIOD )
    {
        return;
    };
    for ( size_t i = 0; i < count && i < MHMAP_REGIONS_MAX; i++ )
    {
        s_ui.counts[ i ] = region_is_visible ( (int)i ) ? count_active ( cells_active ( &regions[ i ] ), regions[ i ].size_cells ) : 0;
    };
    s_ui.counts_valid  = true;
    s_ui.counts_source = src;
    s_ui.counts_mask   = g_mhmap_window.region_visibility_mask;
    s_ui.counts_time   = now;
}


/* ========================================================================= */
/*  Stav záznamu                                                             */
/* ========================================================================= */


/**
 * @brief Kontrolka stavu záznamu: zelená, když se čítače právě plní.
 * @return UI_STATUS_OK = záznam je aktivní (TEST_DEBUGGER_MHMAP_ACTIVE), jinak UI_STATUS_IDLE.
 */
static en_UI_STATUS record_led ( void )
{
    return TEST_DEBUGGER_MHMAP_ACTIVE ? UI_STATUS_OK : UI_STATUS_IDLE;
}


/**
 * @brief Věta o stavu záznamu pro stavový řádek (místo dřívějšího "mhmap_mode=...", V195).
 * @return Přeložená věta.
 */
static const char *record_text ( void )
{
    switch ( g_debugger.mhmap_mode )
    {
        case DEBUGGER_MHMAP_MODE_ALWAYS:
            return _( "Recording always" );
        case DEBUGGER_MHMAP_MODE_WITH_WINDOW:
            return TEST_DEBUGGER_ACTIVE ? _( "Recording while the Debugger window is open" )
                                        : _( "Not recording: the Debugger window is closed" );
        default:
            return _( "Not recording" );
    };
}


/* ========================================================================= */
/*  Nabídky okna                                                             */
/* ========================================================================= */


/**
 * @brief Podnabídka View > Regions: Show All, Hide All, skupiny a zaškrtávací položka pro každý region.
 *
 * Položky regionů nesou lidské jméno, technické jméno je v bublině.
 * Zaškrtnutí nabídku nezavře (lze přepnout víc regionů najednou).
 *
 * @param regions Tabulka regionů.
 * @param count   Počet regionů.
 */
static void render_regions_menu ( const st_MHMAP_EXPORT_REGION *regions, size_t count )
{
    ImGui::PushItemFlag ( ImGuiItemFlags_AutoClosePopups, false );
    if ( ImGui::MenuItem ( _L( "Show All##mhmap_menu" ) ) )
    {
        g_mhmap_window.region_visibility_mask = 0xFFFFFFFFu;
    };
    if ( ImGui::MenuItem ( _L( "Hide All##mhmap_menu" ) ) )
    {
        g_mhmap_window.region_visibility_mask = 0;
    };
    ImGui::PopItemFlag ( );

    ImGui::Separator ( );

    if ( ImGui::BeginMenu ( _L( "Groups##mhmap_menu" ) ) )
    {
        /* skupina = jen regiony s danými prefixy technického jména; položka bez regionu na této architektuře je zakázaná */
        struct st_GROUP
        {
            const char *label;     /**< popisek pro _L() (N_() ho dá do katalogu překladů) */
            const char *prefix[ 2 ]; /**< prefixy technického jména; NULL = nevyužito */
        };
        static const st_GROUP groups[ ] = {
            { N_( "Only Bus and RAM##mhmap_grp" ),      { "bus", "ram" } },
            { N_( "Only ROM##mhmap_grp" ),              { "rom", "cgrom" } },
            { N_( "Only VRAM (all)##mhmap_grp" ),       { "vram", NULL } },
            { N_( "Only VRAM 320 modes##mhmap_grp" ),   { "vram800-320", NULL } },
            { N_( "Only VRAM 640 modes##mhmap_grp" ),   { "vram800-640", NULL } },
            { N_( "Only PCG (MZ-1500)##mhmap_grp" ),    { "pcg", NULL } },
            { N_( "Only I/O##mhmap_grp" ),              { "iorq", NULL } },
            { N_( "Only Memext##mhmap_grp" ),           { "memext", NULL } },
        };
        for ( const st_GROUP &grp : groups )
        {
            const bool exists = region_group_exists ( grp.prefix[ 0 ] ) || ( grp.prefix[ 1 ] && region_group_exists ( grp.prefix[ 1 ] ) );
            if ( ImGui::MenuItem ( _L( grp.label ), NULL, false, exists ) )
            {
                g_mhmap_window.region_visibility_mask = 0;
                region_group_apply ( grp.prefix[ 0 ], 1 );
                if ( grp.prefix[ 1 ] ) region_group_apply ( grp.prefix[ 1 ], 1 );
            };
        };
        ImGui::EndMenu ( );
    };

    ImGui::Separator ( );

    ImGui::PushItemFlag ( ImGuiItemFlags_AutoClosePopups, false );
    for ( size_t i = 0; i < count && i < MHMAP_REGIONS_MAX; i++ )
    {
        bool vis = region_is_visible ( (int)i );
        char label[ 160 ];
        snprintf ( label, sizeof ( label ), "%s##mhmap_chk_%zu", mhmap_grid_region_title ( &regions[ i ] ), i );
        if ( ImGui::MenuItem ( label, NULL, &vis ) )
        {
            region_set_visible ( (int)i, vis );
        };
        char tip[ 160 ];
        snprintf ( tip, sizeof ( tip ), _( "Export name: %s" ), regions[ i ].name );
        ui_tooltip ( tip );
    };
    ImGui::PopItemFlag ( );
}


/**
 * @brief Podnabídka View > Channel Colors: barvy kanálů režimu RGB s významem písmen (legenda) a návrat výchozích.
 */
static void render_colors_menu ( void )
{
    ImGui::TextDisabled ( "%s", _( "RGB mode color mapping" ) );
    ImGui::Separator ( );

    unsigned *cols[ 4 ] = { &g_mhmap_window.color_r_rgba, &g_mhmap_window.color_w_rgba,
                            &g_mhmap_window.color_x_rgba, &g_mhmap_window.color_s_rgba };
    const char *labels[ 4 ] = { _L( "R - data read##mhmap_col_r" ), _L( "W - write##mhmap_col_w" ),
                                _L( "X - execute##mhmap_col_x" ), _L( "S - stack write##mhmap_col_s" ) };
    for ( int i = 0; i < 4; i++ )
    {
        ImVec4 col = ImGui::ColorConvertU32ToFloat4 ( *cols[ i ] );
        if ( ImGui::ColorEdit3 ( labels[ i ], &col.x, ImGuiColorEditFlags_NoInputs ) )
        {
            *cols[ i ] = ImGui::ColorConvertFloat4ToU32 ( col );
        };
    };

    ImGui::Separator ( );
    if ( ImGui::MenuItem ( _L( "Reset to Defaults##mhmap_col" ) ) )
    {
        g_mhmap_window.color_r_rgba = s_default_colors[ 0 ];
        g_mhmap_window.color_w_rgba = s_default_colors[ 1 ];
        g_mhmap_window.color_x_rgba = s_default_colors[ 2 ];
        g_mhmap_window.color_s_rgba = s_default_colors[ 3 ];
    };
}


/**
 * @brief Nabídková lišta okna: File a View.
 *
 * File: Export..., Import..., Export on Exit, operace s importem (Add,
 * Subtract..., Drop...), Reset All Counters.... View: Side Panel,
 * Regions >, Channel Colors >, Show S. Dotazy kreslí render_modals().
 *
 * @param regions Tabulka regionů.
 * @param count   Počet regionů.
 */
static void render_menubar ( const st_MHMAP_EXPORT_REGION *regions, size_t count )
{
    if ( !ui_tool_menubar_begin ( ) ) return;

    const bool file_open = ImGui::BeginMenu ( _L( "File##mhmap_menu_file" ) );
    ui_test_mark ( "hm.menu_file" );
    if ( file_open )
    {
        if ( ImGui::MenuItem ( _L( "Export...##mhmap_top" ) ) ) open_export_dialog ( );
        ui_tooltip ( _( "Write meta.json and one .cdl file per region (counters R, W, X and S) next to it." ) );
        if ( ImGui::MenuItem ( _L( "Import...##mhmap_top" ) ) ) open_import_dialog ( );
        ui_tooltip ( _( "Load a CDL export (meta.json) to view it instead of the Live data. Recording goes on." ) );
        ImGui::Separator ( );

        bool export_on_exit = ( g_debugger.cdl_export_on_exit != 0 );
        if ( ImGui::MenuItem ( _L( "Export on Exit##mhmap_top" ), NULL, &export_on_exit ) )
        {
            g_debugger.cdl_export_on_exit = export_on_exit ? 1 : 0;
        };
        ui_tooltip ( _( "Export automatically when the emulator closes, into the folder and name used last." ) );
        ImGui::Separator ( );

        const bool imp = g_mhmap_window.have_import;
        if ( ImGui::MenuItem ( _L( "Add Imported to Live##mhmap_imp" ), NULL, false, imp ) )
        {
            /* Per-cell live += imported se saturací na UINT32_MAX; vykoná
             * emu vlákno (mhmap_merge), import_data čte jen do návratu. */
            dbg_ui_mhmap_merge ( (const st_MHMAP *)g_mhmap_window.import_data, MHMAP_MERGE_ADD );
            counts_invalidate ( );
        };
        ui_tooltip ( _( "Add imported counters to Live (saturates at UINT32_MAX)" ) );
        if ( ImGui::MenuItem ( _L( "Subtract Imported from Live...##mhmap_imp" ), NULL, false, imp ) ) s_ui.confirm_sub = true;
        ui_tooltip ( _( "Subtract imported counters from Live (clamps at 0)" ) );
        if ( ImGui::MenuItem ( _L( "Drop Imported Data...##mhmap_imp" ), NULL, false, imp ) ) s_ui.confirm_drop = true;
        ui_tooltip ( _( "Drop imported data (free buffer, switch back to Live)" ) );
        ImGui::Separator ( );

        if ( ImGui::MenuItem ( _L( "Reset All Counters...##mhmap_top" ) ) ) s_ui.confirm_reset_all = true;
        ui_tooltip ( _( "Clear the Live counters of all regions (asks first)." ) );
        ImGui::EndMenu ( );
    };

    const bool view_open = ImGui::BeginMenu ( _L( "View##mhmap_menu_view" ) );
    ui_test_mark ( "hm.menu_view" );
    if ( view_open )
    {
        bool panel = g_mhmap_window.side_panel_visible;
        if ( ImGui::MenuItem ( _L( "Side Panel##mhmap_top" ), NULL, &panel ) ) g_mhmap_window.side_panel_visible = panel;
        ui_tooltip ( _( "Selected cell, region statistics, data source and Reset Region." ) );
        if ( ImGui::BeginMenu ( _L( "Regions##mhmap_menu_regions" ) ) )
        {
            render_regions_menu ( regions, count );
            ImGui::EndMenu ( );
        };
        if ( ImGui::BeginMenu ( _L( "Channel Colors##mhmap_menu_colors" ) ) )
        {
            render_colors_menu ( );
            ImGui::EndMenu ( );
        };
        bool show_s = g_mhmap_window.show_s_category;
        if ( ImGui::MenuItem ( _L( "Show S##mhmap_show_s" ), NULL, &show_s ) )
        {
            g_mhmap_window.show_s_category = show_s;
            /* Pokud byl aktivní S-only mode a uživatel vypnul Show S,
             * spadnout zpět na RGB (= konzistentní stav). */
            if ( !show_s && g_mhmap_window.color_mode == MHMAP_WINDOW_COLOR_S )
            {
                g_mhmap_window.color_mode = MHMAP_WINDOW_COLOR_RGB;
            };
        };
        ui_tooltip ( _( "Toggle visibility of stack write (S) category in RGB blending and as a standalone color mode." ) );
        ImGui::EndMenu ( );
    };

    ui_tool_menubar_end ( );
}


/* ========================================================================= */
/*  Lišta                                                                    */
/* ========================================================================= */


/**
 * @brief Mezera mezi skupinami lišty (UI_TOOLBAR_GROUP_GAP): prázdný prvek lišty nulové šířky.
 *
 * Každý prvek lišty se řadí za předchozí s mezerou UI_ROW_GAP; prázdný
 * prvek mezi dvěma skupinami dá dvě mezery = UI_TOOLBAR_GROUP_GAP.
 *
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
static void toolbar_group_gap ( void )
{
    ui_toolbar_item ( );
    ImGui::Dummy ( ImVec2 ( 0.0f, 0.0f ) );
}


/**
 * @brief Lišta: kontrolka a režim záznamu, kanál barvy, měřítko, práh; vpravo zoom.
 *
 * Režim záznamu posílá dbg_ui_mhmap_set_mode() (přepnutí zpětných volání
 * CPU vykoná emu vlákno). Kanál je řada štítků, ze kterých je zapnutý
 * právě jeden; S je zakázané bez Show S.
 */
static void render_toolbar ( void )
{
    ui_toolbar_begin ( "mhmap_toolbar" );

    ui_toolbar_item ( );
    ImGui::AlignTextToFramePadding ( );
    ui_led ( record_led ( ) );
    ui_tooltip ( record_text ( ) );
    ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
    const char *modes[ 3 ] = { _( "Off" ), _( "With Window" ), _( "Always" ) };
    int mode = (int)g_debugger.mhmap_mode;
    if ( mode < 0 || mode > 2 ) mode = 0;
    if ( ui_segmented ( "##mhmap_mode", modes, 3, &mode ) )
    {
        dbg_ui_mhmap_set_mode ( mode );
    };
    ui_tooltip ( _( "When memory accesses are counted:\n"
                    "Off - never; the emulation runs at full speed.\n"
                    "With Window - only while the Debugger window is open (not this window).\n"
                    "Always - whenever the emulation runs." ) );
    ui_test_mark ( "hm.mode" );

    toolbar_group_gap ( );
    ui_toolbar_item ( );
    static const char *const channels[ 5 ] = { "RGB", "R", "W", "X", "S" };
    bool on[ 5 ];
    for ( int i = 0; i < 5; i++ ) on[ i ] = ( (int)g_mhmap_window.color_mode == i );
    if ( ui_toggle_chips_ex ( "mhmap_channel", channels, on, 5, g_mhmap_window.show_s_category ? 0u : ( 1u << 4 ) ) )
    {
        /* zapnutý je vždy právě jeden: nový štítek vyhrává, vypnutí zapnutého se nepřijme */
        for ( int i = 0; i < 5; i++ )
        {
            if ( on[ i ] && i != (int)g_mhmap_window.color_mode )
            {
                g_mhmap_window.color_mode = (en_MHMAP_WINDOW_COLOR_MODE)i;
                break;
            };
        };
    };
    ui_tooltip ( _( "Cell color: RGB mixes all counters in the channel colors (View > Channel Colors); "
                    "R (read), W (write), X (execute) or S (stack write) shows one counter in gray. "
                    "S is off while View > Show S is off." ) );
    ui_test_mark ( "hm.channel" );

    toolbar_group_gap ( );
    ui_toolbar_item ( );
    const char *scales[ 2 ] = { _( "Linear" ), _( "Log" ) };
    int sc = g_mhmap_window.log_scale ? 1 : 0;
    if ( ui_segmented ( "##mhmap_scale", scales, 2, &sc ) )
    {
        g_mhmap_window.log_scale = ( sc == 1 );
    };
    ui_tooltip ( _( "Brightness of a cell against the largest counter of the region: Linear, or Log "
                    "(rare accesses stay visible next to frequent ones)." ) );
    ui_test_mark ( "hm.scale" );

    toolbar_group_gap ( );
    ui_toolbar_text ( _( "Threshold" ) );
    ui_toolbar_item ( );
    int th = ( g_mhmap_window.threshold > (unsigned)INT_MAX ) ? INT_MAX : (int)g_mhmap_window.threshold;
    if ( ui_stepper_int_ex ( "##mhmap_threshold", &th, 0, INT_MAX, 1, 10, ui_stepper_field_width ( 0, 999999 ), NULL ) )
    {
        g_mhmap_window.threshold = ( th < 0 ) ? 0u : (unsigned)th;
    };
    ui_tooltip ( _( "Hide cells whose largest counter is below this value (0 shows every cell with an access). "
                    "Ctrl + click on - or + steps by 10." ) );
    ui_test_mark ( "hm.threshold" );

    ui_toolbar_right ( );
    ui_toolbar_text ( _( "Zoom" ) );
    ui_toolbar_item ( );
    static const char *const zoom_labels[ ] = { "1\xC3\x97", "2\xC3\x97", "4\xC3\x97", "8\xC3\x97", "16\xC3\x97", "32\xC3\x97" };  /* UTF-8 × */
    static const unsigned zoom_vals[ ] = { 1, 2, 4, 8, 16, 32 };
    static const int zoom_count = (int)( sizeof ( zoom_vals ) / sizeof ( zoom_vals[ 0 ] ) );
    int z_idx = 0;
    for ( int i = 0; i < zoom_count; i++ )
    {
        if ( zoom_vals[ i ] == g_mhmap_window.zoom ) { z_idx = i; break; };
    };
    ImGui::SetNextItemWidth ( ui_combo_fit_width ( zoom_labels, zoom_count ) );
    if ( ui_combo ( "##mhmap_zoom", &z_idx, zoom_labels, zoom_count ) )
    {
        g_mhmap_window.zoom = zoom_vals[ z_idx ];
    };
    ui_tooltip ( _( "Cell pixel size. Hint: Ctrl + mouse wheel over the grid to zoom in/out." ) );
    ui_test_mark ( "hm.zoom" );

    ui_toolbar_end ( );
}


/* ========================================================================= */
/*  Seznam regionů, mřížka, boční panel                                      */
/* ========================================================================= */


/**
 * @brief Šířka seznamu regionů v logických px: nejdelší jméno regionu a místo pro šestimístný počet.
 *
 * Měří všechna jména architektury (ne jen viditelná), aby se šířka
 * neměnila se zaškrtáváním regionů; počítá i se svislým posuvníkem.
 *
 * @param regions Tabulka regionů.
 * @param count   Počet regionů.
 * @return Šířka v logických px, MHMAP_LIST_MIN_W až MHMAP_LIST_MAX_W.
 */
static float region_list_width ( const st_MHMAP_EXPORT_REGION *regions, size_t count )
{
    float w = 0.0f;
    for ( size_t i = 0; i < count; i++ )
    {
        const float t = ImGui::CalcTextSize ( mhmap_grid_region_title ( &regions[ i ] ), NULL, false ).x;
        if ( t > w ) w = t;
    };
    float cw;
    {
        ImFont *mono = ui_font_mono ( );
        if ( mono ) ImGui::PushFont ( mono, UI_FONT_SMALL );
        cw = ImGui::CalcTextSize ( "999999", NULL, false ).x;
        if ( mono ) ImGui::PopFont ( );
    }
    const float px1 = ui_px ( 1.0f );
    float logical = ceilf ( ( w + cw + ImGui::GetStyle ( ).ScrollbarSize ) / px1 ) + 3.0f * UI_GROUP_PAD_X;
    if ( logical < MHMAP_LIST_MIN_W ) logical = MHMAP_LIST_MIN_W;
    if ( logical > MHMAP_LIST_MAX_W ) logical = MHMAP_LIST_MAX_W;
    return logical;
}


/**
 * @brief Seznam viditelných regionů vlevo: lidské jméno a počet aktivních buněk; technické jméno v bublině.
 * @param regions Tabulka regionů.
 * @param count   Počet regionů.
 * @param sel     Index vybraného regionu.
 * @return Index regionu, na který uživatel klikl; -1 = žádný.
 */
static int render_region_list ( const st_MHMAP_EXPORT_REGION *regions, size_t count, int sel )
{
    int picked = -1;
    if ( ui_group_panel_begin ( "mhmap_regions", region_list_width ( regions, count ) ) )
    {
        ui_group_panel_caption ( _( "Region" ) );
        int row = 0;
        for ( size_t i = 0; i < count && i < MHMAP_REGIONS_MAX; i++ )
        {
            if ( !region_is_visible ( (int)i ) ) continue;
            char id[ 32 ];
            snprintf ( id, sizeof ( id ), "##mhmap_row_%zu", i );
            if ( ui_group_panel_row ( id, mhmap_grid_region_title ( &regions[ i ] ), s_ui.counts[ i ], (int)i == sel, 0, NULL, NULL ) )
            {
                picked = (int)i;
            };
            char tip[ 192 ];
            snprintf ( tip, sizeof ( tip ), _( "Export name: %s\nCells: %u\nThe number at the right counts the cells with an access." ),
                       regions[ i ].name, regions[ i ].size_cells );
            ui_tooltip ( tip );
            if ( row < MHMAP_ROW_MARKS ) ui_test_mark ( s_row_marks[ row ] );
            row++;
        };
    };
    ui_group_panel_end ( );
    return picked;
}


/**
 * @brief Plocha mřížky: rolovací mřížka vybraného regionu, bez aktivních buněk prázdný stav s návodem (V197).
 * @param region Vybraný region.
 * @param cells  Buňky zobrazeného zdroje (Live nebo Imported).
 * @param stats  Statistika regionu tohoto snímku.
 * @post s_ui.grid_shown říká, zda se kreslila mřížka.
 */
static void render_grid_area ( const st_MHMAP_EXPORT_REGION *region, const st_MHMAP_CELL *cells, const st_MHMAP_REGION_STATS *stats )
{
    if ( stats->active_cells == 0 )
    {
        s_ui.grid_shown = false;
        const bool imported = ( g_mhmap_window.data_source == MHMAP_WINDOW_DATA_IMPORTED && g_mhmap_window.have_import );
        const char *title;
        const char *hint;
        if ( imported )
        {
            title = _( "No accesses in the imported data" );
            hint  = _( "The imported export has no counts for this region." );
        }
        else if ( g_debugger.mhmap_mode == DEBUGGER_MHMAP_MODE_OFF )
        {
            title = _( "Recording is off" );
            hint  = _( "Choose With Window or Always in the toolbar, then run the emulation." );
        }
        else if ( !TEST_DEBUGGER_MHMAP_ACTIVE )
        {
            title = _( "Not recording" );
            hint  = _( "With Window records only while the Debugger window is open. Open it, or choose Always." );
        }
        else
        {
            title = _( "No accesses recorded yet" );
            hint  = _( "Run the emulation. Cells light up as the program reads, writes and executes in this region." );
        };
        if ( ImGui::BeginChild ( "##mhmap_grid_empty", ImVec2 ( 0.0f, 0.0f ) ) )
        {
            ui_empty_state ( ICON_LC_GRID_3X3, title, hint, NULL );
        };
        ImGui::EndChild ( );
        return;
    };

    s_ui.grid_shown = true;
    if ( ImGui::BeginChild ( "##mhmap_grid_scroll", ImVec2 ( 0.0f, 0.0f ), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar ) )
    {
        mhmap_grid_render ( region, cells, stats );
    };
    ImGui::EndChild ( );
    ui_test_mark ( "hm.grid" );
}


/**
 * @brief Vrátit v procentech podíl @p v / @p max (0 .. 100).
 * @param v     Hodnota.
 * @param max_v Maximum; 0 = výsledek 0.
 * @return Procento.
 */
static float percent_of ( uint32_t v, uint32_t max_v )
{
    if ( max_v == 0 ) return 0.0f;
    return ( (float)v / (float)max_v ) * 100.0f;
}


/**
 * @brief Pro region @c "bus" vrátí adresu CPU = offset, jinak -1.
 *
 * Offset v "bus" odpovídá CPU adrese 1:1. Pro ostatní regiony je offset
 * v obrazu paměti (rom-cg má offset v 4 KB ROM, ne CPU adresu)
 * a adresu CPU z něj odvodit nejde.
 *
 * @param region Region.
 * @param offset Offset buňky.
 * @return Adresa CPU, nebo -1.
 */
static int try_get_bus_addr ( const st_MHMAP_EXPORT_REGION *region, int offset )
{
    if ( !region || offset < 0 ) return -1;
    if ( strcmp ( region->name, "bus" ) == 0 ) return offset;
    return -1;
}


/**
 * @brief Řádek tabulky "jméno hodnota" s čítačem a jeho podílem na maximu regionu.
 * @param name  Jméno řádku (písmeno čítače).
 * @param v     Hodnota čítače.
 * @param max_v Maximum čítače v regionu.
 */
static void kv_counter ( const char *name, uint32_t v, uint32_t max_v )
{
    char buf[ 64 ];
    snprintf ( buf, sizeof ( buf ), "%u  (%.2f %%)", v, percent_of ( v, max_v ) );
    ui_kv_row ( name );
    ui_kv_text ( buf, v == 0, NULL, 0 );
}


/**
 * @brief Poznámka bočního panelu: zalamovaný text malým písmem vedlejší barvou a mezera pod ním.
 * @param text Text (přeložený).
 */
static void panel_note ( const char *text )
{
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( UI_COL_TEXT_SECONDARY ) );
    ImGui::PushTextWrapPos ( 0.0f );
    ImGui::TextUnformatted ( text );
    ImGui::PopTextWrapPos ( );
    ImGui::PopStyleColor ( );
    ImGui::PopFont ( );
    ImGui::Dummy ( ImVec2 ( 0.0f, ui_px ( UI_ROW_GAP ) ) );
}


/**
 * @brief Boční panel: vybraná buňka, statistika regionu, zdroj dat a Reset Region....
 *
 * Mutace živých čítačů (Reset Region) vykoná emu vlákno přes frontu
 * dbgapi; tlačítko jen otevře dotaz (render_modals()).
 *
 * @param region       Zobrazený region.
 * @param region_index Index @p region v tabulce regionů.
 * @param cells        Buňky zobrazeného zdroje.
 * @param stats        Statistika regionu tohoto snímku.
 */
static void render_side_panel ( const st_MHMAP_EXPORT_REGION *region, size_t region_index,
                                const st_MHMAP_CELL *cells, const st_MHMAP_REGION_STATS *stats )
{
    char buf[ 128 ];

    ui_chip_section ( _( "Selected cell" ) );
    const int sel = g_mhmap_window.selected_cell_offset;
    if ( sel < 0 )
    {
        panel_note ( _( "Click a cell in the grid." ) );
    }
    else if ( sel >= (int)region->size_cells )
    {
        panel_note ( _( "(out of range)" ) );
    }
    else if ( ui_kv_table_begin ( "mhmap_cell" ) )
    {
        const st_MHMAP_CELL &c = cells[ sel ];
        const int bus_addr = try_get_bus_addr ( region, sel );
        ui_kv_row ( _( "Address" ) );
        if ( bus_addr >= 0 )
        {
            snprintf ( buf, sizeof ( buf ), "0x%04X", (unsigned)bus_addr );
            ui_kv_text ( buf, false, NULL, 0 );
        }
        else
        {
            ui_kv_text ( "-", true, NULL, 0 );
            ui_tooltip ( _( "Only the Bus region has CPU addresses; other regions show the offset in their memory." ) );
        };
        ui_kv_row ( _( "Region" ) );
        ui_kv_text ( mhmap_grid_region_title ( region ), false, NULL, 0 );
        ui_kv_row ( _( "Offset" ) );
        snprintf ( buf, sizeof ( buf ), "0x%0*X  (%d)", mhmap_grid_offset_digits ( region ), (unsigned)sel, sel );
        ui_kv_text ( buf, false, NULL, 0 );
        kv_counter ( "R", c.r, stats->max_r );
        kv_counter ( "W", c.w, stats->max_w );
        kv_counter ( "X", c.x, stats->max_x );
        kv_counter ( "S", c.s, stats->max_s );
        ui_kv_table_end ( );
    };

    ui_chip_section ( _( "Region statistics" ) );
    if ( ui_kv_table_begin ( "mhmap_stats" ) )
    {
        const float active_pct = ( region->size_cells > 0 )
                                 ? ( (float)stats->active_cells / (float)region->size_cells ) * 100.0f : 0.0f;
        ui_kv_row ( _( "Active cells" ) );
        snprintf ( buf, sizeof ( buf ), "%u / %u  (%.1f %%)", stats->active_cells, region->size_cells, active_pct );
        ui_kv_text ( buf, false, NULL, 0 );
        /* součet a maximum čítače v jednom řádku (dřív Total R ... Max S na osmi řádcích; panel se pak nevešel) */
        const char *const names[ 4 ] = { "R", "W", "X", "S" };
        const unsigned long long tv[ 4 ] = { (unsigned long long)stats->total_r, (unsigned long long)stats->total_w,
                                             (unsigned long long)stats->total_x, (unsigned long long)stats->total_s };
        const uint32_t mv[ 4 ] = { stats->max_r, stats->max_w, stats->max_x, stats->max_s };
        for ( int i = 0; i < 4; i++ )
        {
            snprintf ( buf, sizeof ( buf ), _( "%llu total, max %u" ), tv[ i ], mv[ i ] );
            ui_kv_row ( names[ i ] );
            ui_tooltip ( _( "Sum of the counter over all cells of the region, and its largest value in one cell." ) );
            ui_kv_text ( buf, tv[ i ] == 0, NULL, 0 );
        };
        ui_kv_table_end ( );
    };

    ui_chip_section ( _( "Source" ) );
    const char *sources[ 2 ] = { _( "Live" ), _( "Imported" ) };
    int ds = ( g_mhmap_window.data_source == MHMAP_WINDOW_DATA_IMPORTED && g_mhmap_window.have_import ) ? 1 : 0;
    ImGui::BeginDisabled ( !g_mhmap_window.have_import );
    ImGui::SetNextItemWidth ( ImGui::GetContentRegionAvail ( ).x );
    if ( ui_segmented ( "##mhmap_source", sources, 2, &ds ) )
    {
        g_mhmap_window.data_source = ( ds == 1 ) ? MHMAP_WINDOW_DATA_IMPORTED : MHMAP_WINDOW_DATA_LIVE;
    };
    ImGui::EndDisabled ( );
    ui_tooltip ( _( "Show the Live counters or the imported export. Recording is not affected." ) );
    if ( g_mhmap_window.have_import && s_ui.import_summary[ 0 ] )
    {
        panel_note ( s_ui.import_summary );
    }
    else if ( !g_mhmap_window.have_import )
    {
        panel_note ( _( "No import loaded. File > Import... loads a CDL export." ) );
    };

    /* Reset region operuje vždy nad live bufferem (region->buffer); v Imported
     * módu nemá smysl (importovaná data jsou snapshot, nemodifikujeme je). */
    const bool can_reset = ( ds == 0 );
    ImGui::BeginDisabled ( !can_reset );
    if ( ui_button_icon ( _L( "Reset Region...##mhmap_side" ), ICON_LC_ROTATE_CCW, UI_BUTTON_DEFAULT, ImGui::GetContentRegionAvail ( ).x ) )
    {
        s_ui.confirm_reset_region = true;
        s_ui.reset_region_idx = (int)region_index;
    };
    ImGui::EndDisabled ( );
    ui_tooltip ( _( "Clear the Live counters of this region only (asks first). Not available for imported data." ) );
    ui_test_mark ( "hm.reset_region" );
}


/**
 * @brief Hlavní plocha vpravo od seznamu: mřížka a (je-li zapnutý) boční panel s táhlem šířky.
 *
 * Šířku bočního panelu si pamatuje tabulka ImGui (soubor rozvržení);
 * tabulka má nové ID "##mhmap_body", takže starší uložená šířka 160 px
 * (tabulka "##mhmap_split") neplatí. Bez viditelného regionu prázdný stav
 * s tlačítkem Show All Regions.
 *
 * @param region Vybraný region; NULL = žádný není vidět.
 * @param sel    Index vybraného regionu.
 * @param cells  Buňky zobrazeného zdroje.
 * @param stats  Statistika regionu tohoto snímku.
 */
static void render_main_pane ( const st_MHMAP_EXPORT_REGION *region, int sel, const st_MHMAP_CELL *cells,
                               const st_MHMAP_REGION_STATS *stats )
{
    if ( !region )
    {
        s_ui.grid_shown = false;
        if ( ui_empty_state_ex ( ICON_LC_EYE_OFF, _( "All regions are hidden" ), _( "Choose the regions to show in View > Regions." ),
                                 _L( "Show All Regions##mhmap_show_all" ), ICON_LC_EYE ) )
        {
            g_mhmap_window.region_visibility_mask = 0xFFFFFFFFu;
        };
        return;
    };

    if ( !g_mhmap_window.side_panel_visible )
    {
        render_grid_area ( region, cells, stats );
        return;
    };

    const ImGuiTableFlags tflags = ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoPadOuterX;
    if ( ImGui::BeginTable ( "##mhmap_body", 2, tflags ) )
    {
        ImGui::TableSetupColumn ( "##grid",  ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn ( "##panel", ImGuiTableColumnFlags_WidthFixed, ui_px ( MHMAP_SIDE_W ) );
        ImGui::TableNextRow ( );
        ImGui::TableNextColumn ( );
        render_grid_area ( region, cells, stats );
        ImGui::TableNextColumn ( );
        if ( ImGui::BeginChild ( "##mhmap_side_panel", ImVec2 ( 0.0f, 0.0f ), ImGuiChildFlags_AlwaysUseWindowPadding ) )
        {
            render_side_panel ( region, (size_t)sel, cells, stats );
        };
        ImGui::EndChild ( );
        ui_test_mark ( "hm.side" );
        ImGui::EndTable ( );
    };
}


/**
 * @brief Stavový řádek: kontrolka a stav záznamu (nebo na chvíli hláška exportu či importu), vpravo počty regionu.
 * @param stats Statistika vybraného regionu; NULL = vpravo nic.
 * @param cells Počet buněk vybraného regionu.
 */
static void render_statusline ( const st_MHMAP_REGION_STATS *stats, unsigned cells )
{
    const char *left = record_text ( );
    en_UI_STATUS tone = UI_STATUS_IDLE;
    if ( s_ui.status[ 0 ] && ImGui::GetTime ( ) < s_ui.status_until )
    {
        left = s_ui.status;
        tone = s_ui.status_tone;
    }
    else
    {
        s_ui.status[ 0 ] = 0;
    };
    char right[ 192 ] = "";
    if ( stats )
    {
        const bool imported = ( g_mhmap_window.data_source == MHMAP_WINDOW_DATA_IMPORTED && g_mhmap_window.have_import );
        snprintf ( right, sizeof ( right ),
                   imported ? _( "Imported data   %u cells   max R %u  W %u  X %u  S %u" )
                            : _( "%u cells   max R %u  W %u  X %u  S %u" ),
                   cells, stats->max_r, stats->max_w, stats->max_x, stats->max_s );
    };
    ui_statusline_led ( record_led ( ), left, tone, right );
}


/**
 * @brief Dotazy a okénko chyby okna: Reset All Counters, Reset Region, Drop, Subtract; chyba exportu nebo importu.
 * @param regions Tabulka regionů.
 * @param count   Počet regionů.
 * @pre Uvnitř okna, na stejné úrovni zásobníku ID každý snímek.
 */
static void render_modals ( const st_MHMAP_EXPORT_REGION *regions, size_t count )
{
    if ( ui_confirm_modal ( "mhmap_confirm_reset_all", &s_ui.confirm_reset_all, _( "Reset All Counters?" ),
                            _( "Clear the Live access counters of all regions? This cannot be undone." ),
                            _L( "Reset All##mhmap_reset_all_ok" ), true ) == 1 )
    {
        /* Nulování counterů vykoná emu vlákno (DBGAPI_CMD_CDL_RESET). */
        dbg_ui_mhmap_reset ( );
        counts_invalidate ( );
    };

    char text[ 400 ];
    const int ri = s_ui.reset_region_idx;
    const bool ri_ok = ( ri >= 0 && (size_t)ri < count );
    snprintf ( text, sizeof ( text ), _( "Clear the Live access counters of the region %s? This cannot be undone." ),
               ri_ok ? mhmap_grid_region_title ( &regions[ ri ] ) : "?" );
    if ( ui_confirm_modal ( "mhmap_confirm_reset_region", &s_ui.confirm_reset_region, _( "Reset Region?" ), text,
                            _L( "Reset Region##mhmap_reset_region_ok" ), true ) == 1 && ri_ok )
    {
        /* Nulování regionu vykoná emu vlákno; výběr se ruší jen po úspěchu. */
        if ( dbg_ui_mhmap_reset_region ( (uint32_t)ri ) )
        {
            g_mhmap_window.selected_cell_offset = -1;
        };
        counts_invalidate ( );
    };

    if ( ui_confirm_modal ( "mhmap_confirm_drop", &s_ui.confirm_drop, _( "Drop Imported Data?" ),
                            _( "Free the imported data and show the Live data again? The exported files stay on disk." ),
                            _L( "Drop##mhmap_drop_ok" ), true ) == 1 )
    {
        import_drop ( );
    };

    if ( ui_confirm_modal ( "mhmap_confirm_sub", &s_ui.confirm_sub, _( "Subtract Imported Counters?" ),
                            _( "Subtract the imported counters from the Live counters (each counter stops at 0)? This cannot be undone." ),
                            _L( "Subtract##mhmap_sub_ok" ), true ) == 1 && g_mhmap_window.have_import )
    {
        /* Per-cell live -= imported s ořezem na 0; vykoná emu vlákno
         * (mhmap_merge), import_data čte jen do návratu. */
        dbg_ui_mhmap_merge ( (const st_MHMAP *)g_mhmap_window.import_data, MHMAP_MERGE_SUB );
        counts_invalidate ( );
    };

    ( void ) ui_message_modal ( "mhmap_error", &s_ui.error_open, s_ui.error_title, s_ui.error_text );
}


/* ========================================================================= */
/*  Public API                                                               */
/* ========================================================================= */


/**
 * @brief Srovná zoom na krok komba a Ctrl + kolečka (1, 2, 4, 8, 16, 32).
 *
 * INI přijme 1 až 32 (V194); hodnota mezi kroky (ručně upravené INI) by
 * v kombu ukazovala 1× a kolečko by z ní skočilo na 2×. Srovná se na
 * nejbližší nižší krok.
 *
 * @post g_mhmap_window.zoom je jeden z kroků.
 */
static void mhmap_window_zoom_normalize ( void )
{
    static const unsigned steps[ ] = { 1, 2, 4, 8, 16, 32 };
    unsigned z = steps[ 0 ];
    for ( unsigned s : steps )
    {
        if ( s <= g_mhmap_window.zoom ) z = s;
    };
    g_mhmap_window.zoom = z;
}


extern "C"
{


void mhmap_window_show_hide ( void )
{
    if ( g_gui ) g_gui->showMemoryHeatmapWindow = !g_gui->showMemoryHeatmapWindow;
}


void mhmap_window_render ( bool *p_open )
{
    /* Focus-on-open: detekce false -> true transition okna. Po otevření
     * jednorázově nastavíme focus, aby se okno vykreslilo nad ostatními.
     * Standardní z-order = klik na jiné okno funguje normálně. */
    static bool s_prev_open = false;
    bool focus_on_open = ( *p_open && !s_prev_open );
    s_prev_open = *p_open;

    if ( !*p_open ) return;

    mhmap_window_state_init ( );
    mhmap_window_zoom_normalize ( );
    if ( !g_mhmap_window.have_import ) g_mhmap_window.data_source = MHMAP_WINDOW_DATA_LIVE;

    if ( focus_on_open )
        ImGui::SetNextWindowFocus ( );
    /* ID okna záměrně shodné s dřívějším jménem okna (d160c8d6): uložená poloha a velikost platí dál */
    const st_UI_WINDOW_SPEC win_spec = { _( "Memory Heatmap##mhmap_main" ), "Memory Heatmap##mhmap_main##Memory Heatmap##mhmap_main",
                                         MHMAP_WIN_W, MHMAP_WIN_H, MHMAP_WIN_MIN_W, MHMAP_WIN_MIN_H,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_TOOL };
    if ( !ui_window_begin ( &win_spec, p_open ) )
    {
        ui_window_end ( );
        return;
    };
    /* Esc zavře okno (ne pod nabídkou, rozbalenou roletou ani dotazem, V202) */
    if ( ui_window_escape_pressed ( ) )
    {
        *p_open = false;
        ui_window_end ( );
        return;
    };

    size_t count = 0;
    const st_MHMAP_EXPORT_REGION *regions = mhmap_get_export_regions ( &count );
    if ( count > MHMAP_REGIONS_MAX ) count = MHMAP_REGIONS_MAX;

    /* vybraný region a jeho statistika (průchod všemi buňkami: maxima pro normalizaci barev) */
    const int sel = resolve_selected_region ( count );
    const st_MHMAP_EXPORT_REGION *region = ( sel >= 0 ) ? &regions[ sel ] : NULL;
    const st_MHMAP_CELL *cells = region ? cells_active ( region ) : NULL;
    const st_MHMAP_REGION_STATS stats = region ? mhmap_grid_compute_stats ( cells, region->size_cells ) : st_MHMAP_REGION_STATS { };
    counts_refresh ( regions, count );
    if ( sel >= 0 ) s_ui.counts[ sel ] = stats.active_cells;

    render_menubar ( regions, count );
    render_toolbar ( );

    s_ui.grid_shown = false;
    int picked = -1;
    if ( ImGui::BeginChild ( "##mhmap_body_area", ImVec2 ( 0.0f, -ui_statusline_height ( ) ) ) )
    {
        if ( count == 0 )
        {
            ui_empty_state ( ICON_LC_GRID_3X3, _( "No regions for this machine" ), NULL, NULL );
        }
        else
        {
            picked = render_region_list ( regions, count, sel );
            ImGui::SameLine ( 0.0f, 0.0f );
            if ( ImGui::BeginChild ( "##mhmap_main_pane", ImVec2 ( 0.0f, 0.0f ) ) )
            {
                render_main_pane ( region, sel, cells, &stats );
            };
            ImGui::EndChild ( );
        };
    };
    ImGui::EndChild ( );
    if ( picked >= 0 && picked != sel )
    {
        g_mhmap_window.selected_region_idx  = picked;
        g_mhmap_window.selected_cell_offset = -1;
    };

    render_statusline ( region ? &stats : NULL, region ? region->size_cells : 0 );
    render_modals ( regions, count );
    render_export_dialog ( );
    render_import_dialog ( );

    ui_window_end ( );
}


void mhmap_window_test_request ( en_MHMAP_WINDOW_TEST_REQUEST what )
{
    s_ui.confirm_reset_all = ( what == MHMAP_WINDOW_TEST_CONFIRM_RESET_ALL );
    s_ui.confirm_reset_region = ( what == MHMAP_WINDOW_TEST_CONFIRM_RESET_REGION );
    if ( s_ui.confirm_reset_region ) s_ui.reset_region_idx = g_mhmap_window.selected_region_idx;
    s_ui.confirm_drop = false;
    s_ui.confirm_sub = false;
}


bool mhmap_window_test_grid_shown ( void )
{
    return s_ui.grid_shown;
}


size_t mhmap_window_test_list_count ( int region_idx )
{
    if ( region_idx < 0 || region_idx >= MHMAP_REGIONS_MAX ) return 0;
    return s_ui.counts[ region_idx ];
}


int mhmap_window_test_import ( const char *meta_path, const char **status )
{
    const int rc = mhmap_window_import ( meta_path );
    counts_invalidate ( );
    if ( status ) *status = s_import_status;
    return rc;
}


} /* extern "C" */

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED && (MZARCH == 800 || MZARCH == 1500 || MZARCH == 700) */
